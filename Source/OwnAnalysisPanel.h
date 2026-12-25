#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

/** The AI analysis by hand: the request as a text for any AI, and its answer back in. The plugin sends nothing. */
class OwnAnalysisPanel : public juce::Component
{
public:
    explicit OwnAnalysisPanel(LoudnalyzerProcessor&);
    void open();
    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void save();
    void load();
    void use();
    void say(const juce::String&, bool good);
    juce::Rectangle<int> getCard() const;

    LoudnalyzerProcessor& processor;
    juce::TextButton copyButton { "Copy request" }, saveButton { "Save request..." }, loadButton { "Load answer..." }, useButton { "Use answer" }, closeButton { "Close" };
    juce::TextEditor answer;
    juce::Label status;
    juce::Rectangle<int> introArea, answerArea;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OwnAnalysisPanel)
};
