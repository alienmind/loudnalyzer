#include "PluginEditor.h"

using namespace norm;
using namespace ui;

namespace
{
    juce::Font uiFont(float size, bool bold = false) { return ui::font(size, bold ? ui::Weight::semiBold : ui::Weight::regular); }

    /** Without the minus of "-0.0". */
    juce::String fixed(float v, int decimals)
    {
        const auto s = juce::String(v, decimals);
        return s.containsAnyOf("123456789") ? s : s.trimCharactersAtStart("-");
    }

    juce::String signedNumber(float v)
    {
        const auto s = fixed(v, 1);
        return v > 0.0f && s != "0.0" ? "+" + s : s;
    }

    juce::String level(float v) { return v <= silenceDb + 0.5f ? juce::String("-") : juce::String(v, 1); }

    enum Column { number = 1, start, length, lufs, range, peak, correlation, gain, trim, result, resultPeak, recommendation, width, balance };

    class TrimSlider : public juce::Slider
    {
    public:
        TrimSlider()
        {
            setSliderStyle(juce::Slider::LinearBar);
            setRange(-6.0, 6.0, 0.1);
            setDoubleClickReturnValue(true, 0.0);
            setColour(juce::Slider::trackColourId, amber);
            setTextValueSuffix(" dB");
            setTooltip("Your own correction on top of the proposal. Drag, or click to type. Double-click for 0.\n"
                       "It cannot push the track over the ceiling.");
        }
        /** The text box is made by the look of the window, which is not known before. */
        void parentHierarchyChanged() override { juce::Slider::lookAndFeelChanged(); }
        int row = 0;
    };
}

//==============================================================================
void AlbumOverview::update(std::shared_ptr<const AlbumView> v, double playSeconds, float target, int selectedTrack)
{
    if (v == view && playSeconds == seconds && target == targetLufs && selectedTrack == selected)
        return;
    view = std::move(v);
    seconds = playSeconds;
    targetLufs = target;
    selected = selectedTrack;
    repaint();
}

double AlbumOverview::length() const
{
    return juce::jmax(60.0, view == nullptr ? 0.0 : (double) view->loudness.size() * frameSeconds, seconds);
}

void AlbumOverview::paint(juce::Graphics& g)
{
    drawCard(g, getLocalBounds().toFloat());
    const auto area = getLocalBounds().toFloat().reduced(edge, 0.0f).withTrimmedBottom(8.0f);
    if (view == nullptr || view->album.tracks.empty())
    {
        auto middle = area.withSizeKeepingCentre(520.0f, 84.0f);
        drawLogo(g, middle.removeFromLeft(84.0f), false, 0.55f);
        middle.removeFromLeft(20.0f);
        g.setColour(text);
        g.setFont(ui::font(16.0f, Weight::semiBold));
        g.drawText("Play the album from start to end", middle.removeFromTop(42.0f), juce::Justification::bottomLeft);
        g.setColour(dim);
        g.setFont(uiFont(13.0f));
        g.drawText("Choose 1 Listen. Each song shows up here when it is heard.", middle.withTrimmedTop(4.0f), juce::Justification::topLeft);
        return;
    }

    const auto xOf = [&](double t) { return area.getX() + (float) (t / length()) * area.getWidth(); };
    const auto yOf = [&](float db) { return juce::jmap(juce::jlimit(-50.0f, -4.0f, db), -50.0f, -4.0f, area.getBottom(), 34.0f); };

    // Bars like those of the logo. Cyan is the song, amber is what the gain adds or takes away.
    const auto& tracks = view->album.tracks;
    const auto& loudness = view->loudness;
    constexpr float step = 5.0f, thickness = 3.0f;
    for (auto x = area.getX(); x + thickness <= area.getRight(); x += step)
    {
        const auto timeAt = [&](float at) { return (at - area.getX()) / area.getWidth() * length(); };
        const auto from = (size_t) (timeAt(x) / frameSeconds);
        const auto to = juce::jmax(from + 1, (size_t) (timeAt(x + step) / frameSeconds));
        auto loudest = silenceDb;
        for (auto i = from; i < juce::jmin(to, loudness.size()); ++i)
            loudest = juce::jmax(loudest, loudness[i]);
        if (loudest <= -50.0f)
            continue;
        const auto track = view->album.plan.trackAt(timeAt(x + thickness * 0.5f));
        const auto change = track >= 0 ? tracks[(size_t) track].gainDb : 0.0f;
        const auto strength = track == selected ? 1.0f : 0.5f;
        const auto now = yOf(loudest), then = yOf(loudest + change);
        const auto bar = juce::Rectangle<float>(x, 0.0f, thickness, area.getBottom());
        g.setColour(amber.withAlpha(strength * (change >= 0.0f ? 1.0f : 0.4f)));
        g.fillRoundedRectangle(bar.withTop(juce::jmin(now, then)), thickness * 0.5f);
        // The cyan part covers the rest of the bar, so clear what lies under it first.
        const auto solid = bar.withTop(juce::jmax(now, then) + (change != 0.0f ? 1.0f : 0.0f));
        g.setColour(panel);
        g.fillRect(solid.withTop(solid.getY() - 1.0f));
        g.setColour(cyan.withAlpha(strength));
        g.fillRoundedRectangle(solid, thickness * 0.5f);
    }

    // The shared target line.
    const auto y = yOf(targetLufs);
    g.setColour(text.withAlpha(0.85f));
    g.fillRect(area.getX() - edge + 1.0f, y - 0.5f, area.getWidth() + 2.0f * edge - 2.0f, 1.0f);
    const auto tag = juce::Rectangle<float>(74.0f, 17.0f).withRightX(area.getRight() + edge - 8.0f).withY(y - 8.5f);
    g.setColour(raised);
    g.fillRoundedRectangle(tag, 4.0f);
    g.setColour(text);
    g.setFont(ui::font(10.5f, Weight::semiBold));
    g.drawText(juce::String(targetLufs, 1) + " LUFS", tag, juce::Justification::centred, false);

    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];
        const auto isSelected = (int) i == selected;
        const juce::Rectangle<float> r(xOf(t.stats.start), 6.0f, juce::jmax(8.0f, xOf(t.stats.end) - xOf(t.stats.start)), area.getBottom() - 4.0f);
        if (isSelected)
            drawBrackets(g, r.expanded(5.0f, 0.0f), text);
        auto label = r.withHeight(22.0f).withTrimmedLeft(8.0f);
        const auto name = juce::String((int) i + 1);
        g.setFont(ui::font(12.0f, Weight::bold));
        g.setColour(isSelected ? text : dim);
        g.drawText(name, label.removeFromLeft((float) name.length() * 8.0f + 6.0f), juce::Justification::centredLeft, false);
        g.setColour(amber.withAlpha(isSelected ? 1.0f : 0.7f));
        if (label.getWidth() > 34.0f)
            g.drawText(signedNumber(t.gainDb) + (label.getWidth() > 56.0f ? " dB" : ""), label, juce::Justification::centredLeft, false);
    }

    if (seconds >= 0.0)
    {
        g.setColour(text);
        g.fillRoundedRectangle(xOf(seconds) - 1.0f, 4.0f, 2.0f, area.getBottom(), 1.0f);
    }
}

