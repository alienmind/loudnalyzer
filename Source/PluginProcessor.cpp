#include "PluginProcessor.h"
#include "Advanced.h"
#include "Core/Splitter.h"
#include "PluginEditor.h"
#include <algorithm>

using namespace norm;

namespace
{
    constexpr int stateVersion = 1;
    const juce::Identifier profileProperty { "profile" }, detailProperty { "detail" }, recordProperty { "record" };

    constexpr int choicesMarker = 0x31474e53;   // "SNG1"

    void loadChoices(juce::InputStream& in, SongChoices& choices)
    {
        if (in.readInt() != choicesMarker)
            return;
        const auto count = [&in](int most) { const auto n = in.readInt(); return n > most ? 0 : n; };
        for (auto n = count(maxTracks * 4); n > 0 && ! in.isExhausted(); --n)
            choices.gainOnly.push_back(in.readDouble());
        for (auto n = count(maxTracks); n > 0 && ! in.isExhausted(); --n)
        {
            Shaped x;
            for (auto k = count(200); k > 0; --k)
                x.key.push_back(in.readFloat());
            x.lufs = in.readFloat();
            x.truePeakDb = in.readFloat();
            for (auto& power : x.powerByPeak)
                power = in.readFloat();
            for (auto k = count(4 * 3600); k > 0 && ! in.isExhausted(); --k)
            {
                const double time = in.readFloat();
                x.peakBySecond.push_back({ time, (float) in.readShort() / 100.0f });
            }
            if (std::isfinite(x.lufs) && std::isfinite(x.truePeakDb) && x.lufs > silenceDb)
                choices.shaped.push_back(std::move(x));
        }
    }

    /** Tells whether two plans are about the same music. Coarse, so that a reload matches. */
    juce::String describe(const AlbumPlan& album)
    {
        juce::String s;
        for (const auto& t : album.tracks)
            s << juce::roundToInt(t.stats.start) << ":" << juce::roundToInt(t.stats.end) << ":" << juce::roundToInt(t.stats.lufs) << ";";
        return s;
    }

    std::unique_ptr<juce::AudioParameterFloat> makeFloat(const char* id, const char* name, float from, float to,
                                                         float step, float initial, const char* unit)
    {
        return std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, 1 }, name,
                                                           juce::NormalisableRange<float>(from, to, step), initial,
                                                           juce::AudioParameterFloatAttributes().withLabel(unit));
    }

    std::unique_ptr<juce::AudioParameterBool> makeBool(const char* id, const char* name, bool initial)
    {
        return std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id, 1 }, name, initial);
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout LoudnalyzerProcessor::createLayout()
{
    const Settings d;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { modeId, 1 }, "Mode",
                                                            juce::StringArray { "Listen", "Correct the sound" }, 0));
    layout.add(makeFloat(targetId, "Target loudness", -30.0f, -8.0f, 0.1f, d.targetLufs, "LUFS"));
    layout.add(makeFloat(ceilingId, "True peak ceiling", -6.0f, 0.0f, 0.1f, d.ceilingDb, "dBTP"));
    layout.add(makeBool(edgeId, "Low and high cut", d.edgeFilters));
    layout.add(makeFloat(lowCutId, "Low cut", 10.0f, 80.0f, 1.0f, d.lowCutHz, "Hz"));
    layout.add(makeFloat(highCutId, "High cut", 10000.0f, 20000.0f, 100.0f, d.highCutHz, "Hz"));
    layout.add(makeBool(multibandId, "Multiband", d.multiband));
    layout.add(makeFloat(compressionId, "Max compression", 0.5f, 6.0f, 0.1f, d.maxCompressionDb, "dB"));
    layout.add(makeFloat(silenceId, "Silence below", -80.0f, -30.0f, 1.0f, d.silenceLufs, "LUFS"));
    layout.add(makeFloat(gapId, "Shortest gap", 0.2f, 10.0f, 0.1f, d.minGapSeconds, "s"));
    layout.add(makeBool(glueId, "Glue", d.glue));
    layout.add(makeBool(upwardId, "Upward compression", d.upward));   // "equalTracks" was a switch in the betas: do not use that id again
    layout.add(makeBool(peakId, "Peak control", d.peakControl));
    layout.add(makeBool(monoId, "Mono repair", d.monoRepair));
    layout.add(makeBool(toneId, "Tone match", d.toneMatch));
    for (const auto& a : advancedParameters)
    {
        juce::NormalisableRange<float> range(a.from, a.to, a.step);
        // Times and frequencies need the fine steps at the low end.
        if (const juce::String unit = a.unit; unit == "ms" || unit == "Hz")
            range.setSkewForCentre(std::sqrt(a.from * a.to));
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { a.id, 1 }, juce::String(a.group) + ": " + a.name, range,
                                                               d.*a.value, juce::AudioParameterFloatAttributes().withLabel(a.unit)));
    }
    return layout;
}

