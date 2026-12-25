#pragma once

#include <juce_core/juce_core.h>
#include <functional>
#include <memory>
#include "Core/Album.h"

namespace ai
{
    /** Where the requests go. The key belongs to the user (bring your own key). */
    struct Account
    {
        juce::String baseUrl { "https://api.openai.com/v1" };   // any API that speaks /chat/completions
        juce::String model, key;
        enum class Api { byAddress, chat, responses } api = Api::byAddress;   // not saved: only tests choose
    };

    /** OpenAI itself: it recommends its Responses API and keeps what it gets unless told not to. Everyone else copies the older chat API. */
    bool isOpenAi(const juce::String& baseUrl);

    /** One file per user, shared by all projects. Never part of the plugin state: people send
        their DAW projects to others. The key is encrypted for the Windows user (DPAPI); elsewhere
        the file is readable by its owner only. */
    class AccountStore
    {
    public:
        static juce::File defaultFile();
        explicit AccountStore(juce::File f = defaultFile()) : file(std::move(f)) {}
        Account load() const;
        bool save(const Account&) const;

    private:
        juce::File file;
    };

    /** What the model answered, checked. */
    struct Notes
    {
        juce::String album;
        std::vector<std::vector<norm::Advice>> tracks;
    };

    /** Measurements only: no audio, no names, no project. */
    juce::String makeFacts(const norm::AlbumPlan&, const norm::Settings&);
    juce::String systemPrompt();
    /** All of it in one text, for any AI outside of the plugin: how to answer, the prompt and the facts. */
    juce::String makeOwnRequest(const norm::AlbumPlan&, const norm::Settings&);

    /** Finds the JSON in the reply and drops everything malformed. False when nothing is usable. */
    bool parseNotes(const juce::String& reply, int numTracks, Notes&);

    /** https, or http to this computer (a local model server). */
    bool isAllowedUrl(const juce::String& baseUrl);

    /** Runs one request at a time on its own thread. */
    class Client : private juce::Thread
    {
    public:
        Client() : juce::Thread("Loudnalyzer AI") {}
        ~Client() override { stop(); }

        /** done runs on the client's thread with the text or an error that is safe to show. */
        using Done = std::function<void(const juce::String& text, const juce::String& error)>;
        void ask(const Account&, const juce::String& system, const juce::String& prompt, Done);
        void listModels(const Account&, std::function<void(const juce::StringArray&, const juce::String& error)>);

        bool isBusy() const { return isThreadRunning(); }
        void stop();

    private:
        void begin(std::function<void()>);
        void run() override { job(); }
        juce::var request(const Account&, const juce::String& path, const juce::String& body, int timeoutMs, juce::String& error);

        std::function<void()> job;
        juce::CriticalSection streamLock;
        std::unique_ptr<juce::WebInputStream> stream;
    };
}
