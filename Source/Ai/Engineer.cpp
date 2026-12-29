#include "Engineer.h"
#include "PromptData.h"
#include <algorithm>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <wincrypt.h>
#else
 #include <sys/stat.h>
#endif

namespace ai
{
    namespace
    {
        /** Encrypts for the current user. An empty result means it failed. */
        juce::MemoryBlock protect(const juce::MemoryBlock& in, bool encrypt)
        {
           #if JUCE_WINDOWS
            DATA_BLOB source { (DWORD) in.getSize(), (BYTE*) in.getData() }, result {};
            const auto ok = encrypt ? CryptProtectData(&source, L"Loudnalyzer", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)
                                    : CryptUnprotectData(&source, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result);
            if (! ok)
                return {};
            juce::MemoryBlock out(result.pbData, result.cbData);
            SecureZeroMemory(result.pbData, result.cbData);
            LocalFree(result.pbData);
            return out;
           #else
            juce::ignoreUnused(encrypt);
            return in;
           #endif
        }

        juce::var number(double v, int decimals = 1)
        {
            const auto scale = std::pow(10.0, decimals);
            return std::round(v * scale) / scale;
        }

        juce::String clean(const juce::var& v, int maxLength)
        {
            return v.isString() ? v.toString().replaceCharacters("\r\n\t", "   ").trim().substring(0, maxLength) : juce::String();
        }

        /** The answer comes in pieces, between notes about the thinking. */
        juce::String responsesText(const juce::var& reply)
        {
            juce::String text;
            if (const auto* output = reply["output"].getArray())
                for (const auto& item : *output)
                    if (const auto* content = item["content"].getArray(); content != nullptr && item["type"] == "message")
                        for (const auto& part : *content)
                            if (part["type"] == "output_text")
                                text << part["text"].toString();
            return text;
        }
    }

    //==============================================================================
    juce::File AccountStore::defaultFile()
    {
        auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        folder = folder.getChildFile("Application Support");
       #endif
        return folder.getChildFile("AlienMind").getChildFile("Loudnalyzer").getChildFile("ai.json");
    }

    Account AccountStore::load() const
    {
        Account a;
        const auto json = juce::JSON::parse(file);
        if (! json.isObject())
            return a;
        if (json["baseUrl"].toString().isNotEmpty())
            a.baseUrl = json["baseUrl"].toString();
        a.model = json["model"].toString();
        juce::MemoryBlock stored;
        if (stored.fromBase64Encoding(json["key"].toString()) && ! stored.isEmpty())
            a.key = protect(stored, false).toString();
        return a;
    }

    bool AccountStore::save(const Account& a) const
    {
        auto* json = new juce::DynamicObject();
        const juce::var holder(json);
        json->setProperty("baseUrl", a.baseUrl.trim());
        json->setProperty("model", a.model.trim());
        const auto key = a.key.trim();
        if (key.isNotEmpty())
        {
            const auto stored = protect(juce::MemoryBlock(key.toRawUTF8(), key.getNumBytesAsUTF8()), true);
            if (stored.isEmpty())
                return false;
            json->setProperty("key", stored.toBase64Encoding());
        }
        if (file.create().failed())
            return false;
       #if ! JUCE_WINDOWS
        // Before the key is in it. replaceWithText would make a new file with default rights.
        if (chmod(file.getFullPathName().toRawUTF8(), S_IRUSR | S_IWUSR) != 0)
            return false;
       #endif
        juce::FileOutputStream out(file);
        if (! out.openedOk() || ! out.setPosition(0) || out.truncate().failed())
            return false;
        return out.writeText(juce::JSON::toString(holder), false, false, nullptr) && ! out.getStatus().failed();
    }

    //==============================================================================
    juce::String systemPrompt()
    {
        return juce::String::fromUTF8(PromptData::mastering_engineer_md, PromptData::mastering_engineer_mdSize);
    }

