#include "HelpPanel.h"
#include "HelpData.h"

namespace
{
    const juce::Colour background { 0xff0b0e14 }, card { 0xff141924 }, lineColour { 0xff262d3b };
    const juce::Colour text { 0xffe6eaf2 }, dim { 0xff8a94a8 }, cyan { 0xff5fd4e6 };

    juce::Font uiFont(float size, bool bold = false)
    {
        return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
    }

    struct Page { const char* title; const char* picture; const char* words; };
    constexpr Page pages[] = {
        { "Lay out the album", "setup_png",
          "Put the songs one after another on the timeline, on one track or several, with at least 1 second of silence between them. "
          "They can lie anywhere.\n\n"
          "Put Loudnalyzer last on the Main track, after any other effect. Set the Main fader to 0 dB: it comes after the plugin and "
          "would change the level again." },
        { "Listen", "listen_png",
          "Choose where you publish at the top right. Press 1 Listen and play the album from start to end.\n\n"
          "The sound is not changed. Each song gets a row in the table when it is heard. If a song has a long silence inside and "
          "shows up as two, right-click it and choose Join with next track." },
        { "Read the table", "table_png",
          "GAIN is what Loudnalyzer proposes for each song, one fixed amount from start to end. Correct it with Trim if you disagree.\n\n"
          "Click a row to read what to fix in the mix. Times count from the start of that song." },
        { "Correct the sound", "correct_png",
          "Press 2 Correct the sound and leave it on. The plugin now changes what passes through it: play a bit of each song to hear it. "
          "Your clips, faders and files stay as they are.\n\n"
          "If you move a song or change its mix, press Clear and listen again." },
        { "Export one song from Ableton Live", "export_png",
          "Select the song on the timeline, then File > Export Audio/Video (Ctrl+Shift+R, on a Mac Cmd+Shift+R).\n\n"
          "Rendered Track: Main.   Normalize: Off, or Live changes the level again.\n"
          "Export, and repeat for each song. The Result columns show the loudness that came out." },
        { "Export all songs in one go", "all_png",
          "This works when each song is on its own Live track. Select the whole album on the timeline and open Export Audio/Video.\n\n"
          "Rendered Track: All Individual Tracks.   Include Return and Main Effects: On, or the files skip Loudnalyzer.   Normalize: Off.\n"
          "Every file is as long as the selection, so cut the silence around each song afterwards. Keep 2 Correct the sound on. "
          "The Result columns can be wrong after this kind of export. Compare one file with a normal export first." },
        { "Other DAWs", nullptr,
          "The steps are the same everywhere: plugin last on the master, 1 Listen, 2 Correct the sound, then export the master with any "
          "normalize option off. How to export, in the manual of each DAW:" },
    };

    struct Link { const char* name; const char* url; };
    constexpr Link manuals[] = {
        { "Ableton Live: exporting audio and video", "https://www.ableton.com/en/live-manual/12/managing-files-and-sets/" },
        { "Bitwig Studio: exporting audio", "https://www.bitwig.com/userguide/latest/exporting_audio/" },
        { "Cubase: one file per cycle marker", "https://steinberg.help/cubase_pro_artist/v10/en/cubase_nuendo/topics/export_audio_mixdown/export_audio_mixdown_channel_selection_cycle_marker_selection_r.html" },
        { "FL Studio: save and export formats", "https://www.image-line.com/fl-studio-learning/fl-studio-online-manual/html/fformats_save_export.htm" },
        { "Logic Pro: export tracks as audio files", "https://support.apple.com/guide/logicpro/export-tracks-as-audio-files-lgcpb27f70f9/mac" },
        { "Pro Tools: bouncing a final mix", "https://www.avid.com/pro-tools/user-guide/bouncing-final-mix" },
        { "REAPER: user guide", "https://www.reaper.fm/userguide.php" },
    };
}

int HelpPanel::getNumPages() { return (int) std::size(pages); }

