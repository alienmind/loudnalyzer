#include "PluginEditor.h"
#include "PdfReport.h"
#include <algorithm>
#include <numeric>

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

    enum Column { number = 1, start, length, lufs, range, peak, correlation, gain, trim, result, resultPeak, recommendation, width, balance, title };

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

    /** A click works on the row, as in the other cells. A double click edits. */
    class TitleLabel : public juce::Label
    {
    public:
        TitleLabel()
        {
            setEditable(false, true);
            setFont(uiFont(13.0f));
            setMinimumHorizontalScale(1.0f);
            setTooltip("Double-click to type the title of this song. The split files use it too.");
        }
        void mouseDown(const juce::MouseEvent& e) override { onClick(row, e); }
        std::function<void(int, const juce::MouseEvent&)> onClick;
        int row = 0;
    };
}

//==============================================================================
AlbumOverview::AlbumOverview()
{
    detailToggle.setTooltip("Draws every pixel: the loudest moments (light), the average (solid) and where the gain puts the\n"
                            "loudest (amber line), with scales. Off draws simple bars. The measurements are the same.");
    addAndMakeVisible(detailToggle);

    recordToggle.setTooltip("Keeps a copy of the sound while you Listen. With it, 2 Correct the sound can play original against corrected,\n"
                            "and Export as split tracks can write the files.\n"
                            "About 1 GB per hour, in a temporary file on this computer. It is deleted when you switch this off,\n"
                            "press Reset measurement, or close the project.");
    addAndMakeVisible(recordToggle);
    playButton.setTooltip("Plays the selected song here, while the DAW is stopped. Click the graph to play from any place.");
    originalButton.setTooltip("The sound as it came in.");
    correctedButton.setTooltip("The sound as Correct the sound would export it, with the settings of this moment.");
    differenceButton.setTooltip("Only what the correction changes in the sound: B without A. Hear what the compressors take away and what Mono repair\n"
                                "or Tone match add. Silence means that only the gain works here. The low and high cut are not part of it.");
    monoButton.setTooltip("Plays A, B or C as a mono speaker does, like many phones and small speakers. What gets much quieter now cancels between left\n"
                          "and right. Compare A and B here to hear what Mono repair does. The export stays stereo.");
    sameToggle.setTooltip("Off: you hear the real difference, volume included.\nOn: both play equally loud, so you hear only what the compression does to the tone.\nThe export does not change.");
    for (juce::Button* b : std::initializer_list<juce::Button*> { &playButton, &originalButton, &correctedButton, &differenceButton, &monoButton, &sameToggle })
        addChildComponent(b);

    inButton.setTooltip("Zooms in. The mouse wheel does it too, at the mouse. Shift and the wheel move sideways.");
    outButton.setTooltip("Zooms out.");
    allButton.setTooltip("Shows the whole album again.");
    inButton.onClick = [this] { zoom(0.5, middleOfZoom()); };
    outButton.onClick = [this] { zoom(2.0, middleOfZoom()); };
    allButton.onClick = [this] { showAll(); };
    for (auto* b : { &outButton, &inButton, &allButton })
        addAndMakeVisible(b);
    setZoom({});
}

//==============================================================================
/** An empty range is the whole album. */
void AlbumOverview::setZoom(juce::Range<double> range)
{
    constexpr double shortest = 5.0;
    isZoomed = ! range.isEmpty() && range.getLength() < all.getLength() * 0.999;
    shown = isZoomed ? all.constrainRange(range.withLength(juce::jmax(shortest, range.getLength()))) : all;
    outButton.setEnabled(isZoomed);
    allButton.setEnabled(isZoomed);
    inButton.setEnabled(shown.getLength() > shortest * 1.001);
    repaint();
}

void AlbumOverview::showAll()
{
    marked = {};
    setZoom({});
}

void AlbumOverview::showPlace(double from, double to)
{
    marked = { from, juce::jmax(from, to) + 1.0 };   // times in a text are cut to whole seconds
    const auto length = juce::jlimit(30.0, 300.0, marked.getLength() * 6.0);
    if (shown.getLength() > length * 1.5 || ! shown.contains(marked))
        setZoom(juce::Range<double>::withStartAndLength(marked.getStart() + marked.getLength() * 0.5 - length * 0.5, length));
    repaint();
}

void AlbumOverview::zoom(double factor, double around)
{
    const auto length = juce::jlimit(5.0, all.getLength(), shown.getLength() * factor);
    const auto place = (around - shown.getStart()) / shown.getLength();
    setZoom(juce::Range<double>::withStartAndLength(around - place * length, length));
}

/** The buttons zoom at what plays, else at the selected song, else in the middle. */
double AlbumOverview::middleOfZoom() const
{
    const auto playing = player.playing ? player.seconds : seconds;
    if (shown.contains(playing) && playing > all.getStart())
        return playing;
    if (view != nullptr && juce::isPositiveAndBelow(selected, (int) view->album.tracks.size()))
    {
        const auto& t = view->album.tracks[(size_t) selected].stats;
        if (const auto visible = shown.getIntersectionWith({ t.start, t.end }); ! visible.isEmpty())
            return visible.getStart() + visible.getLength() * 0.5;
    }
    return shown.getStart() + shown.getLength() * 0.5;
}

void AlbumOverview::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (view == nullptr || view->album.tracks.empty())
        return;
    const auto sideways = e.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY);
    const auto delta = std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? -wheel.deltaX : wheel.deltaY * (wheel.isReversed ? -1.0f : 1.0f);
    if (! sideways)
        zoom(std::pow(2.0, -2.0 * delta), juce::jlimit(shown.getStart(), shown.getEnd(), timeAt(e.position.x)));
    else if (isZoomed)
        setZoom(shown - delta * 0.5 * shown.getLength());
}

/** Turns the page when what plays runs out of the picture, but not when the user looks at another place. */
void AlbumOverview::follow(double from, double to)
{
    if (isZoomed && to > from && shown.contains(from) && ! shown.contains(to) && all.contains(to))
        setZoom(shown.movedToStartAt(to - shown.getLength() * 0.05));
}

void AlbumOverview::resized()
{
    auto row = getLocalBounds().reduced(12, 0).withTrimmedTop(5).withHeight(24);
    detailToggle.setBounds(row.removeFromRight(78).reduced(0, 3));
    row.removeFromRight(8);
    const auto beside = row.removeFromRight(84);
    recordToggle.setBounds(beside.reduced(0, 3));
    soundCardButton.setBounds(beside.reduced(0, 1));
    row.removeFromRight(12);
    allButton.setBounds(row.removeFromRight(38).reduced(0, 2));
    row.removeFromRight(4);
    inButton.setBounds(row.removeFromRight(26).reduced(0, 2));
    row.removeFromRight(4);
    outButton.setBounds(row.removeFromRight(26).reduced(0, 2));
    row.removeFromLeft(64);
    playButton.setBounds(row.removeFromLeft(58));
    row.removeFromLeft(10);
    originalButton.setBounds(row.removeFromLeft(88));
    row.removeFromLeft(4);
    correctedButton.setBounds(row.removeFromLeft(100));
    row.removeFromLeft(4);
    differenceButton.setBounds(row.removeFromLeft(100));
    row.removeFromLeft(8);
    monoButton.setBounds(row.removeFromLeft(54));
    row.removeFromLeft(12);
    // In a narrow window the text about what plays needs the room.
    const auto narrow = row.getWidth() < 330;
    sameToggle.setButtonText(narrow ? "Match" : "Match volume");
    sameToggle.setBounds(row.removeFromLeft(narrow ? 84 : 130).reduced(0, 3));
    infoArea = row.withTrimmedLeft(12).withTrimmedRight(12);
}

void AlbumOverview::useFiles()
{
    files = true;
    recordToggle.setVisible(false);
    playButton.setTooltip("Plays the selected song. Click the graph to play from any place.");
    soundCardButton.setTooltip("Which sound card plays it.");
    addAndMakeVisible(soundCardButton);
}

