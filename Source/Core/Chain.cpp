#include "Chain.h"
#include <algorithm>

namespace norm
{
    void Chain::prepare(double sampleRate, int channels)
    {
        rate = sampleRate;
        numChannels = juce::jlimit(1, 2, channels);
        const auto look = juce::roundToInt(0.005 * rate);
        latency = look + TruePeak::delay;

        for (auto& c : channel)
        {
            c.dry.assign((size_t) latency, 0.0f);
            c.wet.assign((size_t) latency, 0.0f);
        }
        limiter.prepare(look);
        upward.prepare(look);
        delayPos = 0;

        mixStep = (float) (1.0 / (0.020 * rate));
        blendStep = (float) (1.0 / (0.050 * rate));
        toneCrossovers.fill(0.0f);

        // Work everything out again for this rate.
        lowCutHz = highCutHz = attackMs = releaseMs = glueMs = glueLowCutHz = limiterReleaseMs = upwardReleaseMs = 0.0f;
        crossovers.fill(0.0f);
        mix = 0.0f;
        nextSeconds = -1.0;
        resetWet();
    }

    void Chain::LookAhead::prepare(int samples)
    {
        look = samples;
        minimum.assign((size_t) look + 3, {});
        average.assign((size_t) look, 1.0f);
        reset();
    }

    void Chain::LookAhead::reset()
    {
        std::fill(average.begin(), average.end(), 1.0f);
        averagePos = 0;
        averageSum = look;
        minimumHead = minimumSize = 0;
        held = 1.0f;
        clock = 0;
    }

    float Chain::LookAhead::next(float wanted, float top, float speed)
    {
        const auto size = minimum.size();
        while (minimumSize > 0 && minimum[(minimumHead + minimumSize - 1) % size].gain >= wanted)
            --minimumSize;
        minimum[(minimumHead + minimumSize++) % size] = { clock, wanted };
        if (minimum[minimumHead].time <= clock - (look + 2))
        {
            minimumHead = (minimumHead + 1) % size;
            --minimumSize;
        }
        ++clock;

        const auto smallest = minimum[minimumHead].gain;
        held = juce::jmin(smallest, held + speed * (top - held));
        if (std::abs(top - held) < 1.0e-5f)
            held = juce::jmin(top, smallest);
        averageSum += (double) held - average[(size_t) averagePos];
        average[(size_t) averagePos] = held;
        averagePos = (averagePos + 1) % look;
        return juce::jmin(top, (float) (averageSum / look));
    }

    void Chain::resetWet()
    {
        for (auto& c : channel)
        {
            c.lowCut = c.highCut = c.side = {};
            c.tone = {};
            c.turn = {};
            c.split = {};
            c.truePeak.reset();
            // Start from the dry signal, or fading in would dip through an empty delay line.
            c.wet = c.dry;
        }
        sideTurn = {};
        sideSplit = {};
        envelope.fill(0.0);
        bandGain.fill(1.0f);
        glueEnvelope = 0.0;
        glueGain = 1.0f;
        limiter.reset();
        upward.reset();
    }

    void Chain::configure(const Plan& plan)
    {
        if (plan.lowCutHz != lowCutHz || plan.highCutHz != highCutHz)
        {
            lowCutHz = plan.lowCutHz;
            highCutHz = plan.highCutHz;
            lowCut = Biquad::highPass(lowCutHz, rate);
            highCut = Biquad::lowPass(highCutHz, rate);
        }
        const auto speedOf = [this](float ms) { return 1.0 - std::exp(-1000.0 / (ms * rate)); };
        if (plan.bandAttackMs != attackMs)
            attack = speedOf(attackMs = plan.bandAttackMs);
        if (plan.bandReleaseMs != releaseMs)
            release = speedOf(releaseMs = plan.bandReleaseMs);
        if (plan.glueMs != glueMs)
            glueSpeed = speedOf(glueMs = plan.glueMs);
        if (plan.limiterReleaseMs != limiterReleaseMs)
            limiterRelease = (float) speedOf(limiterReleaseMs = plan.limiterReleaseMs);
        if (plan.upwardReleaseMs != upwardReleaseMs)
            upwardRelease = (float) speedOf(upwardReleaseMs = plan.upwardReleaseMs);
        if (plan.glueLowCutHz != glueLowCutHz)
            sideFilter = Biquad::highPass(glueLowCutHz = plan.glueLowCutHz, rate);
        if (plan.crossovers != crossovers)
        {
            crossovers = plan.crossovers;
            for (size_t i = 0; i < split.size(); ++i)
                split[i] = { Biquad::lowPass(crossovers[i], rate), Biquad::highPass(crossovers[i], rate), Biquad::allPass(crossovers[i], rate) };
        }
    }

