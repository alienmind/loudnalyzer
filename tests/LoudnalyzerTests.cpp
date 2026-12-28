// LoudnalyzerTests: runs the real plugin (processor and editor) with a fake host.
//
// Usage: LoudnalyzerTests                      all checks, exit code 1 when one fails
//        LoudnalyzerTests <section>            one of: meters clock album mono dsp upward peaks options stereo follow editing split player tracks songs repair report files load advanced advice single takes ai
//        LoudnalyzerTests --snapshot <out.png> [0-2] [listen | detail | long | player | player-small | recorded | export | songs | place | split | advanced | ai | empty | small] draws the editor with a made-up album
//        LoudnalyzerTests --report <out.pdf>   the PDF report of a made-up album
//        LoudnalyzerTests --video <album.wav> <folder>   what the promo video shows and plays, see doc/VIDEO.md

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginEditor.h"
#include "PdfReport.h"
#include "PluginProcessor.h"
#include "Core/FileAlbum.h"
#include "Core/Splitter.h"
#include "Core/SongTags.h"

#include <cstdlib>
#include <functional>
#include <juce_audio_utils/juce_audio_utils.h>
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

    /** Repeats a piece of audio along the timeline, as fast as it goes. */
    void run(LoudnalyzerProcessor& p, const Audio& source, double fromSeconds, double seconds)
    {
        FakeHost host;
        p.setPlayHead(&host);
        juce::MidiBuffer midi;
        Audio block(source.getNumChannels(), 1024);
        host.position = (juce::int64) (fromSeconds * p.getSampleRate());
        const auto end = host.position + (juce::int64) (seconds * p.getSampleRate());
        for (int at = 0; host.position < end; host.position += 1024, at = (at + 1024) % (source.getNumSamples() - 1023))
        {
            for (int ch = 0; ch < source.getNumChannels(); ++ch)
                block.copyFrom(ch, 0, source, ch, at, 1024);
            p.processBlock(block, midi);
        }
        p.setPlayHead(nullptr);
        p.update(true);
    }

    void set(LoudnalyzerProcessor& p, const char* id, float value)
    {
        auto* parameter = p.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        p.update(true);
    }

    /** Without the options that each have a test of their own, unless asked for: as a new one starts. */
    std::unique_ptr<LoudnalyzerProcessor> makePlugin(double rate, int channels = 2, bool asNew = false)
    {
        LoudnalyzerProcessor::optionsFile().deleteFile();   // a clean start, whatever was chosen before
        auto p = std::make_unique<LoudnalyzerProcessor>();
        juce::AudioProcessor::BusesLayout layout;
        const auto channelSet = channels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
        layout.inputBuses.add(channelSet);
        layout.outputBuses.add(channelSet);
        p->setBusesLayout(layout);
        p->setRateAndBufferSizeDetails(rate, 1024);
        p->prepareToPlay(rate, 1024);
        if (! asNew)
        {
            for (const auto* id : { LoudnalyzerProcessor::glueId, LoudnalyzerProcessor::upwardId, LoudnalyzerProcessor::peakId, LoudnalyzerProcessor::monoId, LoudnalyzerProcessor::toneId })
                p->parameters.getParameter(id)->setValueNotifyingHost(0.0f);
            for (const auto* id : { "record", "detail" })
                p->parameters.state.setProperty(id, false, nullptr);
            p->player.setRecording(false);
            p->player.sameLoudness = false;
        }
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
        checkNear(equalLoudnessDb[17], 0.0, 0.001, "The ear curve is anchored at 1 kHz");
        const auto sharpest = std::min_element(equalLoudnessDb.begin(), equalLoudnessDb.end()) - equalLoudnessDb.begin();
        checkNear(thirdCentre((int) sharpest), 3150.0, 100.0, "and the ear is sharpest near 3 kHz");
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

    /** Hosts that do not tell well where a block starts. */
    void testClock()
    {
        std::cout << "Song clock" << std::endl;
        constexpr double rate = 44100.0;
        constexpr int n = 128;
        const auto in = sine(rate, 20.0, 997.0, dbToGain(-20.0f));
        const auto measure = [&](std::function<juce::int64(juce::int64)> told, const juce::String& what, double start)
        {
            auto p = makePlugin(rate);
            FakeHost host;
            p->setPlayHead(&host);
            juce::MidiBuffer midi;
            Audio part(2, n);
            for (int at = 0; at + n <= in.getNumSamples(); at += n)
            {
                for (int ch = 0; ch < 2; ++ch)
                    part.copyFrom(ch, 0, in, ch, at, n);
                host.position = told(at);
                p->processBlock(part, midi);
            }
            p->setPlayHead(nullptr);
            p->update(true);
            const auto& tracks = p->getView()->album.tracks;
            check(tracks.size() == 1, what + ": one track");
            if (tracks.size() != 1)
                return;
            checkNear(tracks[0].stats.lufs, -20.0, 0.1, what + ": LUFS");
            checkNear(tracks[0].stats.start, start, 0.11, what + ": start");
            checkNear(tracks[0].stats.end - tracks[0].stats.start, 20.0, 0.21, what + ": length");
        };
        measure([](juce::int64 at) { return at; }, "exact position", 0.0);
        measure([](juce::int64 at) { return at / 512 * 512; }, "one position for four blocks", 0.0);
        measure([](juce::int64 at) { return at + (at / 128 % 2) * 40; }, "position off by 40 samples", 0.0);
        measure([](juce::int64) { return (juce::int64) 0; }, "position that stands still", 0.0);
        measure([](juce::int64 at) { return at + 441000; }, "start at 10 s", 10.0);

        SongClock clock;
        clock.next(1000, 512, rate);
        check(clock.next(1512, 512, rate) == 1512, "the clock goes on");
        check(clock.next(90000, 512, rate) == 90000, "and follows a jump forward");
        check(clock.next(1000, 512, rate) == 1000, "and a loop back");
        clock.stop();
        check(clock.next(1020, 512, rate) == 1020, "and any place after a stop");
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

    void testUpward()
    {
        std::cout << "Upward compression" << std::endl;
        constexpr double rate = 48000.0;
        auto album = makeAlbum(rate);
        // Drum hits in track 2: they reach the ceiling long before the track is loud.
        for (auto at = 24.5; at < 43.5; at += 0.5)
            for (int i = 0; i < 2400; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    album.addSample(ch, (int) (at * rate) + i, 0.45f * std::exp(-(float) i / 500.0f) * (float) std::sin(i * 0.05));
        auto p = makePlugin(rate);
        play(*p, album);
        set(*p, LoudnalyzerProcessor::multibandId, 0.0f);
        set(*p, LoudnalyzerProcessor::edgeId, 0.0f);
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        const auto latency = p->getLatencySamples();

        set(*p, LoudnalyzerProcessor::targetId, -26.0f);
        play(*p, album);
        const auto easy = play(*p, album);
        set(*p, LoudnalyzerProcessor::upwardId, 1.0f);
        const auto alsoEasy = play(*p, album);
        auto same = true;
        for (int i = 0; i < easy.getNumSamples() && same; ++i)
            same = easy.getSample(0, i) == alsoEasy.getSample(0, i);
        check(same, "tracks that reach the target stay as they are, bit for bit");

        set(*p, LoudnalyzerProcessor::targetId, -8.0f);
        for (const auto& [ratio, release, most] : { std::tuple(2.0f, 150.0f, 3.0f), std::tuple(10.0f, 20.0f, 6.0f), std::tuple(1.2f, 1000.0f, 3.0f) })
        {
            set(*p, "upwardRatio", ratio);
            set(*p, "upwardRelease", release);
            set(*p, "upwardMax", most);
            const auto setting = juce::String(ratio, 1) + ":1, " + juce::String(release, 0) + " ms, ";
            p->chain.takeLimiterReduction();
            allocations = 0;
            const auto out = play(*p, album);
            check(allocations == 0, setting + "no allocation in processBlock");
            const auto limited = p->chain.takeLimiterReduction();
            check(limited > -0.1f, setting + "the limiter has nothing to do: " + juce::String(limited, 2) + " dB");
            const auto view = p->getView();
            for (size_t i = 0; i < 3; ++i)
            {
                const auto& t = view->album.tracks[i];
                const auto name = setting + "track " + juce::String((int) i + 1) + ", ";
                check(t.liftDb > 0.0f && t.liftDb <= most && t.liftedDb > 0.0f && t.liftedDb <= t.liftDb, name + "expects " + juce::String(t.liftedDb, 2) + " dB more");
                checkNear(view->results[i].lufs, t.expectedLufs, release < 50.0f ? 1.5 : 0.6, name + "LUFS as expected");
                check(view->results[i].truePeakDb <= -0.9f, name + "peak under the ceiling: " + juce::String(view->results[i].truePeakDb, 2));
                auto low = 100.0f, high = -100.0f;
                for (auto s = t.stats.start + 1.0; s + 2.0 < t.stats.end; s += 1.0)
                {
                    const auto g = gainInDb(album, out, latency, rate, s, s + 1.0) - t.gainDb;
                    low = juce::jmin(low, g);
                    high = juce::jmax(high, g);
                }
                check(low >= -0.05f && high <= t.liftDb + 0.05f, name + "adds " + juce::String(low, 2) + " to " + juce::String(high, 2) + " dB, never takes away");
            }
        }

        set(*p, "upwardRatio", 2.0f);
        set(*p, LoudnalyzerProcessor::targetId, p->getView()->album.tracks[1].stats.lufs + p->getView()->album.tracks[1].gainDb + 1.0f);
        const auto t = p->getView()->album.tracks[1];
        checkNear(t.expectedLufs, p->readSettings().targetLufs, 0.05, "no more than the target asks for");
        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(rate);
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(q->readSettings() == p->readSettings() && q->readSettings().upward, "saved with the project");
    }

    void testPeakControl()
    {
        std::cout << "Peak control" << std::endl;
        constexpr double rate = 48000.0;
        auto album = makeAlbum(rate);
        // Three short hits in track 2 that stand far over the rest of it.
        for (auto at : { 28.35, 34.35, 40.35 })
            for (int i = 0; i < 960; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    album.addSample(ch, (int) (at * rate) + i, 0.8f * std::exp(-(float) i / 300.0f) * (float) std::sin(i * 0.05));
        auto p = makePlugin(rate);
        play(*p, album);
        check(! p->readSettings().peakControl, "off by default");
        set(*p, LoudnalyzerProcessor::multibandId, 0.0f);
        set(*p, LoudnalyzerProcessor::edgeId, 0.0f);
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        const auto latency = p->getLatencySamples();

        set(*p, LoudnalyzerProcessor::targetId, -26.0f);
        play(*p, album);
        const auto easy = play(*p, album);
        set(*p, LoudnalyzerProcessor::peakId, 1.0f);
        const auto alsoEasy = play(*p, album);
        auto same = true;
        for (int i = 0; i < easy.getNumSamples() && same; ++i)
            same = easy.getSample(0, i) == alsoEasy.getSample(0, i);
        check(same, "tracks that reach the target stay as they are, bit for bit");

        // 2 dB more than the peaks of track 2 allow.
        const auto before = p->getView()->album.tracks[1];
        set(*p, LoudnalyzerProcessor::targetId, before.stats.lufs + before.maxGainDb + 2.0f);
        const auto target = p->readSettings().targetLufs;
        p->chain.takeLimiterReduction();
        allocations = 0;
        const auto out = play(*p, album);
        const auto limited = p->chain.takeLimiterReduction();
        auto view = p->getView();
        const auto t = view->album.tracks[1];
        check(allocations == 0, "no allocation in processBlock");
        checkNear(t.expectedLufs, target, 0.05, "a track with a few peaks is planned to reach the target");
        checkNear(view->results[1].lufs, target, 0.3, "and does");
        check(! t.limitedByPeak && t.peakDb > 1.9f && t.peakDb < 3.0f && t.peakSeconds == 3, "takes " + juce::String(t.peakDb, 2) + " dB off in " + juce::String(t.peakSeconds) + " s");
        check(limited < -1.5f && limited > -t.peakDb - 0.1f, "the limiter takes no more than planned: " + juce::String(limited, 2) + " dB");
        check(view->results[1].truePeakDb <= -0.9f, "peak under the ceiling: " + juce::String(view->results[1].truePeakDb, 2));
        auto off = 0.0f;
        for (const auto s : { 26.0, 30.0, 32.0, 37.0, 42.0 })
            off = juce::jmax(off, std::abs(gainInDb(album, out, latency, rate, s, s + 1.0) - t.gainDb));
        check(off < 0.01f, "away from the peaks the track gets its gain and nothing else");

        // More than it may do.
        set(*p, LoudnalyzerProcessor::targetId, -8.0f);
        view = p->getView();
        checkNear(view->album.tracks[1].peakDb, 3.0, 0.001, "never more than the cap");
        check(view->album.tracks[1].limitedByPeak, "and says that peaks still hold the track back");
        auto most = 0.0f;
        for (const auto& track : view->album.tracks)
            most = juce::jmax(most, track.gainDb);
        check(most <= 12.0f, "Raise at most still holds");
        const auto& advice = view->album.tracks[1].advice;
        check(std::any_of(advice.begin(), advice.end(), [](const Advice& a) { return a.why.startsWith("It takes up to 3.0 dB off"); }), "the advice says what it takes");
        const auto alone = view->album.tracks[1].expectedLufs;

        // Together with upward compression, gentle and at its hardest.
        set(*p, LoudnalyzerProcessor::upwardId, 1.0f);
        check(p->getView()->album.tracks[1].expectedLufs > alone + 0.2f, "Upward compression adds what is still missing");
        for (const auto hard : { false, true })
        {
            if (hard)
                for (const auto& [id, value] : { std::pair("peakMax", 6.0f), std::pair("limiterRelease", 10.0f), std::pair("upwardRatio", 10.0f), std::pair("upwardMax", 6.0f) })
                    set(*p, id, value);
            allocations = 0;
            play(*p, album);
            view = p->getView();
            const juce::String name = hard ? "both, hardest: " : "both: ";
            check(allocations == 0, name + "no allocation in processBlock");
            for (size_t i = 0; i < 3; ++i)
            {
                check(view->results[i].truePeakDb <= -0.9f, name + "peak under the ceiling: " + juce::String(view->results[i].truePeakDb, 2));
                checkNear(view->results[i].lufs, view->album.tracks[i].expectedLufs, hard ? 1.5 : 0.6, name + "track " + juce::String((int) i + 1) + ", LUFS as expected");
            }
        }

        // The loudest common target is one that all of them really reach.
        for (const auto both : { false, true })
        {
            set(*p, LoudnalyzerProcessor::upwardId, both ? 1.0f : 0.0f);
            set(*p, LoudnalyzerProcessor::targetId, -8.0f);
            const auto common = std::floor(p->getView()->album.commonLufs * 10.0f) / 10.0f;
            set(*p, LoudnalyzerProcessor::targetId, common);
            auto lowest = 0.0f;
            for (const auto& track : p->getView()->album.tracks)
                lowest = juce::jmin(lowest, track.expectedLufs);
            checkNear(lowest, common, 0.06, juce::String(both ? "both" : "alone") + ": every track reaches the common target");
        }

        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(rate);
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(q->readSettings() == p->readSettings() && q->readSettings().peakControl, "saved with the project");
    }

    void testOptions()
    {
        std::cout << "Remembered options" << std::endl;
        const auto on = [](const LoudnalyzerProcessor& p, const char* id) { return p.parameters.getRawParameterValue(id)->load() >= 0.5f; };
        const auto byHand = [](LoudnalyzerProcessor& p, const char* id, float value)
        {
            auto* parameter = p.parameters.getParameter(id);
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
            parameter->endChangeGesture();
        };
        using P = LoudnalyzerProcessor;
        juce::MemoryBlock project;
        {
            const auto fresh = makePlugin(48000.0, 2, true);
            auto all = fresh->player.isRecording() && fresh->player.sameLoudness && ! fresh->isDetailed();
            for (const auto* id : { P::edgeId, P::multibandId, P::glueId, P::peakId, P::upwardId, P::monoId, P::toneId })
                all = all && on(*fresh, id);
            check(all && ! on(*fresh, P::modeId), "a new plugin has every option on, Record too, and starts in Listen, drawn without Detail");

            // A project from before Mono repair and Tone match.
            juce::MemoryBlock old;
            fresh->getStateInformation(old);
            juce::MemoryInputStream in(old, false);
            const auto version = in.readInt();
            auto tree = juce::ValueTree::readFromStream(in);
            for (const auto* id : { P::monoId, P::toneId })
                tree.removeChild(tree.getChildWithProperty("id", id), nullptr);
            tree.removeProperty("record", nullptr);
            juce::MemoryOutputStream out;
            out.writeInt(version);
            tree.writeToStream(out);
            out.writeFromInputStream(in, -1);
            P loaded;
            loaded.setStateInformation(out.getData(), (int) out.getDataSize());
            check(! on(loaded, P::monoId) && ! on(loaded, P::toneId) && ! loaded.player.isRecording() && on(loaded, P::glueId), "an old project gets nothing it did not have");
        }
        {
            auto p = makePlugin(48000.0);
            p->getStateInformation(project);
            set(*p, P::multibandId, 0.0f);   // as automation does
            byHand(*p, P::glueId, 1.0f);
            byHand(*p, P::upwardId, 1.0f);
            byHand(*p, P::peakId, 1.0f);
            byHand(*p, P::modeId, 1.0f);
            byHand(*p, "peakMax", 2.0f);
            p->setProfile(2);
            p->setDetailed(true);
            p->setRecording(false);
        }
        {
            P q;
            check(on(q, P::glueId) && on(q, P::upwardId) && on(q, P::peakId), "a new plugin has the switches chosen last");
            checkNear(q.readSettings().peakMaxDb, 2.0, 0.001, "and the numbers");
            check(q.getProfile() == 2 && q.isDetailed(), "and the profile and the way of drawing");
            check(! on(q, P::modeId) && ! q.player.isRecording(), "and Record as it was left, but starts in Listen");
            check(on(q, P::multibandId), "what was not changed by hand is not remembered");
            q.setStateInformation(project.getData(), (int) project.getSize());
            check(! on(q, P::glueId) && ! on(q, P::upwardId) && ! on(q, P::peakId) && q.getProfile() != 2, "a saved project keeps its own");
            byHand(q, P::edgeId, 0.0f);
        }
        {
            P r;
            check(on(r, P::glueId) && ! on(r, P::edgeId) && r.getProfile() == 2 && r.isDetailed(), "one change in an old project does not bring along the rest of it");
            AdvancedPanel(r.parameters).reset();
        }
        {
            P s;
            checkNear(s.readSettings().peakMaxDb, 3.0, 0.001, "Reset to defaults is remembered too");
        }
        P::optionsFile().replaceWithText("{ \"glue\": 1, \"target\": 500, \"ceiling\": \"x\", \"lowCut");
        P broken;
        check(on(broken, P::glueId) && broken.readSettings().targetLufs > -15.0f, "a damaged file is left out");
        P::optionsFile().replaceWithText("{ \"glue\": 0, \"target\": 500 }");
        P wild;
        check(! on(wild, P::glueId) && wild.readSettings().targetLufs <= -8.0f, "a number out of range stays in range");
    }

    void testMono()
    {
        std::cout << "What cancels in mono" << std::endl;
        constexpr double rate = 48000.0;
        // The same sound on both sides, plus a 300 Hz tone with one side turned around: all through track 1, and for 6 s in track 2.
        const auto one = makeAlbum(rate, 1);
        Audio album(2, one.getNumSamples());
        for (int ch = 0; ch < 2; ++ch)
            album.copyFrom(ch, 0, one, 0, 0, one.getNumSamples());
        for (const auto& [from, to, gain] : { std::tuple(1.5, 20.5, 0.1f), std::tuple(30.0, 36.0, 0.06f) })
            for (int i = (int) (from * rate); i < (int) (to * rate); ++i)
                for (int ch = 0; ch < 2; ++ch)
                    album.addSample(ch, i, (ch == 0 ? gain : -gain) * (float) std::sin(i * juce::MathConstants<double>::twoPi * 300.0 / rate));
        auto p = makePlugin(rate);
        play(*p, album);
        const auto view = p->getView();
        const auto find = [](const Proposal& t) -> const Advice*
        {
            for (const auto& a : t.advice)
                if (a.why.startsWith("Left and right cancel"))
                    return &a;
            return nullptr;
        };
        check(view->album.tracks.size() == 3, "3 tracks");
        if (view->album.tracks.size() != 3)
            return;
        for (const auto& t : view->album.tracks)
            for (const auto& a : t.advice)
                std::cout << "    " << a.action << ". " << a.why << std::endl;
        const auto *first = find(view->album.tracks[0]), *second = find(view->album.tracks[1]);
        check(first != nullptr && first->action.contains("310 Hz") && first->priority == Priority::high, "names the frequency that cancels all through the track");
        check(second != nullptr && second->action.contains("310 Hz"), "and one that does for some seconds");
        check(second != nullptr && second->action.startsWith("Listen in mono at") && ! second->action.contains("flip"), "which is only a place to listen to");
        auto wide = makePlugin(rate);
        play(*wide, makeAlbum(rate));   // left and right have nothing to do with each other
        const auto wideView = wide->getView();
        check(std::none_of(wideView->album.tracks.begin(), wideView->album.tracks.end(), find), "wide stereo is not called cancelling");
        check(find(view->album.tracks[2]) == nullptr, "nothing about the track that is fine");
        checkNear(view->album.tracks[2].correlation[0], 1.0, 0.01, "correlation of the bass when both sides are the same");

        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(rate);
        q->setStateInformation(state.getData(), (int) state.getSize());
        checkNear(q->getView()->album.tracks[0].correlation[1], view->album.tracks[0].correlation[1], 0.02, "saved with the project");

        // As a project of an earlier version: without this part.
        Analyser analyser;
        analyser.prepare(rate, 2);
        AlbumMap map, old;
        Frame f;
        for (int at = 0; at + 4800 <= album.getNumSamples(); at += 4800)
        {
            const float* data[2] = { album.getReadPointer(0, at), album.getReadPointer(1, at) };
            analyser.push(data, 2, 4800, at, false);
            while (analyser.pop(f))
                map.add(f);
        }
        juce::MemoryOutputStream out;
        map.save(out);
        juce::MemoryInputStream in(out.getData(), out.getDataSize(), false);
        check(old.load(in), "an older project still loads");
        old.loadCross(in);
        const auto plan = makePlan(old.findTracks(Settings(), {}), Settings(), SongChoices());
        check(plan.tracks.size() == 3 && ! plan.tracks[0].stats.crossKnown && find(plan.tracks[0]) == nullptr, "and says nothing it does not know");
    }

    void testFollow()
    {
        std::cout << "Following the track that is measured" << std::endl;
        constexpr double rate = 48000.0;
        const auto album = makeAlbum(rate);
        auto p = makePlugin(rate);
        std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
        auto* e = dynamic_cast<LoudnalyzerEditor*>(editor.get());
        for (const auto& [from, to, track] : { std::tuple(0.0, 15.0, 0), std::tuple(15.0, 35.0, 1), std::tuple(35.0, 60.0, 2) })
        {
            play(*p, album, (int) (from * rate), (int) (to * rate), false);
            e->refresh();
            check(e->getSelectedTrack() == track, "at " + juce::String(to, 0) + " s the window shows track " + juce::String(e->getSelectedTrack() + 1));
        }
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

        check(! r->isDetailed(), "a new project draws bars");
        p->setDetailed(true);
        p->getStateInformation(state);
        r->setStateInformation(state.getData(), (int) state.getSize());
        check(r->isDetailed(), "the detailed graph is saved with the project");

        // The transport runs on for ten minutes after the last song.
        const auto songs = AlbumOverview::songRange(*q->getView());
        // In two parts: the queue of the meters holds less than seven minutes, and this is far faster than real time.
        run(*q, sine(48000.0, 0.1, 100.0, 0.0f), 70.0, 300.0);
        run(*q, sine(48000.0, 0.1, 100.0, 0.0f), 370.0, 300.0);
        const auto after = AlbumOverview::songRange(*q->getView());
        check(q->getView()->loudness.size() > 6000 && after == songs, "silence after the last song does not shrink the graph");
        check(songs.getStart() <= 1.0 && songs.getEnd() >= 67.0 && songs.getEnd() < 70.0, "the graph holds the songs, no more");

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

        // The rules alone, on numbers from a real album.
        {
            AlbumPlan made;
            made.plan = view->album.plan;
            Settings s;
            for (int i = 0; i < 3; ++i)
            {
                Proposal t;
                t.stats.start = 100.0;
                t.stats.end = 200.0;
                t.stats.lufs = -20.0f;
                t.stats.spectrum.fill(1.0e-5);
                for (int n = 0; n < 100; ++n)
                    t.stats.peakBySecond.push_back({ 100.0 + n, -12.0f });
                made.tracks.push_back(t);
            }
            auto& a = made.tracks[0];
            a.limitedByPeak = true;
            a.wantedGainDb = 6.0f;
            a.gainDb = 2.5f;
            a.peakDb = 3.0f;
            for (const auto& [n, db] : { std::pair(53, -0.9f), std::pair(54, -2.2f), std::pair(55, -2.5f), std::pair(80, -3.5f) })
                a.stats.peakBySecond[(size_t) n].db = db;
            auto& b = made.tracks[1];
            b.gainDb = 9.0f;
            b.bandDb = { -5.0f, -5.0f, -30.0f, -56.0f };
            b.againstAlbumDb = { 14.4f, 0.0f, -5.7f, -7.4f };
            b.stats.spectrum[4] = 1.0e-2;
            auto& c = made.tracks[2];
            c.bandDb = { -5.0f, -5.0f, -30.0f, -50.0f };
            c.againstAlbumDb = { 0.0f, 0.0f, 0.0f, 12.0f };
            for (auto& level : made.spectrumDb)
                level = -30.0f;
            made.spectrumDb[25] = -20.0f;
            for (int t = 18; t < numThirds; ++t)
                made.spectrumDb[(size_t) t] = -20.0f;
            for (auto& t : made.tracks)
                t.peakBySecond = t.stats.peakBySecond;
            addAdvice(made, s, -1.0);
            for (const auto& t : made.tracks)
                for (const auto& x : t.advice)
                    std::cout << "    " << x.action << ". " << x.why << std::endl;
            check(mentions(a, "2 places in the mix: 0:53 to 0:55 into the track by up to") && mentions(a, "1:20 by"),
                  "peaks close together are one passage, from first to last");
            check(mentions(a, "each one over -4.0 dBTP"), "and all of them have to come down");
            check(! mentions(b, "Cut about") && ! mentions(b, "Low band is"), "a large difference is no cut");
            check(made.advice.size() == 1 && made.advice[0].why.startsWith("Low band: much more in track 2. "), "but one question for the album, without what nobody hears");
            b.againstAlbumDb[0] = 5.0f;
            addAdvice(made, s, -1.0);
            check(made.advice.empty() && mentions(b, "Cut about") && ! mentions(b, "Listen for a resonance around 50 Hz"), "a cut and a resonance at the same place are one advice");
            check(mentions(b, "Raise about") && ! mentions(b, "High band is"), "a band nobody hears is not raised");
            check(! mentions(c, "High band is"), "and not called too much");
            check(mentions(b, "hiss") && ! mentions(a, "hiss"), "a large gain: listen for noise");
            check(mentions(b, "sits here too (50 Hz)"), "a tone at 50 Hz may be hum");
            const auto inOrder = [](const Proposal& t) { return std::is_sorted(t.advice.begin(), t.advice.end(), [](const Advice& x, const Advice& y) { return x.kind < y.kind; }); };
            b.toneDb[0] = -2.0f;
            b.peakSeconds = 2;
            addAdvice(made, s, -1.0);
            check(b.advice.front().kind == Kind::fix && b.advice.back().kind == Kind::does && inOrder(a) && inOrder(b) && inOrder(c), "first what to fix, then what to check, last what the plugin does");
            check(! made.finished, "mixes are not finished");

            // The same as an export: two at the target, one stopped by its peaks.
            made.usedTarget = s.targetLufs;
            for (auto& t : made.tracks)
            {
                t.stats.lufs = s.targetLufs;
                t.stats.truePeakDb = s.ceilingDb;
            }
            a.stats.lufs = s.targetLufs - 1.8f;
            addAdvice(made, s, -1.0);
            check(made.finished && made.advice.front().action.startsWith("This album looks finished") && made.advice.front().why.contains("Only track 1 is quieter"), "an export that comes back is finished");
            for (const auto& t : made.tracks)
                check(std::none_of(t.advice.begin(), t.advice.end(), [](const Advice& x) { return x.kind == Kind::does || x.kind == Kind::fix; }), "nothing about a second correction");
            check(! mentions(b, "Tone match") && ! mentions(b, "Cut about") && mentions(b, "Only if you hear it, cut about"), "a difference in tone is a question");
            addAdvice(made, s, 500.0);
            check(! made.finished, "not said while the album still comes in");
            c.stats.truePeakDb = s.ceilingDb - 3.0f;
            c.stats.lufs = s.targetLufs - 2.0f;
            addAdvice(made, s, -1.0);
            check(! made.finished, "a track with room left: not finished");
            for (auto& t : made.tracks)
            {
                t.stats.lufs = s.targetLufs - 4.0f;
                t.stats.truePeakDb = s.ceilingDb;
            }
            addAdvice(made, s, -1.0);
            check(! made.finished, "peaks at the ceiling alone: not finished");
        }

        // The whole way: correct, and measure what comes out like a new album.
        {
            auto first = makePlugin(rate);
            set(*first, LoudnalyzerProcessor::targetId, -22.0f);
            play(*first, album);
            check(! first->getView()->album.finished, "the mix is not finished");
            set(*first, LoudnalyzerProcessor::modeId, 1.0f);
            const auto exported = play(*first, album);
            auto second = makePlugin(rate);
            set(*second, LoudnalyzerProcessor::targetId, -22.0f);
            play(*second, exported);
            for (const auto& t : second->getView()->album.tracks)
                std::cout << "    exported: " << t.stats.lufs << " LUFS, " << t.stats.truePeakDb << " dBTP" << std::endl;
            check(second->getView()->album.finished, "its export is");
            const auto text = second->getReport();
            check(text.contains("This album looks finished") && ! text.contains("WHAT LOUDNALYZER DOES"), "and the report says so");
        }

        auto q = makePlugin(rate);
        play(*q, album, 0, (int) (60.0 * rate), false);
        const auto during = q->getView();
        check(during->listening && during->album.tracks.size() == 3, "playing: the album is still coming in");
        if (during->album.tracks.size() == 3)
        {
            const auto& t = during->album.tracks;
            check(mentions(t[0], "Turn down 2 peaks"), "a finished track gets its own advice at once");
            check(std::all_of(t[2].advice.begin(), t[2].advice.end(), [](const Advice& a) { return a.action.startsWith("So far: ") || a.action.startsWith("Listening"); }),
                  "the track that plays gets only what can be told already");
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
        check(! (bool) facts["album"]["single"] && facts["tracks"][0].hasProperty("spectrumVsAlbum") && facts["tracks"][0]["bands"][0].hasProperty("vsAlbum")
                  && ! facts["tracks"][0].hasProperty("loudnessOverTime"), "an album is still compared, and its request stays small");
        for (int i = 0; i < 3; ++i)
        {
            const auto t = facts["tracks"][i];
            checkNear((double) t["lufs"] + (double) t["gain"] - (double) t["processingLoss"] + (double) t["upwardCompression"], (double) t["expectedLufs"], 0.21, "track " + juce::String(i + 1) + ": loudness, gain and loss add up");
        }
    }

    /** The words of a PDF report, unpacked. */
    juce::String pdfText(const juce::MemoryBlock& pdf)
    {
        const auto* bytes = static_cast<const char*>(pdf.getData());
        const std::string all(bytes, pdf.getSize());
        juce::String text;
        for (auto at = all.find("/Length "); at != std::string::npos; at = all.find("/Length ", at + 1))
        {
            const auto from = all.find("stream\n", at) + 7;
            juce::MemoryInputStream packed(bytes + from, (size_t) std::atoll(all.c_str() + at + 8), false);
            text << juce::GZIPDecompressorInputStream(packed).readEntireStreamAsString();
        }
        return text;
    }

    juce::String allWords(const AlbumPlan& album)
    {
        juce::String all;
        for (const auto& a : album.advice)
            all << a.action << ". " << a.why << "\n";
        for (const auto& t : album.tracks)
            for (const auto& a : t.advice)
                all << a.action << ". " << a.why << "\n";
        return all;
    }

    bool speaksOfAlbum(const juce::String& text)
    {
        return text.containsIgnoreCase("album") || text.contains("other songs") || text.contains("other tracks") || text.contains("at least 3");
    }

    /** One song on its own: complete advice, and not a word about an album. */
    void testSingle()
    {
        std::cout << "A single" << std::endl;
        constexpr double rate = 48000.0;
        Audio song(2, (int) (32.0 * rate));
        song.clear();
        addTrack(song, rate, 1.0, 28.0, 0.4f, 0.0f, 5);
        const auto at = [rate](double seconds) { return (int) (seconds * rate); };

        // Played past its end, and stopped with the last sound as an export does.
        {
            auto p = makePlugin(rate);
            play(*p, song, 0, at(20.0), false);
            check(p->getView()->listening && ! p->getView()->album.single, "while it plays it could be the first track of an album");
            play(*p, song);
            const auto v = p->getView();
            std::cout << allWords(v->album);
            check(v->album.single && v->album.tracks.size() == 1, "stopped: a single");
            check(v->album.tracks[0].stats.wholeHeard && juce::String(missingPart(v->album.tracks[0].stats)).isEmpty(), "played past the end: complete");
            check(! speaksOfAlbum(allWords(v->album)), "no word about an album");
            const auto report = p->getReport();
            check(! speaksOfAlbum(report), "nor in Copy all");
            check(p->useOwnAnswer(R"({"album": "The verdict.", "tracks": [{"track": 1, "advice": [{"action": "A"}, {"action": "B"}, {"action": "C"}, {"action": "D"}, {"action": "E"}]}]})").isEmpty()
                      && p->getView()->notes.tracks[0].size() == 5, "five notes of an AI fit");
            const auto pdf = pdfText(makePdfReport(*p->getView(), p->readSettings(), {}));
            check(pdf.contains("WHOLE SONG, AI ENGINEER") && pdf.contains("The verdict.") && ! speaksOfAlbum(pdf), "nor in the PDF report");
            std::unique_ptr<LoudnalyzerEditor> e(dynamic_cast<LoudnalyzerEditor*>(p->createEditor()));
            e->refresh();
            const auto shown = e->getAdviceText().getText();
            check(shown.contains("WHOLE SONG, AI ENGINEER") && ! speaksOfAlbum(shown), "nor in the window");

            const auto facts = juce::JSON::parse(ai::makeFacts(v->album, p->readSettings()));
            const auto track = facts["tracks"][0];
            check((bool) facts["album"]["single"] && ! track.hasProperty("spectrumVsAlbum") && ! track["bands"][0].hasProperty("vsAlbum"), "the AI is told, and gets no comparison of the song with itself");
            check(track.hasProperty("incomplete") && track["incomplete"].isVoid(), "and that nothing is missing");
            const auto steps = track["loudnessOverTime"];
            check((int) steps["stepSeconds"] == 5 && steps["lufs"].size() == 6, "loudness over time: " + juce::JSON::toString(steps, true));
            std::cout << "  facts of a single: " << ai::makeFacts(v->album, p->readSettings()).length() << " characters" << std::endl;
            // makeOwnRequest reads the facts again and writes them with spaces.
            check(p->getOwnRequest().contains("\"incomplete\": null"), "a null stays one in the request by hand");
        }
        {
            auto p = makePlugin(rate);
            play(*p, song, 0, at(28.0));
            const auto v = p->getView();
            const auto& t = v->album.tracks[0];
            check(! t.stats.wholeHeard && t.stats.startHeard && ! t.stats.endHeard && t.stats.missingSeconds == 0.0, "stopped with the last sound: only the end is open");
            const auto words = allWords(v->album);
            check(words.contains("Let it play a few seconds past the end") && ! words.contains("not measured"), "and the advice says that");
            check(juce::JSON::parse(ai::makeFacts(v->album, p->readSettings()))["tracks"][0]["incomplete"] == "end", "so does the request");
        }
        {
            auto p = makePlugin(rate);
            play(*p, song, at(3.0));
            const auto& t = p->getView()->album.tracks[0];
            check(! t.stats.startHeard && t.stats.endHeard && allWords(p->getView()->album).contains("Start playing a second before the song"), "started inside the song: the start is open");
        }
        {
            // Three holes of half a second. One of a second or more is a gap, and cuts the song in two.
            auto p = makePlugin(rate);
            auto from = 0.0;
            for (const auto hole : { 8.0, 12.0, 20.0 })
            {
                play(*p, song, at(from), at(hole), false);
                from = hole + (hole == 12.0 ? 0.8 : 0.5);
            }
            play(*p, song, at(from));
            const auto v = p->getView();
            const auto& t = v->album.tracks[0];
            checkNear(t.stats.missingSeconds, 1.8, 0.01, "holes inside the song, seconds");
            checkNear(t.stats.missingAt, 12.0, 0.01, "the longest one, on the timeline");
            check(v->album.tracks.size() == 1 && allWords(v->album).contains("part of it was not measured") && allWords(v->album).contains("0:11 into the track"), "and the advice says where");
            check(juce::String(missingPart(t.stats)) == "inside", "so does the request");

            auto q = makePlugin(rate);
            play(*q, song, 0, at(10.0), false);
            play(*q, song, at(13.0));
            check(q->getView()->album.tracks.size() == 2 && allWords(q->getView()->album).contains("Play this track from start to end"), "a long hole still makes two tracks, with the advice of an album");
            q->joinWithNext(q->getView()->album.tracks[0].stats);
            check(q->getView()->album.single && juce::String(missingPart(q->getView()->album.tracks[0].stats)) == "inside", "joined: a single with a hole");
        }

        // The rules alone, on the numbers of real measurements.
        const auto make = [](std::initializer_list<std::pair<int, float>> thirds, float lufs, float peak)
        {
            TrackStats t;
            t.start = 1.0;
            t.end = 201.0;
            t.lufs = lufs;
            t.range = 4.2f;
            t.truePeakDb = peak;
            t.shortTermMax = lufs + 2.0f;
            // What was not in those numbers falls slowly.
            auto level = -17.0f;
            for (int b = 0; b < numThirds; ++b)
            {
                level -= b > 13 ? 1.0f : 0.0f;
                t.spectrum[(size_t) b] = dbToPower(level + lufs);
            }
            for (const auto& [band, db] : thirds)
                t.spectrum[(size_t) band] = dbToPower(db + lufs);
            std::array<float, numThirds> second {};
            for (size_t b = 0; b < numThirds; ++b)
                second[b] = (float) t.spectrum[b];
            t.spectrumBySecond.assign(200, second);
            for (int n = 0; n < 200; ++n)
                t.peakBySecond.push_back({ 1.0 + n, peak });
            t.powerByPeak[150] = 1.0;
            return t;
        };
        const auto hzOf = [](const AlbumPlan& album)
        {
            juce::StringArray list;
            for (const auto& a : album.tracks[0].advice)
                if (a.hz > 0.0)
                    list.add(juce::String(juce::roundToInt(a.hz)));
            list.sortNatural();
            return list.joinIntoString(" ");
        };
        const std::initializer_list<std::pair<int, float>> versions[] = {
            { { 0, -29.3f }, { 1, -22.0f }, { 2, -13.4f }, { 3, -11.4f }, { 4, -18.2f }, { 5, -12.0f }, { 6, -10.1f }, { 7, -10.5f }, { 8, -13.8f }, { 9, -14.1f }, { 10, -10.7f }, { 11, -14.9f }, { 12, -15.8f }, { 13, -16.5f } },
            { { 0, -29.3f }, { 1, -22.0f }, { 2, -13.6f }, { 3, -11.6f }, { 4, -18.4f }, { 5, -11.6f }, { 6, -9.5f }, { 7, -9.9f }, { 8, -13.5f }, { 9, -14.3f }, { 10, -11.2f }, { 11, -15.3f }, { 12, -16.2f }, { 13, -16.7f } },
            { { 0, -29.3f }, { 1, -22.0f }, { 2, -14.6f }, { 3, -12.6f }, { 4, -17.7f }, { 5, -10.8f }, { 6, -8.0f }, { 7, -9.8f }, { 8, -13.9f }, { 9, -14.5f }, { 10, -11.3f }, { 11, -15.3f }, { 12, -16.7f }, { 13, -16.9f } } };
        const float levels[] = { -11.3f, -11.0f, -10.2f };
        for (int i = 0; i < 3; ++i)
        {
            const auto plan = makePlan({ make(versions[i], levels[i], -1.0f) }, Settings(), SongChoices());
            if (i == 0)
                std::cout << allWords(plan);
            check(hzOf(plan) == "50 198", "version " + juce::String(i + 1) + ": the hole at 50 and the bump at 198 Hz, nothing else: " + hzOf(plan));
            check(! speaksOfAlbum(allWords(plan)), "without an album");
            check(allWords(plan).contains("dB is optional"), "only the target turns it down: optional");
            const auto& p = plan.tracks[0];
            const auto facts = juce::JSON::parse(ai::makeFacts(plan, Settings()))["tracks"][0];
            checkNear((double) facts["lufs"] + (double) facts["gain"] - (double) facts["processingLoss"] + (double) facts["upwardCompression"], (double) facts["expectedLufs"], 0.21,
                      "loudness, gain and loss add up (loss " + juce::String(p.lossDb, 2) + " dB)");
        }
        const std::initializer_list<std::pair<int, float>> flat = {};
        const auto over = makePlan({ make(flat, -11.3f, 0.8f) }, Settings(), SongChoices());
        check(over.tracks[0].advice.front().action.startsWith("Bring the true peak down: it is +0.8 dBTP, 1.8 dB over") && ! allWords(over).contains("optional"), "a true peak over 0 comes first, and then the gain is not optional");
        const auto fine = makePlan({ make(flat, -14.4f, -1.5f) }, Settings(), SongChoices());
        check(hzOf(fine).isEmpty(), "a smooth spectrum: nothing stands out");
        const auto drone = makePlan({ make({ { 7, -3.0f } }, -14.0f, -1.5f) }, Settings(), SongChoices());
        check(hzOf(drone) == "99" && allWords(drone).contains("resonance"), "Resonance and the bump rule tell a place once");
        const auto pair = makePlan({ make({ { 9, -9.0f }, { 10, -23.0f } }, -14.0f, -1.5f) }, Settings(), SongChoices());
        check(hzOf(pair).containsChar(' ') == false && hzOf(pair).isNotEmpty(), "a bump next to a hole is one fact: " + hzOf(pair));
        // A target it meets already, with the peak at the ceiling.
        const auto done = makePlan({ make(flat, -14.0f, -1.0f) }, Settings(), SongChoices());
        check(done.finished && done.advice.front().action.startsWith("This song looks finished") && ! speaksOfAlbum(allWords(done)), "a finished single is a song, not an album");

        // Two songs stay as they were.
        const auto two = makePlan({ make(versions[0], -11.3f, -1.0f), [&] { auto t = make(versions[1], -11.0f, -1.0f); t.start = 210.0; t.end = 410.0; return t; }() }, Settings(), SongChoices());
        check(! two.single && hzOf(two).isEmpty() && allWords(two).contains("needs at least 3 tracks"), "two tracks keep their advice");
    }

    std::unique_ptr<LoudnalyzerProcessor> makeApp(double rate);

    /** Measurements that are kept, and what got better or worse between them. */
    void testTakes()
    {
        std::cout << "Takes" << std::endl;
        constexpr double rate = 48000.0;
        const auto rowOf = [](const Comparison& c, const char* name) -> const ComparedRow&
        {
            static const ComparedRow none;
            for (const auto& r : c.rows)
                if (r.name.startsWith(name))
                    return r;
            return none;
        };

        // The rules alone, with the numbers of three real measurements in the bass.
        {
            const auto make = [](const char* name, std::initializer_list<float> bass, float peak, float reach)
            {
                Take t { name, 1, "a", {} };
                TakeTrack x;
                x.seconds = 200.0;
                x.lufs = -11.0f;
                x.range = 5.0f;
                x.truePeakDb = peak;
                x.reachableLufs = reach;
                x.crossKnown = true;
                x.correlation.fill(0.5f);
                x.spectrumDb.fill(-30.0f);
                size_t i = 2;
                for (auto db : bass)
                    x.spectrumDb[i++] = db;
                t.tracks.push_back(x);
                return t;
            };
            const auto a = make("A", { -13.4f, -11.4f, -18.2f, -12.0f, -10.1f, -10.5f, -13.8f, -14.1f, -10.7f, -14.9f, -15.8f, -16.5f }, 0.8f, -15.0f);
            const auto b = make("B", { -13.6f, -11.6f, -18.4f, -11.6f, -9.5f, -9.9f, -13.5f, -14.3f, -11.2f, -15.3f, -16.2f, -16.7f }, -1.0f, -14.0f);
            auto c = make("C", { -14.6f, -12.6f, -17.7f, -10.8f, -8.0f, -9.8f, -13.9f, -14.5f, -11.3f, -15.3f, -16.7f, -16.9f }, -0.5f, -14.1f);
            c.tracks[0].correlation[1] = -0.6f;
            c.tracks[0].balanceDb = 2.5f;
            const Settings s;
            const auto r = compareTakes({ &a, &b, &c }, 0, s);
            for (const auto& row : r.rows)
                std::cout << "    " << row.name << ": " << row.values[0] << " | " << row.values[1] << " | " << row.values[2] << std::endl;
            const auto is = [&](const char* name, Verdict second, Verdict third)
            {
                const auto& row = rowOf(r, name);
                check(row.judged && row.verdicts.size() == 3 && row.verdicts[0] == Verdict::none && row.verdicts[1] == second && row.verdicts[2] == third, juce::String("judged: ") + name);
            };
            is("True peak", Verdict::better, Verdict::worse);
            is("Short of the target", Verdict::better, Verdict::same);
            is("Bumps and gaps", Verdict::same, Verdict::better);
            is("Mono", Verdict::same, Verdict::worse);
            is("Balance", Verdict::same, Verdict::worse);
            check(r.better[1] == 2 && r.worse[1] == 0 && r.better[2] == 1 && r.worse[2] == 3, "and counted");
            check(rowOf(r, "Bumps").values[0].contains("50 Hz -") && rowOf(r, "Bumps").values[0].contains("198 Hz +"), "names the places: " + rowOf(r, "Bumps").values[0]);
            for (const auto& row : r.rows)
                if (! row.judged)
                    check(std::all_of(row.verdicts.begin(), row.verdicts.end(), [](Verdict v) { return v == Verdict::none; }), "a matter of taste: " + row.name);
            check(rowOf(compareTakes({ &a, &b }, 5, s), "Loudness").values[0] == "-", "a track that is not in a take");
            check(compareTakes({}, 0, s).rows.size() == r.rows.size(), "nothing chosen does not crash");
            c.setup = "b";
            c.tracks[0].seconds = 100.0;
            c.tracks[0].whole = false;
            check(compareTakes({ &a, &c }, 0, s).notes.size() == 3, "says when settings, length or an open end make it less certain");

            const auto text = writeTakes({ a, b, c });
            const auto back = readTakes(text);
            check(back.size() == 3 && back[1].name == "B" && isSameMeasurement(back[2], c) && ! back[2].tracks[0].whole && std::abs(back[2].tracks[0].correlation[1] + 0.6f) < 0.01f, "written and read, " + juce::String(text.length() / 3) + " characters each");
            check(readTakes("nonsense").empty() && readTakes("[1, {}, {\"tracks\": []}, {\"tracks\": [{\"lufs\": \"x\", \"spectrum\": 5}]}]").size() == 1 && readTakes(text.substring(0, text.length() / 2)).empty(), "damaged text does no harm");
        }

        // The whole way, in the window.
        Audio song(2, (int) (20.0 * rate)), louder(2, song.getNumSamples());
        song.clear();
        louder.clear();
        addTrack(song, rate, 1.0, 16.0, 0.3f, 0.0f, 5);
        addTrack(louder, rate, 1.0, 16.0, 0.3f, 0.0f, 5);
        for (int i = (int) rate; i < (int) (17.0 * rate); ++i)
            louder.setSample(0, i, louder.getSample(0, i) * 2.0f);   // the left side by 6 dB
        auto p = makePlugin(rate);
        std::unique_ptr<LoudnalyzerEditor> e(dynamic_cast<LoudnalyzerEditor*>(p->createEditor()));
        auto& panel = e->getTakesPanel();
        panel.open(0);
        check(panel.keep().isNotEmpty() && p->getTakes().empty(), "nothing measured, nothing to keep");
        play(*p, song);
        const auto gain = p->getView()->album.tracks[0].gainDb;
        check(panel.keep().isEmpty() && p->getTakes().size() == 1 && p->getTakes()[0].name == "Take 1", "kept");
        check(panel.keep().contains("already") && p->getTakes().size() == 1, "not twice");
        p->clearAlbum();
        check(p->getTakes().size() == 1, "stays when the measurement is reset");
        play(*p, louder);
        panel.open(0);
        const auto& c = panel.getComparison();
        check(c.better.size() == 2 && rowOf(c, "Balance").verdicts.back() == Verdict::worse, "the new mix next to it: balance got worse");
        check(panel.keep().isEmpty() && p->getTakes().size() == 2, "kept too");
        p->clearAlbum();
        play(*p, song);
        panel.open(0);
        check(panel.getComparison().better.size() == 2, "the first mix again is no new take");
        check(p->getView()->album.tracks[0].gainDb == gain, "and no gain changed");
        auto takes = p->getTakes();
        while (takes.size() < maxTakes)
        {
            takes.push_back(takes[0]);
            takes.back().time = takes[takes.size() - 2].time + 1;
        }
        p->setTakes(takes);
        panel.open(0);
        check(panel.getComparison().better.size() == 3 && ! panel.choose(0, true) && panel.getComparison().better.size() == 3, "three side by side, never four");
        check(panel.choose(19, false) && panel.choose(0, true) && panel.getComparison().better.size() == 3, "one out, another in");
        play(*p, sine(rate, 5.0, 440.0, 0.1f));
        check(panel.keep().contains("Delete one") && p->getTakes().size() == maxTakes, "full: says so, and throws nothing away");
        check(! p->getOwnRequest().contains("Take 1"), "the AI does not get them");

        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(rate);
        check(q->getTakes().empty(), "another project has none");
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(q->getTakes().size() == maxTakes, "saved with the project");
        {
            auto app = makeApp(rate);
            app->setTakes({ takes[0], takes[1] });
        }
        LoudnalyzerProcessor again;
        again.useFiles();
        check(again.getTakes().size() == 2, "the app has them when it opens again");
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
            check(service.received.contains("reasoning_effort"), "asks for short thinking");
            const auto body = juce::JSON::parse(service.received.fromFirstOccurrenceOf("\r\n\r\n", false, false));
            check(body["model"] == "test-model" && body["messages"][1]["content"] == "prompt \"text\"", "right body");
        }
        {
            FakeService service("200 OK", R"({"status":"completed","output":[{"type":"reasoning","content":[],"summary":[]},{"type":"message","role":"assistant","content":[{"type":"output_text","text":"hel"},{"type":"output_text","text":"lo"}]}]})");
            ai::Client client;
            juce::WaitableEvent finished;
            client.ask({ service.url(), "test-model", "secret-key", ai::Account::Api::responses }, "system text", "prompt", [&](const juce::String& t, const juce::String& e)
            {
                text = t;
                error = e;
                finished.signal();
            });
            check(finished.wait(10000) && text == "hello" && error.isEmpty(), "OpenAI: gets the answer: " + text + error);
            service.waitForThreadToExit(3000);
            check(service.received.startsWith("POST /v1/responses "), "OpenAI: right address");
            const auto body = juce::JSON::parse(service.received.fromFirstOccurrenceOf("\r\n\r\n", false, false));
            check(body["instructions"] == "system text" && body["input"] == "prompt" && body["reasoning"]["effort"] == "low", "OpenAI: right body");
            check(body["store"].isBool() && ! (bool) body["store"], "OpenAI: asks not to keep it");
        }
        check(ai::isOpenAi("https://api.openai.com/v1") && ai::isOpenAi("https://eu.api.openai.com/v1/") && ! ai::isOpenAi("https://openrouter.ai/api/v1")
                  && ! ai::isOpenAi("https://generativelanguage.googleapis.com/v1beta/openai") && ! ai::isOpenAi("https://api.openai.com.example.com"),
              "only OpenAI itself gets its own API");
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

        for (const auto* field : { "single", "incomplete", "processingLoss", "loudnessOverTime", "stepSeconds", "shortTermMax", "spectrumLevel" })
            check(ai::systemPrompt().contains(field), juce::String("the prompt explains ") + field);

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

        // By hand, with an AI outside of the plugin.
        {
            auto p = makePlugin(48000.0);
            check(p->useOwnAnswer(good).isNotEmpty(), "no answer without an album");
            play(*p, makeAlbum(48000.0));
            const auto request = p->getOwnRequest();
            const auto facts = juce::JSON::parse(request.fromLastOccurrenceOf("```json", false, false).upToLastOccurrenceOf("```", false, false));
            check(request.contains("# The job") && request.contains("JSON Schema") && request.contains("You are a mastering engineer") && facts["tracks"].size() == 3,
                  "one text with prompt, schema and facts, " + juce::String(request.length()) + " characters");
            check(facts["tracks"][1]["start"] == "0:24" && facts["tracks"][1]["spectrumLevel"].isObject() && facts["tracks"][1]["bands"][0].hasProperty("level"), "with start and own levels");
            check(p->useOwnAnswer("I cannot do that").isNotEmpty() && p->getView()->notes.album.isEmpty(), "a useless answer gives an error and changes nothing");
            check(p->useOwnAnswer(good).isEmpty() && p->getView()->notes.album == "Fine." && ! p->getView()->notesAreOld, "a good one shows up like the built-in analysis");
            p->getOwnRequest();
            p->joinWithNext(p->getView()->album.tracks[0].stats);
            p->update(true);
            check(p->getView()->notes.tracks.empty(), "not shown for another number of songs");
        }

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

        FileOptions sourceNames;
        sourceNames.pattern = "%n - %f";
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
            const auto r = splitExport({ file }, {}, Settings(), sourceNames, always);
            check(r.error.isEmpty() && r.songs.size() == 3 && ! r.followsTable, juce::String(bits) + " bit, nothing known: 3 songs by silence " + r.error);
            check(std::all_of(r.songs.begin(), r.songs.end(), isCopy), "copied sample for sample");
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(r.songs.front().file), true));
            check((int) reader->bitsPerSample == bits && reader->sampleRate == rate, "same bit depth and rate");
        }

        // From 10.35 s on the timeline: inside the first song, and not on a whole second.
        const auto file = folder.getChildFile("part.wav");
        writeWav(file, corrected, rate, 24, (int) (10.35 * rate));
        const auto r = splitExport({ file }, known, Settings(), sourceNames, always);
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
        const auto again = splitExport({ file }, known, Settings(), sourceNames, always);
        check(again.folder != r.folder && r.songs[0].file.existsAsFile(), "a second time makes a new folder");

        // Another album than the one in the table.
        Audio other(2, (int) (70.0 * rate));
        other.clear();
        addTrack(other, rate, 0.0, 9.0, 0.3f, 0.0f, 5);
        addTrack(other, rate, 12.0, 45.0, 0.3f, 0.0f, 6);
        addTrack(other, rate, 60.0, 10.0, 0.3f, 0.0f, 7);
        const auto otherFile = folder.getChildFile("other.wav");
        writeWav(otherFile, other, rate, 24);
        const auto o = splitExport({ otherFile }, known, Settings(), sourceNames, always);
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
        const auto m = splitExport(files, known, Settings(), sourceNames, always);
        check(m.songs.size() == 3 && m.songs[0].file.getFileName() == "01 - c.wav" && m.songs[1].file.getFileName() == "02 - a.wav"
                  && m.songs[2].file.getFileName() == "03 - b.wav", "one file per track: in the order of the timeline, the empty one left out");
        check(std::all_of(m.songs.begin(), m.songs.end(), [](const SplitSong& s) { return std::abs(s.end - s.start - 20.0) < 0.5; }), "without the silence");

        auto longer = Settings();
        longer.splitSilenceSeconds = 0.5f;
        const auto l = splitExport({ file }, known, longer, sourceNames, always);
        check(l.songs.size() == 2 && std::abs(r.songs[1].start - l.songs[1].start - 0.4) < 0.001, "keeps more silence when asked");

        const auto before = folder.getNumberOfChildFiles(juce::File::findDirectories);
        const auto stopped = splitExport({ file }, known, Settings(), sourceNames, [](float x) { return x < 0.9f; });
        check(stopped.error == "Stopped" && folder.getNumberOfChildFiles(juce::File::findDirectories) == before, "stopping leaves nothing behind");
        const auto text = folder.getChildFile("text.wav");
        text.replaceWithText("not audio");
        check(splitExport({ text }, known, Settings(), sourceNames, always).error.contains("not a WAV"), "a file that is no audio gives an error");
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
        const auto fresh = makePlugin(rate, 2, true);
        check(near(fresh->readSettings(), Settings()), "a new plugin has the defaults");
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
                                         std::pair("gluePart", 90.0f), std::pair("glueTime", 50.0f), std::pair("limiterRelease", 10.0f),
                                         std::pair("upwardMax", 6.0f), std::pair("upwardRatio", 10.0f), std::pair("upwardRelease", 20.0f), std::pair("peakMax", 6.0f) })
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
        expected.upward = expected.peakControl = expected.monoRepair = expected.toneMatch = false;
        check(near(p->readSettings(), expected), "Reset brings back the defaults, and touches nothing else");
    }

    /** Waits for another thread, 20 seconds at most. */
    bool waitFor(const std::function<bool()>& done)
    {
        for (int i = 0; i < 2000 && ! done(); ++i)
            juce::Thread::sleep(10);
        return done();
    }

    bool allMeasured(const LoudnalyzerProcessor& p)
    {
        const auto v = p.getView();
        return ! v->album.tracks.empty() && std::all_of(v->album.tracks.begin(), v->album.tracks.end(), [](const Proposal& t) { return t.measured; });
    }

    /** Songs are measured one by one at low priority: on a busy computer that takes long. Says so, to tell slow from stuck. */
    bool waitForLevels(const LoudnalyzerProcessor& p)
    {
        const auto start = juce::Time::getMillisecondCounter();
        for (int tries = 0; tries < 3 && ! waitFor([&] { return allMeasured(p); }); ++tries) {}
        if (const auto taken = juce::Time::getMillisecondCounter() - start; taken > 10000)
            std::cout << "    measuring the levels took " << taken / 1000 << " s" << std::endl;
        return allMeasured(p);
    }

    /** Records all of it. In parts that fit in the queue: far faster than real time, a slow disk loses some of the whole. */
    bool recordAll(LoudnalyzerProcessor& p, const Audio& album)
    {
        p.setRecording(true);
        const auto end = album.getNumSamples() / p.getSampleRate() - 1.0;
        const auto part = (int) (15.0 * p.getSampleRate());
        for (int from = 0; from < album.getNumSamples() && ! p.player.hasAll(0.0, end); from += part)
        {
            const auto to = juce::jmin(from + part, album.getNumSamples());
            play(p, album, from, to, to == album.getNumSamples());
            waitFor([&] { return ! p.player.isBusy(); });
        }
        return p.player.hasAll(0.0, end);
    }

    /** What comes out while the host is stopped, at the pace of a sound card or a little faster. */
    Audio listen(LoudnalyzerProcessor& p, int samples, int channels = 2)
    {
        FakeHost host;
        host.playing = false;
        p.setPlayHead(&host);
        juce::MidiBuffer midi;
        Audio out(channels, samples);
        out.clear();
        for (int at = 0; at + 480 <= samples; at += 480)
        {
            Audio part(out.getArrayOfWritePointers(), channels, at, 480);
            countAllocations = true;
            p.processBlock(part, midi);
            countAllocations = false;
            juce::Thread::sleep(3);
        }
        p.setPlayHead(nullptr);
        return out;
    }

    /** Sample at which the player starts to be heard. */
    int firstSound(const Audio& a)
    {
        for (int i = 0; i < a.getNumSamples(); ++i)
            if (std::abs(a.getSample(0, i)) > 1.0e-6f)
                return i;
        return -1;
    }

    /** Biggest difference, in dB, for the best place of `part` near `at` in `whole`. */
    float bestMatch(const Audio& part, int skip, int length, const Audio& whole, int at, int range)
    {
        auto best = 1.0e9f;
        for (int shift = -range; shift <= range; ++shift)
        {
            auto worst = 0.0f;
            for (int i = 0; i < length && worst < best; ++i)
                worst = juce::jmax(worst, std::abs(part.getSample(0, skip + i) - whole.getSample(0, at + shift + i)));
            best = juce::jmin(best, worst);
        }
        return gainToDb(best);
    }

    /** More than the disk can take at once: a second with a hole must not count as recorded. */
    void testRecordingHoles()
    {
        constexpr double rate = 48000.0;
        constexpr int seconds = 120;
        Player player;
        player.prepare(rate, 2);
        player.setRecording(true);
        const auto level = [](juce::int64 at) { return 0.1f + 0.0001f * (float) (at % 7919); };
        // Made before, so that recording is nothing but copying: no disk keeps up with that.
        Audio sound(1, (int) (seconds * rate));
        for (int i = 0; i < sound.getNumSamples(); ++i)
            sound.setSample(0, i, level(i));
        const auto record = [&](int step)
        {
            for (int from = 0; from < seconds; from += step)
            {
                const auto* data = sound.getReadPointer(0, (int) (from * rate));
                player.capture(&data, 1, (int) (step * rate), (juce::int64) (from * rate));
                player.cut();   // the host stops
                waitFor([&] { return ! player.isBusy(); });
            }
        };
        const auto wrong = [&]
        {
            auto count = 0;
            std::vector<float> frames;
            for (int s = 0; s < seconds; ++s)
            {
                if (! player.has(s + 0.5))
                    continue;
                auto good = player.readSecond(s, frames);
                for (int i = 0; i < (int) rate && good; ++i)
                    good = std::abs(frames[(size_t) i * 2] - level((juce::int64) (s * rate) + i)) < 1.0e-5f;
                count += good ? 0 : 1;
            }
            return count;
        };
        record(seconds);
        auto missing = 0;
        for (int s = 0; s < seconds; ++s)
            missing += player.has(s + 0.5) ? 0 : 1;
        check(player.getProblem() == Player::Problem::tooSlow && missing > 0 && ! player.hasAll(0.0, seconds), "too fast for the disk: " + juce::String(missing) + " of " + juce::String(seconds) + " s are missing");
        check(wrong() == 0, "no second with a hole counts as recorded: " + juce::String(wrong()));
        record(10);
        check(player.hasAll(0.0, seconds) && wrong() == 0, "played again: all there");
        check(player.getProblem() == Player::Problem::none, "and the warning is gone");
    }

    void testPlayer()
    {
        std::cout << "Player" << std::endl;
        testRecordingHoles();
        constexpr double rate = 48000.0;
        const auto album = makeAlbum(rate);
        auto p = makePlugin(rate);
        play(*p, album, 0, (int) (25.0 * rate));
        check(! p->playFrom(5.0) && p->player.getFile() == juce::File(), "Record off: no recording, no file, no player");

        p->setRecording(true);
        allocations = 0;
        const auto heard = play(*p, album);
        check(allocations == 0, "no allocation in processBlock while recording: " + juce::String(allocations));
        const auto latency = p->getLatencySamples();
        auto same = true;
        for (int i = latency; i < album.getNumSamples() && same; ++i)
            same = heard.getSample(0, i) == album.getSample(0, i - latency);
        check(same, "Listen stays bit for bit the same while recording");
        waitFor([&] { return ! p->player.isBusy(); });
        check(recordAll(*p, album), "recorded");
        check(p->player.getProblem() == Player::Problem::none && p->player.getFile().existsAsFile(), "a temporary file, nothing lost");
        const auto firstFile = p->player.getFile();

        // What Correct the sound would give, from another plugin with the same measurements, those of the recording too.
        check(waitForLevels(*p), "and its levels measured");
        juce::MemoryBlock measured;
        p->getStateInformation(measured);
        auto q = makePlugin(rate);
        q->setStateInformation(measured.getData(), (int) measured.getSize());
        set(*q, LoudnalyzerProcessor::modeId, 1.0f);
        const auto exported = play(*q, album);

        constexpr int skip = 4800, length = 24000, at = (int) (30.0 * rate);
        check(! p->playFrom(30.0) && ! p->player.isPlaying(), "no player in Listen");
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        p->player.sameLoudness = false;
        p->player.corrected = false;
        allocations = 0;
        check(p->playFrom(30.0), "plays from the middle of a song");
        const auto a = listen(*p, 96000);
        const auto firstA = firstSound(a);
        check(firstA >= 0, "it is heard");
        check(allocations == 0, "no allocation in processBlock while playing: " + juce::String(allocations));
        const auto differenceA = bestMatch(a, firstA + skip, length, album, at + skip, 600);
        check(differenceA < -99.0f, "A is the original, difference " + juce::String(differenceA, 0) + " dB");
        check(p->player.getSeconds() > 30.5 && p->player.getSeconds() < 32.5, "the place that is heard: " + juce::String(p->player.getSeconds(), 1));

        p->player.corrected = true;
        p->playFrom(30.0);
        const auto b = listen(*p, 96000);
        const auto difference = bestMatch(b, firstSound(b) + skip, length, exported, at + latency + skip, 600);
        check(difference < -60.0f, "B is what an export gives, difference " + juce::String(difference, 0) + " dB");

        // As loud as the ear hears it: with the weighting of LUFS.
        const auto powerOf = [](const Audio& x, int from, int n, double sampleRate = 48000.0)
        {
            const auto shelf = Biquad::kShelf(sampleRate), highPass = Biquad::kHighPass(sampleRate);
            Biquad::State s1, s2;
            double sum = 0.0;
            for (int i = from; i < from + n; ++i)
            {
                const auto y = highPass.process(shelf.process(x.getSample(0, i), s1), s2);
                sum += y * y;
            }
            return powerToDb(sum / n);
        };
        p->player.sameLoudness = true;
        p->playFrom(26.0);
        const auto matchedB = listen(*p, (int) (9.0 * rate));
        p->player.corrected = false;
        p->playFrom(26.0);
        const auto matchedA = listen(*p, (int) (9.0 * rate));
        const auto seven = (int) (7.0 * rate);
        checkNear(powerOf(matchedB, firstSound(matchedB) + skip, seven) - powerOf(matchedA, firstSound(matchedA) + skip, seven), 0.0, 1.0, "Match volume: B against A, dB");

        // The meters show what is heard, and the album does not notice.
        const auto measurements = [&]
        {
            juce::String s;
            for (const auto& t : p->getView()->album.tracks)
                s << t.stats.start << " " << t.stats.end << " " << t.stats.lufs << " " << t.stats.truePeakDb << "|";
            for (const auto& r : p->getView()->results)
                s << r.lufs << " " << r.truePeakDb << "|";
            return s;
        };
        set(*p, LoudnalyzerProcessor::glueId, 1.0f);
        set(*p, LoudnalyzerProcessor::multibandId, 1.0f);
        p->update(true);
        // The gain moves once more when the levels are known, so not while the meters are read.
        waitForLevels(*p);
        const auto before = measurements();
        p->player.sameLoudness = false;
        p->player.corrected = true;
        p->player.takeLimiterReduction();
        for (auto& t : p->live.thirds)
            t = 0.0f;
        allocations = 0;
        p->playFrom(26.0);
        const auto metered = listen(*p, (int) (5.0 * rate));
        check(allocations == 0, "no allocation in processBlock with the meters on: " + juce::String(allocations));
        check(p->isHeard() && ! p->live.playing, "the player is heard, the host is stopped");
        p->update(true);
        checkNear(p->live.shortTerm, powerOf(metered, metered.getNumSamples() - 3 * 48000, 3 * 48000) - 0.691 + (metered.getNumChannels() > 1 ? 3.01 : 0.0), 1.0, "short term LUFS of what the player plays");
        // It moves with the song, so against the same 400 ms. The meter can be a frame or two behind.
        auto nearest = 100.0;
        for (int late = 0; late <= 14400; late += 480)
        {
            const auto played = powerOf(metered, metered.getNumSamples() - 19200 - late, 19200) - 0.691 + (metered.getNumChannels() > 1 ? 3.01 : 0.0);
            nearest = juce::jmin(nearest, std::abs(played - p->live.momentary));
        }
        checkNear(nearest, 0.0, 1.0, "momentary LUFS too, dB off");
        check(p->live.peakDb > -40.0f, "and the peak");
        check(std::any_of(p->live.thirds.begin(), p->live.thirds.end(), [](const auto& t) { return t > 1.0e-6f; }), "the spectrum moves");
        checkNear(p->getLiveSeconds(), 30.9, 0.6, "the play heads follow the player");
        auto worksB = false;
        for (int i = 0; i < 100 && ! worksB; ++i)
        {
            listen(*p, 4800);
            worksB = p->getGlueReduction() < 0.0f || p->getBandReduction(1) < 0.0f || p->getBandReduction(2) < 0.0f;
        }
        check(worksB, "the compressors show what they do to the corrected sound");
        p->player.corrected = false;
        listen(*p, 9600);
        check(p->getGlueReduction() == 0.0f && p->getBandReduction(1) == 0.0f, "and nothing while the original is heard");
        p->update(true);
        check(before.isNotEmpty() && measurements() == before, "the player changes no measurement");
        set(*p, LoudnalyzerProcessor::glueId, 0.0f);
        set(*p, LoudnalyzerProcessor::multibandId, 0.0f);
        p->update(true);

        p->playFrom(30.0);
        listen(*p, 9600);
        set(*p, LoudnalyzerProcessor::modeId, 0.0f);
        listen(*p, 9600);
        check(! p->player.isPlaying() && firstSound(listen(*p, 9600)) < 0, "changing to Listen silences the player");
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);

        // Never into a recording or an export.
        p->playFrom(30.0);
        listen(*p, 9600);
        check(p->player.isPlaying(), "playing");
        const auto fromHost = play(*p, album, 0, 48000);   // only silence there
        same = firstSound(fromHost) < 0;
        check(same && ! p->player.isPlaying(), "the host starts: the player is silent from the first sample");
        p->setNonRealtime(true);
        p->playFrom(30.0);
        check(firstSound(listen(*p, 24000)) < 0 && ! p->player.isPlaying(), "silent in an offline export");
        p->setNonRealtime(false);

        // Another sample rate, as after an export at 44.1 kHz.
        p->prepareToPlay(44100.0, 1024);
        p->setRateAndBufferSizeDetails(44100.0, 1024);
        p->player.sameLoudness = false;
        check(p->playFrom(30.0), "still there at another sample rate");
        const auto slower = listen(*p, 88200);
        checkNear(powerOf(slower, firstSound(slower) + skip, 44100, 44100.0), powerOf(album, at + 5200, 48000), 0.5, "resampled level");

        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto r = makePlugin(rate);
        r->setStateInformation(state.getData(), (int) state.getSize());
        check(r->player.isRecording() && ! r->playFrom(30.0), "a reopened project records again, but the old sound is gone");

        p->clearAlbum();
        check(! p->player.has(30.0) && waitFor([&] { return ! firstFile.exists(); }), "Reset measurement deletes the file");
        p->prepareToPlay(rate, 1024);
        p->setRateAndBufferSizeDetails(rate, 1024);
        play(*p, album, 0, 48000 * 5);
        listen(*p, 9600);
        check(p->player.getFile() == juce::File(), "Correct records nothing");
        set(*p, LoudnalyzerProcessor::modeId, 0.0f);
        play(*p, album, 0, 48000 * 5);
        check(waitFor([&] { return p->player.getFile().existsAsFile(); }), "and it records again");
        const auto secondFile = p->player.getFile();
        p = nullptr;
        check(secondFile != juce::File() && ! secondFile.exists(), "closing the plugin deletes the file");
    }

    void testExportRecorded()
    {
        std::cout << "Export as split tracks" << std::endl;
        const auto always = [](float) { return true; };
        for (const auto& [rate, channels] : { std::pair(48000.0, 2), std::pair(44100.0, 1) })
        {
            const auto album = makeAlbum(rate, channels);
            const auto folder = juce::File::createTempFile("tracks");
            folder.createDirectory();
            auto p = makePlugin(rate, channels);
            play(*p, album);
            check(! p->canExportTracks(), "not without a recording");
            recordAll(*p, album);
            check(p->canExportTracks(), "possible once recorded");

            // The same through the host.
            set(*p, LoudnalyzerProcessor::modeId, 1.0f);
            // Both need the same gains, so not one before the levels are measured and one after.
            waitForLevels(*p);
            const auto exported = play(*p, album);
            const auto latency = p->getLatencySamples();
            const auto view = p->getView();
            const FileOptions names;
            const auto r = exportRecorded(p->player, view->album, view->loudness, p->readSettings(), names, folder, always);
            check(r.error.isEmpty() && r.songs.size() == 3 && r.missing.empty(), "3 files " + r.error);
            for (size_t i = 0; i < r.songs.size(); ++i)
            {
                const auto& s = r.songs[i];
                juce::WavAudioFormat format;
                std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(s.file), true));
                Audio a((int) reader->numChannels, (int) reader->lengthInSamples);
                reader->read(&a, 0, a.getNumSamples(), 0, true, true);
                const auto name = s.file.getFileName();
                check(reader->sampleRate == rate && (int) reader->numChannels == channels && reader->bitsPerSample == 24, name + ": rate, channels and 24 bit");
                const auto& t = view->album.tracks[i].stats;
                check(s.start <= t.start && s.end >= t.end && std::abs(a.getNumSamples() / rate - 20.0) < 0.7, "all of the song, without the silence");
                const auto at = (int) std::llround(s.start * rate) + latency;
                auto worst = 0.0f;
                for (int ch = 0; ch < channels; ++ch)
                    for (int k = 0; k < a.getNumSamples() && at + k < exported.getNumSamples(); ++k)
                        worst = juce::jmax(worst, std::abs(a.getSample(ch, k) - exported.getSample(ch, at + k)));
                check(gainToDb(worst) < -60.0f, "the same as an export from the host, difference " + juce::String(gainToDb(worst), 0) + " dB");
                checkNear(s.lufs, view->album.tracks[i].expectedLufs, 0.5, "loudness");
                check(s.truePeakDb <= p->readSettings().ceilingDb + 0.1f, "under the ceiling: " + juce::String(s.truePeakDb, 1));
            }

            const auto folders = [&folder] { return folder.getNumberOfChildFiles(juce::File::findDirectories); };
            const auto again = exportRecorded(p->player, view->album, view->loudness, p->readSettings(), names, folder, always);
            check(again.folder != r.folder && folders() == 2, "a second time makes a new folder");
            const auto stopped = exportRecorded(p->player, view->album, view->loudness, p->readSettings(), names, folder, [](float x) { return x < 0.5f; });
            check(stopped.error == "Stopped" && folders() == 2, "stopping leaves nothing behind");
            auto cleared = false;
            const auto lost = exportRecorded(p->player, view->album, view->loudness, p->readSettings(), names, folder, [&](float x)
            {
                if (x > 0.3f && ! cleared)
                {
                    cleared = true;
                    const auto before = p->player.getChanges();
                    p->player.clear();
                    waitFor([&] { return p->player.getChanges() != before; });
                }
                return true;
            });
            check(lost.error.contains("changed") && folders() == 2, "a recording that goes away gives an error, no half files");

            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            play(*p, album, (int) (22.0 * rate), (int) (46.0 * rate));
            check(waitFor([&] { return p->canExportTracks(); }), "only the second song recorded");
            const auto one = exportRecorded(p->player, p->getView()->album, p->getView()->loudness, p->readSettings(), names, folder, always);
            check(one.songs.size() == 1 && one.songs[0].number == 2 && one.missing == std::vector<int> { 1, 3 }, "writes that one and names the others");
            folder.deleteRecursively();
        }
    }

    void testSongs()
    {
        std::cout << "Levels from the recording, and songs left alone" << std::endl;
        constexpr double rate = 48000.0;
        // Track 1 has deep rumble that the low cut takes away: the estimate does not know what that does to its peaks.
        auto album = makeAlbum(rate);
        for (int i = (int) (1.5 * rate); i < (int) (20.5 * rate); ++i)
            for (int ch = 0; ch < 2; ++ch)
                album.addSample(ch, i, 0.10f * (float) std::sin(i * juce::MathConstants<double>::twoPi * 9.0 / rate));
        auto p = makePlugin(rate);
        play(*p, album);
        const auto estimate = p->getView()->album.tracks;
        check(estimate.size() == 3 && ! estimate[0].measured, "without a recording it is an estimate");
        check(recordAll(*p, album) && waitForLevels(*p), "with one the levels are measured");
        check(p->getView()->album.tracks[0].maxGainDb > estimate[0].maxGainDb + 1.0f, "less rumble leaves room for more gain: "
              + juce::String(p->getView()->album.tracks[0].maxGainDb, 1) + " dB, estimated " + juce::String(estimate[0].maxGainDb, 1));

        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        for (const auto target : { -20.0f, -8.0f })
        {
            set(*p, LoudnalyzerProcessor::targetId, target);
            const auto settled = allMeasured(*p);
            p->chain.takeLimiterReduction();
            play(*p, album);
            const auto limited = p->chain.takeLimiterReduction();
            const auto v = p->getView();
            check(settled, "another target needs no new measurement");
            for (size_t i = 0; i < 3; ++i)
            {
                const auto name = "target " + juce::String(target, 0) + ", track " + juce::String((int) i + 1) + ", ";
                checkNear(v->results[i].lufs, v->album.tracks[i].expectedLufs, 0.1, name + "LUFS as expected");
                if (v->album.tracks[i].limitedByPeak && v->album.tracks[i].gainDb < 11.9f)
                    checkNear(v->results[i].truePeakDb, -1.0, 0.15, name + "uses all the room there is");
                check(v->results[i].truePeakDb <= -0.9f, name + "peak under the ceiling: " + juce::String(v->results[i].truePeakDb, 2));
            }
            check(limited > -0.1f, "the limiter has nothing to do: " + juce::String(limited, 2) + " dB");
        }

        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(rate);
        q->setStateInformation(state.getData(), (int) state.getSize());
        auto off = 0.0f;
        for (size_t i = 0; i < 3; ++i)
            off = juce::jmax(off, std::abs(q->getView()->album.tracks[i].gainDb - p->getView()->album.tracks[i].gainDb));
        check(allMeasured(*q) && off < 0.05f, "saved with the project, the recording is not needed: " + juce::String(off, 3) + " dB off");

        // Only the difference.
        const auto loudness = [&](double from)
        {
            p->playFrom(from);
            const auto a = listen(*p, 72000);
            const auto first = firstSound(a);
            return first < 0 ? silenceDb : gainToDb(a.getRMSLevel(0, juce::jmin(first + 4800, 47000), 24000));
        };
        set(*p, LoudnalyzerProcessor::targetId, -20.0f);
        set(*p, LoudnalyzerProcessor::glueId, 1.0f);
        waitForLevels(*p);
        p->player.corrected = true;
        const auto corrected = loudness(55.0);
        p->player.difference = true;
        allocations = 0;
        const auto changed = loudness(55.0);
        check(allocations == 0, "Difference: no allocation in processBlock");
        check(changed < corrected - 10.0f && changed > corrected - 40.0f, "only what the compressors do: " + juce::String(changed - corrected, 1) + " dB against the song");
        set(*p, LoudnalyzerProcessor::multibandId, 0.0f);
        set(*p, LoudnalyzerProcessor::glueId, 0.0f);
        const auto nothing = loudness(55.0);
        check(nothing < corrected - 70.0f, "and silence when only gain and cuts work: " + juce::String(nothing, 0) + " dB");
        p->player.difference = false;
        set(*p, LoudnalyzerProcessor::multibandId, 1.0f);

        // Leave track 2 alone.
        set(*p, LoudnalyzerProcessor::toneId, 1.0f);
        set(*p, LoudnalyzerProcessor::peakId, 1.0f);
        set(*p, LoudnalyzerProcessor::upwardId, 1.0f);
        set(*p, LoudnalyzerProcessor::targetId, -8.0f);
        p->setGainOnly(p->getView()->album.tracks[1].stats, true);
        waitForLevels(*p);
        allocations = 0;
        const auto out = play(*p, album);
        const auto t = p->getView()->album.tracks[1];
        const auto latency = p->getLatencySamples();
        const auto gain = dbToGain(t.gainDb);
        auto worst = 0.0f;
        for (int i = (int) (24.0 * rate); i < (int) (44.0 * rate); ++i)
            worst = juce::jmax(worst, std::abs(out.getSample(0, i + latency) - album.getSample(0, i) * gain));
        check(allocations == 0, "no allocation in processBlock");
        check(gainToDb(worst) < -90.0f, "left alone: every sample gets the gain and nothing else, off by " + juce::String(gainToDb(worst), 0) + " dB");
        check(t.gainOnly && t.peakDb == 0.0f && t.liftDb == 0.0f && p->getView()->album.tracks[2].liftDb > 0.0f, "the others are still corrected");
        p->getStateInformation(state);
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(q->getView()->album.tracks[1].gainOnly && ! q->getView()->album.tracks[0].gainOnly, "saved with the project");
        p->setGainOnly(p->getView()->album.tracks[1].stats, false);
        check(! p->getView()->album.tracks[1].gainOnly, "and back again");
    }

    void testRepair()
    {
        std::cout << "Mono repair and tone match" << std::endl;
        constexpr double rate = 48000.0, twoPi = juce::MathConstants<double>::twoPi;
        for (const auto hz : { 60.0, 300.0, 3000.0, 12000.0 })
        {
            QuarterTurn::State one, two;
            auto aa = 0.0, bb = 0.0, ab = 0.0;
            for (int i = 0; i < 96000; ++i)
            {
                const auto x = std::sin(i * twoPi * hz / rate);
                const auto a = QuarterTurn::straight(x, one), b = QuarterTurn::turned(x, two);
                if (i >= 48000)
                {
                    aa += a * a;
                    bb += b * b;
                    ab += a * b;
                }
            }
            check(std::abs(ab / std::sqrt(aa * bb)) < 0.02 && std::abs(aa / 24000.0 - 1.0) < 0.001 && std::abs(bb / 24000.0 - 1.0) < 0.001,
                  juce::String(hz, 0) + " Hz: a quarter turn apart, both as loud as before, " + juce::String(ab / std::sqrt(aa * bb), 4));
        }
        for (const auto db : { -2.0f, 2.0f })
        {
            const auto f = toneFilters({ 150.0f, 800.0f, 4500.0f }, { db, 0.0f, db, db }, rate);
            checkNear(powerToDb(f[0].powerAt(20.0, rate)), db, 0.35, "low shelf, dB at 20 Hz");
            checkNear(powerToDb(f[0].powerAt(5000.0, rate)), 0.0, 0.1, "and nothing at 5 kHz");
            checkNear(powerToDb(f[2].powerAt(std::sqrt(800.0 * 4500.0), rate)), db, 0.01, "bell, dB in the middle");
            checkNear(powerToDb(f[3].powerAt(20000.0, rate)), db, 0.35, "high shelf, dB at 20 kHz");
            check(f[1].b0 == 1.0 && f[1].b1 == 0.0, "a band that fits is not touched");
        }

        // A sound around 300 Hz with one side turned around, all through track 1 and for 6 s in track 2.
        const auto one = makeAlbum(rate, 1);
        Audio album(2, one.getNumSamples());
        for (int ch = 0; ch < 2; ++ch)
            album.copyFrom(ch, 0, one, 0, 0, one.getNumSamples());
        const auto low = Biquad::lowPass(400.0, rate), high = Biquad::highPass(220.0, rate);
        Biquad::State s1, s2;
        juce::Random random(3);
        for (int i = 0; i < album.getNumSamples(); ++i)
        {
            const auto t = i / rate;
            const auto noise = (float) high.process(low.process(random.nextFloat() * 2.0 - 1.0, s1), s2);
            const auto gain = t > 1.5 && t < 20.5 ? 0.6f : t > 30.0 && t < 36.0 ? 2.0f : 0.0f;
            album.addSample(0, i, gain * noise);
            album.addSample(1, i, -gain * noise);
        }
        auto p = makePlugin(rate);
        play(*p, album);
        set(*p, LoudnalyzerProcessor::multibandId, 0.0f);
        set(*p, LoudnalyzerProcessor::edgeId, 0.0f);
        set(*p, LoudnalyzerProcessor::targetId, -30.0f);
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        const auto latency = p->getLatencySamples();
        const auto before = play(*p, album);
        const auto gainsBefore = p->getView()->album.tracks;
        check(std::none_of(gainsBefore.begin(), gainsBefore.end(), [](const Proposal& t) { return t.monoWinDb[1] > 0.0f; }), "off by default");
        set(*p, LoudnalyzerProcessor::monoId, 1.0f);
        allocations = 0;
        const auto after = play(*p, album);
        check(allocations == 0, "no allocation in processBlock");
        const auto tracks = p->getView()->album.tracks;
        // Level from 220 to 400 Hz, of both sides or of their sum, without the gain.
        const auto level = [&](const Audio& a, bool mono, double from, double to, float gainDb)
        {
            Biquad::State l1, l2, r1, r2;
            auto sum = 0.0;
            for (int i = (int) (from * rate) + latency; i < (int) (to * rate) + latency; ++i)
            {
                const auto l = high.process(low.process(a.getSample(0, i), l1), l2), r = high.process(low.process(a.getSample(1, i), r1), r2);
                sum += mono ? 0.25 * (l + r) * (l + r) : 0.5 * (l * l + r * r);
            }
            return powerToDb(sum / ((to - from) * rate)) - gainDb;
        };
        for (const auto& [track, from, to] : { std::tuple(0, 3.0, 19.0), std::tuple(1, 30.5, 35.5) })
        {
            const auto name = "track " + juce::String(track + 1) + ", ";
            const auto& t = tracks[(size_t) track];
            const auto g0 = gainsBefore[(size_t) track].gainDb, g1 = t.gainDb;
            const auto won = level(after, true, from, to, g1) - level(before, true, from, to, g0);
            check(t.monoWinDb[1] > 1.0f && won > 1.0f, name + "louder in mono where it cancels: " + juce::String(won, 1) + " dB, planned " + juce::String(t.monoWinDb[1], 1));
            checkNear(level(after, false, from, to, g1) - level(before, false, from, to, g0), 0.0, 1.8, name + "as loud as before in stereo, dB");
        }
        check(tracks[2].monoWinDb == std::array<float, numBands> {}, "a track that is fine is not repaired");
        for (size_t i = 0; i < 3; ++i)
            checkNear(p->getView()->results[i].lufs, tracks[i].expectedLufs, 0.6, "track " + juce::String((int) i + 1) + ", LUFS as expected");
        auto left = 0.0, right = 0.0;
        for (int i = (int) (3.0 * rate); i < (int) (19.0 * rate); ++i)
        {
            left += after.getSample(0, i) * after.getSample(0, i);
            right += after.getSample(1, i) * after.getSample(1, i);
        }
        checkNear(powerToDb(left) - powerToDb(right), 0.0, 0.7, "the picture does not lean to one side, dB");
        check(std::any_of(tracks[0].advice.begin(), tracks[0].advice.end(), [](const Advice& a) { return a.action.contains("Mono repair brings back"); }), "the advice says so");

        // Difference has to take the same way through the filters, or it plays all of the song.
        set(*p, LoudnalyzerProcessor::modeId, 0.0f);
        check(recordAll(*p, album), "recorded");
        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        waitForLevels(*p);
        p->player.difference = true;
        p->playFrom(55.0);
        const auto rest = listen(*p, 48000);
        check(gainToDb(rest.getMagnitude(0, 0, rest.getNumSamples())) < -90.0f, "Difference: silence in a track that is not repaired");
        p->player.difference = false;

        // In mono: both sides the same, and Mono repair is heard.
        const auto inMono = [&](bool corrected)
        {
            p->player.corrected = corrected;
            p->playFrom(8.0);
            const auto x = listen(*p, 96000);
            auto apart = 0.0f;
            for (int i = 0; i < x.getNumSamples(); ++i)
                apart = juce::jmax(apart, std::abs(x.getSample(0, i) - x.getSample(1, i)));
            check(apart < 1.0e-6f, "Mono: the same on both sides");
            Biquad::State l1, l2;
            auto sum = 0.0;
            for (int i = 36000; i < 84000; ++i)
            {
                const auto y = high.process(low.process(x.getSample(0, i), l1), l2);
                sum += y * y;
            }
            return powerToDb(sum / 48000.0);
        };
        p->player.mono = true;
        p->player.sameLoudness = true;
        allocations = 0;
        const auto originalMono = inMono(false), repairedMono = inMono(true);
        check(allocations == 0, "no allocation in processBlock");
        check(repairedMono > originalMono + 2.0, "and B is louder there than A where it cancels: " + juce::String(repairedMono - originalMono, 1) + " dB");
        p->player.mono = false;
        p->player.sameLoudness = false;

        // Tone match: track 2 has less in the upper middle.
        auto toned = makeAlbum(rate);
        const auto from = (int) (24.0 * rate), length = (int) (20.0 * rate);
        const auto bell = Biquad::bell(1900.0, rate, 0.7, -6.0);
        for (int ch = 0; ch < 2; ++ch)
        {
            Biquad::State state;
            for (int i = from; i < from + length; ++i)
                toned.setSample(ch, i, (float) bell.process(toned.getSample(ch, i), state));
        }
        auto q = makePlugin(rate);
        play(*q, toned);
        set(*q, LoudnalyzerProcessor::multibandId, 0.0f);
        set(*q, LoudnalyzerProcessor::targetId, -24.0f);
        const auto off = q->getView()->album.tracks[1];
        check(off.toneDb == std::array<float, numBands> {}, "off by default");
        set(*q, LoudnalyzerProcessor::toneId, 1.0f);
        const auto t = q->getView()->album.tracks[1];
        check(t.againstAlbumDb[2] < -2.0f && t.toneDb[2] > 0.0f && t.toneDb[2] <= 2.0f, "stands out by " + juce::String(t.againstAlbumDb[2], 1) + " dB, gets " + juce::String(t.toneDb[2], 1));
        check(std::all_of(t.toneDb.begin(), t.toneDb.end(), [](float db) { return std::abs(db) <= 2.0f; }), "never more than the cap");
        check(q->getView()->album.tracks[2].toneDb[0] < 0.0f, "track 3 gets less bass: " + juce::String(q->getView()->album.tracks[2].toneDb[0], 1));
        set(*q, LoudnalyzerProcessor::modeId, 1.0f);
        allocations = 0;
        play(*q, toned);
        check(allocations == 0, "no allocation in processBlock");
        const auto v = q->getView();
        for (size_t i = 0; i < 3; ++i)
            checkNear(v->results[i].lufs, v->album.tracks[i].expectedLufs, 0.4, "track " + juce::String((int) i + 1) + ", LUFS as expected");
        const auto bandOf = [&](const TrackStats& stats)
        {
            auto sum = 0.0;
            for (int i = 18; i <= 21; ++i)
                sum += stats.spectrum[(size_t) i];
            return powerToDb(sum) - stats.lufs;
        };
        check(bandOf(v->results[1]) > bandOf(v->album.tracks[1].stats) + 0.3f, "the band really comes up: " + juce::String(bandOf(v->results[1]) - bandOf(v->album.tracks[1].stats), 1) + " dB");

        juce::MemoryBlock state;
        q->getStateInformation(state);
        auto r = makePlugin(rate);
        r->setStateInformation(state.getData(), (int) state.getSize());
        check(r->readSettings() == q->readSettings() && r->readSettings().toneMatch, "saved with the project");
    }

    ai::Notes someNotes()
    {
        ai::Notes notes;
        notes.album = juce::String(juce::CharPointer_UTF8("A coherent album \xe2\x80\x93 the third track is darker (by design?). Play it on a small speaker \\ phone."));
        notes.tracks.resize(3);
        notes.tracks[1].push_back({ Priority::high, Kind::none, "0:12", "Turn the snare down by 2 dB", "It is the highest peak of the album." });
        return notes;
    }

    juce::MemoryBlock someReport(int tracks)
    {
        auto p = makePlugin(48000.0);
        play(*p, makeAlbum(48000.0));
        set(*p, LoudnalyzerProcessor::targetId, -9.0f);
        auto view = *p->getView();
        view.notes = someNotes();
        for (int i = 3; i < tracks; ++i)
        {
            view.album.tracks.push_back(view.album.tracks[(size_t) i % 3]);
            view.results.push_back(view.results[(size_t) i % 3]);
        }
        return makePdfReport(view, p->readSettings(), { "AlienMind", juce::String(juce::CharPointer_UTF8("Caf\xc3\xa9 (live)")), "2026-12-25", { "Night Drive", "Neon Rain" } });
    }

    bool waitForFiles(LoudnalyzerProcessor& p)
    {
        for (int i = 0; i < 6000 && p.isLoading(); ++i)
            juce::Thread::sleep(10);
        return ! p.isLoading();
    }

    std::unique_ptr<LoudnalyzerProcessor> makeApp(double rate)
    {
        auto p = makePlugin(rate);
        p->useFiles();
        return p;
    }

    void testNames()
    {
        std::cout << "Names of files" << std::endl;
        const auto read = [](const juce::StringArray& names)
        {
            juce::StringArray all;
            for (const auto& s : readSongNames(names))
                all.add(juce::String(s.number) + "|" + s.title + "|" + s.artist + "|" + s.album + "|" + s.year);
            return all.joinIntoString("  ");
        };
        const auto is = [&](const juce::StringArray& names, const juce::String& expected)
        {
            const auto found = read(names);
            check(found == expected, names[0] + ": " + found + (found == expected ? juce::String() : ", expected " + expected));
        };
        is({ "01 - One", "02 - Two" }, "1|One|||  2|Two|||");
        is({ "1. One", "10. Ten" }, "1|One|||  10|Ten|||");
        is({ "01_one_thing", "02_two" }, "1|one thing|||  2|two|||");
        is({ "Track 01", "Track 02" }, "1||||  2||||");
        is({ "Band - Album (2024) - 01 - One", "Band - Album (2024) - 02 - Two" }, "1|One|Band|Album|2024  2|Two|Band|Album|2024");
        is({ "Band - 01 - One - Live", "Band - 02 - Two" }, "1|One - Live|Band||  2|Two|Band||");
        is({ "01 - A - One", "02 - B - Two" }, "1|A - One|||  2|B - Two|||");
        is({ "Band - One", "Band - Two" }, "0|One|Band||  0|Two|Band||");
        is({ "One", "99 Problems" }, "0|One|||  0|99 Problems|||");
        is({ "1-01 One", "1-02 Two", "2-01 Three" }, "1001|One|||  1002|Two|||  2001|Three|||");

        const auto sheet = readCueSheet("REM DATE 2024\nPERFORMER \"Band\"\nTITLE \"Album\"\nFILE \"a.wav\" WAVE\n  TRACK 01 AUDIO\n    TITLE \"One\"\n    INDEX 01 00:00:00\n"
                                        "  TRACK 02 AUDIO\n    TITLE \"Two\"\n    INDEX 00 03:00:00\n    INDEX 01 03:02:15\n");
        check(sheet.artist == "Band" && sheet.album == "Album" && sheet.year == "2024" && sheet.tracks.size() == 2 && sheet.tracks[1].title == "Two", "cue sheet: names");
        checkNear(sheet.tracks.size() == 2 ? sheet.tracks[1].start : 0.0, 182.2, 0.001, "and times, with frames of 1/75 s");
    }

    /** A sound card that only plays, as the app opens it. */
    struct FakeCard : juce::AudioIODevice
    {
        FakeCard() : juce::AudioIODevice("Fake", "Fake") {}
        juce::StringArray getOutputChannelNames() override { return { "Left", "Right" }; }
        juce::StringArray getInputChannelNames() override { return {}; }
        juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
        juce::Array<int> getAvailableBufferSizes() override { return { 480 }; }
        int getDefaultBufferSize() override { return 480; }
        juce::String open(const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
        void close() override {}
        bool isOpen() override { return true; }
        void start(juce::AudioIODeviceCallback*) override {}
        void stop() override {}
        bool isPlaying() override { return true; }
        juce::String getLastError() override { return {}; }
        int getCurrentBufferSizeSamples() override { return 480; }
        double getCurrentSampleRate() override { return 48000.0; }
        int getCurrentBitDepth() override { return 32; }
        juce::BigInteger getActiveOutputChannels() const override { return 3; }
        juce::BigInteger getActiveInputChannels() const override { return 0; }
        int getOutputLatencyInSamples() override { return 0; }
        int getInputLatencyInSamples() override { return 0; }
    };

    void testLoad()
    {
        testNames();
        std::cout << "An album from files" << std::endl;
        const auto root = juce::File::createTempFile("load");
        const auto folder = root.getChildFile("Some Band - Night Album (2024)");
        folder.createDirectory();
        constexpr double rate = 44100.0;

        // Quiet in the middle for 6 seconds, short, and in mono at another rate: all of that is one song per file.
        Audio first(2, (int) (20.0 * rate) + 1234);
        first.clear();
        addTrack(first, rate, 0.0, 7.0, 0.3f, 0.0f, 1);
        addTrack(first, rate, 13.0, 7.0, 0.3f, 0.0f, 2);
        Audio second(2, (int) (2.05 * rate));
        second.clear();
        addTrack(second, rate, 0.0, 2.0, 0.6f, 0.0f, 3);
        const auto third = sine(48000.0, 9.55, 997.0, dbToGain(-20.0f), 1);
        writeWav(folder.getChildFile("01 - First.wav"), first, rate, 24);
        writeWav(folder.getChildFile("02 - Second.wav"), second, rate, 16);
        writeWav(folder.getChildFile("10 - Third.wav"), third, 48000.0, 24);
        const auto untouched = folder.getChildFile("01 - First.wav").loadFileAsString().hashCode64();

        auto p = makeApp(48000.0);
        p->loadFiles({ folder.getFullPathName() });
        check(waitForFiles(*p) && p->getLoadError().isEmpty(), "read " + p->getLoadError());
        auto v = p->getView();
        check(v->exact && v->album.tracks.size() == 3, "one track per file: " + juce::String((int) v->album.tracks.size()));
        if (v->album.tracks.size() != 3)
            return;
        check(p->getTitles() == juce::StringArray { "First", "Second", "Third" }, "titles in the order of the numbers: " + p->getTitles().joinIntoString(", "));
        check(p->getAlbumText("fileArtist") == "Some Band" && p->getAlbumText("fileAlbum") == "Night Album" && p->getAlbumText("fileYear") == "2024", "artist, album and year from the folder");
        const double lengths[] = { first.getNumSamples() / rate, second.getNumSamples() / rate, 9.55 };
        for (size_t i = 0; i < 3; ++i)
            checkNear(v->album.tracks[i].stats.end - v->album.tracks[i].stats.start, lengths[i], 0.0001, "track " + juce::String((int) i + 1) + " is as long as its file");
        checkNear(v->album.tracks[2].stats.lufs, -20.0, 0.1, "a mono file plays on both sides, LUFS");
        checkNear(v->album.tracks[0].stats.truePeakDb, [&] { TruePeak t; float most = 0; for (int i = 0; i < first.getNumSamples(); ++i) most = juce::jmax(most, t.process(first.getSample(0, i))); TruePeak u;
                                                             for (int i = 0; i < first.getNumSamples(); ++i) most = juce::jmax(most, u.process(first.getSample(1, i))); return gainToDb(most); }(), 0.3, "true peak, after resampling");
        set(*p, LoudnalyzerProcessor::silenceId, -30.0f);
        set(*p, LoudnalyzerProcessor::gapId, 0.2f);
        p->update(true);
        check(p->getView()->album.tracks.size() == 3, "what counts as silence changes nothing");
        check(waitForLevels(*p), "exact levels are measured");
        check(! p->getReport().contains("DAW"), "no word about a DAW");

        p->playFrom(v->album.tracks[2].stats.start + 1.0);
        check(firstSound(listen(*p, 48000)) >= 0, "it plays");
        p->player.stop();
        {
            FakeCard card;
            juce::AudioProcessorPlayer player;
            player.setProcessor(p.get());
            player.audioDeviceAboutToStart(&card);
            p->playFrom(v->album.tracks[2].stats.start + 1.0);
            Audio out(2, 480);
            auto loudest = std::array<float, 2> {};
            for (int i = 0; i < 100; ++i)
            {
                player.audioDeviceIOCallbackWithContext(nullptr, 0, out.getArrayOfWritePointers(), 2, 480, {});
                for (int ch = 0; ch < 2; ++ch)
                    loudest[(size_t) ch] = juce::jmax(loudest[(size_t) ch], out.getMagnitude(ch, 0, 480));
                juce::Thread::sleep(5);
            }
            check(loudest[0] > 0.01f && loudest[1] > 0.01f, "also through a sound card without an input");
            p->player.stop();
            player.audioDeviceStopped();
            player.setProcessor(nullptr);
        }

        v = p->getView();
        const auto r = exportRecorded(p->player, v->album, v->loudness, p->readSettings(), FileOptions(), root, [](float) { return true; });
        check(r.error.isEmpty() && r.songs.size() == 3 && r.missing.empty(), "export: 3 songs " + r.error);
        for (size_t i = 0; i < r.songs.size(); ++i)
        {
            juce::WavAudioFormat format;
            const std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(r.songs[i].file), true));
            check(reader != nullptr && std::abs((double) reader->lengthInSamples - lengths[i] * 48000.0) <= 1.0, "song " + juce::String((int) i + 1) + " keeps its length");
            check(r.songs[i].truePeakDb <= -0.9f, "and stays under the ceiling: " + juce::String(r.songs[i].truePeakDb, 2));
            checkNear(r.songs[i].lufs, v->album.tracks[i].expectedLufs, 0.2, "LUFS as expected");
        }
        check(folder.getChildFile("01 - First.wav").loadFileAsString().hashCode64() == untouched, "the files are not changed");

        // What an export wrote comes back, whatever the files and the folder are called.
        {
            const auto tagged = root.getChildFile("Master v4");
            tagged.createDirectory();
            FileOptions o;
            o.artist = "Real Artist";
            o.album = "Real Album";
            o.year = "2026";
            juce::MemoryOutputStream png;
            juce::PNGImageFormat().writeImageToStream(juce::Image(juce::Image::RGB, 40, 40, true, juce::SoftwareImageType()), png);
            root.getChildFile("cover.png").replaceWithData(png.getData(), png.getDataSize());
            o.artwork = loadArtwork(root.getChildFile("cover.png"));
            auto written = juce::String();
            for (int i = 1; i <= 2; ++i)
            {
                const auto file = tagged.getChildFile("Wrong - 0" + juce::String(3 - i) + " - Name.wav");
                writeWav(file, sine(44100.0, 4.0, 500.0 * i, 0.1f), 44100.0, 24);
                written << finishSong(file, o, { i, 2, "Same", {} }, [](float) { return true; });
            }
            auto app = makeApp(44100.0);
            app->loadFiles({ tagged.getFullPathName() });
            check(written.isEmpty() && waitForFiles(*app) && app->getLoadError().isEmpty(), "an album with tags " + written + app->getLoadError());
            check(app->getAlbumText("fileArtist") == "Real Artist" && app->getAlbumText("fileAlbum") == "Real Album" && app->getAlbumText("fileYear") == "2026"
                      && app->getTitles() == juce::StringArray { "Same", "Same" }, "its tags win over the names");
            const auto album = readFileAlbum({ tagged.getChildFile("Wrong - 01 - Name.wav"), tagged.getChildFile("Wrong - 02 - Name.wav") });
            check(album.songs.size() == 2 && album.songs[0].file.getFileName() == "Wrong - 02 - Name.wav", "also for the order");
            check(loadArtwork(juce::File(app->getAlbumText("fileArtwork"))).data == o.artwork.data, "with the artwork");
        }

        // Something wrong: the album that is open stays when nothing was read yet.
        const auto text = root.getChildFile("text.wav");
        text.replaceWithText("not sound");
        p->loadFiles({ text.getFullPathName() });
        check(! p->isLoading() && p->getLoadError().contains("text.wav") && p->getView()->album.tracks.size() == 3, "not a sound file: " + p->getLoadError());
        Audio nothing(2, 44100 * 5);
        nothing.clear();
        writeWav(folder.getChildFile("11 - Nothing.wav"), nothing, rate, 24);
        p->loadFiles({ folder.getFullPathName() });
        check(waitForFiles(*p) && p->getLoadError().contains("11 - Nothing.wav") && p->getView()->album.tracks.empty(), "a silent file: " + p->getLoadError());
        folder.getChildFile("11 - Nothing.wav").deleteFile();

        // Again while it still reads, and closed while it reads.
        p->loadFiles({ folder.getFullPathName() });
        p->loadFiles({ folder.getChildFile("01 - First.wav").getFullPathName(), folder.getChildFile("02 - Second.wav").getFullPathName() });
        check(waitForFiles(*p) && p->getView()->album.tracks.size() == 2 && p->player.hasAll(0.0, 20.0), "opened again while it was reading");
        p->loadFiles({ folder.getFullPathName() });
        p->clearAlbum();
        juce::Thread::sleep(300);
        p->update(true);
        check(! p->isLoading() && p->getView()->album.tracks.empty() && p->getLoadError().isEmpty(), "closed while it was reading");

        // One file with everything.
        const auto whole = root.getChildFile("Band - Whole.wav");
        writeWav(whole, makeAlbum(rate), rate, 24);
        p = makeApp(rate);
        p->loadFiles({ whole.getFullPathName() });
        check(waitForFiles(*p), "one file");
        v = p->getView();
        check(! v->exact && v->album.tracks.size() == 3, "without markers its songs are found by silence: " + juce::String((int) v->album.tracks.size()));
        check(p->getAlbumText("fileArtist") == "Band" && p->getAlbumText("fileAlbum") == "Whole", "named by the file");
        check(! p->getReport().contains("DAW"), "no word about a DAW");
        whole.withFileExtension("cue").replaceWithText("TITLE \"From the sheet\"\nFILE \"Band - Whole.wav\" WAVE\nTRACK 01 AUDIO\nTITLE \"A\"\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nTITLE \"B\"\nINDEX 01 00:22:00\n");
        p->loadFiles({ whole.getFullPathName() });
        waitForFiles(*p);
        v = p->getView();
        check(v->exact && v->album.tracks.size() == 2 && p->getTitles() == juce::StringArray { "A", "B" } && p->getAlbumText("fileAlbum") == "From the sheet", "a cue sheet tells the songs");
        checkNear(v->album.tracks.back().stats.end - v->album.tracks.back().stats.start, 48.0, 0.001, "to the end of the file");
        whole.withFileExtension("cue").deleteFile();

        const auto marked = root.getChildFile("Marked.wav");
        {
            juce::StringPairArray cues;
            cues.set("NumCuePoints", "2");
            for (const auto& [i, at] : { std::pair(0, 0), std::pair(1, (int) (45.0 * rate)) })
            {
                const auto cue = "Cue" + juce::String(i);
                cues.set(cue + "Identifier", juce::String(i + 1));
                cues.set(cue + "Order", juce::String(at));
                cues.set(cue + "ChunkID", "1635017060");
                cues.set(cue + "ChunkStart", "0");
                cues.set(cue + "BlockStart", "0");
                cues.set(cue + "Offset", juce::String(at));
            }
            juce::WavAudioFormat format;
            const std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(marked.createOutputStream().release(), rate, 2, 24, cues, 0));
            const auto a = makeAlbum(rate);
            writer->writeFromAudioSampleBuffer(a, 0, a.getNumSamples());
        }
        p->loadFiles({ marked.getFullPathName() });
        waitForFiles(*p);
        v = p->getView();
        check(v->exact && v->album.tracks.size() == 2, "markers in the file tell the songs: " + juce::String((int) v->album.tracks.size()));

        {
            LoudnalyzerEditor editor(*p);
            editor.refresh();
            check(editor.isInterestedInFileDrag({ folder.getFullPathName() }), "a folder can be dropped on the window");
        }
        root.deleteRecursively();
    }

    void testReport()
    {
        std::cout << "Song titles and the PDF report" << std::endl;
        auto p = makePlugin(48000.0);
        play(*p, makeAlbum(48000.0));
        check(p->getReport().startsWith("Track\tStart"), "no titles, no column for them");
        p->setTitle(1, " Neon\tRain ");
        check(p->getTitles().size() == 2 && p->getTitles()[0].isEmpty() && p->getTitles()[1] == "Neon\tRain", "one title, on the line of its track");
        const auto lines = juce::StringArray::fromLines(p->getReport());
        check(lines[0].startsWith("Track\tTitle\tStart") && lines[2].startsWith("2\tNeon Rain\t"), "Copy all has it");
        check(! p->getOwnRequest().contains("Neon"), "the AI does not get it");
        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(48000.0);
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(q->getTitles() == p->getTitles(), "saved with the project");
        p->setTitle(1, {});
        check(p->getAlbumText(LoudnalyzerProcessor::titlesText).isEmpty(), "and gone again");

        for (const auto tracks : { 3, 40 })
        {
            const auto pdf = someReport(tracks);
            const auto* bytes = static_cast<const char*>(pdf.getData());
            const juce::String raw(juce::CharPointer_ASCII(bytes), 8);
            check(raw == "%PDF-1.4", "a PDF of " + juce::String((int) pdf.getSize() / 1024) + " KB");
            // The table at the end has to point at each object, or readers call the file damaged.
            const std::string all(bytes, pdf.getSize());
            const auto table = (size_t) std::atoll(all.c_str() + all.rfind("startxref") + 10);
            auto right = all.compare(table, 4, "xref") == 0;
            const auto objects = std::atoi(all.c_str() + table + 7) - 1;
            for (int i = 1; right && i <= objects; ++i)
            {
                const auto place = (size_t) std::atoll(all.c_str() + all.find("65535 f", table) + 9 + (size_t) (i - 1) * 20);
                const auto name = std::to_string(i) + " 0 obj";
                right = all.compare(place, name.size(), name) == 0;
            }
            check(right && objects > 6, "its table finds all " + juce::String(objects) + " objects");
            const auto text = pdfText(pdf);
            check(text.contains("(Neon Rain)") && text.contains("Turn the snare down by 2 dB") && text.contains("(Caf\\351 \\050live\\051)"), "with titles, notes and accents");
            check(text.contains("Turn down") || text.contains("Control the loudest"), "and what was measured");
            check(! text.contains("nan") && ! text.contains("inf "), "every number is one");
        }
        AlbumPlan part;
        part.tracks.resize(3);
        const auto times = [](const char* s, double from, double to)
        {
            juce::String all;
            for (const auto& l : findTimes(s, from, to))
                all << juce::String(s).substring(l.first, l.last) << "=" << juce::roundToInt(l.from) << "-" << juce::roundToInt(l.to) << " ";
            return all.trim();
        };
        check(times("Turn down one passage in the mix: 2:53 to 2:55 into the track by up to 1.9 dB", 3025.0, 3375.0) == "2:53 to 2:55=3198-3200", "a passage, from the start of the song");
        check(times("several. On the DAW timeline: 57:32 to 57:34, 57:44.", 3401.0, 3620.0) == "57:32 to 57:34=3452-3454 57:44=3464-3464", "times on the timeline");
        check(times("the highest 0:01 into the track (0:25 on the DAW timeline).", 24.0, 44.0) == "0:01=25-25 0:25=25-25", "both in one sentence");
        check(times("ratio 2:1, 12:345, 1:75, 1:02:03, 9:59 and 1.5 : 1", 0.0, 60.0).isEmpty(), "and nothing that is no time of this song");
        check(times("Listen at 1:57: Mono repair", 0.0, 200.0) == "1:57=117-117", "with a colon behind it");
        {
            auto q2 = makePlugin(48000.0);
            play(*q2, makeAlbum(48000.0));
            set(*q2, LoudnalyzerProcessor::targetId, -16.0f);
            std::unique_ptr<LoudnalyzerEditor> e(dynamic_cast<LoudnalyzerEditor*>(q2->createEditor()));
            const auto& song = q2->getView()->album.tracks[2].stats;
            e->goTo(song.start + 14.0, song.start + 17.0);
            e->refresh();
            const auto& links = e->getAdviceText().links;
            check(e->getSelectedTrack() == 2 && ! links.empty() && e->getAdviceText().getText().substring(links[0].first, links[0].last).startsWith("0:1"), "the advice on screen has them at the right letters");
            check(e->getOverview().getMarked().contains(song.start + 15.0) && e->getOverview().getShown().contains(e->getOverview().getMarked())
                      && e->getOverview().getShown().getLength() < 31.0, "a click marks the passage and zooms in");
        }
        check(estimatedTracks(part).isEmpty(), "without a recording nothing is said about estimates");
        part.tracks[0].measured = true;
        check(estimatedTracks(part).contains("tracks 2, 3 are still"), "copied too early: the songs not measured yet are named");
        AlbumView nothing;
        check(makePdfReport(nothing, Settings(), {}).getSize() > 500, "an empty album does not crash");
    }

    juce::MemoryBlock readAll(const juce::File& f)
    {
        juce::MemoryBlock b;
        f.loadFileAsData(b);
        return b;
    }

    bool contains(const juce::MemoryBlock& all, const void* part, size_t size)
    {
        const auto* from = static_cast<const char*>(all.getData());
        const auto* what = static_cast<const char*>(part);
        return size > 0 && std::search(from, from + all.getSize(), what, what + size) != from + all.getSize();
    }

    /** Tags as other programs write them, and broken ones. */
    void testForeignTags(const juce::File& folder, const FileOptions& o)
    {
        const auto wavWith = [&](const juce::MemoryBlock& tag, bool isLong)
        {
            juce::MemoryOutputStream w;
            w.write(isLong ? "RF64" : "RIFF", 4);
            w.writeInt(-1);
            w.write("WAVE", 4);
            if (isLong)
            {
                w.write("ds64", 4);
                w.writeInt(28);
                w.writeInt64(0);
                w.writeInt64(6);
                w.writeInt64(1);
                w.writeInt(0);
            }
            w.write("data", 4);
            w.writeInt(isLong ? -1 : 6);
            w.write("abcdef", 6);
            w.write("id3 ", 4);
            w.writeInt((int) tag.getSize());
            w.write(tag.getData(), tag.getSize());
            const auto file = folder.getChildFile("foreign.wav");
            file.replaceWithData(w.getData(), w.getDataSize());
            return file;
        };
        const auto tagOf = [](int version, int flags, const juce::MemoryOutputStream& frames)
        {
            juce::MemoryOutputStream t;
            t.write("ID3", 3);
            t.writeByte((char) version);
            t.writeByte(0);
            t.writeByte((char) flags);
            for (int shift = 21; shift >= 0; shift -= 7)
                t.writeByte((char) ((frames.getDataSize() >> shift) & 127));
            t.write(frames.getData(), frames.getDataSize());
            return t.getMemoryBlock();
        };
        const auto frame = [](juce::MemoryOutputStream& to, const char* id, const void* data, size_t size, bool safe)
        {
            to.write(id, 4);
            for (int i = 3; i >= 0; --i)
                to.writeByte((char) ((size >> (i * (safe ? 7 : 8))) & (safe ? 127 : 255)));
            to.writeShort(0);
            to.write(data, size);
        };

        juce::MemoryOutputStream newer;
        frame(newer, "TIT2", "\x03" "Coraz\xc3\xb3n\0Second", 16, true);
        frame(newer, "TPE1", "\x00" "Bj\xf6rk", 6, true);
        frame(newer, "TALB", "\x02\0A\0B", 5, true);
        frame(newer, "TDRC", "\x03" "2025-11-02", 11, true);
        frame(newer, "TRCK", "\x03" "7", 2, true);
        juce::MemoryOutputStream back, front;
        back.write("\x00image/png\0\x04\0", 13);
        back.write("back", 4);
        front.write("\x01image/jpeg\0\x03\xff\xfe" "C\0\0\0", 19);
        front.write(o.artwork.data.getData(), o.artwork.data.getSize());
        frame(newer, "APIC", back.getData(), back.getDataSize(), true);
        frame(newer, "APIC", front.getData(), front.getDataSize(), true);
        newer.writeRepeatedByte(0, 100);
        const auto whole = tagOf(4, 0, newer);
        for (const auto isLong : { false, true })
        {
            juce::MemoryBlock picture;
            const auto t = readSongTags(wavWith(whole, isLong), &picture);
            check(t.title == juce::String(juce::CharPointer_UTF8("Coraz\xc3\xb3n")) && t.artist == juce::String(juce::CharPointer_UTF8("Bj\xc3\xb6rk")) && t.album == "AB" && t.year == "2025" && t.number == 7,
                  juce::String(isLong ? "a long WAV: " : "") + "tags of version 2.4, in every kind of text");
            check(picture == o.artwork.data, "the front cover, not the back");
        }
        check(loadArtwork(folder.getChildFile("foreign.wav")).data == o.artwork.data, "artwork from a sound file");

        juce::MemoryOutputStream split;
        frame(split, "TPE1", "\x01\xff\x00\xfe" "A\0", 6, false);
        check(readSongTags(wavWith(tagOf(3, 0x80, split), false)).artist.isEmpty(), "a frame that is longer than the tag is left out");
        juce::MemoryOutputStream exact;
        frame(exact, "TPE1", "\x01\xff\xfe" "A\0", 5, false);
        juce::MemoryOutputStream apart;
        for (size_t i = 0; i < exact.getDataSize(); ++i)
        {
            apart.writeByte(static_cast<const char*>(exact.getData())[i]);
            if ((static_cast<const juce::uint8*>(exact.getData()))[i] == 0xff)
                apart.writeByte(0);
        }
        check(readSongTags(wavWith(tagOf(3, 0x80, apart), false)).artist == "A", "with zeros put after every 255");

        // Cut short anywhere, or with wrong bytes: it must come back, whatever it says.
        juce::Random random(1);
        const auto flac = readAll(folder.findChildFiles(juce::File::findFiles, false, "song*.flac").getFirst());
        const juce::MemoryBlock start(flac.getData(), juce::jmin(flac.getSize(), (size_t) 4000)), wav = readAll(wavWith(whole, false));
        for (int i = 0; i < 20000; ++i)
        {
            auto broken = i % 2 == 0 ? wav : start;
            if (i % 4 < 2)
                broken.setSize((size_t) random.nextInt((int) broken.getSize()));
            for (int k = 0; k < 6 && ! broken.isEmpty(); ++k)
                broken[(size_t) random.nextInt((int) juce::jmin(broken.getSize(), (size_t) 250))] = (char) random.nextInt(256);
            juce::MemoryBlock picture;
            juce::MemoryInputStream in(broken, false);
            readSongTags(in, &picture);
        }
        check(true, "20000 damaged files do no harm");
    }

    void testFiles()
    {
        std::cout << "Names, formats and tags" << std::endl;
        FileOptions o;
        const auto name = [&o](const char* pattern, SongInfo song = { 3, 12, "Night Drive", "Old file" })
        {
            o.pattern = pattern;
            return makeFileName(o, song);
        };
        const auto is = [](const juce::String& a, const char* b) { check(a == juce::String(juce::CharPointer_UTF8(b)), "\"" + a + "\""); };
        is(name(""), "03 - Night Drive");
        is(name("%a - %b (%Y) - %n - %t"), "03 - Night Drive");
        is(name("%t - %b (%Y)"), "Night Drive");
        is(name("My prefix %n of %N"), "My prefix 03 of 12");
        is(name("%n - %t", { 3, 12, "", "" }), "03 - Track 3");
        is(name("%n", { 7, 120, "", "" }), "007");
        o.artist = "AC/DC";
        o.album = "What? \"Live\"";
        o.year = "2026";
        is(name("%a - %b (%Y) - %n - %t"), "AC-DC - What 'Live' (2026) - 03 - Night Drive");
        is(name("%n - %f 100%% %q%"), "03 - Old file 100% %q%");
        is(name("%t", { 1, 1, "CON", "" }), "_CON");
        is(name("%t", { 1, 1, juce::String(juce::CharPointer_UTF8("Coraz\xc3\xb3n...")), "" }), "Coraz\xc3\xb3n...");
        is(name("???"), "03");

        const auto folder = juce::File::createTempFile("files");
        folder.createDirectory();
        juce::Image cover(juce::Image::RGB, 64, 48, true, juce::SoftwareImageType());
        for (const auto& png : { true, false })
        {
            juce::MemoryOutputStream out;
            if (png) juce::PNGImageFormat().writeImageToStream(cover, out);
            else     juce::JPEGImageFormat().writeImageToStream(cover, out);
            folder.getChildFile(png ? "cover.png" : "cover.jpg").replaceWithData(out.getData(), out.getDataSize());
        }
        o.artwork = loadArtwork(folder.getChildFile("cover.png"));
        check(o.artwork.mime == "image/png" && o.artwork.width == 64 && o.artwork.height == 48, "a PNG stays a PNG");
        o.artwork = loadArtwork(folder.getChildFile("cover.jpg"));
        check(o.artwork.mime == "image/jpeg" && o.artwork.data == readAll(folder.getChildFile("cover.jpg")), "a JPEG stays as it is");
        folder.getChildFile("text.png").replaceWithText("no picture");
        check(loadArtwork(folder.getChildFile("text.png")).data.isEmpty() && loadArtwork(folder.getChildFile("gone.png")).data.isEmpty(), "what is no picture is left out");

        o.mp3 = o.flac = o.aiff = true;
        const SongInfo song { 3, 12, juce::String(juce::CharPointer_UTF8("Coraz\xc3\xb3n")), {} };
        const auto always = [](float) { return true; };
        for (const auto& [rate, channels, bits] : { std::tuple(48000.0, 2, 24), std::tuple(44100.0, 1, 16), std::tuple(96000.0, 2, 32) })
        {
            const auto label = juce::String(rate / 1000.0, 1) + " kHz, " + juce::String(bits) + " bit: ";
            // An odd number of samples, so the chunks need a padding byte.
            auto sound = sine(rate, 5.0, 997.0, dbToGain(-20.0f), channels);
            Audio a(channels, sound.getNumSamples() - 1);
            for (int ch = 0; ch < channels; ++ch)
                a.copyFrom(ch, 0, sound, ch, 0, a.getNumSamples());
            const auto wav = folder.getChildFile("song " + juce::String(rate) + ".wav");
            writeWav(wav, a, rate, bits);
            const auto error = finishSong(wav, o, song, always);
            check(error.isEmpty(), label + "written " + error);

            juce::AudioFormatManager formats;
            formats.registerFormat(new juce::WavAudioFormat(), true);
            formats.registerFormat(new juce::AiffAudioFormat(), false);
            formats.registerFormat(new juce::FlacAudioFormat(), false);
            const std::unique_ptr<juce::AudioFormatReader> first(formats.createReaderFor(wav));
            for (const auto* ending : { "wav", "flac", "aiff" })
            {
                const auto file = wav.withFileExtension(ending);
                const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
                auto good = reader != nullptr && reader->lengthInSamples == a.getNumSamples() && reader->sampleRate == rate && (int) reader->numChannels == channels;
                if (good)
                {
                    Audio b(channels, a.getNumSamples());
                    reader->read(&b, 0, b.getNumSamples(), 0, true, true);
                    for (int ch = 0; ch < channels; ++ch)
                        for (int i = 0; i < b.getNumSamples(); ++i)
                            good = good && std::abs(b.getSample(ch, i) - a.getSample(ch, i)) <= (bits == 16 ? 1.1f / 32768.0f : 1.1f / 8388608.0f);
                }
                const auto data = readAll(file);
                check(good, label + ending + " holds the same sound");
                check(contains(data, o.artwork.data.getData(), o.artwork.data.getSize()), "with the artwork");
            }

            for (const auto* ending : { "wav", "flac", "aiff" })
            {
                juce::MemoryBlock picture;
                const auto t = readSongTags(wav.withFileExtension(ending), &picture);
                check(t.title == song.title && t.artist == o.artist && t.album == o.album && t.year == o.year && t.number == 3 && t.hasPicture && picture == o.artwork.data,
                      label + ending + " reads back with all its tags");
            }
            const auto mp3 = wav.withFileExtension("mp3");
            const auto data = readAll(mp3);
            const auto title = song.title.toUTF16();
            check(data.getSize() > 190000 && data.getSize() < 230000 && std::memcmp(data.getData(), "ID3\x03", 4) == 0, label + "mp3 of 320 kbps, " + juce::String((int) data.getSize()) + " bytes");
            check(contains(data, title.getAddress(), 14) && contains(data, "TRCK", 4) && contains(data, "TPE1", 4) && contains(data, o.artwork.data.getData(), o.artwork.data.getSize()), "with title, artist, number and artwork");
            const auto flacData = readAll(wav.withFileExtension("flac"));
            check(contains(flacData, "TITLE=Coraz\xc3\xb3n", 14) && contains(flacData, "TRACKTOTAL=12", 13), "FLAC has its own kind of tags");
           #if JUCE_WINDOWS
            juce::WindowsMediaAudioFormat windows;
            const std::unique_ptr<juce::AudioFormatReader> reader(windows.createReaderFor(new juce::FileInputStream(mp3), true));
            if (reader == nullptr)
                std::cout << "    no MP3 decoder in this Windows: not checked" << std::endl;   // a server edition
            else
            {
                // From the start: after a jump the decoder of Windows clicks.
                const auto second = (int) reader->sampleRate;
                Audio b((int) reader->numChannels, second * 4);
                reader->read(&b, 0, b.getNumSamples(), 0, true, true);
                checkNear(gainToDb(b.getMagnitude(0, second, second * 3)), -20.0, 0.1, "level of the MP3, dB");
                checkNear((double) reader->lengthInSamples / reader->sampleRate, 5.0, 0.1, "length of the MP3");
            }
           #endif
        }
        testForeignTags(folder, o);
        const auto wav = folder.getChildFile("stop.wav");
        writeWav(wav, sine(48000.0, 5.0, 997.0, 0.1f), 48000.0, 24);
        check(finishSong(wav, o, song, [](float x) { return x < 0.5f; }) == "Stopped", "can be stopped");
        const auto before = readAll(wav);
        check(finishSong(wav, {}, { 1, 1, {}, {} }, always).isEmpty() && readAll(wav) == before, "without texts and formats the WAV is not touched");

        // Two songs that want the same name, and all formats through the splitter.
        const auto album = makeAlbum(48000.0);
        const auto file = folder.getChildFile("album.wav");
        writeWav(file, album, 48000.0, 24);
        o.pattern = "%b";
        const auto r = splitExport({ file }, {}, Settings(), o, always);
        check(r.songs.size() == 3 && r.songs[1].file.getFileName() == "What 'Live' (2).wav", "the same name twice gets a number " + r.error);
        check(r.folder.getNumberOfChildFiles(juce::File::findFiles) == 12, "4 formats of 3 songs");
        const auto folders = folder.getNumberOfChildFiles(juce::File::findDirectories);
        check(splitExport({ file }, {}, Settings(), o, [](float x) { return x < 0.7f; }).error == "Stopped"
                  && folder.getNumberOfChildFiles(juce::File::findDirectories) == folders, "stopping while encoding leaves nothing behind");
        folder.deleteRecursively();

        // The window.
        auto p = makePlugin(48000.0);
        play(*p, album);
        std::unique_ptr<LoudnalyzerEditor> e(dynamic_cast<LoudnalyzerEditor*>(p->createEditor()));
        e->refresh();
        auto& overview = e->getOverview();
        const auto whole = overview.getShown();
        overview.zoom(0.25, 30.0);
        const auto quarter = overview.getShown();
        checkNear(quarter.getLength(), whole.getLength() / 4.0, 0.01, "zoomed in, seconds shown");
        checkNear((30.0 - quarter.getStart()) / quarter.getLength(), (30.0 - whole.getStart()) / whole.getLength(), 0.001, "the place under the mouse stays");
        for (int i = 0; i < 20; ++i)
            overview.zoom(0.5, 30.0);
        checkNear(overview.getShown().getLength(), 5.0, 0.001, "not closer than 5 s");
        e->refresh();
        checkNear(overview.getShown().getLength(), 5.0, 0.001, "a refresh keeps the zoom");
        for (int i = 0; i < 20; ++i)
            overview.zoom(2.0, 30.0);
        check(overview.getShown() == whole, "and out to the whole album");
        p->setAlbumText("fileArtist", "Someone");
        juce::MemoryBlock state;
        p->getStateInformation(state);
        auto q = makePlugin(48000.0);
        q->setStateInformation(state.getData(), (int) state.getSize());
        check(q->getAlbumText("fileArtist") == "Someone", "the texts are saved with the project");
        LoudnalyzerProcessor::setOption("filePattern", "%t");
        check(LoudnalyzerProcessor::getOption("filePattern").toString() == "%t", "the pattern is remembered");
        LoudnalyzerProcessor::setOption("filePattern", {});

        // One copy holds all: numbers, both kinds of advice and the words about the album. The notes come in with a project.
        juce::MemoryInputStream in(state, false);
        juce::MemoryBlock withNotes;
        {
            juce::MemoryOutputStream out(withNotes, false);
            out.writeInt(in.readInt());
            juce::ValueTree::readFromStream(in).writeToStream(out);
            out.writeInt(in.readInt());   // no joins and no trims
            out.writeInt(in.readInt());
            in.readString();
            in.readString();
            out.writeString(R"({"album": "Album words.", "tracks": [{"track": 2, "advice": [{"priority": "high", "where": "0:07", "action": "Do this", "why": "because"}]}]})");
            out.writeString("a;b;c;");
            out.writeFromInputStream(in, -1);
        }
        q->setStateInformation(withNotes.getData(), (int) withNotes.getSize());
        q->update(true);
        const auto report = q->getReport();
        const auto lines = juce::StringArray::fromLines(report);
        check(lines.size() > 5 && lines[2].contains("0:07 into the track: Do this (because)"), "copied: what the AI says about a track");
        check(q->getView()->album.tracks[2].advice.empty() || lines[3].contains(q->getView()->album.tracks[2].advice.front().action), "what was measured");
        check(report.contains("Whole album, AI engineer") && report.contains("Album words."), "and what it says about the album");
    }

    /** An hour of album pushed through as fast as this computer can, as in an export. */
    int speed(const juce::String& only)
    {
        const auto album = makeAlbum(48000.0);
        for (const juce::String name : { "Listen", "Listen with Record", "Correct" })
        {
            if (only.isNotEmpty() && only != name)
                continue;
            auto p = makePlugin(48000.0);
            set(*p, LoudnalyzerProcessor::glueId, 1.0f);
            set(*p, LoudnalyzerProcessor::upwardId, 1.0f);
            run(*p, album, 0.0, 70.0);
            set(*p, LoudnalyzerProcessor::modeId, name == "Correct" ? 1.0f : 0.0f);
            p->setRecording(name.contains("Record"));
            const auto start = juce::Time::getMillisecondCounterHiRes();
            run(*p, album, 0.0, 3600.0);
            const auto taken = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
            std::cout << name << ": " << juce::roundToInt(3600.0 / taken) << " times real time, "
                      << p->getLostFrames() << " frames lost, "
                      << (p->player.getProblem() == Player::Problem::none ? "" : "RECORDING INCOMPLETE, ") << p->getView()->album.tracks.size() << " tracks" << std::endl;
        }
        return 0;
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
        if (extra == "detail")
        {
            p->setDetailed(true);
            run(*p, sine(48000.0, 0.1, 100.0, 0.0f), 71.0, 60.0);
        }
        else if (extra == "finished")
        {
            set(*p, LoudnalyzerProcessor::targetId, -22.0f);
            const auto exported = play(*p, album);
            p->clearAlbum();
            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            play(*p, exported);
        }
        else if (extra == "zoom")
        {
            p->setDetailed(true);
            e->refresh();
            e->getOverview().zoom(0.3, 30.0);
        }
        else if (extra == "place")
        {
            e->goTo(61.0, 64.0);
        }
        else if (extra == "songs")
        {
            p->setAlbumText("fileTitles", "Night Drive\nA rather long title that does not fit\nLast Train");
            set(*p, LoudnalyzerProcessor::monoId, 1.0f);
            set(*p, LoudnalyzerProcessor::toneId, 1.0f);
            p->setGainOnly(p->getView()->album.tracks[1].stats, true);
        }
        else if (extra == "names")
        {
            p->setAlbumText("fileArtist", "AlienMind");
            p->setAlbumText("fileAlbum", "Dark Cyber Jam");
            p->setAlbumText("fileYear", "2026");
            p->setAlbumText("fileTitles", "Night Drive\nNeon Rain\nLast Train");
            const auto cover = juce::File::getCurrentWorkingDirectory().getChildFile("doc/logo.jpg");
            p->setAlbumText("fileArtwork", cover.getFullPathName());
            LoudnalyzerProcessor::setOption("filePattern", "%a - %b (%Y) - %n - %t");
            e->getSplitPanel().open();
        }
        else if (extra == "long")
        {
            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            run(*p, album, 0.0, 840.0);
            p->setDetailed(detail == 1);
        }
        else if (extra == "player" || extra == "player-small" || extra == "recorded" || extra == "export")
        {
            p->setRecording(true);
            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            play(*p, album);
            waitFor([&] { return ! p->player.isBusy() && p->player.has(66.0); });
            if (extra == "player-small")
                e->setSize(1080, 720);
            p->setDetailed(detail == 1);
            if (extra != "recorded")
                set(*p, LoudnalyzerProcessor::modeId, 1.0f);
            e->refresh();
            p->playFrom(33.0);
            listen(*p, 48000);
            if (extra == "export")
            {
                const auto folder = juce::File::createTempFile("tracks");
                folder.createDirectory();
                e->showExport(folder);
                for (int i = 0; i < 30; ++i)
                {
                    juce::Thread::sleep(100);
                    juce::Timer::callPendingTimersSynchronously();
                }
                folder.deleteRecursively();
            }
        }
        else if (extra == "listen")
        {
            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            set(*p, LoudnalyzerProcessor::upwardId, 1.0f);
            set(*p, LoudnalyzerProcessor::peakId, 1.0f);
            play(*p, album, 0, (int) (40.0 * 48000.0), false);
        }
        else if (extra == "takes")
        {
            set(*p, LoudnalyzerProcessor::modeId, 0.0f);
            auto& panel = e->getTakesPanel();
            p->clearAlbum();
            play(*p, album);
            panel.keep();
            for (const auto left : { 1.5f, 0.8f })
            {
                Audio other(2, album.getNumSamples());
                for (int ch = 0; ch < 2; ++ch)
                    other.copyFrom(ch, 0, album, ch, 0, album.getNumSamples());
                other.applyGain(0, 0, other.getNumSamples(), left);
                p->clearAlbum();
                play(*p, other);
                if (left > 1.0f)
                    panel.keep();
            }
            panel.open(2);
        }
        else if (extra == "empty" || extra == "small")
        {
            if (extra == "empty")
                p->clearAlbum();
            e->setSize(1080, 720);
        }
        else if (extra == "ai")
        {
            e->showAiSettings();
        }
        else if (extra == "own")
        {
            e->showOwnAnalysis();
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
            e->getSplitPanel().start();
            for (int i = 0; i < 30; ++i)
            {
                juce::Thread::sleep(100);
                juce::Timer::callPendingTimersSynchronously();
            }
            folder.deleteRecursively();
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

namespace
{
    /** The real plugin with a real album, frame by frame at 30 a second: measuring it, then its own player, original
        against corrected. Writes the pictures, the sound of the player, and the measurements. */
    int video(const juce::File& wav, const juce::File& folder)
    {
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> reader(format.createReaderFor(new juce::FileInputStream(wav), true));
        if (reader == nullptr || reader->numChannels != 2)
            return 1;
        const auto rate = reader->sampleRate;
        Audio album(2, (int) reader->lengthInSamples);
        reader->read(&album, 0, album.getNumSamples(), 0, true, true);

        auto p = makePlugin(rate);
        std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
        auto* e = dynamic_cast<LoudnalyzerEditor*>(editor.get());
        const auto save = [&](const juce::String& shot, int number)
        {
            e->refresh();
            const auto file = folder.getChildFile(shot).getChildFile(juce::String(number).paddedLeft('0', 4) + ".jpg");
            file.getParentDirectory().createDirectory();
            file.deleteFile();
            juce::FileOutputStream out(file);
            juce::JPEGImageFormat jpeg;
            jpeg.setQuality(0.92f);
            return out.openedOk() && jpeg.writeImageToStream(e->createComponentSnapshot(e->getLocalBounds(), true, 2.0f), out);
        };

        // Measuring, the whole album in 5 seconds.
        constexpr int listenFrames = 150;
        p->setRecording(true);
        for (const auto* id : { LoudnalyzerProcessor::glueId, LoudnalyzerProcessor::upwardId, LoudnalyzerProcessor::peakId, LoudnalyzerProcessor::monoId, LoudnalyzerProcessor::toneId })
            set(*p, id, 1.0f);
        save("listen", 0);
        for (int f = 1; f <= listenFrames; ++f)
        {
            const auto at = [&](int n) { return (int) ((juce::int64) album.getNumSamples() * n / listenFrames); };
            play(*p, album, at(f - 1), at(f), f == listenFrames);
            waitFor([&] { return ! p->player.isBusy(); });
            if (! save("listen", f))
                return 1;
        }
        const auto tracks = p->getView()->album.tracks;
        if (! waitFor([&] { return p->canExportTracks(); }) || tracks.size() != 3)
            return 1;
        save("measured", 0);

        set(*p, LoudnalyzerProcessor::modeId, 1.0f);
        if (! waitForLevels(*p))
            return 1;
        const auto levels = p->getView()->album.tracks;   // as the window shows them next to the comparison
        AlbumOverview* graph = nullptr;
        for (auto* child : e->getChildren())
            graph = graph != nullptr ? graph : dynamic_cast<AlbumOverview*>(child);
        for (int i = 0; i < 3; ++i)
        {
            e->refresh();
            graph->onClick(i, tracks[(size_t) i].stats.start + 8.0);
            p->player.stop();
            listen(*p, 9600);
            save("corrected", i);
        }

        // Each song for a moment, first all of them as they were, then all corrected.
        constexpr int hopFrames = 45;
        const auto perFrame = (int) (rate / 30.0);
        Audio sound(2, 6 * hopFrames * perFrame);
        sound.clear();
        for (int hop = 0; hop < 6; ++hop)
        {
            const auto& t = tracks[(size_t) (hop % 3)].stats;
            p->player.corrected = hop >= 3;
            e->refresh();
            graph->onClick(hop % 3, t.start + 8.0);
            auto started = false;
            for (int n = 0; n < 1000 && ! started; ++n)
                started = listen(*p, 480).getMagnitude(0, 480) > 0.0f;
            if (! started)
                return 1;
            const auto first = hop * hopFrames * perFrame;
            auto done = 0;
            for (int f = 0; f < hopFrames; ++f)
            {
                for (; done < (f + 1) * perFrame; done += 480)
                {
                    const auto part = listen(*p, 480);
                    for (int ch = 0; ch < 2; ++ch)
                        sound.copyFrom(ch, first + done, part, ch, 0, juce::jmin(480, sound.getNumSamples() - first - done));
                }
                save("compare", hop * hopFrames + f);
            }
            // No click where one song is cut to the next.
            const auto edge = (int) (0.01 * rate);
            sound.applyGainRamp(first, edge, 0.0f, 1.0f);
            sound.applyGainRamp(first + hopFrames * perFrame - edge, edge, 1.0f, 0.0f);
            p->player.stop();
            listen(*p, 9600);
        }
        // The corrections, and what can be set about them.
        const auto hide = [&](auto* type)
        {
            for (auto* child : e->getChildren())
                if (auto* panel = dynamic_cast<decltype(type)>(child))
                    panel->setVisible(false);
        };
        save("corrections", 0);
        e->showAdvanced();
        save("corrections", 1);
        hide((AdvancedPanel*) nullptr);

        // Louder than the peaks allow, so there is something to fix in the mix.
        for (const auto* id : { LoudnalyzerProcessor::peakId, LoudnalyzerProcessor::glueId, LoudnalyzerProcessor::upwardId })
            set(*p, id, 0.0f);
        set(*p, LoudnalyzerProcessor::targetId, -10.0f);
        if (! waitForLevels(*p))
            return 1;
        p->setAlbumText("fileArtist", "AlienMind");
        p->setAlbumText("fileAlbum", "Dark Cyber Jam");
        p->setAlbumText("fileYear", "2026");
        p->setAlbumText("fileTitles", "Night Drive\nNeon Rain\nLast Train");
        const auto place = p->getReport().upToFirstOccurrenceOf(" on the DAW timeline)", false, false).fromLastOccurrenceOf("(", false, false);
        const auto from = place.upToFirstOccurrenceOf(":", false, false).getIntValue() * 60.0 + place.fromFirstOccurrenceOf(":", false, false).getIntValue();
        std::cout << "Shown in the advice: " << place << std::endl;
        for (int i = 0; i < 3; ++i)
            if (tracks[(size_t) i].stats.start <= from && from <= tracks[(size_t) i].stats.end)
                graph->onClick(i, tracks[(size_t) i].stats.start + 0.5);
        p->player.stop();
        listen(*p, 9600);
        save("advice", 0);
        e->goTo(from, from + 1.0);
        save("advice", 1);
        const auto pdf = makePdfReport(*p->getView(), p->readSettings(), { "AlienMind", "Dark Cyber Jam", "2026-12-26", p->getTitles() });
        folder.getChildFile("report.pdf").replaceWithData(pdf.getData(), pdf.getSize());

        // Never the account of whoever makes the pictures.
        e->showAiSettings();
        for (auto* child : e->getChildren())
            if (auto* panel = dynamic_cast<AiSettingsPanel*>(child))
                for (auto* part : panel->getChildren())
                {
                    if (auto* field = dynamic_cast<juce::TextEditor*>(part); field != nullptr && field->getPasswordCharacter() != 0)
                        field->setText({}, false);
                    if (auto* box = dynamic_cast<juce::ComboBox*>(part); box != nullptr && box->isTextEditable())
                        box->setText({}, juce::dontSendNotification);
                }
        save("ai", 0);

        // The app, with the songs as files. The names are made up for the demo.
        FileOptions o;
        o.artist = "AlienMind";
        o.album = "Dark Cyber Jam";
        o.year = "2026";
        o.artwork = loadArtwork(folder.getSiblingFile("source").getChildFile("cover.png"));
        const auto songFolder = folder.getSiblingFile("Dark Cyber Jam");
        songFolder.deleteRecursively();
        songFolder.createDirectory();
        const char* const titles[] = { "Night Drive", "Neon Rain", "Last Train" };
        for (int i = 0; i < 3; ++i)
        {
            const auto& t = tracks[(size_t) i].stats;
            Audio song(2, (int) ((t.end - t.start) * rate));
            for (int ch = 0; ch < 2; ++ch)
                song.copyFrom(ch, 0, album, ch, (int) (t.start * rate), song.getNumSamples());
            const auto file = songFolder.getChildFile("0" + juce::String(i + 1) + " - " + titles[i] + ".wav");
            writeWav(file, song, rate, 24);
            finishSong(file, o, { i + 1, 3, titles[i], {} }, [](float) { return true; });
        }
        editor = nullptr;
        p = makeApp(rate);
        for (const auto* id : { LoudnalyzerProcessor::glueId, LoudnalyzerProcessor::upwardId, LoudnalyzerProcessor::peakId, LoudnalyzerProcessor::monoId, LoudnalyzerProcessor::toneId })
            set(*p, id, 1.0f);
        editor.reset(p->createEditor());
        e = dynamic_cast<LoudnalyzerEditor*>(editor.get());
        save("app", 0);
        p->loadFiles({ songFolder.getFullPathName() });
        if (! waitForFiles(*p) || ! waitForLevels(*p))
            return 1;
        e->refresh();
        juce::Thread::sleep(600);
        p->update(true);
        save("app", 1);
        LoudnalyzerProcessor::setOption("filePattern", "%a - %b - %n - %t");
        for (const auto* id : { "fileMp3", "fileFlac", "fileAiff" })
            LoudnalyzerProcessor::setOption(id, true);
        e->getSplitPanel().open();
        for (auto* child : e->getSplitPanel().getChildren())   // the panel read its switches when it was made
            if (auto* t = dynamic_cast<juce::ToggleButton*>(child))
                t->setToggleState(true, juce::dontSendNotification);
        save("files", 0);
        folder.getChildFile("compare.wav").deleteFile();
        writeWav(folder.getChildFile("compare.wav"), sound, rate, 16);

        juce::Array<juce::var> songs;
        for (const auto& t : levels)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty("lufs", t.stats.lufs);
            o->setProperty("gain", t.gainDb);
            o->setProperty("after", t.expectedLufs);
            songs.add(juce::var(o));
        }
        folder.getChildFile("songs.json").replaceWithText(juce::JSON::toString(juce::var(songs)));
        std::cout << p->getReport() << std::endl;
        return 0;
    }
}

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    // Never the file of the user. Its own for each run, because they run side by side.
    const juce::TemporaryFile options(".json");
    LoudnalyzerProcessor::optionsFile() = options.getFile();
    if (argc >= 2 && juce::String(argv[1]) == "--speed")
        return speed(argc > 2 ? argv[2] : "");
    if (argc >= 3 && juce::String(argv[1]) == "--snapshot")
        return snapshot(juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]), argc > 3 ? juce::String(argv[3]).getIntValue() : 0, argc > 4 ? argv[4] : "");

    if (argc >= 3 && juce::String(argv[1]) == "--report")
    {
        const auto pdf = someReport(3);
        return juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]).replaceWithData(pdf.getData(), pdf.getSize()) ? 0 : 1;
    }

    if (argc >= 4 && juce::String(argv[1]) == "--video")
        return video(juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]), juce::File::getCurrentWorkingDirectory().getChildFile(argv[3]));

    // --open <picture> <files or folders>: the app with an album. --open-export: with the export window
    if (argc >= 4 && juce::String(argv[1]).startsWith("--open"))
    {
        auto p = makeApp(44100.0);
        juce::StringArray paths;
        for (int i = 3; i < argc; ++i)
            paths.add(juce::File::getCurrentWorkingDirectory().getChildFile(argv[i]).getFullPathName());
        if (paths[0] != juce::File::getCurrentWorkingDirectory().getChildFile("nothing").getFullPathName())
            p->loadFiles(paths);
        waitForFiles(*p);
        if (! p->getView()->album.tracks.empty())
            waitForLevels(*p);
        std::cout << p->getReport() << p->getLoadError() << std::endl;
        LoudnalyzerEditor editor(*p);
        editor.refresh();
        if (juce::String(argv[1]) == "--open-export")
            editor.getSplitPanel().open();
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]);
        file.deleteFile();
        juce::FileOutputStream out(file);
        return juce::PNGImageFormat().writeImageToStream(editor.createComponentSnapshot(editor.getLocalBounds(), true, 1.0f), out) ? 0 : 1;
    }

    const std::pair<const char*, std::function<void()>> sections[] = {
        { "meters", testMeters },
        { "clock", testClock },
        { "album", [] { testAlbum(48000.0, 2); } },
        { "mono", [] { testAlbum(44100.0, 1); } },
        { "dsp", [] { testSplitIsFlat(); testLimiter(); testScope(); } },
        { "upward", testUpward },
        { "peaks", testPeakControl },
        { "options", testOptions },
        { "stereo", testMono },
        { "follow", testFollow },
        { "editing", [] { testEditing(); testProfiles(); } },
        { "split", testSplitExport },
        { "player", testPlayer },
        { "tracks", testExportRecorded },
        { "songs", testSongs },
        { "repair", testRepair },
        { "report", testReport },
        { "files", testFiles },
        { "load", testLoad },
        { "advanced", testAdvanced },
        { "advice", testAdvice },
        { "single", testSingle },
        { "takes", testTakes },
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