void AlbumOverview::setPlayer(const PlayerState& state)
{
    if (state == player)
        return;
    if (player.playing && state.playing)
        follow(player.seconds, state.seconds);
    player = state;
    recordToggle.setToggleState(player.recording, juce::dontSendNotification);
    for (juce::Button* b : std::initializer_list<juce::Button*> { &playButton, &originalButton, &correctedButton, &differenceButton, &monoButton, &sameToggle })
        b->setVisible(player.shown);
    playButton.setButtonText(player.playing ? "Stop" : "Play");
    playButton.setEnabled(player.playing || player.canPlay);
    correctedButton.setToggleState(player.corrected && ! player.difference, juce::dontSendNotification);
    originalButton.setToggleState(! player.corrected && ! player.difference, juce::dontSendNotification);
    monoButton.setToggleState(player.mono, juce::dontSendNotification);
    differenceButton.setToggleState(player.difference, juce::dontSendNotification);
    repaint();
}

juce::Range<double> AlbumOverview::songRange(const AlbumView& v)
{
    if (v.album.tracks.empty())
        return { 0.0, 60.0 };
    const auto from = v.album.tracks.front().stats.start;
    const auto length = juce::jmax(60.0, v.album.tracks.back().stats.end - from);
    return { juce::jmax(0.0, from - length * 0.01), from + length * 1.01 };
}

void AlbumOverview::update(std::shared_ptr<const AlbumView> v, double playSeconds, float target, int selectedTrack)
{
    if (v == view && playSeconds == seconds && target == targetLufs && selectedTrack == selected)
        return;
    view = std::move(v);
    if (! marked.isEmpty() && view->album.plan.trackAt(marked.getStart()) != selectedTrack)
        marked = {};
    all = songRange(*view);
    setZoom(isZoomed ? shown : juce::Range<double>());
    follow(seconds, playSeconds);
    seconds = playSeconds;
    targetLufs = target;
    selected = selectedTrack;
    repaint();
}

juce::Rectangle<float> AlbumOverview::plotArea() const
{
    const auto area = getLocalBounds().toFloat().reduced(edge, 0.0f).withTrimmedTop(player.shown ? 34.0f : 28.0f).withTrimmedBottom(8.0f);
    return area.withTrimmedLeft(24.0f).withTrimmedBottom(24.0f);   // the two rows of times, and their names
}

float AlbumOverview::xOf(double time) const
{
    const auto area = plotArea();
    return area.getX() + (float) ((time - shown.getStart()) / shown.getLength()) * area.getWidth();
}

double AlbumOverview::timeAt(float x) const
{
    const auto area = plotArea();
    return shown.getStart() + (x - area.getX()) / juce::jmax(1.0f, area.getWidth()) * shown.getLength();
}

float AlbumOverview::yOf(float db) const
{
    const auto area = plotArea();
    return juce::jmap(juce::jlimit(-50.0f, -4.0f, db), -50.0f, -4.0f, area.getBottom(), area.getY() + 20.0f);
}

