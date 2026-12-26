#pragma once

#include <juce_core/juce_core.h>

namespace norm
{
    /** What a WAV, AIFF or FLAC file says about its song. Empty when it does not say. */
    struct SongTags
    {
        juce::String title, artist, album, year;
        int number = 0;
        bool hasPicture = false;
    };

    /** Reads the ID3 chunk of a WAV or AIFF, or the comments of a FLAC: JUCE reads none of them. With picture, also the front
        cover, or the first picture when none is called that. A damaged file gives what could be read. */
    SongTags readSongTags(const juce::File&, juce::MemoryBlock* picture = nullptr);
    SongTags readSongTags(juce::InputStream&, juce::MemoryBlock* picture = nullptr);
}