void AlbumOverview::mouseDown(const juce::MouseEvent& e)
{
    if (view == nullptr || onSelect == nullptr)
        return;
    const auto track = view->album.plan.trackAt((e.position.x - edge) * length() / juce::jmax(1.0f, (float) getWidth() - 2.0f * edge));
    if (track >= 0)
        onSelect(track);
}

//==============================================================================
void SpectrumPanel::update(std::shared_ptr<const AlbumView> v, int selectedTrack, bool isMultiband, const LoudnalyzerProcessor& p)
{
    std::array<float, numBands> newReduction {};
    for (int b = 0; b < numBands; ++b)
        newReduction[(size_t) b] = p.chain.getBandReduction(b);
    const auto shortTerm = p.live.shortTerm.load();
    const auto hears = p.live.playing && shortTerm > -60.0f;
    if (v == view && selectedTrack == selected && isMultiband == multiband && newReduction == reduction && ! hears && ! hearsSomething)
        return;
    hearsSomething = hears;
    for (size_t b = 0; b < numThirds; ++b)
        now[b] += 0.4f * (juce::jmax(-80.0f, powerToDb(p.live.thirds[b]) - shortTerm) - now[b]);
    view = std::move(v);
    selected = selectedTrack;
    multiband = isMultiband;
    reduction = newReduction;
    repaint();
}

void SpectrumPanel::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    drawCard(g, bounds);
    g.setFont(uiFont(11.0f));
    const auto header = bounds.reduced(12.0f, 7.0f).removeFromTop(16.0f);
    g.setColour(dim);
    g.drawText("Song against album (grey), now (filled)", header, juce::Justification::centredLeft);
    if (view == nullptr || ! juce::isPositiveAndBelow(selected, (int) view->album.tracks.size()))
        return;
    g.setColour(cyan);
    g.drawText("Track " + juce::String(selected + 1), header, juce::Justification::centredRight);

    const auto area = bounds.reduced(12.0f, 0.0f).withTrimmedTop(28.0f).withTrimmedBottom(20.0f);
    const auto xOf = [&](double hz) { return area.getX() + (float) (std::log(hz / 20.0) / std::log(1000.0)) * area.getWidth(); };
    const auto yOf = [&](float db) { return juce::jmap(juce::jlimit(-60.0f, 6.0f, db), -60.0f, 6.0f, area.getBottom(), area.getY()); };

    g.setColour(dim.withAlpha(0.7f));
    for (auto hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
        g.drawText(hz < 1000 ? juce::String(hz) : juce::String(hz / 1000) + "k",
                   juce::Rectangle<float>(30.0f, 14.0f).withCentre({ xOf(hz), bounds.getBottom() - 11.0f }), juce::Justification::centred);

    const auto& p = view->album.tracks[(size_t) selected];
    if (multiband)
    {
        const auto& cross = view->album.plan.crossovers;
        for (int b = 0; b < numBands; ++b)
        {
            const auto left = b == 0 ? area.getX() : xOf(cross[(size_t) b - 1]);
            const auto right = b == numBands - 1 ? area.getRight() : xOf(cross[(size_t) b]);
            if (b > 0)
            {
                g.setColour(lineColour.brighter(0.3f));
                g.fillRect(left, area.getY(), 1.0f, area.getHeight());
            }
            const juce::Rectangle<float> column(left, area.getY(), right - left, 14.0f);
            g.setColour(p.reductionDb[(size_t) b] < -0.5f ? amber : dim);
            g.drawText(fixed(p.reductionDb[(size_t) b], 1) + " dB", column, juce::Justification::centred);
            // Compression right now, hanging from the top.
            g.setColour(amber.withAlpha(0.5f));
            g.fillRect(column.reduced(3.0f, 0.0f).withY(area.getY() + 15.0f).withHeight(-reduction[(size_t) b] * 6.0f));
        }
    }

    const auto draw = [&](auto levelOf, juce::Colour colour, float thickness)
    {
        juce::Path path;
        for (int i = 0; i < numThirds; ++i)
        {
            const juce::Point<float> point(juce::jlimit(area.getX(), area.getRight(), xOf(thirdCentre(i))), yOf(levelOf((size_t) i)));
            if (i == 0) path.startNewSubPath(point);
            else        path.lineTo(point);
        }
        g.setColour(colour);
        g.strokePath(path, juce::PathStrokeType(thickness, juce::PathStrokeType::curved));
    };
    if (hearsSomething)
    {
        juce::Path filled;
        filled.startNewSubPath(area.getX(), area.getBottom());
        for (int i = 0; i < numThirds; ++i)
            filled.lineTo(juce::jlimit(area.getX(), area.getRight(), xOf(thirdCentre(i))), yOf(now[(size_t) i]));
        filled.lineTo(area.getRight(), area.getBottom());
        g.setColour(cyan.withAlpha(0.15f));
        g.fillPath(filled);
    }
    draw([&](size_t i) { return view->album.spectrumDb[i]; }, dim, 1.5f);
    draw([&](size_t i) { return powerToDb(p.stats.spectrum[i]) - p.stats.lufs; }, cyan, 2.0f);
}

