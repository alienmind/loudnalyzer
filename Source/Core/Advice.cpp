#include "Album.h"
#include <algorithm>

namespace norm
{
    namespace
    {
        juce::String oneDecimal(float v) { return juce::String(v, 1); }
        juce::String hertz(double hz)
        {
            // Two significant digits: a third octave is not more exact than that.
            const auto step = std::pow(10.0, std::floor(std::log10(hz)) - 1.0);
            const auto rounded = std::round(hz / step) * step;
            return rounded >= 1000.0 ? juce::String(rounded / 1000.0, 1) + " kHz" : juce::String(juce::roundToInt(rounded)) + " Hz";
        }

        void advisePeaks(Proposal& p, const Settings& s)
        {
            if (! p.limitedByPeak)
                return;

            // Every place that would go over the ceiling with the gain the target asks for. Places
            // closer than 3 s are one event for whoever has to fix them.
            const auto wanted = juce::jmin(p.neededGainDb(), s.maxGainDb);
            const auto allowed = s.ceilingDb + p.peakDb - wanted;   // peak control takes peakDb off by itself
            std::vector<PeakMoment> places;
            double lastOver = -100.0;
            for (const auto& m : p.stats.peakBySecond)
            {
                if (m.db <= allowed + 0.05f)
                    continue;
                if (m.time - lastOver > 3.0)
                    places.push_back(m);
                else if (m.db > places.back().db)
                    places.back() = m;
                lastOver = m.time;
            }
            if (places.empty())
                return;
            std::sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.db > b.db; });

