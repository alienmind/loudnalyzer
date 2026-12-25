#include "AdvancedPanel.h"
#include "Theme.h"

using namespace ui;

namespace
{
    juce::Font uiFont(float size, bool bold = false) { return font(size, bold ? Weight::semiBold : Weight::regular); }
}

AdvancedPanel::AdvancedPanel(juce::AudioProcessorValueTreeState& p) : parameters(p)
{
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& a = advancedParameters[i];
        auto& r = rows[i];
        r.label.setText(a.name, juce::dontSendNotification);
        r.label.setFont(uiFont(13.0f));
        r.label.setColour(juce::Label::textColourId, text);
        r.label.setBorderSize({});
        r.label.setTooltip(a.tip);
        r.slider.setSliderStyle(juce::Slider::LinearBar);
        r.slider.setTooltip(juce::String(a.tip) + "\nDouble-click for the default.");
        r.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(parameters, a.id, r.slider);
        r.slider.setTextValueSuffix(juce::String(" ") + a.unit);
        r.slider.setDoubleClickReturnValue(true, norm::Settings().*a.value);
        addAndMakeVisible(r.label);
        addAndMakeVisible(r.slider);
    }
    resetButton.onClick = [this] { reset(); };
    closeButton.onClick = [this] { setVisible(false); };
    addAndMakeVisible(resetButton);
    addAndMakeVisible(closeButton);
}

void AdvancedPanel::open()
{
    setVisible(true);
    toFront(true);
}

void AdvancedPanel::reset()
{
    for (const auto& a : advancedParameters)
    {
        auto* p = parameters.getParameter(a.id);
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->getDefaultValue());
        p->endChangeGesture();
    }
}

juce::Rectangle<int> AdvancedPanel::getCard() const { return getLocalBounds().withSizeKeepingCentre(880, 620); }

void AdvancedPanel::paint(juce::Graphics& g)
{
    auto area = drawDialog(g, getLocalBounds(), getCard(), "Advanced");
    g.setColour(dim);
    g.setFont(uiFont(13.0f));
    g.drawText("The gains follow every change. Whatever is set here, Max compression and Ceiling still hold.",
               area.removeFromTop(22), juce::Justification::centredLeft);
    for (const auto& [name, place] : headings)
        drawTitle(g, name, place.toFloat());
}

void AdvancedPanel::resized()
{
    auto area = getCard().reduced(24, 18);
    auto buttons = area.removeFromBottom(30);
    closeButton.setBounds(buttons.removeFromLeft(100));
    resetButton.setBounds(buttons.removeFromRight(150));
    area.removeFromTop(66);

    // Multiband and Glue on the left, the others on the right.
    headings.clear();
    auto left = area.removeFromLeft((area.getWidth() - 30) / 2);
    area.removeFromLeft(30);
    juce::String group;
    std::array<bool, 2> used {};
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const juce::String name = advancedParameters[i].group;
        const auto isLeft = name == "Multiband" || name == "Glue";
        auto& column = isLeft ? left : area;
        if (name != group)
        {
            if (used[isLeft])
                column.removeFromTop(6);
            used[isLeft] = true;
            headings.push_back({ name, column.removeFromTop(24) });
            group = name;
        }
        auto line = column.removeFromTop(28).withTrimmedBottom(4);
        rows[i].label.setBounds(line.removeFromLeft(170));
        rows[i].slider.setBounds(line);
    }
}

void AdvancedPanel::mouseDown(const juce::MouseEvent& e)
{
    if (! getCard().contains(e.getPosition()))
        setVisible(false);
}