//==============================================================================
AiSettingsPanel::AiSettingsPanel()
{
    for (auto* l : { &urlLabel, &keyLabel, &modelLabel, &status })
    {
        l->setFont(uiFont(13.0f));
        l->setColour(juce::Label::textColourId, dim);
        addAndMakeVisible(l);
    }
    url.setTooltip("Any service that speaks the OpenAI chat API: OpenAI, Gemini, OpenRouter, or a local server on http://localhost.");
    key.setPasswordCharacter((juce::juce_wchar) 0x2022);
    key.setTooltip("Your own key. Stored for your user on this computer, never in the DAW project.");
    model.setEditableText(true);
    for (auto* e : { &url, &key })
    {
        addAndMakeVisible(e);
    }
    addAndMakeVisible(model);

    listButton.onClick = [this] { loadModels(); };
    cancelButton.onClick = [this] { client.stop(); key.clear(); setVisible(false); };
    saveButton.onClick = [this]
    {
        const auto account = typed();
        if (! ai::isAllowedUrl(account.baseUrl))
            status.setText("The address must start with https:// (or http://localhost)", juce::dontSendNotification);
        else if (! store.save(account))
            status.setText("Could not save the settings", juce::dontSendNotification);
        else
            cancelButton.onClick();
    };
    for (auto* b : { &listButton, &saveButton, &cancelButton })
        addAndMakeVisible(b);
}

void AiSettingsPanel::open()
{
    const auto account = store.load();
    url.setText(account.baseUrl, false);
    key.setText(account.key, false);
    model.clear(juce::dontSendNotification);
    model.setText(account.model, juce::dontSendNotification);
    status.setText({}, juce::dontSendNotification);
    setVisible(true);
    toFront(true);
}

ai::Account AiSettingsPanel::typed() const { return { url.getText().trim(), model.getText().trim(), key.getText().trim() }; }

void AiSettingsPanel::loadModels()
{
    status.setText("Asking for the list...", juce::dontSendNotification);
    client.listModels(typed(), [safe = juce::Component::SafePointer<AiSettingsPanel>(this)](const juce::StringArray& models, const juce::String& error)
    {
        juce::MessageManager::callAsync([safe, models, error]
        {
            if (safe == nullptr)
                return;
            const auto current = safe->model.getText();
            safe->model.clear(juce::dontSendNotification);
            safe->model.addItemList(models, 1);
            safe->model.setText(current, juce::dontSendNotification);
            safe->status.setText(error.isNotEmpty() ? error : juce::String(models.size()) + " models: choose one", juce::dontSendNotification);
        });
    });
}

static juce::Rectangle<int> aiCard(juce::Rectangle<int> window) { return window.withSizeKeepingCentre(620, 340); }

void AiSettingsPanel::paint(juce::Graphics& g)
{
    auto area = drawDialog(g, getLocalBounds(), aiCard(getLocalBounds()), "AI engineer");
    g.setColour(dim);
    g.setFont(uiFont(13.0f));
    g.drawFittedText("Bring your own key. When you press Ask AI engineer, the measurements of the album (loudness, peaks, "
                     "spectrum, stereo) go to this service. No audio, names or project data are sent. The service may charge you.",
                     area.removeFromTop(58), juce::Justification::centredLeft, 3);
}

void AiSettingsPanel::resized()
{
    auto area = aiCard(getLocalBounds()).reduced(24, 18).withTrimmedTop(96);
    const auto row = [&area](juce::Label& l) { auto r = area.removeFromTop(28); area.removeFromTop(8); l.setBounds(r.removeFromLeft(100)); return r; };
    url.setBounds(row(urlLabel));
    key.setBounds(row(keyLabel));
    auto r = row(modelLabel);
    listButton.setBounds(r.removeFromRight(110));
    r.removeFromRight(6);
    model.setBounds(r);
    status.setBounds(area.removeFromTop(28));
    auto buttons = area.removeFromTop(30);
    saveButton.setBounds(buttons.removeFromRight(110));
    buttons.removeFromRight(6);
    cancelButton.setBounds(buttons.removeFromRight(110));
}

