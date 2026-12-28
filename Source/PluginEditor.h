#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "Panels.h"
#include "AdvancedPanel.h"
#include "OwnAnalysisPanel.h"
#include "TakesPanel.h"
#include "SplitPanel.h"
#include "Theme.h"

/** Loudness of the whole album over time, with the tracks found and the play head. */
class AlbumOverview : public juce::Component, public juce::SettableTooltipClient
{
public:
    AlbumOverview();
    void update(std::shared_ptr<const AlbumView>, double playSeconds, float target, int selected);
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    /** A click: the track and the place on the timeline. */
    std::function<void(int, double)> onClick;

    struct PlayerState
    {
        bool recording = false, shown = false, playing = false, canPlay = false, corrected = true, difference = false, mono = false;
        double seconds = -1.0;
        juce::String info;
        bool operator==(const PlayerState& o) const
        {
            return std::tie(recording, shown, playing, canPlay, corrected, difference, mono, seconds, info) == std::tie(o.recording, o.shown, o.playing, o.canPlay, o.corrected, o.difference, o.mono, o.seconds, o.info);
        }
    };
    void setPlayer(const PlayerState&);

    /** The part of the timeline to draw, in seconds: from the first song to the last. However long
        the transport runs on in silence, the songs keep their size. */
    static juce::Range<double> songRange(const AlbumView&);

    /** On: every pixel, with peaks, average and scales. Off: the bars of the logo. */
    juce::ToggleButton detailToggle { "Detail" };

    /** Below 1 shows less of the album and more of its detail. The place at this time stays where it is. */
    void zoom(double factor, double around);
    void showAll();
    /** Marks a place and shows it from close enough to see it. */
    void showPlace(double from, double to);
    juce::Range<double> getMarked() const { return marked; }
    juce::Range<double> getShown() const { return shown; }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** Without a DAW: the sound card instead of Record. */
    void useFiles();
    juce::TextButton soundCardButton { "Output" };

    juce::ToggleButton recordToggle { "Record" }, sameToggle { "Match volume" };
    juce::TextButton playButton { "Play" }, originalButton { "A  Original" }, correctedButton { "B  Corrected" }, differenceButton { "C  Difference" }, monoButton { "Mono" };

private:
    static constexpr float edge = 14.0f;
    juce::Rectangle<float> plotArea() const;
    void paintBars(juce::Graphics&, juce::Rectangle<float>) const;
    void paintDetail(juce::Graphics&, juce::Rectangle<float>) const;
    void paintTimes(juce::Graphics&, juce::Rectangle<float>) const;
    float xOf(double time) const;
    double timeAt(float x) const;
    float yOf(float db) const;
    float strengthOf(int track) const { return track == selected ? 1.0f : 0.5f; }
    void setZoom(juce::Range<double>);
    void follow(double from, double to);
    double middleOfZoom() const;
    juce::Range<double> all { 0.0, 60.0 }, shown { 0.0, 60.0 };
    bool isZoomed = false;
    juce::Range<double> marked;   // the passage of a clicked advice, or empty
    bool files = false;
    double hovered = -1.0;        // the time under the mouse
    juce::TextButton outButton { "-" }, inButton { "+" }, allButton { "All" };
    PlayerState player;
    juce::Rectangle<int> infoArea;
    std::shared_ptr<const AlbumView> view;
    double seconds = -1.0;
    float targetLufs = -14.0f;
    int selected = -1;
};

/** Average spectrum of the album against the selected track, with the bands. */
class SpectrumPanel : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    SpectrumPanel();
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

