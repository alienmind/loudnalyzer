#include "Takes.h"
#include <algorithm>

namespace norm
{
    namespace
    {
        // The crossovers of the plan move with every measurement, so takes need bands of their own: the last third octave of each.
        constexpr std::array<int, numBands> lastThird { 8, 16, 23, numThirds - 1 };
        constexpr const char* bandNames[numBands] = { "Bass, under 140 Hz", "Low mids, to 890 Hz", "High mids, to 4.5 kHz", "Highs" };

        size_t bandOf(int third)
        {
            size_t band = 0;
            while (third > lastThird[band])
                ++band;
            return band;
        }

        juce::String one(float v) { return juce::String(std::abs(v) < 0.05f ? 0.0f : v, 1); }

        /** The settings as one word: only whether two are the same matters. The target is not one of them. */
        juce::String setupOf(Settings s)
        {
            s.targetLufs = 0.0f;
            juce::String all;
            std::apply([&all](const auto&... v) { ((all << juce::String((double) v, 3) << ";"), ...); }, s.all());
            return juce::String::toHexString(all.hashCode64());
        }

        float finite(const juce::var& v, float lowest, float highest, float otherwise)
        {
            if (! v.isDouble() && ! v.isInt() && ! v.isInt64())
                return otherwise;
            const auto x = (double) v;
            return std::isfinite(x) ? (float) juce::jlimit((double) lowest, (double) highest, x) : otherwise;
        }

        /** What is wrong with one property of a song: 0 is fine, more is worse. */
        struct Judged { juce::String shown; float fault = 0.0f; bool known = true; };
    }

    Take makeTake(const AlbumPlan& album, const Settings& s, const juce::String& name, juce::int64 time)
    {
        Take take { name, time, setupOf(s), {} };
        for (const auto& p : album.tracks)
        {
            const auto& t = p.stats;
            TakeTrack x;
            x.seconds = t.end - t.start;
            x.whole = t.wholeHeard;
            x.lufs = t.lufs;
            x.shortTermMax = t.shortTermMax;
            x.range = t.range;
            x.truePeakDb = t.truePeakDb;
            x.balanceDb = t.balanceDb;
            x.widthDb = t.widthDb;
            x.reachableLufs = p.reachableLufs;
            x.crossKnown = t.crossKnown && ! t.crossBySecond.empty();
            std::array<double, numBands> all {}, both {};
            for (size_t n = 0; n < t.crossBySecond.size(); ++n)
                for (int i = 0; i < numThirds; ++i)
                {
                    all[bandOf(i)] += t.spectrumBySecond[n][(size_t) i];
                    both[bandOf(i)] += t.crossBySecond[n][(size_t) i];
                }
            for (size_t b = 0; b < numBands; ++b)
                x.correlation[b] = all[b] > 0.0 ? (float) juce::jlimit(-1.0, 1.0, both[b] / all[b]) : 1.0f;
            for (size_t i = 0; i < numThirds; ++i)
                x.spectrumDb[i] = powerToDb(t.spectrum[i]) - t.lufs;
            take.tracks.push_back(x);
        }
        return take;
    }

    bool isSameMeasurement(const Take& a, const Take& b)
    {
        const auto close = [](float x, float y) { return std::abs(x - y) < 0.03f; };
        return a.tracks.size() == b.tracks.size()
            && std::equal(a.tracks.begin(), a.tracks.end(), b.tracks.begin(), [&](const TakeTrack& x, const TakeTrack& y)
                          {
                              return std::abs(x.seconds - y.seconds) < 0.15 && close(x.lufs, y.lufs) && close(x.truePeakDb, y.truePeakDb) && close(x.range, y.range)
                                  && std::equal(x.spectrumDb.begin(), x.spectrumDb.end(), y.spectrumDb.begin(), close);
                          });
    }

