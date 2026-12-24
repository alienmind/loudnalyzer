// LoudnalyzerTests: runs the real plugin (processor and editor) with a fake host.
//
// Usage: LoudnalyzerTests                      all checks, exit code 1 when one fails
//        LoudnalyzerTests <section>            one of: meters album mono dsp editing split advanced advice ai
//        LoudnalyzerTests --snapshot <out.png> [0-2] [listen | split | advanced | empty | small | help page] draws the editor with a made-up album

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Core/Splitter.h"

#include <cstdlib>
#include <functional>
#include <iostream>
#include <new>

using namespace norm;

// Counts allocations on the thread that asks for it, to prove processBlock makes none.
static thread_local bool countAllocations = false;
static thread_local int allocations = 0;

void* operator new(std::size_t size)
{
    if (countAllocations)
        ++allocations;
    if (auto* p = std::malloc(size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace
{
    int failures = 0;

    void check(bool ok, const juce::String& what)
    {
        std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
        if (! ok)
            ++failures;
    }

    void checkNear(double value, double expected, double tolerance, const juce::String& what)
    {
        check(std::abs(value - expected) <= tolerance,
              what + ": " + juce::String(value, 2) + " (expected " + juce::String(expected, 2) + " +-" + juce::String(tolerance, 2) + ")");
    }

    struct FakeHost : juce::AudioPlayHead
    {
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setIsPlaying(playing);
            if (hasTimeline)
                info.setTimeInSamples(position);
            return info;
        }
        juce::int64 position = 0;
        bool playing = true, hasTimeline = true;
    };

    using Audio = juce::AudioBuffer<float>;

    /** Plays a part of the timeline through the plugin, in blocks of changing size. */
    Audio play(LoudnalyzerProcessor& p, const Audio& in, int from = 0, int to = -1, bool stopAfter = true)
    {
        if (to < 0)
            to = in.getNumSamples();
        FakeHost host;
        p.setPlayHead(&host);
        Audio out(in.getNumChannels(), to - from);
        juce::MidiBuffer midi;
        juce::Random random(1);
        Audio block(in.getNumChannels(), 1024);
        for (int at = from; at < to;)
        {
            const auto n = juce::jmin(1 + random.nextInt(1024), to - at);
            Audio part(block.getArrayOfWritePointers(), in.getNumChannels(), n);
            for (int ch = 0; ch < in.getNumChannels(); ++ch)
                part.copyFrom(ch, 0, in, ch, at, n);
            host.position = at;
            countAllocations = true;
            p.processBlock(part, midi);
            countAllocations = false;
            for (int ch = 0; ch < in.getNumChannels(); ++ch)
                out.copyFrom(ch, at - from, part, ch, 0, n);
            at += n;
        }
        if (stopAfter)
        {
            host.playing = false;
            Audio rest(block.getArrayOfWritePointers(), in.getNumChannels(), 64);
            rest.clear();
            p.processBlock(rest, midi);
        }
        p.setPlayHead(nullptr);
        p.update(true);
        return out;
    }

    void set(LoudnalyzerProcessor& p, const char* id, float value)
    {
        auto* parameter = p.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        p.update(true);
    }

    std::unique_ptr<LoudnalyzerProcessor> makePlugin(double rate, int channels = 2)
    {
        auto p = std::make_unique<LoudnalyzerProcessor>();
        juce::AudioProcessor::BusesLayout layout;
        const auto channelSet = channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        layout.inputBuses.add(channelSet);
        layout.outputBuses.add(channelSet);
        p->setBusesLayout(layout);
        p->setRateAndBufferSizeDetails(rate, 1024);
        p->prepareToPlay(rate, 1024);
        return p;
    }

    Audio sine(double rate, double seconds, double hz, float gain, int channels = 2, double phase = 0.0)
    {
        Audio a(channels, (int) (rate * seconds));
        for (int i = 0; i < a.getNumSamples(); ++i)
            for (int ch = 0; ch < channels; ++ch)
                a.setSample(ch, i, gain * (float) std::sin(juce::MathConstants<double>::twoPi * hz * i / rate + phase));
        return a;
    }

    /** Adds something like music: pink noise that swells every few seconds, plus extra bass. */
    void addTrack(Audio& a, double rate, double from, double length, float gain, float bassGain, int seed)
    {
        juce::Random random(seed);
        const auto bass = Biquad::lowPass(110.0, rate);
        float pink[2][3] {};
        Biquad::State bassState[2];
        for (int i = 0; i < (int) (length * rate); ++i)
        {
            const auto t = i / rate;
            const auto fade = juce::jmin(1.0, t / 0.5, (length - t) / 0.5);
            const auto swell = 0.65 + 0.35 * std::sin(juce::MathConstants<double>::twoPi * t / 7.0);
            for (int ch = 0; ch < a.getNumChannels(); ++ch)
            {
                const auto white = random.nextFloat() * 2.0f - 1.0f;
                auto* s = pink[ch];
                s[0] = 0.99765f * s[0] + white * 0.0990460f;
                s[1] = 0.96300f * s[1] + white * 0.2965164f;
                s[2] = 0.57000f * s[2] + white * 1.0526913f;
                const auto x = (s[0] + s[1] + s[2] + white * 0.1848f) * 0.1f;
                const auto y = x + bassGain * bass.process(x, bassState[ch]);
                a.addSample(ch, (int) (from * rate) + i, (float) (y * gain * fade * swell));
            }
        }
    }

    /** Three tracks: a quiet one, a loud one, and one with too much bass. 70 seconds. */
    Audio makeAlbum(double rate, int channels = 2)
    {
        Audio a(channels, (int) (70.0 * rate));
        a.clear();
        addTrack(a, rate, 1.0, 20.0, 0.20f, 0.0f, 11);
        addTrack(a, rate, 24.0, 20.0, 0.60f, 0.0f, 22);
        addTrack(a, rate, 47.0, 20.0, 0.25f, 2.0f, 33);
        return a;
    }

    float gainInDb(const Audio& in, const Audio& out, int latency, double rate, double from, double to)
    {
        double a = 0, b = 0;
        for (int i = (int) (from * rate); i < (int) (to * rate); ++i)
        {
            a += in.getSample(0, i) * in.getSample(0, i);
            b += out.getSample(0, i + latency) * out.getSample(0, i + latency);
        }
        return powerToDb(b) - powerToDb(a);
    }

    void testMeters()
    {
        std::cout << "Meters" << std::endl;
        for (auto rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            auto p = makePlugin(rate);
            // BS.1770: a 997 Hz sine at 0 dBFS in one channel reads -3.01, in both 0.
            play(*p, sine(rate, 10.0, 997.0, dbToGain(-20.0f)));
            const auto view = p->getView();
            check(view->album.tracks.size() == 1, juce::String(rate) + " Hz: one track");
            if (view->album.tracks.empty())
                continue;
            const auto& t = view->album.tracks[0].stats;
            checkNear(t.lufs, -20.0, 0.1, "sine -20 dBFS, LUFS");
            checkNear(t.range, 0.0, 0.1, "LRA of a steady sine");
            checkNear(powerToDb(t.spectrum[17] + t.spectrum[16] + t.spectrum[18]), -23.01, 0.1, "third octaves around 1 kHz");
            checkNear(t.correlation, 1.0, 0.001, "correlation");
        }

        auto p = makePlugin(48000.0, 1);
        play(*p, sine(48000.0, 10.0, 997.0, dbToGain(-20.0f), 1));
        checkNear(p->getView()->album.tracks[0].stats.lufs, -23.01, 0.1, "mono sine, LUFS");

        // At a quarter of the rate and 45 degrees every sample is 3 dB below the real peak.
        p = makePlugin(48000.0);
        play(*p, sine(48000.0, 5.0, 12000.0, 0.5f, 2, juce::MathConstants<double>::pi / 4.0));
        checkNear(p->getView()->album.tracks[0].stats.truePeakDb, -6.02, 0.3, "true peak between the samples");

        // EBU Tech 3341 case 3: 10 s at -36, 60 s at -23, 10 s at -36 reads -23. The gate drops the quiet parts.
        auto gated = sine(48000.0, 80.0, 1000.0, 1.0f);
        gated.applyGain(0, 480000, dbToGain(-36.0f));
        gated.applyGain(480000, 2880000, dbToGain(-23.0f));
        gated.applyGain(3360000, 480000, dbToGain(-36.0f));
        p = makePlugin(48000.0);
        play(*p, gated);
        checkNear(p->getView()->album.tracks[0].stats.lufs, -23.0, 0.1, "EBU 3341 case 3, gated LUFS");

        // EBU Tech 3342 case 1: 20 s at -20, 20 s at -30 reads LRA 10.
        auto ranged = sine(48000.0, 40.0, 1000.0, 1.0f);
        ranged.applyGain(0, 960000, dbToGain(-20.0f));
        ranged.applyGain(960000, 960000, dbToGain(-30.0f));
        p = makePlugin(48000.0);
        play(*p, ranged);
        checkNear(p->getView()->album.tracks[0].stats.range, 10.0, 1.0, "EBU 3342 case 1, LRA");
    }

    void testAlbum(double rate, int channels)
    {
        std::cout << "Album at " << rate << " Hz, " << channels << " ch" << std::endl;
        const auto album = makeAlbum(rate, channels);
        auto p = makePlugin(rate, channels);
        const auto latency = p->getLatencySamples();

        allocations = 0;
        const auto measured = play(*p, album);
        auto same = true;
        for (int ch = 0; ch < channels; ++ch)
            for (int i = latency; i < album.getNumSamples(); ++i)
                same = same && measured.getSample(ch, i) == album.getSample(ch, i - latency);
        check(same, "Measure leaves the audio bit for bit the same");

        auto view = p->getView();
        const auto tracks = view->album.tracks;
        check(tracks.size() == 3, "3 tracks found: " + juce::String((int) tracks.size()));
        if (tracks.size() != 3)
            return;
        checkNear(tracks[1].stats.start, 24.0, 0.2, "start of track 2");
        checkNear(tracks[1].stats.end, 44.0, 0.2, "end of track 2");
        check(tracks[0].stats.cutAfter > 21.0 && tracks[0].stats.cutAfter < 24.0, "cut lies in the gap");
        check(tracks[0].wantedGainDb > tracks[1].wantedGainDb + 6.0f, "the quiet track is raised more than the loud one");
        check(tracks[2].againstAlbumDb[0] > 2.0f, "track 3 stands out in the low band: " + juce::String(tracks[2].againstAlbumDb[0], 1));
        check(tracks[2].reductionDb[0] < tracks[0].reductionDb[0] - 0.5f, "track 3 gets more low band compression: "
              + juce::String(tracks[2].reductionDb[0], 2) + " against " + juce::String(tracks[0].reductionDb[0], 2));

        set(*p, LoudnalyzerProcessor::targetId, -20.0f);
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        play(*p, album);
        view = p->getView();
        for (size_t i = 0; i < 3; ++i)
        {
            checkNear(view->results[i].lufs, view->album.tracks[i].expectedLufs, 0.5, "track " + juce::String((int) i + 1) + " after, LUFS as expected");
            check(view->results[i].truePeakDb <= -0.9f, "track " + juce::String((int) i + 1) + " after, peak under the ceiling: " + juce::String(view->results[i].truePeakDb, 2));
        }
        check(allocations == 0, "no allocation in processBlock: " + juce::String(allocations));

        // Compressor on: how far the level inside a track moves. The low cut is off, because the
        // random rumble it removes would hide the answer.
        set(*p, LoudnalyzerProcessor::edgeId, 0.0f);
        const auto compressed = play(*p, album);
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& t = tracks[i];
            auto low = 100.0f, high = -100.0f;
            for (auto s = t.stats.start + 1.0; s + 2.0 < t.stats.end; s += 1.0)
            {
                const auto g = gainInDb(album, compressed, latency, rate, s, s + 1.0);
                low = juce::jmin(low, g);
                high = juce::jmax(high, g);
            }
            check(high - low <= 2.0f, "track " + juce::String((int) i + 1) + " compressed, level moves by " + juce::String(high - low, 2) + " dB, at most 2");
        }

        // Glue on top: still no more than Max compression, and still the loudness that was promised.
        set(*p, LoudnalyzerProcessor::glueId, 1.0f);
        const auto glued = play(*p, album);
        view = p->getView();
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& t = view->album.tracks[i];
            const auto name = "track " + juce::String((int) i + 1) + " with glue, ";
            auto low = 100.0f, high = -100.0f;
            for (auto s = t.stats.start + 1.0; s + 2.0 < t.stats.end; s += 1.0)
            {
                const auto g = gainInDb(album, glued, latency, rate, s, s + 1.0);
                low = juce::jmin(low, g);
                high = juce::jmax(high, g);
            }
            // In track 3 the low band already takes all that Max compression allows, so glue must stay out.
            if (i < 2)
                check(t.glueDb < -0.1f, name + "works: " + juce::String(t.glueDb, 2) + " dB on average");
            else
                check(t.glueDb > -0.05f, name + "the low band has used up the limit: " + juce::String(t.glueDb, 2) + " dB");
            check(high - low <= 2.0f && low >= t.gainDb - 2.05f && high <= t.gainDb + 0.05f, name + "level moves by " + juce::String(high - low, 2) + " dB, at most 2");
            checkNear(view->results[i].lufs, t.expectedLufs, 0.5, name + "LUFS as expected");
            check(view->results[i].truePeakDb <= -0.9f, name + "peak under the ceiling: " + juce::String(view->results[i].truePeakDb, 2));
        }
        check(allocations == 0, "no allocation in processBlock with glue: " + juce::String(allocations));
        set(*p, LoudnalyzerProcessor::compressionId, 6.0f);
        const auto freed = p->getView()->album.tracks[2].glueDb;
        check(freed < -0.1f, "a higher limit lets glue work on track 3 too: " + juce::String(freed, 2) + " dB");
        set(*p, LoudnalyzerProcessor::compressionId, 2.0f);
        set(*p, LoudnalyzerProcessor::glueId, 0.0f);

        // Without filters and compressor the gain is one number from the first to the last note.
        set(*p, LoudnalyzerProcessor::multibandId, 0.0f);
        const auto plain = play(*p, album);
        view = p->getView();
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& t = view->album.tracks[i];
            auto worst = 0.0f;
            for (auto s = t.stats.start; s + 1.0 < t.stats.end; s += 1.0)
                worst = juce::jmax(worst, std::abs(gainInDb(album, plain, latency, rate, s, s + 1.0) - t.gainDb));
            check(worst < 0.01f, "track " + juce::String((int) i + 1) + " keeps one gain, largest change " + juce::String(worst, 4) + " dB");
        }
    }

    void testSplitIsFlat()
    {
        std::cout << "Band split" << std::endl;
        Plan plan;
        plan.numTracks = 1;
        plan.tracks[0].from = 0.0;
        plan.tracks[0].to = 1000.0;
        for (auto& b : plan.tracks[0].bands)
            b.thresholdDb = 100.0f;
        plan.multiband = true;
        for (auto hz : { 40.0, 150.0, 400.0, 800.0, 2000.0, 4500.0, 12000.0 })
        {
            Chain chain;
            chain.prepare(48000.0, 2);
            auto a = sine(48000.0, 2.0, hz, 0.25f);
            chain.process(a.getArrayOfWritePointers(), 2, a.getNumSamples(), 0.0, plan, true);
            checkNear(gainToDb(a.getRMSLevel(0, 48000, 48000)), -12.04 - 3.01, 0.05, juce::String(hz) + " Hz through the split, dB");
        }
    }

    void testLimiter()
    {
        std::cout << "Safety limiter" << std::endl;
        Plan plan;
        plan.numTracks = 1;
        plan.tracks[0].from = 0.0;
        plan.tracks[0].to = 1000.0;
        plan.tracks[0].gainDb = 9.0f;
        Chain chain;
        chain.prepare(48000.0, 2);
        juce::Random random(5);
        Audio a(2, 96000);
        for (int i = 0; i < a.getNumSamples(); ++i)
            for (int ch = 0; ch < 2; ++ch)
                a.setSample(ch, i, (random.nextFloat() * 2.0f - 1.0f) * (i % 9000 < 40 ? 1.0f : 0.2f));
        chain.process(a.getArrayOfWritePointers(), 2, a.getNumSamples(), 0.0, plan, true);
        TruePeak meter;
        auto peak = 0.0f;
        // From 0.1 s: the first 20 ms are the fade from the untouched signal.
        for (int i = 4800; i < a.getNumSamples(); ++i)
            peak = juce::jmax(peak, meter.process(a.getSample(0, i)));
        check(gainToDb(peak) <= -0.9f, "bursts pushed 8 dB over stay under -1 dBTP: " + juce::String(gainToDb(peak), 2));
        check(chain.takeLimiterReduction() < -6.0f, "and the limiter says so");
    }

    void testEditing()
    {
        std::cout << "Order, joins, trims, state" << std::endl;
        constexpr double rate = 48000.0;
        const auto album = makeAlbum(rate);
        auto p = makePlugin(rate);
        play(*p, album);
        const auto straight = p->getView()->album.tracks;

        auto q = makePlugin(rate);
        play(*q, album, (int) (45.5 * rate));
        play(*q, album, 0, (int) (45.5 * rate));
        const auto jumped = q->getView()->album.tracks;
        check(jumped.size() == 3, "measured in another order: 3 tracks");
        if (jumped.size() == 3)
            checkNear(jumped[2].stats.lufs, straight[2].stats.lufs, 0.05, "and the same loudness");

        p->joinWithNext(straight[0].stats);
        check(p->getView()->album.tracks.size() == 2, "join gives 2 tracks");
        p->splitAgain(p->getView()->album.tracks[0].stats);
        check(p->getView()->album.tracks.size() == 3, "split gives 3 again");

        set(*p, LoudnalyzerProcessor::targetId, -24.0f);
        const auto before = p->getView()->album.tracks[1].gainDb;
        p->setTrim(straight[1].stats, 1.5f);
        checkNear(p->getView()->album.tracks[1].gainDb - before, 1.5, 0.01, "trim adds to the gain");
        p->setTrim(straight[1].stats, 6.0f);
        set(*p, LoudnalyzerProcessor::targetId, -8.0f);
        const auto& pushed = p->getView()->album.tracks[1];
        check(pushed.gainDb <= pushed.maxGainDb && pushed.limitedByPeak, "no trim or target goes over the ceiling");

        set(*p, LoudnalyzerProcessor::equalId, 1.0f);
        auto view = p->getView();
        p->setTrim(straight[1].stats, 0.0f);
        view = p->getView();
        for (const auto& t : view->album.tracks)
            checkNear(t.expectedLufs, view->album.commonLufs, 0.05, "Equal tracks: expected LUFS");

        p->setTrim(straight[1].stats, -1.0f);
        const auto saved = p->getView();
        juce::MemoryBlock state;
        p->getStateInformation(state);
        std::cout << "  state of a 70 s album: " << state.getSize() / 1024 << " KB" << std::endl;
        auto r = makePlugin(rate);
        r->setStateInformation(state.getData(), (int) state.getSize());
        const auto restored = r->getView();
        check(restored->album.tracks.size() == 3, "state restores the tracks");
        if (restored->album.tracks.size() == 3)
            for (size_t i = 0; i < 3; ++i)
                checkNear(restored->album.tracks[i].gainDb, saved->album.tracks[i].gainDb, 0.03, "restored gain");

        r->setStateInformation(state.getData(), (int) state.getSize() / 2);
        r->setStateInformation("nonsense", 8);
        check(true, "broken state does not crash");

        p->clearAlbum();
        check(p->getView()->album.tracks.empty(), "clear");
    }

    void testProfiles()
    {
        std::cout << "Profiles" << std::endl;
        const auto find = [](const juce::String& id)
        {
            for (int i = 0; i < norm::numProfiles; ++i)
                if (id == norm::profiles[i].id)
                    return i;
            return -1;
        };
        const auto value = [](LoudnalyzerProcessor& p, const char* id) { return p.parameters.getRawParameterValue(id)->load(); };
        auto p = makePlugin(48000.0);
        check(p->getProfile() == find("streaming"), "a new plugin is set for all streaming services");

        auto allReached = true;
        for (int i = 0; i < norm::numProfiles; ++i)
        {
            p->setProfile(i);
            allReached = allReached && p->getProfile() == i
                      && std::abs(value(*p, LoudnalyzerProcessor::targetId) - norm::profiles[i].targetLufs) < 0.01f
                      && std::abs(value(*p, LoudnalyzerProcessor::ceilingId) - norm::profiles[i].ceilingDb) < 0.01f;
        }
        check(allReached, "every profile sets its target and ceiling, and stays chosen");

        const auto reload = [&]
        {
            juce::MemoryBlock state;
            p->getStateInformation(state);
            auto q = makePlugin(48000.0);
            q->setStateInformation(state.getData(), (int) state.getSize());
            return q->getProfile();
        };
        p->setProfile(find("tidal"));
        check(reload() == find("tidal"), "the project remembers it, also when others share its numbers");
        set(*p, LoudnalyzerProcessor::targetId, -13.0f);
        check(p->getProfile() == -1 && reload() == -1, "changed by hand: custom");
    }

    void testAdvice()
    {
        std::cout << "Recommendations" << std::endl;
        constexpr double rate = 48000.0;
        auto album = makeAlbum(rate);
        // Two short hits in track 1, far over the rest.
        for (auto at : { 8.0, 15.0 })
            for (int i = 0; i < 480; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    album.addSample(ch, (int) (at * rate) + i, 0.6f * (float) std::sin(i * 0.13));
        auto p = makePlugin(rate);
        play(*p, album);
        const auto view = p->getView();
        const auto& tracks = view->album.tracks;
        check(tracks.size() == 3, "3 tracks");
        if (tracks.size() != 3)
            return;
        for (size_t i = 0; i < 3; ++i)
            for (const auto& a : tracks[i].advice)
                std::cout << "    " << i + 1 << ": " << a.action << ". " << a.why << std::endl;

        const auto peaks = tracks[0].advice.front();
        check(peaks.action.startsWith("Turn down 2 peaks") && peaks.action.contains("0:07") && peaks.action.contains("0:14")
                  && peaks.action.contains("into the track") && peaks.why.contains("timeline: 0:"),
              "track 1: names both peaks, counted from its start");
        const auto& bass = tracks[2].advice;
        check(std::any_of(bass.begin(), bass.end(), [](const Advice& a) { return a.action.startsWith("Cut") && a.why.startsWith("Low band") && a.why.contains("above track"); }),
              "track 3: too much low end, compared with another track");

        const auto mentions = [](const Proposal& t, const char* words)
        {
            return std::any_of(t.advice.begin(), t.advice.end(), [&](const Advice& a) { return (a.action + a.why).contains(words); });
        };
        auto q = makePlugin(rate);
        play(*q, album, 0, (int) (60.0 * rate), false);
        const auto during = q->getView();
        check(during->listening && during->album.tracks.size() == 3, "playing: the album is still coming in");
        if (during->album.tracks.size() == 3)
        {
            const auto& t = during->album.tracks;
            check(mentions(t[0], "Turn down 2 peaks"), "a finished track gets its own advice at once");
            check(mentions(t[2], "Listening") && t[2].advice.size() == 1, "the track that plays gets none yet");
            check(! mentions(t[0], "for this album") && ! mentions(t[1], "for this album"), "nothing is compared with half an album");
        }
        play(*q, album, 0, (int) (60.0 * rate));
        check(! q->getView()->listening && mentions(q->getView()->album.tracks.back(), "from start to end"), "stopped inside a track: says so");
        check(! mentions(tracks[0], "from start to end") && ! mentions(tracks[2], "from start to end"), "played whole: does not");

        const auto facts = juce::JSON::parse(ai::makeFacts(view->album, Settings()));
        check(facts["tracks"].size() == 3 && (int) facts["tracks"][2]["track"] == 3, "facts for the AI are valid JSON");
        checkNear((double) facts["tracks"][1]["lufs"], tracks[1].stats.lufs, 0.06, "facts carry the loudness");
        std::cout << "  facts: " << ai::makeFacts(view->album, Settings()).length() << " characters" << std::endl;
        check(ai::systemPrompt().contains("mastering engineer"), "the prompt is embedded");
    }

    /** Answers one HTTP request on this computer and keeps what it was sent. */
    struct FakeService : juce::Thread
    {
        FakeService(juce::String statusLine, juce::String body) : juce::Thread("fake AI"), status(std::move(statusLine)), reply(std::move(body))
        {
            listener.createListener(0, "127.0.0.1");
            startThread();
        }
        ~FakeService() override { listener.close(); stopThread(3000); }

        void run() override
        {
            std::unique_ptr<juce::StreamingSocket> s(listener.waitForNextConnection());
            if (s == nullptr)
                return;
            juce::MemoryOutputStream in;
            char buffer[4096];
            const auto complete = [&in]
            {
                const auto text = in.toString();
                const auto length = text.fromFirstOccurrenceOf("Content-Length: ", false, true).getIntValue();
                return text.contains("\r\n\r\n") && text.fromFirstOccurrenceOf("\r\n\r\n", false, false).getNumBytesAsUTF8() >= (size_t) length;
            };
            while (! complete() && s->waitUntilReady(true, 3000) == 1)
            {
                const auto n = s->read(buffer, sizeof(buffer), false);
                if (n <= 0)
                    break;
                in.write(buffer, (size_t) n);
            }
            received = in.toString();
            const juce::String out = "HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nLocation: http://127.0.0.1:1/\r\nContent-Length: "
                                   + juce::String((int) reply.getNumBytesAsUTF8()) + "\r\nConnection: close\r\n\r\n" + reply;
            s->write(out.toRawUTF8(), (int) out.getNumBytesAsUTF8());
            s->waitUntilReady(true, 2000);
        }

        juce::String url() const { return "http://127.0.0.1:" + juce::String(listener.getBoundPort()) + "/v1/"; }

        juce::StreamingSocket listener;
        juce::String status, reply, received;
    };

    void testEngineer()
    {
        std::cout << "AI engineer" << std::endl;
        const auto ask = [](const juce::String& url, juce::String& text, juce::String& error)
        {
            ai::Client client;
            juce::WaitableEvent finished;
            client.ask({ url, "test-model", "secret-key" }, "system text", "prompt \"text\"", [&](const juce::String& t, const juce::String& e)
            {
                text = t;
                error = e;
                finished.signal();
            });
            return finished.wait(10000);
        };

        juce::String text, error;
        {
            FakeService service("200 OK", R"({"choices":[{"message":{"role":"assistant","content":"hello"}}]})");
            check(ask(service.url(), text, error) && text == "hello" && error.isEmpty(), "gets the answer: " + text + error);
            service.waitForThreadToExit(3000);
            check(service.received.startsWith("POST /v1/chat/completions "), "right address");
            check(service.received.contains("Authorization: Bearer secret-key"), "sends the key");
            const auto body = juce::JSON::parse(service.received.fromFirstOccurrenceOf("\r\n\r\n", false, false));
            check(body["model"] == "test-model" && body["messages"][1]["content"] == "prompt \"text\"", "right body");
        }
        {
            FakeService service("401 Unauthorized", R"({"error":"bad key secret-key"})");
            ask(service.url(), text, error);
            check(error.contains("401") && ! error.contains("secret"), "wrong key: " + error);
        }
        {
            FakeService service("302 Found", "{}");
            ask(service.url(), text, error);
            check(error.contains("302"), "does not follow a redirect: " + error);
        }
        {
            FakeService service("200 OK", R"({"data":[{"id":"models/chat-b"},{"id":"chat-a"},{"id":"text-embedding-1"}]})");
            ai::Client client;
            juce::WaitableEvent finished;
            juce::StringArray models;
            client.listModels({ service.url(), {}, "k" }, [&](const juce::StringArray& m, const juce::String&) { models = m; finished.signal(); });
            finished.wait(10000);
            check(models.joinIntoString(",") == "chat-a,chat-b", "model list: " + models.joinIntoString(","));
        }
        {
            // A service that never answers: closing the plugin must not wait for the timeout.
            juce::StreamingSocket silent;
            silent.createListener(0, "127.0.0.1");
            const auto start = juce::Time::getMillisecondCounter();
            {
                ai::Client client;
                client.ask({ "http://127.0.0.1:" + juce::String(silent.getBoundPort()), "m", "k" }, "s", "p", [](const juce::String&, const juce::String&) {});
                juce::Thread::sleep(500);
            }
            const auto took = juce::Time::getMillisecondCounter() - start;
            check(took < 3000, "stops while waiting, after " + juce::String(took) + " ms");
        }

        check(ai::isAllowedUrl("https://api.openai.com/v1") && ai::isAllowedUrl("http://localhost:11434/v1"), "https and localhost allowed");
        check(! ai::isAllowedUrl("http://example.com/v1") && ! ai::isAllowedUrl("http://localhost.example.com") && ! ai::isAllowedUrl("http://localhost@example.com"),
              "the key never goes out over plain http");

        ai::Notes notes;
        const juce::String good = "Sure!\n```json\n{\"album\":\"Fine.\",\"tracks\":[{\"track\":2,\"advice\":[{\"priority\":\"high\",\"where\":\"0:12\","
                                  "\"action\":\"Cut 2 dB at 80 Hz\",\"why\":\"w\"},{\"action\":5}]},{\"track\":9,\"advice\":[{\"action\":\"x\"}]}]}\n```";
        check(ai::parseNotes(good, 3, notes) && notes.tracks.size() == 3 && notes.tracks[1].size() == 1 && notes.tracks[0].empty()
                  && notes.tracks[1][0].priority == Priority::high && notes.album == "Fine.", "reads a reply, drops the malformed parts");
        check(! ai::parseNotes("I cannot do that", 3, notes) && ! ai::parseNotes("{\"tracks\":[]}", 3, notes) && notes.tracks.size() == 3,
              "a useless reply changes nothing");

        const auto file = juce::File::createTempFile("json");
        const ai::AccountStore store(file);
        check(store.save({ "https://example.com/v1", "m", "secret-key" }), "saves the account");
        const auto loaded = store.load();
        check(loaded.key == "secret-key" && loaded.model == "m" && loaded.baseUrl == "https://example.com/v1", "and reads it back");
       #if JUCE_WINDOWS
        check(! file.loadFileAsString().contains("secret-key"), "the key is not readable in the file");
       #endif
        file.deleteFile();
    }

    void testScope()
    {
        std::cout << "Stereo field and levels" << std::endl;
        Scope scope;
        scope.prepare(48000.0);
        auto a = sine(48000.0, 1.0, 1000.0, 0.5f);
        a.applyGain(1, 0, a.getNumSamples(), 0.5f);
        for (int at = 0; at + 480 <= a.getNumSamples(); at += 480)
        {
            const float* data[] = { a.getReadPointer(0, at), a.getReadPointer(1, at) };
            scope.push(data, 2, 480);
        }
        checkNear(gainToDb(scope.takePeak(0)), -6.02, 0.05, "left peak");
        checkNear(gainToDb(scope.takePeak(1)), -12.04, 0.05, "right peak");
        checkNear(powerToDb(scope.getMeanSquare(0)), -9.03, 0.4, "left RMS");
        Scope::Point p;
        auto count = 0, wrong = 0;
        while (scope.pop(p))
        {
            ++count;
            wrong += std::abs(p.right - 0.5f * p.left) > 1.0e-5f ? 1 : 0;
        }
        check(count > 4000 && wrong == 0, "points keep left and right together: " + juce::String(count));
        check(scope.takePeak(0) == 0.0f, "a peak is reported once");
    }

    void writeWav(const juce::File& file, const Audio& a, double rate, int bits, int from = 0, int to = -1)
    {
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(new juce::FileOutputStream(file), rate, (unsigned) a.getNumChannels(), bits, {}, 0));
        writer->writeFromAudioSampleBuffer(a, from, (to < 0 ? a.getNumSamples() : to) - from);
    }

    void testSplitExport()
    {
        std::cout << "Split export" << std::endl;
        constexpr double rate = 48000.0;
        const auto album = makeAlbum(rate);
        const auto folder = juce::File::createTempFile("split");
        folder.createDirectory();
        const auto always = [](float) { return true; };
        const auto read = [](const juce::File& f)
        {
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(f), true));
            Audio a((int) reader->numChannels, (int) reader->lengthInSamples);
            reader->read(&a, 0, a.getNumSamples(), 0, true, true);
            return a;
        };
        /** The song file must be a part of the export, sample for sample. */
        const auto isCopy = [&](const SplitSong& s)
        {
            const auto source = read(s.source), song = read(s.file);
            const auto at = (int) std::llround(s.start * rate);
            if (at + song.getNumSamples() > source.getNumSamples())
                return false;
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < song.getNumSamples(); ++i)
                    if (song.getSample(ch, i) != source.getSample(ch, at + i))
                        return false;
            return true;
        };

        auto p = makePlugin(rate);
        play(*p, album);
        p->joinWithNext(p->getView()->album.tracks[0].stats);
        const auto known = [&p]
        {
            KnownAlbum k;
            for (const auto& t : p->getView()->album.tracks)
                k.tracks.push_back(t.stats);
            k.loudness = p->getView()->loudness;
            return k;
        }();
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        const auto corrected = play(*p, album);

        for (auto bits : { 16, 24, 32 })
        {
            const auto file = folder.getChildFile("album " + juce::String(bits) + ".wav");
            writeWav(file, corrected, rate, bits);
            const auto r = splitExport({ file }, {}, Settings(), always);
            check(r.error.isEmpty() && r.songs.size() == 3 && ! r.followsTable, juce::String(bits) + " bit, nothing known: 3 songs by silence " + r.error);
            check(std::all_of(r.songs.begin(), r.songs.end(), isCopy), "copied sample for sample");
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(r.songs.front().file), true));
            check((int) reader->bitsPerSample == bits && reader->sampleRate == rate, "same bit depth and rate");
        }

        // From 10.35 s on the timeline: inside the first song, and not on a whole second.
        const auto file = folder.getChildFile("part.wav");
        writeWav(file, corrected, rate, 24, (int) (10.35 * rate));
        const auto r = splitExport({ file }, known, Settings(), always);
        check(r.error.isEmpty() && r.followsTable && r.songs.size() == 2, "with the table: the joined songs stay one");
        if (r.songs.size() == 2)
        {
            check(! r.songs[0].whole && r.songs[1].whole, "says that the first is not complete");
            check(r.songs[1].number == 2 && r.songs[1].file.getFileName() == "02 - part.wav", "named " + r.songs[1].file.getFileName());
            checkNear(r.songs[1].start, 47.0 - 10.35, 0.25, "start of the song in the file");
            checkNear(r.songs[1].end, 67.0 - 10.35, 0.35, "end of the song in the file");
            check(r.songs[1].start <= 47.0 - 10.35 && r.songs[1].end >= 67.0 - 10.35, "nothing of it is lost");
            check(std::all_of(r.songs.begin(), r.songs.end(), isCopy), "copied sample for sample");
        }
        const auto again = splitExport({ file }, known, Settings(), always);
        check(again.folder != r.folder && r.songs[0].file.existsAsFile(), "a second time makes a new folder");

        // Another album than the one in the table.
        Audio other(2, (int) (70.0 * rate));
        other.clear();
        addTrack(other, rate, 0.0, 9.0, 0.3f, 0.0f, 5);
        addTrack(other, rate, 12.0, 45.0, 0.3f, 0.0f, 6);
        addTrack(other, rate, 60.0, 10.0, 0.3f, 0.0f, 7);
        const auto otherFile = folder.getChildFile("other.wav");
        writeWav(otherFile, other, rate, 24);
        const auto o = splitExport({ otherFile }, known, Settings(), always);
        check(! o.followsTable && o.songs.size() == 3, "another album is cut at its own silences");
        if (o.songs.size() == 3)
            check(o.songs[0].start == 0.0 && std::abs(o.songs[2].end - 70.0) < 1.0e-6, "sound up to the edges of the file is kept");

        // One file per Live track, all as long as the album, one of them empty.
        std::vector<juce::File> files;
        const std::pair<const char*, double> parts[] = { { "c", 1.0 }, { "a", 24.0 }, { "b", 47.0 }, { "empty", -1.0 } };
        for (const auto& [name, from] : parts)
        {
            Audio one(2, album.getNumSamples());
            one.clear();
            if (from >= 0.0)
                for (int ch = 0; ch < 2; ++ch)
                    one.copyFrom(ch, (int) (from * rate), album, ch, (int) (from * rate), (int) (20.0 * rate));
            files.push_back(folder.getChildFile(juce::String(name) + ".wav"));
            writeWav(files.back(), one, rate, 24);
        }
        const auto m = splitExport(files, known, Settings(), always);
        check(m.songs.size() == 3 && m.songs[0].file.getFileName() == "01 - c.wav" && m.songs[1].file.getFileName() == "02 - a.wav"
                  && m.songs[2].file.getFileName() == "03 - b.wav", "one file per track: in the order of the timeline, the empty one left out");
        check(std::all_of(m.songs.begin(), m.songs.end(), [](const SplitSong& s) { return std::abs(s.end - s.start - 20.0) < 0.5; }), "without the silence");

        auto longer = Settings();
        longer.splitSilenceSeconds = 0.5f;
        const auto l = splitExport({ file }, known, longer, always);
        check(l.songs.size() == 2 && std::abs(r.songs[1].start - l.songs[1].start - 0.4) < 0.001, "keeps more silence when asked");

        const auto before = folder.getNumberOfChildFiles(juce::File::findDirectories);
        const auto stopped = splitExport({ file }, known, Settings(), [](float x) { return x < 0.9f; });
        check(stopped.error == "Stopped" && folder.getNumberOfChildFiles(juce::File::findDirectories) == before, "stopping leaves nothing behind");
        const auto text = folder.getChildFile("text.wav");
        text.replaceWithText("not audio");
        check(splitExport({ text }, known, Settings(), always).error.contains("not a WAV"), "a file that is no audio gives an error");
        folder.deleteRecursively();
    }

    void testAdvanced()
    {
        std::cout << "Advanced settings" << std::endl;
        constexpr double rate = 48000.0;
        const auto album = makeAlbum(rate);
        auto p = makePlugin(rate);
        play(*p, album);
        // The host range rounds in the last digits.
        const auto near = [](const Settings& a, const Settings& b)
        {
            return std::apply([&b](auto... x) { return std::apply([=](auto... y) { return ((std::abs((float) x - (float) y) < 0.001f) && ...); }, b.all()); }, a.all());
        };
        check(near(p->readSettings(), Settings()), "a new plugin has the defaults");
        set(*p, "bandTolerance", 8.0f);
        check(p->getView()->album.plan.tracks[2].bands[0].ratio == 1.5f, "with a high tolerance track 3 no longer stands out");
        set(*p, "bandTolerance", 1.0f);
        set(*p, LoudnalyzerProcessor::compressionId, 6.0f);
        const auto half = p->getView()->album.tracks[2].reductionDb[0];
        set(*p, "bandShare", 100.0f);
        const auto whole = p->getView()->album.tracks[2].reductionDb[0];
        check(whole < half - 0.5f, "bringing back all takes more than half: " + juce::String(whole, 2) + " against " + juce::String(half, 2));
        set(*p, LoudnalyzerProcessor::compressionId, 2.0f);
        set(*p, LoudnalyzerProcessor::targetId, -8.0f);
        set(*p, "maxGain", 3.0f);
        auto most = 0.0f;
        for (const auto& t : p->getView()->album.tracks)
            most = juce::jmax(most, t.gainDb);
        checkNear(most, 3.0, 0.001, "raises by no more than asked");

        // Everything at its hardest: the promises still hold.
        set(*p, "maxGain", 12.0f);
        set(*p, LoudnalyzerProcessor::targetId, -20.0f);
        set(*p, LoudnalyzerProcessor::edgeId, 0.0f);
        set(*p, LoudnalyzerProcessor::glueId, 1.0f);
        for (const auto& [id, value] : { std::pair("bandOverRatio", 6.0f), std::pair("bandPeakRatio", 6.0f), std::pair("bandLoudPart", 50.0f),
                                         std::pair("bandAttack", 1.0f), std::pair("bandRelease", 20.0f), std::pair("glueRatio", 6.0f),
                                         std::pair("gluePart", 90.0f), std::pair("glueTime", 50.0f), std::pair("limiterRelease", 10.0f) })
            set(*p, id, value);
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        allocations = 0;
        const auto out = play(*p, album);
        check(allocations == 0, "hardest settings: no allocation in processBlock");
        const auto view = p->getView();
        for (size_t i = 0; i < 3; ++i)
        {
            const auto& t = view->album.tracks[i];
            auto low = 100.0f, high = -100.0f;
            for (auto s = t.stats.start + 1.0; s + 2.0 < t.stats.end; s += 1.0)
            {
                const auto g = gainInDb(album, out, p->getLatencySamples(), rate, s, s + 1.0) - t.gainDb;
                low = juce::jmin(low, g);
                high = juce::jmax(high, g);
            }
            const auto name = "track " + juce::String((int) i + 1) + ", ";
            check(low >= -2.05f && high <= 0.05f, name + "turned down by " + juce::String(-high, 2) + " to " + juce::String(-low, 2) + " dB, at most 2");
            check(view->results[i].truePeakDb <= -0.9f, name + "peak under the ceiling: " + juce::String(view->results[i].truePeakDb, 2));
            checkNear(view->results[i].lufs, t.expectedLufs, 1.0, name + "LUFS as expected");
        }

        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(rate);
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(near(q->readSettings(), p->readSettings()) && ! near(q->readSettings(), Settings()), "saved with the project");

        AdvancedPanel(p->parameters).reset();
        auto expected = Settings();
        expected.targetLufs = -20.0f;
        expected.edgeFilters = false;
        expected.glue = true;
        check(near(p->readSettings(), expected), "Reset brings back the defaults, and touches nothing else");
    }

    int snapshot(const juce::File& file, int detail, const juce::String& extra)
    {
        const auto album = makeAlbum(48000.0);
        auto p = makePlugin(48000.0);
        play(*p, album);
        set(*p, LoudnalyzerProcessor::targetId, -16.0f);
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
        play(*p, album, 0, (int) (55.0 * 48000.0), false);
        auto* e = dynamic_cast<LoudnalyzerEditor*>(editor.get());
        e->showDetail(detail);
        Scope::Point old;
        while (p->scope.pop(old)) {}
        play(*p, album, (int) (55.0 * 48000.0), (int) (55.4 * 48000.0), false);
        if (extra == "listen")
        {
            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            play(*p, album, 0, 4800);
        }
        else if (extra == "empty" || extra == "small")
        {
            if (extra == "empty")
                p->clearAlbum();
            e->setSize(1080, 720);
        }
        else if (extra == "advanced")
        {
            e->showAdvanced();
        }
        else if (extra == "split")
        {
            const auto folder = juce::File::createTempFile("split");
            folder.createDirectory();
            const auto wav = folder.getChildFile("My album.wav");
            writeWav(wav, album, 48000.0, 24);
            set(*p, LoudnalyzerProcessor::glueId, 1.0f);
            e->showSplit({ wav.getFullPathName() });
            for (int i = 0; i < 30; ++i)
            {
                juce::Thread::sleep(100);
                juce::Timer::callPendingTimersSynchronously();
            }
            folder.deleteRecursively();
        }
        else if (extra.isNotEmpty())
        {
            e->showHelp(extra.getIntValue());
        }
        e->refresh();
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds(), true, 1.5f);
        file.deleteFile();
        juce::FileOutputStream out(file);
        const auto ok = out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out);
        std::cout << p->getReport() << std::endl;
        return ok ? 0 : 1;
    }
}

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    if (argc >= 3 && juce::String(argv[1]) == "--snapshot")
        return snapshot(juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]), argc > 3 ? juce::String(argv[3]).getIntValue() : 0, argc > 4 ? argv[4] : "");

    const std::pair<const char*, std::function<void()>> sections[] = {
        { "meters", testMeters },
        { "album", [] { testAlbum(48000.0, 2); } },
        { "mono", [] { testAlbum(44100.0, 1); } },
        { "dsp", [] { testSplitIsFlat(); testLimiter(); testScope(); } },
        { "editing", [] { testEditing(); testProfiles(); } },
        { "split", testSplitExport },
        { "advanced", testAdvanced },
        { "advice", testAdvice },
        { "ai", testEngineer },
    };
    auto ran = 0;
    for (const auto& [name, test] : sections)
    {
        if (argc > 1 && juce::String(argv[1]) != name)
            continue;
        test();
        ++ran;
    }
    if (ran == 0)
    {
        std::cout << "No such section" << std::endl;
        return 1;
    }

    std::cout << (failures == 0 ? "All checks passed" : juce::String(failures) + " checks FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