/** Bars like those of the logo. Cyan is the song, amber is what the gain adds or takes away. */
void AlbumOverview::paintBars(juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto& tracks = view->album.tracks;
    const auto& loudness = view->loudness;
    constexpr float step = 5.0f, thickness = 3.0f;
    for (auto x = area.getX(); x + thickness <= area.getRight(); x += step)
    {
        const auto from = (size_t) (timeAt(x) / frameSeconds);
        const auto to = juce::jmax(from + 1, (size_t) (timeAt(x + step) / frameSeconds));
        if (from >= loudness.size())
            break;
        const auto last = loudness.begin() + (std::ptrdiff_t) juce::jmin(to, loudness.size());
        const auto at = std::max_element(loudness.begin() + (std::ptrdiff_t) from, last);
        const auto loudest = *at;
        if (loudest <= -50.0f)
            continue;
        // Between two songs a bar shows one of them, with the gain of that one.
        const auto track = view->album.plan.trackAt((double) (at - loudness.begin()) * frameSeconds);
        const auto change = track >= 0 ? tracks[(size_t) track].gainDb : 0.0f;
        const auto strength = strengthOf(track);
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
}

void AlbumOverview::paintDetail(juce::Graphics& g, juce::Rectangle<float> area) const
{
    g.setFont(uiFont(10.0f));
    for (auto db = -40; db <= -10; db += 10)
    {
        const auto y = yOf((float) db);
        g.setColour(lineColour);
        g.fillRect(area.getX(), y - 0.5f, area.getWidth(), 1.0f);
        g.setColour(dim);
        g.drawText(juce::String(db), juce::Rectangle<float>(area.getX() - 30.0f, y - 7.0f, 25.0f, 14.0f), juce::Justification::centredRight, false);
    }

    // One column per pixel of the screen, not of the layout: they differ on a scaled display.
    const auto& tracks = view->album.tracks;
    const auto& loudness = view->loudness;
    const auto step = 1.0f / juce::jmax(1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto columns = (int) (area.getWidth() / step);
    for (int c = 0; c < columns; ++c)
    {
        const auto x = area.getX() + (float) c * step;
        const auto from = (size_t) (timeAt(x) / frameSeconds);
        const auto to = juce::jmin(loudness.size(), juce::jmax(from + 1, (size_t) (timeAt(x + step) / frameSeconds)));
        if (from >= to)
            continue;
        const auto first = loudness.begin() + (std::ptrdiff_t) from, last = loudness.begin() + (std::ptrdiff_t) to;
        const auto at = std::max_element(first, last);
        const auto loudest = *at;
        const auto sum = std::accumulate(first, last, 0.0, [](double total, float db) { return total + dbToPower(db); });
        if (loudest <= -50.0f)
            continue;
        const auto track = view->album.plan.trackAt((double) (at - loudness.begin()) * frameSeconds);
        const auto change = track >= 0 ? tracks[(size_t) track].gainDb : 0.0f;
        const auto strength = strengthOf(track);
        const auto top = yOf(loudest), middle = yOf(powerToDb(sum / (double) (to - from))), then = yOf(loudest + change);
        g.setColour(cyan.withAlpha(0.4f * strength));
        g.fillRect(x, top, step, middle - top);
        g.setColour(cyan.withAlpha(0.85f * strength));
        g.fillRect(x, middle, step, area.getBottom() - middle);
        g.setColour(amber.withAlpha(0.15f * strength));
        g.fillRect(x, juce::jmin(top, then), step, std::abs(then - top));
        g.setColour(amber.withAlpha(strength));
        g.fillRect(x, then - 0.75f, step, 1.5f);
    }
}

/** Two rows: the time inside each song, and the time on the timeline of the DAW. */
void AlbumOverview::paintTimes(juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto songRow = area.withY(area.getBottom() + 3.0f).withHeight(11.0f), dawRow = songRow.translated(0.0f, 11.0f);
    g.setFont(uiFont(9.0f, true));
    g.setColour(faint);
    g.drawText("SONG", songRow.withX(4.0f).withWidth(30.0f), juce::Justification::centredLeft, false);
    if (! view->exact)
        g.drawText(files ? "FILE" : "DAW", dawRow.withX(4.0f).withWidth(30.0f), juce::Justification::centredLeft, false);

    auto every = 3600.0;
    for (const auto step : { 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1200.0, 1800.0 })
        if (step / shown.getLength() * area.getWidth() >= 60.0)
        {
            every = step;
            break;
        }
    g.setFont(uiFont(10.0f));
    const auto label = [&](double t, double said, juce::Rectangle<float> row, float& used)
    {
        const auto place = row.withWidth(40.0f).withCentre({ xOf(t), row.getCentreY() });
        if (! shown.contains(t) || place.getX() < used || place.getRight() > (float) getWidth() - 2.0f)
            return;
        used = place.getRight();
        g.drawText(formatTime(said), place, juce::Justification::centred, false);
    };
    auto used = 24.0f;
    g.setColour(dim);
    for (auto t = std::ceil(shown.getStart() / every) * every; ! view->exact && t < shown.getEnd(); t += every)
        label(t, t, dawRow, used);
    used = 24.0f;
    for (size_t i = 0; i < view->album.tracks.size(); ++i)
    {
        const auto& s = view->album.tracks[i].stats;
        for (auto t = 0.0; s.start + t < s.end; t += every)
        {
            g.setColour(lineColour);
            if (shown.contains(s.start + t))
                g.fillRect(xOf(s.start + t), area.getBottom(), 1.0f, 3.0f);
            g.setColour((int) i == selected ? cyan : dim);
            label(s.start + t, t, songRow, used);
        }
    }

    const auto track = hovered >= 0.0 ? view->album.plan.trackAt(hovered) : -1;
    if (track < 0)
        return;
    const auto x = xOf(hovered);
    const auto start = view->album.tracks[(size_t) track].stats.start;
    const auto tag = juce::Rectangle<float>(158.0f, 18.0f).withCentre({ juce::jlimit(area.getX() + 79.0f, juce::jmax(area.getX() + 79.0f, area.getRight() - 79.0f), x), area.getBottom() - 12.0f });
    g.setColour(text.withAlpha(0.35f));
    g.fillRect(x, area.getY(), 1.0f, area.getHeight());
    g.setColour(raised);
    g.fillRoundedRectangle(tag, 4.0f);
    g.setColour(text);
    g.setFont(ui::font(10.5f, Weight::semiBold));
    g.drawText("Track " + juce::String(track + 1) + "  " + formatTime(hovered - start) + (view->exact ? juce::String() : (files ? "   FILE " : "   DAW ") + formatTime(hovered)), tag, juce::Justification::centred, false);
}

void AlbumOverview::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    drawCard(g, bounds);
    drawTitle(g, "Album", bounds.reduced(12.0f, 0.0f).withTrimmedTop(8.0f).withHeight(18.0f));
    if (player.info.isNotEmpty())
    {
        g.setColour(dim);
        g.setFont(uiFont(12.0f));
        g.drawFittedText(player.info, player.shown ? infoArea.expanded(0, 4) : infoArea.withLeft(82), juce::Justification::centredLeft, 2, 0.85f);
    }
    const auto area = plotArea();
    if (view == nullptr || view->album.tracks.empty())
    {
        auto middle = bounds.withSizeKeepingCentre(520.0f, 84.0f);
        drawLogo(g, middle.removeFromLeft(84.0f), false, 0.55f);
        middle.removeFromLeft(20.0f);
        g.setColour(text);
        g.setFont(ui::font(16.0f, Weight::semiBold));
        g.drawText(files ? "Drop your album or song here" : "Play your album or song from start to end", middle.removeFromTop(42.0f), juce::Justification::bottomLeft);
        g.setColour(dim);
        g.setFont(uiFont(13.0f));
        g.drawText(files ? "One WAV, AIFF or FLAC per song, or one with the whole album." : "Choose 1 Listen. Each song shows up here when it is heard.", middle.withTrimmedTop(4.0f), juce::Justification::topLeft);
        return;
    }

    if (detailToggle.getToggleState())
        paintDetail(g, area);
    else
        paintBars(g, area);

    if (const auto part = shown.getIntersectionWith(marked); ! marked.isEmpty() && ! part.isEmpty())
    {
        const auto place = juce::Rectangle<float>::leftTopRightBottom(xOf(part.getStart()), area.getY() + 20.0f, xOf(part.getEnd()), area.getBottom());
        g.setColour(text.withAlpha(0.16f));
        g.fillRect(place);
        g.setColour(text.withAlpha(0.7f));
        g.drawRect(place, 1.0f);
    }
    paintTimes(g, area);

    // The shared target line.
    const auto y = yOf(targetLufs);
    g.setColour(text.withAlpha(0.85f));
    g.fillRect(area.getX(), y - 0.5f, bounds.getRight() - 1.0f - area.getX(), 1.0f);
    const auto tag = juce::Rectangle<float>(74.0f, 17.0f).withRightX(bounds.getRight() - 8.0f).withY(y - 8.5f);
    g.setColour(raised);
    g.fillRoundedRectangle(tag, 4.0f);
    g.setColour(text);
    g.setFont(ui::font(10.5f, Weight::semiBold));
    g.drawText(juce::String(targetLufs, 1) + " LUFS", tag, juce::Justification::centred, false);

    const auto& tracks = view->album.tracks;
    auto labelsEnd = 0.0f;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];
        if (t.stats.end <= shown.getStart() || t.stats.start >= shown.getEnd())
            continue;
        const auto isSelected = (int) i == selected;
        const auto left = juce::jmax(area.getX(), xOf(t.stats.start));
        const juce::Rectangle<float> r(left, area.getY(), juce::jmax(8.0f, juce::jmin(area.getRight(), xOf(t.stats.end)) - left), area.getHeight() + 2.0f);
        if (isSelected)
            drawBrackets(g, r.expanded(5.0f, 0.0f), text);
        const auto name = juce::String((int) i + 1);
        auto label = r.withHeight(20.0f).withTrimmedLeft(8.0f);
        const auto number = label.withWidth((float) name.length() * 8.0f + 6.0f);
        if (number.getX() < labelsEnd)
            continue;
        labelsEnd = number.getRight();
        g.setFont(ui::font(12.0f, Weight::bold));
        g.setColour(isSelected ? text : dim);
        g.drawText(name, number, juce::Justification::centredLeft, false);
        label.removeFromLeft(number.getWidth());
        g.setColour(amber.withAlpha(isSelected ? 1.0f : 0.7f));
        if (label.getWidth() > 34.0f)
            g.drawText(signedNumber(t.gainDb) + (label.getWidth() > 56.0f ? " dB" : ""), label, juce::Justification::centredLeft, false);
    }

    if (isZoomed)   // which part of the album this is
    {
        const auto place = [&](double t) { return area.getX() + (float) ((t - all.getStart()) / all.getLength()) * area.getWidth(); };
        const auto y3 = bounds.getBottom() - 5.0f;
        g.setColour(lineColour);
        g.fillRoundedRectangle(area.getX(), y3, area.getWidth(), 3.0f, 1.5f);
        g.setColour(dim);
        g.fillRoundedRectangle(place(shown.getStart()), y3, juce::jmax(6.0f, place(shown.getEnd()) - place(shown.getStart())), 3.0f, 1.5f);
    }

    if (player.playing && shown.contains(player.seconds))
    {
        const auto x = xOf(player.seconds);
        g.setColour(player.corrected ? amber : cyan);
        g.fillRoundedRectangle(x - 1.5f, area.getY() + 20.0f, 3.0f, area.getHeight() - 20.0f, 1.5f);
        juce::Path head;
        head.addTriangle(x - 7.0f, area.getY() + 20.0f, x + 7.0f, area.getY() + 20.0f, x, area.getY() + 30.0f);   // under the labels
        g.fillPath(head);
    }
    else if (shown.contains(seconds))
    {
        g.setColour(text);
        g.fillRoundedRectangle(xOf(seconds) - 1.0f, area.getY(), 2.0f, area.getHeight(), 1.0f);
    }
}

void AlbumOverview::mouseDown(const juce::MouseEvent& e)
{
    if (view == nullptr || onClick == nullptr || ! plotArea().expanded(edge, 8.0f).contains(e.position))
        return;
    const auto time = timeAt(e.position.x);
    const auto track = view->album.plan.trackAt(time);
    marked = {};
    if (track >= 0)
        onClick(track, time);
}

void AlbumOverview::mouseMove(const juce::MouseEvent& e)
{
    hovered = view != nullptr && plotArea().contains(e.position) ? timeAt(e.position.x) : -1.0;
    repaint();
}

void AlbumOverview::mouseExit(const juce::MouseEvent&)
{
    hovered = -1.0;
    repaint();
}

//==============================================================================
const TimeLink* AdviceText::linkAt(juce::Point<int> place) const
{
    for (const auto& l : links)
        if (getTextBounds({ l.first, l.last }).containsPoint(place))
            return &l;
    return nullptr;
}

void AdviceText::mouseMove(const juce::MouseEvent& e)
{
    setMouseCursor(linkAt(e.getPosition()) != nullptr ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::IBeamCursor);
}

