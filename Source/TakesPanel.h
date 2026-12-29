#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

/** The kept measurements, and up to three of them side by side. */
class TakesPanel : public juce::Component
{
public:
    explicit TakesPanel(LoudnalyzerProcessor&);
    ~TakesPanel() override;
    void open(int track);
    /** The current measurement may have changed. */
    void refresh();
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;

    /** Keeps the current measurement. An empty text when it did, otherwise why not. */
    juce::String keep();
    /** Takes in the order of the list, then the current measurement. False when three are chosen already. */
    bool choose(size_t index, bool on);
    const norm::Comparison& getComparison() const { return comparison; }

private:
    struct Row;
    void rebuild();
    void compare();
    void say(const juce::String&, bool good);
    void remove(size_t index);
    void rename(size_t index, const juce::String&);
    const norm::Take* takeAt(size_t index) const;
    juce::Rectangle<int> getCard() const;

    LoudnalyzerProcessor& processor;
    std::shared_ptr<const AlbumView> view;
    norm::Settings settings;
    std::vector<norm::Take> takes;
    norm::Take now;                      // without tracks: nothing measured, or kept already
    std::vector<juce::int64> chosen;     // by time, 0 is the current measurement
    std::vector<const norm::Take*> shown;
    norm::Comparison comparison;

    juce::Component list;
    juce::Viewport viewport;
    std::vector<std::unique_ptr<Row>> rows;
    juce::ComboBox trackBox;
    juce::Label status;
    juce::TextButton keepButton { "Keep this take" }, closeButton { "Close" };
    juce::Rectangle<int> tableArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TakesPanel)
};
