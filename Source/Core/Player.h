#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <functional>
#include <map>
#include <vector>
#include "Chain.h"

namespace norm
{
    /** Records what the host plays into a temporary file, only when the user asks for it, and plays it
        back while the host is stopped: original (A) and corrected (B) side by side, so changing between
        them is instant. Both take the way of an export, through a Chain each. The file goes away with
        the plugin. One thread of its own does all reading, writing and processing. */
    class Player : private juce::Thread
    {
    public:
        Player();
        ~Player() override;

        // Message thread.
        /** Off also deletes what was recorded. */
        void setRecording(bool);
        bool isRecording() const { return recording.load(); }
        void clear();
        /** Whether this second of the timeline was recorded, without a hole where the disk was too slow. */
        bool has(double seconds) const;
        /** The same for all of a piece. */
        bool hasAll(double from, double to) const;

        void play(double from, double to);
        void stop() { playing = false; }
        bool isPlaying() const { return playing.load(); }
        /** The place that is heard, or where it is about to start. */
        double getSeconds() const;
        /** Asked to play, but the host does not call the plugin while it is stopped. */
        bool isStuck() const;

        enum class Problem { none, diskFull, tooSlow };
        Problem getProblem() const { return problem.load(); }

        std::atomic<bool> corrected { true }, sameLoudness { true };
        /** Instead of the corrected sound, only what it adds to and takes from the original: without its gain, and without
            the low and high cut. */
        std::atomic<bool> difference { false };
        /** Both sides together on both speakers, as a mono speaker plays it. */
        std::atomic<bool> mono { false };

        // What the corrected side does to the sound that is heard, in dB. All 0 while the original is heard.
        float getBandReduction(int band) const { return heardWork.bands[(size_t) band].load(); }
        float getGlueReduction() const { return heardWork.glue.load(); }
        float getLift() const { return heardWork.lift.load(); }
        /** Deepest since the last call. */
        float takeLimiterReduction() { return heardWork.limiter.exchange(0.0f); }

        // Any thread but the audio thread.
        /** changeDb: how much louder the corrected song is than the original. */
        void setPlan(const Plan&, float changeDb);
        /** Recorded audio still on its way to the disk. */
        bool isBusy() const { return recorded.getNumReady() > 0 || unsaved.load(); }
        /** Puts sound on the recording that does not come from the host, two sides, and waits while there is no room for it.
            False when keepGoing says so, or when the disk is full. Only while the host never plays, and from one thread. */
        bool store(const float* const* data, int numSamples, juce::int64 position, double sampleRate, const std::function<bool()>& keepGoing);

        /** One second of what was recorded, left and right in turn. False when it was not recorded. */
        bool readSecond(int second, std::vector<float>& frames);
        double getRecordedRate() const { const juce::ScopedLock sl(fileLock); return tapeRate; }
        juce::File getFile() const { const juce::ScopedLock sl(fileLock); return file; }
        int getNumChannels() const { return numChannels.load(); }
        /** Goes up whenever the recording changes. */
        int getChanges() const { return changes.load(); }

        // Audio thread, except prepare().
        void prepare(double sampleRate, int channels);
        void capture(const float* const* data, int channels, int numSamples, juce::int64 position);
        /** Silent from this very block on: the host plays or exports. */
        void cut();
        /** Replaces the audio while playing. Leaves it alone otherwise. */
        void render(float* const* data, int channels, int numSamples);
        /** The place that was heard last, or below 0. Unlike getSeconds() it never waits. */
        double getHeardSeconds() const { return playing.load() ? heard.load() : -1.0; }

    private:
        static constexpr int blockSize = 256;
        // An export runs up to some 200 times faster than real time, so this has to hold a good fraction of a second.
        static constexpr int numRecorded = 8192, numPlayed = 256;
        static constexpr int maxChunks = 4 * 3600;
        static constexpr float headroom = 4.0f;   // the file holds 24 bit integers, a master bus can go over 0 dB

        struct Recorded { juce::int64 position = 0, lostFrom = 0, lostTo = 0; double rate = 0.0; int size = 0; float data[2][blockSize]; };
        struct Work { std::array<float, numBands> bands {}; float glue = 0.0f, lift = 0.0f, limiter = 0.0f; };
        struct Played { int request = 0; bool last = false; juce::int64 position = 0; Work work; float a[2][blockSize], b[2][blockSize], c[2][blockSize]; };

        void run() override;
        bool saveRecorded();
        void addHole(juce::int64 lostFrom, juce::int64 lostTo);
        void fillHole(int second, int first, int size);
        bool isWhole(int second) const { return slots[(size_t) second] != unknown && holes.count(second) == 0; }
        void tellLoss();
        void openChunk(int);
        void saveChunk();
        void eraseFile();
        void readTape(juce::int64 position, int numSamples, float* const* out);
        bool prepareBlocks();

        std::atomic<bool> recording { false }, playing { false }, eraseWanted { false }, erasing { false }, unsaved { false };
        std::atomic<bool> stopped { false };  // no room on the disk: keep what is there
        std::atomic<Problem> problem { Problem::none };

        // Audio thread to file.
        juce::AbstractFifo recorded { numRecorded };
        std::vector<Recorded> recordedBlocks;
        static constexpr auto nowhere = std::numeric_limits<juce::int64>::min();
        juce::int64 expected = nowhere;
        juce::int64 lostFrom = 0, lostTo = 0;   // dropped because the queue was full, and not told to the thread yet

        // The file: one chunk per second of the timeline, in the order they came. Silent ones are not stored.
        static constexpr int unknown = -2, silent = -1;
        mutable juce::CriticalSection indexLock;
        std::vector<int> slots;               // place in the file of every second
        std::map<int, juce::Range<int>> holes;   // seconds where blocks were dropped, and which frames were not recorded since
        std::vector<int> freeSlots;
        int nextSlot = 0;
        double tapeRate = 0.0;
        mutable juce::CriticalSection fileLock;   // the file and its format. Taken before indexLock, never by the audio thread
        std::atomic<int> changes { 0 };
        juce::File file;
        std::unique_ptr<juce::FileOutputStream> writer;
        std::unique_ptr<juce::FileInputStream> reader;
        int chunk = -1, chunkFrames = 0;      // the one in memory
        std::vector<float> chunkData;         // left and right in turn
        std::vector<char> bytes;

        // File to audio thread.
        mutable juce::CriticalSection requestLock;
        double requestFrom = 0.0, requestTo = 0.0;
        juce::uint32 requestTime = 0;
        Plan plan;
        std::atomic<int> request { 0 };
        std::atomic<float> change { 0.0f };
        juce::AbstractFifo played { numPlayed };
        std::vector<Played> playedBlocks;
        std::atomic<double> rate { 48000.0 }, heard { -1.0 };
        std::atomic<int> numChannels { 2 };
        struct { std::array<std::atomic<float>, numBands> bands {}; std::atomic<float> glue { 0.0f }, lift { 0.0f }, limiter { 0.0f }; } heardWork;

        // The player's thread.
        int current = 0;                      // request being worked on
        bool finished = true;
        double outRate = 0.0, from = 0.0, to = 0.0;
        juce::int64 outPosition = 0, tapePosition = 0;
        Chain original, processed, untouched;
        std::array<juce::WindowedSincInterpolator, 2> resampler;
        std::vector<float> resampleIn[2];

        // Audio thread.
        bool holding = false;                 // the oldest block in the queue is being played
        int offset = 0, heardRequest = 0;
        float fade = 0.0f, side = 1.0f, only = 0.0f, fold = 0.0f, gainA = 1.0f, gainB = 1.0f;
    };
}
