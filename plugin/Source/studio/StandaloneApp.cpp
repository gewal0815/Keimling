// Eigenständige App: ein Fenster mit dem Editor, dazu das Audiogerät (AudioApp).
#include "AudioApp.h"
#include "song/Gentle.h"
#include <juce_audio_plugin_client/juce_audio_plugin_client.h>
#include <cstdlib>

namespace
{
class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (AudioApp& a, juce::PropertiesFile& p)
        : DocumentWindow ("Keimling", juce::Colour (0xff0b1610), allButtons), proc (a.processor()), settings (p)
    {
        setUsingNativeTitleBar (true);
        if (auto* ed = a.processor().createEditorIfNeeded())
        {
            setContentOwned (ed, true);
            setResizable (ed->isResizable(), false);
        }
        centreWithSize (getWidth(), getHeight());
        if (const auto s = settings.getValue ("window"); s.isNotEmpty()) restoreWindowStateFromString (s);
        setVisible (true);
    }
    ~MainWindow() override
    {
        settings.setValue ("window", getWindowStateAsString());
        proc.editorBeingDeleted (proc.getActiveEditor());
        clearContentComponent();
    }
    void closeButtonPressed() override { juce::JUCEApplicationBase::getInstance()->systemRequestedQuit(); }

private:
    juce::AudioProcessor& proc;
    juce::PropertiesFile& settings;
};

class KeimlingApp : public juce::JUCEApplication
{
public:
    KeimlingApp()
    {
        // Lieder trennt das Programm in einem zweiten Prozess ohne Fenster und Audiogerät, damit die Musik ungestört läuft
        if (song::runAsHelper (getCommandLineParameterArray())) std::_Exit (0);
        song::setHelper (juce::File::getSpecialLocation (juce::File::currentExecutableFile));
        // gleiche Datei wie bisher, damit das letzte Projekt erhalten bleibt
        juce::PropertiesFile::Options o;
        o.applicationName = JucePlugin_Name;
        o.filenameSuffix = ".settings";
        o.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX
        o.folderName = "~/.config";
       #endif
        props.setStorageParameters (o);
    }
    const juce::String getApplicationName() override { return JucePlugin_Name; }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void initialise (const juce::String&) override
    {
        audio = std::make_unique<AudioApp> (*props.getUserSettings());
        window = std::make_unique<MainWindow> (*audio, *props.getUserSettings());
    }
    void shutdown() override { window = nullptr; audio = nullptr; props.saveIfNeeded(); }
    void systemRequestedQuit() override { if (audio) audio->saveState(); quit(); }

private:
    juce::ApplicationProperties props;
    std::unique_ptr<AudioApp> audio;
    std::unique_ptr<MainWindow> window;
};
} // namespace

START_JUCE_APPLICATION (KeimlingApp)
