#include "Analyser.h"

namespace norm
{
    Analyser::Analyser() : queue((size_t) queueSize) { prepare(48000.0, 2); }

    void Analyser::prepare(double sampleRate, int channels)
    {
        hop = juce::roundToInt(sampleRate * frameSeconds);
        numChannels = juce::jlimit(1, 2, channels);
        shelf = Biquad::kShelf(sampleRate);
        highPass = Biquad::kHighPass(sampleRate);

        // About 170 ms. Order 14 is the limit: above it juce::dsp::FFT allocates on every call.
        const auto order = sampleRate < 70000.0 ? 13 : 14;
        const auto size = 1 << order;
        fft = std::make_unique<juce::dsp::FFT>(order);
        window.resize((size_t) size);
        for (auto& d : fftData)
            d.assign((size_t) size * 2, 0.0f);
        double windowPower = 0.0;
        for (int i = 0; i < size; ++i)
        {
            const auto w = 0.5 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * i / size);
            window[(size_t) i] = (float) w;
            windowPower += w * w;
        }
        // Parseval, times 2 for the negative frequencies: the bins add up to the mean square.
        fftScale = 2.0 / (size * windowPower * numChannels);

        for (int i = 0; i < numThirds; ++i)
        {
            const auto limit = size / 2.0;
            const auto lower = i == 0 ? 0.5 : thirdUpperEdge(i - 1) * size / sampleRate + 0.5;
            slices[(size_t) i] = { juce::jmin(limit, lower), juce::jmin(limit, thirdUpperEdge(i) * size / sampleRate + 0.5) };
        }

        for (auto& c : channel)
            c.ring.assign((size_t) size, 0.0f);
        interrupt();
    }

    void Analyser::restart(juce::int64 position)
    {
        for (auto& c : channel)
        {
            c.shelf = c.highPass = {};
            c.truePeak.reset();
            std::fill(c.ring.begin(), c.ring.end(), 0.0f);
        }
        kSum = llSum = rrSum = lrSum = 0.0;
        peak = 0.0f;
        expected = position;
        filled = (int) (position % hop);
        whole = filled == 0;
    }

    void Analyser::push(const float* const* data, int channels, int numSamples, juce::int64 position, bool ofOutput)
    {
        if (channels < numChannels)
            return;

        // Some hosts derive the sample position from seconds and are off by one now and then.
        if (std::abs((double) position - (double) expected) > 8.0 || ofOutput != output)
        {
            if (position < 0)   // count-in before the start of the timeline
                return;
            output = ofOutput;
            restart(position);
        }

        const auto mask = (int) window.size() - 1;
        for (int i = 0; i < numSamples; ++i)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto& c = channel[(size_t) ch];
                const auto x = data[ch][i];
                const auto k = highPass.process(shelf.process(x, c.shelf), c.highPass);
                kSum += k * k;
                peak = juce::jmax(peak, c.truePeak.process(x));
                c.ring[(size_t) ringPos] = x;
            }
            ringPos = (ringPos + 1) & mask;

            const double l = data[0][i], r = data[numChannels - 1][i];
            llSum += l * l;
            rrSum += r * r;
            lrSum += l * r;

            ++expected;
            if (++filled == hop)
                finishFrame();
        }
    }

    void Analyser::finishFrame()
    {
        if (whole)
        {
            const auto scope = fifo.write(1);
            if (scope.blockSize1 == 1)
            {
                auto& f = queue[(size_t) scope.startIndex1];
                f.index = (int) (expected / hop) - 1;
                f.ofOutput = output;
                f.valid = true;
                f.kPower = (float) (kSum / hop);
                f.peak = peak;
                f.ll = (float) (llSum / hop);
                f.rr = (float) (rrSum / hop);
                f.lr = (float) (lrSum / hop);
                f.crossKnown = true;

                const auto size = (int) window.size();
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const auto& ring = channel[(size_t) ch].ring;
                    auto& data = fftData[(size_t) ch];
                    for (int i = 0; i < size; ++i)
                        data[(size_t) i] = ring[(size_t) ((ringPos + i) & (size - 1))] * window[(size_t) i];
                    std::fill(data.begin() + size, data.end(), 0.0f);
                    fft->performRealOnlyForwardTransform(data.data(), true);
                }

                // A bin on the border between two bands is shared between them.
                const auto &left = fftData[0], &right = fftData[(size_t) numChannels - 1];
                for (int b = 0; b < numThirds; ++b)
                {
                    const auto [from, to] = slices[(size_t) b];
                    double sum = 0.0, both = 0.0;
                    for (int bin = (int) from; bin < size / 2 && bin < to; ++bin)
                    {
                        const auto share = juce::jmax(0.0, juce::jmin(to, bin + 1.0) - juce::jmax(from, (double) bin));
                        const auto re = (size_t) bin * 2, im = re + 1;
                        const auto l = (double) left[re] * left[re] + (double) left[im] * left[im];
                        const auto r = (double) right[re] * right[re] + (double) right[im] * right[im];
                        sum += share * (l + r) * 0.5;
                        both += share * ((double) left[re] * right[re] + (double) left[im] * right[im]);
                    }
                    f.thirds[(size_t) b] = (float) (sum * fftScale * numChannels);
                    f.cross[(size_t) b] = (float) (both * fftScale * numChannels);
                }
            }
            else
            {
                ++lostFrames;
            }
        }

        kSum = llSum = rrSum = lrSum = 0.0;
        peak = 0.0f;
        filled = 0;
        whole = true;
    }

    bool Analyser::pop(Frame& f)
    {
        const auto scope = fifo.read(1);
        if (scope.blockSize1 == 0)
            return false;
        f = queue[(size_t) scope.startIndex1];
        return true;
    }
}
