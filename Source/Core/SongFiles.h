#pragma once

#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>

namespace norm
{
    /** A picture to embed, as it is in its file unless it had to be converted. */
    struct Artwork
    {
        juce::MemoryBlock data;
        juce::String mime;
        int width = 0, height = 0;
    };

    /** From a picture, or from the front cover inside a WAV, AIFF or FLAC. JPEG and PNG stay as they are. GIF and very large
        ones are converted. Empty when there is no picture. */
    Artwork loadArtwork(const juce::File&);

    /** What to write besides the sound, and how to call the files. A WAV is always written. */
    struct FileOptions
    {
        static constexpr const char* defaultPattern = "%n - %t";
        juce::String pattern { defaultPattern };
        bool mp3 = false, flac = false, aiff = false;
        juce::String artist, album, year;
        juce::StringArray titles;       // by track number, the first is track 1. May be short or have empty ones
        Artwork artwork;
    };

    struct SongInfo
    {
        int number = 1, total = 1;
        juce::String title, source;     // source: name of the file it was cut from, without its ending
    };

    /** The name of a file without folder and ending, legal on every system.
        %n number, %N number of tracks, %t title, %a artist, %b album, %Y year, %f source, %% a percent sign.
        What is not known goes, together with the separator next to it. */
    juce::String makeFileName(const FileOptions&, const SongInfo&);

    /** Tags the WAV and writes the other formats next to it, from its sound. Returns an error, or nothing.
        progress gets 0 to 1 and returns false to stop: then "Stopped". */
    juce::String finishSong(const juce::File& wav, const FileOptions&, const SongInfo&, const std::function<bool(float)>& progress);
}