void AdviceText::mouseUp(const juce::MouseEvent& e)
{
    juce::TextEditor::mouseUp(e);
    if (e.mods.isPopupMenu() || e.mouseWasDraggedSinceMouseDown() || onPlace == nullptr)
        return;
    if (const auto* link = linkAt(e.getPosition()))
        onPlace(link->from, link->to);
}

//==============================================================================
SpectrumPanel::SpectrumPanel()
{
    setTooltip("Blue line: the selected song. Grey: the album. Filled: what plays now.\n"
               "Dashed: how the ear hears (equal loudness curve, Fletcher-Munson, ISO 226 at 80 phon).\n"
               "Every point of it sounds as loud as the song's level at 1 kHz. The ear needs much more bass, and\n"
               "is sharpest near 3 kHz. It is measured with single tones, so for music take it as a guide, not a target.");
}

void SpectrumPanel::update(std::shared_ptr<const AlbumView> v, int selectedTrack, bool isMultiband, const LoudnalyzerProcessor& p)
{
    std::array<float, numBands> newReduction {};
    for (int b = 0; b < numBands; ++b)
        newReduction[(size_t) b] = p.getBandReduction(b);
    // The first three seconds have no short term level yet.
    const auto shortTerm = p.live.shortTerm.load(), loudness = shortTerm > silenceDb ? shortTerm : p.live.momentary.load();
    const auto hears = p.isHeard() && loudness > -60.0f;
    if (v == view && selectedTrack == selected && isMultiband == multiband && newReduction == reduction && ! hears && ! hearsSomething)
        return;
    hearsSomething = hears;
    for (size_t b = 0; b < numThirds; ++b)
        now[b] += 0.4f * (juce::jmax(-80.0f, powerToDb(p.live.thirds[b]) - loudness) - now[b]);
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
    g.drawText(view != nullptr && view->album.single ? "Song, ear (dashed)" : "Song, album (grey), ear (dashed)", header, juce::Justification::centredLeft);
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
    {
        // Runs off the top in the bass, so it is clipped and not flattened like the others.
        const auto at1k = powerToDb(p.stats.spectrum[17]) - p.stats.lufs;
        juce::Path ear, dashed;
        for (size_t i = 0; i < equalLoudnessDb.size(); ++i)
        {
            const juce::Point<float> point(xOf(thirdCentre((int) i)),
                                           juce::jmap(at1k + equalLoudnessDb[i], -60.0f, 6.0f, area.getBottom(), area.getY()));
            if (i == 0) ear.startNewSubPath(point);
            else        ear.lineTo(point);
        }
        const float dashes[] { 5.0f, 4.0f };
        juce::PathStrokeType(1.3f, juce::PathStrokeType::curved).createDashedStroke(dashed, ear, dashes, 2);
        const juce::Graphics::ScopedSaveState saved(g);
        g.reduceClipRegion(area.withTrimmedTop(multiband ? 15.0f : 0.0f).toNearestInt());
        g.setColour(text.withAlpha(0.75f));
        g.fillPath(dashed);
    }
    if (! view->album.single)
        draw([&](size_t i) { return view->album.spectrumDb[i]; }, dim, 1.5f);
    draw([&](size_t i) { return powerToDb(p.stats.spectrum[i]) - p.stats.lufs; }, cyan, 2.0f);
}

//==============================================================================
namespace
{
    struct AiService { const char* name; const char* url; };
    constexpr AiService aiServices[] = {
        { "Google Gemini", "https://generativelanguage.googleapis.com/v1beta/openai" },
        { "OpenAI", "https://api.openai.com/v1" },
        { "OpenRouter", "https://openrouter.ai/api/v1" },
        { "Ollama on this computer", "http://localhost:11434/v1" },
    };
}

/** Shows the service the address belongs to. */
void AiSettingsPanel::showService()
{
    auto id = (int) std::size(aiServices) + 1;
    for (int i = 0; i < (int) std::size(aiServices); ++i)
        if (url.getText().trim().trimCharactersAtEnd("/") == aiServices[i].url)
            id = i + 1;
    service.setSelectedId(id, juce::dontSendNotification);
}

