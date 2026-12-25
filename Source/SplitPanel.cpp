#include "SplitPanel.h"
#include "Theme.h"
#include <algorithm>

using namespace ui;

namespace
{
    juce::Font uiFont(float size, bool bold = false) { return font(size, bold ? Weight::semiBold : Weight::regular); }

    constexpr const char* recordedIntro =
        "Each file sounds like B Corrected, with the settings of this moment, without the silence around it.\n"
        "24 bit WAV at the rate of the project, in a new folder. Nothing is overwritten.\n"
        "Choose where the folder goes.";
    constexpr const char* droppedIntro =
        "Each file keeps only its song, numbered, without the silence around it.\n"
        "The sound is copied as it is, into a new folder next to your files, which are not changed.";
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
    if (! busy)
    {
        files.clear();
        result = {};
        list.clear();
        folderButton.setVisible(false);
        chooseButton.setVisible(true);
    }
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
    chooser = std::make_unique<juce::FileChooser>("Where to put the tracks", juce::File::getSpecialLocation(juce::File::userMusicDirectory));
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                         [this](const juce::FileChooser& c)
                         {
                             if (c.getResult() != juce::File())
                                 exportTo(c.getResult());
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
    start();
}

void SplitPanel::exportTo(const juce::File& folder)
{
    open();
    if (busy || isThreadRunning())
        return;
    parent = folder;
    start();
}

void SplitPanel::start()
{
    view = processor.getView();
    known = {};
    for (const auto& t : view->album.tracks)
        known.tracks.push_back(t.stats);
    known.loudness = view->loudness;
    settings = processor.readSettings();
    result = {};
    progress = 0.0f;
    busy = true;
    chooseButton.setVisible(files.empty());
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
    const auto report = [this](float x)
    {
        progress = x;
        return ! threadShouldExit();
    };
    result = files.empty() ? norm::exportRecorded(processor.player, view->album, view->loudness, settings, parent, report)
                           : norm::splitExport(files, known, settings, report);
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
        if (files.empty())
            for (auto number : result.missing)
                s << "\nTrack " << number << " was not recorded from start to end, so it is not here. Play it in 1 Listen.";
        else if (files.size() == 1)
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
    auto area = drawDialog(g, getLocalBounds(), getCard(), "Export as split tracks");
    g.setColour(cyan);
    g.setFont(uiFont(13.0f, true));
    g.drawText(files.empty() ? "One corrected file per track, straight from the recorded sound."
                             : "Cut out of the files you dropped.",
               area.removeFromTop(24), juce::Justification::centredLeft);
    g.setColour(text);
    g.setFont(uiFont(13.0f));
    g.drawFittedText(files.empty() ? recordedIntro : droppedIntro, area.removeFromTop(60), juce::Justification::centredLeft, 4);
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
