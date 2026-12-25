#include "Theme.h"
#include "LookData.h"

namespace ui
{
    namespace
    {
        struct Assets
        {
            Assets()
            {
                const auto load = [](const char* name)
                {
                    int size = 0;
                    const auto* data = LookData::getNamedResource(name, size);
                    return juce::Typeface::createSystemTypefaceFor(data, (size_t) size);
                };
                faces = { load("InterRegular_ttf"), load("InterSemiBold_ttf"), load("InterBold_ttf") };
                const auto loadSvg = [](const char* name)
                {
                    int size = 0;
                    const auto* data = LookData::getNamedResource(name, size);
                    const auto xml = juce::parseXML(juce::String::fromUTF8(data, size));
                    return xml != nullptr ? juce::Drawable::createFromSVG(*xml) : nullptr;
                };
                lockup = loadSvg("loudnalyzerlockup_svg");
                icon = loadSvg("loudnalyzericon_svg");
            }
            std::array<juce::Typeface::Ptr, 3> faces;
            std::unique_ptr<juce::Drawable> lockup, icon;
        };
    }

    // Shared, not static: it must be gone before JUCE is when a host unloads the plugin.
    struct Look::Hold { juce::SharedResourcePointer<Assets> assets; };

    juce::Font font(float size, Weight weight)
    {
        const juce::SharedResourcePointer<Assets> assets;
        const auto& face = assets->faces[(size_t) weight];
       #if JUCE_MAJOR_VERSION >= 8
        return juce::Font(juce::FontOptions(face).withPointHeight(size));
       #else
        return juce::Font(face).withPointHeight(size);
       #endif
    }

    void drawLogo(juce::Graphics& g, juce::Rectangle<float> area, bool withName, float opacity)
    {
        const juce::SharedResourcePointer<Assets> assets;
        if (const auto* d = (withName ? assets->lockup : assets->icon).get())
            d->drawWithin(g, area, withName ? juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yMid : juce::RectanglePlacement::centred, opacity);
    }

    void drawCard(juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setColour(panel);
        g.fillRoundedRectangle(r, corner);
        g.setColour(lineColour);
        g.drawRoundedRectangle(r.reduced(0.5f), corner, 1.0f);
    }

    void drawTitle(juce::Graphics& g, const juce::String& title, juce::Rectangle<float> r)
    {
        g.setColour(dim);
        g.setFont(font(10.5f, Weight::semiBold).withExtraKerningFactor(0.08f));
        g.drawText(title.toUpperCase(), r, juce::Justification::centredLeft);
    }

    juce::Rectangle<int> drawDialog(juce::Graphics& g, juce::Rectangle<int> window, juce::Rectangle<int> card, const juce::String& title)
    {
        g.setColour(background.withAlpha(0.88f));
        g.fillRect(window);
        const juce::DropShadow shadow(juce::Colours::black.withAlpha(0.6f), 30, { 0, 8 });
        shadow.drawForRectangle(g, card);
        drawCard(g, card.toFloat());
        auto area = card.reduced(24, 18);
        g.setColour(text);
        g.setFont(font(19.0f, Weight::bold));
        g.drawText(title, area.removeFromTop(28), juce::Justification::centredLeft);
        return area;
    }