            const auto shortBy = wanted - p.gainDb;
            const auto worst = places.front().db - allowed;
            Advice a;
            a.priority = shortBy >= 1.0f ? Priority::high : Priority::medium;
            if (places.size() <= 6)
            {
                juce::StringArray list, onTimeline;
                for (const auto& m : places)
                {
                    list.add(formatTime(m.time - p.stats.start) + (list.isEmpty() ? " into the track by " : " by ") + oneDecimal(m.db - allowed) + " dB");
                    onTimeline.add(formatTime(m.time));
                }
                a.action = "Turn down " + juce::String(places.size() == 1 ? "one peak" : juce::String((int) places.size()) + " peaks")
                         + " in the mix: " + list.joinIntoString(", ");
                a.why = "Only " + juce::String(places.size() == 1 ? "this place stops" : "these places stop")
                      + " the track, " + oneDecimal(shortBy) + " dB short of the target. " + (p.peakDb > 0.0f ? "Peak control handles the rest" : "The rest fits under the ceiling") + ". On the DAW timeline: "
                      + onTimeline.joinIntoString(", ") + ".";
            }
            else
            {
                a.action = "Control the loudest hits in the mix by about " + oneDecimal(worst)
                         + " dB (transient shaper or limiter on that instrument), or accept a lower level";
                a.why = "Peaks go over in " + juce::String((int) places.size()) + " places, the highest " + formatTime(places.front().time - p.stats.start)
                      + " into the track (" + formatTime(places.front().time) + " on the DAW timeline). The track ends " + oneDecimal(shortBy) + " dB short of the target.";
            }
            p.advice.push_back(a);
        }

        void adviseTone(AlbumPlan& album, size_t index, const Settings& s, bool compare)
        {
            auto& p = album.tracks[index];
            const auto& crossovers = album.plan.crossovers;
            for (size_t b = 0; compare && b < numBands; ++b)
            {
                const auto difference = p.againstAlbumDb[b];
                if (std::abs(difference) < 2.0f)
                    continue;
                const auto tooMuch = difference > 0.0f;

                // Where in the band the difference is largest.
                const auto from = b == 0 ? 0.0 : (double) crossovers[b - 1];
                const auto to = b == numBands - 1 ? 1.0e6 : (double) crossovers[b];
                auto largest = 0.0f;
                auto hz = from;
                for (int t = 0; t < numThirds; ++t)
                {
                    const auto centre = thirdCentre(t);
                    // Below 35 Hz and above 14 kHz differences are large and hardly heard.
                    if (centre < from || centre > to || centre < 35.0 || centre > 14000.0)
                        continue;
                    const auto level = powerToDb(p.stats.spectrum[(size_t) t]) - p.stats.lufs;
                    const auto d = (level - album.spectrumDb[(size_t) t]) * (tooMuch ? 1.0f : -1.0f);
                    if (d > largest)
                    {
                        largest = d;
                        hz = centre;
                    }
                }
                if (largest <= 0.0f)
                    continue;

                // The track at the other end, to compare by ear.
                size_t other = index;
                for (size_t i = 0; i < album.tracks.size(); ++i)
                    if ((album.tracks[i].againstAlbumDb[b] < album.tracks[other].againstAlbumDb[b]) == tooMuch
                        && album.tracks[i].againstAlbumDb[b] != album.tracks[other].againstAlbumDb[b])
                        other = i;

                Advice a;
                a.priority = std::abs(difference) >= 4.0f ? Priority::high : Priority::medium;
                const auto amount = juce::jlimit(1.0f, 4.0f, std::abs(difference) * 0.6f);
                const juce::String shape = b == 0 && hz < 60.0 ? "low shelf" : b == numBands - 1 && hz > 7000.0 ? "high shelf" : "wide bell";
                a.action = juce::String(tooMuch ? "Cut" : "Raise") + " about " + oneDecimal(amount) + " dB around " + hertz(hz) + " (" + shape + ")";
                a.why = juce::String(bandName((int) b)) + " band is " + oneDecimal(std::abs(difference)) + " dB "
                      + (tooMuch ? "too strong" : "too weak") + " for this album";
                if (other != index)
                    a.why << ", and " << oneDecimal(std::abs(difference - album.tracks[other].againstAlbumDb[b])) << " dB "
                          << (tooMuch ? "above" : "below") << " track " << (int) other + 1;
                a.why << ".";
                if (tooMuch && s.multiband && p.reductionDb[b] < -0.2f)
                    a.why << " The compressor here already takes " << oneDecimal(-p.reductionDb[b]) << " dB; the mix is the better place.";
                p.advice.push_back(a);
            }

            // One third octave far above both sides, all through the track.
            for (int t = 4; t < numThirds - 4; ++t)
            {
                const auto at = [&p](int i) { return powerToDb(p.stats.spectrum[(size_t) i]); };
                const auto above = at(t) - 0.25f * (at(t - 2) + at(t - 1) + at(t + 1) + at(t + 2));
                if (above >= 10.0f && at(t) - p.stats.lufs > -20.0f)
                    p.advice.push_back({ Priority::low, {}, "Listen for a resonance around " + hertz(thirdCentre(t)),
                                         "It stands " + oneDecimal(above) + " dB over the frequencies next to it. Fine if it is a drone or the key of the song." });
            }
        }

        /** Which frequencies cancel in mono, and where in the song. False when none do or it is not known. */
        /** 0 is only wide: mono loses 3 dB of it, as of any two sounds that have nothing to do with each other. Here it loses 1.5 dB more. */
        constexpr float cancelling = -0.3f;

        bool adviseMono(Proposal& p, const std::array<float, numBands - 1>& crossovers)
        {
            const auto& t = p.stats;
            if (! t.crossKnown || t.crossBySecond.empty())
                return false;
            auto found = false;
            for (size_t b = 0; b < numBands; ++b)
            {
                const auto from = b == 0 ? 0.0 : (double) crossovers[b - 1];
                const auto to = b == numBands - 1 ? 1.0e6 : (double) crossovers[b];
                std::vector<double> power(t.crossBySecond.size()), cross(t.crossBySecond.size());
                auto total = 0.0, most = 0.0;
                auto hz = 0.0;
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
                        total += t.spectrumBySecond[n][(size_t) i];
                        cancels -= t.crossBySecond[n][(size_t) i];
                    }
                    if (cancels > most)
                    {
                        most = cancels;
                        hz = centre;
                    }
                }
                const auto average = total / (double) power.size();
                if (powerToDb(average) - t.lufs < -25.0f)
                    continue;   // too quiet to be missed

                auto seconds = 0;
                size_t worst = 0;
                auto lowest = 0.0;
                for (size_t n = 0; n < power.size(); ++n)
                {
                    if (power[n] < average * 0.06)   // 12 dB under its own average
                        continue;
                    const auto c = cross[n] / power[n];
                    seconds += c < cancelling ? 1 : 0;
                    if (c < lowest)
                    {
                        lowest = c;
                        worst = n;
                    }
                }
                const auto name = juce::String(bandName((int) b));
                const auto allThrough = p.correlation[b] < cancelling;
                if (allThrough || (seconds >= 3 && seconds * 10 >= (int) power.size()))
                {
                    found = true;
                    const auto place = hz > 0.0 ? hertz(hz) : hertz(b == 0 ? 60.0 : from);
                    p.advice.push_back({ allThrough ? Priority::high : Priority::medium, {},
                                         "Fix the phase of what plays around " + place + ": flip one side, change its delay, or use one side of that sound on both",
                                         "Left and right cancel in the " + name + " band: correlation " + juce::String(p.correlation[b], 2) + " over the track, under -0.3 for "
                                             + juce::String(seconds) + " s, lowest " + juce::String(lowest, 2) + " at " + formatTime(t.peakBySecond[worst].time - t.start)
                                             + ". On a mono speaker this gets quieter or disappears, and narrowing it does not bring it back. Usual causes: wideners, chorus, doubled or delayed takes." });
                }
                else if (b == 0 && p.correlation[b] < 0.3f)
                {
                    p.advice.push_back({ Priority::low, {}, "Check the bass in mono",
                                         "Correlation below " + hertz(to) + " is " + juce::String(p.correlation[b], 2) + ". Bass usually sits near 1." });
                }
            }
            return found;
        }

        void adviseStereoAndDynamics(AlbumPlan& album, Proposal& p, const Settings& s, float medianRange, bool compare, bool playing)
        {
            const auto& t = p.stats;
            if (! adviseMono(p, album.plan.crossovers) && t.correlation < cancelling)
                p.advice.push_back({ Priority::high, {}, "Check the track in mono and fix the phase of what disappears, the bass first",
                                     "Correlation is " + juce::String(t.correlation, 2) + ": left and right cancel each other on mono speakers." });
            if (std::abs(t.balanceDb) > 1.5f)
                p.advice.push_back({ Priority::medium, {}, "Move the balance towards the " + juce::String(t.balanceDb > 0.0f ? "right" : "left"),
                                     juce::String(t.balanceDb > 0.0f ? "Left" : "Right") + " is " + oneDecimal(std::abs(t.balanceDb)) + " dB louder over the whole track." });

            if (playing)
                return;   // the rest needs the whole song
            const auto peakToLoudness = t.truePeakDb - t.lufs;
            if (peakToLoudness < 8.0f && t.range < 4.0f && t.end - t.start > 30.0)
                p.advice.push_back({ Priority::medium, {}, "Ease the compression or limiting in the mix",
                                     "Peaks are only " + oneDecimal(peakToLoudness) + " dB over the loudness and LRA is " + oneDecimal(t.range) + ": it is already dense." });
            if (compare && t.range > medianRange + 6.0f)
                p.advice.push_back({ Priority::low, {}, "Check that the quiet parts are still heard, and automate them up in the mix if not",
                                     "LRA is " + oneDecimal(t.range) + " LU against " + oneDecimal(medianRange) + " for the album." });
            if (p.neededGainDb() > s.maxGainDb + 0.05f)
                p.advice.push_back({ Priority::high, {}, "Raise the level in the mix by " + oneDecimal(p.neededGainDb() - s.maxGainDb) + " dB or more",
                                     "The track is " + oneDecimal(p.wantedGainDb) + " dB under the target. Loudnalyzer adds " + juce::String(s.maxGainDb) + " dB at most." });
        }
    }

    const char* bandName(int band)
    {
        constexpr const char* names[numBands] = { "Low", "Low-mid", "High-mid", "High" };
        return names[juce::jlimit(0, numBands - 1, band)];
    }

    juce::String formatTime(double seconds)
    {
        const auto s = juce::roundToInt(std::floor(juce::jmax(0.0, seconds)));
        return juce::String(s / 60) + ":" + juce::String(s % 60).paddedLeft('0', 2);
    }

    void addAdvice(AlbumPlan& album, const Settings& s, double listeningAt)
    {
        std::vector<float> ranges;
        for (const auto& p : album.tracks)
            ranges.push_back(p.stats.range);
        std::sort(ranges.begin(), ranges.end());
        const auto compare = listeningAt < 0.0 && album.tracks.size() >= minTracksToCompare;
        const auto medianRange = ranges.empty() ? 0.0f : ranges[ranges.size() / 2];

        for (size_t i = 0; i < album.tracks.size(); ++i)
        {
            auto& p = album.tracks[i];
            p.advice.clear();
            if (listeningAt >= p.stats.start && listeningAt < p.stats.end + s.minGapSeconds)
            {
                // Peaks only go up and stereo does not need the rest of the song, so these can be told already.
                if (p.stats.end - p.stats.start >= 10.0)
                {
                    advisePeaks(p, s);
                    adviseStereoAndDynamics(album, p, s, medianRange, false, true);
                }
                std::stable_sort(p.advice.begin(), p.advice.end(), [](const Advice& a, const Advice& b) { return a.priority < b.priority; });
                for (auto& a : p.advice)
                    a.action = "So far: " + a.action;
                if (p.advice.empty())
                    p.advice.push_back({ Priority::low, {}, "Listening...", "Nothing to fix so far. The rest of the advice comes when the track ends." });
                continue;
            }
            advisePeaks(p, s);
            adviseTone(album, i, s, compare);
            adviseStereoAndDynamics(album, p, s, medianRange, compare, false);
            const auto seconds = (int) p.stats.peakBySecond.size();
            const auto manyPeaks = p.peakSeconds >= 5 && p.peakSeconds * 10 >= seconds;
            const auto peaksTaken = "It takes up to " + oneDecimal(p.peakDb) + " dB off in " + juce::String(p.peakSeconds) + " of " + juce::String(seconds) + " s";
            if (manyPeaks)
                p.advice.push_back({ Priority::medium, {}, "Compare A and B: Peak control works in many places of this track",
                                     peaksTaken + ". These are no longer a few peaks, so hits can lose their punch. A lower target or fewer peaks in the mix avoids it." });
            if (! p.stats.wholeHeard)
                p.advice.push_back({ Priority::medium, {}, "Play this track from start to end",
                                     "Part of it, or the silence around it, was not measured, so its numbers can still change." });
            std::stable_sort(p.advice.begin(), p.advice.end(), [](const Advice& a, const Advice& b) { return a.priority < b.priority; });
            if (p.advice.empty())
                p.advice.push_back({ Priority::low, {}, "Nothing to fix: the gain is enough",
                                     compare ? "Level, tone and stereo fit the rest of the album."
                                     : listeningAt >= 0.0 ? "Level and stereo are fine. It is compared with the album when you stop playing."
                                     : "Level and stereo are fine. Comparing the tone needs at least " + juce::String((int) minTracksToCompare) + " tracks." });
            if (p.peakSeconds > 0 && ! manyPeaks)
                p.advice.push_back({ Priority::low, {}, "Peak control makes this track " + oneDecimal(p.peakDb - p.peakLossDb) + " dB louder",
                                     peaksTaken + ". The rest of the track only gets its gain." });
            if (p.liftedDb > 0.05f)
                p.advice.push_back({ Priority::low, {}, "Upward compression makes this track " + oneDecimal(p.liftedDb) + " dB louder",
                                     "It adds up to " + oneDecimal(p.liftDb) + " dB to everything under the peaks, which stay where they are." });
        }
    }
}
