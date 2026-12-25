#include "Common.h"
#include <complex>
#include <utility>

namespace norm
{
    namespace
    {
        constexpr double pi = juce::MathConstants<double>::pi;

        Biquad normalised(double b0, double b1, double b2, double a0, double a1, double a2)
        {
            return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
        }

        struct Rbj
        {
            Rbj(double hz, double sampleRate, double q)
            {
                const auto w = 2.0 * pi * juce::jlimit(1.0, sampleRate * 0.48, hz) / sampleRate;
                c = std::cos(w);
                alpha = std::sin(w) / (2.0 * q);
            }
            double c, alpha;
        };
    }

    Biquad Biquad::lowPass(double hz, double sampleRate, double q)
    {
        const Rbj r(hz, sampleRate, q);
        return normalised((1 - r.c) / 2, 1 - r.c, (1 - r.c) / 2, 1 + r.alpha, -2 * r.c, 1 - r.alpha);
    }

    Biquad Biquad::highPass(double hz, double sampleRate, double q)
    {
        const Rbj r(hz, sampleRate, q);
        return normalised((1 + r.c) / 2, -(1 + r.c), (1 + r.c) / 2, 1 + r.alpha, -2 * r.c, 1 - r.alpha);
    }

    Biquad Biquad::allPass(double hz, double sampleRate, double q)
    {
        const Rbj r(hz, sampleRate, q);
        return normalised(1 - r.alpha, -2 * r.c, 1 + r.alpha, 1 + r.alpha, -2 * r.c, 1 - r.alpha);
    }

    Biquad Biquad::bell(double hz, double sampleRate, double q, double db)
    {
        const Rbj r(hz, sampleRate, q);
        const auto a = std::pow(10.0, db / 40.0);
        return normalised(1 + r.alpha * a, -2 * r.c, 1 - r.alpha * a, 1 + r.alpha / a, -2 * r.c, 1 - r.alpha / a);
    }

    Biquad Biquad::shelf(double hz, double sampleRate, double db, bool high)
    {
        const Rbj r(hz, sampleRate, 0.5);   // softer than Butterworth: no bump
        const auto a = std::pow(10.0, db / 40.0), root = 2.0 * std::sqrt(a) * r.alpha;
        const auto c = high ? -r.c : r.c, sign = high ? -1.0 : 1.0;
        return normalised(a * (a + 1 - (a - 1) * c + root), sign * 2 * a * (a - 1 - (a + 1) * c), a * (a + 1 - (a - 1) * c - root),
                          a + 1 + (a - 1) * c + root, sign * -2 * (a - 1 + (a + 1) * c), a + 1 + (a - 1) * c - root);
    }

    std::array<Biquad, numBands> toneFilters(const std::array<float, numBands - 1>& crossovers, const std::array<float, numBands>& db, double sampleRate)
    {
        const auto between = [&](size_t band)
        {
            const double low = crossovers[band - 1], high = crossovers[band];
            return Biquad::bell(std::sqrt(low * high), sampleRate, juce::jlimit(0.3, 1.0, std::sqrt(low * high) / (high - low)), db[band]);
        };
        std::array<Biquad, numBands> filters { Biquad::shelf(crossovers[0], sampleRate, db[0], false), between(1), between(2),
                                               Biquad::shelf(crossovers[2], sampleRate, db[3], true) };
        for (size_t b = 0; b < numBands; ++b)
            if (db[b] == 0.0f)
                filters[b] = {};
        return filters;
    }

    //==============================================================================
    namespace
    {
        // Olli Niemitalo's half band pair, https://yehar.com/blog/?p=368
        constexpr std::array<double, 4> straightRow { 0.6923878, 0.9360654322959, 0.9882295226860, 0.9987488452737 };
        constexpr std::array<double, 4> turnedRow { 0.4021921162426, 0.8561710882420, 0.9722909545651, 0.9952884791278 };

        double through(const std::array<double, 4>& row, double x, QuarterTurn::State& s)
        {
            for (size_t i = 0; i < row.size(); ++i)
            {
                auto& m = s.memory[i];   // the last two in, the last two out
                const auto y = row[i] * row[i] * (x + m[3]) - m[1];
                m[1] = m[0];
                m[0] = x;
                m[3] = m[2];
                m[2] = y;
                x = y;
            }
            return x;
        }
    }

    double QuarterTurn::straight(double x, State& s) { return std::exchange(s.last, through(straightRow, x, s)); }
    double QuarterTurn::turned(double x, State& s)   { return through(turnedRow, x, s); }

    // BS.1770 prints coefficients for 48 kHz only. These analogue values give the same filters at
    // any rate.
    Biquad Biquad::kShelf(double sampleRate)
    {
        const double q = 0.7071752369554196;
        const auto k = std::tan(pi * 1681.974450955533 / sampleRate);
        const auto vh = std::pow(10.0, 3.999843853973347 / 20.0);
        const auto vb = std::pow(vh, 0.4996667741545416);
        return normalised(vh + vb * k / q + k * k, 2 * (k * k - vh), vh - vb * k / q + k * k,
                          1 + k / q + k * k, 2 * (k * k - 1), 1 - k / q + k * k);
    }

    Biquad Biquad::kHighPass(double sampleRate)
    {
        const double q = 0.5003270373238773;
        const auto k = std::tan(pi * 38.13547087602444 / sampleRate);
        const auto a0 = 1 + k / q + k * k;
        // The standard leaves the numerator at 1, -2, 1.
        return { 1.0, -2.0, 1.0, 2 * (k * k - 1) / a0, (1 - k / q + k * k) / a0 };
    }

    double Biquad::powerAt(double hz, double sampleRate) const
    {
        const auto z = std::polar(1.0, -2.0 * pi * juce::jmin(hz, sampleRate * 0.499) / sampleRate);
        return std::norm((b0 + b1 * z + b2 * z * z) / (1.0 + a1 * z + a2 * z * z));
    }

    //==============================================================================
    TruePeak::TruePeak()
    {
        for (int phase = 0; phase < 4; ++phase)
        {
            auto& c = coefficients[(size_t) phase];
            float sum = 0.0f;
            for (int k = 0; k < taps; ++k)
            {
                const auto t = k - delay + phase / 4.0;
                const auto sinc = std::abs(t) < 1.0e-9 ? 1.0 : std::sin(pi * t) / (pi * t);
                const auto window = 0.5 + 0.5 * std::cos(pi * t / (delay + 0.5));
                c[(size_t) k] = (float) (sinc * window);
                sum += c[(size_t) k];
            }
            for (auto& v : c)
                v /= sum;
        }
    }

    float TruePeak::process(float x)
    {
        // The history is stored twice so the newest 12 samples are always contiguous.
        pos = pos == 0 ? taps - 1 : pos - 1;
        history[(size_t) pos] = history[(size_t) (pos + taps)] = x;

        const auto* h = history.data() + pos;   // h[k] = x[n - k]
        auto peak = std::abs(h[delay]);
        for (size_t phase = 1; phase < 4; ++phase)
        {
            float sum = 0.0f;
            for (int k = 0; k < taps; ++k)
                sum += h[k] * coefficients[phase][(size_t) k];
            peak = juce::jmax(peak, std::abs(sum));
        }
        return peak;
    }
}
