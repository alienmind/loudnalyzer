#include "Player.h"
#include <utility>

namespace norm
{
    namespace
    {
        constexpr double runIn = 1.5;                        // seconds for the compressors to settle before the first sound
        constexpr juce::int64 keepFree = 2000000000;         // bytes left on the disk
        constexpr int bytesPerFrame = 6;
        const juce::String prefix = "Loudnalyzer-", suffix = ".recording";
    }

    Player::Player() : juce::Thread("Loudnalyzer player") {}

    Player::~Player()
    {
        recording = playing = false;
        stopThread(5000);
        eraseFile();
    }

    //==============================================================================
    void Player::setRecording(bool on)
    {
        if (on == recording)
            return;
        if (! on)
        {
            recording = playing = false;
            clear();
            return;
        }
        if (recordedBlocks.empty())
        {
            recordedBlocks.resize(numRecorded);
            playedBlocks.resize(numPlayed);
        }
        problem = Problem::none;
        stopped = false;
        recording = true;
        startThread();
    }

    void Player::clear()
    {
        playing = false;
        problem = Problem::none;
        stopped = false;
        eraseWanted = true;
        {
            const juce::ScopedLock sl(indexLock);
            slots.clear();
            holes.clear();
        }
        notify();
    }

    bool Player::has(double seconds) const
    {
        const juce::ScopedLock sl(indexLock);
        return seconds >= 0.0 && seconds < (double) slots.size() && isWhole((int) seconds);
    }

    bool Player::hasAll(double start, double end) const
    {
        const juce::ScopedLock sl(indexLock);
        if (start < 0.0 || end <= start || end > (double) slots.size())
            return false;
        for (auto second = (int) start; second < (int) std::ceil(end); ++second)
            if (! isWhole(second))
                return false;
        return true;
    }

    bool Player::readSecond(int second, std::vector<float>& frames)
    {
        const juce::ScopedLock fl(fileLock);
        auto slot = unknown;
        {
            const juce::ScopedLock sl(indexLock);
            if (juce::isPositiveAndBelow(second, (int) slots.size()) && isWhole(second))
                slot = slots[(size_t) second];
        }
        if (slot == unknown)
            return false;
        frames.assign((size_t) chunkFrames * 2, 0.0f);
        if (slot == silent)
            return true;
        const auto size = chunkFrames * bytesPerFrame;
        std::vector<char> data((size_t) size);
        if (reader == nullptr || ! reader->setPosition((juce::int64) slot * size) || reader->read(data.data(), size) != size)
            return false;
        for (size_t i = 0; i < frames.size(); ++i)
            frames[i] = (float) juce::ByteOrder::littleEndian24Bit(data.data() + i * 3) * (headroom / 8388608.0f);
        return true;
    }

    void Player::play(double start, double end)
    {
        if (! isThreadRunning())
            return;
        {
            const juce::ScopedLock sl(requestLock);
            requestFrom = juce::jmax(0.0, start);
            requestTo = end;
            requestTime = juce::Time::getMillisecondCounter();
            heard = -1.0;
            ++request;
        }
        playing = true;
        notify();
    }

    double Player::getSeconds() const
    {
        if (const auto h = heard.load(); h >= 0.0)
            return h;
        const juce::ScopedLock sl(requestLock);
        return requestFrom;
    }

    bool Player::isStuck() const
    {
        const juce::ScopedLock sl(requestLock);
        return playing && heard < 0.0 && juce::Time::getMillisecondCounter() - requestTime > 1500;
    }

    void Player::setPlan(const Plan& p, float changeDb)
    {
        const juce::ScopedLock sl(requestLock);
        plan = p;
        change = changeDb;
    }

    void Player::prepare(double sampleRate, int channels)
    {
        playing = false;
        rate = sampleRate;
        numChannels = channels;
        expected = nowhere;
        fade = 0.0f;
    }

