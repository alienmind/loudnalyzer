#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Advanced.h"

/** Everything in advancedParameters, as sliders. */
class AdvancedPanel : public juce::Component
{
public:
    explicit AdvancedPanel(juce::AudioProcessorValueTreeState&);

    void open();
    /** Only the settings on this panel. */
    void reset();

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;

private:
    juce::Rectangle<int> getCard() const;

    juce::AudioProcessorValueTreeState& parameters;
    struct Row
    {
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };
    std::array<Row, std::size(advancedParameters)> rows;
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> headings;
    juce::TextButton resetButton { "Reset to defaults" }, closeButton { "Close" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AdvancedPanel)
};