AiSettingsPanel::AiSettingsPanel()
{
    for (int i = 0; i < (int) std::size(aiServices); ++i)
        service.addItem(aiServices[i].name, i + 1);
    service.addItem("Other", (int) std::size(aiServices) + 1);
    service.setTooltip("Where your key comes from. Fills in the address.");
    service.onChange = [this]
    {
        const auto i = service.getSelectedId() - 1;
        if (! juce::isPositiveAndBelow(i, (int) std::size(aiServices)))
            return;
        url.setText(aiServices[i].url, false);
        model.clear(juce::dontSendNotification);
        status.setText({}, juce::dontSendNotification);
    };
    url.onTextChange = [this] { showService(); };
    addAndMakeVisible(service);
    for (auto* l : { &serviceLabel, &urlLabel, &keyLabel, &modelLabel, &status })
    {
        l->setFont(uiFont(13.0f));
        l->setColour(juce::Label::textColourId, dim);
        addAndMakeVisible(l);
    }
    url.setTooltip("OpenAI, or any service that speaks its chat API: Gemini, OpenRouter, or a local server on http://localhost.");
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
    showService();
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

static juce::Rectangle<int> aiCard(juce::Rectangle<int> window) { return window.withSizeKeepingCentre(620, 376); }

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
    service.setBounds(row(serviceLabel));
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
LoudnalyzerEditor::LoudnalyzerEditor(LoudnalyzerProcessor& p) : AudioProcessorEditor(&p), processor(p), files(p.usesFiles())
{
    setLookAndFeel(&look);

    measureButton.setTooltip("Measures the album and leaves the sound as it is. Play it from start to end.");
    applyButton.setTooltip("Changes the sound that passes through: each track gets its gain. Leave this on and export from your DAW.\n"
                           "Your clips and faders stay as they are. Playing it all fills in the Result columns.");
    splitButton.setTooltip("Writes one corrected WAV per track, from the recorded sound. No export from the DAW is needed.\n"
                           "To use it, switch on Record and play or export the album once in 1 Listen.");
    clearButton.setTooltip("Forgets the old measurement and starts again: everything measured, the trims, the joins and the recording.\n"
                           "Your options and your takes stay.");
    copyButton.setTooltip("Copies everything as text: the table, all recommendations of every track, and what the AI engineer says about the\n"
                          "whole album. Ready to paste into a spreadsheet or a message.");
    measureButton.onClick = [this] { setMode(0); };
    applyButton.onClick = [this] { setMode(1); };
    clearButton.onClick = [this] { processor.clearAlbum(); };
    copyButton.onClick = [this] { juce::SystemClipboard::copyTextToClipboard(processor.getReport()); };
    pdfButton.setTooltip("Saves everything as a PDF to read, print or send: the table, all recommendations, and for each track its loudness and\n"
                         "spectrum with the places they are about.");
    pdfButton.onClick = [this] { savePdf(); };
    for (juce::Button* b : std::initializer_list<juce::Button*> { &measureButton, &applyButton, &clearButton, &copyButton, &pdfButton, &splitButton, &advancedButton })
        addAndMakeVisible(b);
    advancedButton.setTooltip("Ratios, times and limits of Multiband, Glue, Peak control, Upward compression, the gains and the split files.");
    advancedButton.onClick = [this] { advanced.open(); };
    splitButton.onClick = [this] { splitPanel.open(); };
    splitButton.setColour(juce::TextButton::buttonColourId, green);
    splitButton.setColour(juce::TextButton::textColourOffId, background);
    clearButton.setColour(juce::TextButton::buttonColourId, red);
    clearButton.setColour(juce::TextButton::textColourOffId, juce::Colours::white);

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
    setUpToggle(upwardToggle, P::upwardId, "Upward compression, for tracks whose peaks hit the ceiling before the track is loud enough: lifts everything under the peaks,\n"
                                           "by 3 dB at most, and leaves the peaks where they are. The track gets louder and a little denser.\n"
                                           "Tracks that reach the target are not touched. Fine tuning is in Advanced.");
    setUpToggle(peakToggle, P::peakId, "Peak control, for tracks that a few peaks keep short of the target: raises them further and lets the limiter\n"
                                       "take those peaks off, by 3 dB at most. Nothing goes over the ceiling. Tracks that reach the target are\n"
                                       "not touched. With Upward compression on too, Peak control goes first. Fine tuning is in Advanced.");
    setUpToggle(edgeToggle, P::edgeId, "Removes rumble and the top end nobody misses.");
    setUpToggle(multibandToggle, P::multibandId, "Gentle 4 band compression. The bands come from the album's spectrum. A track gets more of it\n"
                                                 "in the bands where it stands out from the rest of the album.");

    setUpToggle(glueToggle, P::glueId, "One slow, gentle compressor over the whole sound, set for each song. Together with Multiband it\n"
                                       "stays within Max compression. Leave it off when a glue compressor already sits before Loudnalyzer.");

    setUpToggle(monoToggle, P::monoId, "For songs where left and right cancel on a mono speaker: puts part of the sides into the middle, turned so that it\n"
                                       "cannot cancel, only in the bands that need it. They get a little narrower in stereo. Other songs are not touched.");
    setUpToggle(toneToggle, P::toneId, "A small fixed EQ for each song that is darker, brighter or bassier than the rest of the album, by 2 dB at most.\n"
                                       "Songs that fit, or are far away on purpose, are not touched. Needs 3 songs. The limit is in Advanced.");

    overview.onClick = [this](int track, double seconds)
    {
        table.selectRow(track);
        if (processor.player.isRecording())
            processor.playFrom(seconds);
        updatePlayer();
    };
    overview.recordToggle.onClick = [this] { processor.setRecording(overview.recordToggle.getToggleState()); updatePlayer(); };
    overview.playButton.onClick = [this]
    {
        if (processor.player.isPlaying())
            processor.player.stop();
        else if (juce::isPositiveAndBelow(selected, (int) view->album.tracks.size()))
            processor.playFrom(view->album.tracks[(size_t) selected].stats.start);
        updatePlayer();
    };
    const auto hear = [this](bool corrected, bool difference)
    {
        processor.player.corrected = corrected;
        processor.player.difference = difference;
        updatePlayer();
    };
    overview.originalButton.onClick = [hear] { hear(false, false); };
    overview.correctedButton.onClick = [hear] { hear(true, false); };
    overview.monoButton.onClick = [this] { processor.player.mono = ! processor.player.mono; updatePlayer(); };
    overview.differenceButton.onClick = [hear] { hear(true, true); };
    overview.sameToggle.onClick = [this] { processor.player.sameLoudness = overview.sameToggle.getToggleState(); };
    overview.sameToggle.setToggleState(processor.player.sameLoudness, juce::dontSendNotification);
    overview.detailToggle.onClick = [this]
    {
        processor.setDetailed(overview.detailToggle.getToggleState());
        overview.repaint();
    };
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
    header.addColumn("Title", title, 120, 60, 400, columnFlags & ~juce::TableHeaderComponent::visible);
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
    askButton.onClick = [this] { processor.isAskingEngineer() ? processor.stopAsking() : processor.askEngineer(); };
    aiSettingsButton.onClick = [this] { aiSettings.open(); };
    addAndMakeVisible(askButton);
    addAndMakeVisible(aiSettingsButton);
    ownAnalysisButton.setTooltip("Writes the prompt and the measurements into a text for any AI, and reads its answer back in. The plugin sends nothing.");
    ownAnalysisButton.onClick = [this] { ownAnalysis.open(); };
    addAndMakeVisible(ownAnalysisButton);
    addChildComponent(ownAnalysis);
    takesButton.setTooltip("Keep this measurement, and compare two or three of them side by side: what got better, and what got worse.");
    takesButton.onClick = [this] { takes.open(selected); };
    addAndMakeVisible(takesButton);
    addChildComponent(takes);
    adviceText.onPlace = [this](double from, double to) { goTo(from, to); };
    adviceText.setMultiLine(true);
    adviceText.setReadOnly(true);
    adviceText.setCaretVisible(false);
    adviceText.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    adviceText.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible(adviceText);
    addChildComponent(aiSettings);
    addChildComponent(splitPanel);
    addChildComponent(advanced);

    if (files)
        useFiles();

    setResizable(true, true);
    setResizeLimits(1080, 720, 2400, 1600);
    setSize(1280, 880);
    sendLookAndFeelChange();   // the sliders made their text boxes before they had this look
    refresh();
    startTimerHz(15);
}

void LoudnalyzerEditor::useFiles()
{
    measureButton.setName("Open files");
    measureButton.setTooltip("Measures an album from its files, which stay as they are: one per song, or one with the whole album.\n"
                             "You can also drop the files or their folder on this window. Names and order come from the tags and the file names.");
    measureButton.onClick = [this] { chooseFiles(); };
    applyButton.setTooltip("Each track gets its gain. Listen to it here, change what you like, and export the songs.");
    applyButton.onClick = [] {};
    splitButton.setTooltip("Writes one corrected file per track, into a new folder.");
    clearButton.setTooltip("Forgets this album: the measurement, the trims and the names. Your files, your options and your takes stay.");
    for (const auto column : { start, result, resultPeak })
        table.getHeader().setColumnVisible(column, false);
    overview.useFiles();
    overview.soundCardButton.onClick = [this] { if (processor.showAudioSettings) processor.showAudioSettings(); };
}

void LoudnalyzerEditor::chooseFiles()
{
    chooser = std::make_unique<juce::FileChooser>("The songs, or one file with the whole album", juce::File(processor.getOption("albumFolder").toString()), "*.wav;*.aif;*.aiff;*.flac");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                         [this](const juce::FileChooser& c)
                         {
                             juce::StringArray paths;
                             for (const auto& f : c.getResults())
                                 paths.add(f.getFullPathName());
                             if (paths.isEmpty())
                                 return;
                             processor.setOption("albumFolder", c.getResult().getParentDirectory().getFullPathName());
                             processor.loadFiles(paths);
                         });
}

bool LoudnalyzerEditor::isCorrecting() const
{
    if (files)
        return ! processor.isLoading() && ! view->album.tracks.empty();
    return processor.parameters.getRawParameterValue(LoudnalyzerProcessor::modeId)->load() >= 0.5f;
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
    takes.refresh();
    if (view == nullptr)
        view = std::make_shared<AlbumView>();
    const auto applying = isCorrecting();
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
        if (files)
        {
            // Files say where a song starts. One file with everything does not, so there silence tells.
            table.getHeader().setColumnVisible(start, ! view->exact);
            silence.slider.setEnabled(! view->exact);
            gap.slider.setEnabled(! view->exact);
        }
    }

    showTitles();
    followListening();

    const auto reduction = processor.takeLimiterReduction();
    if (reduction < limiterDb || ++limiterHold > 30)
    {
        limiterDb = reduction;
        const auto playing = view->album.plan.trackAt(processor.getLiveSeconds());
        limiterPlannedDb = playing >= 0 ? -view->album.tracks[(size_t) playing].peakDb : 0.0f;
        limiterHold = 0;
    }

    if (processor.isDetailed() != overview.detailToggle.getToggleState())
    {
        overview.detailToggle.setToggleState(processor.isDetailed(), juce::dontSendNotification);
        overview.repaint();
    }
    updatePlayer();
    overview.update(view, processor.live.seconds, view->album.usedTarget, selected);
    spectrum.update(view, selected, multibandToggle.getToggleState(), processor);
    spectrogram.update(view, selected, processor.getLiveSeconds());
    history.update(view, selected, processor.getLiveSeconds());
    stereo.update(processor.scope, processor.live.correlation);
    showAdvice();
    repaint(meterArea);
    repaint(statusArea);
}

/** An export blocks the DAW, and in some also this window for the mouse. So the table goes to the track that is
    being measured. Only when a new one starts: a row clicked meanwhile stays. */
void LoudnalyzerEditor::followListening()
{
    const auto track = view->listening ? view->album.plan.trackAt(processor.live.seconds) : -1;
    if (track >= 0 && track != followed)
        table.selectRow(track);
    if (track >= 0 || ! view->listening)
        followed = track;
}

