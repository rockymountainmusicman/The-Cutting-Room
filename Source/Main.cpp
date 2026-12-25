// The Cutting Room: a two-track editor for finished mixes.
#include "SelfTest.h"
#include "ui/MainComponent.h"
#include "ui/TitleBar.h"

using namespace cuttingroom;        // the Workshop's effects have a WaveView and more of their own, so everything here lives in a namespace

class CuttingRoomApp : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "The Cutting Room"; }
    const juce::String getApplicationVersion() override { return CUTTING_ROOM_VERSION; }
    bool moreThanOneInstanceAllowed() override { return getCommandLineParameters().contains ("--self-test"); }

    void initialise (const juce::String& line) override
    {
        if (line.contains ("--self-test")) { setApplicationReturnValue (selftest::run()); quit(); return; }
        juce::LookAndFeel::setDefaultLookAndFeel (&style);
        juce::PropertiesFile::Options o;
        o.applicationName = "The Cutting Room"; o.filenameSuffix = ".settings"; o.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX
        o.folderName = ".config";
       #else
        o.folderName = "The Cutting Room";
       #endif
        o.millisecondsBeforeSaving = 1500;
        settings = std::make_unique<juce::PropertiesFile> (o);
        window = std::make_unique<Window> (*settings);
        openFrom (line);
    }
    void shutdown() override { window = nullptr; if (settings) settings->saveIfNeeded(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    void systemRequestedQuit() override
    {
        auto* m = window != nullptr ? window->main() : nullptr;
        if (m == nullptr) { quit(); return; }
        if (m->isBusy() || juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) return;
        m->keepChangesFirst ([] { quit(); });
    }
    void anotherInstanceStarted (const juce::String& line) override { if (window != nullptr) { window->toFront (true); openFrom (line); } }

private:
    struct Window : juce::DocumentWindow
    {
        explicit Window (juce::PropertiesFile& s) : DocumentWindow ("The Cutting Room", look::fog, allButtons), settings (s)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent (s), false);
            setResizable (true, false); setResizeLimits (992, 600, 10000, 10000);
           #if JUCE_LINUX
            if (s.getValue ("window").isNotEmpty()) { centreWithSize (1200, 750); setVisible (true); }      // a window restored to full size before it is shown can come up tiny
           #endif
            if (s.getValue ("window").isEmpty() || ! restoreWindowStateFromString (s.getValue ("window")))
            {
                const auto a = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea;
                centreWithSize (juce::jmin (1600, a.getWidth() * 9 / 10), juce::jmin (1000, a.getHeight() * 9 / 10));
                setVisible (true); setFullScreen (true);          // in this order: some Linux window managers lose the size otherwise
            }
            setVisible (true); inkTitleBar (*this);
            if (auto* m = main()) m->grabKeyboardFocus();
        }
        ~Window() override { settings.setValue ("window", getWindowStateAsString()); }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
        void activeWindowStatusChanged() override { DocumentWindow::activeWindowStatusChanged(); if (isActiveWindow()) if (auto* m = main()) m->grabKeyboardFocus(); }
        MainComponent* main() { return dynamic_cast<MainComponent*> (getContentComponent()); }
        juce::PropertiesFile& settings;
    };
    look::Style style;
    std::unique_ptr<juce::PropertiesFile> settings;
    std::unique_ptr<Window> window;

    void openFrom (const juce::String& line)
    {
        const auto path = line.trim().unquoted();
        if (path.isEmpty() || path.startsWith ("--") || ! juce::File::isAbsolutePath (path)) return;
        if (const juce::File f (path); f.existsAsFile() && window != nullptr) if (auto* m = window->main()) m->openFile (f);
    }
};

START_JUCE_APPLICATION (CuttingRoomApp)
