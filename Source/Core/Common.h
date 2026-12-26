#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

/** Shared by the audio thread, the analysis thread and the UI. */
namespace norm
{
    constexpr int numThirds = 31;       // third-octave bands, 20 Hz to 20 kHz
    constexpr int numBands = 4;         // multiband compressor
    constexpr int maxTracks = 64;
    constexpr double frameSeconds = 0.1;
    constexpr int framesPerSecond = 10;
    constexpr float silenceDb = -100.0f;

    inline float powerToDb(double p)   { return p > 1.0e-10 ? (float) (10.0 * std::log10(p)) : silenceDb; }
    inline double dbToPower(double db) { return std::pow(10.0, db / 10.0); }
    inline float dbToGain(float db)    { return std::pow(10.0f, db / 20.0f); }
    inline float gainToDb(float g)     { return g > 1.0e-5f ? 20.0f * std::log10(g) : silenceDb; }

    /** BS.1770: loudness of a K-weighted mean square summed over the channels. */
    inline float powerToLufs(double p) { return p > 1.0e-10 ? (float) (-0.691 + 10.0 * std::log10(p)) : silenceDb; }

    inline double thirdCentre(int i)    { return 1000.0 * std::pow(2.0, (i - 17) / 3.0); }
    inline double thirdUpperEdge(int i) { return thirdCentre(i) * std::pow(2.0, 1.0 / 6.0); }

    /** Equal loudness contour, 80 phon (ISO 226:2003), dB against 1 kHz: how loud a tone in each third octave
        must be to sound as loud as one at 1 kHz. The standard stops at 12.5 kHz, two bands before ours. */
    constexpr std::array<float, 29> equalLoudnessDb {
        39.0f, 34.2f, 29.6f, 25.3f, 21.7f, 18.3f, 15.2f, 12.5f, 10.1f, 7.8f,
        5.9f, 4.3f, 2.9f, 1.7f, 0.8f, 0.2f, -0.3f, 0.0f, 2.5f, 3.7f,
        0.6f, -2.1f, -2.9f, -1.7f, 1.6f, 6.8f, 11.4f, 11.7f, 5.4f };

    /** What the user asked for. Read from the parameters by the analysis thread. */
    struct Settings
    {
        float targetLufs = -14.0f;
        float ceilingDb = -1.0f;        // dBTP
        bool edgeFilters = true;
        float lowCutHz = 25.0f;
        float highCutHz = 18000.0f;
        bool multiband = true;
        float maxCompressionDb = 2.0f;  // per band, glue included
        bool glue = true;               // one more slow compressor over all bands together
        bool upward = true;             // lifts what lies under the peaks of tracks that stay short of the target
        bool monoRepair = true;         // brings back what cancels between left and right, in the band where it does
        bool toneMatch = true;          // a small fixed EQ for songs that stand apart from the album
        bool peakControl = true;        // lets tracks that stay short go over the ceiling, for the limiter to take off
        float silenceLufs = -60.0f;
        float minGapSeconds = 1.0f;

        bool fromFiles = false;         // no DAW: only the texts differ

        // The Advanced panel. Names and ranges: Source/Advanced.h
        float bandToleranceDb = 1.0f;     // a band stands out when it is this much over the album
        float bandSharePercent = 50.0f;   // how much of that is taken back
        float bandOverRatio = 2.0f;       // for a band that stands out
        float bandPeakRatio = 1.5f;       // for the others
        float bandLoudPercent = 5.0f;     // and the part of the song they work on
        float bandAttackMs = 30.0f, bandReleaseMs = 250.0f;
        float glueRatio = 2.0f;
        float gluePercent = 50.0f;        // the part of the song over the threshold
        float glueMs = 300.0f;
        float glueLowCutHz = 100.0f;      // the glue compressor does not listen to the bass below this
        float peakMaxDb = 3.0f;           // and by how much at most
        float upwardMaxDb = 3.0f, upwardRatio = 2.0f, upwardReleaseMs = 150.0f;
        float maxGainDb = 12.0f;          // beyond this the mix needs attention, not a plugin
        float limiterReleaseMs = 100.0f;
        float splitSilenceSeconds = 0.1f;
        float toneMaxDb = 2.0f;           // tone match: the most it changes a band

        auto all() const
        {
            return std::tie(targetLufs, ceilingDb, edgeFilters, lowCutHz, highCutHz, multiband, maxCompressionDb, glue,
                            silenceLufs, minGapSeconds, bandToleranceDb, bandSharePercent, bandOverRatio, bandPeakRatio, bandLoudPercent,
                            bandAttackMs, bandReleaseMs, glueRatio, gluePercent, glueMs, glueLowCutHz, maxGainDb, limiterReleaseMs,
                            splitSilenceSeconds, upward, upwardMaxDb, upwardRatio, upwardReleaseMs, peakControl, peakMaxDb,
                            monoRepair, toneMatch, toneMaxDb);
        }
        bool operator==(const Settings& o) const { return all() == o.all(); }
        bool operator!=(const Settings& o) const { return ! (*this == o); }
    };