void LoudnalyzerEditor::updatePlayer()
{
    const auto& p = processor.player;
    const auto& tracks = view->album.tracks;
    AlbumOverview::PlayerState s;
    const auto applying = applyButton.getToggleState();
    s.recording = p.isRecording();
    s.shown = s.recording && applying;   // Listen changes nothing, so there is nothing to compare
    s.playing = p.isPlaying();
    s.corrected = p.corrected;
    s.difference = p.difference;
    s.mono = p.mono;
    s.seconds = s.playing ? p.getSeconds() : -1.0;
    const auto hostPlays = processor.live.playing.load();
    s.canPlay = ! hostPlays && juce::isPositiveAndBelow(selected, (int) tracks.size()) && p.has(tracks[(size_t) selected].stats.start);

    const auto canExport = processor.canExportTracks();
    splitButton.setEnabled(canExport);

    if (! s.recording || (files && ! s.playing && ! s.canPlay))
        s.info = {};
    else if (s.playing)
    {
        const auto track = view->album.plan.trackAt(s.seconds);
        if (p.isStuck())
            s.info = files ? "No sound: choose a sound card in Output." : "No sound: the DAW does not run plugins while it is stopped.";
        else if (track >= 0)
            s.info = "Track " + juce::String(track + 1) + "   " + formatTime(juce::jmax(0.0, s.seconds - tracks[(size_t) track].stats.start))
                   + " / " + formatTime(tracks[(size_t) track].stats.end - tracks[(size_t) track].stats.start);
    }
    else if (p.getProblem() == Player::Problem::diskFull)
        s.info = "The disk is nearly full: recording stopped.";
    else if (p.getProblem() == Player::Problem::tooSlow)
        s.info = "Some sound is missing: the disk was too slow. Play those songs again.";
    else if (hostPlays)
        s.info = applying ? "Stop the DAW to compare." : "Recording the original sound.";
    else if (! applying)
        s.info = canExport ? "Recorded. Compare original and corrected in 2 Correct the sound." : "Ready to record: play the album.";
    else if (s.canPlay)
        s.info = "Click the graph to play from there.";
    else
        s.info = tracks.empty() ? "Play the album in 1 Listen to record it." : "Not recorded: play this track in 1 Listen.";
    overview.setPlayer(s);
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

/** The column is only there when it has something to show. */
void LoudnalyzerEditor::showTitles()
{
    const auto now = processor.getTitles();
    if (now == titles)
        return;
    titles = now;
    table.getHeader().setColumnVisible(title, titles.joinIntoString({}).trim().isNotEmpty());
    table.updateContent();
    table.repaint();
}

void LoudnalyzerEditor::editTitle(int row)
{
    table.getHeader().setColumnVisible(title, true);
    table.updateContent();
    table.scrollToEnsureRowIsOnscreen(row);
    if (auto* label = dynamic_cast<TitleLabel*>(table.getCellComponent(title, row)))
        label->showEditor();
}

void LoudnalyzerEditor::savePdf()
{
    const auto album = processor.getAlbumText("fileAlbum").trim();
    const auto name = juce::File::createLegalFileName((album.isNotEmpty() ? album : juce::String("Album")) + " - Loudnalyzer report.pdf");
    auto folder = juce::File(processor.getOption("reportFolder").toString().isNotEmpty() ? processor.getOption("reportFolder").toString() : juce::String());
    if (! folder.isDirectory())
        folder = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser>("Save the report", folder.getChildFile(name), "*.pdf");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this](const juce::FileChooser& c)
                         {
                             if (c.getResult() == juce::File())
                                 return;
                             const auto file = c.getResult().withFileExtension("pdf");
                             const ReportTexts texts { processor.getAlbumText("fileArtist").trim(), processor.getAlbumText("fileAlbum").trim(),
                                                       juce::Time::getCurrentTime().formatted("%Y-%m-%d"), processor.getTitles() };
                             const auto report = makePdfReport(*processor.getView(), processor.readSettings(), texts);
                             const auto done = file.replaceWithData(report.getData(), report.getSize());
                             if (done)
                                 processor.setOption("reportFolder", file.getParentDirectory().getFullPathName());
                             saved = done ? "Saved " + file.getFileName() + "." : "Could not write " + file.getFullPathName() + ". Is it open in another program?";
                             savedAt = juce::Time::getMillisecondCounter();
                         });
}

bool LoudnalyzerEditor::hasNotes(int track) const
{
    return juce::isPositiveAndBelow(track, (int) view->notes.tracks.size()) && ! view->notes.tracks[(size_t) track].empty();
}

void LoudnalyzerEditor::goTo(double from, double to)
{
    const auto track = view->album.plan.trackAt(from);
    if (track < 0)
        return;
    table.selectRow(track);
    overview.update(view, processor.live.seconds, view->album.usedTarget, track);
    overview.showPlace(from, to);
    // From a little before, so it is heard coming.
    if (processor.player.isRecording())
        processor.playFrom(juce::jmax(view->album.tracks[(size_t) track].stats.start, from - 2.0));
    updatePlayer();
}

/** The first advice for this track, as the table shows it. */
juce::String LoudnalyzerEditor::recommendationOf(int row) const
{
    const auto& list = hasNotes(row) ? view->notes.tracks[(size_t) row] : view->album.tracks[(size_t) row].advice;
    // What Loudnalyzer does by itself is nothing to do for the reader.
    const auto more = std::count_if(list.begin() + 1, list.end(), [](const Advice& a) { return a.kind != Kind::does; });
    return (hasNotes(row) ? "AI: " : "") + list.front().action + (more > 0 ? "  (+" + juce::String((int) more) + ")" : juce::String());
}

/** Everything known about the selected track: the AI's notes when there are any, then what the
    measurements say on their own. */