//==============================================================================
LoudnalyzerEditor::LoudnalyzerEditor(LoudnalyzerProcessor& p) : AudioProcessorEditor(&p), processor(p)
{
    setLookAndFeel(&look);

    measureButton.setTooltip("Measures the album and leaves the sound as it is. Play it from start to end.");
    applyButton.setTooltip("Changes the sound that passes through: each track gets its gain. Leave this on and export from your DAW.\n"
                           "Your clips and faders stay as they are. Playing it all fills in the Result columns.");
    splitButton.setTooltip("Cuts an exported album into one numbered file per song. You can also drop the export on this window.");
    clearButton.setTooltip("Forget everything measured, the trims and the joins.");
    copyButton.setTooltip("Copy the table as text, ready to paste into a spreadsheet.");
    measureButton.onClick = [this] { setMode(0); };
    applyButton.onClick = [this] { setMode(1); };
    clearButton.onClick = [this] { processor.clearAlbum(); };
    copyButton.onClick = [this] { juce::SystemClipboard::copyTextToClipboard(processor.getReport()); };
    for (juce::Button* b : std::initializer_list<juce::Button*> { &measureButton, &applyButton, &clearButton, &copyButton, &splitButton, &helpButton, &advancedButton })
        addAndMakeVisible(b);
    advancedButton.setTooltip("Ratios, times and limits of Multiband, Glue, the gains and the split files.");
    advancedButton.onClick = [this] { advanced.open(); };
    splitButton.onClick = [this] { splitPanel.open(); };
    helpButton.setTooltip("Step by step, from the album on the timeline to exported files.");
    helpButton.onClick = [this] { help.open(); };

    profileBox.setTextWhenNothingSelected("Profile: Custom");
    for (const auto isService : { true, false })
    {
        profileBox.addSectionHeading(isService ? "Publish on" : "Other");
        for (int i = 0; i < numProfiles; ++i)
            if (const auto& profile = profiles[i]; profile.isService == isService)
                profileBox.addItem(juce::String(profile.name) + "  (" + juce::String(profile.targetLufs, 0) + " LUFS, " + juce::String(profile.ceilingDb, 0) + " dBTP)", i + 1);
    }
    profileBox.onChange = [this] { processor.setProfile(profileBox.getSelectedId() - 1); };
    addAndMakeVisible(profileBox);

    const auto setUp = [this](Knob& k, const char* id, const char* name, const char* unit, const char* tip)
    {
        k.label.setText(name, juce::dontSendNotification);
        k.label.setFont(uiFont(11.5f));
        k.label.setColour(juce::Label::textColourId, dim);
        k.label.setBorderSize({});
        k.slider.setSliderStyle(juce::Slider::LinearBar);
        k.slider.setTooltip(tip);
        k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.parameters, id, k.slider);
        k.slider.setTextValueSuffix(juce::String(" ") + unit);
        addAndMakeVisible(k.label);
        addAndMakeVisible(k.slider);
    };
    using P = LoudnalyzerProcessor;
    setUp(target, P::targetId, "Target", "LUFS", "Integrated loudness every track should reach.");
    setUp(ceiling, P::ceilingId, "Ceiling (headroom)", "dBTP", "No true peak goes over this. A track that would is raised less.");
    setUp(lowCut, P::lowCutId, "Low cut", "Hz", "12 dB per octave, the same for the whole album.");
    setUp(highCut, P::highCutId, "High cut", "Hz", "12 dB per octave, the same for the whole album.");
    setUp(compression, P::compressionId, "Max compression", "dB", "No band is ever turned down by more than this.");
    setUp(silence, P::silenceId, "Silence below", "LUFS", "Quieter than this counts as a gap between tracks.");
    setUp(gap, P::gapId, "Shortest gap", "s", "Shorter silences do not cut a track.");

    const auto setUpToggle = [this](juce::ToggleButton& b, const char* id, const char* tip)
    {
        b.setTooltip(tip);
        toggleAttachments.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor.parameters, id, b));
        addAndMakeVisible(b);
    };
    setUpToggle(equalToggle, P::equalId, "When a track cannot reach the target under the ceiling, lower the target for the whole album\n"
                                         "so that all tracks end up equally loud.");
    setUpToggle(edgeToggle, P::edgeId, "Removes rumble and the top end nobody misses.");
    setUpToggle(multibandToggle, P::multibandId, "Gentle 4 band compression. The bands come from the album's spectrum. A track gets more of it\n"
                                                 "in the bands where it stands out from the rest of the album.");

    setUpToggle(glueToggle, P::glueId, "One slow, gentle compressor over the whole sound, set for each song. Together with Multiband it\n"
                                       "stays within Max compression. Leave it off when a glue compressor already sits before Loudnalyzer.");

    overview.onSelect = [this](int track) { table.selectRow(track); };
    addAndMakeVisible(overview);
    addAndMakeVisible(stereo);
    addAndMakeVisible(spectrum);
    addChildComponent(spectrogram);
    addChildComponent(history);
    constexpr const char* names[] = { "Spectrum", "Spectrogram", "History" };
    for (int i = 0; i < (int) detailButtons.size(); ++i)
    {
        auto& b = detailButtons[(size_t) i];
        b.setButtonText(names[i]);
        b.onClick = [this, i] { showDetail(i); };
        addAndMakeVisible(b);
    }
    showDetail(0);

    auto& header = table.getHeader();
    constexpr auto columnFlags = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::resizable;
    header.addColumn("#", number, 30, 30, 60, columnFlags);
    header.addColumn("Start", start, 52, 40, 90, columnFlags);
    header.addColumn("Length", length, 54, 40, 90, columnFlags);
    header.addColumn("LUFS", lufs, 54, 40, 90, columnFlags);
    header.addColumn("LRA", range, 44, 36, 90, columnFlags);
    header.addColumn("Peak", peak, 50, 40, 90, columnFlags);
    header.addColumn("Corr", correlation, 48, 40, 90, columnFlags);
    header.addColumn("Width", width, 50, 40, 90, columnFlags);
    header.addColumn("L/R", balance, 48, 40, 90, columnFlags);
    header.addColumn("GAIN", gain, 76, 60, 120, columnFlags);
    header.addColumn("Trim", trim, 80, 60, 140, columnFlags);
    header.addColumn("Result", result, 58, 50, 90, columnFlags);
    header.addColumn("Res. peak", resultPeak, 68, 50, 90, columnFlags);
    header.addColumn("Recommendation", recommendation, 330, 100, 1200, columnFlags);
    header.setStretchToFitActive(true);
    table.setModel(this);
    table.setRowHeight(30);
    table.setHeaderHeight(26);
    addAndMakeVisible(table);

    askButton.setTooltip("Sends the measurements (no audio, no names) to the AI service you set up, and shows its notes for each track.");
    askButton.onClick = [this] { processor.askEngineer(); };
    aiSettingsButton.onClick = [this] { aiSettings.open(); };
    addAndMakeVisible(askButton);
    addAndMakeVisible(aiSettingsButton);
    adviceText.setMultiLine(true);
    adviceText.setReadOnly(true);
    adviceText.setCaretVisible(false);
    adviceText.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    adviceText.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible(adviceText);
    addChildComponent(aiSettings);
    addChildComponent(help);
    addChildComponent(splitPanel);
    addChildComponent(advanced);

    setResizable(true, true);
    setResizeLimits(1080, 720, 2400, 1600);
    setSize(1280, 880);
    sendLookAndFeelChange();   // the sliders made their text boxes before they had this look
    refresh();
    startTimerHz(15);
}

