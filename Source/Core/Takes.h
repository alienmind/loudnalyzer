#pragma once

#include "Album.h"

namespace norm
{
    /** The numbers of one measured song, as they came in. */
    struct TakeTrack
    {
        double seconds = 0.0;
        bool whole = true;
        float lufs = silenceDb, shortTermMax = silenceDb, range = 0.0f, truePeakDb = silenceDb;
        float balanceDb = 0.0f, widthDb = silenceDb;
        float reachableLufs = silenceDb;                 // under the ceiling, with the settings of that time
        bool crossKnown = false;
        std::array<float, numBands> correlation {};      // in the fixed bands below
        std::array<float, numThirds> spectrumDb {};      // against the loudness of the song
    };

    /** A measurement that was kept, to compare a later one with. Numbers only, no sound. */
    struct Take
    {
        juce::String name;
        juce::int64 time = 0;                            // ms since 1970
        juce::String setup;                              // the settings that reachableLufs depends on
        std::vector<TakeTrack> tracks;
    };

    constexpr size_t maxTakes = 20;
    constexpr size_t maxCompared = 3;                    // more side by side is hard to read

    Take makeTake(const AlbumPlan&, const Settings&, const juce::String& name, juce::int64 time);
    bool isSameMeasurement(const Take&, const Take&);

    juce::String writeTakes(const std::vector<Take>&);
    /** Drops what is malformed. */
    std::vector<Take> readTakes(const juce::String&);

    /** Against the take on its left. none: a matter of taste, the first take, or not known. */
    enum class Verdict { none, same, better, worse };

    struct ComparedRow
    {
        juce::String name;
        bool judged = false;
        std::vector<juce::String> values;                // one per take
        std::vector<Verdict> verdicts;
    };

    struct Comparison
    {
        std::vector<ComparedRow> rows;                   // the judged ones first
        std::vector<int> better, worse;                  // how many of them, per take
        juce::StringArray notes;                         // what makes the comparison less certain
    };

    /** Oldest take first. Judged with one target and ceiling for all, so only the sound makes a difference. */
    Comparison compareTakes(const std::vector<const Take*>&, size_t track, const Settings&);
}
