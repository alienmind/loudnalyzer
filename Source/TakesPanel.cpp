#include "TakesPanel.h"
#include "Theme.h"

using namespace ui;
using namespace norm;

namespace
{
    constexpr int rowHeight = 42;
    constexpr const char* sureText = "Sure?";
    juce::Font uiFont(float size, bool bold = false) { return font(size, bold ? Weight::semiBold : Weight::regular); }
}

struct TakesPanel::Row : juce::Component
{
    Row(TakesPanel& p, size_t i, const Take& take, bool isNow) : owner(p), index(i)
    {
        date = isNow ? juce::String("not kept yet") : juce::Time(take.time).formatted("%d %b %Y, %H:%M");
        name.setText(take.name, juce::dontSendNotification);
        name.setFont(uiFont(13.0f, true));
        name.setBorderSize({});
        name.setEditable(false, ! isNow);
        if (! isNow)
            name.setTooltip("Double-click to rename.");
        name.onTextChange = [this] { owner.rename(index, name.getText()); };
        tick.onClick = [this] { owner.choose(index, tick.getToggleState()); };
        removeButton.setTooltip("Forgets this take. The song and the current measurement stay.");
        removeButton.onClick = [this]
        {
            if (removeButton.getButtonText() != sureText)
            {
                removeButton.setButtonText(sureText);
                return;
            }
            // This row goes with it, so not from inside its own button.
            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<TakesPanel>(&owner), i = index] { if (safe != nullptr) safe->remove(i); });
        };
        addAndMakeVisible(tick);
        addAndMakeVisible(name);
        if (! isNow)
            addAndMakeVisible(removeButton);
    }

    void paint(juce::Graphics& g) override
    {
        g.setColour(lineColour.withAlpha(0.6f));
        g.fillRect(0, getHeight() - 1, getWidth(), 1);
        g.setColour(dim);
        g.setFont(uiFont(11.0f));
        g.drawText(date, 46, 22, getWidth() - 112, 14, juce::Justification::centredLeft);
    }

    void resized() override
    {
        tick.setBounds(4, 9, 40, 22);
        name.setBounds(46, 5, getWidth() - 112, 17);
        removeButton.setBounds(getWidth() - 62, 9, 58, 23);
    }

    TakesPanel& owner;
    size_t index;
    juce::String date;
    juce::ToggleButton tick;
    juce::Label name;
    juce::TextButton removeButton { "Delete" };
};

TakesPanel::TakesPanel(LoudnalyzerProcessor& p) : processor(p)
{
    viewport.setViewedComponent(&list, false);
    viewport.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport);
    keepButton.setTooltip("Keeps the numbers of the current measurement, not the sound. Saved with the project.");
    keepButton.onClick = [this]
    {
        const auto error = keep();
        say(error.isEmpty() ? "Kept. Change the mix, measure again, and compare here." : error, error.isEmpty());
    };
    closeButton.onClick = [this] { setVisible(false); };
    trackBox.onChange = [this] { compare(); };
    status.setFont(uiFont(13.0f, true));
    for (juce::Component* c : std::initializer_list<juce::Component*> { &keepButton, &closeButton, &trackBox, &status })
        addAndMakeVisible(c);
}

TakesPanel::~TakesPanel() = default;

void TakesPanel::open(int track)
{
    say({}, true);
    view = processor.getView();
    takes = processor.getTakes();
    chosen.clear();
    rebuild();
    // The newest ones, and what is measured now.
    const auto all = takes.size() + (now.tracks.empty() ? 0 : 1);
    for (auto i = all > maxCompared ? all - maxCompared : 0; i < all; ++i)
        chosen.push_back(takeAt(i)->time);
    trackBox.setSelectedId(juce::jlimit(1, juce::jmax(1, trackBox.getNumItems()), track + 1), juce::dontSendNotification);
    rebuild();
    setVisible(true);
    toFront(true);
}

void TakesPanel::refresh()
{
    if (isVisible() && processor.getView() != view)
    {
        view = processor.getView();
        rebuild();
    }
}

const Take* TakesPanel::takeAt(size_t index) const
{
    return index < takes.size() ? &takes[index] : index == takes.size() && ! now.tracks.empty() ? &now : nullptr;
}

