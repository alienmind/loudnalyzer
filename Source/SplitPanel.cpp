#include "SplitPanel.h"
#include "Theme.h"
#include <algorithm>

using namespace ui;

namespace
{
    juce::Font uiFont(float size, bool bold = false) { return font(size, bold ? Weight::semiBold : Weight::regular); }

    constexpr const char* intro =
        "Then drop it here to get one numbered WAV per song, without the silence around it.\n"
        "Or drop all files of an All Individual Tracks export: each keeps only its song.\n"
        "The sound is copied as it is, into a new folder next to the export. Your files are not changed.";
}

SplitPanel::SplitPanel(LoudnalyzerProcessor& p) : juce::Thread("Loudnalyzer split"), processor(p)
{
    chooseButton.onClick = [this] { choose(); };
    folderButton.onClick = [this] { result.folder.revealToUser(); };
    closeButton.onClick = [this]
    {
        signalThreadShouldExit();
        setVisible(false);
    };
    for (auto* b : { &chooseButton, &folderButton, &closeButton })
        addAndMakeVisible(b);
    folderButton.setVisible(false);
    list.setMultiLine(true);
    list.setReadOnly(true);
    list.setCaretVisible(false);
    list.setFont(uiFont(13.0f));
    addAndMakeVisible(list);
}

SplitPanel::~SplitPanel()
{
    stopTimer();
    stopThread(10000);
}

void SplitPanel::open()
{
    setVisible(true);
    toFront(true);
}

bool SplitPanel::canRead(const juce::StringArray& paths)
{
    return ! paths.isEmpty() && std::all_of(paths.begin(), paths.end(), [](const juce::String& p)
                                            { return juce::File(p).hasFileExtension("wav;aif;aiff;flac"); });
}

void SplitPanel::choose()
{
    chooser = std::make_unique<juce::FileChooser>("Exported album, or one file per song", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::canSelectMultipleItems,
                         [this](const juce::FileChooser& c)
                         {
                             juce::StringArray paths;
                             for (const auto& f : c.getResults())
                                 paths.add(f.getFullPathName());
                             if (! paths.isEmpty())
                                 split(paths);
                         });
}

void SplitPanel::split(const juce::StringArray& paths)
{
    open();
    if (busy || isThreadRunning())
        return;
    files.clear();
    for (const auto& p : paths)
        files.emplace_back(p);
    const auto view = processor.getView();
    known = {};
    for (const auto& t : view->album.tracks)
        known.tracks.push_back(t.stats);
    known.loudness = view->loudness;
    settings = processor.readSettings();
    result = {};
    progress = 0.0f;
    busy = true;
    chooseButton.setEnabled(false);
    folderButton.setVisible(false);
    closeButton.setButtonText("Stop");
    list.clear();
    startThread();
    startTimerHz(15);
    repaint();
}

void SplitPanel::run()
{
    result = norm::splitExport(files, known, settings, [this](float x)
    {
        progress = x;
        return ! threadShouldExit();
    });
}

void SplitPanel::timerCallback()
{
    repaint();
    if (isThreadRunning())
        return;
    stopTimer();
    busy = false;
    chooseButton.setEnabled(true);
    closeButton.setButtonText("Close");
    showResult();
}

void SplitPanel::showResult()
{
    juce::String s;
    if (result.error.isNotEmpty())
    {
        s = result.error + ".";
    }
    else
    {
        for (const auto& song : result.songs)
        {
            s << song.file.getFileName() << "\n      " << norm::formatTime(song.end - song.start) << "   " << juce::String(song.lufs, 1) << " LUFS   "
              << juce::String(song.truePeakDb, 1) << " dBTP";
            if (! song.whole)
                s << "   Not complete: the export starts or stops inside this song.";
            s << "\n";
        }
        if (files.size() == 1)
            s << (result.followsTable ? "\nCut and numbered as in the table."
                                      : "\nThis file does not match the table, so it was cut at its own silences. Check the songs.");
        else
            s << "\nNumbered by their place on the timeline. Check the order.";
        s << "\n" << result.folder.getFullPathName();
    }
    list.setText(s, false);
    folderButton.setVisible(result.error.isEmpty());
}

juce::Rectangle<int> SplitPanel::getCard() const
{
    return getLocalBounds().withSizeKeepingCentre(juce::jmin(760, getWidth() - 40), juce::jmin(520, getHeight() - 30));
}

void SplitPanel::paint(juce::Graphics& g)
{
    auto area = drawDialog(g, getLocalBounds(), getCard(), "Split into songs");
    const auto correcting = processor.parameters.getRawParameterValue(LoudnalyzerProcessor::modeId)->load() >= 0.5f;
    g.setColour(correcting ? cyan : amber);
    g.setFont(uiFont(13.0f, true));
    g.drawText(correcting ? "First export the album from your DAW, with 2 Correct the sound on."
                          : "2 Correct the sound is off: an export made now has the original sound.",
               area.removeFromTop(24), juce::Justification::centredLeft);
    g.setColour(text);
    g.setFont(uiFont(13.0f));
    g.drawFittedText(intro, area.removeFromTop(60), juce::Justification::centredLeft, 4);
    if (busy)
    {
        const auto bar = area.removeFromTop(14).withTrimmedTop(8).toFloat();
        g.setColour(lineColour);
        g.fillRoundedRectangle(bar, 3.0f);
        g.setColour(cyan);
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * progress), 3.0f);
    }
}

void SplitPanel::resized()
{
    auto area = getCard().reduced(24, 18);
    auto buttons = area.removeFromBottom(30);
    closeButton.setBounds(buttons.removeFromLeft(100));
    chooseButton.setBounds(buttons.removeFromRight(130));
    buttons.removeFromRight(6);
    folderButton.setBounds(buttons.removeFromRight(120));
    area.removeFromTop(130);
    area.removeFromBottom(12);
    list.setBounds(area);
}