    juce::String makeFacts(const norm::AlbumPlan& album, const norm::Settings& settings)
    {
        using juce::var;
        const auto object = [](std::initializer_list<std::pair<const char*, var>> properties)
        {
            auto* o = new juce::DynamicObject();
            for (const auto& [name, value] : properties)
                o->setProperty(name, value);
            return var(o);
        };

        juce::Array<var> tracks;
        for (size_t i = 0; i < album.tracks.size(); ++i)
        {
            const auto& p = album.tracks[i];
            const auto& t = p.stats;

            juce::Array<var> bands;
            for (size_t b = 0; b < norm::numBands; ++b)
            {
                const auto from = b == 0 ? 20.0 : (double) album.plan.crossovers[b - 1];
                const auto to = b == norm::numBands - 1 ? 20000.0 : (double) album.plan.crossovers[b];
                bands.add(object({ { "name", norm::bandName((int) b) }, { "fromHz", juce::roundToInt(from) }, { "toHz", juce::roundToInt(to) },
                                   { "level", number(p.bandDb[b]) }, { "compression", number(p.reductionDb[b]) },
                                   { "correlation", t.crossKnown ? number(p.correlation[b], 2) : var() } }));
                if (! album.single)   // it would be compared with itself
                    bands.getReference(bands.size() - 1).getDynamicObject()->setProperty("vsAlbum", number(p.againstAlbumDb[b]));
            }

            auto* spectrum = new juce::DynamicObject();
            auto* levels = new juce::DynamicObject();
            const var spectrumHolder(spectrum), levelHolder(levels);
            for (int b = 0; b < norm::numThirds; ++b)
                spectrum->setProperty(juce::String(juce::roundToInt(norm::thirdCentre(b))),
                                      number(norm::powerToDb(t.spectrum[(size_t) b]) - t.lufs - album.spectrumDb[(size_t) b]));
            for (int b = 0; b < norm::numThirds; ++b)
                levels->setProperty(juce::String(juce::roundToInt(norm::thirdCentre(b))), number(norm::powerToDb(t.spectrum[(size_t) b]) - t.lufs));

            auto loudest = t.peakBySecond;
            std::sort(loudest.begin(), loudest.end(), [](const auto& a, const auto& b) { return a.db > b.db; });
            juce::Array<var> peaks;
            for (size_t n = 0; n < juce::jmin((size_t) 8, loudest.size()); ++n)
                peaks.add(object({ { "at", norm::formatTime(loudest[n].time - t.start) }, { "dbtp", number(loudest[n].db) } }));

            juce::Array<var> findings;
            for (const auto& a : p.advice)
                findings.add(a.action + ". " + a.why);

            const juce::String missing = norm::missingPart(t);
            auto track = object({ { "track", (int) i + 1 }, { "start", norm::formatTime(t.start) }, { "length", norm::formatTime(t.end - t.start) },
                                { "lufs", number(t.lufs) }, { "lra", number(t.range) }, { "shortTermMax", number(t.shortTermMax) },
                                { "truePeak", number(t.truePeakDb) }, { "peakToLoudness", number(t.truePeakDb - t.lufs) },
                                { "incomplete", missing.isEmpty() ? var() : var(missing) },
                                // So that lufs + gain - processingLoss + upwardCompression is expectedLufs.
                                { "processingLoss", number(p.lossDb + p.peakLossDb) },
                                { "gain", number(p.gainDb) }, { "limitedByPeak", p.limitedByPeak }, { "peakControl", number(p.peakDb) }, { "upwardCompression", number(p.liftedDb) }, { "expectedLufs", number(p.expectedLufs) },
                                { "correlation", number(t.correlation, 2) }, { "balance", number(t.balanceDb) }, { "sideVsMid", number(t.widthDb) },
                                { "bands", bands }, { "spectrumLevel", levelHolder }, { "loudestPeaks", peaks }, { "findings", findings } });
            if (album.single)
            {
                juce::Array<var> steps;
                for (const auto& lufs : t.lufsByStep)
                    steps.add(lufs.has_value() ? number(*lufs) : var());
                track.getDynamicObject()->setProperty("loudnessOverTime", object({ { "stepSeconds", t.stepSeconds }, { "lufs", steps } }));
            }
            else
                track.getDynamicObject()->setProperty("spectrumVsAlbum", spectrumHolder);
            tracks.add(track);
        }

        juce::Array<var> albumFindings;
        for (const auto& a : album.advice)
            albumFindings.add(a.action + ". " + a.why);

        const auto facts = object({ { "target", object({ { "lufs", number(settings.targetLufs) }, { "ceiling", number(settings.ceilingDb) } }) },
                                    { "album", object({ { "tracks", (int) album.tracks.size() }, { "single", album.single }, { "reachableLufs", number(album.commonLufs) }, { "finished", album.finished }, { "findings", albumFindings } }) },
                                    { "tracks", tracks } });
        return juce::JSON::toString(facts, juce::JSON::FormatOptions().withSpacing(juce::JSON::Spacing::none).withMaxDecimalPlaces(2));
    }

