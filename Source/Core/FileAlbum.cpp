#include "FileAlbum.h"
#include "Common.h"
#include "SongTags.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace norm
{
    namespace
    {
        constexpr double longest = 4.0 * 3600.0;      // what the recording and the measurement hold
        constexpr double pauseSeconds = 2.0;          // between two songs on our timeline: compressors settle before each one
        constexpr double shortestMarked = 3.0;        // markers closer than this do not mean songs

        std::unique_ptr<juce::AudioFormatReader> openFile(const juce::File& file)
        {
            juce::AudioFormatManager formats;
            formats.registerFormat(new juce::WavAudioFormat(), true);
            formats.registerFormat(new juce::AiffAudioFormat(), false);
            formats.registerFormat(new juce::FlacAudioFormat(), false);
            return std::unique_ptr<juce::AudioFormatReader>(formats.createReaderFor(file));
        }

        bool isYear(const juce::String& s) { return s.length() == 4 && s.containsOnly("0123456789") && (s.startsWith("19") || s.startsWith("20")); }

        /** "Title (2024)" or "Title [2024]". */
        void takeYear(juce::String& name, juce::String& year)
        {
            const auto s = name.trimEnd();
            if (s.length() > 6 && (s.endsWithChar(')') || s.endsWithChar(']')))
                if (const auto inside = s.substring(s.length() - 5, s.length() - 1); isYear(inside) && juce::String("([").containsChar(s[s.length() - 6]))
                {
                    year = inside;
                    name = s.dropLastCharacters(6).trimEnd();
                }
        }

        /** "Artist - Album (Year)", as folders and files of whole albums are called. */
        void readAlbumName(const juce::String& name, FileAlbum& album)
        {
            auto parts = juce::StringArray::fromTokens(name.replace(" - ", "\n"), "\n", {});
            parts.trim();
            parts.removeEmptyStrings();
            for (int i = 0; i < parts.size() && parts.size() > 1; ++i)
                if (isYear(parts[i]))
                {
                    album.year = parts[i];
                    parts.remove(i);
                    break;
                }
            if (parts.size() > 1)
            {
                album.artist = parts[0];
                parts.remove(0);
            }
            album.album = parts.joinIntoString(" - ");
            takeYear(album.album, album.year);
        }

        /** Reads "03", "03 ", "03. ", "03_", "03-", and "1-03" for the third song of disc 1. */
        bool takeNumber(const juce::String& s, int& number, juce::String& rest)
        {
            const auto digits = [&s](int from) { int n = 0; while (juce::CharacterFunctions::isDigit(s[from + n])) ++n; return n; };
            auto n = digits(0);
            if (n < 1 || n > 3)
                return false;
            number = s.substring(0, n).getIntValue();
            if (n == 1 && s[1] == '-' && digits(2) == 2)
            {
                number = number * 1000 + s.substring(2, 4).getIntValue();
                n = 4;
            }
            rest = s.substring(n);
            if (rest.isNotEmpty() && ! juce::String(" ._-)").containsChar(rest[0]))
                return false;
            rest = rest.trimCharactersAtStart(" ._-)").trim();
            return true;
        }

        struct Mark { juce::int64 at; juce::String title; };

        /** Cuts one file at the marks. False when they do not look like songs. */
        bool cutAt(std::vector<Mark> marks, const FileSong& whole, std::vector<FileSong>& songs)
        {
            std::stable_sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.at < b.at; });
            const auto shortest = (juce::int64) (shortestMarked * whole.rate);
            // One at the very end marks the end.
            while (! marks.empty() && marks.back().at > whole.to - shortest)
                marks.pop_back();
            if (marks.empty())
                return false;
            if (marks.front().at < shortest)
                marks.front().at = 0;
            else
                marks.insert(marks.begin(), Mark { 0, {} });
            if (marks.size() < 2 || marks.size() > (size_t) maxTracks)
                return false;
            std::vector<FileSong> found;
            for (size_t i = 0; i < marks.size(); ++i)
            {
                auto song = whole;
                song.from = marks[i].at;
                song.to = i + 1 < marks.size() ? marks[i + 1].at : whole.to;
                song.title = marks[i].title;
                if (song.to - song.from < shortest)
                    return false;
                found.push_back(song);
            }
            songs = std::move(found);
            return true;
        }

        std::vector<Mark> readMarks(const juce::StringPairArray& tags)
        {
            std::vector<Mark> marks;
            const auto count = juce::jlimit(0, 1000, tags.getValue("NumCuePoints", "0").getIntValue());
            const auto labels = juce::jlimit(0, 1000, tags.getValue("NumCueLabels", "0").getIntValue());
            for (int i = 0; i < count; ++i)
            {
                const auto cue = "Cue" + juce::String(i);
                if (! tags.containsKey(cue + "Offset"))
                    continue;
                Mark mark { tags[cue + "Offset"].getLargeIntValue(), {} };
                for (int k = 0; k < labels; ++k)
                    if (const auto label = "CueLabel" + juce::String(k); tags[label + "Identifier"] == tags[cue + "Identifier"])
                        mark.title = tags[label + "Text"].trim();
                marks.push_back(mark);
            }
            return marks;
        }

        /** Folders where files just land: their names say nothing about the album. */
        bool saysNothing(const juce::File& folder)
        {
            const juce::StringArray names { "desktop", "downloads", "documents", "music", "wav", "wavs", "flac", "aiff", "audio", "export", "exports", "bounce", "bounces",
                                            "master", "masters", "mix", "mixes", "mixdown", "mixdowns", "songs", "tracks", "loudnalyzer tracks", "temp", "tmp" };
            return folder.getParentDirectory() == folder || names.contains(folder.getFileName().trim(), true)
                || folder == juce::File::getSpecialLocation(juce::File::userDesktopDirectory) || folder == juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                || folder == juce::File::getSpecialLocation(juce::File::userDocumentsDirectory) || folder == juce::File::getSpecialLocation(juce::File::userHomeDirectory);
        }
    }

    bool isAudioFile(const juce::File& f) { return f.hasFileExtension("wav;aif;aiff;flac"); }

    std::vector<SongName> readSongNames(const juce::StringArray& names)
    {
        std::vector<SongName> songs((size_t) names.size());
        std::vector<juce::StringArray> parts;
        auto fewest = std::numeric_limits<int>::max();
        for (auto name : names)
        {
            if (! name.containsChar(' '))
                name = name.replaceCharacter('_', ' ');
            auto& p = parts.emplace_back(juce::StringArray::fromTokens(name.replace(" - ", "\n"), "\n", {}));
            p.trim();
            p.removeEmptyStrings();
            if (p.isEmpty())
                p.add(name);
            fewest = juce::jmin(fewest, p.size());
        }

        // The number stands at the same place in all names, and no two are the same.
        auto place = -1;
        for (int i = 0; i < fewest && place < 0; ++i)
        {
            std::set<int> seen;
            auto all = true;
            for (size_t s = 0; s < songs.size() && all; ++s)
            {
                auto text = parts[s][i];
                if (text.startsWithIgnoreCase("track "))
                    text = text.substring(6).trimStart();
                auto number = 0;
                juce::String rest;
                all = takeNumber(text, number, rest) && seen.insert(number).second;
                // On its own "99 Problems" is a title.
                all = all && (songs.size() > 1 || rest.isEmpty() || ! juce::CharacterFunctions::isWhitespace(text[text.indexOfAnyOf(" ._-)")]));
                songs[s].number = number;
                songs[s].title = rest;
            }
            if (all)
                place = i;
        }

        const auto same = [&](int i) { return std::all_of(parts.begin(), parts.end(), [&](const auto& p) { return p[i] == parts.front()[i]; }); };
        for (size_t s = 0; s < songs.size(); ++s)
        {
            auto& song = songs[s];
            auto rest = parts[s];
            // Without a number, only what all names share can be the artist and the album.
            auto before = place;
            if (place < 0)
            {
                song = {};
                before = 0;
                while (songs.size() > 1 && before < 2 && before + 1 < fewest && same(before))
                    ++before;
            }
            if (before > 0 && same(0))
                song.artist = rest[0];
            if (before > 1 && same(1))
            {
                song.album = rest[1];
                takeYear(song.album, song.year);
            }
            juce::StringArray title;
            if (before > 0 && ! same(0))
                title.add(rest[0]);     // a compilation: the artist belongs to the song
            if (place >= 0)
                title.add(song.title);
            for (int i = place >= 0 ? place + 1 : before; i < rest.size(); ++i)
                title.add(rest[i]);
            title.removeEmptyStrings();
            song.title = title.joinIntoString(" - ");
        }
        return songs;
    }

    CueSheet readCueSheet(const juce::String& text)
    {
        CueSheet sheet;
        auto files = 0, tracks = 0;
        const auto valueOf = [](const juce::String& line, int skip)
        {
            const auto rest = line.substring(skip).trim();
            return rest.startsWithChar('"') ? rest.substring(1).upToFirstOccurrenceOf("\"", false, false).trim() : rest;
        };
        for (const auto& raw : juce::StringArray::fromLines(text))
        {
            const auto line = raw.trim();
            if (line.startsWithIgnoreCase("FILE "))
                ++files;
            else if (line.startsWithIgnoreCase("TRACK "))
            {
                ++tracks;
                sheet.tracks.push_back({ -1.0, {} });
            }
            else if (line.startsWithIgnoreCase("TITLE "))
                (tracks == 0 ? sheet.album : sheet.tracks.back().title) = valueOf(line, 6);
            else if (line.startsWithIgnoreCase("PERFORMER ") && tracks == 0)
                sheet.artist = valueOf(line, 10);
            else if (line.startsWithIgnoreCase("REM DATE ") && isYear(valueOf(line, 9).substring(0, 4)))
                sheet.year = valueOf(line, 9).substring(0, 4);
            else if (line.startsWithIgnoreCase("INDEX 01 ") && tracks > 0)
            {
                const auto time = juce::StringArray::fromTokens(line.substring(9).trim(), ":", {});
                if (time.size() == 3)   // minutes, seconds, and 75 frames a second
                    sheet.tracks.back().start = time[0].getIntValue() * 60.0 + time[1].getIntValue() + time[2].getIntValue() / 75.0;
            }
        }
        if (files > 1 || std::any_of(sheet.tracks.begin(), sheet.tracks.end(), [](const auto& t) { return t.start < 0.0; }))
            sheet.tracks.clear();
        return sheet;
    }

    FileAlbum readFileAlbum(const std::vector<juce::File>& files)
    {
        FileAlbum album;
        const auto fail = [](const juce::String& error) { FileAlbum none; none.error = error; return none; };
        if (files.empty())
            return fail("No WAV, AIFF or FLAC file there");
        if (files.size() > (size_t) maxTracks)
            return fail("More than " + juce::String(maxTracks) + " files");

        struct Song { FileSong song; SongName name; int number = 0; };
        std::vector<Song> songs;
        juce::StringArray names, artists, albums, years;
        auto highest = 0.0;
        std::vector<Mark> marks;
        for (const auto& file : files)
        {
            const auto reader = openFile(file);
            if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
                return fail(file.getFileName() + " is not a WAV, AIFF or FLAC file");
            if (reader->numChannels < 1 || reader->numChannels > 2)
                return fail(file.getFileName() + " is not mono or stereo");
            // A WAV has an older kind of tags too, with fewer letters: only for what is missing.
            const auto& tags = reader->metadataValues;
            auto known = readSongTags(file);
            for (const auto& [to, key] : { std::pair(&known.title, juce::WavAudioFormat::riffInfoTitle), std::pair(&known.artist, juce::WavAudioFormat::riffInfoArtist),
                                           std::pair(&known.album, juce::WavAudioFormat::riffInfoProductName), std::pair(&known.year, juce::WavAudioFormat::riffInfoDateCreated) })
                if (to->isEmpty())
                    *to = tags[key].trim();
            for (const auto* key : { juce::WavAudioFormat::riffInfoTrackNumber, "ITRK" })
                if (known.number == 0)
                    known.number = tags[key].getIntValue();
            Song s;
            s.song = { file, 0, reader->lengthInSamples, reader->sampleRate, known.title };
            s.number = known.number;
            artists.addIfNotAlreadyThere(known.artist);
            albums.addIfNotAlreadyThere(known.album);
            years.addIfNotAlreadyThere(known.year.substring(0, 4));
            if (known.hasPicture && album.artwork == juce::File())
                album.artwork = file;
            names.add(file.getFileNameWithoutExtension());
            highest = juce::jmax(highest, reader->sampleRate);
            marks = readMarks(tags);
            songs.push_back(std::move(s));
        }

        // Only upwards, so nothing is lost and nothing folds back.
        for (const auto rate : { 192000.0, 176400.0, 96000.0, 88200.0, 48000.0, 44100.0 })
            if (rate >= highest)
                album.rate = rate;
        if (album.rate == 0.0)
            return fail("The sample rate is over 192 kHz");

        if (songs.size() == 1)
        {
            readAlbumName(names[0], album);
            const auto whole = songs.front().song;
            const auto& file = whole.file;
            CueSheet sheet;
            for (const auto& cue : { file.withFileExtension("cue"), file.getSiblingFile(file.getFileName() + ".cue") })
                if (sheet.tracks.empty() && cue.existsAsFile() && cue.getSize() < 1000000)
                    sheet = readCueSheet(cue.loadFileAsString());
            std::vector<Mark> fromSheet;
            for (const auto& t : sheet.tracks)
                fromSheet.push_back({ (juce::int64) std::llround(t.start * whole.rate), t.title });
            if (! fromSheet.empty())
                fromSheet.front().at = 0;   // what comes before it belongs to the first song
            if (cutAt(fromSheet, whole, album.songs))
            {
                for (const auto& [from, to] : { std::pair(&sheet.artist, &album.artist), std::pair(&sheet.album, &album.album), std::pair(&sheet.year, &album.year) })
                    if (from->isNotEmpty())
                        *to = *from;
            }
            else if (! cutAt(marks, whole, album.songs))
            {
                album.exact = false;
                album.songs = { whole };
                album.songs.front().title = {};
            }
        }
        else
        {
            const auto byName = readSongNames(names);
            const auto numbered = [&songs]
            {
                std::set<int> seen;
                return std::all_of(songs.begin(), songs.end(), [&seen](const Song& s) { return s.number > 0 && seen.insert(s.number).second; });
            }();
            for (size_t i = 0; i < songs.size(); ++i)
            {
                songs[i].name = byName[i];
                if (! numbered)
                    songs[i].number = byName[i].number;
                if (songs[i].song.title.isEmpty())
                    songs[i].song.title = byName[i].title;
            }
            std::stable_sort(songs.begin(), songs.end(), [](const Song& a, const Song& b)
            {
                return a.number != b.number ? a.number < b.number : a.song.file.getFileName().compareNatural(b.song.file.getFileName()) < 0;
            });
            for (const auto& s : songs)
                album.songs.push_back(s.song);
            const auto folder = files.front().getParentDirectory();
            if (! saysNothing(folder) && std::all_of(files.begin(), files.end(), [&folder](const juce::File& f) { return f.getParentDirectory() == folder; }))
                readAlbumName(folder.getFileName(), album);
            const auto& first = byName.front();
            for (const auto& [from, to] : { std::pair(&first.artist, &album.artist), std::pair(&first.album, &album.album), std::pair(&first.year, &album.year) })
                if (from->isNotEmpty())
                    *to = *from;
        }
        // Tags win when all files agree.
        for (const auto& [from, to] : { std::pair(&artists, &album.artist), std::pair(&albums, &album.album), std::pair(&years, &album.year) })
            if (from->size() == 1 && (*from)[0].isNotEmpty() && (from != &years || isYear((*from)[0])))
                *to = (*from)[0];

        auto at = 0.0;
        for (auto& s : album.songs)
        {
            s.start = at;
            s.end = at + (double) std::llround((double) (s.to - s.from) * album.rate / s.rate) / album.rate;
            at = std::ceil(s.end) + pauseSeconds;
        }
        if (album.songs.back().end > longest)
            return fail("Longer than 4 hours");
        return album;
    }

    juce::String readFileSong(const FileSong& song, double rate, const std::function<bool(const float* const*, int)>& use)
    {
        const auto failed = "Could not read all of " + song.file.getFileName();
        const auto reader = openFile(song.file);
        if (reader == nullptr || reader->lengthInSamples < song.to)
            return failed;
        constexpr int size = 16384;
        // read() with both sides wanted doubles a mono file.
        juce::AudioBuffer<float> in(2, size);
        if (song.rate == rate)
        {
            for (auto at = song.from; at < song.to;)
            {
                const auto n = (int) juce::jmin((juce::int64) size, song.to - at);
                if (! reader->read(&in, 0, n, at, true, true))
                    return failed;
                if (! use(in.getArrayOfReadPointers(), n))
                    return {};
                at += n;
            }
            return {};
        }

        const auto ratio = song.rate / rate;
        const auto total = (juce::int64) std::llround((double) (song.to - song.from) / ratio);
        std::array<juce::WindowedSincInterpolator, 2> resampler;
        juce::AudioBuffer<float> out(2, size);
        // The filter is this late: read ahead by as much, and drop what comes out before the song.
        auto skip = (juce::int64) std::llround(juce::WindowedSincInterpolator::getBaseLatency() / ratio);
        auto position = song.from;
        for (juce::int64 done = 0; done < total;)
        {
            const auto need = juce::jmin(size, (int) std::ceil((size / 2) * ratio) + 4);
            const auto make = (int) ((need - 4) / ratio);
            in.clear();
            // Silence before and after the song, never its neighbour in the same file.
            if (const auto n = (int) juce::jlimit((juce::int64) 0, (juce::int64) need, song.to - position); n > 0 && ! reader->read(&in, 0, n, position, true, true))
                return failed;
            auto used = 0;
            for (int ch = 0; ch < 2; ++ch)
                used = resampler[(size_t) ch].process(ratio, in.getReadPointer(ch), out.getWritePointer(ch), make);
            position += used;
            const auto drop = (int) juce::jmin(skip, (juce::int64) make);
            skip -= drop;
            const auto n = (int) juce::jmin((juce::int64) (make - drop), total - done);
            const float* data[2] = { out.getReadPointer(0, drop < make ? drop : 0), out.getReadPointer(1, drop < make ? drop : 0) };
            if (n > 0 && ! use(data, n))
                return {};
            done += n;
        }
        return {};
    }
}
