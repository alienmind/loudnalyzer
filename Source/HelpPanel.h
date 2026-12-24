#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

/** Step by step: from the album on the timeline to exported files. Pictures come from doc/help. */
class HelpPanel : public juce::Component
{
public:
    HelpPanel();
    void open(int page = 0);
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void mouseDown(const juce::MouseEvent&) override;

    static int getNumPages();

private:
    void show(int page);
    juce::Rectangle<int> getCard() const;

    int page = 0;
    juce::Image picture;
    juce::TextButton backButton { "Back" }, nextButton { "Next" }, closeButton { "Close" };
    std::vector<std::unique_ptr<juce::HyperlinkButton>> links;   // shown on the last page
};