    //==============================================================================
    void Player::capture(const float* const* data, int channels, int numSamples, juce::int64 position)
    {
        if (! recording.load(std::memory_order_acquire) || stopped.load(std::memory_order_relaxed))
            return;
        // As in the Analyser: some hosts are off by a sample now and then.
        if (std::abs((double) position - (double) expected) <= 8.0)
            position = expected;
        expected = position + numSamples;

        for (int start = 0; start < numSamples; start += blockSize)
        {
            const auto size = juce::jmin(blockSize, numSamples - start);
            // The last place is kept for tellLoss().
            if (recorded.getFreeSpace() < 2)
            {
                const auto first = lostTo > lostFrom ? juce::jmin(lostFrom, position + start) : position + start;
                lostTo = lostTo > lostFrom ? juce::jmax(lostTo, position + start + size) : position + start + size;
                lostFrom = first;
                problem.store(Problem::tooSlow, std::memory_order_relaxed);
                continue;
            }
            const auto scope = recorded.write(1);
            auto& block = recordedBlocks[(size_t) scope.startIndex1];
            block.position = position + start;
            block.rate = rate.load(std::memory_order_relaxed);
            block.size = size;
            block.lostFrom = std::exchange(lostFrom, 0);
            block.lostTo = std::exchange(lostTo, 0);
            for (int ch = 0; ch < 2; ++ch)
                std::copy_n(data[juce::jmin(ch, channels - 1)] + start, block.size, block.data[ch]);
        }
    }

    bool Player::store(const float* const* data, int numSamples, juce::int64 position, double sampleRate, const std::function<bool()>& keepGoing)
    {
        for (int start = 0; start < numSamples;)
        {
            if (! keepGoing() || stopped || ! recording)
                return false;
            // What comes in before the old recording is gone would go with it.
            if (eraseWanted || erasing || recorded.getFreeSpace() < 2)
            {
                juce::Thread::sleep(1);
                continue;
            }
            const auto scope = recorded.write(1);
            auto& block = recordedBlocks[(size_t) scope.startIndex1];
            block.position = position + start;
            block.rate = sampleRate;
            block.size = juce::jmin(blockSize, numSamples - start);
            block.lostFrom = block.lostTo = 0;
            for (int ch = 0; ch < 2; ++ch)
                std::copy_n(data[ch] + start, block.size, block.data[ch]);
            start += block.size;
        }
        return true;
    }

    /** When nothing is recorded after a loss, there is no block to tell of it. */
    void Player::tellLoss()
    {
        if (lostTo <= lostFrom || recorded.getFreeSpace() < 1)
            return;
        const auto scope = recorded.write(1);
        auto& block = recordedBlocks[(size_t) scope.startIndex1];
        block.position = lostTo;
        block.rate = rate.load(std::memory_order_relaxed);
        block.size = 0;
        block.lostFrom = std::exchange(lostFrom, 0);
        block.lostTo = std::exchange(lostTo, 0);
    }

    void Player::cut()
    {
        tellLoss();
        if (playing.load(std::memory_order_relaxed))
            playing = false;
        fade = 0.0f;
    }