LoudnalyzerProcessor::LoudnalyzerProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread("Loudnalyzer analysis"),
      parameters(*this, nullptr, "Loudnalyzer", createLayout())
{
    mode = parameters.getRawParameterValue(modeId);
    parameters.state.setProperty(recordProperty, true, nullptr);
    loadOptions();
    player.setRecording(parameters.state[recordProperty]);
    touched = std::vector<std::atomic<bool>>((size_t) getParameters().size());
    for (auto* p : getParameters())
        p->addListener(this);
    if (wrapperType == wrapperType_Standalone)
        useFiles();
    startThread(juce::Thread::Priority::low);
    shapeMeter.startThread(juce::Thread::Priority::low);
}

LoudnalyzerProcessor::~LoudnalyzerProcessor()
{
    for (auto* p : getParameters())
        p->removeListener(this);
    if (isUpdatePending())
        saveOptions();
    cancelPendingUpdate();
    engineer.stop();
    fileLoader.stopThread(-1);
    shapeMeter.stopThread(-1);
    // No time limit: JUCE kills a thread that is late, and one killed while it holds a lock of Windows freezes the whole
    // DAW. On a busy computer this thread can be late, its priority is low. run() always ends.
    stopThread(-1);
}

juce::File& LoudnalyzerProcessor::optionsFile()
{
    static auto file = ai::AccountStore::defaultFile().getSiblingFile("options.json");
    return file;
}

void LoudnalyzerProcessor::loadOptions()
{
    const auto json = juce::JSON::parse(optionsFile());
    if (! json.isObject())
        return;
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(p); r != nullptr && r->paramID != modeId && json.hasProperty(r->paramID))
            if (const auto value = (float) json[juce::Identifier(r->paramID)]; std::isfinite(value))
                r->setValueNotifyingHost(r->convertTo0to1(value));
    const auto id = json[profileProperty].toString();
    for (int i = 0; i < numProfiles; ++i)
        if (id == profiles[i].id)
            chosenProfile = i;
    for (const auto& option : { detailProperty, recordProperty })
        if (json.hasProperty(option))
            parameters.state.setProperty(option, (bool) json[option], nullptr);
}

juce::var LoudnalyzerProcessor::getOption(const juce::Identifier& id)
{
    return juce::JSON::parse(optionsFile())[id];
}

void LoudnalyzerProcessor::setOption(const juce::Identifier& id, const juce::var& value)
{
    auto json = juce::JSON::parse(optionsFile());
    if (! json.isObject())
        json = juce::var(new juce::DynamicObject());
    json.getDynamicObject()->setProperty(id, value);
    if (optionsFile().getParentDirectory().createDirectory().wasOk())
        optionsFile().replaceWithText(juce::JSON::toString(json));
}

/** Only what was touched here: the rest of an old project does not become the rule for new ones. */
void LoudnalyzerProcessor::saveOptions()
{
    auto json = juce::JSON::parse(optionsFile());
    if (! json.isObject())
        json = juce::var(new juce::DynamicObject());
    auto* options = json.getDynamicObject();
    auto levels = false;
    for (auto* p : getParameters())
        if (touched[(size_t) p->getParameterIndex()].exchange(false))
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(p); r != nullptr && r->paramID != modeId)
            {
                options->setProperty(r->paramID, r->convertFrom0to1(r->getValue()));
                levels = levels || r->paramID == targetId || r->paramID == ceilingId;
            }
    if (levels)
    {
        // A profile is these two numbers, so they go together.
        for (const auto* id : { targetId, ceilingId })
            options->setProperty(id, parameters.getRawParameterValue(id)->load());
        const auto profile = getProfile();
        options->setProperty(profileProperty, profile >= 0 ? profiles[profile].id : "");
    }
    if (detailTouched.exchange(false))
        options->setProperty(detailProperty, isDetailed());
    if (optionsFile().getParentDirectory().createDirectory().wasOk())
        optionsFile().replaceWithText(juce::JSON::toString(json));
}

void LoudnalyzerProcessor::parameterGestureChanged(int index, bool starting)
{
    if (starting || ! juce::isPositiveAndBelow(index, (int) touched.size()))
        return;
    touched[(size_t) index] = true;
    triggerAsyncUpdate();
}

void LoudnalyzerProcessor::run()
{
    while (! threadShouldExit())
    {
        update();
        wait(100);
    }
}

Settings LoudnalyzerProcessor::readSettings() const
{
    const auto get = [this](const char* id) { return parameters.getRawParameterValue(id)->load(); };
    Settings s;
    s.targetLufs = get(targetId);
    s.ceilingDb = get(ceilingId);
    s.edgeFilters = get(edgeId) >= 0.5f;
    s.lowCutHz = get(lowCutId);
    s.highCutHz = get(highCutId);
    s.multiband = get(multibandId) >= 0.5f;
    s.maxCompressionDb = get(compressionId);
    s.glue = get(glueId) >= 0.5f;
    s.upward = get(upwardId) >= 0.5f;
    s.peakControl = get(peakId) >= 0.5f;
    s.monoRepair = get(monoId) >= 0.5f;
    s.toneMatch = get(toneId) >= 0.5f;
    s.silenceLufs = get(silenceId);
    s.minGapSeconds = get(gapId);
    s.fromFiles = filesOnly;
    for (const auto& a : advancedParameters)
        s.*a.value = get(a.id);
    return s;
}