    juce::String writeTakes(const std::vector<Take>& takes)
    {
        juce::Array<juce::var> list;
        for (const auto& take : takes)
        {
            juce::Array<juce::var> tracks;
            for (const auto& t : take.tracks)
            {
                auto* o = new juce::DynamicObject();
                tracks.add(juce::var(o));
                juce::Array<juce::var> correlation, spectrum;
                for (auto v : t.correlation)
                    correlation.add(v);
                for (auto v : t.spectrumDb)
                    spectrum.add(v);
                for (const auto& [name, value] : std::initializer_list<std::pair<const char*, juce::var>> {
                         { "seconds", t.seconds }, { "whole", t.whole }, { "lufs", t.lufs }, { "shortTermMax", t.shortTermMax }, { "range", t.range }, { "truePeak", t.truePeakDb },
                         { "balance", t.balanceDb }, { "width", t.widthDb }, { "reachable", t.reachableLufs }, { "crossKnown", t.crossKnown }, { "correlation", correlation }, { "spectrum", spectrum } })
                    o->setProperty(name, value);
            }
            auto* o = new juce::DynamicObject();
            list.add(juce::var(o));
            o->setProperty("name", take.name);
            o->setProperty("time", take.time);
            o->setProperty("setup", take.setup);
            o->setProperty("tracks", tracks);
        }
        return list.isEmpty() ? juce::String() : juce::JSON::toString(juce::var(list), juce::JSON::FormatOptions().withSpacing(juce::JSON::Spacing::none).withMaxDecimalPlaces(2));
    }

    std::vector<Take> readTakes(const juce::String& text)
    {
        std::vector<Take> takes;
        const auto json = juce::JSON::parse(text);
        const auto* list = json.getArray();
        if (list == nullptr)
            return takes;
        for (const auto& item : *list)
        {
            const auto* tracks = item["tracks"].getArray();
            if (tracks == nullptr || tracks->isEmpty() || tracks->size() > maxTracks || takes.size() >= maxTakes)
                continue;
            Take take { item["name"].toString().substring(0, 60), (juce::int64) item["time"], item["setup"].toString().substring(0, 40), {} };
            for (const auto& t : *tracks)
            {
                TakeTrack x;
                x.seconds = finite(t["seconds"], 0.0f, 20000.0f, 0.0f);
                x.whole = (bool) t["whole"];
                x.lufs = finite(t["lufs"], -100.0f, 50.0f, silenceDb);
                x.shortTermMax = finite(t["shortTermMax"], -100.0f, 50.0f, silenceDb);
                x.range = finite(t["range"], 0.0f, 100.0f, 0.0f);
                x.truePeakDb = finite(t["truePeak"], -100.0f, 100.0f, silenceDb);
                x.balanceDb = finite(t["balance"], -200.0f, 200.0f, 0.0f);
                x.widthDb = finite(t["width"], -200.0f, 200.0f, silenceDb);
                x.reachableLufs = finite(t["reachable"], -200.0f, 50.0f, silenceDb);
                const auto *correlation = t["correlation"].getArray(), *spectrum = t["spectrum"].getArray();
                x.crossKnown = (bool) t["crossKnown"] && correlation != nullptr && correlation->size() == numBands;
                for (int b = 0; x.crossKnown && b < numBands; ++b)
                    x.correlation[(size_t) b] = finite((*correlation)[b], -1.0f, 1.0f, 1.0f);
                for (int i = 0; i < numThirds; ++i)
                    x.spectrumDb[(size_t) i] = spectrum != nullptr && i < spectrum->size() ? finite((*spectrum)[i], -200.0f, 100.0f, silenceDb) : silenceDb;
                take.tracks.push_back(x);
            }
            takes.push_back(std::move(take));
        }
        return takes;
    }