    void Player::render(float* const* data, int channels, int numSamples)
    {
        if (fade == 0.0f && ! playing.load(std::memory_order_acquire))
            return;

        const auto wanted = request.load(std::memory_order_acquire);
        const auto sampleRate = rate.load(std::memory_order_relaxed);
        const auto step = (float) (1.0 / (0.005 * sampleRate));
        const auto speed = (float) (1.0 - std::exp(-1.0 / (0.004 * sampleRate)));
        // The louder one is turned down, never the other one up: that could clip.
        const auto louder = sameLoudness.load(std::memory_order_relaxed) ? change.load(std::memory_order_relaxed) : 0.0f;
        const auto wantedA = dbToGain(juce::jmin(0.0f, louder)), wantedB = dbToGain(juce::jmin(0.0f, -louder));
        const auto wantedOnly = difference.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
        const auto wantedFold = mono.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
        const auto wantedSide = wantedOnly > 0.0f || corrected.load(std::memory_order_relaxed) ? 1.0f : 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            for (;;)
            {
                played.prepareToRead(1, start1, size1, start2, size2);
                if (size1 == 0)
                    break;
                const auto& next = playedBlocks[(size_t) start1];
                if (next.request == wanted && (! holding || offset < blockSize))
                    break;
                played.finishedRead(1);
                holding = false;
                offset = 0;
            }
            if (size1 == 0)      // not there yet
            {
                holding = false;
                offset = 0;
                fade = 0.0f;
                return;
            }

            const auto& block = playedBlocks[(size_t) start1];
            if (! holding)
            {
                holding = true;
                offset = 0;
                if (heardRequest != wanted)
                {
                    heardRequest = wanted;
                    fade = 0.0f;
                    side = wantedSide;
                    only = wantedOnly;
                    fold = wantedFold;
                    gainA = wantedA;
                    gainB = wantedB;
                }
                if (block.last)
                    playing.store(false, std::memory_order_relaxed);
                const auto work = wantedSide > 0.0f ? block.work : Work();
                for (size_t band = 0; band < numBands; ++band)
                    heardWork.bands[band].store(work.bands[band], std::memory_order_relaxed);
                heardWork.glue.store(work.glue, std::memory_order_relaxed);
                heardWork.lift.store(work.lift, std::memory_order_relaxed);
                heardWork.limiter.store(juce::jmin(work.limiter, heardWork.limiter.load(std::memory_order_relaxed)), std::memory_order_relaxed);
            }

            fade = juce::jlimit(0.0f, 1.0f, fade + (playing.load(std::memory_order_relaxed) ? step : -step));
            side += speed * (wantedSide - side);
            only += speed * (wantedOnly - only);
            fold += speed * (wantedFold - fold);
            gainA += speed * (wantedA - gainA);
            gainB += speed * (wantedB - gainB);
            float sound[2];
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto a = block.a[ch][offset] * gainA, b = (block.b[ch][offset] + only * (block.c[ch][offset] - block.b[ch][offset])) * gainB;
                sound[ch] = a + side * (b - a);
            }
            const auto middle = channels > 1 ? 0.5f * (sound[0] + sound[1]) : sound[0];
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto now = sound[juce::jmin(ch, 1)];
                data[ch][i] += fade * (now + fold * (middle - now) - data[ch][i]);
            }
            heard.store((double) (block.position + offset) / sampleRate, std::memory_order_relaxed);
            ++offset;
            if (fade == 0.0f)
                return;
        }
    }

    //==============================================================================
    void Player::run()
    {
        // What a crash left behind. A file still in use is younger, or cannot be deleted.
        for (const auto& old : juce::File::getSpecialLocation(juce::File::tempDirectory).findChildFiles(juce::File::findFiles, false, prefix + "*" + suffix))
            if (juce::Time::getCurrentTime() - old.getLastModificationTime() > juce::RelativeTime::days(2))
                old.deleteFile();

        int idle = 0;
        while (! threadShouldExit())
        {
            if (eraseWanted)
            {
                erasing = true;   // before the other one goes, so that store() always sees one of them
                eraseWanted = false;
                while (recorded.getNumReady() > 0)
                    recorded.read(1);
                eraseFile();
                erasing = false;
            }
            const auto saved = saveRecorded();
            idle = saved ? 0 : idle + 1;
            if (idle == 10)
                saveChunk();
            const auto made = prepareBlocks();
            if (! saved && ! made)
                wait(playing || recording ? 10 : 100);
        }
    }

    bool Player::saveRecorded()
    {
        auto any = false;
        while (! threadShouldExit() && ! eraseWanted)
        {
            const auto scope = recorded.read(1);
            if (scope.blockSize1 == 0)
                break;
            const auto& block = recordedBlocks[(size_t) scope.startIndex1];
            any = true;
            if (block.rate != tapeRate)
            {
                const juce::ScopedLock fl(fileLock);
                eraseFile();
                tapeRate = block.rate;
                chunkFrames = juce::roundToInt(tapeRate);
                chunkData.assign((size_t) chunkFrames * 2, 0.0f);
                bytes.resize((size_t) chunkFrames * bytesPerFrame);
            }
            if (block.lostTo > block.lostFrom)
                addHole(block.lostFrom, block.lostTo);
            if (block.position < 0 || block.position + block.size > (juce::int64) maxChunks * chunkFrames)
                continue;
            for (int i = 0; i < block.size;)
            {
                openChunk((int) ((block.position + i) / chunkFrames));
                const auto first = (int) ((block.position + i) % chunkFrames);
                const auto n = juce::jmin(block.size - i, chunkFrames - first);
                for (int k = 0; k < n; ++k)
                {
                    chunkData[(size_t) (first + k) * 2] = block.data[0][i + k];
                    chunkData[(size_t) (first + k) * 2 + 1] = block.data[1][i + k];
                }
                unsaved = true;
                fillHole(chunk, first, n);
                i += n;
            }
        }
        return any;
    }

    void Player::addHole(juce::int64 lost, juce::int64 end)
    {
        lost = juce::jmax((juce::int64) 0, lost);
        end = juce::jmin(end, (juce::int64) maxChunks * chunkFrames);
        const juce::ScopedLock sl(indexLock);
        while (lost < end)
        {
            const auto second = (int) (lost / chunkFrames);
            const auto start = (juce::int64) second * chunkFrames;
            const juce::Range<int> hole((int) (lost - start), (int) (juce::jmin(end, start + chunkFrames) - start));
            const auto known = holes.find(second);
            holes[second] = known == holes.end() ? hole : known->second.getUnionWith(hole);
            lost = start + chunkFrames;
        }
        problem = Problem::tooSlow;
    }

    /** Playing the place again closes it, from the front or from the back. */
    void Player::fillHole(int second, int first, int size)
    {
        const juce::ScopedLock sl(indexLock);
        const auto hole = holes.find(second);
        if (hole == holes.end())
            return;
        auto start = hole->second.getStart(), end = hole->second.getEnd();
        if (first <= start && first + size > start)
            start = first + size;
        if (first < end && first + size >= end)
            end = first;
        if (start < end)
        {
            hole->second = { start, end };
            return;
        }
        holes.erase(hole);
        auto slow = Problem::tooSlow;
        if (holes.empty())
            problem.compare_exchange_strong(slow, Problem::none);
    }

    void Player::openChunk(int index)
    {
        if (index == chunk)
            return;
        const juce::ScopedLock fl(fileLock);
        saveChunk();
        chunk = index;
        auto slot = unknown;
        {
            const juce::ScopedLock sl(indexLock);
            if (index < (int) slots.size())
                slot = slots[(size_t) index];
        }
        const auto size = (int) bytes.size();
        if (slot >= 0 && reader != nullptr && reader->setPosition((juce::int64) slot * size) && reader->read(bytes.data(), size) == size)
        {
            for (size_t i = 0; i < chunkData.size(); ++i)
                chunkData[i] = (float) juce::ByteOrder::littleEndian24Bit(bytes.data() + i * 3) * (headroom / 8388608.0f);
        }
        else
        {
            std::fill(chunkData.begin(), chunkData.end(), 0.0f);
        }
    }

    void Player::saveChunk()
    {
        if (! unsaved)
            return;
        const juce::ScopedLock fl(fileLock);
        ++changes;
        const auto isSilent = std::all_of(chunkData.begin(), chunkData.end(), [](float x) { return std::abs(x) < 1.0e-5f; });
        auto slot = unknown;
        {
            const juce::ScopedLock sl(indexLock);
            if (chunk < (int) slots.size())
                slot = slots[(size_t) chunk];
        }
        if (isSilent)
        {
            if (slot >= 0)
                freeSlots.push_back(slot);
            slot = silent;
        }
        else
        {
            if (writer == nullptr)
            {
                file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(prefix + juce::Uuid().toDashedString() + suffix);
                writer = std::make_unique<juce::FileOutputStream>(file, (size_t) 1 << 16);
                if (writer->openedOk())
                    reader = std::make_unique<juce::FileInputStream>(file);
            }
            if (slot < 0)
            {
                if (! freeSlots.empty())
                {
                    slot = freeSlots.back();
                    freeSlots.pop_back();
                }
                else
                {
                    slot = nextSlot++;
                }
            }
            for (size_t i = 0; i < chunkData.size(); ++i)
                juce::ByteOrder::littleEndian24BitToChars(juce::roundToInt(juce::jlimit(-1.0f, 1.0f, chunkData[i] / headroom) * 8388607.0f), bytes.data() + i * 3);
            const auto noRoom = nextSlot % 30 == 1 && file.getBytesFreeOnVolume() < keepFree;
            if (noRoom || ! writer->openedOk() || ! writer->setPosition((juce::int64) slot * (juce::int64) bytes.size())
                || ! writer->write(bytes.data(), bytes.size()))
            {
                // Keep what is there, record no more.
                problem = Problem::diskFull;
                stopped = true;
                unsaved = false;
                return;
            }
            // No flush(): that waits for the disk itself, and a chunk is larger than the buffer, so it is already written.
        }
        {
            const juce::ScopedLock sl(indexLock);
            if (! eraseWanted)
            {
                if (chunk >= (int) slots.size())
                    slots.resize((size_t) chunk + 1, unknown);
                slots[(size_t) chunk] = slot;
            }
        }
        unsaved = false;
    }

    void Player::eraseFile()
    {
        const juce::ScopedLock fl(fileLock);
        ++changes;
        {
            const juce::ScopedLock sl(indexLock);
            slots.clear();
            holes.clear();
        }
        freeSlots.clear();
        nextSlot = 0;
        chunk = -1;
        unsaved = false;
        reader = nullptr;
        writer = nullptr;
        if (file != juce::File())
            file.deleteFile();
        file = juce::File();
    }

    void Player::readTape(juce::int64 position, int numSamples, float* const* out)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const auto at = position + i;
            out[0][i] = out[1][i] = 0.0f;
            if (at < 0 || chunkFrames == 0 || at >= (juce::int64) maxChunks * chunkFrames)
                continue;
            openChunk((int) (at / chunkFrames));
            const auto index = (size_t) (at % chunkFrames) * 2;
            out[0][i] = chunkData[index];
            out[1][i] = chunkData[index + 1];
        }
    }

    /** Fills the queue to a quarter of a second, so a changed setting is heard soon. */
    bool Player::prepareBlocks()
    {
        if (! playing)
            return false;
        Plan now;
        {
            const juce::ScopedLock sl(requestLock);
            now = plan;
            if (current != request)
            {
                current = request;
                from = requestFrom;
                to = requestTo;
                finished = false;
                outRate = rate;
                original.prepare(outRate, numChannels);
                processed.prepare(outRate, numChannels);
                untouched.prepare(outRate, numChannels);
                for (auto& r : resampler)
                    r.reset();
                outPosition = (juce::int64) ((from - runIn) * outRate);
                tapePosition = (juce::int64) ((from - runIn) * tapeRate);
            }
        }

        // The same way through all filters that shift the phase, but nothing works. What is left when it is taken away from the
        // corrected sound is then the work, and not the way.
        auto idle = now;
        idle.maxCompressionDb = 0.0f;
        idle.ceilingDb = 60.0f;
        for (auto& t : idle.tracks)
        {
            t.toneDb = {};
            for (auto& share : t.monoShare)
                share = juce::jmin(share, 1.0e-9f);   // not 0: the filters of mono repair stay in the way, and add nothing
            t.monoGain.fill(1.0f);
            t.liftDb = 0.0f;
        }

        const auto enough = juce::jlimit(8, numPlayed - 1, (int) (0.25 * outRate) / blockSize);
        const auto latency = original.getLatency();
        auto any = false;
        while (! finished && current == request && ! threadShouldExit() && played.getNumReady() < enough)
        {
            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            played.prepareToWrite(1, start1, size1, start2, size2);
            auto& block = playedBlocks[(size_t) start1];
            float* a[2] = { block.a[0], block.a[1] };
            float* b[2] = { block.b[0], block.b[1] };
            float* c[2] = { block.c[0], block.c[1] };
            if (tapeRate == outRate)
            {
                readTape(outPosition, blockSize, a);
            }
            else
            {
                const auto ratio = tapeRate / outRate;
                const auto need = (int) std::ceil(blockSize * ratio) + 4;
                for (auto& in : resampleIn)
                    in.resize((size_t) need);
                float* in[2] = { resampleIn[0].data(), resampleIn[1].data() };
                readTape(tapePosition, need, in);
                auto used = 0;
                for (size_t ch = 0; ch < 2; ++ch)
                    used = resampler[ch].process(ratio, in[ch], a[ch], blockSize);
                tapePosition += used;
            }
            for (int ch = 0; ch < 2; ++ch)
            {
                std::copy_n(a[ch], blockSize, b[ch]);
                std::copy_n(a[ch], blockSize, c[ch]);
            }
            const auto seconds = (double) outPosition / outRate;
            original.process(a, numChannels, blockSize, seconds, now, false);
            processed.process(b, numChannels, blockSize, seconds, now, true);
            untouched.process(c, numChannels, blockSize, seconds, idle, true);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < blockSize; ++i)
                    c[ch][i] = b[ch][i] - c[ch][i];

            for (int band = 0; band < numBands; ++band)
                block.work.bands[(size_t) band] = processed.getBandReduction(band);
            block.work.glue = processed.getGlueReduction();
            block.work.lift = processed.getLift();
            block.work.limiter = processed.takeLimiterReduction();
            block.request = current;
            block.position = outPosition - latency;
            outPosition += blockSize;
            if ((double) block.position / outRate < from)   // still settling
                continue;
            block.last = finished = (double) (block.position + blockSize) / outRate >= to;
            played.finishedWrite(1);
            any = true;
        }
        return any;
    }
}