    juce::String makeOwnRequest(const norm::AlbumPlan& album, const norm::Settings& settings)
    {
        const auto facts = juce::JSON::parse(makeFacts(album, settings));
        return juce::String::fromUTF8(PromptData::own_analysis_md, PromptData::own_analysis_mdSize) + systemPrompt().trimEnd()
             + "\n\n# The facts\n\n```json\n" + juce::JSON::toString(facts, juce::JSON::FormatOptions().withMaxDecimalPlaces(2)) + "\n```\n";
    }

    bool parseNotes(const juce::String& reply, int numTracks, Notes& notes)
    {
        // Models like to wrap JSON in a code fence or a greeting.
        const auto from = reply.indexOfChar('{'), to = reply.lastIndexOfChar('}');
        if (from < 0 || to <= from)
            return false;
        const auto json = juce::JSON::parse(reply.substring(from, to + 1));
        const auto* tracks = json["tracks"].getArray();
        if (tracks == nullptr)
            return false;

        Notes result;
        result.album = clean(json["album"], 1000);
        result.tracks.resize((size_t) juce::jmax(0, numTracks));
        auto usable = false;
        for (const auto& track : *tracks)
        {
            const int index = (int) track["track"] - 1;
            const auto* items = track["advice"].getArray();
            if (! juce::isPositiveAndBelow(index, numTracks) || items == nullptr)
                continue;
            auto& out = result.tracks[(size_t) index];
            for (const auto& item : *items)
            {
                norm::Advice a;
                a.action = clean(item["action"], 400);
                a.why = clean(item["why"], 400);
                a.where = clean(item["where"], 20);
                const auto priority = item["priority"].toString();
                a.priority = priority == "high" ? norm::Priority::high : priority == "low" ? norm::Priority::low : norm::Priority::medium;
                if (a.action.isEmpty() || out.size() >= 6)
                    continue;
                out.push_back(a);
                usable = true;
            }
        }
        if (usable)
            notes = std::move(result);
        return usable;
    }

    bool isAllowedUrl(const juce::String& baseUrl)
    {
        const auto url = baseUrl.trim();
        if (url.containsAnyOf(" @?#\\"))
            return false;
        if (url.startsWithIgnoreCase("https://"))
            return url.length() > 8;
        if (! url.startsWithIgnoreCase("http://"))
            return false;
        const auto host = url.substring(7).upToFirstOccurrenceOf("/", false, false).upToFirstOccurrenceOf(":", false, false);
        return host == "127.0.0.1" || host.equalsIgnoreCase("localhost");
    }

    bool isOpenAi(const juce::String& baseUrl)
    {
        const auto url = baseUrl.trim();
        if (! url.startsWithIgnoreCase("https://"))
            return false;
        const auto host = url.substring(8).upToFirstOccurrenceOf("/", false, false).upToFirstOccurrenceOf(":", false, false);
        return host.equalsIgnoreCase("api.openai.com") || host.endsWithIgnoreCase(".api.openai.com");   // regions: eu.api.openai.com
    }

    //==============================================================================
    void Client::begin(std::function<void()> next)
    {
        stop();
        job = std::move(next);
        startThread();
    }

    void Client::stop()
    {
        signalThreadShouldExit();
        {
            // Closes the connection, which ends a read that waits for the model.
            const juce::ScopedLock sl(streamLock);
            if (stream != nullptr)
                stream->cancel();
        }
        stopThread(10000);
    }

