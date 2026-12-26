#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** The look of the whole plugin, after doc/design/design.md. Cyan is the sound, amber is what
    Loudnalyzer changes or wants changed, and red means too loud. Two buttons at the top stand out:
    green writes the result, red throws the measurement away. */
namespace ui
{
    const juce::Colour background { 0xff0b0e14 }, panel { 0xff12161f }, raised { 0xff1c2230 }, well { 0xff0b0e14 };
    const juce::Colour lineColour { 0xff232a38 }, text { 0xffe6eaf2 }, dim { 0xff8a94a8 }, faint { 0xff566075 };
    const juce::Colour cyan { 0xff5fd4e6 }, amber { 0xffffb454 }, red { 0xffe5484d }, green { 0xff46c07a };

    constexpr float corner = 8.0f;

    enum class Weight { regular, semiBold, bold };
    /** Inter, with the size in pixels per em. */
    juce::Font font(float size, Weight = Weight::regular);

    void drawCard(juce::Graphics&, juce::Rectangle<float>);
    /** Small capitals in the corner of a card. */
    void drawTitle(juce::Graphics&, const juce::String&, juce::Rectangle<float>);
    /** Darkens the window and draws a card with a title. Returns the space inside, under the title. */
    juce::Rectangle<int> drawDialog(juce::Graphics&, juce::Rectangle<int> window, juce::Rectangle<int> card, const juce::String& title);
    /** The corner brackets of the logo. */
    void drawBrackets(juce::Graphics&, juce::Rectangle<float>, juce::Colour);

    /** The logo with the name, or only the icon. Drawn from the designer's vectors. */
    void drawLogo(juce::Graphics&, juce::Rectangle<float>, bool withName, float opacity = 1.0f);

    /** One of the numbered steps at the top. */
    class StepButton : public juce::Button
    {
    public:
        StepButton(int step, const juce::String& name) : juce::Button(name), number(step) {}
        void paintButton(juce::Graphics&, bool over, bool down) override;

    private:
        int number;
    };

    class Look : public juce::LookAndFeel_V4
    {
    public:
        Look();

        void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
        juce::Font getTextButtonFont(juce::TextButton&, int height) override;
        void drawToggleButton(juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
        void drawLinearSlider(juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                              const juce::Slider::SliderStyle, juce::Slider&) override;
        juce::Label* createSliderTextBox(juce::Slider&) override;
        void drawComboBox(juce::Graphics&, int w, int h, bool down, int, int, int, int, juce::ComboBox&) override;
        juce::Font getComboBoxFont(juce::ComboBox&) override;
        void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
        juce::Font getPopupMenuFont() override;
        void drawTableHeaderBackground(juce::Graphics&, juce::TableHeaderComponent&) override;
        void drawTableHeaderColumn(juce::Graphics&, juce::TableHeaderComponent&, const juce::String& name, int id, int w, int h,
                                   bool over, bool down, int flags) override;
        void drawScrollbar(juce::Graphics&, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int thumbStart, int thumbSize,
                           bool over, bool down) override;
        int getDefaultScrollbarWidth() override { return 10; }
        void drawTextEditorOutline(juce::Graphics&, int w, int h, juce::TextEditor&) override;
        void fillTextEditorBackground(juce::Graphics&, int w, int h, juce::TextEditor&) override;

    private:
        // Keeps the fonts and the logo loaded while a window is open.
        struct Hold;
        std::shared_ptr<Hold> hold;
    };
}