/** From the takes and the current measurement to everything on the screen. */
void TakesPanel::rebuild()
{
    settings = processor.readSettings();
    const auto ready = ! view->listening && ! view->album.tracks.empty();
    now = ready ? makeTake(view->album, settings, "Now", 0) : Take();
    const auto kept = std::find_if(takes.begin(), takes.end(), [this](const Take& t) { return isSameMeasurement(t, now); });
    if (ready && kept != takes.end())
        now = {};
    keepButton.setEnabled(! now.tracks.empty());

    rows.clear();
    list.setSize(juce::jmax(1, viewport.getMaximumVisibleWidth()), rowHeight * (int) (takes.size() + 1));
    for (size_t i = 0; const auto* take = takeAt(i); ++i)
    {
        rows.push_back(std::make_unique<Row>(*this, i, *take, take == &now));
        rows.back()->setBounds(0, rowHeight * (int) i, list.getWidth(), rowHeight);
        list.addAndMakeVisible(*rows.back());
    }

    auto most = view->album.tracks.size();
    for (const auto& t : takes)
        most = juce::jmax(most, t.tracks.size());
    const auto selected = trackBox.getSelectedId();
    trackBox.clear(juce::dontSendNotification);
    for (int i = 1; i <= (int) most; ++i)
        trackBox.addItem("Track " + juce::String(i), i);
    trackBox.setSelectedId(juce::jlimit(1, juce::jmax(1, (int) most), selected), juce::dontSendNotification);
    trackBox.setVisible(most > 1);
    compare();
}

void TakesPanel::compare()
{
    shown.clear();
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto on = std::find(chosen.begin(), chosen.end(), takeAt(i)->time) != chosen.end();
        if (on)
            shown.push_back(takeAt(i));
        rows[i]->tick.setToggleState(on, juce::dontSendNotification);
    }
    for (auto& r : rows)
        r->tick.setEnabled(r->tick.getToggleState() || shown.size() < maxCompared);
    comparison = compareTakes(shown, (size_t) juce::jmax(0, trackBox.getSelectedId() - 1), settings);
    repaint();
}

bool TakesPanel::choose(size_t index, bool on)
{
    const auto* take = takeAt(index);
    if (take == nullptr || (on && shown.size() >= maxCompared))
        return false;
    chosen.erase(std::remove(chosen.begin(), chosen.end(), take->time), chosen.end());
    if (on)
        chosen.push_back(take->time);
    compare();
    return true;
}

juce::String TakesPanel::keep()
{
    view = processor.getView();
    takes = processor.getTakes();
    rebuild();
    if (now.tracks.empty())
        return view->listening ? "Wait until the measurement is done" : view->album.tracks.empty() ? "Measure your song or album first" : "This measurement is kept already";
    if (takes.size() >= maxTakes)
        return juce::String((int) maxTakes) + " takes are the most. Delete one first";
    auto take = now;
    // The time is also what a take is known by.
    take.time = juce::jmax(juce::Time::currentTimeMillis(), takes.empty() ? (juce::int64) 1 : takes.back().time + 1);
    auto number = (int) takes.size() + 1;
    const auto isUsed = [this](const juce::String& name) { return std::any_of(takes.begin(), takes.end(), [&](const Take& t) { return t.name == name; }); };
    while (isUsed("Take " + juce::String(number)))
        ++number;
    take.name = "Take " + juce::String(number);
    std::replace(chosen.begin(), chosen.end(), (juce::int64) 0, take.time);
    takes.push_back(std::move(take));
    processor.setTakes(takes);
    rebuild();
    return {};
}

void TakesPanel::remove(size_t index)
{
    if (index >= takes.size())
        return;
    chosen.erase(std::remove(chosen.begin(), chosen.end(), takes[index].time), chosen.end());
    takes.erase(takes.begin() + (std::ptrdiff_t) index);
    processor.setTakes(takes);
    rebuild();
}

void TakesPanel::rename(size_t index, const juce::String& name)
{
    if (index >= takes.size())
        return;
    if (name.trim().isNotEmpty())
        takes[index].name = name.trim().substring(0, 60);
    rows[index]->name.setText(takes[index].name, juce::dontSendNotification);
    processor.setTakes(takes);
    compare();
}

void TakesPanel::say(const juce::String& message, bool good)
{
    status.setColour(juce::Label::textColourId, good ? cyan : amber);
    status.setText(message, juce::dontSendNotification);
}

juce::Rectangle<int> TakesPanel::getCard() const { return getLocalBounds().withSizeKeepingCentre(juce::jmin(1000, getWidth() - 40), juce::jmin(640, getHeight() - 30)); }