//==============================================================================
void LoudnalyzerProcessor::prepareToPlay(double sampleRate, int)
{
    songClock.stop();
    analyser.prepare(sampleRate, getMainBusNumInputChannels());
    playerAnalyser.prepare(sampleRate, getMainBusNumInputChannels());
    chain.prepare(sampleRate, getMainBusNumInputChannels());
    scope.prepare(sampleRate);
    player.prepare(sampleRate, getMainBusNumInputChannels());
    setLatencySamples(chain.getLatency());
}

bool LoudnalyzerProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& in = layouts.getMainInputChannelSet();
    return in == layouts.getMainOutputChannelSet()
        && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void LoudnalyzerProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)         { process(buffer, false); }
void LoudnalyzerProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) { process(buffer, true); }

void LoudnalyzerProcessor::process(juce::AudioBuffer<float>& buffer, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;

    const auto rate = getSampleRate();
    juce::int64 position = -1;
    bool playing = false, hasPosition = false;
    if (auto* host = getPlayHead())
    {
        if (const auto info = host->getPosition())
        {
            playing = info->getIsPlaying();
            if (const auto samples = info->getTimeInSamples())
                position = *samples;
            else if (const auto seconds = info->getTimeInSeconds())
                position = (juce::int64) std::llround(*seconds * rate);
            hasPosition = info->getTimeInSamples().hasValue() || info->getTimeInSeconds().hasValue();
        }
    }
    if (playing && hasPosition)
        position = songClock.next(position, buffer.getNumSamples(), rate);
    else
        songClock.stop();
    const auto seconds = position >= 0 ? (double) position / rate : -1.0;
    live.playing.store(playing, std::memory_order_relaxed);
    live.seconds.store(seconds, std::memory_order_relaxed);
    if (playing)
        live.hasTimeline.store(position >= 0, std::memory_order_relaxed);

    const auto applying = ! bypassed && mode->load(std::memory_order_relaxed) >= 0.5f;
    const auto measuring = playing && position >= 0 && ! bypassed;
    const auto channels = juce::jmin(buffer.getNumChannels(), getTotalNumInputChannels());
    const auto samples = buffer.getNumSamples();
    if (channels == 0)
        return;

    if (! measuring)
        analyser.interrupt();
    else if (! applying)
    {
        analyser.push(buffer.getArrayOfReadPointers(), channels, samples, position, false);
        player.capture(buffer.getArrayOfReadPointers(), channels, samples, position);
    }

    chain.process(buffer.getArrayOfWritePointers(), channels, samples, seconds, planForAudio.read(), applying);
    // Nothing of the player may ever reach a recording or an export, and Listen changes nothing at all.
    if (playing || ! applying || isNonRealtime())
        player.cut();
    else
        player.render(buffer.getArrayOfWritePointers(), channels, samples);
    if (const auto heard = player.getHeardSeconds(); heard >= 0.0)
        playerAnalyser.push(buffer.getArrayOfReadPointers(), channels, samples, (juce::int64) std::llround(heard * rate) + 1 - samples, true);
    else
        playerAnalyser.interrupt();
    scope.push(buffer.getArrayOfReadPointers(), channels, samples);

    if (measuring && applying)
        analyser.push(buffer.getArrayOfReadPointers(), channels, samples, position - chain.getLatency(), true);
}

//==============================================================================
void LoudnalyzerProcessor::showLive(const Frame& f, bool ofPlayer)
{
    // Another source, or the player at another place: nothing of before belongs into the averages.
    if (ofPlayer != recentOfPlayer || (ofPlayer && recentCount > 0 && f.index != recent[(size_t) ((recentCount - 1) % 30)].index + 1))
    {
        recentCount = 0;
        live.momentary = live.shortTerm = silenceDb;
    }
    recentOfPlayer = ofPlayer;
    recent[(size_t) (recentCount++ % 30)] = f;
    const auto average = [this](int n)
    {
        double sum = 0.0;
        for (int i = 1; i <= n; ++i)
            sum += recent[(size_t) ((recentCount - i) % 30)].kPower;
        return powerToLufs(sum / n);
    };
    if (recentCount >= 4)
        live.momentary = average(4);
    if (recentCount >= 30)
        live.shortTerm = average(30);
    live.peakDb = gainToDb(f.peak);
    for (size_t b = 0; b < numThirds; ++b)
        live.thirds[b] = f.thirds[b];
    const auto scale = std::sqrt((double) f.ll * f.rr);
    live.correlation = scale > 1.0e-12 ? (float) (f.lr / scale) : 0.0f;
}

