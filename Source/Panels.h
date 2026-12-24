#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

/** Stereo field of what plays now, as a half circle: up is mono, the sides are left and right, flat
    on the floor is out of phase. With correlation, balance and the level of both channels. */
class StereoPanel : public juce::Component, public juce::SettableTooltipClient
{
public:
    StereoPanel();
    void update(norm::Scope&, float correlation);
    void paint(juce::Graphics&) override;

private:
    static constexpr int maxPoints = 6000;
    std::vector<norm::Scope::Point> points;
    size_t newest = 0;
    bool wasEmpty = true;
    std::array<float, 2> peakDb { norm::silenceDb, norm::silenceDb }, heldDb = peakDb, rmsDb = peakDb;
    std::array<int, 2> held {};
    float correlation = 0.0f, balanceDb = 0.0f;
};

/** Every second of the selected track against its third octaves. */
class SpectrogramPanel : public juce::Component
{
public:
    void update(std::shared_ptr<const AlbumView>, int selected, double playSeconds);
    void paint(juce::Graphics&) override;

private:
    std::shared_ptr<const AlbumView> view;
    int selected = -1;
    double seconds = -1.0;
    juce::Image image;
};

/** Loudness and correlation through the selected track, and the peaks that hold it back. */
class HistoryPanel : public juce::Component
{
public:
    void update(std::shared_ptr<const AlbumView>, int selected, double playSeconds);
    void paint(juce::Graphics&) override;

private:
    std::shared_ptr<const AlbumView> view;
    int selected = -1;
    double seconds = -1.0;
};
