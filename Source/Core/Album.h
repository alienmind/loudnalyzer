#pragma once

#include <optional>
#include <vector>
#include "Analyser.h"

namespace norm
{
    enum class Priority { high, medium, low };
    /** What the reader has to do with it, in the order of the list. none: no heading, as for the notes of an AI. */
    enum class Kind { none, fix, check, does };
    /** "To fix", "To check by ear", "What Loudnalyzer does". Empty for none. */
    const char* kindName(Kind);

    /** One thing to do, and the measurement behind it. */
    struct Advice
    {
        Priority priority = Priority::medium;
        Kind kind = Kind::none;
        juce::String where;      // time in the song, or empty for the whole track
        juce::String action, why;
        double hz = 0.0;        // what to look at in the spectrum, 0: nothing there
    };

    struct PeakMoment { double time; float db; };   // seconds on the timeline, dBTP

    /** One track as measured. Levels are of the audio as it came in (or out, for the results). */
    struct TrackStats
    {
        double start = 0.0, end = 0.0;           // seconds, first and last sound
        bool wholeHeard = true;                  // measured without holes, and with something measured before and after it
        bool startHeard = true, endHeard = true; // when not: which end has nothing measured next to it
        double missingSeconds = 0.0, missingAt = 0.0;   // holes inside the song: all together, and where the longest begins
        double cutBefore = 0.0, cutAfter = 0.0;  // quietest place of the gap on each side
        bool exact = false;                      // from a file of its own: start and end are known, not found by silence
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
        int stepSeconds = 0;                     // average loudness in steps from the start, 30 at most. Empty: not measured
        std::vector<std::optional<float>> lufsByStep;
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

        /** The songs of files, by their start and end in seconds. A silence means nothing here. heardTo: only what lies
            before it was measured yet. */
        std::vector<TrackStats> tracksAt(const std::vector<juce::Range<double>>& songs, double heardTo) const;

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

    struct Trim { double time; float db; };

    /** One recorded song after everything that comes before its gain: filters, tone match, mono repair and compressors. All of
        that is set before the gain, so one measurement holds for every target. */
    struct Shaped
    {
        std::vector<float> key;                 // the song and the settings it was measured with
        float lufs = silenceDb, truePeakDb = silenceDb;
        std::array<double, 200> powerByPeak {}; // as in TrackStats
        std::vector<PeakMoment> peakBySecond;
    };

    /** What the user decided about single songs, and what was measured of them. Songs are known by a time inside them. */
    struct SongChoices
    {
        std::vector<Trim> trims;
        std::vector<double> gainOnly;           // leave the sound alone
        std::vector<Shaped> shaped;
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
        float reachableLufs = silenceDb;   // the loudest it can get under the ceiling, whatever the target
        bool limitedByPeak = false;
        std::array<float, numBands> bandDb {};         // level against loudness
        std::array<float, numBands> againstAlbumDb {}; // the same, minus the album's median
        std::array<float, numBands> reductionDb {};    // average compression, 0 or below
        std::array<float, numBands> correlation {};    // left against right, when stats.crossKnown
        float glueDb = 0.0f;                           // the same for the glue compressor
        std::vector<Advice> advice;                    // most important first, never empty
        bool gainOnly = false;
        bool measured = false;                         // lossDb and the peaks come from the recording, not from an estimate
        std::vector<PeakMoment> peakBySecond;          // of the sound as it reaches the gain, as far as that is known
        std::array<float, numBands> toneDb {};         // tone match
        std::array<float, numBands> monoWinDb {};      // mono repair: how much louder the band gets on a mono speaker, where it cancels

        /** The gain that would reach the target, with what the limiter takes and upward compression adds. */
        float neededGainDb() const { return wantedGainDb + peakLossDb - liftedDb; }
    };

    struct AlbumPlan
    {
        std::vector<Proposal> tracks;
        std::vector<Advice> advice;    // about the album as a whole, often empty
        bool single = false;           // one song and no more to come: nothing to compare it with. Only changes words
        bool finished = false;         // measured like an export of this plugin: at the target, or stopped by the ceiling
        Plan plan;
        std::array<float, numThirds> spectrumDb {};    // album average, loudness removed
        float commonLufs = 0.0f;   // loudest target that every track reaches under the ceiling
        float usedTarget = 0.0f;
        float maxGainDb = 0.0f;    // no track is raised by more, see Settings
    };

    /** A third octave from 30 to 300 Hz that stands apart from the one on each side: a bump above both, or a gap under both. */
    struct BassPlace
    {
        int third;
        float below, above;   // dB against the one on each side
        bool isBump() const { return below > 0.0f; }
        float size() const { return juce::jmin(std::abs(below), std::abs(above)); }
    };
    constexpr float bumpDb = 3.0f, gapDb = 5.0f;
    /** The largest first, two at most. The spectrum is against the loudness of the song. Those next to a frequency in told are left out. */
    std::vector<BassPlace> findBassPlaces(const std::array<float, numThirds>& spectrumDb, const std::vector<double>& told = {});

    /** What of a song was not measured: "inside", "start" or "end", the worst one first. Empty when all of it was. */
    const char* missingPart(const TrackStats&);

    /** "Whole song" or "Whole album": the heading over what is said about all of it. */
    const char* wholeName(const AlbumPlan&);

    /** A time or a passage in the text of an advice: which letters, and the place on the timeline. */
    struct TimeLink { int first, last; double from, to; };
    /** Times count from the start of the song, unless the text says that they are on the DAW timeline. */
    std::vector<TimeLink> findTimes(const juce::String& text, double songStart, double songEnd);

    /** The songs whose gain is still an estimate, while others were measured from the recording. Empty when all or none are. */
    juce::String estimatedTracks(const AlbumPlan&);

    /** 0 is only wide: mono loses 3 dB of it, as of any two sounds that have nothing to do with each other. Here it loses 1.5 dB more. */
    constexpr float cancellingBelow = -0.3f;

    /** What one band of a song loses on a mono speaker. */
    struct Cancelling
    {
        bool found = false, allThrough = false;
        float overall = 0.0f, inThose = 0.0f, lowest = 0.0f;   // correlation: of the song, of the seconds that cancel, of the worst one
        int seconds = 0;
        size_t worstSecond = 0;
        double hz = 0.0;                                       // where it cancels most
    };
    Cancelling findCancelling(const TrackStats&, const std::array<float, numBands - 1>& crossovers, size_t band);

    /** The song and all settings that shape it before its gain. Two of these mean the same when isSameShape says so:
        a saved project rounds a little. */
    std::vector<float> shapeKey(const TrackStats&, const Plan&, int track);
    bool isSameShape(const std::vector<float>&, const std::vector<float>&);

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
    AlbumPlan makePlan(std::vector<TrackStats>, const Settings&, const SongChoices&, double listeningAt = -1.0);
}