LoudnalyzerEditor::~LoudnalyzerEditor()
{
    stopTimer();
    table.setModel(nullptr);
    setLookAndFeel(nullptr);
}

void LoudnalyzerEditor::setParameter(const char* id, float value)
{
    auto* p = processor.parameters.getParameter(id);
    p->beginChangeGesture();
    p->setValueNotifyingHost(p->convertTo0to1(value));
    p->endChangeGesture();
}

void LoudnalyzerEditor::setMode(int newMode) { setParameter(LoudnalyzerProcessor::modeId, (float) newMode); }

void LoudnalyzerEditor::refresh()
{
    const auto newView = processor.getView();
    const auto applying = processor.parameters.getRawParameterValue(LoudnalyzerProcessor::modeId)->load() >= 0.5f;
    measureButton.setToggleState(! applying, juce::dontSendNotification);
    applyButton.setToggleState(applying, juce::dontSendNotification);
    repaint(modeArea);

    const auto profile = processor.getProfile();
    profileBox.setSelectedId(profile + 1, juce::dontSendNotification);
    profileBox.setTooltip(profile < 0 ? juce::String("Target and ceiling set by hand. Pick where you publish to fill them in.")
                                      : juce::String(profiles[profile].note));

    if (newView != view)
    {
        view = newView;
        table.updateContent();
        table.repaint();
    }

    const auto reduction = processor.chain.takeLimiterReduction();
    if (reduction < limiterDb || ++limiterHold > 30)
    {
        limiterDb = reduction;
        limiterHold = 0;
    }

    overview.update(view, processor.live.seconds, view->album.usedTarget, selected);
    spectrum.update(view, selected, multibandToggle.getToggleState(), processor);
    spectrogram.update(view, selected, processor.live.seconds);
    history.update(view, selected, processor.live.seconds);
    stereo.update(processor.scope, processor.live.correlation);
    showAdvice();
    repaint(meterArea);
    repaint(statusArea);
}

void LoudnalyzerEditor::showDetail(int which)
{
    juce::Component* const panels[] = { &spectrum, &spectrogram, &history };
    for (int i = 0; i < (int) detailButtons.size(); ++i)
    {
        panels[i]->setVisible(i == which);
        detailButtons[(size_t) i].setToggleState(i == which, juce::dontSendNotification);
    }
}

bool LoudnalyzerEditor::hasNotes(int track) const
{
    return juce::isPositiveAndBelow(track, (int) view->notes.tracks.size()) && ! view->notes.tracks[(size_t) track].empty();
}

/** Everything known about the selected track: the AI's notes when there are any, then what the
    measurements say on their own. */
