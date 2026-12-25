#include "OwnAnalysisPanel.h"
#include "Theme.h"

using namespace ui;

namespace
{
    constexpr const char* intro =
        "1.  Copy or save the request. It holds the prompt, how to answer, and the measurements of the album as JSON.\n"
        "2.  Give it to the AI of your choice. If that one can listen, add the audio of your songs yourself.\n"
        "3.  Paste its answer below, or load it from a file. It shows up as if you had pressed Ask AI engineer.\n"
        "The plugin sends nothing. No names and no key are in the request.";
}

OwnAnalysisPanel::OwnAnalysisPanel(LoudnalyzerProcessor& p) : processor(p)
{
    copyButton.onClick = [this]
    {
        juce::SystemClipboard::copyTextToClipboard(processor.getOwnRequest());
        say("Copied. Paste it into the AI.", true);
    };
    saveButton.onClick = [this] { save(); };
    loadButton.onClick = [this] { load(); };
    useButton.onClick = [this] { use(); };
    closeButton.onClick = [this] { setVisible(false); };
    for (auto* b : { &copyButton, &saveButton, &loadButton, &useButton, &closeButton })
        addAndMakeVisible(b);
    answer.setMultiLine(true);
    answer.setReturnKeyStartsNewLine(true);
    answer.setFont(font(12.5f, Weight::regular));
    answer.onTextChange = [this] { useButton.setEnabled(answer.getText().containsNonWhitespaceChars()); };
    addAndMakeVisible(answer);
    status.setFont(font(13.0f, Weight::semiBold));
    addAndMakeVisible(status);
}

void OwnAnalysisPanel::open()
{
    answer.clear();
    useButton.setEnabled(false);
    say({}, true);
    const auto measured = ! processor.getView()->album.tracks.empty();
    copyButton.setEnabled(measured);
    saveButton.setEnabled(measured);
    if (! measured)
        say("Measure the album first: 1 Listen, and play it once.", false);
    setVisible(true);
    toFront(true);
}

void OwnAnalysisPanel::say(const juce::String& message, bool good)
{
    status.setColour(juce::Label::textColourId, good ? cyan : amber);
    status.setText(message, juce::dontSendNotification);
}

void OwnAnalysisPanel::save()
{
    chooser = std::make_unique<juce::FileChooser>("Save the request", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Loudnalyzer AI request.md"), "*.md;*.txt");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this](const juce::FileChooser& c)
                         {
                             const auto file = c.getResult();
                             if (file == juce::File())
                                 return;
                             const auto good = file.replaceWithText(processor.getOwnRequest(), false, false, "\n");
                             say(good ? "Saved " + file.getFileName() : "Could not write " + file.getFullPathName(), good);
                         });
}

void OwnAnalysisPanel::load()
{
    chooser = std::make_unique<juce::FileChooser>("Load the answer", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.json;*.txt;*.md");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this](const juce::FileChooser& c)
                         {
                             if (c.getResult() == juce::File())
                                 return;
                             if (c.getResult().getSize() > 1000000)
                             {
                                 say("This file is too large for an answer", false);
                                 return;
                             }
                             answer.setText(c.getResult().loadFileAsString());
                             use();
                         });
}

void OwnAnalysisPanel::use()
{
    if (const auto error = processor.useOwnAnswer(answer.getText()); error.isNotEmpty())
        say(error + ".", false);
    else
        setVisible(false);
}

juce::Rectangle<int> OwnAnalysisPanel::getCard() const
{
    return getLocalBounds().withSizeKeepingCentre(juce::jmin(760, getWidth() - 40), juce::jmin(560, getHeight() - 30));
}

void OwnAnalysisPanel::paint(juce::Graphics& g)
{
    drawDialog(g, getLocalBounds(), getCard(), "Run my own AI analysis");
    g.setColour(text);
    g.setFont(font(13.0f, Weight::regular));
    g.drawFittedText(intro, introArea, juce::Justification::centredLeft, 4);
    g.setColour(dim);
    g.drawText("The answer of the AI", answerArea, juce::Justification::centredLeft);
}

void OwnAnalysisPanel::resized()
{
    auto area = getCard().reduced(24, 18).withTrimmedTop(34);
    introArea = area.removeFromTop(78);
    area.removeFromTop(8);
    auto row = area.removeFromTop(30);
    copyButton.setBounds(row.removeFromLeft(130));
    row.removeFromLeft(6);
    saveButton.setBounds(row.removeFromLeft(140));
    area.removeFromTop(8);
    answerArea = area.removeFromTop(22);
    row = area.removeFromBottom(30);
    closeButton.setBounds(row.removeFromLeft(100));
    useButton.setBounds(row.removeFromRight(120));
    row.removeFromRight(6);
    loadButton.setBounds(row.removeFromRight(130));
    status.setBounds(area.removeFromBottom(30));
    answer.setBounds(area);
}
