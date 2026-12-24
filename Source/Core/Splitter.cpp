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

    SplitResult splitExport(const std::vector<juce::File>& files, const KnownAlbum& known, const Settings& settings,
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
        constexpr float measuring = 0.8f;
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

        for (size_t i = 0; i < found.size(); ++i)
        {
            auto& [source, song] = found[i];
            song.file = result.folder.getChildFile(juce::String(song.number).paddedLeft('0', 2) + " - "
                                                   + song.source.getFileNameWithoutExtension() + ".wav");
            auto stopped = false;
            const auto error = writeSong(sources[source], song, [&](float x)
                                         { return progress(measuring + (1.0f - measuring) * ((float) i + x) / (float) found.size()); }, stopped);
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
}
