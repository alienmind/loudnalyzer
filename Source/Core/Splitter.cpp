#include "Splitter.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>

namespace norm
{
    namespace
    {
        constexpr double minScore = 0.8;
        constexpr float tailLufs = -80.0f;     // a fade is followed down to here
        constexpr int maxTailFrames = 3 * framesPerSecond;

        struct Source
        {
            juce::File file;
            std::unique_ptr<juce::AudioFormatReader> reader;
            AlbumMap map;
            std::vector<float> loudness;

            double length() const { return (double) reader->lengthInSamples / reader->sampleRate; }
        };

        /** Returns false when asked to stop. */
        bool measure(Source& s, const std::function<bool(float)>& progress, juce::String& error)
        {
            auto& reader = *s.reader;
            const auto channels = (int) reader.numChannels;
            Analyser analyser;
            analyser.prepare(reader.sampleRate, channels);
            juce::AudioBuffer<float> block(channels, 65536);
            Frame f;
            for (juce::int64 at = 0; at < reader.lengthInSamples;)
            {
                if (! progress((float) at / (float) reader.lengthInSamples))
                    return false;
                const auto n = (int) juce::jmin((juce::int64) block.getNumSamples(), reader.lengthInSamples - at);
                if (! reader.read(&block, 0, n, at, true, true))
                {
                    error = "Could not read all of " + s.file.getFileName();
                    return true;
                }
                analyser.push(block.getArrayOfReadPointers(), channels, n, at, false);
                while (analyser.pop(f))
                    s.map.add(f);
                at += n;
            }
            for (const auto& frame : s.map.getFrames())
                s.loudness.push_back(frame.valid ? powerToLufs(frame.kPower) : silenceDb);
            return true;
        }

        /** Widens a song from its first and last clear sound to where it really fades out, but not
            past the limits, which lie inside the gaps. */
        void widen(const std::vector<float>& loudness, double length, double from, double to, double margin, SplitSong& song)
        {
            const auto sounds = [&loudness](int i) { return juce::isPositiveAndBelow(i, (int) loudness.size()) && loudness[(size_t) i] > tailLufs; };
            auto first = juce::roundToInt(song.start / frameSeconds), last = juce::roundToInt(song.end / frameSeconds);
            for (int i = 0; i < maxTailFrames && sounds(first - 1); ++i)
                --first;
            for (int i = 0; i < maxTailFrames && sounds(last); ++i)
                ++last;
            song.start = juce::jmax(0.0, from, first * frameSeconds - margin);
            song.end = juce::jmin(length, to, last * frameSeconds + margin);
            // The last tenth of a second of a file is not measured when it is not a whole one.
            if (length - song.end < 2.0 * frameSeconds && to >= length)
                song.end = length;
        }

        void addLevels(const Source& s, SplitSong& song)
        {
            TrackStats t;
            t.start = song.start;
            t.end = song.end;
            s.map.measure(t);
            song.lufs = t.lufs;
            song.truePeakDb = t.truePeakDb;
        }

        std::vector<SplitSong> findSongs(const Source& s, const KnownAlbum& known, const Settings& settings, bool& followsTable)
        {
            std::vector<SplitSong> songs;
            const auto length = s.length();
            const auto alignment = known.tracks.empty() ? Alignment {} : alignLoudness(known.loudness, s.loudness);
            followsTable = alignment.score >= minScore;
            const auto offset = followsTable ? alignment.offset * frameSeconds : 0.0;
            const auto tracks = followsTable ? known.tracks : s.map.findTracks(settings, {});
            for (size_t i = 0; i < tracks.size(); ++i)
            {
                const auto& t = tracks[i];
                SplitSong song;
                song.source = s.file;
                song.number = (int) i + 1;
                song.whole = t.start - offset > -2.0 * frameSeconds && t.end - offset < length + 2.0 * frameSeconds;
                song.start = juce::jlimit(0.0, length, t.start - offset);
                song.end = juce::jlimit(0.0, length, t.end - offset);
                if (song.end - song.start < 1.0)
                    continue;   // not in this export
                widen(s.loudness, length, t.cutBefore - offset, t.cutAfter - offset, settings.splitSilenceSeconds, song);
                addLevels(s, song);
                if (song.lufs > silenceDb)
                    songs.push_back(song);
            }
            return songs;
        }

