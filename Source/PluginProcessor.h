#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include "Ai/Engineer.h"
#include "Core/SongClock.h"
#include "Core/Album.h"
#include "Core/Analyser.h"
#include "Core/Chain.h"
#include "Core/FileAlbum.h"
#include "Core/Takes.h"
#include "Core/Player.h"
#include "Core/Profiles.h"
#include "Core/Scope.h"

/** What the editor draws. Made on the analysis thread and never changed afterwards. */
struct AlbumView
{
    norm::AlbumPlan album;
    std::vector<norm::TrackStats> results;   // same order as album.tracks; -100 LUFS: not played yet
    std::vector<float> loudness;             // LUFS of each 100 ms, -100 where silent or not measured
    std::vector<float> correlation;          // the same frames, 0 where silent or not measured
    bool exact = false;                      // the songs are files: nothing was searched for
    bool listening = false;                  // measuring right now: the album is not complete
    std::vector<double> joins;
    ai::Notes notes;                         // empty, or one entry per track
    bool notesAreOld = false;                // the album was measured again since
};

class LoudnalyzerProcessor : public juce::AudioProcessor,
                             private juce::Thread,
                             private juce::AudioProcessorParameter::Listener,
                             private juce::AsyncUpdater
{
public:
    LoudnalyzerProcessor();
    ~LoudnalyzerProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // Any thread except the audio thread.
    std::shared_ptr<const AlbumView> getView() const;
    void clearAlbum();
    void setTrim(const norm::TrackStats&, float db);
    /** Only the gain for this song, or everything again. */
    void setGainOnly(const norm::TrackStats&, bool);
    void joinWithNext(const norm::TrackStats&);
    void splitAgain(const norm::TrackStats&);
    /** Message thread: the titles are part of it. */
    juce::String getReport() const;
    norm::Settings readSettings() const;

    /** Message thread. Sets target and ceiling to those of norm::profiles[index]. */
    void setProfile(int index);
    /** Index in norm::profiles, or -1 when target and ceiling were set by hand. */
    int getProfile() const;

    /** Texts of this album for its files: saved with the project. Message thread. */
    juce::String getAlbumText(const juce::Identifier& id) const { return parameters.state[id].toString(); }
    void setAlbumText(const juce::Identifier&, const juce::String&);
    /** Song titles, one line per track, in the order of the album. Message thread. They never go to the AI. */
    static constexpr const char* titlesText = "fileTitles";
    juce::StringArray getTitles() const { return juce::StringArray::fromLines(getAlbumText(titlesText)); }
    void setTitle(int track, const juce::String&);
    /** A choice that is no parameter: remembered for all projects. Message thread. */
    static juce::var getOption(const juce::Identifier&);
    static void setOption(const juce::Identifier&, const juce::var&);
    /** Message thread. How the album is drawn, saved with the project. Not a parameter: it changes no sound. */
    void setDetailed(bool);
    bool isDetailed() const;

    /** The app without a DAW: the album comes from files, and is always corrected. Set by the wrapper, or by a test. */
    void useFiles();
    bool usesFiles() const { return filesOnly; }
    /** Message thread. Several files or a folder: a song each. One file: a whole album. Replaces the album that is open,
        unless there is something wrong with the files: getLoadError(). Reading them goes on after this returns. */
    void loadFiles(const juce::StringArray& paths);
    static bool canLoad(const juce::StringArray& paths);
    bool isLoading() const { const juce::ScopedLock sl(albumLock); return loading; }   // with the lock: the view is complete once it says no
    float getLoadProgress() const { return loadProgress.load(); }
    juce::String getLoadError() const;
    /** Where the last files came from. Message thread. */
    juce::File getFilesFolder() const { return filesFolder; }
    /** Shows the choice of the sound card. Set by the app. */
    std::function<void()> showAudioSettings;

    /** Message thread. Record what the host plays in Listen, to compare original and corrected here. Saved with the project. */
    void setRecording(bool);
    /** Message thread. Plays from this place to the end of its song. False in Listen, when it was not recorded, or
        when the host plays. */
    bool playFrom(double seconds);
    /** Whether at least one track was recorded from start to end, and no more is coming in. */
    bool canExportTracks() const;
    /** The levels of recorded songs are being measured, so gains can still change a little. */
    bool isMeasuringLevels() const { return shapeMeter.busy; }
    norm::Player player;

    /** Message thread. Sends the measurements to the user's AI service. The answer ends up in the
        view, an error in getAiError(). */
    void askEngineer();
    /** The same by hand, with any AI: the request as a text, and what it answered. The error is empty when it was usable. */
    juce::String getOwnRequest();
    juce::String useOwnAnswer(const juce::String& reply);
    /** Message thread. Measurements that were kept. Saved with the project; the app without a DAW has one list for all. They stay when
        the album is cleared: a new mix is measured after that. */
    std::vector<norm::Take> getTakes() const;
    void setTakes(const std::vector<norm::Take>&);
    bool isAskingEngineer() const { return asking.load(); }
    void stopAsking();
    int getAskingSeconds() const { return (int) ((juce::Time::getMillisecondCounter() - askedAt) / 1000); }
    juce::String getAiError() const;

    /** Takes in the queued measurements and plans again when something changed. The analysis
        thread does this 10 times a second. */
    void update(bool force = false);

    /** For the meters, written 10 times a second. */
    struct Live
    {
        std::atomic<float> momentary { norm::silenceDb }, shortTerm { norm::silenceDb }, peakDb { norm::silenceDb }, correlation { 0.0f };
        std::atomic<double> seconds { -1.0 };
        std::atomic<bool> playing { false }, hasTimeline { true };
        std::array<std::atomic<float>, norm::numThirds> thirds {};
    };
    Live live;
    // Of what is heard now: from the host, or from the player while that plays.
    double getLiveSeconds() const { return player.isPlaying() ? player.getSeconds() : live.seconds.load(); }
    bool isHeard() const { return live.playing || player.isPlaying(); }
    float getBandReduction(int band) const { return player.isPlaying() ? player.getBandReduction(band) : chain.getBandReduction(band); }
    float getGlueReduction() const { return player.isPlaying() ? player.getGlueReduction() : chain.getGlueReduction(); }
    float getLift() const { return player.isPlaying() ? player.getLift() : chain.getLift(); }
    float takeLimiterReduction() { const auto ofChain = chain.takeLimiterReduction(), ofPlayer = player.takeLimiterReduction(); return player.isPlaying() ? ofPlayer : ofChain; }
    norm::Chain chain;
    norm::Scope scope;
    int getLostFrames() const { return analyser.getLostFrames(); }

    juce::AudioProcessorValueTreeState parameters;

    /** What the user last chose, for the next new plugin. A saved project keeps its own. The tests put another file here. */
    static juce::File& optionsFile();

    static constexpr const char* modeId = "mode";
    static constexpr const char* targetId = "target";
    static constexpr const char* ceilingId = "ceiling";
    static constexpr const char* upwardId = "upward";
    static constexpr const char* peakId = "peakControl";
    static constexpr const char* edgeId = "edgeFilters";
    static constexpr const char* lowCutId = "lowCut";
    static constexpr const char* highCutId = "highCut";
    static constexpr const char* multibandId = "multiband";
    static constexpr const char* compressionId = "maxCompression";
    static constexpr const char* glueId = "glue";
    static constexpr const char* monoId = "monoRepair";
    static constexpr const char* toneId = "toneMatch";
    static constexpr const char* silenceId = "silence";
    static constexpr const char* gapId = "minGap";

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void run() override;

    // Only what the user changes by hand starts and ends a gesture: not automation, and not a project that loads.
    void parameterValueChanged(int, float) override {}
    void parameterGestureChanged(int index, bool starting) override;
    void handleAsyncUpdate() override { saveOptions(); }
    void loadOptions();
    void saveOptions();
    std::vector<std::atomic<bool>> touched;   // by parameter index: to be saved
    std::atomic<bool> detailTouched { false };

    void process(juce::AudioBuffer<float>&, bool bypassed);

    // Audio thread, and hand-over to and from it.
    norm::SongClock songClock;
    norm::Analyser analyser;
    norm::Analyser playerAnalyser;   // only for the live meters: the player never changes a measurement
    void showLive(const norm::Frame&, bool ofPlayer);
    bool recentOfPlayer = false;
    norm::TripleBuffer<norm::Plan> planForAudio;
    std::atomic<float>* mode = nullptr;

    std::atomic<int> chosenProfile { -1 };   // several share their numbers, so those alone do not tell

    // The album. Never locked by the audio thread.
    mutable juce::CriticalSection albumLock;
    norm::AlbumMap input, output;
    std::vector<double> joins;
    norm::SongChoices choices;
    norm::Settings settings;
    bool changed = true;
    juce::uint32 lastPlanTime = 0, lastInputTime = 0;
    double lastInputSeconds = -1.0;
    bool wasListening = false;
    std::array<norm::Frame, 30> recent {};
    int recentCount = 0;

    ai::Notes notes;
    juce::String requestedAlbum;           // the one the last request by hand was about
    juce::String notesReply, notesAlbum;   // as answered, and the album it was about
    juce::String aiError;
    std::atomic<bool> asking { false };
    juce::uint32 askedAt = 0;

    mutable juce::CriticalSection viewLock;
    std::shared_ptr<const AlbumView> view = std::make_shared<AlbumView>();

    ai::Client engineer;

    /** Measures recorded songs as they reach their gain, one after the other, while the host is stopped. So a gain never
        changes while it is heard in an export. */
    class ShapeMeter : public juce::Thread
    {
    public:
        explicit ShapeMeter(LoudnalyzerProcessor& p) : juce::Thread("Loudnalyzer levels"), owner(p) {}
        std::atomic<bool> busy { false };
    private:
        void run() override;
        LoudnalyzerProcessor& owner;
    };
    ShapeMeter shapeMeter { *this };
    bool measureNext();

    /** Reads the files into the measurement and the recording. */
    class FileLoader : public juce::Thread
    {
    public:
        explicit FileLoader(LoudnalyzerProcessor& p) : juce::Thread("Loudnalyzer files"), owner(p) {}
        norm::FileAlbum album;   // set while the thread does not run
    private:
        void run() override;
        juce::String load();
        LoudnalyzerProcessor& owner;
    };
    FileLoader fileLoader { *this };
    bool filesOnly = false;
    juce::File filesFolder;
    std::atomic<bool> loading { false };
    std::atomic<float> loadProgress { 0.0f };
    // With the album, under its lock.
    std::vector<juce::Range<double>> fileSongs;   // empty: the songs are found by silence
    double loadedTo = 0.0;
    juce::String loadError;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LoudnalyzerProcessor)
};
