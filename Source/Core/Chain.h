#pragma once

#include <vector>
#include "Common.h"

namespace norm
{
    /** Audio thread: low and high cut, tone match, mono repair, 4 band compressor, one fixed gain per track, an
        optional glue compressor, optional upward compression, and a true peak limiter: a safety net, and what
        takes the peaks off when peak control lets the gain go over the ceiling. No locks and no allocation after prepare(). */
    class Chain
    {
    public:
        void prepare(double sampleRate, int channels);
        int getLatency() const { return latency; }

        /** seconds is the timeline position of the first sample, or below 0 when the host gives none.
            With active false the audio is only delayed, bit for bit. */
        void process(float* const* data, int channels, int numSamples, double seconds, const Plan&, bool active);

        /** Deepest reduction since the last call, in dB, 0 or below. Any thread. */
        float takeLimiterReduction() { return limiterReduction.exchange(0.0f); }
        float getBandReduction(int band) const { return bandReduction[(size_t) band].load(); }
        float getGlueReduction() const { return glueReduction.load(); }
        /** What upward compression adds right now, in dB. */
        float getLift() const { return lift.load(); }

    private:
        static constexpr int maxChunk = 16;   // gains are worked out once per chunk

        void configure(const Plan&);
        void resetWet();
        void processChunk(float* const* data, int numSamples, const Plan&, int track, bool snap);

        double rate = 48000.0;
        int numChannels = 2, latency = 0;

        // Current filter settings, to notice a change.
        float lowCutHz = 0, highCutHz = 0;
        std::array<float, numBands - 1> crossovers {};
        Biquad lowCut, highCut;
        struct Split { Biquad low, high, all; };
        std::array<Split, numBands - 1> split;

        struct SplitState { std::array<Biquad::State, 2> low, high; };
        struct SplitLine { Biquad::State allLow, allHigh; std::array<SplitState, numBands - 1> split; };
        void splitBands(double x, SplitLine&, std::array<double, numBands>& out) const;
        struct Channel
        {
            Biquad::State lowCut, highCut, side;
            std::array<Biquad::State, numBands> tone;
            QuarterTurn::State turn;
            SplitLine split;
            TruePeak truePeak;
            std::vector<float> dry, wet;      // delay lines
        };
        std::array<Channel, 2> channel;
        int delayPos = 0;

        double attack = 0, release = 0;
        float attackMs = 0, releaseMs = 0, glueMs = 0, glueLowCutHz = 0, limiterReleaseMs = 0;   // current, like the filters
        std::array<double, numBands> envelope {};
        std::array<float, numBands> bandGain {};
        std::array<std::atomic<float>, numBands> bandReduction {};

        // One time for up and down: the average is then the one makePlan works with, and
        // everything short passes untouched.
        Biquad sideFilter;
        double glueSpeed = 0, glueEnvelope = 0;
        float glueGain = 1.0f;
        std::atomic<float> glueReduction { 0.0f };

        // Tone match and mono repair: fixed for each track.
        std::array<float, numBands> toneDb {};
        std::array<float, numBands - 1> toneCrossovers {};
        std::array<Biquad, numBands> tone;
        QuarterTurn::State sideTurn;
        SplitLine sideSplit;
        // Both go from one track to the next in the time the gain takes, in the silence between them.
        float shaped = 1.0f, turned = 0.0f, blendStep = 0.0f;   // shaped 0: only the gain. turned 1: mono repair works

        float trackGain = 1.0f, trackGainTarget = 1.0f, trackGainStep = 0.0f;
        double nextSeconds = -1.0;

        /** Smallest gain over a window, then averaged, so the gain is already down when the peak leaves
            the delay line. */
        class LookAhead
        {
        public:
            void prepare(int look);
            void reset();
            /** wanted: the most this sample may get. top: where the gain goes back to, at this speed. */
            float next(float wanted, float top, float speed);

        private:
            int look = 0;
            struct Entry { juce::int64 time; float gain; };
            std::vector<Entry> minimum;       // ring, gains rising from head to tail
            size_t minimumHead = 0, minimumSize = 0;
            std::vector<float> average;
            int averagePos = 0;
            double averageSum = 0;
            float held = 1.0f;
            juce::int64 clock = 0;
        };
        LookAhead limiter, upward;
        float limiterRelease = 0, upwardRelease = 0, upwardReleaseMs = 0;
        std::atomic<float> limiterReduction { 0.0f }, lift { 0.0f };

        float mix = 0.0f, mixStep = 0.0f;     // 0 dry, 1 processed
    };
}
