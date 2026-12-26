#include "SplitPanel.h"
#include "Theme.h"
#include <algorithm>

using namespace ui;

namespace
{
    juce::Font uiFont(float size, bool bold = false) { return font(size, bold ? Weight::semiBold : Weight::regular); }

    constexpr const char* recordedIntro =
        "Each file sounds like B Corrected, with the settings of this moment, without the silence around it.\n"
        "24 bit WAV at the rate of the project, in a new folder. Nothing is overwritten.";
    constexpr const char* filesIntro =
        "Each file sounds like B Corrected, with the settings of this moment.\n"
        "24 bit WAV in a new folder. Your own files are not changed, and nothing is overwritten.";
    constexpr const char* droppedIntro =
        "Each file keeps only its song, numbered, without the silence around it.\n"
        "The sound is copied as it is, into a new folder next to your files, which are not changed.";

    // Names as shown, and the pattern each stands for.
    constexpr std::pair<const char*, const char*> patterns[] = {
        { "01 - Title", "%n - %t" },
        { "01. Title", "%n. %t" },
        { "01 Title", "%n %t" },
        { "Title", "%t" },
        { "Track 01", "Track %n" },
        { "Artist - Title", "%a - %t" },
        { "Artist - 01 - Title", "%a - %n - %t" },
        { "Artist - Album - 01 - Title", "%a - %b - %n - %t" },
        { "Artist - Album (Year) - 01 - Title", "%a - %b (%Y) - %n - %t" },
        { "Album - 01 - Title", "%b - %n - %t" },
    };
    constexpr int customId = 100;
    constexpr const char* legend = "%n  track number      %N  number of tracks      %t  title      %a  artist      %b  album      %Y  year\n"
                                   "%f  name of the dropped file      %%  a percent sign      Any other text stays as typed.";

    // Remembered for all projects, and saved with the project.
    const juce::Identifier patternOption { "filePattern" }, customOption { "filePatternCustom" }, mp3Option { "fileMp3" }, flacOption { "fileFlac" }, aiffOption { "fileAiff" };
    const juce::Identifier artistText { "fileArtist" }, albumText { "fileAlbum" }, yearText { "fileYear" }, titlesText { LoudnalyzerProcessor::titlesText }, artworkText { "fileArtwork" };
}

