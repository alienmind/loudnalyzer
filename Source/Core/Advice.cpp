#include "Album.h"
#include <algorithm>
#include <cstring>
#include <tuple>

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

            // Every place that would go over the ceiling with the gain the target asks for. Peaks closer than 3 s are one
            // passage for whoever has to fix them, but all of them hold the track back, not only the highest.
            struct Place { PeakMoment highest; double first, last; };
            const auto wanted = juce::jmin(p.neededGainDb(), s.maxGainDb);
            const auto allowed = s.ceilingDb + p.peakDb - wanted;   // peak control takes peakDb off by itself
            std::vector<Place> places;
            auto secondsOver = 0;
            for (const auto& m : p.peakBySecond)
            {
                if (m.db <= allowed + 0.05f)
                    continue;
                ++secondsOver;
                if (places.empty() || m.time - places.back().last > 3.0)
                    places.push_back({ m, m.time, m.time });
                else if (m.db > places.back().highest.db)
                    places.back().highest = m;
                places.back().last = m.time;
            }
            if (places.empty())
                return;
            std::sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.highest.db > b.highest.db; });

            const auto shortBy = wanted - p.gainDb;
            const auto worst = places.front().highest.db - allowed;
            Advice a;
            a.kind = Kind::fix;
            a.priority = shortBy >= 1.0f ? Priority::high : Priority::medium;
            if (places.size() <= 6 && secondsOver <= 12)
            {
                juce::StringArray list, onTimeline;
                auto passages = false;
                for (const auto& place : places)
                {
                    const auto times = [&place](double offset)
                    {
                        const auto from = formatTime(place.first - offset), to = formatTime(place.last - offset);
                        return from == to ? from : from + " to " + to;
                    };
                    const auto several = place.last > place.first;
                    passages = passages || several;
                    list.add(times(p.stats.start) + (list.isEmpty() ? " into the track by " : " by ") + (several ? "up to " : "")
                             + oneDecimal(place.highest.db - allowed) + " dB");
                    onTimeline.add(times(0.0));
                }
                const juce::String one = passages ? "passage" : "peak";
                a.action = "Turn down " + (places.size() == 1 ? "one " + one : juce::String((int) places.size()) + (passages ? " places" : " peaks"))
                         + " in the mix: " + list.joinIntoString(", ");
                a.why = "Only " + juce::String(places.size() == 1 ? "this place stops" : "these places stop")
                      + " the track, " + oneDecimal(shortBy) + " dB short of the target. "
                      + (passages ? "Between two times there are several peaks: turn down each one over " + oneDecimal(allowed) + " dBTP, not only the highest. " : "")
                      + (p.peakDb > 0.0f ? "Peak control handles the rest" : "The rest fits under the ceiling")
                      + (p.stats.exact ? juce::String(".") : (s.fromFiles ? ". In the file: " : ". On the DAW timeline: ") + onTimeline.joinIntoString(", ") + ".");
            }
            else
            {
                a.action = "Control the loudest hits in the mix by about " + oneDecimal(worst)
                         + " dB (transient shaper or limiter on that instrument), or accept a lower level";
                a.why = "Peaks go over in " + juce::String(secondsOver) + " different seconds, the highest " + formatTime(places.front().highest.time - p.stats.start)
                      + " into the track"
                      + (p.stats.exact ? juce::String() : " (" + formatTime(places.front().highest.time) + (s.fromFiles ? " in the file)" : " on the DAW timeline)")) + ". The track ends " + oneDecimal(shortBy) + " dB short of the target.";
            }
            p.advice.push_back(a);
        }

        /** Where a band is this far under the loudness of its song, nobody hears a few dB more or less. */
        constexpr float inaudibleDb = -45.0f;
        /** Songs this far apart are usually meant to be, and an EQ does not close it. */
        constexpr float styleDb = 8.0f;
        /** From here on the gain brings up what was hidden under the music. */
        constexpr float noisyGainDb = 8.0f;

        /** So far from the other songs in this band that it is taken for style. Nobody hears more of what is inaudible. */
        bool isStyle(const Proposal& p, size_t band)
        {
            const auto difference = p.againstAlbumDb[band];
            return std::abs(difference) >= styleDb && (difference < 0.0f || p.bandDb[band] >= inaudibleDb);
        }

        /** An export of this plugin that comes back in: every song is at the target, or under it with its peaks at the ceiling. */
        void findFinished(AlbumPlan& album, const Settings& s)
        {
            constexpr auto close = 0.5f;   // an export without a recording can miss the target by some tenths
            juce::StringArray quieter;
            size_t atTarget = 0;
            for (size_t i = 0; i < album.tracks.size(); ++i)
            {
                const auto& p = album.tracks[i];
                const auto under = album.usedTarget + p.trimDb - p.stats.lufs;
                const auto room = s.ceilingDb - p.stats.truePeakDb;
                if (! p.stats.wholeHeard || under < -close || room < -0.2f || (under > close && room > 0.2f))
                    return;
                if (under <= close)
                    ++atTarget;
                else
                    quieter.add(juce::String((int) i + 1));
            }
            // Mixes with their peaks at the ceiling are no masters yet.
            if (atTarget == 0 || atTarget * 2 < album.tracks.size())
                return;
            album.finished = true;
            const auto one = quieter.size() == 1;
            album.advice.push_back({ Priority::high, Kind::none, {}, "This album looks finished. Do not correct it again",
                                     (quieter.isEmpty() ? juce::String("Every track is at the target.")
                                      : "The tracks are at the target. Only " + juce::String(one ? "track " : "tracks ") + quieter.joinIntoString(", ")
                                            + (one ? " is quieter: its peaks are" : " are quieter: their peaks are") + " at the ceiling already.")
                                         + " A second pass would filter and compress the sound again and bring nothing: the gains in the table are what that pass would do. To change something, go back to the mix." });
        }

        /** One question for the whole album. Asked at each song it would hide the advice that matters. */
        void adviseStyle(AlbumPlan& album)
        {
            juce::StringArray bands;
            for (size_t b = 0; b < numBands; ++b)
            {
                juce::StringArray more, less;
                for (size_t i = 0; i < album.tracks.size(); ++i)
                    if (isStyle(album.tracks[i], b))
                        (album.tracks[i].againstAlbumDb[b] > 0.0f ? more : less).add(juce::String((int) i + 1));
                juce::StringArray parts;
                for (const auto& [list, word] : { std::pair(&more, "much more"), std::pair(&less, "much less") })
                    if (! list->isEmpty())
                        parts.add(juce::String(word) + " in track" + (list->size() > 1 ? "s " : " ") + list->joinIntoString(", "));
                if (! parts.isEmpty())
                    bands.add(juce::String(bandName((int) b)) + " band: " + parts.joinIntoString(", "));
            }
            if (! bands.isEmpty())
                album.advice.push_back({ Priority::low, Kind::check, {}, "Some songs sound very different from the others. If that is meant, leave it",
                                         bands.joinIntoString(". ") + ". They are 8 dB or more from the middle of this album, which is usually style. If not, change the balance of the instruments: an EQ does not close it." });
        }

        void adviseTone(AlbumPlan& album, size_t index, const Settings& s, bool compare)
        {
            auto& p = album.tracks[index];
            const auto& crossovers = album.plan.crossovers;
            std::vector<std::pair<int, size_t>> cuts;   // third octave, and place in the list
            for (size_t b = 0; compare && b < numBands; ++b)
            {
                const auto difference = p.againstAlbumDb[b];
                if (std::abs(difference) < 2.0f || std::abs(difference) >= styleDb)
                    continue;
                const auto tooMuch = difference > 0.0f;
                if (p.toneDb[b] != 0.0f && std::abs(difference + p.toneDb[b]) < 2.05f)
                    continue;   // tone match does it
                if (p.bandDb[b] < inaudibleDb)
                    continue;

                // Where in the band the difference is largest.
                const auto from = b == 0 ? 0.0 : (double) crossovers[b - 1];
                const auto to = b == numBands - 1 ? 1.0e6 : (double) crossovers[b];
                auto largest = 0.0f;
                auto third = -1;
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
                        third = t;
                    }
                }
                if (third < 0)
                    continue;
                const auto hz = thirdCentre(third);

                // The track at the other end, to compare by ear.
                size_t other = index;
                for (size_t i = 0; i < album.tracks.size(); ++i)
                    if ((album.tracks[i].againstAlbumDb[b] < album.tracks[other].againstAlbumDb[b]) == tooMuch
                        && album.tracks[i].againstAlbumDb[b] != album.tracks[other].againstAlbumDb[b])
                        other = i;

                Advice a;
                a.hz = hz;
                a.kind = album.finished ? Kind::check : Kind::fix;
                a.priority = std::abs(difference) >= 4.0f ? Priority::high : Priority::medium;
                const auto amount = juce::jlimit(1.0f, 4.0f, std::abs(difference) * 0.6f);
                const juce::String shape = b == 0 && hz < 60.0 ? "low shelf" : b == numBands - 1 && hz > 7000.0 ? "high shelf" : "wide bell";
                a.action = juce::String(tooMuch ? "Cut" : "Raise") + " about " + oneDecimal(amount) + " dB around " + hertz(hz) + " (" + shape + ")";
                if (album.finished)
                {
                    a.priority = Priority::medium;
                    a.action = "Too " + juce::String(tooMuch ? "much" : "little") + " around " + hertz(hz) + "? Only if you hear it, "
                             + (tooMuch ? "cut" : "raise") + " about " + oneDecimal(amount) + " dB there in the mix";
                }
                a.why = juce::String(bandName((int) b)) + " band is " + oneDecimal(std::abs(difference)) + " dB "
                      + (tooMuch ? "too strong for" : "too weak for") + " this album";
                if (other != index)
                    a.why << ", and " << oneDecimal(std::abs(difference - album.tracks[other].againstAlbumDb[b])) << " dB "
                          << (tooMuch ? "above" : "below") << " track " << (int) other + 1;
                a.why << ".";
                if (! album.finished && tooMuch && s.multiband && p.reductionDb[b] < -0.2f)
                    a.why << " The compressor here already takes " << oneDecimal(-p.reductionDb[b]) << " dB; the mix is the better place.";
                if (! album.finished && p.toneDb[b] != 0.0f)
                    a.why << " Tone match already does " << oneDecimal(std::abs(p.toneDb[b])) << " dB of it.";
                if (tooMuch)
                    cuts.push_back({ third, p.advice.size() });
                p.advice.push_back(a);
            }

            // One third octave far above both sides, all through the track.
            for (int t = 4; t < numThirds - 4; ++t)
            {
                const auto at = [&p](int i) { return powerToDb(p.stats.spectrum[(size_t) i]); };
                const auto above = at(t) - 0.25f * (at(t - 2) + at(t - 1) + at(t + 1) + at(t + 2));
                if (above < 10.0f || at(t) - p.stats.lufs <= -20.0f)
                    continue;
                const auto mains = [t](double hz) { return hz <= thirdUpperEdge(t) && hz > thirdUpperEdge(t - 1); };
                const auto why = "It stands " + oneDecimal(above) + " dB over the frequencies next to it. Fine if it is a drone or the key of the song."
                                         + (mains(50.0) || mains(60.0) ? juce::String(" Hum from the mains sits here too (") + (mains(50.0) ? "50" : "60")
                                                                              + " Hz): that stays when the music pauses." : juce::String());
                // The same place twice is one thing to do.
                const auto cut = std::find_if(cuts.begin(), cuts.end(), [t](const auto& c) { return std::abs(c.first - t) <= 1; });
                if (cut != cuts.end())
                    p.advice[cut->second].why << " Listen to " << hertz(thirdCentre(t)) << " first: much of it may be one tone. " << why;
                else
                    p.advice.push_back({ Priority::low, Kind::check, {}, "Listen for a resonance around " + hertz(thirdCentre(t)), why, thirdCentre(t) });
            }
        }

        /** Which frequencies cancel in mono, and where in the song. False when none do or it is not known. */
        bool adviseMono(Proposal& p, const std::array<float, numBands - 1>& crossovers, bool finished)
        {
            const auto& t = p.stats;
            if (! t.crossKnown || t.crossBySecond.empty())
                return false;
            auto found = false;
            for (size_t b = 0; b < numBands; ++b)
            {
                const auto from = b == 0 ? 0.0 : (double) crossovers[b - 1];
                const auto to = b == numBands - 1 ? 1.0e6 : (double) crossovers[b];
                const auto c = findCancelling(t, crossovers, b);
                const auto name = juce::String(bandName((int) b));
                if (c.found)
                {
                    found = true;
                    const auto place = c.hz > 0.0 ? hertz(c.hz) : hertz(b == 0 ? 60.0 : from);
                    const auto when = formatTime(t.peakBySecond[c.worstSecond].time - t.start);
                    if (! finished && p.monoWinDb[b] > 0.0f)
                    {
                        p.advice.push_back({ Priority::low, Kind::check, {}, "Listen in mono at " + when + ": Mono repair brings back what plays around " + place,
                                             "The " + name + " band gets about " + oneDecimal(p.monoWinDb[b]) + " dB louder there on a mono speaker, and a little narrower in stereo. A better fix is in the mix.", c.hz });
                        continue;
                    }
                    const juce::String causes = "Usual causes: wideners, chorus, doubled or delayed takes.";
                    if (c.allThrough)
                        p.advice.push_back({ Priority::high, Kind::fix, {},
                                             "Fix the phase of what plays around " + place + ": flip one side, change its delay, or use one side of that sound on both",
                                             "Left and right cancel in the " + name + " band: correlation " + juce::String(p.correlation[b], 2) + " over the track, under -0.3 for "
                                                 + juce::String(c.seconds) + " s, lowest " + juce::String(c.lowest, 2) + " at " + when
                                                 + ". On a mono speaker this gets quieter or disappears, and narrowing it does not bring it back. " + causes, c.hz });
                    else
                        p.advice.push_back({ Priority::medium, Kind::check, {},
                                             "Listen in mono at " + when + " to what plays around " + place + ". Only if it gets lost there, change the delay or the widening of that sound",
                                             "Left and right cancel in the " + name + " band for " + juce::String(c.seconds) + " of " + juce::String((int) t.crossBySecond.size()) + " s, lowest correlation "
                                                 + juce::String(c.lowest, 2) + ". Over the whole track it is " + juce::String(p.correlation[b], 2) + ", so do not flip a side of the whole track. " + causes, c.hz });
                }
                else if (b == 0 && p.correlation[b] < 0.3f)
                {
                    p.advice.push_back({ Priority::low, Kind::check, {}, "Check the bass in mono",
                                         "Correlation below " + hertz(to) + " is " + juce::String(p.correlation[b], 2) + ". Bass usually sits near 1." });
                }
            }
            return found;
        }

        void adviseStereoAndDynamics(AlbumPlan& album, Proposal& p, const Settings& s, float medianRange, bool compare, bool playing)
        {
            const auto& t = p.stats;
            if (! adviseMono(p, album.plan.crossovers, album.finished) && t.correlation < cancellingBelow)
                p.advice.push_back({ Priority::high, Kind::fix, {}, "Check the track in mono and fix the phase of what disappears, the bass first",
                                     "Correlation is " + juce::String(t.correlation, 2) + ": left and right cancel each other on mono speakers." });
            if (std::abs(t.balanceDb) > 1.5f)
                p.advice.push_back({ Priority::medium, Kind::fix, {}, "Move the balance towards the " + juce::String(t.balanceDb > 0.0f ? "right" : "left"),
                                     juce::String(t.balanceDb > 0.0f ? "Left" : "Right") + " is " + oneDecimal(std::abs(t.balanceDb)) + " dB louder over the whole track." });

            if (playing)
                return;   // the rest needs the whole song
            const auto peakToLoudness = t.truePeakDb - t.lufs;
            if (peakToLoudness < 8.0f && t.range < 4.0f && t.end - t.start > 30.0)
                p.advice.push_back({ Priority::medium, Kind::fix, {}, "Ease the compression or limiting in the mix",
                                     "Peaks are only " + oneDecimal(peakToLoudness) + " dB over the loudness and LRA is " + oneDecimal(t.range) + ": it is already dense." });
            if (compare && t.range > medianRange + 6.0f)
                p.advice.push_back({ Priority::low, Kind::check, {}, "Check that the quiet parts are still heard, and automate them up in the mix if not",
                                     "LRA is " + oneDecimal(t.range) + " LU against " + oneDecimal(medianRange) + " for the album." });
            if (! album.finished && p.neededGainDb() > s.maxGainDb + 0.05f)
                p.advice.push_back({ Priority::high, Kind::fix, {}, "Raise the level in the mix by " + oneDecimal(p.neededGainDb() - s.maxGainDb) + " dB or more",
                                     "The track is " + oneDecimal(p.wantedGainDb) + " dB under the target. Loudnalyzer adds " + juce::String(s.maxGainDb) + " dB at most." });
        }
    }

    const char* kindName(Kind kind)
    {
        return kind == Kind::fix ? "To fix" : kind == Kind::check ? "To check by ear" : kind == Kind::does ? "What Loudnalyzer does" : "";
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

    std::vector<TimeLink> findTimes(const juce::String& text, double songStart, double songEnd)
    {
        std::vector<int> letters;
        for (auto p = text.getCharPointer(); ! p.isEmpty();)
            letters.push_back((int) p.getAndAdvance());
        const auto at = [&](size_t i) { return i < letters.size() ? letters[i] : 0; };
        const auto isDigit = [&](size_t i) { return at(i) >= '0' && at(i) <= '9'; };
        const auto says = [&](size_t i, const char* words)
        {
            for (; *words != 0; ++words, ++i)
                if (at(i) != *words)
                    return false;
            return true;
        };
        // Minutes and seconds, as formatTime writes them. Moves i behind it.
        const auto read = [&](size_t& i, double& seconds)
        {
            auto end = i;
            auto minutes = 0;
            while (isDigit(end) && end < i + 3)
                minutes = minutes * 10 + at(end++) - '0';
            if (end == i || at(end) != ':' || ! isDigit(end + 1) || ! isDigit(end + 2) || isDigit(end + 3) || (at(end + 3) == ':' && isDigit(end + 4)) || at(end + 1) > '5')
                return false;
            seconds = minutes * 60.0 + (at(end + 1) - '0') * 10 + at(end + 2) - '0';
            i = end + 3;
            return true;
        };

        std::vector<TimeLink> links;
        auto onTimeline = false;
        for (size_t i = 0; i < letters.size();)
        {
            onTimeline = onTimeline || says(i, "On the DAW timeline:") || says(i, "In the file:");
            const auto first = i;
            auto from = 0.0;
            if ((i > 0 && (isDigit(i - 1) || at(i - 1) == ':' || at(i - 1) == '.')) || ! read(i, from))
            {
                ++i;
                continue;
            }
            auto to = from;
            for (const auto* between : { " to ", " - ", "-" })
                if (says(i, between))
                {
                    auto next = i + std::strlen(between);
                    if (auto second = 0.0; read(next, second) && second >= from)
                    {
                        to = second;
                        i = next;
                    }
                    break;
                }
            const auto inSong = [&](double t) { return t >= songStart - 1.0 && t <= songEnd; };
            const auto absolute = onTimeline || says(i, " on the DAW timeline") || says(i, " in the file)") || ! inSong(songStart + from);
            const auto offset = absolute ? 0.0 : songStart;
            if (inSong(offset + from))
                links.push_back({ (int) first, (int) i, offset + from, juce::jmin(offset + to, songEnd) });
        }
        return links;
    }

    void addAdvice(AlbumPlan& album, const Settings& s, double listeningAt)
    {
        std::vector<float> ranges;
        for (const auto& p : album.tracks)
            ranges.push_back(p.stats.range);
        std::sort(ranges.begin(), ranges.end());
        const auto compare = listeningAt < 0.0 && album.tracks.size() >= minTracksToCompare;
        album.advice.clear();
        album.finished = false;
        if (listeningAt < 0.0)
            findFinished(album, s);
        if (compare)
            adviseStyle(album);
        const auto medianRange = ranges.empty() ? 0.0f : ranges[ranges.size() / 2];

        const auto inOrder = [](const Advice& a, const Advice& b) { return std::tie(a.kind, a.priority) < std::tie(b.kind, b.priority); };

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
                std::stable_sort(p.advice.begin(), p.advice.end(), inOrder);
                for (auto& a : p.advice)
                    a.action = "So far: " + a.action;
                if (p.advice.empty())
                    p.advice.push_back({ Priority::low, Kind::none, {}, "Listening...", "Nothing to fix so far. The rest of the advice comes when the track ends." });
                continue;
            }
            if (! album.finished)
                advisePeaks(p, s);
            adviseTone(album, i, s, compare);
            adviseStereoAndDynamics(album, p, s, medianRange, compare, false);
            const auto seconds = (int) p.stats.peakBySecond.size();
            const auto quietGain = p.gainDb + (p.liftedDb > 0.05f ? p.liftDb : 0.0f);
            if (quietGain >= noisyGainDb)
                p.advice.push_back({ Priority::low, Kind::check, {}, "Listen to the start, the end and the quiet parts for hiss, hum and room noise",
                                     "They get up to " + oneDecimal(quietGain) + " dB louder, like the music." });
            const auto manyPeaks = p.peakSeconds >= 5 && p.peakSeconds * 10 >= seconds;
            const auto peaksTaken = "It takes up to " + oneDecimal(p.peakDb) + " dB off in " + juce::String(p.peakSeconds) + " of " + juce::String(seconds) + " s";
            if (manyPeaks && ! album.finished)
                p.advice.push_back({ Priority::medium, Kind::check, {}, "Compare A and B: Peak control works in many places of this track",
                                     peaksTaken + ". These are no longer a few peaks, so hits can lose their punch. A lower target or fewer peaks in the mix avoids it." });
            if (! p.stats.wholeHeard)
                p.advice.push_back({ Priority::medium, Kind::fix, {}, "Play this track from start to end",
                                     "Part of it, or the silence around it, was not measured, so its numbers can still change." });
            std::stable_sort(p.advice.begin(), p.advice.end(), inOrder);
            auto differs = false;
            for (size_t b = 0; b < numBands; ++b)
                differs = differs || isStyle(p, b);
            if (p.advice.empty())
                p.advice.push_back({ Priority::low, Kind::none, {}, album.finished ? "Nothing to fix" : "Nothing to fix: the gain is enough",
                                     compare && differs ? "Level and stereo are fine. Its tone is far from the other songs: see Whole album."
                                     : compare ? "Level, tone and stereo fit the rest of the album."
                                     : listeningAt >= 0.0 ? "Level and stereo are fine. It is compared with the album when you stop playing."
                                     : "Level and stereo are fine. Comparing the tone needs at least " + juce::String((int) minTracksToCompare) + " tracks." });
            if (album.finished)
                continue;   // the rest is about a correction that should not happen
            juce::StringArray tone;
            for (size_t b = 0; b < numBands; ++b)
                if (std::abs(p.toneDb[b]) >= 0.05f)   // less reads as 0.0 dB
                    tone.add(juce::String(bandName((int) b)) + (p.toneDb[b] > 0.0f ? " +" : " ") + oneDecimal(p.toneDb[b]) + " dB");
            if (! tone.isEmpty())
                p.advice.push_back({ Priority::low, Kind::does, {}, "Compare A and B: Tone match changes " + tone.joinIntoString(", "),
                                     "Up to the edge of what the other songs of this album do, not to their middle." });
            if (p.gainOnly)
                p.advice.push_back({ Priority::low, Kind::does, {}, "Only the gain is applied, as you chose", "No filters, compression, repair or tone match on this track." });
            if (p.peakSeconds > 0 && ! manyPeaks)
                p.advice.push_back({ Priority::low, Kind::does, {}, "Peak control makes this track " + oneDecimal(p.peakDb - p.peakLossDb) + " dB louder",
                                     peaksTaken + ". The rest of the track only gets its gain." });
            if (p.liftedDb > 0.05f)
                p.advice.push_back({ Priority::low, Kind::does, {}, "Upward compression makes this track " + oneDecimal(p.liftedDb) + " dB louder",
                                     "It adds up to " + oneDecimal(p.liftDb) + " dB to everything under the peaks, which stay where they are." });
        }
    }
}
