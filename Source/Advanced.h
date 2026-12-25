#pragma once

#include "Core/Common.h"

/** The settings behind the Advanced button, in one place: parameter, default, range and help.
    The default is the one in norm::Settings. Never change an id after a release. */
struct AdvancedParameter
{
    const char* group;
    const char* id;
    const char* name;
    float from, to, step;
    const char* unit;
    float norm::Settings::* value;
    const char* tip;
};

constexpr AdvancedParameter advancedParameters[] = {
    { "Multiband", "bandTolerance", "Stands out from", 0.0f, 12.0f, 0.1f, "dB", &norm::Settings::bandToleranceDb,
      "A band this much stronger than in the rest of the album is brought back. Less than this is taste." },
    { "Multiband", "bandShare", "Bring back", 10.0f, 100.0f, 5.0f, "%", &norm::Settings::bandSharePercent,
      "How much of that difference is taken away, on average over the song." },
    { "Multiband", "bandOverRatio", "Ratio, strong band", 1.1f, 6.0f, 0.1f, ": 1", &norm::Settings::bandOverRatio,
      "Ratio in a band that stands out." },
    { "Multiband", "bandPeakRatio", "Ratio, other bands", 1.1f, 6.0f, 0.1f, ": 1", &norm::Settings::bandPeakRatio,
      "Ratio in all other bands, for their loudest moments only." },
    { "Multiband", "bandLoudPart", "Loudest moments", 1.0f, 50.0f, 1.0f, "%", &norm::Settings::bandLoudPercent,
      "How much of the song counts as its loudest moments." },
    { "Multiband", "bandAttack", "Attack", 1.0f, 200.0f, 1.0f, "ms", &norm::Settings::bandAttackMs,
      "Shorter catches the hits, longer lets them through." },
    { "Multiband", "bandRelease", "Release", 20.0f, 2000.0f, 10.0f, "ms", &norm::Settings::bandReleaseMs,
      "Shorter comes back faster and can pump." },

    { "Glue", "glueRatio", "Ratio", 1.1f, 6.0f, 0.1f, ": 1", &norm::Settings::glueRatio,
      "How strongly the louder part of the song is held together." },
    { "Glue", "gluePart", "Works on the loudest", 5.0f, 90.0f, 5.0f, "%", &norm::Settings::gluePercent,
      "How much of the song is over the threshold. The threshold follows from this, for each song." },
    { "Glue", "glueTime", "Speed", 50.0f, 3000.0f, 10.0f, "ms", &norm::Settings::glueMs,
      "Attack and release in one. Longer follows the song, shorter follows the beat." },
    { "Glue", "glueLowCut", "Ignore bass below", 20.0f, 500.0f, 5.0f, "Hz", &norm::Settings::glueLowCutHz,
      "The bass does not make it work. The sound itself is not cut." },

    { "Peak control", "peakMax", "Take off peaks at most", 0.5f, 6.0f, 0.1f, "dB", &norm::Settings::peakMaxDb,
      "The most the limiter takes off a peak, and only in tracks that stay short of the target. More than 3 dB can be heard." },

    { "Upward compression", "upwardMax", "Lift at most", 0.5f, 6.0f, 0.1f, "dB", &norm::Settings::upwardMaxDb,
      "The most it adds, and only to tracks that stay short of the target. The highest peaks stay where they are." },
    { "Upward compression", "upwardRatio", "Ratio", 1.2f, 10.0f, 0.1f, ": 1", &norm::Settings::upwardRatio,
      "Counted down from the ceiling. Higher lifts also what lies close under the peaks, so the track gets denser." },
    { "Upward compression", "upwardRelease", "Release", 20.0f, 1000.0f, 10.0f, "ms", &norm::Settings::upwardReleaseMs,
      "How soon the lift is back after a peak. Shorter is louder and can pump. Before a peak it always lets go in time." },

    { "Tone match", "toneMax", "Change at most", 0.5f, 4.0f, 0.1f, "dB", &norm::Settings::toneMaxDb,
      "The most it changes one of the four bands. It stops at the edge of what the other songs do." },

    { "Level", "maxGain", "Raise at most", 0.0f, 24.0f, 0.5f, "dB", &norm::Settings::maxGainDb,
      "A song that needs more than this is better raised in the mix. The ceiling always comes first." },
    { "Level", "limiterRelease", "Limiter release", 10.0f, 1000.0f, 10.0f, "ms", &norm::Settings::limiterReleaseMs,
      "How soon the limiter lets go after a peak. Without Peak control it should have nothing to do." },

    { "Split tracks", "splitSilence", "Silence kept", 0.0f, 5.0f, 0.1f, "s", &norm::Settings::splitSilenceSeconds,
      "Before and after each song, as far as the gap allows." },
};
