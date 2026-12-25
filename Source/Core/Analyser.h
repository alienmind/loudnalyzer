#pragma once

#include <juce_dsp/juce_dsp.h>
#include <vector>
#include "Common.h"

namespace norm
{
    /** Measurements of 100 ms of audio at a fixed place on the host timeline. */
    struct Frame
    {
        int index = 0;             // timeline position / 100 ms
        bool ofOutput = false;     // measured after the processing, not before
        bool valid = false;
        float kPower = 0.0f;       // K-weighted mean square, summed over the channels
        float peak = 0.0f;         // true peak, linear
        float ll = 0.0f, rr = 0.0f, lr = 0.0f;
        std::array<float, numThirds> thirds {};   // mean square per third octave, averaged over the channels
        std::array<float, numThirds> cross {};    // the same of left times right: divided by thirds it is the correlation
        bool crossKnown = false;                  // not in projects saved before it existed
    };

    /** Audio thread: turns blocks into Frames and queues them. Any other single thread pops.
        Frames are aligned to the timeline, so playing a place again replaces its frames, and
        the album can be measured in any order. */
    class Analyser
    {
    public:
        Analyser();

        void prepare(double sampleRate, int channels);

        /** Audio thread. position is the timeline sample of the first sample. */
        void push(const float* const* data, int channels, int numSamples, juce::int64 position, bool ofOutput);

        /** Audio thread: the next push starts afresh. */
        void interrupt() { expected = std::numeric_limits<juce::int64>::min(); }

        /** Consumer thread. */
        bool pop(Frame&);

        int getLostFrames() const { return lostFrames.load(); }

    private:
        void restart(juce::int64 position);
        void finishFrame();

        // About 7 minutes: a bounce runs many times faster than real time and must not outrun
        // the analysis thread.
        static constexpr int queueSize = 4096;
        juce::AbstractFifo fifo { queueSize };
        std::vector<Frame> queue;
        std::atomic<int> lostFrames { 0 };

        int hop = 4800, numChannels = 2;
        juce::int64 expected = std::numeric_limits<juce::int64>::min();
        bool output = false, whole = false;   // whole: this frame was seen from its first sample
        int filled = 0;

        Biquad shelf, highPass;
        struct Channel { Biquad::State shelf, highPass; TruePeak truePeak; std::vector<float> ring; };
        std::array<Channel, 2> channel;

        double kSum = 0, llSum = 0, rrSum = 0, lrSum = 0;
        float peak = 0;

        std::unique_ptr<juce::dsp::FFT> fft;
        int ringPos = 0;
        std::vector<float> window;
        std::array<std::vector<float>, 2> fftData;
        double fftScale = 1.0;
        struct Slice { double fromBin, toBin; };
        std::array<Slice, numThirds> slices {};
    };
}