SplitPanel::SplitPanel(LoudnalyzerProcessor& p) : juce::Thread("Loudnalyzer split"), processor(p)
{
    chooseButton.onClick = [this] { files.empty() ? choose() : start(); };
    againButton.onClick = [this] { showSetup(); };
    folderButton.onClick = [this] { result.folder.revealToUser(); };
    closeButton.onClick = [this]
    {
        signalThreadShouldExit();
        setVisible(false);
    };
    for (auto* b : { &chooseButton, &folderButton, &closeButton, &againButton, &artworkButton, &noArtworkButton })
        addAndMakeVisible(b);
    list.setMultiLine(true);
    list.setReadOnly(true);
    list.setCaretVisible(false);
    list.setFont(uiFont(13.0f));
    addChildComponent(list);

    const auto setUp = [this](juce::TextEditor& e, const juce::Identifier& id)
    {
        e.setFont(uiFont(13.0f));
        e.onTextChange = [this, &e, &id]
        {
            processor.setAlbumText(id, e.getText());
            updateNames();
        };
        addAndMakeVisible(e);
    };
    setUp(artist, artistText);
    setUp(album, albumText);
    setUp(year, yearText);
    setUp(titles, titlesText);
    titles.setMultiLine(true, false);
    titles.setReturnKeyStartsNewLine(true);

    for (int i = 0; i < (int) std::size(patterns); ++i)
        patternBox.addItem(patterns[i].first, i + 1);
    patternBox.addSeparator();
    patternBox.addItem("Custom...", customId);
    patternBox.setTooltip("How the files are called. The last choice is remembered.");
    patternBox.onChange = [this]
    {
        const auto custom = patternBox.getSelectedId() == customId;
        if (! custom && patternBox.getSelectedId() > 0)
            pattern.setText(patterns[patternBox.getSelectedId() - 1].second, false);
        LoudnalyzerProcessor::setOption(customOption, custom);
        LoudnalyzerProcessor::setOption(patternOption, pattern.getText());
        updateNames();
        if (custom && isShowing())
            pattern.grabKeyboardFocus();
    };
    addAndMakeVisible(patternBox);
    pattern.setFont(uiFont(13.0f));
    pattern.onTextChange = [this]
    {
        // Typing makes it a custom one.
        LoudnalyzerProcessor::setOption(patternOption, pattern.getText());
        LoudnalyzerProcessor::setOption(customOption, true);
        patternBox.setSelectedId(customId, juce::dontSendNotification);
        updateNames();
    };
    addAndMakeVisible(pattern);

    const auto setUpFormat = [this](juce::ToggleButton& b, const juce::Identifier& id, const char* tip)
    {
        b.setTooltip(tip);
        b.onClick = [&b, &id] { LoudnalyzerProcessor::setOption(id, b.getToggleState()); };
        addAndMakeVisible(b);
    };
    setUpFormat(mp3Toggle, mp3Option, "Also an MP3 of every track, 320 kbps. Takes the most time.\nMP3 changes peaks a little: keep the ceiling at -1 dB or lower.");
    setUpFormat(flacToggle, flacOption, "Also a FLAC of every track: the same sound as the WAV in about half the space.");
    setUpFormat(aiffToggle, aiffOption, "Also an AIFF of every track: the same sound as the WAV.");
    artworkButton.setTooltip("A picture (JPG, PNG or GIF) to embed in every file as the front cover.");
    artworkButton.onClick = [this] { chooseArtwork(); };
    noArtworkButton.onClick = [this]
    {
        processor.setAlbumText(artworkText, {});
        updateArtwork();
    };
    loadChoices();
    showSetup();
}

/** From the project and from the remembered options. */
void SplitPanel::loadChoices()
{
    artist.setText(processor.getAlbumText(artistText), false);
    album.setText(processor.getAlbumText(albumText), false);
    year.setText(processor.getAlbumText(yearText), false);
    titles.setText(processor.getAlbumText(titlesText), false);
    const auto remembered = LoudnalyzerProcessor::getOption(patternOption).toString();
    pattern.setText(remembered.isEmpty() ? juce::String(norm::FileOptions::defaultPattern) : remembered, false);
    auto id = customId;
    if (! (bool) LoudnalyzerProcessor::getOption(customOption))
        for (int i = 0; i < (int) std::size(patterns); ++i)
            if (pattern.getText() == patterns[i].second)
                id = i + 1;
    patternBox.setSelectedId(id, juce::dontSendNotification);
    mp3Toggle.setToggleState(LoudnalyzerProcessor::getOption(mp3Option), juce::dontSendNotification);
    flacToggle.setToggleState(LoudnalyzerProcessor::getOption(flacOption), juce::dontSendNotification);
    aiffToggle.setToggleState(LoudnalyzerProcessor::getOption(aiffOption), juce::dontSendNotification);
    updateArtwork();
}

norm::FileOptions SplitPanel::readOptions() const
{
    norm::FileOptions o;
    o.pattern = pattern.getText();
    o.mp3 = mp3Toggle.getToggleState();
    o.flac = flacToggle.getToggleState();
    o.aiff = aiffToggle.getToggleState();
    o.artist = artist.getText().trim();
    o.album = album.getText().trim();
    o.year = year.getText().trim();
    o.titles = juce::StringArray::fromLines(titles.getText());
    o.artwork = artwork;
    return o;
}

void SplitPanel::updateNames()
{
    const auto o = readOptions();
    const auto tracks = juce::jmax(1, files.size() > 1 ? (int) files.size() : (int) processor.getView()->album.tracks.size());
    const auto source = files.empty() ? juce::String() : files.front().getFileNameWithoutExtension();
    const auto title = o.titles[0].trim();
    example = norm::makeFileName(o, { 1, tracks, title.isEmpty() && files.size() > 1 ? source : title, source }) + ".wav";
    repaint();
}