void LoudnalyzerEditor::showAdvice()
{
    askButton.setEnabled(! processor.isAskingEngineer() && ! view->listening && ! view->album.tracks.empty());
    askButton.setButtonText(processor.isAskingEngineer() ? "Asking..." : "Ask AI engineer");

    juce::AttributedString s;
    const auto add = [&s](const juce::String& t, juce::Colour c, bool bold = false) { s.append(t + "\n", ui::font(12.5f, bold ? Weight::semiBold : Weight::regular), c); };
    const auto addList = [&](const std::vector<Advice>& list)
    {
        for (const auto& a : list)
        {
            add((a.where.isNotEmpty() ? a.where + " into the track: " : juce::String()) + a.action, a.priority == Priority::high ? amber : text, true);
            add(a.why + "\n", dim);
        }
    };

    if (const auto error = processor.getAiError(); error.isNotEmpty())
        add(error + ".\n", red);
    if (juce::isPositiveAndBelow(selected, (int) view->album.tracks.size()))
    {
        if (hasNotes(selected))
        {
            add("TRACK " + juce::String(selected + 1) + ", AI ENGINEER" + (view->notesAreOld ? " (about an earlier measurement)" : ""), cyan);
            addList(view->notes.tracks[(size_t) selected]);
        }
        add("TRACK " + juce::String(selected + 1) + ", MEASURED", cyan);
        addList(view->album.tracks[(size_t) selected].advice);
        if (view->notes.album.isNotEmpty())
        {
            add("WHOLE ALBUM, AI ENGINEER", cyan);
            add(view->notes.album, text);
        }
    }

    // Writing it again would lose the scroll position and the selection.
    if (s.getText() == shownAdvice)
        return;
    shownAdvice = s.getText();
    adviceText.clear();
    for (int i = 0; i < s.getNumAttributes(); ++i)
    {
        const auto& part = s.getAttribute(i);
        adviceText.setFont(part.font);
        adviceText.setColour(juce::TextEditor::textColourId, part.colour);
        adviceText.insertTextAtCaret(shownAdvice.substring(part.range.getStart(), part.range.getEnd()));
    }
    adviceText.setCaretPosition(0);
}

juce::String LoudnalyzerEditor::statusText() const
{
    if (! processor.live.hasTimeline)
        return "This host gives no timeline position: Loudnalyzer cannot tell the tracks apart here.";
    if (processor.getLostFrames() > 0)
        return "Some audio was not measured (the export ran too fast). Measure again by playing.";
    const auto& album = view->album;
    if (view->listening)
        return "Listening. Tracks are compared with the album when you stop playing.";
    if (album.tracks.empty())
        return "Put Loudnalyzer last on the master, choose 1 Listen and play the whole album.";

    const auto target100 = processor.parameters.getRawParameterValue(LoudnalyzerProcessor::targetId)->load();
    auto s = juce::String((int) album.tracks.size()) + (album.tracks.size() == 1 ? " track. " : " tracks. ");
    if (album.commonLufs < target100 - 0.05f)
        s << (album.usedTarget < target100 ? "Target lowered to " : "Not all tracks reach the target. All of them can reach ")
          << juce::String(album.commonLufs, 1) << " LUFS"
          << (album.usedTarget < target100 ? " so that all tracks match." : ": set that target, or switch on Equal tracks.");
    else
        s << "All of them reach " << juce::String(album.usedTarget, 1) << " LUFS under the ceiling.";
    return s;
}

/** What the user would get by exporting now. */
juce::String LoudnalyzerEditor::modeText() const
{
    if (! applyButton.getToggleState())
        return "Exporting now gives your original sound. This step only measures.";
    if (view->album.tracks.empty())
        return "Nothing measured yet, so there are no gains to use. Press Listen and play the album first.";
    return "Exporting now gives the corrected sound. Leave this on, export from your DAW, then go to step 3.";
}

void LoudnalyzerEditor::paint(juce::Graphics& g)
{
    g.fillAll(background);
    drawLogo(g, logoArea.toFloat(), true);

    // The three steps share one track.
    g.setColour(panel);
    g.fillRoundedRectangle(stepArea.toFloat(), corner);
    g.setColour(lineColour);
    g.drawRoundedRectangle(stepArea.toFloat().reduced(0.5f), corner, 1.0f);
    g.setColour(applyButton.getToggleState() ? cyan : dim);
    g.setFont(uiFont(12.5f));
    g.drawText(modeText(), modeArea, juce::Justification::centredLeft);

    for (const auto& [area, title] : { std::pair(targetCard, "Target"), std::pair(soundCard, "Sound"), std::pair(findCard, "Finding tracks"),
                                       std::pair(tableCard, "Tracks"), std::pair(meterArea, "Now"), std::pair(adviceCard, "") })
    {
        drawCard(g, area.toFloat());
        drawTitle(g, title, area.toFloat().reduced(12.0f, 0.0f).withTrimmedTop(8.0f).withHeight(18.0f));
    }
    g.setColour(dim);
    g.setFont(uiFont(12.0f));
    g.drawText(statusText(), statusArea, juce::Justification::centredLeft);

    const auto& live = processor.live;
    const auto peakDb = live.peakDb.load();
    const auto ceilingDb = processor.parameters.getRawParameterValue(LoudnalyzerProcessor::ceilingId)->load();
    struct Cell { const char* name; juce::String value; juce::Colour colour; };
    std::vector<Cell> cells {
        { "Momentary LUFS", level(live.momentary), text },
        { "Short term LUFS", level(live.shortTerm), text },
        { "True peak dB", level(peakDb), peakDb > ceilingDb + 0.05f ? red : text },
        { "Correlation", fixed(live.correlation, 2), live.correlation < -0.05f ? amber : text },
        { "Safety limiter dB", fixed(limiterDb, 1), limiterDb < -1.0f ? red : limiterDb < 0.0f ? amber : text },
    };
    if (glueToggle.getToggleState())
        cells.push_back({ "Glue dB", fixed(processor.chain.getGlueReduction(), 1), text });
    auto area = meterArea.reduced(12, 6).withTrimmedTop(22);
    const auto height = area.getHeight() / (int) cells.size();
    for (size_t i = 0; i < cells.size(); ++i)
    {
        auto row = area.removeFromTop(height);
        if (i > 0)
        {
            g.setColour(lineColour);
            g.fillRect(row.withHeight(1));
        }
        g.setColour(dim);
        g.setFont(uiFont(12.0f));
        g.drawText(cells[i].name, row, juce::Justification::centredLeft);
        g.setColour(cells[i].colour);
        g.setFont(ui::font(19.0f, Weight::bold));
        g.drawText(cells[i].value, row, juce::Justification::centredRight);
    }
}