        juce::String writeSong(Source& s, const SplitSong& song, const std::function<bool(float)>& progress, bool& stopped)
        {
            const auto failed = "Could not write " + song.file.getFullPathName();
            auto& reader = *s.reader;
            auto stream = song.file.createOutputStream();
            if (stream == nullptr)
                return failed;
            const auto bits = (int) reader.bitsPerSample;
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(stream.get(), reader.sampleRate, reader.numChannels,
                                                                                bits == 16 || bits == 32 ? bits : 24, {}, 0));
            if (writer == nullptr)
                return failed;
            stream.release();   // the writer owns it now

            const auto from = (juce::int64) std::llround(song.start * reader.sampleRate);
            const auto to = juce::jmin(reader.lengthInSamples, (juce::int64) std::llround(song.end * reader.sampleRate));
            for (auto at = from; at < to;)
            {
                if (! progress((float) (at - from) / (float) (to - from)))
                {
                    stopped = true;
                    return {};
                }
                const auto n = juce::jmin((juce::int64) 1 << 18, to - at);
                if (! writer->writeFromAudioReader(reader, at, n))
                    return failed;
                at += n;
            }
            return writer->flush() ? juce::String() : failed;
        }

        /** Part of the time per song that goes into the other formats. */
        float encodingShare(const FileOptions& o)
        {
            const auto work = (o.mp3 ? 8.0f : 0.0f) + (o.flac ? 1.0f : 0.0f) + (o.aiff ? 0.5f : 0.0f);
            return work / (work + 1.0f);
        }

        SongInfo infoFor(const FileOptions& o, const SplitSong& song, int total, const juce::String& otherwise)
        {
            const auto title = o.titles[song.number - 1].trim();
            return { song.number, total, title.isEmpty() ? otherwise : title, song.source.getFileNameWithoutExtension() };
        }