void SplitPanel::updateArtwork()
{
    artworkPath = processor.getAlbumText(artworkText);
    artwork = {};
    artworkImage = {};
    if (juce::File::isAbsolutePath(artworkPath))
        artwork = norm::loadArtwork(juce::File(artworkPath));
    if (! artwork.data.isEmpty())
        artworkImage = juce::ImageFileFormat::loadFrom(artwork.data.getData(), artwork.data.getSize()).rescaled(120, 120, juce::Graphics::highResamplingQuality);
    noArtworkButton.setVisible(artworkPath.isNotEmpty() && titles.isVisible());
    repaint();
}

void SplitPanel::chooseArtwork()
{
    chooser = std::make_unique<juce::FileChooser>("The front cover", juce::File::getSpecialLocation(juce::File::userPicturesDirectory), "*.jpg;*.jpeg;*.png;*.gif");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this](const juce::FileChooser& c)
                         {
                             if (c.getResult() == juce::File())
                                 return;
                             processor.setAlbumText(artworkText, c.getResult().getFullPathName());
                             updateArtwork();
                         });
}

/** The names and formats, before anything is written. */
void SplitPanel::showSetup()
{
    result = {};
    list.clear();
    list.setVisible(false);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &titles, &artist, &album, &year, &pattern, &patternBox, &mp3Toggle, &flacToggle,
                                                                        &aiffToggle, &artworkButton })
        c->setVisible(true);
    noArtworkButton.setVisible(artworkPath.isNotEmpty());
    folderButton.setVisible(false);
    againButton.setVisible(false);
    chooseButton.setVisible(true);
    chooseButton.setButtonText(files.empty() ? "Choose folder..." : "Write files");
    updateNames();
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
        loadChoices();
        showSetup();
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
    chooser = std::make_unique<juce::FileChooser>("Where to put the tracks", processor.getFilesFolder().isDirectory()
                                                      ? processor.getFilesFolder() : juce::File::getSpecialLocation(juce::File::userMusicDirectory));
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
    showSetup();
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
    if (busy || isThreadRunning())
        return;
    view = processor.getView();
    known = {};
    for (const auto& t : view->album.tracks)
        known.tracks.push_back(t.stats);
    known.loudness = view->loudness;
    settings = processor.readSettings();
    options = readOptions();
    result = {};
    progress = 0.0f;
    busy = true;
    for (juce::Component* c : std::initializer_list<juce::Component*> { &titles, &artist, &album, &year, &pattern, &patternBox, &mp3Toggle, &flacToggle, &aiffToggle,
                                                                        &artworkButton, &noArtworkButton, &chooseButton, &folderButton, &againButton })
        c->setVisible(false);
    list.setVisible(true);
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
    result = files.empty() ? norm::exportRecorded(processor.player, view->album, view->loudness, settings, options, parent, report)
                           : norm::splitExport(files, known, settings, options, report);
}

void SplitPanel::timerCallback()
{
    repaint();
    if (isThreadRunning())
        return;
    stopTimer();
    busy = false;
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
        juce::StringArray also;
        for (const auto& [on, name] : { std::pair(options.mp3, "MP3"), std::pair(options.flac, "FLAC"), std::pair(options.aiff, "AIFF") })
            if (on)
                also.add(name);
        if (! also.isEmpty())
            s << "\nAlso written as " << also.joinIntoString(" and ") << ".";
        if (artworkPath.isNotEmpty() && options.artwork.data.isEmpty())
            s << "\nThe artwork could not be read, so it is not in the files: " << artworkPath;
        s << "\n" << result.folder.getFullPathName();
    }
    list.setText(s, false);
    folderButton.setVisible(result.error.isEmpty());
    againButton.setVisible(true);
}

juce::Rectangle<int> SplitPanel::getCard() const
{
    return getLocalBounds().withSizeKeepingCentre(juce::jmin(760, getWidth() - 40), juce::jmin(700, getHeight() - 30));
}