void LoudnalyzerProcessor::update(bool force)
{
    const juce::ScopedLock sl(albumLock);

    const auto now = juce::Time::getMillisecondCounter();
    Frame f;
    while (analyser.pop(f))
    {
        if (! f.ofOutput)
        {
            lastInputTime = now;
            lastInputSeconds = f.index * frameSeconds;
        }
        (f.ofOutput ? output : input).add(f);
        changed = true;
        showLive(f, false);
    }
    while (playerAnalyser.pop(f))
        showLive(f, true);

    // New measurements arrive all the time while playing: planning twice a second is enough.
    // A changed setting must be heard at once.
    const auto newSettings = readSettings();
    // After an export some hosts just stop calling, so "playing" alone is not enough.
    const auto listening = loading || (live.playing && mode->load() < 0.5f && lastInputSeconds >= 0.0 && now - lastInputTime < 1000);
    if (! force && newSettings == settings && listening == wasListening && (! changed || now - lastPlanTime < 500))
        return;
    settings = newSettings;
    wasListening = listening;
    changed = false;
    lastPlanTime = now;

    auto next = std::make_shared<AlbumView>();
    next->exact = ! fileSongs.empty();
    auto found = next->exact ? input.tracksAt(fileSongs, loading ? loadedTo : 1.0e9) : input.findTracks(settings, joins);
    // One that has only started. After loading there is none left, see FileLoader.
    found.erase(std::remove_if(found.begin(), found.end(), [](const TrackStats& t) { return t.lufs <= silenceDb; }), found.end());
    next->album = makePlan(std::move(found), settings, choices, listening ? lastInputSeconds : -1.0);
    next->listening = listening;
    planForAudio.write(next->album.plan);
    const auto heard = next->album.plan.trackAt(player.getSeconds());
    player.setPlan(next->album.plan, heard < 0 ? 0.0f : next->album.tracks[(size_t) heard].expectedLufs - next->album.tracks[(size_t) heard].stats.lufs);

    for (const auto& t : next->album.tracks)
    {
        auto result = t.stats;
        output.measure(result);
        next->results.push_back(std::move(result));
    }
    next->joins = joins;
    if (notes.tracks.size() == next->album.tracks.size())
    {
        next->notes = notes;
        next->notesAreOld = notesAlbum != describe(next->album);
    }
    next->loudness.reserve(input.getFrames().size());
    next->correlation.reserve(input.getFrames().size());
    for (const auto& frame : input.getFrames())
    {
        next->loudness.push_back(frame.valid ? powerToLufs(frame.kPower) : silenceDb);
        const auto scale = std::sqrt((double) frame.ll * frame.rr);
        next->correlation.push_back(frame.valid && scale > 1.0e-9 ? (float) (frame.lr / scale) : 0.0f);
    }

    const juce::ScopedLock vl(viewLock);
    view = std::move(next);
}

//==============================================================================
void LoudnalyzerProcessor::ShapeMeter::run()
{
    while (! threadShouldExit())
    {
        if (owner.measureNext())
            continue;
        busy = false;
        wait(300);
    }
}

/** True when a song was measured, so there may be another one. */
bool LoudnalyzerProcessor::measureNext()
{
    const auto v = getView();
    const auto quiet = [this] { return ! live.playing && ! shapeMeter.threadShouldExit(); };
    if (! quiet() || v->listening || ! player.isRecording() || player.isBusy())
        return false;
    for (size_t i = 0; i < v->album.tracks.size(); ++i)
    {
        const auto& t = v->album.tracks[i];
        if (t.measured || ! t.stats.wholeHeard || ! player.hasAll(t.stats.start, t.stats.end))
            continue;
        shapeMeter.busy = true;
        // Someone who turns a knob changes the plan many times: wait until they stop.
        for (int n = 0; n < 5; ++n)
            if (shapeMeter.wait(100); getView() != v)
                return true;
        Shaped shaped;
        // A new view with the same sound before the gain, as after a new target, is no reason to start again.
        auto last = v;
        const auto stillWanted = [&]
        {
            const auto now = getView();
            if (now != last)
            {
                if (now->album.tracks.size() <= i || ! isSameShape(shapeKey(now->album.tracks[i].stats, now->album.plan, (int) i), shapeKey(t.stats, v->album.plan, (int) i)))
                    return false;
                last = now;
            }
            return quiet();
        };
        if (! measureShaped(player, v->album.plan, t.stats, (int) i, shaped, stillWanted))
            continue;
        const juce::ScopedLock sl(albumLock);
        if (! stillWanted())
            return true;
        // Some older ones are kept: switching something off and on again then needs no new measurement.
        if (choices.shaped.size() >= 4 * (size_t) maxTracks)
            choices.shaped.erase(choices.shaped.begin());
        choices.shaped.push_back(std::move(shaped));
        update(true);
        return true;
    }
    return false;
}

std::shared_ptr<const AlbumView> LoudnalyzerProcessor::getView() const
{
    const juce::ScopedLock vl(viewLock);
    return view;
}