    juce::var Client::request(const Account& account, const juce::String& path, const juce::String& body, int timeoutMs, juce::String& error)
    {
        if (! isAllowedUrl(account.baseUrl))
        {
            error = "The API address must start with https:// (or http://localhost)";
            return {};
        }
        auto url = juce::URL(account.baseUrl.trim().trimCharactersAtEnd("/") + "/" + path);
        if (body.isNotEmpty())
            url = url.withPOSTData(body);

        // No redirects: the key must not travel to another host.
        juce::String headers = "Content-Type: application/json";
        if (account.key.isNotEmpty())
            headers << "\r\nAuthorization: Bearer " << account.key.removeCharacters("\r\n");
        juce::WebInputStream* s = nullptr;
        {
            const juce::ScopedLock sl(streamLock);
            if (threadShouldExit())
                return {};
            stream = std::make_unique<juce::WebInputStream>(url, body.isNotEmpty());
            stream->withExtraHeaders(headers).withConnectionTimeout(timeoutMs).withNumRedirectsToFollow(0);
            s = stream.get();
        }

        const auto connected = s->connect(nullptr);
        const auto status = connected ? s->getStatusCode() : 0;
        const auto text = connected ? s->readEntireStreamAsString() : juce::String();
        {
            const juce::ScopedLock sl(streamLock);
            stream.reset();
        }

        // Status only, never the body: some services repeat part of the key in it.
        if (status == 0)
            error = "No answer from the AI service";
        else if (status == 401 || status == 403)
            error = "The AI service refused the key (HTTP " + juce::String(status) + ")";
        else if (status == 404)
            error = "Address or model not found (HTTP 404)";
        else if (status == 429)
            error = "Too many requests, or no credit left (HTTP 429)";
        else if (status < 200 || status >= 300)
            error = "The AI service answered HTTP " + juce::String(status);
        if (error.isNotEmpty())
            return {};

        auto json = juce::JSON::parse(text);
        if (! json.isObject())
            error = "The AI service answered something that is not JSON";
        return json;
    }

    void Client::ask(const Account& account, const juce::String& system, const juce::String& prompt, Done done)
    {
        begin([this, account, system, prompt, done]
        {
            const auto message = [](const char* role, const juce::String& content)
            {
                auto* m = new juce::DynamicObject();
                m->setProperty("role", role);
                m->setProperty("content", content);
                return juce::var(m);
            };
            // No token limit and no temperature: services disagree on their names, and some
            // models refuse them.
            const auto responses = account.api == Account::Api::responses || (account.api == Account::Api::byAddress && isOpenAi(account.baseUrl));
            const juce::String path = responses ? "responses" : "chat/completions";
            const juce::String thinking = responses ? "reasoning" : "reasoning_effort";
            auto* body = new juce::DynamicObject();
            const juce::var holder(body);
            body->setProperty("model", account.model.trim());
            // The facts are worked out already, so long thinking costs minutes and adds little.
            if (responses)
            {
                auto* effort = new juce::DynamicObject();
                effort->setProperty("effort", "low");
                body->setProperty(thinking, juce::var(effort));
                body->setProperty("instructions", system);
                body->setProperty("input", prompt);
                body->setProperty("store", false);
            }
            else
            {
                body->setProperty(thinking, "low");
                body->setProperty("messages", juce::Array<juce::var> { message("system", system), message("user", prompt) });
            }

            juce::String error;
            auto reply = request(account, path, juce::JSON::toString(holder, true), 180000, error);
            // Models that do not think refuse the word: ask those again without it.
            if (error.contains("HTTP 400") || error.contains("HTTP 422"))
            {
                error.clear();
                body->removeProperty(thinking);
                reply = request(account, path, juce::JSON::toString(holder, true), 180000, error);
            }
            juce::String text;
            if (error.isEmpty())
            {
                if (responses)
                    text = responsesText(reply);
                else if (const auto* choices = reply["choices"].getArray())
                    if (! choices->isEmpty())
                        text = choices->getReference(0)["message"]["content"].toString();
                if (text.isEmpty())
                    error = "The AI service answered without text";
            }
            if (! threadShouldExit())
                done(text, error);
        });
    }

    void Client::listModels(const Account& account, std::function<void(const juce::StringArray&, const juce::String&)> done)
    {
        begin([this, account, done]
        {
            juce::String error;
            const auto reply = request(account, "models", {}, 20000, error);
            juce::StringArray models;
            if (const auto* data = reply["data"].getArray())
            {
                for (const auto& item : *data)
                {
                    // Gemini writes "models/<id>" but wants the bare id back.
                    const auto id = item["id"].toString().trim();
                    const auto bare = id.startsWith("models/") ? id.substring(7) : id;
                    auto chat = bare.isNotEmpty();
                    for (const auto* other : { "embed", "image", "veo", "tts", "audio", "whisper", "dall-e", "moderation", "realtime", "transcribe", "sora", "babbage", "davinci" })
                        chat = chat && ! bare.containsIgnoreCase(other);
                    if (chat)
                        models.addIfNotAlreadyThere(bare);
                }
            }
            models.sortNatural();
            if (error.isEmpty() && models.isEmpty())
                error = "The service lists no chat models: type the name";
            if (! threadShouldExit())
                done(models, error);
        });
    }
}