    void drawBrackets(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        const auto length = juce::jmin(12.0f, r.getWidth() * 0.3f, r.getHeight() * 0.3f), round = length * 0.4f;
        juce::Path p;
        for (const auto right : { false, true })
            for (const auto bottom : { false, true })
            {
                const auto x = right ? r.getRight() : r.getX(), y = bottom ? r.getBottom() : r.getY();
                const auto dx = right ? -1.0f : 1.0f, dy = bottom ? -1.0f : 1.0f;
                p.startNewSubPath(x, y + dy * length);
                p.lineTo(x, y + dy * round);
                p.quadraticTo(x, y, x + dx * round, y);
                p.lineTo(x + dx * length, y);
            }
        g.setColour(colour);
        g.strokePath(p, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void StepButton::paintButton(juce::Graphics& g, bool over, bool down)
    {
        auto r = getLocalBounds().toFloat().reduced(3.0f);
        const auto on = getToggleState();
        if (on || over)
        {
            g.setColour(on ? cyan : raised.brighter(down ? 0.12f : 0.05f));
            g.fillRoundedRectangle(r, corner - 2.0f);
        }
        const auto textFont = font(13.5f, Weight::semiBold);
       #if JUCE_MAJOR_VERSION >= 8
        const auto width = juce::GlyphArrangement::getStringWidth(textFont, getName());
       #else
        const auto width = textFont.getStringWidthFloat(getName());
       #endif
        r = r.withSizeKeepingCentre(juce::jmin(r.getWidth() - 12.0f, width + 28.0f), r.getHeight());
        const auto circle = r.removeFromLeft(20.0f).withSizeKeepingCentre(20.0f, 20.0f);
        g.setColour(on ? background : dim.withAlpha(0.25f));
        g.fillEllipse(circle);
        g.setColour(on ? cyan : ui::text);
        g.setFont(font(11.5f, Weight::bold));
        g.drawText(juce::String(number), circle, juce::Justification::centred, false);
        g.setColour(on ? background : ui::text);
        g.setFont(textFont);
        g.drawText(getName(), r.withTrimmedLeft(8.0f), juce::Justification::centredLeft);
    }

    //==============================================================================
    Look::Look() : hold(std::make_shared<Hold>())
    {
        setDefaultSansSerifTypeface(hold->assets->faces[0]);
        const auto clear = juce::Colours::transparentBlack;
        for (const auto& [id, colour] : std::initializer_list<std::pair<int, juce::Colour>> {
                 { juce::ResizableWindow::backgroundColourId, background },
                 { juce::TextButton::buttonColourId, raised }, { juce::TextButton::buttonOnColourId, cyan },
                 { juce::TextButton::textColourOnId, background }, { juce::TextButton::textColourOffId, text },
                 { juce::ComboBox::backgroundColourId, well }, { juce::ComboBox::outlineColourId, lineColour }, { juce::ComboBox::textColourId, text },
                 { juce::PopupMenu::backgroundColourId, raised }, { juce::PopupMenu::textColourId, text }, { juce::PopupMenu::headerTextColourId, dim },
                 { juce::PopupMenu::highlightedBackgroundColourId, cyan.withAlpha(0.18f) }, { juce::PopupMenu::highlightedTextColourId, text },
                 { juce::Slider::textBoxTextColourId, text }, { juce::Slider::textBoxOutlineColourId, clear },
                 { juce::Slider::textBoxBackgroundColourId, well }, { juce::Slider::trackColourId, cyan },
                 { juce::Slider::textBoxHighlightColourId, cyan.withAlpha(0.35f) },
                 { juce::ToggleButton::textColourId, text }, { juce::Label::textColourId, text },
                 { juce::ListBox::backgroundColourId, clear }, { juce::TableHeaderComponent::textColourId, dim },
                 { juce::TextEditor::backgroundColourId, well }, { juce::TextEditor::outlineColourId, lineColour },
                 { juce::TextEditor::focusedOutlineColourId, cyan }, { juce::TextEditor::textColourId, text },
                 { juce::TextEditor::highlightColourId, cyan.withAlpha(0.35f) }, { juce::TextEditor::highlightedTextColourId, text },
                 { juce::CaretComponent::caretColourId, cyan }, { juce::ScrollBar::thumbColourId, faint },
                 { juce::TooltipWindow::backgroundColourId, raised }, { juce::TooltipWindow::outlineColourId, faint },
                 { juce::TooltipWindow::textColourId, text } })
            setColour(id, colour);
    }

    void Look::drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour& colour, bool over, bool down)
    {
        const auto r = b.getLocalBounds().toFloat().reduced(0.5f);
        const auto fill = b.isEnabled() ? colour.brighter(down ? 0.2f : over ? 0.1f : 0.0f) : colour.withMultipliedAlpha(0.5f);
        g.setColour(fill);
        g.fillRoundedRectangle(r, 6.0f);
        if (! b.getToggleState())
        {
            g.setColour(over ? faint : lineColour.brighter(0.15f));
            g.drawRoundedRectangle(r, 6.0f, 1.0f);
        }
    }

    juce::Font Look::getTextButtonFont(juce::TextButton&, int) { return font(12.5f, Weight::semiBold); }

    void Look::drawToggleButton(juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
    {
        auto r = b.getLocalBounds().toFloat();
        const auto track = r.removeFromLeft(28.0f).withSizeKeepingCentre(28.0f, 16.0f);
        const auto on = b.getToggleState();
        g.setColour(on ? cyan : raised.brighter(over ? 0.2f : 0.08f));
        g.fillRoundedRectangle(track, 8.0f);
        g.setColour(on ? background : dim);
        g.fillEllipse(juce::Rectangle<float>(12.0f, 12.0f).withCentre({ on ? track.getRight() - 8.0f : track.getX() + 8.0f, track.getCentreY() }));
        g.setColour(on || over ? text : dim);
        g.setFont(font(12.5f));
        g.drawText(b.getButtonText(), r.withTrimmedLeft(7.0f), juce::Justification::centredLeft);
    }

    void Look::drawLinearSlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                                const juce::Slider::SliderStyle style, juce::Slider& s)
    {
        if (! s.isBar())
        {
            LookAndFeel_V4::drawLinearSlider(g, x, y, w, h, pos, minPos, maxPos, style, s);
            return;
        }
        const auto over = s.isMouseOverOrDragging(true);
        const auto r = juce::Rectangle<int>(x, y, w, h).toFloat().reduced(0.5f);
        g.setColour(well);
        g.fillRoundedRectangle(r, 5.0f);
        g.setColour(over ? faint : lineColour);
        g.drawRoundedRectangle(r, 5.0f, 1.0f);

        // A thin line shows where the value lies in its range. One that goes both ways starts in the middle.
        const auto rail = r.reduced(6.0f, 0.0f).withTop(r.getBottom() - 4.0f).withHeight(2.0f);
        const auto xOf = [&](double v) { return rail.getX() + (float) s.valueToProportionOfLength(v) * rail.getWidth(); };
        const auto from = s.getMinimum() < 0.0 && s.getMaximum() > 0.0 ? xOf(0.0) : rail.getX(), to = xOf(s.getValue());
        g.setColour(lineColour);
        g.fillRoundedRectangle(rail, 1.0f);
        g.setColour(s.findColour(juce::Slider::trackColourId).withAlpha(over ? 1.0f : 0.8f));
        g.fillRoundedRectangle(rail.withLeft(juce::jmin(from, to)).withRight(juce::jmax(from, to)), 1.0f);
    }

    juce::Label* Look::createSliderTextBox(juce::Slider& s)
    {
        auto* l = LookAndFeel_V4::createSliderTextBox(s);
        l->setFont(font(13.0f, Weight::semiBold));
        l->setBorderSize({ 0, 4, 2, 4 });
        return l;
    }

    void Look::drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
    {
        const auto r = juce::Rectangle<int>(w, h).toFloat().reduced(0.5f);
        g.setColour(box.findColour(juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle(r, 6.0f);
        g.setColour(box.isMouseOver(true) ? faint : lineColour.brighter(0.15f));
        g.drawRoundedRectangle(r, 6.0f, 1.0f);
        juce::Path arrow;
        const auto cx = r.getRight() - 15.0f, cy = r.getCentreY();
        arrow.startNewSubPath(cx - 4.0f, cy - 2.0f);
        arrow.lineTo(cx, cy + 2.0f);
        arrow.lineTo(cx + 4.0f, cy - 2.0f);
        g.setColour(dim);
        g.strokePath(arrow, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Font Look::getComboBoxFont(juce::ComboBox&) { return font(12.5f, Weight::semiBold); }
    juce::Font Look::getPopupMenuFont() { return font(13.0f); }
    void Look::positionComboBoxText(juce::ComboBox& box, juce::Label& l)
    {
        l.setBounds(6, 1, box.getWidth() - 32, box.getHeight() - 2);
        l.setFont(getComboBoxFont(box));
        l.setMinimumHorizontalScale(1.0f);
    }

    void Look::drawTableHeaderBackground(juce::Graphics& g, juce::TableHeaderComponent& h)
    {
        g.setColour(lineColour);
        g.fillRect(h.getLocalBounds().removeFromBottom(1));
    }

    void Look::drawTableHeaderColumn(juce::Graphics& g, juce::TableHeaderComponent&, const juce::String& name, int, int w, int h, bool, bool, int)
    {
        g.setColour(dim);
        g.setFont(font(11.0f, Weight::semiBold));
        g.drawText(name, 6, 0, w - 8, h, juce::Justification::centredLeft);
    }

    void Look::drawScrollbar(juce::Graphics& g, juce::ScrollBar&, int x, int y, int w, int h, bool vertical, int start, int size, bool over, bool down)
    {
        const auto thumb = vertical ? juce::Rectangle<int>(x, start, w, size) : juce::Rectangle<int>(start, y, size, h);
        g.setColour(faint.withAlpha(over || down ? 0.9f : 0.5f));
        g.fillRoundedRectangle(thumb.toFloat().reduced(3.0f), 2.0f);
    }

    void Look::fillTextEditorBackground(juce::Graphics& g, int w, int h, juce::TextEditor& e)
    {
        g.setColour(e.findColour(juce::TextEditor::backgroundColourId));
        g.fillRoundedRectangle(0.0f, 0.0f, (float) w, (float) h, 6.0f);
    }

    void Look::drawTextEditorOutline(juce::Graphics& g, int w, int h, juce::TextEditor& e)
    {
        g.setColour(e.findColour(e.hasKeyboardFocus(true) && ! e.isReadOnly() ? juce::TextEditor::focusedOutlineColourId : juce::TextEditor::outlineColourId));
        g.drawRoundedRectangle(juce::Rectangle<int>(w, h).toFloat().reduced(0.5f), 6.0f, 1.0f);
    }
}