/** The advice. Its times can be clicked. */
class AdviceText : public juce::TextEditor
{
public:
    void mouseMove(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    std::vector<norm::TimeLink> links;   // by letter of the whole text
    std::function<void(double, double)> onPlace;

private:
    const norm::TimeLink* linkAt(juce::Point<int>) const;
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
    juce::Label serviceLabel { {}, "Service" }, urlLabel { {}, "API address" }, keyLabel { {}, "API key" }, modelLabel { {}, "Model" }, status;
    juce::TextEditor url, key;
    juce::ComboBox service, model;
    void showService();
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
    void showAdvanced() { advanced.open(); }
    void showAiSettings() { aiSettings.open(); }
    void showOwnAnalysis() { ownAnalysis.open(); }
    TakesPanel& getTakesPanel() { return takes; }
    int getSelectedTrack() const { return selected; }
    void showSplit(const juce::StringArray& paths) { splitPanel.split(paths); }
    void showExport(const juce::File& folder) { splitPanel.exportTo(folder); }
    SplitPanel& getSplitPanel() { return splitPanel; }
    AlbumOverview& getOverview() { return overview; }
    AdviceText& getAdviceText() { return adviceText; }
    /** To a place of the timeline: selects its song, marks it, and plays it when it can, from a little before. */
    void goTo(double from, double to);

    bool isInterestedInFileDrag(const juce::StringArray& paths) override { return files ? LoudnalyzerProcessor::canLoad(paths) : SplitPanel::canRead(paths); }
    void filesDropped(const juce::StringArray& paths, int, int) override { files ? processor.loadFiles(paths) : splitPanel.split(paths); }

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
    void chooseFiles();
    /** The app without a DAW: other buttons, columns and texts. */
    void useFiles();
    /** The corrected sound is what is heard and exported. Not with files that are still being read. */
    bool isCorrecting() const;
    void setParameter(const char* id, float value);
    juce::String statusText() const;
    juce::String modeText() const;
    void updatePlayer();
    void followListening();
    void showAdvice();
    juce::String recommendationOf(int row) const;
    void showTitles();
    void editTitle(int row);
    void showTrackMenu(int row);
    void savePdf();
    bool hasNotes(int track) const;

    LoudnalyzerProcessor& processor;
    ui::Look look;
    std::shared_ptr<const AlbumView> view;
    int selected = 0;
    const bool files;    // no DAW
    int followed = -1;   // the track that is being measured, to show it when it starts

    ui::StepButton measureButton { 1, "Listen" }, applyButton { 2, "Correct the sound" };
    juce::TextButton splitButton { "Export as split tracks" };
    juce::TextButton clearButton { "Reset measurement" }, copyButton { "Copy all" }, pdfButton { "PDF report" }, advancedButton { "Advanced" };
    juce::ComboBox profileBox;

    struct Knob
    {
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };
    Knob target, ceiling, lowCut, highCut, compression, silence, gap;
    juce::ToggleButton peakToggle { "Peak control" }, upwardToggle { "Upward compression" }, edgeToggle { "Low and high cut" }, multibandToggle { "Multiband" }, glueToggle { "Glue" }, monoToggle { "Mono repair" }, toneToggle { "Tone match" };
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> toggleAttachments;

    AlbumOverview overview;
    SpectrumPanel spectrum;
    SpectrogramPanel spectrogram;
    HistoryPanel history;
    StereoPanel stereo;
    std::array<juce::TextButton, 3> detailButtons;
    juce::TableListBox table;
    juce::TextButton askButton { "Ask AI engineer" }, aiSettingsButton { "AI settings" };
    AdviceText adviceText;
    juce::String shownAdvice;
    juce::StringArray titles;   // of the songs, by row
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String saved;          // said for a while after a report was written
    juce::uint32 savedAt = 0;
    AiSettingsPanel aiSettings;
    SplitPanel splitPanel { processor };
    OwnAnalysisPanel ownAnalysis { processor };
    juce::TextButton ownAnalysisButton { "Run my own AI analysis" };
    AdvancedPanel advanced { processor.parameters };
    TakesPanel takes { processor };
    juce::TextButton takesButton { "Takes" };
    juce::Rectangle<int> logoArea, stepArea, modeArea, targetCard, soundCard, findCard, tableCard, statusArea, meterArea, adviceCard;
    float limiterDb = 0.0f, limiterPlannedDb = 0.0f;   // both 0 or below
    int limiterHold = 0;

    juce::TooltipWindow tooltips { this, 600 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LoudnalyzerEditor)
};
