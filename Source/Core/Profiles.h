#pragma once

#include <cmath>
#include <iterator>

namespace norm
{
    /** Target and ceiling for a place to publish. `id` is saved in projects: never change one. */
    struct Profile
    {
        const char* id;
        const char* name;
        float targetLufs, ceilingDb;
        bool isService;
        const char* note;
    };

    // Only Spotify's and EBU's figures come from their own pages. The rest are what mastering sources
    // report, looked up in December 2026, and the notes say so. Services change them: check again.
    inline constexpr Profile profiles[] = {
        { "streaming", "All streaming services", -14.0f, -1.0f, true,
          "One master for every service. Most are reported to play at about -14 LUFS." },
        { "spotify", "Spotify", -14.0f, -1.0f, true,
          "Spotify's own advice: -14 LUFS, peaks below -1 dBTP. It moves an album as a whole, so\n"
          "the differences between your tracks stay. Going louder than -14? It asks for -2 dBTP." },
        { "apple", "Apple Music", -16.0f, -1.0f, true,
          "Reported for Sound Check. We found no figure for stereo published by Apple." },
        { "youtube", "YouTube", -14.0f, -1.0f, true, "Reported, not an official figure." },
        { "amazon", "Amazon Music", -14.0f, -2.0f, true,
          "Reported, not an official figure. The lower ceiling is the careful choice: sources differ on it." },
        { "tidal", "Tidal", -14.0f, -1.0f, true, "Reported, not an official figure." },
        { "deezer", "Deezer", -15.0f, -1.0f, true, "Reported, not an official figure." },
        { "dynamic", "Dynamic album", -18.0f, -1.0f, false,
          "Not a service. Leaves more room for peaks, so very dynamic tracks can still reach the target." },
        { "ebu", "Broadcast (EBU R128)", -23.0f, -1.0f, false, "The European broadcast recommendation." },
    };
    inline constexpr int numProfiles = (int) std::size(profiles);

    /** The chosen profile while target and ceiling still are its own. With nothing chosen, the
        first one that fits. -1: set by hand. */
    inline int matchProfile(int chosen, float targetLufs, float ceilingDb)
    {
        const auto fits = [&](int i)
        {
            return std::abs(profiles[i].targetLufs - targetLufs) < 0.05f && std::abs(profiles[i].ceilingDb - ceilingDb) < 0.05f;
        };
        if (chosen >= 0 && chosen < numProfiles && fits(chosen))
            return chosen;
        for (int i = 0; i < numProfiles; ++i)
            if (fits(i))
                return i;
        return -1;
    }
}
