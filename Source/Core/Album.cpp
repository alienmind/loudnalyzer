#include "Album.h"
#include <algorithm>
#include <numeric>

namespace norm
{
    namespace
    {
        constexpr int minTrackFrames = 3 * framesPerSecond;

        double sumOf(const std::vector<double>& v) { return std::accumulate(v.begin(), v.end(), 0.0); }

        template <typename T>
        T percentile(std::vector<T> v, double p)
        {
            if (v.empty())
                return T {};
            const auto n = (std::ptrdiff_t) juce::roundToInt(p * (double) (v.size() - 1));
            std::nth_element(v.begin(), v.begin() + n, v.end());
            return v[(size_t) n];
        }

        float median(std::vector<float> v)
        {
            std::sort(v.begin(), v.end());
            const auto n = v.size();
            return n == 0 ? 0.0f : (n % 2 == 1 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]));
        }

        /** Average K-weighted power of `length` frames ending at each frame. */
        std::vector<double> slidingPower(const std::vector<Frame>& frames, int first, int last, int length)
        {
            std::vector<double> out;
            double sum = 0.0;
            int run = 0;
            for (int i = first; i < last; ++i)
            {
                if (! frames[(size_t) i].valid)
                {
                    run = 0;
                    sum = 0.0;
                    continue;
                }
                sum += frames[(size_t) i].kPower;
                if (++run > length)
                    sum -= frames[(size_t) (i - length)].kPower;
                if (run >= length)
                    out.push_back(juce::jmax(0.0, sum / length));
            }
            return out;
        }

        std::vector<double> gated(const std::vector<double>& powers, double relativeDb)
        {
            std::vector<double> loud, result;
            std::copy_if(powers.begin(), powers.end(), std::back_inserter(loud), [](double p) { return powerToLufs(p) > -70.0f; });
            if (loud.empty())
                return {};
            const auto gate = sumOf(loud) / (double) loud.size() * dbToPower(relativeDb);
            std::copy_if(loud.begin(), loud.end(), std::back_inserter(result), [gate](double p) { return p > gate; });
            return result;
        }
    }

    void AlbumMap::add(const Frame& f)
    {
        if (f.index < 0 || f.index >= maxFrames)
            return;
        if ((size_t) f.index >= frames.size())
            frames.resize((size_t) f.index + 1);
        frames[(size_t) f.index] = f;
    }

    std::vector<TrackStats> AlbumMap::findTracks(const Settings& s, const std::vector<double>& joins) const
    {
        struct Region { int first, last; };   // last is one past the end
        std::vector<Region> regions;

        const auto minGap = juce::jmax(1, juce::roundToInt(s.minGapSeconds * framesPerSecond));
        const auto isJoined = [&joins](int from, int to)
        {
            return std::any_of(joins.begin(), joins.end(), [&](double t)
                               { return t >= from * frameSeconds && t <= to * frameSeconds; });
        };

        for (int i = 0; i < (int) frames.size(); ++i)
        {
            const auto& f = frames[(size_t) i];
            if (! f.valid || powerToLufs(f.kPower) <= s.silenceLufs)
                continue;
            if (! regions.empty() && (i - regions.back().last < minGap || isJoined(regions.back().last, i)))
                regions.back().last = i + 1;
            else
                regions.push_back({ i, i + 1 });
        }

        // A click or a count-in is not a track: give it to the nearest neighbour.
        for (size_t i = 0; i < regions.size() && regions.size() > 1;)
        {
            if (regions[i].last - regions[i].first >= minTrackFrames)
            {
                ++i;
                continue;
            }
            const auto before = i > 0 ? regions[i].first - regions[i - 1].last : std::numeric_limits<int>::max();
            const auto after = i + 1 < regions.size() ? regions[i + 1].first - regions[i].last : std::numeric_limits<int>::max();
            if (before <= after)
                regions[i - 1].last = regions[i].last;
            else
                regions[i + 1].first = regions[i].first;
            regions.erase(regions.begin() + (std::ptrdiff_t) i);
            i = 0;
        }

        if (regions.size() > (size_t) maxTracks)
            regions.resize((size_t) maxTracks);

        // The cut goes in the middle of the longest quietest stretch, clear of fades and tails.
        const auto cutBetween = [this](int from, int to)
        {
            const auto level = [this](int i) { return frames[(size_t) i].valid ? powerToLufs(frames[(size_t) i].kPower) : silenceDb; };
            auto lowest = 0.0f;
            for (int i = from; i < to; ++i)
                lowest = juce::jmin(lowest, level(i));
            int best = from, bestLength = 0, run = 0;
            for (int i = from; i < to; ++i)
            {
                run = level(i) <= lowest + 1.0f ? run + 1 : 0;
                if (run > bestLength)
                {
                    bestLength = run;
                    best = i + 1 - run;
                }
            }
            return (best + bestLength * 0.5) * frameSeconds;
        };

        std::vector<TrackStats> tracks;
        for (size_t i = 0; i < regions.size(); ++i)
        {
            TrackStats t;
            t.start = regions[i].first * frameSeconds;
            t.end = regions[i].last * frameSeconds;
            t.cutBefore = i == 0 ? 0.0 : tracks.back().cutAfter;
            t.cutAfter = i + 1 < regions.size() ? cutBetween(regions[i].last, regions[i + 1].first) : 1.0e9;
            measure(t);
            const auto measured = [this](int from, int to)
            {
                return (int) std::count_if(frames.begin() + juce::jlimit(0, (int) frames.size(), from),
                                           frames.begin() + juce::jlimit(0, (int) frames.size(), to), [](const Frame& f) { return f.valid; });
            };
            // A jump of the play head loses a frame or two: that is not a hole.
            const auto [first, last] = regions[i];
            t.startHeard = first == 0 || measured(first - 3, first) > 0;
            t.endHeard = measured(last, last + 3) > 0;
            if (const auto missing = last - first - measured(first, last); missing >= framesPerSecond)
            {
                t.missingSeconds = missing * frameSeconds;
                for (int n = first, run = 0, longest = 0; n < last; ++n)
                {
                    run = frames[(size_t) n].valid ? 0 : run + 1;
                    if (run > longest)
                    {
                        longest = run;
                        t.missingAt = (n + 1 - run) * frameSeconds;
                    }
                }
            }
            t.wholeHeard = t.missingSeconds == 0.0 && t.startHeard && t.endHeard;
            tracks.push_back(std::move(t));
        }
        return tracks;
    }

    std::vector<TrackStats> AlbumMap::tracksAt(const std::vector<juce::Range<double>>& songs, double heardTo) const
    {
        std::vector<TrackStats> tracks;
        for (size_t i = 0; i < songs.size() && songs[i].getStart() < heardTo; ++i)
        {
            TrackStats t;
            t.exact = true;
            t.start = songs[i].getStart();
            const auto end = juce::jmin(heardTo, songs[i].getEnd());
            // Also the last frame that is only partly music: its peak counts.
            t.end = std::ceil(end * framesPerSecond - 1.0e-6) / framesPerSecond;
            measure(t);
            t.end = end;
            t.cutBefore = i == 0 ? 0.0 : tracks.back().cutAfter;
            t.cutAfter = i + 1 < songs.size() ? 0.5 * (songs[i].getEnd() + songs[i + 1].getStart()) : 1.0e9;
            tracks.push_back(std::move(t));
        }
        return tracks;
    }

    void AlbumMap::measure(TrackStats& t) const
    {
        const auto first = juce::jlimit(0, (int) frames.size(), juce::roundToInt(t.start / frameSeconds));
        const auto last = juce::jlimit(first, (int) frames.size(), juce::roundToInt(t.end / frameSeconds));

        // BS.1770: 400 ms blocks every 100 ms, gated at -70 LUFS and then 10 LU below the average.
        const auto momentary = slidingPower(frames, first, last, 4);
        const auto counted = gated(momentary, -10.0);
        t.lufs = counted.empty() ? silenceDb : powerToLufs(sumOf(counted) / (double) counted.size());
        t.momentaryMax = momentary.empty() ? silenceDb : powerToLufs(*std::max_element(momentary.begin(), momentary.end()));

        // EBU Tech 3342: 3 s blocks, gate 20 LU below, 10th to 95th percentile.
        const auto shortTerm = slidingPower(frames, first, last, 30);
        const auto ranged = gated(shortTerm, -20.0);
        t.shortTermMax = shortTerm.empty() ? silenceDb : powerToLufs(*std::max_element(shortTerm.begin(), shortTerm.end()));
        t.range = ranged.empty() ? 0.0f : powerToLufs(percentile(ranged, 0.95)) - powerToLufs(percentile(ranged, 0.10));

        t.stepSeconds = 600;
        for (const auto step : { 300, 120, 60, 30, 20, 15, 10, 5 })
            if (last - first <= 30 * step * framesPerSecond)
                t.stepSeconds = step;
        t.lufsByStep.clear();
        for (int from = first, step = t.stepSeconds * framesPerSecond; from < last; from += step)
        {
            auto sum = 0.0;
            auto heard = 0;
            for (int i = from; i < juce::jmin(last, from + step); ++i)
                if (const auto& f = frames[(size_t) i]; f.valid)
                {
                    sum += f.kPower;
                    ++heard;
                }
            // Less than a second at the end says nothing about a section.
            if (last - from >= framesPerSecond)
                t.lufsByStep.push_back(heard >= framesPerSecond ? std::optional<float>(powerToLufs(sum / heard)) : std::nullopt);
        }

        double ll = 0, rr = 0, lr = 0;
        float peak = 0;
        t.spectrumBySecond.clear();
        t.peakBySecond.clear();
        t.crossBySecond.clear();
        t.crossKnown = true;
        t.powerByPeak.fill(0.0);
        t.spectrum.fill(0.0);

        std::array<double, numThirds> second {}, secondCross {};
        int inSecond = 0;
        const auto finishSecond = [&]
        {
            if (inSecond > 0)
            {
                auto& stored = t.spectrumBySecond.emplace_back();
                auto& storedCross = t.crossBySecond.emplace_back();
                for (size_t b = 0; b < numThirds; ++b)
                {
                    stored[b] = (float) (second[b] / inSecond);
                    storedCross[b] = (float) (secondCross[b] / inSecond);
                    t.spectrum[b] += stored[b];
                }
            }
            second.fill(0.0);
            secondCross.fill(0.0);
            inSecond = 0;
        };

        for (int i = first; i < last; ++i)
        {
            const auto& f = frames[(size_t) i];
            if (i % framesPerSecond == 0)
                finishSecond();
            if (! f.valid)
                continue;
            ll += f.ll;
            rr += f.rr;
            lr += f.lr;
            peak = juce::jmax(peak, f.peak);
            const PeakMoment moment { i * frameSeconds, gainToDb(f.peak) };
            if (inSecond == 0)
                t.peakBySecond.push_back(moment);
            else if (moment.db > t.peakBySecond.back().db)
                t.peakBySecond.back() = moment;
            t.powerByPeak[(size_t) juce::jlimit(0, (int) t.powerByPeak.size() - 1, (int) ((moment.db + 80.0f) * 2.0f))] += f.kPower;
            t.crossKnown = t.crossKnown && f.crossKnown;
            for (size_t b = 0; b < numThirds; ++b)
            {
                second[b] += f.thirds[b];
                secondCross[b] += f.cross[b];
            }
            ++inSecond;
        }
        finishSecond();
        for (auto& b : t.spectrum)
            b /= (double) juce::jmax((size_t) 1, t.spectrumBySecond.size());

        t.truePeakDb = gainToDb(peak);
        t.correlation = ll > 0.0 && rr > 0.0 ? (float) juce::jlimit(-1.0, 1.0, lr / std::sqrt(ll * rr)) : 1.0f;
        t.balanceDb = powerToDb(ll) - powerToDb(rr);
        t.widthDb = powerToDb(ll + rr - 2.0 * lr) - powerToDb(ll + rr + 2.0 * lr);
    }

    //==============================================================================
    namespace
    {
        constexpr int formatVersion = 1;
        constexpr int crossMarker = 0x53545231;   // "STR1"
        juce::int16 packPower(double p) { return (juce::int16) juce::roundToInt(100.0f * powerToDb(p)); }
        float unpackPower(juce::int16 v) { return v <= -10000 ? 0.0f : (float) dbToPower(v / 100.0); }
    }

    void AlbumMap::save(juce::OutputStream& out) const
    {
        out.writeInt(formatVersion);
        out.writeInt((int) frames.size());
        for (size_t start = 0; start < frames.size(); start += framesPerSecond)
        {
            const auto end = juce::jmin(frames.size(), start + framesPerSecond);
            int validMask = 0, valid = 0;
            std::array<double, numThirds> sum {};
            for (auto i = start; i < end; ++i)
            {
                if (! frames[i].valid)
                    continue;
                validMask |= 1 << (i - start);
                ++valid;
                for (size_t b = 0; b < numThirds; ++b)
                    sum[b] += frames[i].thirds[b];
            }
            out.writeShort((short) validMask);
            if (valid == 0)
                continue;
            for (auto s : sum)
                out.writeShort(packPower(s / valid));
            for (auto i = start; i < end; ++i)
            {
                const auto& f = frames[i];
                if (! f.valid)
                    continue;
                out.writeShort(packPower(f.kPower));
                out.writeShort(packPower((double) f.peak * f.peak));
                out.writeShort(packPower(f.ll));
                out.writeShort(packPower(f.rr));
                const auto scale = std::sqrt((double) f.ll * f.rr);
                out.writeShort((short) juce::roundToInt(scale > 0.0 ? 10000.0 * juce::jlimit(-1.0, 1.0, f.lr / scale) : 0.0));
            }
        }
    }

    void AlbumMap::saveCross(juce::OutputStream& out) const
    {
        out.writeInt(crossMarker);
        for (size_t start = 0; start < frames.size(); start += framesPerSecond)
        {
            std::array<double, numThirds> power {}, cross {};
            auto known = false;
            for (auto i = start; i < juce::jmin(frames.size(), start + framesPerSecond); ++i)
            {
                known = known || (frames[i].valid && frames[i].crossKnown);
                for (size_t b = 0; b < numThirds; ++b)
                {
                    power[b] += frames[i].thirds[b];
                    cross[b] += frames[i].cross[b];
                }
            }
            out.writeBool(known);
            for (size_t b = 0; known && b < numThirds; ++b)
                out.writeByte((char) juce::roundToInt(power[b] > 0.0 ? 100.0 * juce::jlimit(-1.0, 1.0, cross[b] / power[b]) : 0.0));
        }
    }

    void AlbumMap::loadCross(juce::InputStream& in)
    {
        if (in.readInt() != crossMarker)
            return;
        for (size_t start = 0; start < frames.size() && ! in.isExhausted(); start += framesPerSecond)
        {
            if (! in.readBool())
                continue;
            std::array<float, numThirds> ratio {};
            for (auto& x : ratio)
                x = (float) (signed char) in.readByte() / 100.0f;
            for (auto i = start; i < juce::jmin(frames.size(), start + framesPerSecond); ++i)
            {
                frames[i].crossKnown = frames[i].valid;
                for (size_t b = 0; b < numThirds; ++b)
                    frames[i].cross[b] = frames[i].thirds[b] * ratio[b];
            }
        }
    }

    bool AlbumMap::load(juce::InputStream& in)
    {
        frames.clear();
        if (in.readInt() != formatVersion)
            return false;
        const auto count = in.readInt();
        if (count < 0 || count > maxFrames)
            return false;

        std::vector<Frame> loaded((size_t) count);
        for (size_t start = 0; start < loaded.size(); start += framesPerSecond)
        {
            if (in.isExhausted())
                return false;
            const int validMask = in.readShort();
            if (validMask == 0)
                continue;
            std::array<float, numThirds> thirds {};
            for (auto& t : thirds)
                t = unpackPower(in.readShort());
            for (auto i = start; i < juce::jmin(loaded.size(), start + framesPerSecond); ++i)
            {
                if ((validMask & (1 << (i - start))) == 0)
                    continue;
                auto& f = loaded[i];
                f.index = (int) i;
                f.valid = true;
                f.thirds = thirds;
                f.kPower = unpackPower(in.readShort());
                f.peak = std::sqrt(unpackPower(in.readShort()));
                f.ll = unpackPower(in.readShort());
                f.rr = unpackPower(in.readShort());
                f.lr = (float) (in.readShort() / 10000.0 * std::sqrt((double) f.ll * f.rr));
            }
        }
        frames = std::move(loaded);
        return true;
    }

    //==============================================================================
    namespace
    {
        using Thirds = std::array<double, numThirds>;

        const Thirds& kWeights()
        {
            static const Thirds weights = []
            {
                Thirds w {};
                for (int i = 0; i < numThirds; ++i)
                    w[(size_t) i] = Biquad::kShelf(48000.0).powerAt(thirdCentre(i), 48000.0)
                                  * Biquad::kHighPass(48000.0).powerAt(thirdCentre(i), 48000.0);
                return w;
            }();
            return weights;
        }

        /** Third octave after which each crossover sits: the emptiest place of the album's average
            spectrum near the usual spots, so the split does not run through what carries the music. */
        std::array<int, numBands - 1> findCrossovers(const std::array<float, numThirds>& spectrumDb)
        {
            // Take out the overall tilt, or the emptiest place would always be the highest one.
            constexpr int from = 3, to = 28;   // 40 Hz to 12.5 kHz
            double sx = 0, sy = 0, sxx = 0, sxy = 0, n = 0;
            for (int i = from; i <= to; ++i)
            {
                const double y = spectrumDb[(size_t) i];
                sx += i; sy += y; sxx += (double) i * i; sxy += i * y; ++n;
            }
            const auto slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);

            struct Range { int first, last; };
            constexpr Range ranges[numBands - 1] = { { 6, 10 }, { 13, 18 }, { 22, 25 } };   // about 90-225, 450-1400, 3600-7100 Hz
            std::array<int, numBands - 1> result {};
            for (size_t c = 0; c < result.size(); ++c)
            {
                auto lowest = std::numeric_limits<double>::max();
                for (int i = ranges[c].first; i <= ranges[c].last; ++i)
                {
                    const auto level = 0.5 * (spectrumDb[(size_t) i] + spectrumDb[(size_t) i + 1]) - slope * (i + 0.5);
                    if (level < lowest)
                    {
                        lowest = level;
                        result[c] = i;
                    }
                }
            }
            return result;
        }

    }

    juce::String estimatedTracks(const AlbumPlan& album)
    {
        juce::StringArray list;
        for (size_t i = 0; i < album.tracks.size(); ++i)
            if (! album.tracks[i].measured)
                list.add(juce::String((int) i + 1));
        return list.isEmpty() || list.size() == (int) album.tracks.size() ? juce::String()
             : "Gain and Expected of track" + juce::String(list.size() > 1 ? "s " : " ") + list.joinIntoString(", ") + " are still estimates: not yet measured from the recording.";
    }

    /** The seconds of a band that cancel in mono, and how strongly. The advice looks at the same ones. */
    Cancelling findCancelling(const TrackStats& t, const std::array<float, numBands - 1>& crossovers, size_t band)
    {
        Cancelling c;
        const auto from = band == 0 ? 0.0 : (double) crossovers[band - 1];
        const auto to = band == numBands - 1 ? 1.0e6 : (double) crossovers[band];
        std::vector<double> power(t.crossBySecond.size()), cross(t.crossBySecond.size());
        auto most = 0.0;
        for (int i = 0; i < numThirds; ++i)
        {
            const auto centre = thirdCentre(i);
            if (centre < from || centre > to)
                continue;
            auto cancels = 0.0;
            for (size_t n = 0; n < power.size(); ++n)
            {
                power[n] += t.spectrumBySecond[n][(size_t) i];
                cross[n] += t.crossBySecond[n][(size_t) i];
                cancels -= t.crossBySecond[n][(size_t) i];
            }
            if (cancels > most)
            {
                most = cancels;
                c.hz = centre;
            }
        }
        if (! t.crossKnown || power.empty())
            return c;
        const auto total = sumOf(power), average = total / (double) power.size();
        if (powerToDb(average) - t.lufs < -25.0f)
            return c;   // too quiet to be missed
        c.overall = (float) (sumOf(cross) / total);
        auto badPower = 0.0, badCross = 0.0;
        for (size_t n = 0; n < power.size(); ++n)
        {
            if (power[n] < average * 0.06)   // 12 dB under its own average
                continue;
            const auto correlation = cross[n] / power[n];
            if (correlation < cancellingBelow)
            {
                ++c.seconds;
                badPower += power[n];
                badCross += cross[n];
            }
            if (correlation < c.lowest)
            {
                c.lowest = (float) correlation;
                c.worstSecond = n;
            }
        }
        c.allThrough = c.overall < cancellingBelow;
        c.found = c.allThrough || (c.seconds >= 3 && c.seconds * 10 >= (int) power.size());
        c.inThose = badPower > 0.0 ? (float) (badCross / badPower) : 0.0f;
        return c;
    }

    /** Aims for what two unrelated sides give in mono, 3 dB under stereo, in the seconds that cancel. It is one setting for the
        whole song, so where nothing cancels the picture gets a little narrower too. */
    static void planMonoRepair(Proposal& p, TrackPlan& out, const std::array<float, numBands - 1>& crossovers)
    {
        for (size_t b = 0; b < numBands; ++b)
        {
            const auto c = findCancelling(p.stats, crossovers, b);
            if (! c.found || c.inThose >= 0.0f)
                continue;
            constexpr auto most = 0.5f;   // of the power of the side: more makes the picture narrow
            const auto share = juce::jmin(most, -2.0f * c.inThose / (1.0f - c.inThose));
            const auto middle = 0.5f * (1.0f + c.inThose), side = 1.0f - middle;
            const auto wins = powerToDb((middle + share * side) / (1.0f + share * side)) - powerToDb(middle);
            if (wins < 1.0f)
                continue;
            p.monoWinDb[b] = wins;
            out.monoShare[b] = std::sqrt(share);
            // Over the whole song the band stays as loud as it was.
            out.monoGain[b] = 1.0f / std::sqrt(1.0f + share * 0.5f * (1.0f - c.overall));
        }
    }

    /** What the limiter and upward compression do to the loudness of a track, once raised by gainDb. The limiter takes
        overDb at most: 0 when the gain leaves the peaks under the ceiling. Its release spreads over the next frames about
        what it does not take from this one. */
    static float shapedLoudness(const std::array<double, 200>& powerByPeak, const Settings& s, float gainDb, float overDb, float liftDb)
    {
        double before = 0.0, after = 0.0;
        for (size_t i = 0; i < powerByPeak.size(); ++i)
        {
            const auto levelDb = -79.75f + 0.5f * (float) i + gainDb;
            before += powerByPeak[i];
            const auto limited = juce::jlimit(0.0f, overDb, levelDb - s.ceilingDb);
            after += powerByPeak[i] * dbToPower(upwardLiftDb(levelDb, s.ceilingDb, s.upwardRatio, liftDb) - limited);
        }
        return before > 0.0 ? (float) (10.0 * std::log10(after / before)) : 0.0f;
    }

    std::vector<float> shapeKey(const TrackStats& t, const Plan& plan, int track)
    {
        const auto& p = plan.tracks[(size_t) track];
        std::vector<float> key { (float) t.start, (float) t.end, t.lufs, t.truePeakDb, p.gainOnly ? 1.0f : 0.0f };
        const auto add = [&key](bool on, std::initializer_list<float> values)
        {
            for (auto v : values)
                key.push_back(on ? v : 0.0f);
        };
        add(plan.edgeFilters, { 1.0f, plan.lowCutHz, plan.highCutHz });
        add(plan.multiband || plan.monoRepair, { 1.0f });
        add(plan.multiband, { 1.0f, plan.bandAttackMs, plan.bandReleaseMs });
        add(plan.multiband || plan.glue, { plan.maxCompressionDb });
        add(plan.glue, { 1.0f, plan.glueRatio, plan.glueMs, plan.glueLowCutHz, p.glueThresholdDb });
        for (auto hz : plan.crossovers)
            add(plan.multiband || plan.monoRepair || plan.toneMatch, { hz });
        for (size_t b = 0; b < numBands; ++b)
        {
            add(plan.multiband, { p.bands[b].thresholdDb, p.bands[b].ratio });
            add(plan.toneMatch, { p.toneDb[b] });
            add(plan.monoRepair, { p.monoShare[b] * 10.0f });
        }
        return key;
    }

    bool isSameShape(const std::vector<float>& a, const std::vector<float>& b)
    {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](float x, float y) { return std::abs(x - y) < 0.045f; });
    }

    /** Tone match aims for the edge of what this album does anyway, not for its middle. */
    static float toneMatchDb(float againstAlbumDb, float levelDb, float mostDb)
    {
        constexpr auto usual = 2.0f, style = 8.0f, heard = -45.0f;   // as in the advice
        const auto off = std::abs(againstAlbumDb);
        if (off <= usual || off >= style || levelDb < heard)
            return 0.0f;
        const auto change = juce::jmin(mostDb, off - usual);
        return againstAlbumDb > 0.0f ? -change : change;
    }

    AlbumPlan makePlan(std::vector<TrackStats> stats, const Settings& s, const SongChoices& choices, double listeningAt)
    {
        AlbumPlan album;
        auto& plan = album.plan;
        plan.edgeFilters = s.edgeFilters;
        plan.multiband = s.multiband;
        plan.glue = s.glue;
        plan.lowCutHz = s.lowCutHz;
        plan.highCutHz = s.highCutHz;
        plan.maxCompressionDb = s.maxCompressionDb;
        plan.ceilingDb = s.ceilingDb;
        plan.bandAttackMs = s.bandAttackMs;
        plan.bandReleaseMs = s.bandReleaseMs;
        plan.limiterReleaseMs = s.limiterReleaseMs;
        plan.glueRatio = s.glueRatio;
        plan.glueMs = s.glueMs;
        plan.glueLowCutHz = s.glueLowCutHz;
        plan.upwardRatio = s.upwardRatio;
        plan.upwardReleaseMs = s.upwardReleaseMs;
        album.maxGainDb = s.maxGainDb;
        plan.numTracks = (int) stats.size();
        album.usedTarget = album.commonLufs = s.targetLufs;
        if (stats.empty())
            return album;

        // The album's sound: every track at the same loudness, averaged.
        for (size_t b = 0; b < numThirds; ++b)
        {
            double sum = 0.0;
            for (const auto& t : stats)
                sum += powerToDb(t.spectrum[b] * dbToPower(-t.lufs));
            album.spectrumDb[b] = (float) (sum / (double) stats.size());
        }

        const auto edges = findCrossovers(album.spectrumDb);
        for (size_t c = 0; c < edges.size(); ++c)
            plan.crossovers[c] = (float) thirdUpperEdge(edges[c]);
        const auto bandOf = [&edges](int third)
        {
            size_t band = 0;
            while (band < edges.size() && third > edges[band])
                ++band;
            return band;
        };

        Thirds edgePower;
        const auto lowCut = Biquad::highPass(s.lowCutHz, 48000.0), highCut = Biquad::lowPass(s.highCutHz, 48000.0);
        for (int i = 0; i < numThirds; ++i)
            edgePower[(size_t) i] = s.edgeFilters ? lowCut.powerAt(thirdCentre(i), 48000.0) * highCut.powerAt(thirdCentre(i), 48000.0) : 1.0;

        for (auto& t : stats)
        {
            Proposal p;
            std::array<double, numBands> power {};
            for (int i = 0; i < numThirds; ++i)
                power[bandOf(i)] += t.spectrum[(size_t) i] * edgePower[(size_t) i];
            for (size_t b = 0; b < numBands; ++b)
                p.bandDb[b] = powerToDb(power[b]) - t.lufs;
            std::array<double, numBands> all {}, both {};
            for (size_t n = 0; n < t.crossBySecond.size(); ++n)
                for (int i = 0; i < numThirds; ++i)
                {
                    all[bandOf(i)] += t.spectrumBySecond[n][(size_t) i];
                    both[bandOf(i)] += t.crossBySecond[n][(size_t) i];
                }
            for (size_t b = 0; b < numBands; ++b)
                p.correlation[b] = all[b] > 0.0 ? (float) juce::jlimit(-1.0, 1.0, both[b] / all[b]) : 1.0f;
            p.stats = std::move(t);
            album.tracks.push_back(std::move(p));
        }

        for (size_t b = 0; b < numBands; ++b)
        {
            std::vector<float> levels;
            for (const auto& p : album.tracks)
                levels.push_back(p.bandDb[b]);
            const auto centre = median(levels);
            for (auto& p : album.tracks)
                p.againstAlbumDb[b] = p.bandDb[b] - centre;
        }

        Thirds sidePower;
        const auto sideFilter = Biquad::highPass(s.glueLowCutHz, 48000.0);
        for (int i = 0; i < numThirds; ++i)
            sidePower[(size_t) i] = sideFilter.powerAt(thirdCentre(i), 48000.0);

        auto common = std::numeric_limits<float>::max();
        std::vector<std::array<double, 200>> powerByPeak;
        for (size_t i = 0; i < album.tracks.size(); ++i)
        {
            auto& p = album.tracks[i];
            auto& out = plan.tracks[i];
            const auto& seconds = p.stats.spectrumBySecond;

            p.gainOnly = std::any_of(choices.gainOnly.begin(), choices.gainOnly.end(), [&p](double time) { return time >= p.stats.cutBefore && time < p.stats.cutAfter; });
            out.gainOnly = p.gainOnly;
            if (! p.gainOnly && s.toneMatch && album.tracks.size() >= minTracksToCompare)
                for (size_t b = 0; b < numBands; ++b)
                    p.toneDb[b] = toneMatchDb(p.againstAlbumDb[b], p.bandDb[b], s.toneMaxDb);
            out.toneDb = p.toneDb;
            plan.toneMatch = plan.toneMatch || std::any_of(p.toneDb.begin(), p.toneDb.end(), [](float db) { return db != 0.0f; });
            if (! p.gainOnly && s.monoRepair)
                planMonoRepair(p, out, plan.crossovers);
            plan.monoRepair = plan.monoRepair || std::any_of(out.monoShare.begin(), out.monoShare.end(), [](float x) { return x > 0.0f; });
            // From here on everything works on the sound after the filters.
            auto shape = edgePower;
            for (const auto& filter : toneFilters(plan.crossovers, p.toneDb, 48000.0))
                for (int t = 0; t < numThirds; ++t)
                    shape[(size_t) t] *= filter.powerAt(thirdCentre(t), 48000.0);
            std::array<double, numBands> shapedPower {};
            for (int t = 0; t < numThirds; ++t)
                shapedPower[bandOf(t)] += p.stats.spectrum[(size_t) t] * shape[(size_t) t];

            // Per second, the level of each compressor band after the filters.
            std::array<std::vector<float>, numBands> levels;
            for (const auto& second : seconds)
            {
                std::array<double, numBands> power {};
                for (int t = 0; t < numThirds; ++t)
                    power[bandOf(t)] += second[(size_t) t] * shape[(size_t) t];
                for (size_t b = 0; b < numBands; ++b)
                    levels[b].push_back(powerToDb(power[b]));
            }

            for (size_t b = 0; b < numBands; ++b)
            {
                // Multiband only takes what tone match leaves.
                const auto levelDb = powerToDb(shapedPower[b]) - p.stats.lufs;
                const auto excess = p.againstAlbumDb[b] + levelDb - p.bandDb[b];
                if (excess > s.bandToleranceDb)
                {
                    // Too much of this band for the album: bring its average level part of the way
                    // back, never by more than allowed.
                    const auto wanted = juce::jmin(s.maxCompressionDb, 0.01f * s.bandSharePercent * excess);
                    out.bands[b].ratio = s.bandOverRatio;
                    out.bands[b].thresholdDb = levelDb + p.stats.lufs - wanted / (1.0f - 1.0f / s.bandOverRatio);
                }
                else
                {
                    // Only touches the loudest moments.
                    out.bands[b].ratio = s.bandPeakRatio;
                    out.bands[b].thresholdDb = percentile(levels[b], 1.0 - 0.01 * s.bandLoudPercent);
                }
            }

            // Run the compressor on the measurements to know how much loudness it will take.
            double before = 0.0;
            std::vector<double> after(seconds.size());
            std::vector<float> side(seconds.size()), deepest(seconds.size());   // what the glue compressor hears, and what is used up of the limit
            for (size_t n = 0; n < seconds.size(); ++n)
            {
                std::array<double, numBands> gain;
                double heard = 0.0;
                for (size_t b = 0; b < numBands; ++b)
                {
                    const auto over = juce::jmax(0.0f, levels[b][n] - out.bands[b].thresholdDb);
                    const auto cut = s.multiband && ! p.gainOnly ? juce::jmin(s.maxCompressionDb, over * (1.0f - 1.0f / out.bands[b].ratio)) : 0.0f;
                    p.reductionDb[b] -= cut / (float) seconds.size();
                    deepest[n] = juce::jmax(deepest[n], cut);
                    gain[b] = dbToPower(-cut);
                }
                for (int t = 0; t < numThirds; ++t)
                {
                    const auto k = seconds[n][(size_t) t] * kWeights()[(size_t) t];
                    before += k;
                    after[n] += k * shape[(size_t) t] * gain[bandOf(t)];
                    heard += seconds[n][(size_t) t] * shape[(size_t) t] * gain[bandOf(t)] * sidePower[(size_t) t];
                }
                side[n] = powerToDb(heard);
            }
            if (s.glue && ! p.gainOnly)
            {
                // The louder part of the song is held together, whatever its gain.
                out.glueThresholdDb = percentile(side, 1.0 - 0.01 * s.gluePercent);
                for (size_t n = 0; n < seconds.size(); ++n)
                {
                    const auto over = juce::jmax(0.0f, side[n] - out.glueThresholdDb);
                    const auto cut = juce::jmin(s.maxCompressionDb - deepest[n], over * (1.0f - 1.0f / s.glueRatio));
                    p.glueDb -= cut / (float) seconds.size();
                    after[n] *= dbToPower(-cut);
                }
            }
            p.lossDb = p.gainOnly ? 0.0f : powerToDb(before) - powerToDb(sumOf(after));
            p.peakBySecond = p.stats.peakBySecond;
            powerByPeak.push_back(p.stats.powerByPeak);
        }

        // The estimate knows nothing about what the filters do to a peak. The recording does. The key needs the switches of the
        // whole plan, so this waits until all tracks have theirs.

        for (size_t i = 0; i < album.tracks.size(); ++i)
        {
            auto& p = album.tracks[i];
            auto truePeakDb = p.stats.truePeakDb;
            const auto key = shapeKey(p.stats, plan, (int) i);
            const auto known = std::find_if(choices.shaped.begin(), choices.shaped.end(), [&key](const Shaped& x) { return isSameShape(x.key, key); });
            if (p.gainOnly)
                p.measured = true;   // nothing to estimate
            else if (known != choices.shaped.end())
            {
                p.measured = true;
                p.lossDb = p.stats.lufs - known->lufs;
                truePeakDb = known->truePeakDb;
                p.peakBySecond = known->peakBySecond;
                powerByPeak[i] = known->powerByPeak;
            }
            const auto peaksToo = s.peakControl && ! p.gainOnly, liftsToo = s.upward && ! p.gainOnly;

            p.maxGainDb = s.ceilingDb - truePeakDb;
            const auto most = juce::jmin(p.maxGainDb, s.maxGainDb);
            const auto over = peaksToo ? juce::jlimit(0.0f, s.peakMaxDb, s.maxGainDb - most) : 0.0f;
            p.reachableLufs = p.stats.lufs - p.lossDb + most + over
                            + shapedLoudness(powerByPeak[i], s, most + over, over, liftsToo ? s.upwardMaxDb : 0.0f);
            common = juce::jmin(common, p.reachableLufs);
        }

        album.commonLufs = common;

        for (size_t i = 0; i < album.tracks.size(); ++i)
        {
            auto& p = album.tracks[i];
            for (const auto& t : choices.trims)
                if (t.time >= p.stats.cutBefore && t.time < p.stats.cutAfter)
                    p.trimDb = t.db;

            const auto wanted = album.usedTarget - p.stats.lufs + p.lossDb + p.trimDb;
            p.wantedGainDb = wanted;
            p.gainDb = juce::jlimit(-24.0f, s.maxGainDb, juce::jmin(wanted, p.maxGainDb));
            // Only what the gain cannot give, so tracks that reach the target stay as they are. Peak control goes first,
            // because it touches a few moments only, and upward compression gives what is left.
            auto missing = wanted - p.gainDb;
            if (s.peakControl && ! p.gainOnly && missing > 0.05f)
            {
                const auto start = p.gainDb;
                const auto wins = [&](float over) { return over + shapedLoudness(powerByPeak[i], s, start + over, over, 0.0f); };
                p.peakDb = juce::jlimit(0.0f, s.peakMaxDb, s.maxGainDb - start);
                if (wins(p.peakDb) > missing)
                {
                    auto low = 0.0f;
                    for (int n = 0; n < 12; ++n)
                    {
                        const auto middle = 0.5f * (low + p.peakDb);
                        (wins(middle) > missing ? p.peakDb : low) = middle;
                    }
                }
                p.peakLossDb = p.peakDb - wins(p.peakDb);
                p.gainDb = start + p.peakDb;
                missing -= wins(p.peakDb);
                for (const auto& m : p.peakBySecond)
                    p.peakSeconds += p.peakDb > 0.0f && m.db + p.gainDb > s.ceilingDb + 0.05f ? 1 : 0;
            }
            const auto lifted = [&](float most)
            {
                return shapedLoudness(powerByPeak[i], s, p.gainDb, p.peakDb, most) - shapedLoudness(powerByPeak[i], s, p.gainDb, p.peakDb, 0.0f);
            };
            if (s.upward && ! p.gainOnly && missing > 0.05f)
            {
                p.liftDb = s.upwardMaxDb;
                p.liftedDb = lifted(p.liftDb);
                if (p.liftedDb > missing)
                {
                    auto low = 0.0f;
                    for (int n = 0; n < 12; ++n)
                    {
                        const auto middle = 0.5f * (low + p.liftDb);
                        (lifted(middle) > missing ? p.liftDb : low) = middle;
                    }
                    p.liftedDb = lifted(p.liftDb);
                }
            }
            p.limitedByPeak = p.maxGainDb + p.peakDb < juce::jmin(p.neededGainDb(), s.maxGainDb) - 0.05f;
            p.expectedLufs = p.stats.lufs - p.lossDb + p.gainDb - p.peakLossDb + p.liftedDb;
            plan.tracks[i].liftDb = p.liftDb;

            plan.tracks[i].from = i == 0 ? -1.0e9 : p.stats.cutBefore;
            plan.tracks[i].to = p.stats.cutAfter;
            plan.tracks[i].gainDb = p.gainDb;
        }
        addAdvice(album, s, listeningAt);
        return album;
    }
}