    void Chain::process(float* const* data, int channels, int numSamples, double seconds, const Plan& plan, bool active)
    {
        if (channels < numChannels || latency == 0)
            return;

        if (active && mix == 0.0f)
        {
            resetWet();
            nextSeconds = -1.0;
        }
        configure(plan);
        if (! active && mix == 0.0f)
        {
            for (auto& r : bandReduction)
                r.store(0.0f, std::memory_order_relaxed);
            glueReduction.store(0.0f, std::memory_order_relaxed);
            lift.store(0.0f, std::memory_order_relaxed);
        }

        const auto mixDirection = active ? mixStep : -mixStep;
        for (int start = 0; start < numSamples;)
        {
            const auto n = juce::jmin(maxChunk, numSamples - start);
            float* chunk[2] = { data[0] + start, data[numChannels - 1] + start };

            float dry[2][maxChunk];
            for (int ch = 0; ch < numChannels; ++ch)
                std::copy_n(chunk[ch], n, dry[ch]);

            const auto wet = active || mix > 0.0f;
            const auto firstDelay = delayPos;
            if (wet)
            {
                const auto now = seconds < 0.0 ? -1.0 : seconds + start / rate;
                // A jump of the play head lands inside another track: no gain ramp there.
                const auto snap = now < 0.0 || std::abs(now - nextSeconds) > 0.05;
                nextSeconds = now < 0.0 ? -1.0 : now + n / rate;
                processChunk(chunk, n, plan, now < 0.0 ? -1 : plan.trackAt(now), snap);
            }

            for (int i = 0; i < n; ++i)
            {
                mix = juce::jlimit(0.0f, 1.0f, mix + mixDirection);
                const auto at = (size_t) ((firstDelay + i) % latency);
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    auto& line = channel[(size_t) ch].dry[at];
                    const auto delayed = line;
                    line = dry[ch][i];
                    chunk[ch][i] = ! wet || mix == 0.0f ? delayed
                                 : mix == 1.0f          ? chunk[ch][i]
                                                        : delayed + mix * (chunk[ch][i] - delayed);
                }
            }
            delayPos = (firstDelay + n) % latency;
            start += n;
        }
    }

    /** Linkwitz-Riley, 24 dB per octave. Each half also passes the all-pass of the crossover it skips, so the four bands
        add up to a flat response. */
    void Chain::splitBands(double x, SplitLine& line, std::array<double, numBands>& out) const
    {
        const auto lr = [&line, this](size_t which, double in, double& low, double& high)
        {
            const auto& f = split[which];
            auto& s = line.split[which];
            low = f.low.process(f.low.process(in, s.low[0]), s.low[1]);
            high = f.high.process(f.high.process(in, s.high[0]), s.high[1]);
        };
        double low, high;
        lr(1, x, low, high);
        lr(0, split[2].all.process(low, line.allLow), out[0], out[1]);
        lr(2, split[0].all.process(high, line.allHigh), out[2], out[3]);
    }

    void Chain::processChunk(float* const* data, int numSamples, const Plan& plan, int track, bool snap)
    {
        const auto* t = track >= 0 ? &plan.tracks[(size_t) track] : nullptr;

        const auto target = t != nullptr ? dbToGain(t->gainDb) : 1.0f;
        if (snap)
        {
            trackGain = trackGainTarget = target;
        }
        else if (target != trackGainTarget)
        {
            trackGainTarget = target;
            trackGainStep = (float) ((target - trackGain) / (0.050 * rate));
        }

        const auto shapedTarget = t == nullptr ? shaped : t->gainOnly ? 0.0f : 1.0f;
        const auto repairs = t != nullptr && std::any_of(t->monoShare.begin(), t->monoShare.end(), [](float x) { return x > 0.0f; });
        const auto turnedTarget = t == nullptr ? turned : repairs ? 1.0f : 0.0f;
        if (snap)
        {
            shaped = shapedTarget;
            turned = turnedTarget;
        }
        if (t != nullptr && plan.toneMatch && (t->toneDb != toneDb || crossovers != toneCrossovers))
            tone = toneFilters(toneCrossovers = crossovers, toneDb = t->toneDb, rate);

        // The split runs whenever something needs it, also outside the tracks, so its phase
        // shift does not come and go.
        const auto splits = plan.multiband || plan.monoRepair;
        double bands[numBands][2][maxChunk], raw[2][maxChunk], input[2][maxChunk], turnedAt[maxChunk];
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& c = channel[(size_t) ch];
            for (int i = 0; i < numSamples; ++i)
            {
                double x = raw[ch][i] = data[ch][i];
                if (plan.edgeFilters)
                    x = highCut.process(lowCut.process(x, c.lowCut), c.highCut);
                if (plan.toneMatch)
                    for (size_t b = 0; b < numBands; ++b)
                        x = tone[b].process(x, c.tone[b]);
                input[ch][i] = x;
            }
        }
        for (int i = 0; i < numSamples; ++i)
            turnedAt[i] = turned += juce::jlimit(-blendStep, blendStep, turnedTarget - turned);
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& c = channel[(size_t) ch];
            for (int i = 0; i < numSamples; ++i)
            {
                auto x = input[ch][i];
                if (! splits)
                {
                    bands[0][ch][i] = x;
                    continue;
                }
                if (plan.monoRepair)
                    x += turnedAt[i] * (QuarterTurn::straight(x, c.turn) - x);
                std::array<double, numBands> out;
                splitBands(x, c.split, out);
                for (size_t b = 0; b < numBands; ++b)
                    bands[b][ch][i] = out[b];
            }
        }
        if (plan.monoRepair && numChannels == 2)
        {
            // What cancels in mono is all in the side. A quarter turn later it goes into the middle, where it can no longer
            // cancel the side that is already there, and both channels get as much of it.
            for (int i = 0; i < numSamples; ++i)
            {
                std::array<double, numBands> side;
                splitBands(QuarterTurn::turned(0.5 * (input[0][i] - input[1][i]), sideTurn), sideSplit, side);
                if (! repairs)
                    continue;
                for (size_t b = 0; b < numBands; ++b)
                    for (auto* channelOfBand : { bands[b][0], bands[b][1] })
                        channelOfBand[i] = (channelOfBand[i] + turnedAt[i] * t->monoShare[b] * side[b]) * t->monoGain[b];
            }
        }

        std::array<float, numBands> from = bandGain, step {};
        if (plan.multiband)
        {
            for (size_t b = 0; b < numBands; ++b)
            {
                for (int i = 0; i < numSamples; ++i)
                {
                    double power = 0.0;
                    for (int ch = 0; ch < numChannels; ++ch)
                        power += bands[b][ch][i] * bands[b][ch][i];
                    power /= numChannels;
                    envelope[b] += (power > envelope[b] ? attack : release) * (power - envelope[b]);
                }
                float reduction = 0.0f;
                if (t != nullptr && ! t->gainOnly)
                {
                    const auto over = powerToDb(envelope[b]) - t->bands[b].thresholdDb;
                    if (over > 0.0f)
                        reduction = juce::jmin(plan.maxCompressionDb, over * (1.0f - 1.0f / t->bands[b].ratio));
                }
                bandGain[b] = dbToGain(-reduction);
                step[b] = (bandGain[b] - from[b]) / (float) numSamples;
                bandReduction[b].store(-reduction, std::memory_order_relaxed);
            }
        }
        else
        {
            bandGain.fill(1.0f);
            from.fill(1.0f);
            for (auto& r : bandReduction)
                r.store(0.0f, std::memory_order_relaxed);
        }

        // Put the bands together again.
        double mixed[2][maxChunk];
        for (int ch = 0; ch < numChannels; ++ch)
        {
            for (int i = 0; i < numSamples; ++i)
            {
                mixed[ch][i] = bands[0][ch][i];
                if (splits)
                {
                    mixed[ch][i] = 0.0;
                    for (size_t b = 0; b < numBands; ++b)
                        mixed[ch][i] += bands[b][ch][i] * (from[b] + step[b] * (float) (i + 1));
                }
            }
        }

        if (shaped != 1.0f || shapedTarget != 1.0f)
            for (int i = 0; i < numSamples; ++i)
            {
                shaped += juce::jlimit(-blendStep, blendStep, shapedTarget - shaped);
                for (int ch = 0; ch < numChannels; ++ch)
                    mixed[ch][i] = shaped == 0.0f ? raw[ch][i] : raw[ch][i] + shaped * (mixed[ch][i] - raw[ch][i]);
            }

        const auto glueFrom = glueGain;
        auto glueDb = 0.0f;
        if (plan.glue)
        {
            for (int i = 0; i < numSamples; ++i)
            {
                double power = 0.0;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const auto x = sideFilter.process(mixed[ch][i], channel[(size_t) ch].side);
                    power += x * x;
                }
                glueEnvelope += glueSpeed * (power / numChannels - glueEnvelope);
            }
            if (t != nullptr && ! t->gainOnly)
            {
                // Both compressors share the limit: together they never take more.
                const auto deepestBand = plan.multiband ? -gainToDb(*std::min_element(bandGain.begin(), bandGain.end())) : 0.0f;
                const auto over = juce::jmax(0.0f, powerToDb(glueEnvelope) - t->glueThresholdDb);
                glueDb = juce::jlimit(0.0f, juce::jmax(0.0f, plan.maxCompressionDb - deepestBand), over * (1.0f - 1.0f / plan.glueRatio));
            }
        }
        glueGain = dbToGain(-glueDb);
        const auto glueStep = (glueGain - glueFrom) / (float) numSamples;
        glueReduction.store(-glueDb, std::memory_order_relaxed);

        const auto ceiling = dbToGain(plan.ceilingDb);
        auto deepest = 1.0f, added = 1.0f;
        const auto liftDb = t != nullptr ? t->liftDb : 0.0f;
        const auto mostLift = liftDb > 0.0f ? dbToGain(liftDb) : 1.0f;
        const auto liftSlope = 1.0f - 1.0f / plan.upwardRatio;
        const auto fullLiftBelow = liftDb > 0.0f ? dbToGain(plan.ceilingDb - liftDb / liftSlope) : std::numeric_limits<float>::max();
        for (int i = 0; i < numSamples; ++i)
        {
            if (trackGain != trackGainTarget)
            {
                trackGain += trackGainStep;
                if ((trackGainStep >= 0.0f) == (trackGain >= trackGainTarget))
                    trackGain = trackGainTarget;
            }

            auto peak = 0.0f;
            const auto at = (size_t) ((delayPos + i) % latency);
            float delayed[2] {};
            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto& c = channel[(size_t) ch];
                const auto y = (float) (mixed[ch][i] * (glueFrom + glueStep * (float) (i + 1)) * trackGain);
                peak = juce::jmax(peak, c.truePeak.process(y));
                delayed[ch] = c.wet[at];
                c.wet[at] = y;
            }

            const auto gain = limiter.next(peak > ceiling ? ceiling / peak : 1.0f, 1.0f, limiterRelease);
            // Adds only the room left between this very peak and the ceiling, so the limiter gets nothing to do.
            const auto wantedLift = peak <= fullLiftBelow ? mostLift : peak >= ceiling ? 1.0f : std::pow(ceiling / peak, liftSlope);
            added = upward.next(wantedLift, mostLift, upwardRelease);
            deepest = juce::jmin(deepest, gain);
            for (int ch = 0; ch < numChannels; ++ch)
                data[ch][i] = delayed[ch] * gain * added;
        }

        lift.store(added > 1.0001f ? gainToDb(added) : 0.0f, std::memory_order_relaxed);
        const auto db = deepest < 0.9999f ? gainToDb(deepest) : 0.0f;
        auto previous = limiterReduction.load(std::memory_order_relaxed);
        while (db < previous && ! limiterReduction.compare_exchange_weak(previous, db, std::memory_order_relaxed)) {}
    }
}