void LoudnalyzerEditor::showAdvice()
{
    const auto asking = processor.isAskingEngineer();
    askButton.setEnabled(asking || (! view->listening && ! view->album.tracks.empty()));
    askButton.setButtonText(asking ? "Stop (" + juce::String(processor.getAskingSeconds()) + " s)" : juce::String("Ask AI engineer"));

    juce::AttributedString s;
    const auto add = [&s](const juce::String& t, juce::Colour c, bool bold = false) { s.append(t + "\n", ui::font(12.5f, bold ? Weight::semiBold : Weight::regular), c); };
    std::vector<TimeLink> links;
    // The times of what is added next belong to the selected song.
    const auto addWithTimes = [&](const juce::String& t, juce::Colour c, bool bold)
    {
        const auto& song = view->album.tracks[(size_t) selected].stats;
        const auto offset = s.getText().length();
        const auto font = ui::font(12.5f, bold ? Weight::semiBold : Weight::regular);
        auto linked = font;
        linked.setUnderline(true);
        auto done = 0;
        for (const auto& l : findTimes(t, song.start, song.end))
        {
            s.append(t.substring(done, l.first), font, c);
            s.append(t.substring(l.first, l.last), linked, cyan);
            links.push_back({ offset + l.first, offset + l.last, l.from, l.to });
            done = l.last;
        }
        s.append(t.substring(done) + "\n", font, c);
    };
    const auto addList = [&](const std::vector<Advice>& list)
    {
        auto kind = Kind::none;
        for (const auto& a : list)
        {
            if (a.kind != kind)
                add(juce::String(kindName(a.kind)).toUpperCase(), dim, true);
            kind = a.kind;
            addWithTimes((a.where.isNotEmpty() ? a.where + " into the track: " : juce::String()) + a.action, a.priority == Priority::high ? amber : text, true);
            addWithTimes(a.why + "\n", dim, false);
        }
    };

    if (const auto error = processor.getAiError(); error.isNotEmpty())
        add(error + ".\n", red);
    if (juce::isPositiveAndBelow(selected, (int) view->album.tracks.size()))
    {
        const auto addAlbum = [&]
        {
            if (view->album.advice.empty())
                return;
            add(juce::String(wholeName(view->album)).toUpperCase() + ", MEASURED", cyan);
            addList(view->album.advice);
        };
        if (view->album.finished)
            addAlbum();   // comes before everything about single tracks
        if (hasNotes(selected))
        {
            add("TRACK " + juce::String(selected + 1) + ", AI ENGINEER" + (view->notesAreOld ? " (about an earlier measurement)" : ""), cyan);
            addList(view->notes.tracks[(size_t) selected]);
        }
        add("TRACK " + juce::String(selected + 1) + ", MEASURED", cyan);
        addList(view->album.tracks[(size_t) selected].advice);
        if (! view->album.finished)
            addAlbum();
        if (view->notes.album.isNotEmpty())
        {
            add(juce::String(wholeName(view->album)).toUpperCase() + ", AI ENGINEER", cyan);
            add(view->notes.album, text);
        }
    }

    adviceText.links = std::move(links);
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
    if (saved.isNotEmpty() && juce::Time::getMillisecondCounter() - savedAt < 8000)
        return saved;
    if (files)
    {
        if (processor.isLoading())
            return "Reading the files: " + juce::String(juce::roundToInt(processor.getLoadProgress() * 100.0f)) + " %";
        if (const auto error = processor.getLoadError(); error.isNotEmpty())
            return error + ".";
        if (view->album.tracks.empty())
            return "Open your album or song, or drop the files here.";
    }
    if (! processor.live.hasTimeline)
        return "This host gives no timeline position: Loudnalyzer cannot tell the tracks apart here.";
    if (processor.getLostFrames() > 0)
        return "Some audio was not measured (the export ran too fast). Measure again by playing.";
    const auto& album = view->album;
    if (view->listening)
        return album.tracks.size() < 2 ? "Listening. The rest of the advice comes when you stop playing." : "Listening. Tracks are compared with the album when you stop playing.";
    if (album.tracks.empty())
        return "Put Loudnalyzer last on the master, choose 1 Listen and play the whole album or song.";
    if (album.finished)
        return album.single ? "This song looks finished. Do not correct it again." : "This album looks finished. Do not correct it again.";
    if (processor.isMeasuringLevels())
        return "Measuring the exact levels from the recording. The gains can still change a little.";

    const auto target100 = processor.parameters.getRawParameterValue(LoudnalyzerProcessor::targetId)->load();
    const auto options = ! peakToggle.getToggleState() ? ", or switch on Peak control." : ! upwardToggle.getToggleState() ? ", or switch on Upward compression." : ".";
    if (album.single)
        return album.commonLufs < target100 - 0.05f ? "1 track. It cannot reach the target. It can reach " + juce::String(album.commonLufs, 1) + " LUFS: set that target" + options
                                                    : "1 track. It reaches " + juce::String(album.usedTarget, 1) + " LUFS under the ceiling.";
    auto s = juce::String((int) album.tracks.size()) + (album.tracks.size() == 1 ? " track. " : " tracks. ");
    if (album.commonLufs < target100 - 0.05f)
        s << "Not all tracks reach the target. All of them can reach " << juce::String(album.commonLufs, 1) << " LUFS: set that target" << options;
    else
        s << "All of them reach " << juce::String(album.usedTarget, 1) << " LUFS under the ceiling.";
    return s;
}

/** What the user would get by exporting now. */
juce::String LoudnalyzerEditor::modeText() const
{
    const juce::String finished = view->album.single ? "This song looks finished" : "This album looks finished";
    const juce::String corrected = view->album.single ? "The song is corrected." : "Every track is corrected.";
    if (files)
        return processor.isLoading()        ? "Measuring the sound levels."
             : view->album.tracks.empty()   ? juce::String("Open your album or song first: one file per song, or one file with everything.")
             : view->album.finished         ? finished + " already: exporting now would correct it a second time."
                                            : corrected + " Listen to it here, then press Export songs.";
    if (view->album.finished)
        return applyButton.getToggleState() ? finished + " already: exporting now would correct it a second time."
                                            : finished + ": nothing to correct.";
    if (! applyButton.getToggleState())
        return view->album.tracks.empty() || view->listening
                 ? "Let's measure the sound levels first: play your album or song from start to end."
                 : "Sound levels measured. Next: 2 Correct the sound.";
    if (view->album.tracks.empty())
        return "Nothing measured yet, so there are no gains to use. Press Listen and play your album or song first.";
    return splitButton.isEnabled() ? corrected + " Export from your DAW, or press Export as split tracks."
                                   : corrected + " Leave this on and export from your DAW.";
}

void LoudnalyzerEditor::paint(juce::Graphics& g)
{
    g.fillAll(background);
    drawLogo(g, logoArea.toFloat(), true);

    // The two modes share one track.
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
        // Peak control asks for some of it. Filters can make a peak a little higher than planned.
        { "Limiter dB", fixed(limiterDb, 1), limiterDb < limiterPlannedDb - 1.0f ? red : limiterDb < limiterPlannedDb - 0.05f ? amber : text },
    };
    if (glueToggle.getToggleState())
        cells.push_back({ "Glue dB", fixed(processor.getGlueReduction(), 1), text });
    if (upwardToggle.getToggleState())
        cells.push_back({ "Upward dB", fixed(processor.getLift(), 1), text });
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
    const auto narrow = top.getWidth() < 924;
    profileBox.setBounds(top.removeFromRight(juce::jlimit(200, 300, top.getWidth() - (narrow ? 558 : 708) - 16)).reduced(0, 6));
    top.removeFromRight(16);
    stepArea = top.removeFromLeft(narrow ? 350 : 370);
    stepArea = stepArea.withSizeKeepingCentre(stepArea.getWidth(), 40);
    auto steps = stepArea;
    measureButton.setBounds(steps.removeFromLeft(160));
    applyButton.setBounds(steps);
    top.removeFromLeft(10);
    splitButton.setButtonText(files ? (narrow ? "Export" : "Export songs") : narrow ? "Export tracks" : "Export as split tracks");
    clearButton.setButtonText(files ? (narrow ? "Close" : "Close album") : narrow ? "Reset" : "Reset measurement");
    splitButton.setBounds(top.removeFromLeft(narrow ? 120 : 170).reduced(0, 6));
    top.removeFromLeft(8);
    clearButton.setBounds(top.removeFromLeft(narrow ? 70 : 150).reduced(0, 6));
    modeArea = area.removeFromTop(24).withTrimmedLeft(stepArea.getX() - area.getX() + 6);
    area.removeFromTop(6);

    // Settings, by what they are about: a title row with the switches, then the numbers.
    auto controls = area.removeFromTop(88);
    targetCard = controls.removeFromLeft(controls.getWidth() * 24 / 100);
    controls.removeFromLeft(gapSize);
    findCard = controls.removeFromRight(controls.getWidth() * 27 / 100);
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
    // The switches row is full, so the two newest stand at the end of the numbers.
    auto column = soundCard.reduced(12, 0).withTrimmedTop(34).withTrimmedBottom(6).removeFromRight(112);
    place(soundCard.withTrimmedRight(122), { &lowCut, &highCut, &compression });
    monoToggle.setBounds(column.removeFromTop(column.getHeight() / 2).withSizeKeepingCentre(112, 18));
    toneToggle.setBounds(column.withSizeKeepingCentre(112, 18));
    place(findCard, { &silence, &gap });
    auto switches = soundCard.reduced(12, 0).withTrimmedTop(8).withHeight(18);
    advancedButton.setBounds(switches.removeFromRight(84).expanded(0, 2));
    switches.removeFromRight(10);
    // The full names need a wide window. The tooltips have them.
    struct Switch { juce::ToggleButton& button; std::array<const char*, 3> names; std::array<int, 3> widths; };
    const auto size = (size_t) (switches.getWidth() >= 690 ? 2 : switches.getWidth() >= 540 ? 1 : 0);
    for (const auto& s : { Switch { upwardToggle, { "Upward", "Upward", "Upward compression" }, { 82, 86, 168 } },
                           Switch { peakToggle, { "Peaks", "Peak control", "Peak control" }, { 74, 118, 122 } },
                           Switch { glueToggle, { "Glue", "Glue", "Glue" }, { 64, 68, 76 } },
                           Switch { multibandToggle, { "Multiband", "Multiband", "Multiband" }, { 98, 102, 106 } },
                           Switch { edgeToggle, { "Cuts", "Low/high cut", "Low and high cut" }, { 66, 118, 156 } } })
    {
        s.button.setButtonText(s.names[size]);
        s.button.setBounds(switches.removeFromRight(s.widths[size]));
    }
    area.removeFromTop(gapSize);

    auto bottom = area.removeFromBottom(juce::jlimit(200, 330, area.getHeight() * 2 / 5));
    area.removeFromBottom(gapSize);
    overview.setBounds(area.removeFromTop(juce::jlimit(140, 300, area.getHeight() * 9 / 20)));
    area.removeFromTop(gapSize);

    tableCard = area;
    auto header = area.removeFromTop(36).reduced(12, 6);
    copyButton.setBounds(header.removeFromRight(80));
    header.removeFromRight(6);
    pdfButton.setBounds(header.removeFromRight(94));
    header.removeFromRight(6);
    takesButton.setBounds(header.removeFromRight(64));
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
    if (constexpr int width = 176; buttons.getWidth() >= width + 6)
        ownAnalysisButton.setBounds(buttons.withTrimmedLeft(6).withWidth(width));
    else
    {
        advice.removeFromTop(6);
        ownAnalysisButton.setBounds(advice.removeFromTop(26).withWidth(width));
    }
    advice.removeFromTop(6);
    adviceText.setBounds(advice);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &aiSettings, &ownAnalysis, &splitPanel, &advanced, &takes })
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

