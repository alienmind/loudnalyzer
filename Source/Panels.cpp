#include "Panels.h"

using namespace norm;

namespace
{
    const juce::Colour panel { 0xff141924 }, lineColour { 0xff262d3b }, text { 0xffe6eaf2 }, dim { 0xff8a94a8 };
    const juce::Colour cyan { 0xff5fd4e6 }, amber { 0xffffb454 }, red { 0xffe5484d }, green { 0xff5bd68a };

    juce::Font uiFont(float size) { return juce::Font(juce::FontOptions(size)); }

    const Proposal* trackOf(const std::shared_ptr<const AlbumView>& view, int selected)
    {
        return view != nullptr && juce::isPositiveAndBelow(selected, (int) view->album.tracks.size())
                   ? &view->album.tracks[(size_t) selected] : nullptr;
    }

    juce::Rectangle<float> drawFrame(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& title, const juce::String& right)
    {
        g.setColour(panel);
        g.fillRoundedRectangle(bounds, 4.0f);
        const auto header = bounds.reduced(8.0f, 4.0f).removeFromTop(16.0f);
        g.setFont(uiFont(11.0f));
        g.setColour(dim);
        g.drawText(title, header, juce::Justification::centredLeft);
        g.setColour(cyan);
        g.drawText(right, header, juce::Justification::centredRight);
        return bounds.withTrimmedTop(22.0f);
    }

    /** Minutes and seconds from the start of the track. */
    void drawTimes(juce::Graphics& g, juce::Rectangle<float> area, double length)
    {
        auto step = 5.0;
        for (auto s : { 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0 })
            if (length / step * 40.0 > area.getWidth())
                step = s;
        g.setFont(uiFont(11.0f));
        for (auto t = 0.0; t < length; t += step)
        {
            const auto x = area.getX() + (float) (t / length) * area.getWidth();
            g.setColour(lineColour);
            g.fillRect(x, area.getY(), 1.0f, area.getHeight());
            g.setColour(dim);
            g.drawText(formatTime(t), juce::Rectangle<float>(x + 2.0f, area.getBottom(), 38.0f, 14.0f), juce::Justification::centredLeft);
        }
    }

    void drawPlayHead(juce::Graphics& g, juce::Rectangle<float> area, const TrackStats& t, double seconds)
    {
        if (seconds < t.start || seconds > t.end)
            return;
        g.setColour(text);
        g.fillRect(area.getX() + (float) ((seconds - t.start) / (t.end - t.start)) * area.getWidth(), area.getY(), 1.0f, area.getHeight());
    }
}

//==============================================================================
StereoPanel::StereoPanel() : points((size_t) maxPoints)
{
    setTooltip("What leaves the plugin right now. Upright is mono, wide is stereo, flat on the floor cancels in mono.\n"
               "Bar on the right: correlation. Mark below: balance. Bars on the left: peak and RMS of each channel.");
}

void StereoPanel::update(Scope& scope, float newCorrelation)
{
    Scope::Point p;
    auto loudest = 0.0f;
    while (scope.pop(p))
    {
        points[newest] = p;
        newest = (newest + 1) % points.size();
        loudest = juce::jmax(loudest, std::abs(p.left), std::abs(p.right));
    }
    std::array<float, 2> power {};
    for (int side = 0; side < 2; ++side)
    {
        const auto s = (size_t) side;
        peakDb[s] = juce::jmax(gainToDb(scope.takePeak(side)), peakDb[s] - 1.5f);
        if (peakDb[s] >= heldDb[s] || ++held[s] > 30)
        {
            heldDb[s] = peakDb[s];
            held[s] = 0;
        }
        power[s] = scope.getMeanSquare(side);
        rmsDb[s] = powerToDb(power[s]);
    }
    balanceDb = juce::jmin(power[0], power[1]) > 1.0e-7f ? powerToDb(power[0]) - powerToDb(power[1]) : 0.0f;
    correlation = newCorrelation;

    // Silence needs one more picture, then none.
    const auto isEmpty = loudest < 1.0e-4f && juce::jmax(peakDb[0], peakDb[1]) < -80.0f;
    if (isEmpty && ! wasEmpty)
        std::fill(points.begin(), points.end(), Scope::Point {});
    if (! isEmpty || ! wasEmpty)
        repaint();
    wasEmpty = isEmpty;
}

