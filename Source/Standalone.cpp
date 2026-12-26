// The app without a DAW: a window around the plugin, and a sound card to listen with. It never records anything.
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
    const juce::Identifier soundCardOption { "soundCard" }, windowOption { "window" };

    class SoundCard : private juce::ChangeListener
    {
    public:
        explicit SoundCard(juce::AudioProcessor& p)
        {
            const auto saved = juce::parseXML(LoudnalyzerProcessor::getOption(soundCardOption).toString());
            devices.initialise(0, 2, saved.get(), true);
            devices.addChangeListener(this);
            devices.addAudioCallback(&player);
            player.setProcessor(&p);
        }

        ~SoundCard() override
        {
            devices.removeChangeListener(this);
            devices.removeAudioCallback(&player);
            player.setProcessor(nullptr);
        }

        void showSettings(juce::Component& window)
        {
            auto selector = std::make_unique<juce::AudioDeviceSelectorComponent>(devices, 0, 0, 1, 2, false, false, true, false);
            selector->setLookAndFeel(&window.getLookAndFeel());
            selector->setSize(500, 300);
            juce::DialogWindow::LaunchOptions dialog;
            dialog.dialogTitle = "Output";
            dialog.dialogBackgroundColour = window.findColour(juce::ResizableWindow::backgroundColourId);
            dialog.content.setOwned(selector.release());
            dialog.componentToCentreAround = &window;
            dialog.resizable = false;
            dialog.launchAsync();
        }

    private:
        void changeListenerCallback(juce::ChangeBroadcaster*) override
        {
            if (const auto xml = devices.createStateXml())
                LoudnalyzerProcessor::setOption(soundCardOption, xml->toString(juce::XmlElement::TextFormat().singleLine()));
        }

        juce::AudioDeviceManager devices;
        juce::AudioProcessorPlayer player;
    };

    class Window : public juce::DocumentWindow
    {
    public:
        Window(const juce::String& name, juce::AudioProcessorEditor& editor) : juce::DocumentWindow(name, juce::Colour(0xff0f131b), allButtons)
        {
            setUsingNativeTitleBar(true);
            editor.setResizable(true, false);   // the frame of the window does it
            setContentNonOwned(&editor, true);
            setResizable(true, false);
            const auto frame = getContentComponentBorder();
            const auto* limits = editor.getConstrainer();
            setResizeLimits(limits->getMinimumWidth() + frame.getLeftAndRight(), limits->getMinimumHeight() + frame.getTopAndBottom(), 10000, 10000);
            if (! restoreWindowStateFromString(LoudnalyzerProcessor::getOption(windowOption).toString()))
                centreWithSize(getWidth(), getHeight());
            setVisible(true);
        }

        ~Window() override { LoudnalyzerProcessor::setOption(windowOption, getWindowStateAsString()); }

        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

    class App : public juce::JUCEApplication
    {
    public:
        const juce::String getApplicationName() override { return JucePlugin_Name; }
        const juce::String getApplicationVersion() override { return LOUDNALYZER_VERSION; }
        bool moreThanOneInstanceAllowed() override { return true; }

        void initialise(const juce::String&) override
        {
            juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
            processor.reset(static_cast<LoudnalyzerProcessor*>(createPluginFilter()));
            juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
            soundCard = std::make_unique<SoundCard>(*processor);
            editor.reset(processor->createEditorIfNeeded());
            window = std::make_unique<Window>(getApplicationName(), *editor);
            processor->showAudioSettings = [this] { soundCard->showSettings(*editor); };
            open(getCommandLineParameterArray());   // files dropped on the program, or "Open with"
        }

        // macOS tells about files to open in this way.
        void anotherInstanceStarted(const juce::String& commandLine) override { open(juce::StringArray::fromTokens(commandLine, true)); }

        void systemRequestedQuit() override { quit(); }

        void shutdown() override
        {
            juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
            window = nullptr;
            if (editor != nullptr)
                processor->editorBeingDeleted(editor.get());
            editor = nullptr;
            soundCard = nullptr;
            processor = nullptr;
        }

    private:
        void open(const juce::StringArray& arguments)
        {
            juce::StringArray paths;
            for (const auto& a : arguments)
                paths.add(juce::File::getCurrentWorkingDirectory().getChildFile(a.unquoted()).getFullPathName());
            if (LoudnalyzerProcessor::canLoad(paths))
                processor->loadFiles(paths);
        }

        std::unique_ptr<LoudnalyzerProcessor> processor;
        std::unique_ptr<SoundCard> soundCard;
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        std::unique_ptr<Window> window;
    };
}

juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication() { return new App(); }