void TakesPanel::paint(juce::Graphics& g)
{
    drawDialog(g, getLocalBounds(), getCard(), "Compare takes");
    auto area = tableArea;
    g.setColour(dim);
    g.setFont(uiFont(13.0f));
    if (shown.size() < 2)
    {
        g.drawFittedText(takes.empty() ? "Keep this take, change the mix, and measure again. Then both are here side by side."
                                       : "Choose two or three takes on the left.", area.removeFromTop(60), juce::Justification::centredLeft, 2);
        return;
    }
    const auto nameWidth = juce::jmin(220, area.getWidth() * 34 / 100);
    const auto columnWidth = (area.getWidth() - nameWidth) / (int) shown.size();
    const auto cell = [&](juce::Rectangle<int> line, size_t i) { return line.withTrimmedLeft(nameWidth + (int) i * columnWidth).withWidth(columnWidth).reduced(4, 0); };
    const auto badge = [&g](juce::Rectangle<int> place, Verdict v)
    {
        if (v == Verdict::none)
            return;
        const auto circle = place.toFloat().withSizeKeepingCentre(16.0f, 16.0f);
        const auto colour = v == Verdict::better ? green : v == Verdict::worse ? red : faint;
        g.setColour(colour.withAlpha(v == Verdict::same ? 0.0f : 1.0f));
        g.fillEllipse(circle);
        g.setColour(v == Verdict::same ? colour : background);
        const auto bar = circle.withSizeKeepingCentre(8.0f, 2.0f);
        if (v == Verdict::same)
        {
            g.fillRect(bar.translated(0.0f, -2.0f));
            g.fillRect(bar.translated(0.0f, 2.0f));
            return;
        }
        g.fillRect(bar);
        if (v == Verdict::better)
            g.fillRect(circle.withSizeKeepingCentre(2.0f, 8.0f));
    };

    auto line = area.removeFromTop(20);
    g.setColour(text);
    g.setFont(uiFont(13.5f, true));
    for (size_t i = 0; i < shown.size(); ++i)
        g.drawText(shown[i]->name, cell(line, i).withTrimmedLeft(22), juce::Justification::centredLeft, true);
    line = area.removeFromTop(20);
    g.setFont(uiFont(12.0f));
    for (size_t i = 0; i < shown.size(); ++i)
    {
        const auto better = comparison.better[i], worse = comparison.worse[i];
        g.setColour(better > worse ? green : worse > better ? red : dim);
        g.drawText(i == 0 ? juce::String("the first") : better + worse == 0 ? juce::String("no real change") : juce::String(better) + " better, " + juce::String(worse) + " worse",
                   cell(line, i).withTrimmedLeft(22), juce::Justification::centredLeft, true);
    }
    area.removeFromTop(4);

    const auto height = juce::jlimit(18, 25, (area.getHeight() - 104) / juce::jmax(1, (int) comparison.rows.size()));
    auto judged = false, first = true;
    for (const auto& row : comparison.rows)
    {
        if (first || row.judged != judged)
        {
            area.removeFromTop(first ? 0 : 6);
            drawTitle(g, row.judged ? "Better or worse than the take on its left" : "A matter of taste", area.removeFromTop(20).toFloat());
        }
        first = false;
        judged = row.judged;
        line = area.removeFromTop(height);
        g.setColour(lineColour);
        g.fillRect(line.withHeight(1));
        g.setFont(uiFont(12.5f));
        g.setColour(dim);
        g.drawText(row.name, line.withWidth(nameWidth), juce::Justification::centredLeft, true);
        for (size_t i = 0; i < shown.size(); ++i)
        {
            auto place = cell(line, i);
            badge(place.removeFromLeft(18), row.verdicts[i]);
            g.setColour(text);
            g.drawFittedText(row.values[i], place.withTrimmedLeft(4), juce::Justification::centredLeft, 1, 0.75f);
        }
    }
    area.removeFromTop(6);
    g.setColour(dim);
    g.setFont(uiFont(11.5f));
    auto notes = comparison.notes;
    notes.insert(0, "Tone is compared at equal loudness. Measurements only: your ears decide.");
    g.drawFittedText(notes.joinIntoString(" "), area, juce::Justification::topLeft, 3, 0.9f);
}

void TakesPanel::resized()
{
    auto area = getCard().reduced(24, 18);
    auto buttons = area.removeFromBottom(30);
    closeButton.setBounds(buttons.removeFromLeft(100));
    keepButton.setBounds(buttons.removeFromRight(150));
    status.setBounds(buttons.reduced(10, 0));
    area.removeFromBottom(10);
    trackBox.setBounds(area.removeFromTop(28).removeFromRight(120));
    area.removeFromTop(10);
    viewport.setBounds(area.removeFromLeft(juce::jmin(260, area.getWidth() * 30 / 100)));
    area.removeFromLeft(20);
    tableArea = area;
    if (view != nullptr)
        rebuild();
}

void TakesPanel::mouseDown(const juce::MouseEvent& e)
{
    if (! getCard().contains(e.getPosition()))
        setVisible(false);
}