HelpPanel::HelpPanel()
{
    backButton.onClick = [this] { show(page - 1); };
    nextButton.onClick = [this] { show(page + 1); };
    closeButton.onClick = [this] { setVisible(false); };
    for (auto* b : { &backButton, &nextButton, &closeButton })
        addAndMakeVisible(b);
    for (const auto& m : manuals)
    {
        auto& link = links.emplace_back(std::make_unique<juce::HyperlinkButton>(m.name, juce::URL(m.url)));
        link->setFont(uiFont(15.0f), false, juce::Justification::centredLeft);
        link->setColour(juce::HyperlinkButton::textColourId, cyan);
        addChildComponent(*link);
    }
    setWantsKeyboardFocus(true);
}

void HelpPanel::open(int first)
{
    show(first);
    setVisible(true);
    toFront(true);
}

void HelpPanel::show(int newPage)
{
    page = juce::jlimit(0, getNumPages() - 1, newPage);
    picture = {};
    int size = 0;
    if (pages[page].picture != nullptr)
        if (const auto* data = HelpData::getNamedResource(pages[page].picture, size))
            picture = juce::ImageCache::getFromMemory(data, size);
    backButton.setEnabled(page > 0);
    nextButton.setEnabled(page < getNumPages() - 1);
    for (auto& link : links)
        link->setVisible(page == getNumPages() - 1);
    repaint();
}

juce::Rectangle<int> HelpPanel::getCard() const
{
    return getLocalBounds().withSizeKeepingCentre(juce::jmin(960, getWidth() - 40), juce::jmin(700, getHeight() - 30));
}

void HelpPanel::paint(juce::Graphics& g)
{
    g.fillAll(background.withAlpha(0.92f));
    auto area = getCard();
    g.setColour(card);
    g.fillRoundedRectangle(area.toFloat(), 6.0f);
    g.setColour(lineColour);
    g.drawRoundedRectangle(area.toFloat(), 6.0f, 1.0f);

    area = area.reduced(20, 14).withTrimmedBottom(40);
    auto header = area.removeFromTop(30);
    g.setColour(dim);
    g.setFont(uiFont(13.0f));
    g.drawText(juce::String(page + 1) + " of " + juce::String(getNumPages()), header, juce::Justification::centredRight);
    g.setColour(text);
    g.setFont(uiFont(20.0f, true));
    g.drawText(pages[page].title, header, juce::Justification::centredLeft);
    area.removeFromTop(8);

    if (picture.isValid())
    {
        const auto box = area.removeFromTop(area.getHeight() - 130).toFloat();
        const auto scale = juce::jmin(box.getWidth() / (float) picture.getWidth(), box.getHeight() / (float) picture.getHeight(), 1.0f);
        const auto place = box.withSizeKeepingCentre((float) picture.getWidth() * scale, (float) picture.getHeight() * scale);
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(picture, place);
        g.setColour(lineColour.brighter(0.3f));
        g.drawRect(place, 1.0f);
        area.removeFromTop(10);
    }
    juce::AttributedString words;
    words.append(pages[page].words, uiFont(15.0f), text);
    words.setJustification(juce::Justification::topLeft);
    words.draw(g, area.toFloat());
}

void HelpPanel::resized()
{
    auto area = getCard().reduced(20, 14);
    auto buttons = area.removeFromBottom(30);
    closeButton.setBounds(buttons.removeFromLeft(100));
    nextButton.setBounds(buttons.removeFromRight(100));
    buttons.removeFromRight(6);
    backButton.setBounds(buttons.removeFromRight(100));

    area.removeFromTop(110);
    for (auto& link : links)
        link->setBounds(area.removeFromTop(30).removeFromLeft(420));
}

bool HelpPanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
        setVisible(false);
    else if (key == juce::KeyPress::rightKey)
        show(page + 1);
    else if (key == juce::KeyPress::leftKey)
        show(page - 1);
    else
        return false;
    return true;
}

void HelpPanel::mouseDown(const juce::MouseEvent& e)
{
    if (! getCard().contains(e.getPosition()))
        setVisible(false);
}
