#pragma once

#include <vector>
#include "Analyser.h"

namespace norm
{
    enum class Priority { high, medium, low };

    /** One thing to do, and the measurement behind it. */
    struct Advice
    {
        Priority priority = Priority::medium;
        juce::String where;      // time in the song, or empty for the whole track
        juce::String action, why;
    };

    struct PeakMoment { double time; float db; };   // seconds on the timeline, dBTP

    /** One track as measured. Levels are of the audio as it came in (or out, for the results). */
    struct TrackStats
    {
        double start = 0.0, end = 0.0;           // seconds, first and last sound
        bool wholeHeard = true;                  // measured without holes, and with some silence at both ends
        double cutBefore = 0.0, cutAfter = 0.0;  // quietest place of the gap on each side
        float lufs = silenceDb, range = 0.0f;    // integrated (gated), LRA
        float shortTermMax = silenceDb, momentaryMax = silenceDb;
        float truePeakDb = silenceDb;
        float correlation = 1.0f;                // -1..1
        float balanceDb = 0.0f;                  // above 0: left is louder
        float widthDb = silenceDb;               // side against mid
        std::array<double, numThirds> spectrum {};                 // mean square per third octave
        std::vector<std::array<float, numThirds>> spectrumBySecond;
        std::vector<PeakMoment> peakBySecond;
        std::vector<std::array<float, numThirds>> crossBySecond;   // left times right, see Frame. Same seconds as the others
        bool crossKnown = false;
        std::array<double, 200> powerByPeak {};  // K-weighted power of the frames, by their true peak: steps of 0.5 dB from -80 dB
    };

    /** The frames of a whole album, by place on the timeline. Not thread safe. */
    class AlbumMap
    {
    public:
        void add(const Frame&);
        void clear() { frames.clear(); }
        bool isEmpty() const { return frames.empty(); }
        const std::vector<Frame>& getFrames() const { return frames; }

        /** Cuts the album at the silences. A silence that contains one of the join times (seconds)
            is not a cut. */
        std::vector<TrackStats> findTracks(const Settings&, const std::vector<double>& joins) const;

        /** Fills in the levels of a track from its start and end. */
        void measure(TrackStats&) const;

        /** Compact: the spectrum is stored once a second, everything in 1/100 dB. */
        void save(juce::OutputStream&) const;
        bool load(juce::InputStream&);
        /** Left against right per band, once a second. Apart, so that older versions can still read the rest. */
        void saveCross(juce::OutputStream&) const;
        void loadCross(juce::InputStream&);

    private:
        static constexpr int maxFrames = 4 * 3600 * framesPerSecond;
        std::vector<Frame> frames;
    };

    /** What to do with one track, and why. */
    struct Proposal
    {
        TrackStats stats;
        float gainDb = 0.0f;         // applied, trim included
        float trimDb = 0.0f;         // the part the user asked for
        float wantedGainDb = 0.0f;   // what the target asks for, before any limit
        float maxGainDb = 0.0f;      // more would push the true peak over the ceiling
        float peakDb = 0.0f;         // peak control: how far the gain goes over that, for the limiter to take off
        float peakLossDb = 0.0f;     // the loudness this costs
        int peakSeconds = 0;         // and in how many seconds of the track
        float lossDb = 0.0f;         // loudness taken by the filters and the compressor
        float liftDb = 0.0f;         // upward compression: the most it adds to a quiet moment
        float liftedDb = 0.0f;       // and what that does for the loudness of the track
        float expectedLufs = silenceDb;
        bool limitedByPeak = false;
        std::array<float, numBands> bandDb {};         // level against loudness
        std::array<float, numBands> againstAlbumDb {}; // the same, minus the album's median
        std::array<float, numBands> reductionDb {};    // average compression, 0 or below
        std::array<float, numBands> correlation {};    // left against right, when stats.crossKnown
        float glueDb = 0.0f;                           // the same for the glue compressor
        std::vector<Advice> advice;                    // most important first, never empty

        /** The gain that would reach the target, with what the limiter takes and upward compression adds. */
        float neededGainDb() const { return wantedGainDb + peakLossDb - liftedDb; }
    };

    struct AlbumPlan
    {
        std::vector<Proposal> tracks;
        Plan plan;
        std::array<float, numThirds> spectrumDb {};    // album average, loudness removed
        float commonLufs = 0.0f;   // loudest target that every track reaches under the ceiling
        float usedTarget = 0.0f;
        float maxGainDb = 0.0f;    // no track is raised by more, see Settings
    };

    struct Trim { double time; float db; };

    /** Fewer tracks than this do not make an album to compare a track with. */
    constexpr size_t minTracksToCompare = 3;

    /** What the measurements say about each track, without any AI. Called by makePlan.
        listeningAt: place on the timeline being measured now, or -1. The track there is not judged
        before it ends, and nothing is compared with an album that is still coming in. */
    void addAdvice(AlbumPlan&, const Settings&, double listeningAt);

    /** "Low", "Low-mid", "High-mid", "High". */
    const char* bandName(int band);

    juce::String formatTime(double seconds);

    /** Pure function of its inputs: the same album and settings always give the same plan. */
    AlbumPlan makePlan(std::vector<TrackStats>, const Settings&, const std::vector<Trim>&, double listeningAt = -1.0);
}