void SplitPanel::paint(juce::Graphics& g)
{
    auto area = drawDialog(g, getLocalBounds(), getCard(), processor.usesFiles() ? "Export songs" : "Export as split tracks");
    g.setColour(cyan);
    g.setFont(uiFont(13.0f, true));
    g.drawText(processor.usesFiles() ? "One corrected file per track."
               : files.empty() ? "One corrected file per track, straight from the recorded sound."
                             : "Cut out of the files you dropped.",
               area.removeFromTop(24), juce::Justification::centredLeft);
    g.setColour(text);
    g.setFont(uiFont(13.0f));
    g.drawFittedText(processor.usesFiles() ? filesIntro : files.empty() ? recordedIntro : droppedIntro, area.removeFromTop(40), juce::Justification::centredLeft, 3);
    if (busy)
    {
        const auto bar = area.removeFromTop(14).withTrimmedTop(8).toFloat();
        g.setColour(lineColour);
        g.fillRoundedRectangle(bar, 3.0f);
        g.setColour(cyan);
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * progress), 3.0f);
    }
    if (! titles.isVisible())
        return;

    g.setFont(uiFont(12.0f));
    g.setColour(dim);
    for (const auto& [name, field] : { std::pair("Artist", &artist), std::pair("Album", &album), std::pair("Year", &year) })
        g.drawText(name, field->getBounds().withHeight(labelArea.getHeight()).withY(labelArea.getY()), juce::Justification::centredLeft);
    g.drawText("File names", patternBox.getBounds().translated(0, -labelArea.getHeight()).withHeight(labelArea.getHeight()), juce::Justification::centredLeft);
    g.drawFittedText(legend, legendArea, juce::Justification::topLeft, 2);
    g.drawText("Titles, one per line in the order of the tracks. Paste your track list here.", titlesArea, juce::Justification::centredLeft);
    g.setColour(text);
    g.drawText("WAV, and also", formatArea, juce::Justification::centredLeft);
    g.setColour(cyan);
    g.drawText("First file: " + example, exampleArea, juce::Justification::centredLeft);

    if (artworkImage.isValid())
        g.drawImage(artworkImage, artworkArea.toFloat(), juce::RectanglePlacement::centred);
    else
    {
        g.setColour(lineColour);
        g.drawRect(artworkArea);
        g.setColour(artworkPath.isEmpty() ? dim : amber);
        g.drawFittedText(artworkPath.isEmpty() ? "No artwork" : "Artwork not found", artworkArea.reduced(6), juce::Justification::centred, 2);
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
    buttons.removeFromRight(6);
    againButton.setBounds(buttons.removeFromRight(120));
    area.removeFromTop(94);
    area.removeFromBottom(12);
    list.setBounds(area.withTrimmedTop(20));

    auto top = area.removeFromTop(178);
    auto cover = top.removeFromRight(130).withTrimmedLeft(10);
    artworkArea = cover.removeFromTop(120);
    cover.removeFromTop(6);
    artworkButton.setBounds(cover.removeFromTop(24));
    cover.removeFromTop(4);
    noArtworkButton.setBounds(cover.removeFromTop(24));

    labelArea = top.removeFromTop(18);
    auto row = top.removeFromTop(28);
    year.setBounds(row.removeFromRight(70));
    row.removeFromRight(8);
    artist.setBounds(row.removeFromLeft((row.getWidth() - 8) / 2));
    row.removeFromLeft(8);
    album.setBounds(row);
    top.removeFromTop(20);
    row = top.removeFromTop(28);
    patternBox.setBounds(row.removeFromLeft((row.getWidth() - 8) / 2));
    row.removeFromLeft(8);
    pattern.setBounds(row);
    exampleArea = top.removeFromTop(22);
    legendArea = top.removeFromTop(34);
    row = top.removeFromTop(26);
    formatArea = row.removeFromLeft(100);
    mp3Toggle.setBounds(row.removeFromLeft(135));
    flacToggle.setBounds(row.removeFromLeft(85));
    aiffToggle.setBounds(row.removeFromLeft(85));
    titlesArea = area.removeFromTop(24);
    titles.setBounds(area);
}