void LoudnalyzerEditor::resized()
{
    constexpr int gapSize = 10;
    auto area = getLocalBounds().reduced(14, 12);

    auto top = area.removeFromTop(44);
    logoArea = top.removeFromLeft(176);
    top.removeFromLeft(18);
    helpButton.setBounds(top.removeFromRight(32).withSizeKeepingCentre(32, 32));
    top.removeFromRight(8);
    profileBox.setBounds(top.removeFromRight(juce::jlimit(200, 300, top.getWidth() - 3 * 180 - 16)).reduced(0, 6));
    top.removeFromRight(16);
    stepArea = top.withWidth(juce::jmin(top.getWidth(), 3 * 190)).withSizeKeepingCentre(juce::jmin(top.getWidth(), 3 * 190), 40).withX(top.getX());
    auto steps = stepArea;
    const auto stepWidth = steps.getWidth() / 3;
    measureButton.setBounds(steps.removeFromLeft(stepWidth - 20));
    applyButton.setBounds(steps.removeFromLeft(stepWidth + 10));
    splitButton.setBounds(steps);
    modeArea = area.removeFromTop(24).withTrimmedLeft(stepArea.getX() - area.getX() + 6);
    area.removeFromTop(6);

    // Settings, by what they are about: a title row with the switches, then the numbers.
    auto controls = area.removeFromTop(88);
    targetCard = controls.removeFromLeft(controls.getWidth() * 27 / 100);
    controls.removeFromLeft(gapSize);
    findCard = controls.removeFromRight(controls.getWidth() * 31 / 100);
    controls.removeFromRight(gapSize);
    soundCard = controls;
    const auto place = [](juce::Rectangle<int> card, std::initializer_list<Knob*> knobs)
    {
        auto r = card.reduced(12, 0).withTrimmedTop(32).withTrimmedBottom(10);
        const auto w = (r.getWidth() - 10 * ((int) knobs.size() - 1)) / (int) knobs.size();
        for (auto* k : knobs)
        {
            auto cell = r.removeFromLeft(w);
            r.removeFromLeft(10);
            k->label.setBounds(cell.removeFromTop(17));
            k->slider.setBounds(cell);
        }
    };
    place(targetCard, { &target, &ceiling });
    place(soundCard, { &lowCut, &highCut, &compression });
    place(findCard, { &silence, &gap });
    equalToggle.setBounds(targetCard.reduced(12, 0).withTrimmedTop(8).withHeight(18).removeFromRight(116));
    auto switches = soundCard.reduced(12, 0).withTrimmedTop(8).withHeight(18);
    advancedButton.setBounds(switches.removeFromRight(84).expanded(0, 2));
    switches.removeFromRight(12);
    for (const auto& [toggle, width] : { std::pair(&glueToggle, 74), std::pair(&multibandToggle, 104), std::pair(&edgeToggle, 156) })
        toggle->setBounds(switches.removeFromRight(width));
    area.removeFromTop(gapSize);

    auto bottom = area.removeFromBottom(juce::jlimit(200, 330, area.getHeight() * 2 / 5));
    area.removeFromBottom(gapSize);
    overview.setBounds(area.removeFromTop(juce::jlimit(110, 260, area.getHeight() * 2 / 5)));
    area.removeFromTop(gapSize);

    tableCard = area;
    auto header = area.removeFromTop(36).reduced(12, 6);
    clearButton.setBounds(header.removeFromRight(64));
    header.removeFromRight(6);
    copyButton.setBounds(header.removeFromRight(94));
    statusArea = header.withTrimmedLeft(62).withTrimmedRight(8);
    table.setBounds(area.reduced(6, 0).withTrimmedBottom(6));

    meterArea = bottom.removeFromLeft(200);
    bottom.removeFromLeft(gapSize);
    stereo.setBounds(bottom.removeFromLeft(juce::jmin(330, bottom.getWidth() * 31 / 100)));
    bottom.removeFromLeft(gapSize);
    adviceCard = bottom.removeFromRight(bottom.getWidth() / 2);
    bottom.removeFromRight(gapSize);
    auto tabs = bottom.removeFromTop(26);
    for (auto& b : detailButtons)
        b.setBounds(tabs.removeFromLeft((bottom.getWidth() + 6) / 3).withTrimmedRight(6));
    bottom.removeFromTop(6);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &spectrum, &spectrogram, &history })
        c->setBounds(bottom);
    auto advice = adviceCard.reduced(10);
    auto buttons = advice.removeFromTop(26);
    askButton.setBounds(buttons.removeFromLeft(124));
    buttons.removeFromLeft(6);
    aiSettingsButton.setBounds(buttons.removeFromLeft(90));
    advice.removeFromTop(6);
    adviceText.setBounds(advice);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &aiSettings, &help, &splitPanel, &advanced })
        c->setBounds(getLocalBounds());
}

//==============================================================================
int LoudnalyzerEditor::getNumRows() { return view == nullptr ? 0 : (int) view->album.tracks.size(); }

void LoudnalyzerEditor::paintRowBackground(juce::Graphics& g, int row, int w, int h, bool)
{
    g.setColour(lineColour.withAlpha(0.6f));
    g.fillRect(0, h - 1, w, 1);
    if (row == selected)
    {
        g.setColour(cyan.withAlpha(0.09f));
        g.fillRoundedRectangle(0.0f, 1.0f, (float) w, (float) h - 2.0f, 5.0f);
        g.setColour(cyan);
        g.fillRoundedRectangle(0.0f, 7.0f, 3.0f, (float) h - 14.0f, 1.5f);
    }
}

