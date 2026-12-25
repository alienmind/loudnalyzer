#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Core/Splitter.h"
#include "PluginProcessor.h"

/** One file per song: from the recorded sound, corrected, or cut out of an export that is dropped on the window. */
class SplitPanel : public juce::Component,
                   private juce::Thread,
                   private juce::Timer
{
public:
    explicit SplitPanel(LoudnalyzerProcessor&);
    ~SplitPanel() override;

    void open();
    /** Opens the panel for these files, unless it is still busy. */
    void split(const juce::StringArray& paths);
    void start();
    /** The same for the recorded sound, into a new folder inside this one. */
    void exportTo(const juce::File& parent);
    static bool canRead(const juce::StringArray& paths);

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void run() override;
    void timerCallback() override;
    void choose();
    void chooseArtwork();
    void showResult();
    void showSetup();
    void loadChoices();
    void updateNames();
    void updateArtwork();
    norm::FileOptions readOptions() const;
    juce::Rectangle<int> getCard() const;

    LoudnalyzerProcessor& processor;
    juce::TextButton chooseButton { "Choose folder..." }, folderButton { "Open folder" }, closeButton { "Close" };
    juce::TextButton againButton { "Back to names" }, artworkButton { "Artwork..." }, noArtworkButton { "Remove" };
    juce::TextEditor list, titles, artist, album, year, pattern;
    juce::ComboBox patternBox;
    juce::ToggleButton mp3Toggle { "MP3 320 kbps" }, flacToggle { "FLAC" }, aiffToggle { "AIFF" };
    juce::String example, artworkPath;
    juce::Image artworkImage;
    norm::Artwork artwork;
    juce::Rectangle<int> labelArea, exampleArea, legendArea, formatArea, artworkArea, titlesArea;
    std::unique_ptr<juce::FileChooser> chooser;

    // Set before the thread starts, read after it ends.
    std::vector<juce::File> files;      // empty: from the recorded sound
    juce::File parent;
    std::shared_ptr<const AlbumView> view;
    norm::KnownAlbum known;
    norm::Settings settings;
    norm::FileOptions options;
    norm::SplitResult result;

    bool busy = false;
    std::atomic<float> progress { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SplitPanel)
};
