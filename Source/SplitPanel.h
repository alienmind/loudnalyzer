#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Core/Splitter.h"
#include "PluginProcessor.h"

/** Cuts a finished export into one file per song. */
class SplitPanel : public juce::Component,
                   private juce::Thread,
                   private juce::Timer
{
public:
    explicit SplitPanel(LoudnalyzerProcessor&);
    ~SplitPanel() override;

    void open();
    /** Opens the panel and starts, unless it is still busy. */
    void split(const juce::StringArray& paths);
    static bool canRead(const juce::StringArray& paths);

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void run() override;
    void timerCallback() override;
    void choose();
    void showResult();
    juce::Rectangle<int> getCard() const;

    LoudnalyzerProcessor& processor;
    juce::TextButton chooseButton { "Choose files..." }, folderButton { "Open folder" }, closeButton { "Close" };
    juce::TextEditor list;
    std::unique_ptr<juce::FileChooser> chooser;

    // Set before the thread starts, read after it ends.
    std::vector<juce::File> files;
    norm::KnownAlbum known;
    norm::Settings settings;
    norm::SplitResult result;

    bool busy = false;
    std::atomic<float> progress { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SplitPanel)
};