void LoudnalyzerProcessor::clearAlbum()
{
    fileLoader.stopThread(-1);   // before the lock: it takes the same one
    loading = false;
    const juce::ScopedLock sl(albumLock);
    Frame f;
    while (analyser.pop(f) || playerAnalyser.pop(f)) {}
    player.clear();
    input.clear();
    output.clear();
    joins.clear();
    choices = {};
    notes = {};
    notesReply = notesAlbum = aiError = loadError = {};
    fileSongs.clear();
    lastInputSeconds = -1.0;
    update(true);
}

//==============================================================================
void LoudnalyzerProcessor::useFiles()
{
    filesOnly = true;
    player.setRecording(true);   // the files are read into it. Not saved: in a DAW it is a choice
    auto* p = parameters.getParameter(modeId);
    p->setValueNotifyingHost(p->convertTo0to1(1.0f));
}

namespace
{
    std::vector<juce::File> findAudio(const juce::StringArray& paths)
    {
        std::vector<juce::File> files;
        const auto add = [&files](const juce::File& f)
        {
            if (isAudioFile(f) && ! f.getFileName().startsWith("._") && std::find(files.begin(), files.end(), f) == files.end())
                files.push_back(f);
        };
        for (const auto& path : paths)
        {
            const juce::File file(path);
            if (file.isDirectory())
                for (const auto& f : file.findChildFiles(juce::File::findFiles, true))
                    add(f);
            else if (file.hasFileExtension("cue"))   // it is read with the file next to it
                for (const auto* type : { "wav", "flac", "aiff", "aif" })
                {
                    if (const auto f = file.withFileExtension(type); f.existsAsFile())
                        add(f);
                }
            else
                add(file);
        }
        return files;
    }
}

bool LoudnalyzerProcessor::canLoad(const juce::StringArray& paths)
{
    return std::any_of(paths.begin(), paths.end(), [](const juce::String& p)
                       { const juce::File f(p); return f.isDirectory() || isAudioFile(f) || f.hasFileExtension("cue"); });
}

juce::String LoudnalyzerProcessor::getLoadError() const
{
    const juce::ScopedLock sl(albumLock);
    return loadError;
}

void LoudnalyzerProcessor::loadFiles(const juce::StringArray& paths)
{
    auto album = readFileAlbum(findAudio(paths));
    if (album.error.isNotEmpty())
    {
        const juce::ScopedLock sl(albumLock);
        loadError = album.error;
        return;
    }
    clearAlbum();
    juce::StringArray titles;
    for (const auto& s : album.songs)
        titles.add(s.title.replaceCharacters("\r\n", "  ").trim());
    setAlbumText("fileArtist", album.artist);
    setAlbumText("fileAlbum", album.album);
    setAlbumText("fileYear", album.year);
    setAlbumText("fileArtwork", album.artwork.getFullPathName());
    setAlbumText(titlesText, titles.joinIntoString("\n").trimEnd());
    filesFolder = album.songs.front().file.getParentDirectory();
    {
        const juce::ScopedLock sl(albumLock);
        if (album.exact)
            for (const auto& s : album.songs)
                fileSongs.push_back({ s.start, s.end });
        loadedTo = 0.0;
    }
    fileLoader.album = std::move(album);
    loadProgress = 0.0f;
    loading = true;
    fileLoader.startThread();
}

void LoudnalyzerProcessor::FileLoader::run()
{
    const auto error = load();
    if (threadShouldExit())
        return;   // whoever stopped it clears the album
    const juce::ScopedLock sl(owner.albumLock);
    if (error.isNotEmpty())
    {
        owner.player.clear();
        owner.input.clear();
        owner.fileSongs.clear();
        owner.loadError = error;
    }
    owner.loading = false;
    owner.update(true);
}

juce::String LoudnalyzerProcessor::FileLoader::load()
{
    const auto rate = album.rate, length = std::ceil(album.songs.back().end) + 2.0;
    const auto keepGoing = [this] { return ! threadShouldExit(); };
    Analyser analyser;
    analyser.prepare(rate, 2);
    juce::int64 position = 0;
    const auto put = [&](const float* const* data, int n)
    {
        if (! owner.player.store(data, n, position, rate, keepGoing))
            return false;
        analyser.push(data, 2, n, position, false);
        position += n;
        const juce::ScopedLock sl(owner.albumLock);
        for (Frame f; analyser.pop(f);)
            owner.input.add(f);
        owner.changed = true;
        owner.loadedTo = owner.lastInputSeconds = (double) position / rate;
        owner.loadProgress = (float) (owner.loadedTo / length);
        return true;
    };

    const std::vector<float> silence(16384, 0.0f);
    const float* const nothing[2] = { silence.data(), silence.data() };
    for (size_t i = 0; i < album.songs.size(); ++i)
    {
        const auto error = readFileSong(album.songs[i], rate, put);
        if (threadShouldExit())
            return {};
        if (error.isNotEmpty())
            return error;
        // The pause after it, which also makes its last tenth of a second a whole one.
        const auto next = (juce::int64) std::llround((i + 1 < album.songs.size() ? album.songs[i + 1].start : length) * rate);
        while (position < next && put(nothing, (int) juce::jmin((juce::int64) silence.size(), next - position))) {}
        if (threadShouldExit())
            return {};
        if (owner.player.getProblem() != Player::Problem::none || position < next)
            return "The disk is nearly full";
    }
    while (owner.player.isBusy() && ! threadShouldExit())
        wait(10);

    const juce::ScopedLock sl(owner.albumLock);
    if (! album.exact)
        return owner.input.findTracks(owner.readSettings(), {}).empty() ? "No song found: all of " + album.songs.front().file.getFileName() + " is silent" : juce::String();
    const auto tracks = owner.input.tracksAt(owner.fileSongs, 1.0e9);
    for (size_t i = 0; i < tracks.size(); ++i)
        if (tracks[i].lufs <= silenceDb)
            return album.songs[i].file.getFileName() + (album.songs[i].title.isEmpty() ? juce::String() : " (" + album.songs[i].title + ")") + " is silent or too short";
    return {};
}

