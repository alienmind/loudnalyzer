#pragma once

#include <functional>
#include <vector>
#include "Album.h"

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
        juce::File source, file;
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
    };

    /** Cuts exported audio into one WAV per song, in a new folder next to it. The samples are copied
        as they are, and nothing that exists is changed or replaced.
        One file: an album, cut into its songs. Several files: each holds one song, and only the
        silence around it goes. Takes seconds: never call it on the audio or the message thread.
        progress gets 0 to 1 and returns false to stop, which removes what was written. */
    SplitResult splitExport(const std::vector<juce::File>&, const KnownAlbum&, const Settings&,
                            const std::function<bool(float)>& progress);

    /** Where the file starts on the timeline, in frames of 100 ms, by comparing the loudness of both.
        score: 1 is the same shape, 0 has nothing in common. */
    struct Alignment { int offset = 0; double score = 0.0; };
    Alignment alignLoudness(const std::vector<float>& timeline, const std::vector<float>& file);
}
