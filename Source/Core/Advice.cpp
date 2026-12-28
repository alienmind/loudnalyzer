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
            if (album.single)
            {
                album.advice.push_back({ Priority::high, Kind::none, {}, "This song looks finished. Do not correct it again",
                                         "It is at the target. A second pass would filter and compress the sound again and bring nothing: the gain in the table is what that pass would do. To change something, go back to the mix." });
                return;
            }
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

        /** A single has no album to compare its tone with, so its bass is compared with itself: a third octave that stands apart from
            both sides. The limits are lower than for Resonance, so it is only a place to listen to, and two at most. */
        void adviseBass(Proposal& p)
        {
            std::array<float, numThirds> spectrum;
            for (size_t i = 0; i < numThirds; ++i)
                spectrum[i] = powerToDb(p.stats.spectrum[i]) - p.stats.lufs;
            std::vector<double> told;   // by Resonance
            for (const auto& a : p.advice)
                if (a.hz > 0.0)
                    told.push_back(a.hz);
            for (const auto& x : findBassPlaces(spectrum, told))
            {
                const auto hz = thirdCentre(x.third);
                const auto range = hertz(thirdUpperEdge(x.third - 1)) + " to " + hertz(thirdUpperEdge(x.third));
                const juce::String word = x.isBump() ? " dB over " : " dB under ";
                const auto sides = oneDecimal(std::abs(x.below)) + word + "what lies below it and " + oneDecimal(std::abs(x.above)) + word + "what lies above it";
                if (x.isBump())
                    p.advice.push_back({ Priority::low, Kind::check, {}, "Listen for what stands out around " + hertz(hz) + ": mute the low sounds one at a time",
                                         "The range from " + range + " is " + sides + ". It can be the body of a kick, a bass note, or two sounds that add up. Fine if you like it. If it booms, change that sound in the mix, not the master.", hz });
                else
                    p.advice.push_back({ Priority::low, Kind::check, {}, "Listen for a gap around " + hertz(hz),
                                         "The range from " + range + " is " + sides + ". Fine if nothing is meant to play there. Two low sounds can also cancel each other: turn the polarity of one around and compare at the same volume. Do not fill the gap with an EQ on the master.", hz });
            }
        }

        /** The level of a single as it came in: what is a fault, and what only the target asks for. */
        void adviseLevel(Proposal& p, const Settings& s)
        {
            const auto peak = p.stats.truePeakDb;
            const auto over = peak - s.ceilingDb;
            if (over > 0.05f)
            {
                const auto without = "Loudnalyzer keeps what it puts out under " + oneDecimal(s.ceilingDb) + " dBTP. If you export without it, turn the master down by " + oneDecimal(over) + " dB.";
                if (peak > 0.05f)
                    p.advice.push_back({ Priority::high, Kind::fix, {}, "Bring the true peak down: it is +" + oneDecimal(peak) + " dBTP, " + oneDecimal(over) + " dB over the ceiling",
                                         "Over 0 dBTP a player or an MP3 can distort. " + without });
                else if (! p.limitedByPeak)
                    p.advice.push_back({ Priority::low, Kind::does, {}, "The true peak comes down to the ceiling or lower", "It is " + oneDecimal(peak) + " dBTP as it comes in. " + without });
            }
            else if (p.gainDb < -0.5f && p.wantedGainDb - p.trimDb < -0.5f && ! p.limitedByPeak)
                p.advice.push_back({ Priority::low, Kind::does, {}, "Turning this song down by " + oneDecimal(-p.gainDb) + " dB is optional",
                                     "Its true peak of " + oneDecimal(peak) + " dBTP is fine. Only the target of " + oneDecimal(s.targetLufs) + " LUFS asks for it: the song comes in at " + oneDecimal(p.stats.lufs) + ". To keep it louder, choose a higher target." });
        }

        /** Which part of a single is missing. Its end cannot be told from a stop in the middle: both have nothing after them. */
        void adviseMissing(Proposal& p)
        {
            const auto& t = p.stats;
            if (t.missingSeconds > 0.0)
                p.advice.push_back({ Priority::medium, Kind::fix, {}, "Play this song again: part of it was not measured",
                                     oneDecimal((float) t.missingSeconds) + " s are missing, the longest part from " + formatTime(t.missingAt - t.start) + " into the track. The numbers can still change." });
            if (! t.startHeard)
                p.advice.push_back({ Priority::low, Kind::fix, {}, "Start playing a second before the song",
                                     "Nothing was measured before its first sound, so its beginning can be missing." });
            if (! t.endHeard)
                p.advice.push_back({ Priority::low, Kind::fix, {}, "Let it play a few seconds past the end",
                                     "The measurement stops " + formatTime(t.end - t.start) + " into the track, while it still sounds. If the song ends there, only the silence after it is missing and the numbers hold. If not, the rest of the song is missing." });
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

    std::vector<BassPlace> findBassPlaces(const std::array<float, numThirds>& level, const std::vector<double>& told)
    {
        std::vector<BassPlace> places, result;
        for (int t = 1; t < numThirds - 1; ++t)
        {
            if (thirdCentre(t) < 30.0 || thirdCentre(t) > 300.0)
                continue;
            const auto here = level[(size_t) t], left = level[(size_t) t - 1], right = level[(size_t) t + 1];
            const BassPlace x { t, here - left, here - right };
            const auto bump = x.below >= bumpDb && x.above >= bumpDb && here > -20.0f;
            const auto gap = x.below <= -gapDb && x.above <= -gapDb && left > -20.0f && right > -20.0f;
            const auto known = std::any_of(told.begin(), told.end(), [t](double hz) { return std::abs(3.0 * std::log2(hz / thirdCentre(t))) < 1.5; });
            if ((bump || gap) && ! known)
                places.push_back(x);
        }
        std::stable_sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
        for (const auto& x : places)
            // A bump next to a gap is one fact.
            if (result.size() < 2 && std::none_of(result.begin(), result.end(), [&x](const auto& r) { return std::abs(r.third - x.third) <= 1; }))
                result.push_back(x);
        return result;
    }

    const char* missingPart(const TrackStats& t)
    {
        return t.wholeHeard ? "" : ! t.startHeard && t.missingSeconds == 0.0 ? "start" : ! t.endHeard && t.missingSeconds == 0.0 ? "end" : "inside";
    }

    const char* wholeName(const AlbumPlan& album) { return album.single ? "Whole song" : "Whole album"; }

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
        // The first song of an album looks the same while the rest is still to come.
        album.single = listeningAt < 0.0 && album.tracks.size() == 1;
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
            if (album.single)
                adviseBass(p);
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
            if (album.single)
                adviseMissing(p);
            else if (! p.stats.wholeHeard)
                p.advice.push_back({ Priority::medium, Kind::fix, {}, "Play this track from start to end",
                                     "Part of it, or the silence around it, was not measured, so its numbers can still change." });
            if (album.single && ! album.finished)
                adviseLevel(p, s);
            std::stable_sort(p.advice.begin(), p.advice.end(), inOrder);
            auto differs = false;
            for (size_t b = 0; b < numBands; ++b)
                differs = differs || isStyle(p, b);
            if (album.single && (p.advice.empty() || p.advice.front().kind == Kind::does))
                p.advice.insert(p.advice.begin(), { Priority::low, Kind::none, {}, "Nothing to fix: ready for listening tests",
                                                    "Level, stereo and dynamics are fine, and nothing stands out from 30 to 300 Hz. Listen in mono, at low volume and on a second system." });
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