void LoudnalyzerEditor::paintCell(juce::Graphics& g, int row, int column, int w, int h, bool)
{
    if (! juce::isPositiveAndBelow(row, getNumRows()))
        return;
    const auto& p = view->album.tracks[(size_t) row];
    const auto& r = view->results[(size_t) row];
    const auto ceilingDb = view->album.plan.ceilingDb;

    juce::String s;
    auto colour = text;
    auto bold = false;
    switch (column)
    {
        case number:      s = juce::String(row + 1); bold = true; break;
        case start:       s = formatTime(p.stats.start); colour = dim; break;
        case length:      s = formatTime(p.stats.end - p.stats.start); colour = dim; break;
        case lufs:        s = level(p.stats.lufs); break;
        case range:       s = juce::String(p.stats.range, 1); break;
        case peak:        s = level(p.stats.truePeakDb); break;
        case correlation: s = fixed(p.stats.correlation, 2); colour = p.stats.correlation < -0.05f ? amber : text; break;
        case width:       s = p.stats.widthDb <= -60.0f ? juce::String("mono") : fixed(p.stats.widthDb, 1); break;
        case balance:
            s = fixed(std::abs(p.stats.balanceDb), 1);
            if (s != "0.0")
                s = (p.stats.balanceDb > 0.0f ? "L " : "R ") + s;
            colour = std::abs(p.stats.balanceDb) > 1.5f ? amber : text;
            break;
        case gain:
            s = signedNumber(p.gainDb) + " dB";
            colour = amber;
            bold = true;
            break;
        case result:
            s = level(r.lufs);
            colour = std::abs(r.lufs - view->album.usedTarget - p.trimDb) <= 1.0f ? cyan : amber;
            break;
        case resultPeak:
            s = level(r.truePeakDb);
            colour = r.truePeakDb > ceilingDb + 0.1f ? red : text;
            break;
        case recommendation:
        {
            const auto& list = hasNotes(row) ? view->notes.tracks[(size_t) row] : p.advice;
            s = (hasNotes(row) ? "AI: " : "") + list.front().action;
            if (list.size() > 1)
                s << "  (+" << (int) list.size() - 1 << ")";
            colour = list.front().priority == Priority::high ? amber : list.front().priority == Priority::medium ? text : dim;
            break;
        }
        default: break;
    }
    g.setColour(colour);
    g.setFont(uiFont(bold ? 13.5f : 13.0f, bold));
    g.drawText(s, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
}

juce::Component* LoudnalyzerEditor::refreshComponentForCell(int row, int column, bool, juce::Component* existing)
{
    if (column != trim || ! juce::isPositiveAndBelow(row, getNumRows()))
    {
        delete existing;
        return nullptr;
    }
    auto* slider = static_cast<TrimSlider*>(existing);
    if (slider == nullptr)
    {
        slider = new TrimSlider();
        slider->onValueChange = [this, slider]
        {
            if (juce::isPositiveAndBelow(slider->row, getNumRows()))
                processor.setTrim(view->album.tracks[(size_t) slider->row].stats, (float) slider->getValue());
        };
    }
    slider->row = row;
    if (! slider->isMouseButtonDown())
        slider->setValue(view->album.tracks[(size_t) row].trimDb, juce::dontSendNotification);
    return slider;
}

void LoudnalyzerEditor::selectedRowsChanged(int row)
{
    if (row >= 0)
        selected = row;
    table.repaint();
}

void LoudnalyzerEditor::cellClicked(int row, int, const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu() || ! juce::isPositiveAndBelow(row, getNumRows()))
        return;

    // The tracks can change while the menu is open, so keep the one that was clicked.
    const auto stats = view->album.tracks[(size_t) row].stats;
    const auto joined = std::any_of(view->joins.begin(), view->joins.end(), [&](double t) { return t > stats.start && t < stats.end; });
    juce::PopupMenu menu;
    menu.addItem(1, "Join with next track (the silence belongs to the song)", row + 1 < getNumRows());
    menu.addItem(2, "Split again", joined);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&table).withMousePosition(),
                       [safe = juce::Component::SafePointer<LoudnalyzerEditor>(this), stats](int choice)
                       {
                           if (safe == nullptr)
                               return;
                           if (choice == 1) safe->processor.joinWithNext(stats);
                           if (choice == 2) safe->processor.splitAgain(stats);
                       });
}

juce::String LoudnalyzerEditor::getCellTooltip(int row, int column)
{
    if (! juce::isPositiveAndBelow(row, getNumRows()))
        return {};
    const auto& p = view->album.tracks[(size_t) row];
    if (column == recommendation)
        return "Click the row to read everything about this track";
    if (column == start)
        return "Place on the DAW timeline. Times in the recommendations count from the start of the track.";
    if (column == width)
        return "Sides against the middle, in dB. Nearer to 0 is wider, above 0 cancels in mono.";
    if (column == balance)
        return "The louder side, and by how many dB.";
    if (column == gain)
        return "Up to " + signedNumber(p.maxGainDb) + " dB fits under the ceiling.\nExpected: " + juce::String(p.expectedLufs, 1)
             + " LUFS.\nFilters and compression take " + juce::String(p.lossDb, 1) + " dB, made up in this gain.";
    return "Right-click to join or split tracks";
}