void LoudnalyzerProcessor::setTrim(const TrackStats& t, float db)
{
    const juce::ScopedLock sl(albumLock);
    auto& trims = choices.trims;
    trims.erase(std::remove_if(trims.begin(), trims.end(),
                               [&t](const Trim& x) { return x.time >= t.cutBefore && x.time < t.cutAfter; }), trims.end());
    if (db != 0.0f)
        trims.push_back({ 0.5 * (t.start + t.end), db });
    update(true);
}

void LoudnalyzerProcessor::setGainOnly(const TrackStats& t, bool on)
{
    const juce::ScopedLock sl(albumLock);
    auto& all = choices.gainOnly;
    all.erase(std::remove_if(all.begin(), all.end(), [&t](double time) { return time >= t.cutBefore && time < t.cutAfter; }), all.end());
    if (on)
        all.push_back(0.5 * (t.start + t.end));
    update(true);
}

void LoudnalyzerProcessor::joinWithNext(const TrackStats& t)
{
    const juce::ScopedLock sl(albumLock);
    joins.push_back(t.cutAfter);
    update(true);
}

void LoudnalyzerProcessor::splitAgain(const TrackStats& t)
{
    const juce::ScopedLock sl(albumLock);
    joins.erase(std::remove_if(joins.begin(), joins.end(), [&t](double x) { return x > t.start && x < t.end; }), joins.end());
    update(true);
}

juce::String LoudnalyzerProcessor::getAiError() const
{
    const juce::ScopedLock sl(albumLock);
    return aiError;
}

void LoudnalyzerProcessor::askEngineer()
{
    const auto v = getView();
    const auto numTracks = (int) v->album.tracks.size();
    if (asking || numTracks == 0)
        return;
    const auto account = ai::AccountStore().load();
    const auto setError = [this](const juce::String& e) { const juce::ScopedLock sl(albumLock); aiError = e; };
    if (account.model.isEmpty())
    {
        setError("Choose a model in AI settings");
        return;
    }

    setError({});
    askedAt = juce::Time::getMillisecondCounter();
    asking = true;
    engineer.ask(account, ai::systemPrompt(), ai::makeFacts(v->album, readSettings()),
                 [this, numTracks, about = describe(v->album)](const juce::String& reply, const juce::String& error)
    {
        const juce::ScopedLock sl(albumLock);
        aiError = error;
        if (error.isEmpty())
        {
            if (ai::parseNotes(reply, numTracks, notes))
            {
                notesReply = reply;
                notesAlbum = about;
            }
            else
            {
                aiError = "The model did not answer in the expected form. Try again, or use a larger model";
            }
        }
        update(true);
        asking = false;
    });
}

juce::String LoudnalyzerProcessor::getOwnRequest()
{
    const auto v = getView();
    const juce::ScopedLock sl(albumLock);
    requestedAlbum = describe(v->album);
    return ai::makeOwnRequest(v->album, readSettings());
}

juce::String LoudnalyzerProcessor::useOwnAnswer(const juce::String& reply)
{
    const auto v = getView();
    const auto numTracks = (int) v->album.tracks.size();
    if (numTracks == 0)
        return "Measure your song or album first";
    if (asking)
        return "Wait until Ask AI engineer is done";
    if (reply.length() > 500000)
        return "This is too long for an answer";
    const juce::ScopedLock sl(albumLock);
    if (! ai::parseNotes(reply, numTracks, notes))
        return "No usable answer in this text. It must be the JSON with \"album\" and \"tracks\"";
    notesReply = reply;
    // Measured again since the request: then the window says that the notes are old.
    const auto current = describe(v->album);
    const auto tracksIn = [](const juce::String& album) { return juce::StringArray::fromTokens(album, ";", {}).size(); };
    notesAlbum = tracksIn(requestedAlbum) == tracksIn(current) ? requestedAlbum : current;
    aiError = {};
    update(true);
    return {};
}

static const juce::Identifier takesText { "takes" };

std::vector<Take> LoudnalyzerProcessor::getTakes() const
{
    return readTakes(filesOnly ? getOption(takesText).toString() : getAlbumText(takesText));
}

