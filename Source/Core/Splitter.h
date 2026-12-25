#pragma once

#include <functional>
#include <vector>
#include "Album.h"
#include "Player.h"
#include "SongFiles.h"

namespace norm
{
    /** What the plugin already knows about the album, to number the songs as in the table and to keep
        a joined song in one piece. May be empty. */
    struct KnownAlbum
    {
        std::vector<TrackStats> tracks;
        std::vector<float> loudness;    // LUFS of each 100 ms of the timeline
    };

    struct SplitSong
    {
        juce::File source, file;        // file: the WAV. The other formats have the same name
        int number = 0;
        double start = 0.0, end = 0.0;  // seconds in the source
        float lufs = silenceDb, truePeakDb = silenceDb;
        bool whole = true;              // false: the export starts or stops inside this song
    };

    struct SplitResult
    {
        juce::String error;             // empty when all went well
        juce::File folder;
        std::vector<SplitSong> songs;
        bool followsTable = false;      // cut and numbered as in the table, not by the silences in the file
        std::vector<int> missing;       // numbers of the songs that were not recorded from start to end
    };

    /** Cuts exported audio into one WAV per song, in a new folder next to it. The samples are copied
        as they are, and nothing that exists is changed or replaced.
        One file: an album, cut into its songs. Several files: each holds one song, and only the
        silence around it goes. Takes seconds: never call it on the audio or the message thread.
        The options name the files and say which other formats to write. progress gets 0 to 1 and returns false to stop, which removes what was written. */
    SplitResult splitExport(const std::vector<juce::File>&, const KnownAlbum&, const Settings&, const FileOptions&,
                            const std::function<bool(float)>& progress);

    /** Writes every recorded song corrected, as an export with these settings would give it: one 24 bit WAV
        each, in a new folder inside parent. Only songs recorded from start to end. Fails when the
        recording changes meanwhile. Same rules for threads and progress as splitExport. */
    SplitResult exportRecorded(Player&, const AlbumPlan&, const std::vector<float>& loudness, const Settings&,
                               const FileOptions&, const juce::File& parent, const std::function<bool(float)>& progress);

    /** Measures a recorded song as it reaches its gain, see Shaped. False when it was not recorded, when the recording changes
        meanwhile, or when keepGoing says so. Takes seconds: same rules for threads as splitExport. */
    bool measureShaped(Player&, const Plan&, const TrackStats&, int track, Shaped&, const std::function<bool()>& keepGoing);

    /** Where the file starts on the timeline, in frames of 100 ms, by comparing the loudness of both.
        score: 1 is the same shape, 0 has nothing in common. */
    struct Alignment { int offset = 0; double score = 0.0; };
    Alignment alignLoudness(const std::vector<float>& timeline, const std::vector<float>& file);
}