    struct BandPlan
    {
        float thresholdDb = 0.0f;       // mean square of the band, averaged over the channels
        float ratio = 1.0f;
    };

    struct TrackPlan
    {
        double from = 0.0, to = 0.0;    // seconds on the host timeline; the cuts lie inside the gaps
        float gainDb = 0.0f;
        std::array<BandPlan, numBands> bands {};
        float glueThresholdDb = 0.0f;   // before the gain, like those of the bands
        float liftDb = 0.0f;            // upward compression: the most it adds, 0 is off
        bool gainOnly = false;          // the user wants the sound of this song left alone
        std::array<float, numBands> toneDb {};     // tone match: a fixed EQ
        std::array<float, numBands> monoShare {};  // mono repair: how much of the turned side goes into the middle
        std::array<float, numBands> monoGain { 1.0f, 1.0f, 1.0f, 1.0f };   // and what keeps the band as loud as it was
    };

    /** Upward compression: what is added to a peak, in dB. It works down from the ceiling and never reaches it. */
    inline float upwardLiftDb(float peakDb, float ceilingDb, float ratio, float mostDb)
    {
        return juce::jlimit(0.0f, mostDb, (ceilingDb - peakDb) * (1.0f - 1.0f / ratio));
    }

    /** Everything the audio thread needs, as plain data so it can cross threads by copy. */
    struct Plan
    {
        int numTracks = 0;
        std::array<TrackPlan, maxTracks> tracks {};
        std::array<float, numBands - 1> crossovers { 150.0f, 800.0f, 4500.0f };
        bool edgeFilters = false, multiband = false, glue = false;
        bool toneMatch = false, monoRepair = false;   // at least one track uses it
        float lowCutHz = 25.0f, highCutHz = 18000.0f;
        float maxCompressionDb = 2.0f, ceilingDb = -1.0f;
        float bandAttackMs = 30.0f, bandReleaseMs = 250.0f, limiterReleaseMs = 100.0f;
        float glueRatio = 2.0f, glueMs = 300.0f, glueLowCutHz = 100.0f;
        float upwardRatio = 2.0f, upwardReleaseMs = 150.0f;

        int trackAt(double seconds) const
        {
            for (int i = 0; i < numTracks; ++i)
                if (seconds >= tracks[(size_t) i].from && seconds < tracks[(size_t) i].to)
                    return i;
            return -1;
        }
    };

    /** Wait-free hand-over of the newest value from one writer thread to one reader thread. */
    template <typename T>
    class TripleBuffer
    {
    public:
        void write(const T& value)
        {
            slots[(size_t) back] = value;
            back = middle.exchange(back | fresh, std::memory_order_acq_rel) & 3;
        }

        const T& read()
        {
            if ((middle.load(std::memory_order_relaxed) & fresh) != 0)
                front = middle.exchange(front, std::memory_order_acq_rel) & 3;
            return slots[(size_t) front];
        }

    private:
        static constexpr int fresh = 4;
        std::array<T, 3> slots {};
        std::atomic<int> middle { 1 };
        int back = 0, front = 2;
    };

    /** Transposed direct form II, double precision: low cuts at 192 kHz need it. */
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

        struct State { double z1 = 0, z2 = 0; };

        double process(double x, State& s) const
        {
            const auto y = b0 * x + s.z1;
            s.z1 = b1 * x - a1 * y + s.z2;
            s.z2 = b2 * x - a2 * y;
            return y;
        }

        double powerAt(double hz, double sampleRate) const;

        static Biquad lowPass(double hz, double sampleRate, double q = 0.70710678118654752);
        static Biquad highPass(double hz, double sampleRate, double q = 0.70710678118654752);
        static Biquad allPass(double hz, double sampleRate, double q = 0.70710678118654752);
        static Biquad bell(double hz, double sampleRate, double q, double db);
        static Biquad shelf(double hz, double sampleRate, double db, bool high);
        static Biquad kShelf(double sampleRate);     // BS.1770 stage 1
        static Biquad kHighPass(double sampleRate);  // BS.1770 stage 2
    };

    /** The filters of tone match, one per band: wide, without a corner of their own. At 0 dB they change no bit. */
    std::array<Biquad, numBands> toneFilters(const std::array<float, numBands - 1>& crossovers, const std::array<float, numBands>& db, double sampleRate);

    /** Turns everything by a quarter of a circle against its twin: two rows of all-pass filters, both flat, 90 degrees apart
        from 0.1 to 99.9 % of half the sample rate. */
    struct QuarterTurn
    {
        struct State { std::array<std::array<double, 4>, 4> memory {}; double last = 0.0; };
        static double straight(double x, State&);
        static double turned(double x, State&);
    };

    /** Finds peaks between the samples: 4 times oversampling with a 12 tap filter per phase. */
    class TruePeak
    {
    public:
        static constexpr int delay = 6;   // process(x[n]) looks around x[n - delay]

        TruePeak();
        void reset() { history.fill(0.0f); pos = 0; }
        float process(float x);           // absolute peak

    private:
        static constexpr int taps = 12;
        std::array<std::array<float, taps>, 4> coefficients {};
        std::array<float, taps * 2> history {};
        int pos = 0;
    };
}