void LoudnalyzerProcessor::setTakes(const std::vector<Take>& takes)
{
    if (filesOnly)
        setOption(takesText, writeTakes(takes));   // there is no project to save them with
    else
        setAlbumText(takesText, writeTakes(takes));
}

void LoudnalyzerProcessor::stopAsking()
{
    engineer.stop();
    asking = false;
}

juce::String LoudnalyzerProcessor::getReport() const
{
    const auto v = getView();
    // Only with titles, so the columns stay where they were without.
    const auto titles = getTitles();
    const auto named = titles.joinIntoString({}).trim().isNotEmpty();
    juce::String text = juce::String("Track") + (named ? "\tTitle" : "") + "\tStart\tEnd\tLUFS\tLRA\tTrue peak dBTP\tGain dB\tExpected LUFS\tResult LUFS\tResult dBTP\tAI engineer\tMeasured\n";
    const auto listed = [](const std::vector<Advice>& list)
    {
        juce::StringArray items;
        auto kind = Kind::none;
        for (const auto& a : list)
        {
            const auto heading = a.kind != kind ? juce::String(kindName(a.kind)).toUpperCase() + ": " : juce::String();
            kind = a.kind;
            items.add(heading + (a.where.isNotEmpty() ? a.where + " into the track: " : juce::String()) + a.action + " (" + a.why + ")");
        }
        return items.joinIntoString(" | ").replaceCharacters("\t\r\n", "   ");
    };
    for (size_t i = 0; i < v->album.tracks.size(); ++i)
    {
        const auto& p = v->album.tracks[i];
        const auto& r = v->results[i];
        const auto played = r.lufs > silenceDb;
        text << (int) i + 1;
        if (named)
            text << "\t" << titles[(int) i].trim().replaceCharacters("\t", " ");
        text << "\t" << formatTime(p.stats.start) << "\t" << formatTime(p.stats.end)
             << "\t" << juce::String(p.stats.lufs, 1) << "\t" << juce::String(p.stats.range, 1)
             << "\t" << juce::String(p.stats.truePeakDb, 1)
             << "\t" << (p.gainDb >= 0.0f ? "+" : "") << juce::String(p.gainDb, 1)
             << "\t" << juce::String(p.expectedLufs, 1)
             << "\t" << (played ? juce::String(r.lufs, 1) : juce::String())
             << "\t" << (played ? juce::String(r.truePeakDb, 1) : juce::String())
             << "\t" << (i < v->notes.tracks.size() ? listed(v->notes.tracks[i]) : juce::String())
             << "\t" << listed(p.advice) << "\n";
    }
    if (const auto estimated = estimatedTracks(v->album); estimated.isNotEmpty())
        text << "\n" << estimated << "\n";
    if (! v->album.advice.empty())
        text << "\n" << wholeName(v->album) << ", measured\n" << listed(v->album.advice) << "\n";
    if (v->notes.album.isNotEmpty())
        text << "\n" << wholeName(v->album) << ", AI engineer" << (v->notesAreOld ? " (about an earlier measurement)" : "") << "\n" << v->notes.album.trim() << "\n";
    return text;
}

//==============================================================================
void LoudnalyzerProcessor::setProfile(int index)
{
    if (! juce::isPositiveAndBelow(index, numProfiles))
        return;
    chosenProfile = index;
    for (const auto& [id, value] : { std::pair(targetId, profiles[index].targetLufs), std::pair(ceilingId, profiles[index].ceilingDb) })
    {
        auto* p = parameters.getParameter(id);
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->convertTo0to1(value));
        p->endChangeGesture();
    }
    // Between two services with the same numbers no parameter changes, but the project does.
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

int LoudnalyzerProcessor::getProfile() const
{
    return matchProfile(chosenProfile, parameters.getRawParameterValue(targetId)->load(), parameters.getRawParameterValue(ceilingId)->load());
}

void LoudnalyzerProcessor::setTitle(int track, const juce::String& title)
{
    auto titles = getTitles();
    while (titles.size() <= track)
        titles.add({});
    titles.set(track, title.replaceCharacters("\r\n", "  ").trim());
    while (! titles.isEmpty() && titles[titles.size() - 1].isEmpty())
        titles.remove(titles.size() - 1);
    setAlbumText(titlesText, titles.joinIntoString("\n"));
}