/** Where a time stands in a cell of the table, from its left edge. */
static juce::Range<float> placeInCell(const juce::String& s, const TimeLink& l)
{
    juce::GlyphArrangement glyphs;
    glyphs.addLineOfText(uiFont(13.0f), s, 6.0f, 0.0f);
    const auto box = glyphs.getBoundingBox(l.first, l.last - l.first, true);
    return { box.getX(), box.getRight() };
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
            s = signedNumber(p.gainDb) + (p.gainOnly ? " only" : " dB");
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
            s = recommendationOf(row);
            colour = list.front().priority == Priority::high ? amber : list.front().priority == Priority::medium ? text : dim;
            break;
        }
        default: break;
    }
    g.setColour(colour);
    g.setFont(uiFont(bold ? 13.5f : 13.0f, bold));
    g.drawText(s, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
    if (column == recommendation)
        for (const auto& l : findTimes(s, p.stats.start, p.stats.end))
            if (const auto place = placeInCell(s, l); place.getEnd() < (float) w - 16.0f)
                g.fillRect(place.getStart(), (float) h * 0.5f + 7.5f, place.getLength(), 1.0f);
}

juce::Component* LoudnalyzerEditor::refreshComponentForCell(int row, int column, bool, juce::Component* existing)
{
    if ((column != trim && column != title) || ! juce::isPositiveAndBelow(row, getNumRows()))
    {
        delete existing;
        return nullptr;
    }
    if (column == title)
    {
        auto* label = dynamic_cast<TitleLabel*>(existing);
        if (label == nullptr)
        {
            delete existing;
            label = new TitleLabel();
            label->onClick = [this](int clicked, const juce::MouseEvent& e)
            {
                table.selectRow(clicked);
                if (e.mods.isPopupMenu())
                    showTrackMenu(clicked);
            };
            label->onTextChange = [this, label] { processor.setTitle(label->row, label->getText()); };
        }
        if (label->row != row)
            label->hideEditor(true);
        label->row = row;
        if (! label->isBeingEdited())
            label->setText(titles[row], juce::dontSendNotification);
        return label;
    }
    auto* slider = dynamic_cast<TrimSlider*>(existing);
    if (slider == nullptr)
    {
        delete existing;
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

void LoudnalyzerEditor::cellClicked(int row, int column, const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        showTrackMenu(row);
    else if (column == recommendation && juce::isPositiveAndBelow(row, getNumRows()))
    {
        const auto& song = view->album.tracks[(size_t) row].stats;
        const auto s = recommendationOf(row);
        const auto x = (float) (e.getEventRelativeTo(&table).x - table.getCellPosition(column, row, true).getX());
        for (const auto& l : findTimes(s, song.start, song.end))
            if (const auto place = placeInCell(s, l); x >= place.getStart() - 2.0f && x <= place.getEnd() + 2.0f)
                return goTo(l.from, l.to);
    }
}

void LoudnalyzerEditor::showTrackMenu(int row)
{
    if (! juce::isPositiveAndBelow(row, getNumRows()))
        return;

    // The tracks can change while the menu is open, so keep the one that was clicked.
    const auto stats = view->album.tracks[(size_t) row].stats;
    const auto gainOnly = view->album.tracks[(size_t) row].gainOnly;
    const auto joined = (int) std::count_if(view->joins.begin(), view->joins.end(), [&](double t) { return t > stats.start && t < stats.end; });
    juce::PopupMenu menu;
    menu.addItem(3, "Type the title");
    menu.addItem(4, "Only the gain for this track, leave its sound alone", true, gainOnly);
    if (! stats.exact)
    {
        menu.addSeparator();
        menu.addItem(1, "Join with next track (the silence belongs to the song)", row + 1 < getNumRows());
        menu.addItem(2, "Split again", joined > 0);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&table).withMousePosition(),
                       [safe = juce::Component::SafePointer<LoudnalyzerEditor>(this), stats, row, gainOnly, joined](int choice)
                       {
                           if (safe == nullptr)
                               return;
                           // The titles below move along, unless the list already was the one of the album as it is going to be.
                           auto names = safe->processor.getTitles();
                           const auto tracks = safe->getNumRows();
                           if (choice == 1)
                           {
                               safe->processor.joinWithNext(stats);
                               if (names.size() >= tracks)
                                   names.remove(row + 1);
                           }
                           if (choice == 2)
                           {
                               safe->processor.splitAgain(stats);
                               if (names.size() > row + 1 && names.size() <= tracks)
                                   for (int i = 0; i < joined; ++i)
                                       names.insert(row + 1, {});
                           }
                           if (choice == 1 || choice == 2)
                               safe->processor.setAlbumText(LoudnalyzerProcessor::titlesText, names.joinIntoString("\n"));
                           if (choice == 3) safe->editTitle(row);
                           if (choice == 4) safe->processor.setGainOnly(stats, ! gainOnly);
                       });
}

juce::String LoudnalyzerEditor::getCellTooltip(int row, int column)
{
    if (! juce::isPositiveAndBelow(row, getNumRows()))
        return {};
    const auto& p = view->album.tracks[(size_t) row];
    if (column == recommendation)
        return "Click the row to read everything about this track, or a time to go there";
    if (column == start)
        return juce::String(files ? "Place in the file." : "Place on the DAW timeline.") + " Times in the recommendations count from the start of the track.";
    if (column == width)
        return "Sides against the middle, in dB. Nearer to 0 is wider, above 0 cancels in mono.";
    if (column == balance)
        return "The louder side, and by how many dB.";
    if (column == gain)
        return "Up to " + signedNumber(p.maxGainDb) + " dB fits under the ceiling."
             + (p.peakSeconds > 0 ? "\nPeak control takes up to " + juce::String(p.peakDb, 1) + " dB off, in " + juce::String(p.peakSeconds) + " s of the track." : juce::String())
             + "\nExpected: " + juce::String(p.expectedLufs, 1)
             + " LUFS.\n" + (p.gainOnly ? juce::String("Only the gain is applied to this track.")
                            : juce::String(p.lossDb >= 0.0f ? "Filters, compression and tone take " : "Filters, compression and tone add ") + juce::String(std::abs(p.lossDb), 1) + " dB, made up in this gain.")
             + (p.measured ? (files ? "\nMeasured." : "\nMeasured from the recording.") : p.gainOnly ? "" : files ? "\nEstimated. The exact level comes in a moment." : "\nEstimated. With Record on, it is measured from the recording.");
    return p.stats.exact ? "Right-click to type a title, or to leave the sound of this track alone"
                         : "Right-click to type a title, leave the sound of this track alone, or join and split tracks";
}
