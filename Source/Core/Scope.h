#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <cmath>

namespace norm
{
    /** What leaves the plugin right now, for the stereo field and the level meters. Written by the
        audio thread, read by the editor. While no editor reads, the points are dropped. */
    class Scope
    {
    public:
        struct Point { float left = 0.0f, right = 0.0f; };

        void prepare(double sampleRate)
        {
            step = juce::jmax(1, juce::roundToInt(sampleRate / 12000.0));
            smoothing = (float) (1.0 - std::exp(-1.0 / (0.3 * sampleRate)));
        }

        /** Audio thread. */
        void push(const float* const* data, int channels, int numSamples)
        {
            for (size_t side = 0; side < 2; ++side)
            {
                const auto* x = data[juce::jmin((int) side, channels - 1)];
                auto highest = peak[side].load(std::memory_order_relaxed);
                for (int i = 0; i < numSamples; ++i)
                {
                    highest = juce::jmax(highest, std::abs(x[i]));
                    meanSquare[side] += smoothing * (x[i] * x[i] - meanSquare[side]);
                }
                peak[side].store(highest, std::memory_order_relaxed);
                power[side].store(meanSquare[side], std::memory_order_relaxed);
            }

            for (; next < numSamples; next += step)
            {
                const auto scope = fifo.write(1);
                if (scope.blockSize1 == 1)
                    points[(size_t) scope.startIndex1] = { data[0][next], data[channels - 1][next] };
            }
            next -= numSamples;
        }

        /** Editor. */
        bool pop(Point& p)
        {
            const auto scope = fifo.read(1);
            if (scope.blockSize1 == 0)
                return false;
            p = points[(size_t) scope.startIndex1];
            return true;
        }

        /** Editor. Highest sample since the last call. */
        float takePeak(int side) { return peak[(size_t) side].exchange(0.0f); }
        float getMeanSquare(int side) const { return power[(size_t) side].load(); }

    private:
        static constexpr int size = 4096;
        juce::AbstractFifo fifo { size };
        std::array<Point, size> points {};
        std::array<std::atomic<float>, 2> peak {}, power {};
        std::array<float, 2> meanSquare {};
        float smoothing = 0.0001f;
        int step = 4, next = 0;
    };
}
