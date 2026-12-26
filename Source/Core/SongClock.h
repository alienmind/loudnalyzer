#pragma once

#include "Common.h"

namespace norm
{
    /** Audio thread: where a block starts on the timeline. Not every host tells that well: some give the same position
        to several blocks in a row, or are off by some samples. While playing goes on, the samples are counted here, and
        the host is only followed when it really went to another place. */
    class SongClock
    {
    public:
        juce::int64 next(juce::int64 host, int numSamples, double sampleRate)
        {
            const auto away = std::abs((double) host - (double) expected);
            if (! running || (host != lastHost && away > sampleRate * maxJitterSeconds))
                expected = host;
            running = true;
            lastHost = host;
            return std::exchange(expected, expected + numSamples);
        }

        void stop() { running = false; }

    private:
        static constexpr double maxJitterSeconds = 0.05;
        bool running = false;
        juce::int64 expected = 0, lastHost = 0;
    };
}
