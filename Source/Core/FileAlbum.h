#pragma once

#include <functional>
#include <vector>
#include <juce_audio_formats/juce_audio_formats.h>

namespace norm
{
    /** One song of an album that comes from files: a whole file, or a part of one. */
    struct FileSong
    {
        juce::File file;
        juce::int64 from = 0, to = 0;   // samples of the file
        double rate = 0.0;              // of the file
        juce::String title;
        double start = 0.0, end = 0.0;  // seconds on our timeline
    };

    /** An album as its files describe it. Only their headers were read. */
    struct FileAlbum
    {
        juce::String error;             // empty when it can be loaded
        std::vector<FileSong> songs;    // in the order of the album
        bool exact = true;              // false: one file that does not say where its songs start, so silence has to tell
        double rate = 0.0;              // of all songs together. The others are resampled to it
        juce::String artist, album, year;
        juce::File artwork;             // the first file with a picture in it
    };

    bool isAudioFile(const juce::File&);

    /** Several files: a song each. One file: an album, with songs where its markers or the .cue sheet next to it say.
        Order and names come from the tags, the file names and the folder. */
    FileAlbum readFileAlbum(const std::vector<juce::File>&);

    /** Reads the sound of one song in stereo at the rate of the album. Stops when use returns false.
        Returns an error, or nothing. Takes seconds: never on the message or the audio thread. */
    juce::String readFileSong(const FileSong&, double rate, const std::function<bool(const float* const*, int)>& use);

    /** What file names say, without their endings. A number counts only when every name has one. */
    struct SongName { int number = 0; juce::String title, artist, album, year; };
    std::vector<SongName> readSongNames(const juce::StringArray&);

    /** The songs in a .cue sheet about one file. Empty when it is about several, or none. */
    struct CueSheet
    {
        struct Track { double start = 0.0; juce::String title; };
        std::vector<Track> tracks;
        juce::String artist, album, year;
    };
    CueSheet readCueSheet(const juce::String& text);
}