void StereoPanel::paint(juce::Graphics& g)
{
    auto area = drawFrame(g, getLocalBounds().toFloat(), "Levels and stereo field, now", {}).reduced(8.0f, 0.0f).withTrimmedBottom(6.0f);

    // Levels.
    auto levels = area.removeFromLeft(58.0f);
    const auto numbers = levels.removeFromTop(14.0f);
    const auto names = levels.removeFromBottom(14.0f);
    const auto yOf = [&levels](float db) { return juce::jmap(juce::jlimit(-60.0f, 0.0f, db), -60.0f, 0.0f, levels.getBottom(), levels.getY()); };
    for (int side = 0; side < 2; ++side)
    {
        const auto s = (size_t) side;
        const juce::Rectangle<float> bar(levels.getX() + (float) side * 30.0f, levels.getY(), 26.0f, levels.getHeight());
        g.setColour(lineColour);
        g.fillRect(bar);
        g.setColour(dim.withAlpha(0.5f));
        g.fillRect(bar.withTop(yOf(peakDb[s])));
        g.setColour(cyan.withAlpha(0.8f));
        g.fillRect(bar.withTop(yOf(rmsDb[s])));
        g.setColour(heldDb[s] > -0.1f ? red : text);
        if (heldDb[s] > -60.0f)
            g.fillRect(bar.withY(yOf(heldDb[s])).withHeight(1.5f));
        g.setFont(uiFont(10.0f));
        g.drawText(heldDb[s] > -60.0f ? juce::String(heldDb[s], 1) : juce::String("-"), bar.withY(numbers.getY()).withHeight(14.0f).expanded(2.0f, 0.0f), juce::Justification::centred, false);
        g.setColour(dim);
        g.drawText(side == 0 ? "L" : "R", bar.withY(names.getY()).withHeight(14.0f), juce::Justification::centred);
    }

    // Correlation.
    area.removeFromLeft(10.0f);
    auto correlationArea = area.removeFromRight(24.0f);
    const auto bar = correlationArea.withTrimmedBottom(14.0f).withTrimmedTop(6.0f).removeFromLeft(6.0f);
    g.setColour(lineColour);
    g.fillRect(bar);
    const auto middle = bar.getCentreY();
    const auto end = middle - correlation * bar.getHeight() * 0.5f;
    g.setColour(correlation < -0.05f ? red : green);
    g.fillRect(bar.withTop(juce::jmin(middle, end)).withBottom(juce::jmax(middle, end) + 1.0f));
    g.setColour(dim);
    g.setFont(uiFont(10.0f));
    for (int v = -1; v <= 1; ++v)
        g.drawText(v == 1 ? "+1" : juce::String(v), juce::Rectangle<float>(16.0f, 12.0f).withCentre({ bar.getRight() + 9.0f, middle - (float) v * (bar.getHeight() * 0.5f - 5.0f) }), juce::Justification::centredLeft, false);

    // The field. Distances are compressed so quiet music fills it too.
    area.removeFromRight(6.0f);
    const auto floorY = area.getBottom() - 14.0f;
    const auto radius = juce::jmin(area.getWidth() * 0.5f, floorY - area.getY());
    const juce::Point<float> centre(area.getCentreX(), floorY);
    juce::Path arc;
    arc.addCentredArc(centre.x, centre.y, radius, radius, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
    arc.closeSubPath();
    g.setColour(lineColour.brighter(0.2f));
    g.strokePath(arc, juce::PathStrokeType(1.0f));
    const auto diagonal = radius * juce::MathConstants<float>::sqrt2 * 0.5f;
    g.drawLine({ centre, centre.translated(-diagonal, -diagonal) });
    g.drawLine({ centre, centre.translated(diagonal, -diagonal) });

    for (size_t i = 0; i < points.size(); ++i)
    {
        const auto& p = points[(newest + i) % points.size()];   // oldest first
        auto x = 0.5f * (p.right - p.left), y = 0.5f * (p.left + p.right);
        const auto distance = std::sqrt(x * x + y * y);
        if (distance < 1.0e-4f)
            continue;
        if (y < 0.0f)
        {
            x = -x;
            y = -y;
        }
        const auto scale = juce::jmin(1.0f, std::pow(distance, 0.4f)) / distance * radius;
        g.setColour(cyan.withAlpha(0.08f + 0.5f * (float) i / (float) points.size()));
        g.fillRect(centre.x + x * scale - 0.5f, centre.y - y * scale - 0.5f, 1.3f, 1.3f);
    }

    g.setColour(dim);
    g.setFont(uiFont(10.0f));
    const juce::Rectangle<float> labels(centre.x - radius, floorY + 2.0f, radius * 2.0f, 12.0f);
    g.drawText("L", labels, juce::Justification::centredLeft);
    g.drawText("R", labels, juce::Justification::centredRight);
    g.setColour(std::abs(balanceDb) > 1.5f ? amber : green);
    g.fillRect(centre.x - juce::jlimit(-1.0f, 1.0f, balanceDb / 6.0f) * radius * 0.9f - 2.0f, floorY + 3.0f, 4.0f, 6.0f);
}

//==============================================================================
void SpectrogramPanel::update(std::shared_ptr<const AlbumView> v, int track, double playSeconds)
{
    if (v == view && track == selected && playSeconds == seconds)
        return;
    const auto isNew = v != view || track != selected;
    view = std::move(v);
    selected = track;
    seconds = playSeconds;
    repaint();
    if (! isNew)
        return;

    image = {};
    const auto* t = trackOf(view, selected);
    if (t == nullptr || t->stats.spectrumBySecond.empty())
        return;
    const juce::ColourGradient colours = []
    {
        juce::ColourGradient c(panel, 0.0f, 0.0f, juce::Colours::white, 1.0f, 0.0f, false);
        c.addColour(0.35, juce::Colour(0xff1f5a78));
        c.addColour(0.65, cyan);
        c.addColour(0.85, amber);
        return c;
    }();
    const auto& rows = t->stats.spectrumBySecond;
    image = juce::Image(juce::Image::RGB, (int) rows.size(), numThirds, true);
    for (int x = 0; x < image.getWidth(); ++x)
        for (int b = 0; b < numThirds; ++b)
        {
            const auto level = powerToDb(rows[(size_t) x][(size_t) b]) - t->stats.lufs;
            image.setPixelAt(x, numThirds - 1 - b, colours.getColourAtPosition(juce::jlimit(0.0, 1.0, (level + 50.0) / 55.0)));
        }
}

void SpectrogramPanel::paint(juce::Graphics& g)
{
    const auto* t = trackOf(view, selected);
    auto area = drawFrame(g, getLocalBounds().toFloat(), "Spectrogram", t != nullptr ? "track " + juce::String(selected + 1) : juce::String());
    if (t == nullptr || image.isNull())
        return;
    area = area.withTrimmedBottom(16.0f).withTrimmedLeft(30.0f).withTrimmedRight(8.0f);
    drawTimes(g, area, t->stats.end - t->stats.start);
    g.drawImage(image, area);
    g.setColour(dim);
    for (auto hz : { 50, 200, 1000, 5000 })
    {
        const auto y = area.getBottom() - (float) (std::log2(hz / thirdCentre(0)) * 3.0 + 0.5) / (float) numThirds * area.getHeight();
        g.drawText(hz < 1000 ? juce::String(hz) : juce::String(hz / 1000) + "k", juce::Rectangle<float>(area.getX() - 30.0f, y - 7.0f, 26.0f, 14.0f), juce::Justification::centredRight);
    }
    drawPlayHead(g, area, t->stats, seconds);
}

//==============================================================================
void HistoryPanel::update(std::shared_ptr<const AlbumView> v, int track, double playSeconds)
{
    if (v == view && track == selected && playSeconds == seconds)
        return;
    view = std::move(v);
    selected = track;
    seconds = playSeconds;
    repaint();
}

void HistoryPanel::paint(juce::Graphics& g)
{
    const auto* p = trackOf(view, selected);
    auto area = drawFrame(g, getLocalBounds().toFloat(), "Loudness, correlation below",
                          p != nullptr ? "track " + juce::String(selected + 1) : juce::String());
    if (p == nullptr)
        return;
    const auto& t = p->stats;
    area = area.withTrimmedBottom(16.0f).withTrimmedLeft(30.0f).withTrimmedRight(8.0f);
    drawTimes(g, area, t.end - t.start);
    const auto phase = area.removeFromBottom(area.getHeight() * 0.22f);

    // 40 dB, as high as the track or the target needs.
    const auto top = 5.0f * std::ceil((juce::jmax(t.momentaryMax, view->album.usedTarget) + 1.0f) / 5.0f);
    const auto yOf = [&](float db) { return juce::jmap(juce::jlimit(top - 40.0f, top, db), top - 40.0f, top, area.getBottom(), area.getY()); };
    g.setColour(dim);
    g.setFont(uiFont(11.0f));
    for (auto db = top - 10.0f; db > top - 40.0f; db -= 10.0f)
        g.drawText(juce::String(juce::roundToInt(db)), juce::Rectangle<float>(area.getX() - 30.0f, yOf(db) - 7.0f, 26.0f, 14.0f), juce::Justification::centredRight);

    const auto first = juce::roundToInt(t.start / frameSeconds);
    const auto last = juce::jmin((int) view->loudness.size(), juce::roundToInt(t.end / frameSeconds));
    const auto xOf = [&](double frame) { return area.getX() + (float) ((frame - first) / juce::jmax(1, last - first)) * area.getWidth(); };
    const auto draw = [&](int frames, juce::Colour colour, float thickness)
    {
        juce::Path path;
        double sum = 0.0;
        for (int i = first; i < last; ++i)
        {
            sum += dbToPower(view->loudness[(size_t) i]);
            if (i - first >= frames)
                sum -= dbToPower(view->loudness[(size_t) (i - frames)]);
            const auto y = yOf((float) (10.0 * std::log10(juce::jmax(1.0e-10, sum / juce::jmin(frames, i - first + 1)))));
            if (i == first) path.startNewSubPath(xOf(i), y);
            else            path.lineTo(xOf(i), y);
        }
        g.setColour(colour);
        g.strokePath(path, juce::PathStrokeType(thickness));
    };
    draw(4, dim.withAlpha(0.6f), 1.0f);
    draw(30, text, 1.5f);
    g.setColour(red);
    g.fillRect(area.getX(), yOf(t.lufs), area.getWidth(), 1.0f);
    const float dashes[] = { 4.0f, 4.0f };
    g.setColour(cyan.withAlpha(0.7f));
    g.drawDashedLine({ area.getX(), yOf(view->album.usedTarget), area.getRight(), yOf(view->album.usedTarget) }, dashes, 2);

    // The places the first recommendation is about.
    if (p->limitedByPeak)
    {
        const auto allowed = view->album.plan.ceilingDb - juce::jmin(p->wantedGainDb, maxCorrectionDb);
        g.setColour(amber);
        for (const auto& m : t.peakBySecond)
            if (m.db > allowed + 0.05f)
                g.fillRect(xOf(m.time / frameSeconds) - 1.0f, area.getY(), 2.0f, 6.0f);
    }

    const auto middle = phase.getCentreY();
    g.setColour(lineColour.brighter(0.3f));
    g.fillRect(phase.getX(), middle, phase.getWidth(), 1.0f);
    const auto perPixel = juce::jmax(1.0, (double) (last - first) / juce::jmax(1.0f, phase.getWidth()));
    for (auto at = (double) first; at < last; at += perPixel)
    {
        auto lowest = 1.0f;
        for (auto i = (size_t) at; i < juce::jmin((size_t) (at + perPixel) + 1, (size_t) last); ++i)
            lowest = juce::jmin(lowest, view->correlation[i]);
        const auto y = middle - lowest * phase.getHeight() * 0.45f;
        g.setColour(lowest < -0.05f ? red : green.withAlpha(0.7f));
        g.fillRect(xOf(at), juce::jmin(middle, y), 1.0f, juce::jmax(1.0f, std::abs(y - middle)));
    }
    drawPlayHead(g, area.getUnion(phase), t, seconds);
}