        /** Without a number in the pattern two songs may want the same name. */
        juce::File pickFile(const juce::File& folder, const FileOptions& o, const SongInfo& info)
        {
            const auto name = makeFileName(o, info);
            for (int i = 1;; ++i)
                if (const auto file = folder.getChildFile(name + (i == 1 ? juce::String() : " (" + juce::String(i) + ")") + ".wav"); ! file.exists())
                    return file;
        }
    }

    Alignment alignLoudness(const std::vector<float>& timeline, const std::vector<float>& file)
    {
        // Levels above the floor. What was not measured, and all outside the timeline, is silence.
        const auto levels = [](const std::vector<float>& loudness, int step)
        {
            std::vector<double> out((loudness.size() + (size_t) step - 1) / (size_t) step, 0.0);
            for (size_t i = 0; i < loudness.size(); ++i)
                out[i / (size_t) step] += juce::jmax(0.0, loudness[i] + 60.0) / step;
            return out;
        };
        /** Correlation over the whole file, so that each song may have its own gain. */
        const auto scoreAt = [](const std::vector<double>& t, const std::vector<double>& f, int offset)
        {
            double st = 0, stt = 0, stf = 0, sf = 0, sff = 0;
            for (size_t i = 0; i < f.size(); ++i)
            {
                sf += f[i];
                sff += f[i] * f[i];
            }
            const auto from = juce::jmax(0, -offset), to = juce::jmin((int) f.size(), (int) t.size() - offset);
            for (int i = from; i < to; ++i)
            {
                const auto x = t[(size_t) (i + offset)];
                st += x;
                stt += x * x;
                stf += x * f[(size_t) i];
            }
            const auto n = (double) f.size();
            const auto spread = (n * stt - st * st) * (n * sff - sf * sf);
            return spread > 1.0e-6 ? (n * stf - st * sf) / std::sqrt(spread) : 0.0;
        };

        Alignment best;
        if (timeline.empty() || file.empty())
            return best;
        constexpr int step = framesPerSecond;
        const auto coarseTimeline = levels(timeline, step), coarseFile = levels(file, step);
        for (int offset = -(int) coarseFile.size() + 1; offset < (int) coarseTimeline.size(); ++offset)
            if (const auto score = scoreAt(coarseTimeline, coarseFile, offset); score > best.score)
                best = { offset * step, score };

        const auto fineTimeline = levels(timeline, 1), fineFile = levels(file, 1);
        Alignment fine;
        for (int offset = best.offset - step; offset <= best.offset + step; ++offset)
            if (const auto score = scoreAt(fineTimeline, fineFile, offset); score > fine.score)
                fine = { offset, score };
        return fine;
    }

    SplitResult splitExport(const std::vector<juce::File>& files, const KnownAlbum& known, const Settings& settings, const FileOptions& options,
                            const std::function<bool(float)>& progress)
    {
        SplitResult result;
        const auto fail = [&result](const juce::String& error) { result.songs.clear(); result.error = error; return result; };
        if (files.empty())
            return fail("No file to split");

        juce::AudioFormatManager formats;
        formats.registerFormat(new juce::WavAudioFormat(), true);
        formats.registerFormat(new juce::AiffAudioFormat(), false);
        formats.registerFormat(new juce::FlacAudioFormat(), false);

        std::vector<Source> sources;
        for (const auto& file : files)
        {
            Source s;
            s.file = file;
            s.reader.reset(formats.createReaderFor(file));
            if (s.reader == nullptr || s.reader->sampleRate <= 0.0)
                return fail(file.getFileName() + " is not a WAV, AIFF or FLAC file");
            if (s.reader->numChannels < 1 || s.reader->numChannels > 2)
                return fail(file.getFileName() + " is not mono or stereo");
            sources.push_back(std::move(s));
        }

        // Measuring is most of the work.
        const auto measuring = options.mp3 ? 0.4f : 0.8f;
        for (size_t i = 0; i < sources.size(); ++i)
        {
            juce::String error;
            if (! measure(sources[i], [&](float x) { return progress(measuring * ((float) i + x) / (float) sources.size()); }, error))
                return fail("Stopped");
            if (error.isNotEmpty())
                return fail(error);
        }

        std::vector<std::pair<size_t, SplitSong>> found;   // with the index of the source
        if (sources.size() == 1)
        {
            for (auto& song : findSongs(sources[0], known, settings, result.followsTable))
                found.push_back({ 0, song });
        }
        else
        {
            for (size_t i = 0; i < sources.size(); ++i)
            {
                const auto& s = sources[i];
                const auto parts = s.map.findTracks(settings, {});
                if (parts.empty())
                    continue;   // a track of the DAW without sound
                SplitSong song;
                song.source = s.file;
                song.start = parts.front().start;
                song.end = parts.back().end;
                widen(s.loudness, s.length(), 0.0, s.length(), settings.splitSilenceSeconds, song);
                addLevels(s, song);
                found.push_back({ i, song });
            }
            // Files as long as the album keep their place in it. The others go by name.
            std::sort(found.begin(), found.end(), [](const auto& a, const auto& b)
            {
                return a.second.start != b.second.start ? a.second.start < b.second.start
                                                        : a.second.source.getFileName().compareNatural(b.second.source.getFileName()) < 0;
            });
            for (size_t i = 0; i < found.size(); ++i)
                found[i].second.number = (int) i + 1;
        }
        if (found.empty())
            return fail("No song found: all of it is silent");

        const auto parent = files.front().getParentDirectory();
        const auto name = files.size() == 1 ? files.front().getFileNameWithoutExtension() : juce::String("Loudnalyzer");
        result.folder = parent.getNonexistentChildFile(name + " - songs", {});
        if (result.folder.createDirectory().failed())
            return fail("Could not make a folder in " + parent.getFullPathName());

        const auto total = result.followsTable ? (int) known.tracks.size() : (int) found.size();
        for (size_t i = 0; i < found.size(); ++i)
        {
            const auto source = found[i].first;
            auto& song = found[i].second;
            // Several files: each is called like its song.
            const auto info = infoFor(options, song, total, files.size() > 1 ? song.source.getFileNameWithoutExtension() : juce::String());
            song.file = pickFile(result.folder, options, info);
            const auto encoding = encodingShare(options);
            const auto report = [&, index = i](float x) { return progress(measuring + (1.0f - measuring) * ((float) index + x) / (float) found.size()); };
            auto stopped = false;
            auto error = writeSong(sources[source], song, [&](float x) { return report(x * (1.0f - encoding)); }, stopped);
            if (! stopped && error.isEmpty())
                error = finishSong(song.file, options, info, [&](float x) { return report(1.0f - encoding + x * encoding); });
            if (stopped || error.isNotEmpty())
            {
                // Made above, so it holds nothing but our own files.
                result.folder.deleteRecursively();
                return fail(stopped ? "Stopped" : error);
            }
            result.songs.push_back(song);
        }
        return result;
    }

    /** Runs a piece of the recording through a new Chain, as an export would. use gets what comes out, and its place in the
        piece, and returns false to stop. False when it was stopped or the recording changed. */
    static bool runRecorded(Player& player, const Plan& plan, double start, double end,
                            const std::function<bool(const float* const*, int, juce::int64)>& use)
    {
        constexpr double runIn = 1.5;      // for the compressors to settle, as in the Player
        constexpr int blockSize = 4096;
        const auto changes = player.getChanges();
        const auto rate = player.getRecordedRate();
        const auto channels = juce::jlimit(1, 2, player.getNumChannels());
        if (rate <= 0.0)
            return false;
        std::vector<float> second;
        auto secondIndex = -1;
        const auto framesPerChunk = (juce::int64) juce::roundToInt(rate);
        juce::AudioBuffer<float> block(channels, blockSize);
        Chain chain;
        chain.prepare(rate, channels);
        const auto from = (juce::int64) std::llround(start * rate), to = (juce::int64) std::llround(end * rate);
        const auto latency = chain.getLatency();
        for (auto at = from - (juce::int64) (runIn * rate); at < to + latency;)
        {
            // Before 0 there is no timeline, so no block may lie across it.
            const auto n = (int) juce::jmin((juce::int64) blockSize, to + latency - at, at < 0 ? -at : (juce::int64) blockSize);
            for (int i = 0; i < n; ++i)
            {
                const auto position = at + i;
                const auto index = position < 0 ? -1 : (int) (position / framesPerChunk);
                if (index != secondIndex)
                {
                    secondIndex = index;
                    if (! player.readSecond(index, second))
                        second.clear();   // not recorded: silence, outside the song
                }
                const auto place = position < 0 ? 0 : (size_t) (position % framesPerChunk) * 2;
                for (int ch = 0; ch < channels; ++ch)
                    block.setSample(ch, i, second.empty() ? 0.0f : second[place + (size_t) ch]);
            }
            if (player.getChanges() != changes)
                return false;
            chain.process(block.getArrayOfWritePointers(), channels, n, (double) at / rate, plan, true);

            const auto skip = (int) juce::jlimit((juce::int64) 0, (juce::int64) n, from - (at - latency));
            const float* out[2] = { block.getReadPointer(0, skip == n ? 0 : skip), block.getReadPointer(channels - 1, skip == n ? 0 : skip) };
            if (! use(out, n - skip, at - latency + skip - from))
                return false;
            at += n;
        }
        return true;
    }

    bool measureShaped(Player& player, const Plan& plan, const TrackStats& song, int track, Shaped& shaped, const std::function<bool()>& keepGoing)
    {
        if (! player.hasAll(song.start, song.end))
            return false;
        // Everything but the gain, and what works after it.
        auto before = plan;
        before.ceilingDb = 60.0f;
        for (auto& t : before.tracks)
            t.gainDb = t.liftDb = 0.0f;
        Analyser analyser;
        const auto channels = juce::jlimit(1, 2, player.getNumChannels());
        analyser.prepare(player.getRecordedRate(), channels);
        AlbumMap map;
        Frame f;
        if (! runRecorded(player, before, song.start, song.end, [&](const float* const* out, int n, juce::int64 at)
        {
            if (n > 0)
                analyser.push(out, channels, n, at, false);
            while (analyser.pop(f))
                map.add(f);
            return keepGoing();
        }))
            return false;
        TrackStats t;
        t.end = song.end - song.start;
        map.measure(t);
        if (t.lufs <= silenceDb)
            return false;
        shaped = { shapeKey(song, plan, track), t.lufs, t.truePeakDb, t.powerByPeak, t.peakBySecond };
        for (auto& m : shaped.peakBySecond)
            m.time += song.start;
        return true;
    }

    SplitResult exportRecorded(Player& player, const AlbumPlan& album, const std::vector<float>& loudness, const Settings& settings,
                               const FileOptions& options, const juce::File& parent, const std::function<bool(float)>& progress)
    {
        SplitResult result;
        result.followsTable = true;
        const auto fail = [&result](const juce::String& error)
        {
            // Made below, so it holds nothing but our own files.
            if (result.folder != juce::File())
                result.folder.deleteRecursively();
            result.folder = juce::File();
            result.songs.clear();
            result.error = error;
            return result;
        };

        const auto changes = player.getChanges();
        const auto rate = player.getRecordedRate();
        const auto channels = juce::jlimit(1, 2, player.getNumChannels());
        std::vector<SplitSong> songs;
        auto total = 0.0, done = 0.0;
        for (size_t i = 0; i < album.tracks.size(); ++i)
        {
            const auto& t = album.tracks[i].stats;
            SplitSong song;
            song.number = (int) i + 1;
            if (! player.hasAll(t.start, t.end))
            {
                result.missing.push_back(song.number);
                continue;
            }
            song.start = t.start;
            song.end = t.end;
            if (! t.exact)   // a file keeps its length
                widen(loudness, (double) loudness.size() * frameSeconds, t.cutBefore, t.cutAfter, settings.splitSilenceSeconds, song);
            total += song.end - song.start;
            songs.push_back(song);
        }
        if (songs.empty() || rate <= 0.0)
            return fail("No track was recorded from start to end");

        const auto folder = parent.getNonexistentChildFile("Loudnalyzer tracks", {});
        if (folder.createDirectory().failed())
            return fail("Could not make a folder in " + parent.getFullPathName());
        result.folder = folder;

        for (auto& song : songs)
        {
            const auto info = infoFor(options, song, (int) album.tracks.size(), {});
            const auto encoding = encodingShare(options);
            const auto songSeconds = song.end - song.start;
            song.file = pickFile(result.folder, options, info);
            const auto failed = "Could not write " + song.file.getFullPathName();
            auto stream = song.file.createOutputStream();
            if (stream == nullptr)
                return fail(failed);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(stream.get(), rate, (unsigned int) channels, 24, {}, 0));
            if (writer == nullptr)
                return fail(failed);
            stream.release();   // the writer owns it now

            Analyser analyser;
            analyser.prepare(rate, channels);
            AlbumMap map;
            Frame f;
            juce::String problem;
            const auto complete = runRecorded(player, album.plan, song.start, song.end, [&](const float* const* out, int n, juce::int64 at)
            {
                if (! progress((float) ((done + (1.0 - encoding) * juce::jmax(0.0, (double) at / rate)) / total)))
                    problem = "Stopped";
                else if (n > 0 && ! writer->writeFromFloatArrays(out, channels, n))
                    problem = failed;
                if (problem.isNotEmpty())
                    return false;
                if (n > 0)
                    analyser.push(out, channels, n, at, false);
                while (analyser.pop(f))
                    map.add(f);
                return true;
            });
            // Also when it changed between two songs.
            if (! complete || player.getChanges() != changes)
            {
                writer = nullptr;
                return fail(problem.isNotEmpty() ? problem : "The recording changed meanwhile. Try again when nothing plays");
            }
            if (! writer->flush())
            {
                writer = nullptr;
                return fail(failed);
            }
            writer = nullptr;
            if (const auto error = finishSong(song.file, options, info, [&](float x)
                                              { return progress((float) ((done + songSeconds * (1.0 - encoding + x * encoding)) / total)); }); error.isNotEmpty())
                return fail(error);
            TrackStats t;
            t.end = song.end - song.start;
            map.measure(t);
            song.lufs = t.lufs;
            song.truePeakDb = t.truePeakDb;
            done += song.end - song.start;
            result.songs.push_back(song);
        }
        return result;
    }
}