    Comparison compareTakes(const std::vector<const Take*>& takes, size_t track, const Settings& s)
    {
        Comparison result;
        result.better.assign(takes.size(), 0);
        result.worse.assign(takes.size(), 0);
        const auto has = [&](size_t i) { return i < takes.size() && track < takes[i]->tracks.size() && takes[i]->tracks[track].lufs > silenceDb; };

        // enough: a smaller difference is not one.
        const auto judge = [&](const char* name, float enough, auto measure)
        {
            ComparedRow row { name, true, {}, {} };
            std::vector<Judged> all;
            for (size_t i = 0; i < takes.size(); ++i)
            {
                all.push_back(has(i) ? measure(takes[i]->tracks[track]) : Judged { "-", 0.0f, false });
                auto verdict = Verdict::none;
                if (i > 0 && all[i].known && all[i - 1].known)
                {
                    const auto change = all[i].fault - all[i - 1].fault;
                    verdict = change > enough ? Verdict::worse : change < -enough ? Verdict::better : Verdict::same;
                }
                result.better[i] += verdict == Verdict::better ? 1 : 0;
                result.worse[i] += verdict == Verdict::worse ? 1 : 0;
                row.values.push_back(all[i].shown);
                row.verdicts.push_back(verdict);
            }
            result.rows.push_back(std::move(row));
        };
        const auto show = [&](const juce::String& name, auto valueOf)
        {
            ComparedRow row { name, false, {}, std::vector<Verdict>(takes.size(), Verdict::none) };
            for (size_t i = 0; i < takes.size(); ++i)
                row.values.push_back(has(i) ? valueOf(takes[i]->tracks[track]) : juce::String("-"));
            result.rows.push_back(std::move(row));
        };

        // The same limits as in the advice, so the two never disagree.
        judge("True peak against the ceiling", 0.1f, [&s](const TakeTrack& t)
              { return Judged { one(t.truePeakDb) + " dBTP", juce::jmax(0.0f, t.truePeakDb - s.ceilingDb) }; });
        judge("Short of the target", 0.2f, [&s](const TakeTrack& t)
              {
                  const auto missing = juce::jmax(0.0f, s.targetLufs - t.reachableLufs);
                  return Judged { missing < 0.05f ? juce::String("reaches it") : one(missing) + " dB", missing };
              });
        judge("Bumps and gaps in the bass", 0.5f, [](const TakeTrack& t)
              {
                  juce::StringArray list;
                  auto fault = 0.0f;
                  for (const auto& p : findBassPlaces(t.spectrumDb))
                  {
                      list.add(juce::String(juce::roundToInt(thirdCentre(p.third))) + " Hz " + (p.isBump() ? "+" : "-") + one(p.size()));
                      fault += p.size() - (p.isBump() ? bumpDb : gapDb);
                  }
                  return Judged { list.isEmpty() ? juce::String("none") : list.joinIntoString(", "), fault };
              });
        judge("Mono: lowest correlation", 0.05f, [](const TakeTrack& t)
              {
                  if (! t.crossKnown)
                      return Judged { "-", 0.0f, false };
                  // A band nobody hears cannot get lost.
                  auto lowest = 1.0f;
                  std::array<double, numBands> power {};
                  for (int i = 0; i < numThirds; ++i)
                      power[bandOf(i)] += dbToPower(t.spectrumDb[(size_t) i]);
                  for (size_t b = 0; b < numBands; ++b)
                      if (powerToDb(power[b]) >= -25.0f)
                          lowest = juce::jmin(lowest, t.correlation[b]);
                  return Judged { juce::String(std::abs(lowest) < 0.005f ? 0.0f : lowest, 2), juce::jmax(0.0f, cancellingBelow - lowest) + juce::jmax(0.0f, 0.3f - t.correlation[0]) };
              });
        judge("Balance", 0.3f, [](const TakeTrack& t)
              {
                  const auto off = std::abs(t.balanceDb);
                  return Judged { off < 0.05f ? juce::String("0.0 dB") : (t.balanceDb > 0.0f ? "L " : "R ") + one(off) + " dB", juce::jmax(0.0f, off - 1.5f) };
              });
        judge("Room for hits: peak over loudness", 0.5f, [](const TakeTrack& t)
              {
                  const auto room = t.truePeakDb - t.lufs;
                  return Judged { one(room) + " dB", t.range < 4.0f ? juce::jmax(0.0f, 8.0f - room) : 0.0f };
              });

        show("Loudness", [](const TakeTrack& t) { return one(t.lufs) + " LUFS"; });
        show("Loudest 3 seconds", [](const TakeTrack& t) { return one(t.shortTermMax) + " LUFS"; });
        show("Loudness range", [](const TakeTrack& t) { return one(t.range) + " LU"; });
        show("Width, side against middle", [](const TakeTrack& t) { return t.widthDb <= -60.0f ? juce::String("mono") : one(t.widthDb) + " dB"; });
        for (size_t b = 0; b < numBands; ++b)
            show(bandNames[b], [b](const TakeTrack& t)
                 {
                     auto power = 0.0;
                     for (int i = 0; i < numThirds; ++i)
                         if (bandOf(i) == b)
                             power += dbToPower(t.spectrumDb[(size_t) i]);
                     return one(powerToDb(power)) + " dB";
                 });

        for (size_t i = 0; i < takes.size(); ++i)
            if (has(i) && ! takes[i]->tracks[track].whole)
                result.notes.add(takes[i]->name + ": part of it, or the silence around it, was not measured.");
        auto otherSettings = false, otherLength = false;
        for (size_t i = 1; i < takes.size(); ++i)
        {
            otherSettings = otherSettings || takes[i]->setup != takes[0]->setup;
            otherLength = otherLength || (has(i) && has(0) && std::abs(takes[i]->tracks[track].seconds - takes[0]->tracks[track].seconds) > 10.0);
        }
        if (otherSettings)
            result.notes.add("The settings were not the same, so Short of the target is not only about the mix.");
        if (otherLength)
            result.notes.add("The lengths differ by more than 10 s. Is it the same song?");
        return result;
    }
}
