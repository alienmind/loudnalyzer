#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "Panels.h"
#include "AdvancedPanel.h"
#include "HelpPanel.h"
#include "SplitPanel.h"
#include "Theme.h"

/** Loudness of the whole album over time, with the tracks found and the play head. */
class AlbumOverview : public juce::Component, public juce::SettableTooltipClient
{
public:
    void update(std::shared_ptr<const AlbumView>, double playSeconds, float target, int selected);
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    std::function<void(int)> onSelect;

private:
    static constexpr float edge = 14.0f;
    double length() const;
    std::shared_ptr<const AlbumView> view;
    double seconds = -1.0;
    float targetLufs = -14.0f;
    int selected = -1;
};

/** Average spectrum of the album against the selected track, with the bands. */
class SpectrumPanel : public juce::Component
{
public:
    void update(std::shared_ptr<const AlbumView>, int selected, bool multiband, const LoudnalyzerProcessor&);
    void paint(juce::Graphics&) override;

private:
    std::shared_ptr<const AlbumView> view;
    int selected = -1;
    bool multiband = true;
    std::array<float, norm::numBands> reduction {};
    std::array<float, norm::numThirds> now {};   // dB against the short term loudness
    bool hearsSomething = false;
};

/** Where the user brings their own AI key. */
class AiSettingsPanel : public juce::Component
{
public:
    AiSettingsPanel();
    void paint(juce::Graphics&) override;
    void resized() override;
    void open();

private:
    ai::Account typed() const;
    void loadModels();

    ai::AccountStore store;
    juce::Label urlLabel { {}, "API address" }, keyLabel { {}, "API key" }, modelLabel { {}, "Model" }, status;
    juce::TextEditor url, key;
    juce::ComboBox model;
    juce::TextButton listButton { "List models" }, saveButton { "Save" }, cancelButton { "Cancel" };
    ai::Client client;
};

class LoudnalyzerEditor : public juce::AudioProcessorEditor,
                          public juce::FileDragAndDropTarget,
                          private juce::Timer,
                          private juce::TableListBoxModel
{
public:
    explicit LoudnalyzerEditor(LoudnalyzerProcessor&);
    ~LoudnalyzerEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

    /** Reads the processor and redraws. The timer does this 15 times a second. */
    void refresh();

    /** 0 spectrum, 1 spectrogram, 2 history. */
    void showDetail(int);
    void showHelp(int page) { help.open(page); }
    void showAdvanced() { advanced.open(); }
    void showSplit(const juce::StringArray& paths) { splitPanel.split(paths); }

    bool isInterestedInFileDrag(const juce::StringArray& paths) override { return SplitPanel::canRead(paths); }
    void filesDropped(const juce::StringArray& paths, int, int) override { splitPanel.split(paths); }

private:
    void timerCallback() override { refresh(); }

    int getNumRows() override;
    void paintRowBackground(juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell(juce::Graphics&, int row, int column, int w, int h, bool selected) override;
    juce::Component* refreshComponentForCell(int row, int column, bool selected, juce::Component*) override;
    void selectedRowsChanged(int row) override;
    void cellClicked(int row, int column, const juce::MouseEvent&) override;
    juce::String getCellTooltip(int row, int column) override;

    void setMode(int);
    void setParameter(const char* id, float value);
    juce::String statusText() const;
    juce::String modeText() const;
    void showAdvice();
    bool hasNotes(int track) const;

    LoudnalyzerProcessor& processor;
    ui::Look look;
    std::shared_ptr<const AlbumView> view;
    int selected = 0;

    ui::StepButton measureButton { 1, "Listen" }, applyButton { 2, "Correct the sound" }, splitButton { 3, "Split into songs" };
    juce::TextButton clearButton { "Clear" }, copyButton { "Copy table" }, helpButton { "?" }, advancedButton { "Advanced" };
    juce::ComboBox profileBox;

    struct Knob
    {
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };
    Knob target, ceiling, lowCut, highCut, compression, silence, gap;
    juce::ToggleButton equalToggle { "Equal tracks" }, edgeToggle { "Low and high cut" }, multibandToggle { "Multiband" }, glueToggle { "Glue" };
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> toggleAttachments;

    AlbumOverview overview;
    SpectrumPanel spectrum;
    SpectrogramPanel spectrogram;
    HistoryPanel history;
    StereoPanel stereo;
    std::array<juce::TextButton, 3> detailButtons;
    juce::TableListBox table;
    juce::TextButton askButton { "Ask AI engineer" }, aiSettingsButton { "AI settings" };
    juce::TextEditor adviceText;
    juce::String shownAdvice;
    AiSettingsPanel aiSettings;
    HelpPanel help;
    SplitPanel splitPanel { processor };
    AdvancedPanel advanced { processor.parameters };
    juce::Rectangle<int> logoArea, stepArea, modeArea, targetCard, soundCard, findCard, tableCard, statusArea, meterArea, adviceCard;
    float limiterDb = 0.0f;
    int limiterHold = 0;

    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LoudnalyzerEditor)
};