void LoudnalyzerProcessor::setAlbumText(const juce::Identifier& id, const juce::String& value)
{
    if (getAlbumText(id) == value)
        return;
    parameters.state.setProperty(id, value, nullptr);
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

void LoudnalyzerProcessor::setDetailed(bool on)
{
    parameters.state.setProperty(detailProperty, on, nullptr);
    detailTouched = true;
    triggerAsyncUpdate();
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

bool LoudnalyzerProcessor::isDetailed() const { return parameters.state.getProperty(detailProperty, false); }

void LoudnalyzerProcessor::setRecording(bool on)
{
    player.setRecording(on);
    parameters.state.setProperty(recordProperty, on, nullptr);
    setOption(recordProperty, on);
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

bool LoudnalyzerProcessor::canExportTracks() const
{
    const auto v = getView();
    return ! v->listening && ! player.isBusy()
        && std::any_of(v->album.tracks.begin(), v->album.tracks.end(), [this](const Proposal& t) { return player.hasAll(t.stats.start, t.stats.end); });
}

bool LoudnalyzerProcessor::playFrom(double seconds)
{
    const auto v = getView();
    const auto track = v->album.plan.trackAt(seconds);
    if (track < 0 || live.playing || loading || mode->load() < 0.5f)
        return false;
    const auto& t = v->album.tracks[(size_t) track];
    seconds = juce::jlimit(t.stats.start, t.stats.end, seconds);
    if (! player.has(seconds))
        return false;
    player.setPlan(v->album.plan, t.expectedLufs - t.stats.lufs);
    player.play(seconds, t.stats.end + 0.3);
    return true;
}

void LoudnalyzerProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    const juce::ScopedLock sl(albumLock);
    juce::MemoryOutputStream out(dest, false);
    out.writeInt(stateVersion);
    auto tree = parameters.copyState();
    if (const auto profile = getProfile(); profile >= 0)
        tree.setProperty(profileProperty, profiles[profile].id, nullptr);
    else
        tree.removeProperty(profileProperty, nullptr);
    tree.writeToStream(out);
    out.writeInt((int) joins.size());
    for (auto j : joins)
        out.writeDouble(j);
    out.writeInt((int) choices.trims.size());
    for (const auto& t : choices.trims)
    {
        out.writeDouble(t.time);
        out.writeFloat(t.db);
    }
    out.writeString(notesReply);
    out.writeString(notesAlbum);
    juce::GZIPCompressorOutputStream zip(out);
    input.save(zip);
    output.save(zip);
    input.saveCross(zip);

    // At the end, so that older versions still read all of the above.
    const auto pack = [&zip](float db) { zip.writeShort((short) juce::roundToInt(100.0f * juce::jlimit(-300.0f, 300.0f, db))); };
    zip.writeInt(choicesMarker);
    zip.writeInt((int) choices.gainOnly.size());
    for (auto time : choices.gainOnly)
        zip.writeDouble(time);
    // Only what is in use: the rest is worked out again when it is needed and the recording is there.
    std::vector<const Shaped*> used;
    const auto v = getView();
    for (size_t i = 0; i < v->album.tracks.size(); ++i)
        for (const auto& x : choices.shaped)
            if (isSameShape(x.key, shapeKey(v->album.tracks[i].stats, v->album.plan, (int) i)))
            {
                used.push_back(&x);
                break;
            }
    zip.writeInt((int) used.size());
    for (const auto* x : used)
    {
        zip.writeInt((int) x->key.size());
        for (auto value : x->key)
            zip.writeFloat(value);
        zip.writeFloat(x->lufs);
        zip.writeFloat(x->truePeakDb);
        for (auto power : x->powerByPeak)
            zip.writeFloat((float) power);
        zip.writeInt((int) x->peakBySecond.size());
        for (const auto& m : x->peakBySecond)
        {
            zip.writeFloat((float) m.time);
            pack(m.db);
        }
    }
}

void LoudnalyzerProcessor::setStateInformation(const void* data, int size)
{
    juce::MemoryInputStream in(data, (size_t) juce::jmax(0, size), false);
    if (in.readInt() != stateVersion)
        return;
    auto tree = juce::ValueTree::readFromStream(in);
    if (! tree.hasType(parameters.state.getType()))
        return;
    // A project from before one of these existed was made without it, and has to sound as it did.
    for (const auto* id : { glueId, upwardId, peakId, monoId, toneId })
        if (! tree.getChildWithProperty("id", id).isValid())
            tree.appendChild(juce::ValueTree("PARAM", { { "id", id }, { "value", 0.0f } }), nullptr);
    parameters.replaceState(tree);
    const auto id = tree[profileProperty].toString();
    chosenProfile = -1;
    for (int i = 0; i < numProfiles; ++i)
        if (id == profiles[i].id)
            chosenProfile = i;

    player.setRecording(tree.getProperty(recordProperty, false));

    const juce::ScopedLock sl(albumLock);
    joins.clear();
    choices = {};
    for (auto n = in.readInt(); n > 0 && ! in.isExhausted(); --n)
        joins.push_back(in.readDouble());
    for (auto n = in.readInt(); n > 0 && ! in.isExhausted(); --n)
    {
        const auto time = in.readDouble();
        choices.trims.push_back({ time, in.readFloat() });
    }
    notesReply = in.readString();
    notesAlbum = in.readString();
    notes = {};
    ai::parseNotes(notesReply, juce::StringArray::fromTokens(notesAlbum, ";", {}).size() - 1, notes);
    juce::GZIPDecompressorInputStream zip(in);
    if (! input.load(zip) || ! output.load(zip))
        output.clear();
    else
    {
        input.loadCross(zip);
        loadChoices(zip, choices);
    }
    update(true);
}

juce::AudioProcessorEditor* LoudnalyzerProcessor::createEditor() { return new LoudnalyzerEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LoudnalyzerProcessor(); }
