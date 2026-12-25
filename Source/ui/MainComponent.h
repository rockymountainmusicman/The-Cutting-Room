#pragma once
// The window: everything the person sees, and what happens when they touch it.
#include <juce_audio_utils/juce_audio_utils.h>
#include "../engine/AudioFiles.h"
#include "../engine/Chain.h"
#include "CorrectionPanel.h"
#include "Dialogs.h"
#include "Footer.h"
#include "WaveView.h"

namespace cuttingroom
{

class MainComponent : public juce::Component, public juce::FileDragAndDropTarget, private juce::ChangeListener, private juce::Timer
{
public:
    explicit MainComponent (juce::PropertiesFile& p) : settings (p)
    {
        addAndMakeVisible (root); root.owner = this;
        setWantsKeyboardFocus (true);
        doc.addChangeListener (this); chain.processor().addChangeListener (this); devices.addChangeListener (this);
        setUpHeader(); setUpTools(); setUpFooter(); setUpPanel();

        for (juce::Component* c : std::initializer_list<juce::Component*> { &overview, &wave, &head, &start, &panel, &busy }) root.addChildComponent (c);
        panel.setVisible (true);
        overview.onViewChanged = wave.onViewChanged = [this]
        {
            const auto at = (double) player.getPosition();
            if (player.isPlaying()) headSeen = at >= view.from && at <= view.to();
            wave.repaint(); overview.repaint(); moveHead();
        };
        wave.onClick = [this] (juce::int64 at) { player.moveTo (at); moveHead(); };
        wave.onMenu = [this] (juce::Point<int> at) { editMenu (at); };
        wave.onMarkerMenu = [this] (int m) { markerMenu (m); };
        start.onOpen = [this] (juce::File f) { if (f == juce::File()) chooseSong(); else openFile (f); };

        recent.restoreFromString (settings.getValue ("recent")); recent.setMaxNumberOfItems (10); recent.removeNonExistentFiles();
        start.setRecent (recentFiles());

        const auto saved = settings.getXmlValue ("audio");
        devices.initialise (0, 2, saved.get(), true);
        devices.addAudioCallback (&player);
        refresh();
        startTimerHz (30);
    }
    ~MainComponent() override
    {
        stopTimer();
        workshopWindow = nullptr;
        devices.removeAudioCallback (&player); devices.closeAudioDevice();
        player.setChain (nullptr);
        *alive = false; if (stopSong) *stopSong = true; if (stopPart) *stopPart = true;
        measuring.removeAllJobs (true, 20000);
        devices.removeChangeListener (this); chain.processor().removeChangeListener (this); doc.removeChangeListener (this);
    }

    // ---- files
    void openFile (const juce::File& f)
    {
        if (busy.isRunning()) return;
        keepChangesFirst ([this, f]
        {
            stop();
            auto o = std::make_shared<audiofiles::Opened>();
            busy.run ("Opening", false, [o, f] (auto&, auto&) { *o = audiofiles::open (f); }, [this, o, f] (bool)
            {
                if (o->error.isNotEmpty()) { recent.removeFile (f); dialogs::tell (this, f.getFileName(), o->error); return; }
                file = f; bits = o->bits; isFloat = o->isFloat; channels = o->channels; mayReplace = false;
                applied = {}; player.setEarlier (nullptr, 1.0f); setChain ({}); panel.forget();
                view.from = 0; view.perPixel = 1.0e12;
                doc.open (std::move (o->audio), o->rate, std::move (o->markers));
                matchDeviceRate(); attachChain();
                player.moveTo (0); wave.showAll();
                recent.addFile (f); settings.setValue ("recent", recent.toString()); start.setRecent (recentFiles());
                refresh(); grabKeyboardFocus();
            });
        });
    }
    // runs 'then' once unsaved work is saved, or the person says it may go
    void keepChangesFirst (std::function<void()> then)
    {
        if (! doc.isDirty()) { then(); return; }
        dialogs::ask (this, "Save the changes?", file.getFileName() + " has edits that aren't saved yet.", { "Save", "Don't save", "Cancel" }, [this, then] (int a)
        {
            if (a == 0) save (then); else if (a == 1) then();
        });
    }
    bool isBusy() const { return busy.isRunning(); }

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragEnter (const juce::StringArray&, int, int) override { start.setHover (true); }
    void fileDragExit (const juce::StringArray&) override { start.setHover (false); }
    void filesDropped (const juce::StringArray& files, int, int) override { start.setHover (false); if (! files.isEmpty()) openFile (files[0]); }

    // ---- window
    void resized() override
    {
        const float scale = juce::jlimit (0.62f, 1.4f, juce::jmin ((float) getWidth() / 1600.0f, (float) getHeight() / 940.0f));
        root.setTransform (juce::AffineTransform::scale (scale));
        root.setBounds (0, 0, (int) std::ceil ((float) getWidth() / scale), (int) std::ceil ((float) getHeight() / scale));
        layOut();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (busy.isRunning()) return true;
        const auto m = k.getModifiers(); const bool cmd = m.isCommandDown(), shift = m.isShiftDown(); const int c = k.getKeyCode();
        auto is = [c] (char x) { return c == x || c == juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) x); };
        if (cmd)
        {
            if (is ('O')) chooseSong();
            else if (is ('S')) { if (shift) saveCopy ({}); else save ({}); }
            else if (is ('E')) exportSong();
            else if (is ('Z')) { if (shift) redo(); else undo(); }
            else if (is ('Y')) redo();
            else if (is ('X')) press (bCut); else if (is ('C')) press (bCopy); else if (is ('V')) press (bPaste); else if (is ('T')) press (bTrim);
            else if (is ('A')) doc.select ({ 0, doc.length() });
            else return false;
            return true;
        }
        const auto step = (juce::int64) juce::jmax (1.0, view.perPixel * (shift ? 40.0 : 4.0));
        if (c == juce::KeyPress::spaceKey) { if (shift) pause(); else playOrStop(); }
        else if (c == juce::KeyPress::deleteKey || c == juce::KeyPress::backspaceKey) { if (! doc.selection.empty()) doc.remove (doc.selection); }
        else if (c == juce::KeyPress::escapeKey) { doc.setCursor (doc.cursor); player.moveTo (doc.cursor); }
        else if (c == juce::KeyPress::homeKey) goTo (0);
        else if (c == juce::KeyPress::endKey) goTo (doc.length());
        else if (c == juce::KeyPress::leftKey) goTo (doc.cursor - step);
        else if (c == juce::KeyPress::rightKey) goTo (doc.cursor + step);
        else if (c == juce::KeyPress::upKey || c == '+' || c == '=' || c == juce::KeyPress::numberPadAdd) zoomBy (0.5);
        else if (c == juce::KeyPress::downKey || c == '-' || c == juce::KeyPress::numberPadSubtract) zoomBy (2.0);
        else if (is ('M')) press (bMarker);
        else if (is ('L')) press (bLoop);
        else if (is ('B')) { if (bAfter.isEnabled()) hear (! player.hearAfter); }
        else if (is ('F')) press (bZoomSel);
        else if (is ('W')) press (bWhole);
        else return false;
        return true;
    }

private:
    // the sheet everything is drawn on, scaled to the window
    struct Root : juce::Component
    {
        MainComponent* owner = nullptr;
        void paint (juce::Graphics& g) override { owner->paintSheet (g); }
    };
    struct ToolButton : juce::TextButton
    {
        using juce::TextButton::TextButton;
        std::function<void()> onRight;
        void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) { if (onRight && isEnabled()) onRight(); } else juce::TextButton::mouseDown (e); }
    };
    struct WorkshopWindow : juce::DocumentWindow
    {
        WorkshopWindow (juce::AudioProcessor& p, std::function<void()> close) : DocumentWindow ("The Workshop, in The Cutting Room", look::ink, closeButton | minimiseButton), onClose (std::move (close))
        {
            setUsingNativeTitleBar (true); setLookAndFeel (&plain);      // The Workshop looks as it does everywhere else
            if (auto* e = p.createEditorIfNeeded()) { const bool r = e->isResizable(); setContentOwned (e, true); setResizable (r, false); }
        }
        ~WorkshopWindow() override { clearContentComponent(); setLookAndFeel (nullptr); }
        void closeButtonPressed() override { onClose(); }
        std::function<void()> onClose;
        juce::LookAndFeel_V4 plain;
    };

    static constexpr int kHeader = 78, kTools = 58, kFooter = 172, kPanel = 372, kOverview = 88;

    juce::PropertiesFile& settings;
    Document doc; View view; Chain chain; Player player; juce::AudioDeviceManager devices;
    juce::File file; int bits = 24, channels = 2; bool isFloat = false, mayReplace = false;
    juce::RecentlyOpenedFilesList recent;

    Root root;
    Overview overview { doc, view }; WaveView wave { doc, view }; Playhead head { doc, view };
    StartScreen start; CorrectionPanel panel; Busy busy;
    ToolButton bUndo { "Undo" }, bRedo { "Redo" }, bAudio { "Audio" }, bOpen { "Open" }, bSave { "Save" }, bExport { "Export" };
    ToolButton bCut { "Cut" }, bCopy { "Copy" }, bPaste { "Paste" }, bTrim { "Trim" }, bSilence { "Silence" }, bFadeIn { "Fade in" }, bFadeOut { "Fade out" }, bCross { "Crossfade" },
               bGain { "Gain" }, bNorm { "Normalize" }, bReverse { "Reverse" }, bClicks { "Repair clicks" }, bMarker { "Add marker" },
               bWhole { "Whole song" }, bZoomSel { "Zoom to selection" }, bOut { juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) }, bIn { "+" };
    look::SignButton bStart { "Back to the start", look::SignButton::top }, bPlay { "Play", look::SignButton::start }, bStop { "Stop", look::SignButton::halt };
    ToolButton bLoop { "Loop" }, bBefore { "Before" }, bAfter { "After" };
    juce::ToggleButton matchSwitch { "Match loudness" };
    Reels reels; Meters meters; Numbers numbers;
    std::unique_ptr<WorkshopWindow> workshopWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tips { nullptr, 700 };

    SongPtr shownSong; int generation = 0; bool headSeen = true;
    juce::String note; juce::uint32 noteUntil = 0;
    juce::String timeText, belowTime;
    struct Applied { SongPtr before, after; float gain = 1.0f; juce::MemoryBlock state; } applied;
    bool chainWasEmpty = true;
    juce::MemoryBlock measuredState;                              // the chain as the measurement made it, to know if the person changed it

    // the numbers, measured in the background
    juce::ThreadPool measuring { juce::ThreadPoolOptions{}.withNumberOfThreads (2) };
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    std::shared_ptr<std::atomic<bool>> stopSong, stopPart;
    loudness::Result songNumbers, partNumbers;
    Span wantedPart; juce::uint32 partDue = 0;

    // ---------------------------------------------------------------- setting up
    void add (juce::Button& b, const juce::String& tip, std::function<void()> f)
    {
        b.setTooltip (tip); b.setWantsKeyboardFocus (false); b.setMouseClickGrabsKeyboardFocus (false); b.onClick = std::move (f); root.addAndMakeVisible (b);
    }
    static juce::String keys (const char* k)
    {
       #if JUCE_MAC
        return "  Cmd " + juce::String (k);
       #else
        return "  Ctrl+" + juce::String (k);
       #endif
    }
    void press (juce::Button& b) { if (b.isEnabled() && b.onClick) b.onClick(); }

    void setUpHeader()
    {
        add (bUndo, {}, [this] { undo(); }); add (bRedo, {}, [this] { redo(); });
        add (bAudio, "Choose the sound card. On Windows, ASIO is here too.", [this] { audioSettings(); });
        add (bOpen, "Open a song." + keys ("O") + ". Right-click for the latest ones.", [this] { chooseSong(); }); bOpen.onRight = [this] { recentMenu(); };
        add (bSave, "Save the song." + keys ("S") + ". Right-click to save a copy.", [this] { save ({}); }); bSave.onRight = [this] { saveCopy ({}); };
        add (bExport, "Write the song or the selection to a new WAV, AIFF or FLAC file." + keys ("E"), [this] { exportSong(); });
        look::setKind (bExport, look::dark);
    }
    void setUpTools()
    {
        add (bCut, "Take the selection out and close the gap." + keys ("X") + ". Delete does the same without copying it.", [this] { doc.cut (doc.selection); });
        add (bCopy, "Copy the selection." + keys ("C"), [this] { doc.copy (doc.selection); say ("Copied " + look::clock ((double) doc.selection.length() / doc.rate())); });
        add (bPaste, "Put the copied part in at the cursor, or in place of the selection." + keys ("V"), [this] { doc.paste(); });
        add (bTrim, "Keep only the selection." + keys ("T"), [this] { doc.trim (doc.selection); wave.showAll(); });
        add (bSilence, "Make the selection silent; the length stays.", [this] { doc.silence (doc.selection); });
        add (bFadeIn, "Fade in over the selection, or from the start of the song to the cursor. Right-click for other curves.", [this] { fade (true, Curve::smooth); }); bFadeIn.onRight = [this] { curveMenu (true); };
        add (bFadeOut, "Fade out over the selection, or from the cursor to the end. Right-click for other curves.", [this] { fade (false, Curve::smooth); }); bFadeOut.onRight = [this] { curveMenu (false); };
        add (bCross, "Take the selection out and blend what is before it into what is after it.", [this] { crossfadeMenu(); });
        add (bGain, "Louder or softer.", [this] { gainBox(); });
        add (bNorm, "Bring the selection, or the whole song, to a level.", [this] { normalizeMenu(); });
        add (bReverse, "Turn the selection around.", [this] { doc.reverse (doc.selectionOrAll()); });
        add (bClicks, "Find clicks and pops and draw the wave through them.", [this] { clicksMenu(); });
        add (bMarker, "Put a marker at the playhead.  M. Right-click a marker to rename or delete it.", [this] { addMarker ({}); });
        add (bWhole, "Show the whole song.  W", [this] { wave.showAll(); });
        add (bZoomSel, "Fill the view with the selection.  F", [this] { wave.zoomTo (doc.selection); });
        add (bOut, "Zoom out.  Mouse wheel or -", [this] { zoomBy (2.0); }); add (bIn, "Zoom in, down to single samples.  Mouse wheel or +", [this] { zoomBy (0.5); });
    }
    void setUpFooter()
    {
        add (bStart, "Back to the start.  Home", [this] { goTo (0); });
        add (bPlay, "Play from the cursor, or the selection.  Space", [this] { play(); });
        add (bStop, "Stop, and go back to the cursor.  Space. Shift+Space stops here.", [this] { stop(); });
        look::setKind (bPlay, look::golden);
        add (bLoop, "Go round and round the selection.  L", [this] { bLoop.setToggleState (! bLoop.getToggleState(), juce::dontSendNotification); updateLoop(); });
        add (bBefore, "Hear the song without the correction.  B", [this] { hear (false); }); add (bAfter, "Hear the song with the correction.  B", [this] { hear (true); });
        bBefore.setConnectedEdges (juce::Button::ConnectedOnRight); bAfter.setConnectedEdges (juce::Button::ConnectedOnLeft);
        matchSwitch.setToggleState (true, juce::dontSendNotification);
        add (matchSwitch, "Play Before and After equally loud, so louder doesn't pass for better.", [this] { player.matchLoudness = matchSwitch.getToggleState(); player.setEarlier (applied.before != nullptr && doc.get() == applied.after ? applied.before : nullptr, earlierGain()); });
        for (juce::Component* c : std::initializer_list<juce::Component*> { &reels, &meters, &numbers }) root.addAndMakeVisible (c);
        reels.onGrab = [this] { if (! doc.isEmpty()) { tapeAt = (double) (player.isPlaying() ? player.getPosition() : doc.cursor); player.grab (tapeAt); } };
        reels.onWind = [this] (double s)
        {
            if (doc.isEmpty()) return;
            tapeAt = juce::jlimit (0.0, (double) doc.length(), tapeAt + s * doc.rate()); player.pullTo (tapeAt);
            if (! player.isPlaying()) goTo ((juce::int64) tapeAt);
        };
        reels.onLetGo = [this] { player.letGo (player.isPlaying() ? (juce::int64) tapeAt : doc.cursor); };
    }
    void setUpPanel()
    {
        panel.style.setSelectedId (juce::jlimit (1, juce::jmax (1, panel.style.getNumItems()), settings.getIntValue ("style", 1)), juce::dontSendNotification);
        panel.style.onChange = [this] { settings.setValue ("style", panel.style.getSelectedId()); };
        panel.onMeasure = [this] { measure(); };
        panel.onSwitched = [this] { if (chainWasTouched()) askToReplace ([this] { loadMeasured(); }); else loadMeasured(); };
        panel.onWorkshop = [this] { openWorkshop(); };
        panel.onApply = [this] { apply ({}); };
    }

    // ---------------------------------------------------------------- drawing
    void layOut()
    {
        const int w = root.getWidth(), h = root.getHeight(), left = w - kPanel, mid = kHeader + kTools, foot = h - kFooter;
        auto widthFor = [] (juce::TextButton& b) { return look::widthOf (look::label (15.0f), b.getButtonText()) + 26; };
        auto row = [&] (std::initializer_list<juce::TextButton*> list, int x, int y) { for (auto* b : list) { b->setBounds (x, y, widthFor (*b), 34); x += b->getWidth() + 7; } return x - 7; };
        auto rowRight = [&] (std::initializer_list<juce::TextButton*> list, int right, int y) { int all = -7; for (auto* b : list) all += widthFor (*b) + 7; row (list, right - all, y); return right - all; };

        int x = rowRight ({ &bOpen, &bSave, &bExport }, w - 22, 22);
        x = rowRight ({ &bAudio }, x - 26, 22);
        rowRight ({ &bUndo, &bRedo }, x - 26, 22);
        x = row ({ &bCut, &bCopy, &bPaste, &bTrim, &bSilence }, 22, kHeader + 12);
        x = row ({ &bFadeIn, &bFadeOut, &bCross }, x + 24, kHeader + 12);
        x = row ({ &bGain, &bNorm, &bReverse, &bClicks }, x + 24, kHeader + 12);
        row ({ &bMarker }, x + 24, kHeader + 12);
        rowRight ({ &bWhole, &bZoomSel, &bOut, &bIn }, w - 22, kHeader + 12);

        overview.setBounds (0, mid + 2, left, kOverview);
        wave.setBounds (0, mid + 2 + kOverview, left, foot - mid - 2 - kOverview);
        head.setBounds (wave.getBounds()); start.setBounds (0, mid + 2, left, foot - mid - 2);
        panel.setBounds (left + 2, mid + 2, kPanel - 2, foot - mid - 2);
        busy.setBounds (0, 0, w, h);

        const int y = foot + 2;
        reels.setBounds (22, y + 8, 340, 158);
        bStart.setBounds (570, y + 62, 46, 42); bPlay.setBounds (622, y + 62, 46, 42); bStop.setBounds (674, y + 62, 46, 42); bLoop.setBounds (726, y + 62, 62, 42);
        bBefore.setBounds (814, y + 48, 82, 34); bAfter.setBounds (896, y + 48, 82, 34); matchSwitch.setBounds (814, y + 90, 180, 28);
        numbers.setBounds (w - 22 - 256, y + 30, 256, 116); meters.setBounds (w - 22 - 256 - 34 - 256, y + 30, 256, 116);
        moveHead(); overview.repaint();
    }
    juce::Rectangle<int> timeArea() const { return { 378, root.getHeight() - kFooter + 48, 186, 84 }; }
    juce::Rectangle<int> nameArea() const { return { 484, 12, juce::jmax (100, bUndo.getX() - 504), 56 }; }
    void paintSheet (juce::Graphics& g)
    {
        const int w = root.getWidth(), h = root.getHeight(), foot = h - kFooter;
        g.fillAll (look::fog);
        g.setColour (look::pan); g.fillRect (0, kHeader, w, kTools);
        g.setColour (look::ink);
        g.fillRect (0, kHeader - 1, w, 2); g.fillRect (0, kHeader + kTools, w, 2); g.fillRect (0, foot, w, 2); g.fillRect (w - kPanel, kHeader + kTools, 2, foot - kHeader - kTools);
        g.setFont (look::title (37.0f)); g.drawText ("The Cutting Room", 22, 12, 310, 54, juce::Justification::centredLeft);
        g.setFont (look::text (16.0f)); g.drawText ("Two-track editor", 350, 18, 140, 48, juce::Justification::centredLeft);
        auto n = nameArea();
        if (! doc.isEmpty())
        {
            const auto name = file.getFileName() + (doc.isDirty() ? "  (edited)" : "");
            g.setFont (look::strong (17.0f)); g.drawText (name, n.removeFromTop (28), juce::Justification::centredBottom, true);
        }
        g.setFont (note.isNotEmpty() ? look::strong (14.5f) : look::text (14.0f));
        g.drawText (note.isNotEmpty() ? note : infoLine(), n.withHeight (24), juce::Justification::centred, true);

        g.setFont (look::strong (43.0f)); g.drawText (timeText, timeArea().withHeight (54), juce::Justification::centredLeft, false);
        g.setFont (look::text (14.5f)); g.drawText (belowTime, timeArea().withTrimmedTop (54), juce::Justification::topLeft, false);
    }
    juce::String infoLine() const
    {
        if (doc.isEmpty()) return {};
        const double k = doc.rate() / 1000.0;
        return juce::String (k, juce::approximatelyEqual (k, std::floor (k)) ? 0 : 1) + " kHz, " + (isFloat ? juce::String ("32 bit float") : bits > 0 ? juce::String (bits) + " bit" : juce::String ("compressed"))
               + ", " + (channels == 1 ? "mono" : "stereo") + ", " + look::clock ((double) doc.length() / doc.rate(), 0);
    }
    void say (const juce::String& s) { note = s; noteUntil = juce::Time::getMillisecondCounter() + 6000; root.repaint (nameArea()); }

    // ---------------------------------------------------------------- keeping up with changes
    void changeListenerCallback (juce::ChangeBroadcaster* who) override
    {
        if (who == &doc) songChanged();
        else if (who == &devices)
        {
            if (auto xml = devices.createStateXml()) settings.setValue ("audio", xml.get());
        }
        else chainChanged();
    }
    void songChanged()
    {
        const auto song = doc.get();
        if (song != shownSong)
        {
            const bool all = shownSong != nullptr && view.from <= 0.5 && view.to() >= (double) shownSong->length - 2.0 * view.perPixel;
            shownSong = song; player.setSong (song); if (all) view.perPixel = 1.0e12;     // the whole song stays in view when its length changes
            view.limit (doc.length());
            if (doc.lastEdit.isNotEmpty() && generation != doc.getGeneration() && ! doc.isEmpty()) say (doc.lastEdit);
        }
        if (generation != doc.getGeneration())
        {
            generation = doc.getGeneration();
            followCorrection (song);
            measureSong();
            wantedPart = { -1, -1 };
            if (! player.isPlaying()) player.moveTo (doc.cursor);
        }
        if (doc.selection != wantedPart)
        {
            wantedPart = doc.selection; partNumbers = {}; if (stopPart) *stopPart = true;
            partDue = juce::Time::getMillisecondCounter() + 200;
            numbers.set (songNumbers, partNumbers, ! doc.selection.empty());
        }
        updateLoop();
        wave.repaint(); overview.repaint(); moveHead(); refresh();
    }
    // undo of an applied correction brings the chain back; redo makes it the sound of the song again
    void followCorrection (const SongPtr& song)
    {
        if (applied.after == nullptr) return;
        const bool on = song == applied.after;
        player.setEarlier (on ? applied.before : nullptr, earlierGain());
        if (on) setChain ({}); else if (song == applied.before) setChain (applied.state);
        panel.setApplied (on);
        if (! on && song != applied.before) { panel.forget(); if (! chain.isEmpty()) setChain ({}); }
    }
    float earlierGain() const { return matchSwitch.getToggleState() ? applied.gain : 1.0f; }

    void refresh()
    {
        const bool song = ! doc.isEmpty(), sel = ! doc.selection.empty();
        for (auto* b : { &bCut, &bCopy, &bTrim, &bSilence, &bCross, &bZoomSel }) b->setEnabled (sel);
        for (auto* b : { &bGain, &bNorm, &bReverse, &bClicks, &bMarker, &bWhole, &bIn, &bOut, &bSave, &bExport, &bLoop }) b->setEnabled (song);
        for (juce::Button* b : std::initializer_list<juce::Button*> { &bStart, &bPlay, &bStop }) b->setEnabled (song);
        bFadeIn.setEnabled (song && (sel || doc.cursor > 0)); bFadeOut.setEnabled (song && (sel || doc.cursor < doc.length()));
        bPaste.setEnabled (song && doc.canPaste());
        bUndo.setEnabled (doc.canUndo()); bRedo.setEnabled (doc.canRedo());
        bUndo.setTooltip ((doc.canUndo() ? "Undo " + doc.undoName().toLowerCase() : juce::String ("Nothing to undo")) + "." + keys ("Z"));
        bRedo.setTooltip ((doc.canRedo() ? "Redo " + doc.redoName().toLowerCase() : juce::String ("Nothing to redo")) + "." + keys ("Y"));
        const bool compare = song && (! chain.isEmpty() || (applied.after != nullptr && doc.get() == applied.after));
        bBefore.setEnabled (compare); bAfter.setEnabled (compare); matchSwitch.setEnabled (compare);
        look::setKind (bBefore, compare && ! player.hearAfter ? look::golden : look::plain); look::setKind (bAfter, compare && player.hearAfter ? look::golden : look::plain);
        panel.setState (song, sel, chain.effects());
        start.setVisible (! song); overview.setVisible (song); wave.setVisible (song); head.setVisible (song);
        root.repaint (nameArea());
    }

    void timerCallback() override
    {
        const auto now = juce::Time::getMillisecondCounter();
        // a closed menu or slider leaves the keyboard with nobody: take it back, so the keys keep working
        if (juce::Component::getCurrentlyFocusedComponent() == nullptr && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0)
            if (auto* w = findParentComponentOfClass<juce::TopLevelWindow>(); w != nullptr && w->isActiveWindow()) grabKeyboardFocus();
        if (note.isNotEmpty() && now > noteUntil) { note = {}; root.repaint (nameArea()); }
        if (partDue != 0 && now > partDue && ! wave.isDragging()) { partDue = 0; measurePart(); }
        meters.push (player.peak[0].exchange (0.0f), player.peak[1].exchange (0.0f), player.correlation);
        moveHead();
    }
    void moveHead()
    {
        const bool on = player.isPlaying();
        const auto at = juce::jmin (doc.length(), on ? player.getPosition() : doc.cursor);
        if (wasPlaying && ! on) player.moveTo (doc.cursor);
        wasPlaying = on;
        if (on && ! wave.isDragging())
        {
            const bool seen = (double) at >= view.from && (double) at <= view.to();
            if (! seen && headSeen) wave.reveal (at);             // follow, until the person scrolls away; again once it is back in view
            headSeen = seen || headSeen;
        }
        head.set (at, on);
        const double r = doc.rate();
        reels.set ((double) at / r, (double) doc.length() / r);
        const auto t = look::clock ((double) at / r);
        const auto b = doc.isEmpty() ? juce::String() : ! doc.selection.empty() ? "Selection " + look::clock ((double) doc.selection.length() / r) : "of " + look::clock ((double) doc.length() / r);
        if (t != timeText || b != belowTime) { timeText = t; belowTime = b; root.repaint (timeArea()); }
    }
    bool wasPlaying = false;
    double tapeAt = 0;                                            // where the reels were pulled to

    // ---------------------------------------------------------------- playing
    void play()
    {
        if (doc.isEmpty()) return;
        if (devices.getCurrentAudioDevice() == nullptr) { say ("No sound card is running. Press Audio to choose one."); return; }
        headSeen = true; updateLoop(); player.play (doc.cursor >= doc.length() ? 0 : doc.cursor);
    }
    void stop() { player.stop(); player.moveTo (doc.cursor); }
    void playOrStop() { if (player.isPlaying()) stop(); else play(); }
    void pause() { const auto at = player.getPosition(); const bool on = player.isPlaying(); player.stop(); if (on) { if (doc.selection.empty()) goTo (at); else { doc.setCursor (at); player.moveTo (at); } } else play(); }
    void goTo (juce::int64 at)
    {
        if (doc.isEmpty()) return;
        doc.setCursor (at); player.moveTo (doc.cursor);
        if (! player.isPlaying()) wave.reveal (doc.cursor);
    }
    void updateLoop() { player.setLoop (bLoop.getToggleState(), bLoop.getToggleState() ? doc.selectionOrAll() : doc.selection); }
    void zoomBy (double f)
    {
        const double c = (double) (player.isPlaying() ? player.getPosition() : doc.cursor);
        wave.zoom (f, c >= view.from && c <= view.to() ? c : view.from + view.perPixel * view.width * 0.5);
    }
    void hear (bool after) { player.hearAfter = after; refresh(); }
    void matchDeviceRate()                                        // play at the song's own rate where the sound card can
    {
        auto* d = devices.getCurrentAudioDevice();
        if (d == nullptr || juce::approximatelyEqual (d->getCurrentSampleRate(), doc.rate())) return;
        if (! d->getAvailableSampleRates().contains (doc.rate())) return;
        auto s = devices.getAudioDeviceSetup(); s.sampleRate = doc.rate(); devices.setAudioDeviceSetup (s, true);
    }
    void audioSettings()
    {
        auto* c = new juce::AudioDeviceSelectorComponent (devices, 0, 0, 1, 2, false, false, true, false); c->setSize (520, 380);
        juce::DialogWindow::LaunchOptions o; o.content.setOwned (c); o.dialogTitle = "Audio"; o.dialogBackgroundColour = look::pan; o.componentToCentreAround = this; o.resizable = false; o.useNativeTitleBar = true;
        o.launchAsync();
    }

    // ---------------------------------------------------------------- editing
    void undo() { if (doc.canUndo()) { const auto n = doc.undoName(); doc.undo(); say ("Undid " + n.toLowerCase()); } }
    void redo() { if (doc.canRedo()) { const auto n = doc.redoName(); doc.redo(); say ("Redid " + n.toLowerCase()); } }
    void fade (bool in, Curve c) { doc.fade (! doc.selection.empty() ? doc.selection : in ? Span { 0, doc.cursor } : Span { doc.cursor, doc.length() }, in, c); }
    static juce::PopupMenu::Options below (juce::Component& c) { return juce::PopupMenu::Options().withTargetComponent (c).withMinimumWidth (180); }
    juce::PopupMenu curves (bool in)
    {
        juce::PopupMenu m;
        for (auto [name, c] : { std::pair<const char*, Curve> { "Smooth", Curve::smooth }, { "Straight", Curve::straight }, { "Slow start", Curve::slowStart }, { "Quick start", Curve::fastStart } })
            m.addItem (name, [this, in, c] { fade (in, c); });
        return m;
    }
    void curveMenu (bool in) { curves (in).showMenuAsync (below (in ? bFadeIn : bFadeOut)); }
    juce::PopupMenu crossfades()
    {
        juce::PopupMenu m;
        for (int ms : { 10, 30, 100, 300, 1000 }) m.addItem (ms < 1000 ? juce::String (ms) + " ms" : "1 second", [this, ms] { doc.crossfade (doc.selection, ms); });
        return m;
    }
    void crossfadeMenu() { crossfades().showMenuAsync (below (bCross)); }
    void gainBox()
    {
        auto c = std::make_unique<GainBox> ([this] (float dB) { if (std::abs (dB) > 0.04f) { doc.gain (doc.selectionOrAll(), dB); say ("Gain " + signedDb (dB)); } });
        juce::CallOutBox::launchAsynchronously (std::move (c), getLocalArea (&bGain, bGain.getLocalBounds()), this);
    }
    static juce::String signedDb (float d) { return (d > 0 ? "+" : "") + juce::String (d, 1) + " dB"; }
    void normalizeMenu()
    {
        juce::PopupMenu m;
        m.addSectionHeader ("Highest true peak at");
        for (double t : { -1.0, -0.3 }) m.addItem (juce::String (t, 1) + " dB", [this, t] { const Wait w; say ("Normalized: " + signedDb (doc.normalizePeak (doc.selectionOrAll(), t))); });
        m.addSectionHeader ("Loudness, peaks kept under -1 dB");
        for (double t : { -14.0, -16.0 }) m.addItem (juce::String (t, 0) + " LUFS", [this, t]
        {
            const Wait w; bool held = false; const float g = doc.normalizeLoudness (doc.selectionOrAll(), t, held);
            say ("Normalized: " + signedDb (g) + (held ? ". The peaks stopped it there; a limiter in the chain gets it louder." : ""));
        });
        m.showMenuAsync (below (bNorm));
    }
    struct Wait { Wait() { juce::MouseCursor::showWaitCursor(); } ~Wait() { juce::MouseCursor::hideWaitCursor(); } };
    void clicksMenu()
    {
        juce::PopupMenu m;
        for (auto [name, s] : { std::pair<const char*, float> { "Only the plain ones", 0.5f }, { "Normal", 1.0f }, { "Small ones too", 2.0f } })
            m.addItem (name, [this, s] { const Wait w; const int n = doc.repairClicks (doc.selectionOrAll(), s); say (n == 0 ? "No clicks found" : n == 1 ? "Repaired 1 click" : "Repaired " + juce::String (n) + " clicks"); });
        m.showMenuAsync (below (bClicks));
    }
    void editMenu (juce::Point<int> at)
    {
        juce::PopupMenu m;
        auto item = [&m, this] (ToolButton& b) { m.addItem (b.getButtonText(), b.isEnabled(), false, [&b, this] { press (b); }); };
        item (bCut); item (bCopy); item (bPaste); item (bTrim); item (bSilence);
        m.addSeparator();
        m.addSubMenu ("Fade in", curves (true), bFadeIn.isEnabled()); m.addSubMenu ("Fade out", curves (false), bFadeOut.isEnabled()); m.addSubMenu ("Crossfade", crossfades(), bCross.isEnabled());
        m.addSeparator();
        m.addItem ("Add marker", [this] { addMarker ({}); });
        item (bZoomSel); item (bWhole);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ at.x, at.y, 1, 1 }).withMinimumWidth (180));
    }
    void addMarker (const juce::String& name)
    {
        const auto n = (int) doc.get()->markers.size() + 1;
        doc.addMarker (player.isPlaying() ? player.getPosition() : doc.cursor, name.isNotEmpty() ? name : "Marker " + juce::String (n));
        say ("Marker added");
    }
    void markerMenu (int i)
    {
        const auto song = doc.get();
        if (! juce::isPositiveAndBelow (i, (int) song->markers.size())) return;
        auto rename = [this, i, song] (const juce::String& s) { if (doc.get() != song || s.isEmpty()) return; auto m = song->markers; m[(size_t) i].name = s; doc.setMarkers (m, "Rename marker"); };
        juce::PopupMenu m, quick;
        for (auto* s : { "Intro", "Verse", "Chorus", "Bridge", "Solo", "Outro", "End" }) quick.addItem (s, [rename, s] { rename (s); });
        m.addItem ("Rename", [this, i, song, rename] { dialogs::askText (this, "Marker", song->markers[(size_t) i].name, rename); });
        m.addSubMenu ("Name it", quick);
        m.addItem ("Move to the cursor", [this, i, song] { if (doc.get() != song) return; auto k = song->markers; k[(size_t) i].at = doc.cursor; doc.setMarkers (k, "Move marker"); });
        m.addSeparator();
        m.addItem ("Delete", [this, i, song] { if (doc.get() != song) return; auto k = song->markers; k.erase (k.begin() + i); doc.setMarkers (k, "Delete marker"); });
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    // ---------------------------------------------------------------- the numbers
    void measureInBackground (std::shared_ptr<std::atomic<bool>>& stopper, Span s, std::function<void (loudness::Result)> done)
    {
        if (stopper) *stopper = true;
        stopper = std::make_shared<std::atomic<bool>> (false);
        measuring.addJob ([song = doc.get(), s, halt = stopper, live = alive, done]
        {
            if (*halt) return;
            const auto r = loudness::measure (song->read (s.a, s.b), song->rate, halt.get());
            if (! *halt) juce::MessageManager::callAsync ([r, halt, live, done] { if (*live && ! *halt) done (r); });
        });
    }
    void measureSong()
    {
        songNumbers = {}; numbers.set (songNumbers, partNumbers, ! doc.selection.empty());
        if (stopSong) *stopSong = true;
        if (! doc.isEmpty()) measureInBackground (stopSong, { 0, doc.length() }, [this] (loudness::Result r) { songNumbers = r; numbers.set (songNumbers, partNumbers, ! doc.selection.empty()); });
    }
    void measurePart()
    {
        if (! doc.selection.empty()) measureInBackground (stopPart, doc.selection, [this] (loudness::Result r) { partNumbers = r; numbers.set (songNumbers, partNumbers, true); });
    }

    // ---------------------------------------------------------------- the correction
    juce::MemoryBlock chainState() { juce::MemoryBlock b; chain.processor().getStateInformation (b); return b; }
    void setChain (const juce::MemoryBlock& state)                // nothing in it: no chain
    {
        player.setChain (nullptr);
        if (state.isEmpty()) chain.clear(); else chain.processor().setStateInformation (state.getData(), (int) state.getSize());
        chainChanged();
    }
    void attachChain()                                            // at the song's rate
    {
        player.setChain (nullptr);
        chain.prepare (doc.rate());
        if (! chain.isEmpty()) player.setChain (&chain.processor());
    }
    void chainChanged()                                           // here, or by hand in The Workshop's window
    {
        const bool none = chain.isEmpty();
        if (none) player.setChain (nullptr);
        else if (chainWasEmpty || ! chainAttached) { attachChain(); player.hearAfter = true; }
        else player.restartMatch();
        chainAttached = ! none; chainWasEmpty = none;
        if (! none && applied.after != nullptr && doc.get() == applied.after) player.setEarlier (nullptr, 1.0f);     // a new chain on top: now compare with that
        refresh();
    }
    bool chainAttached = false;
    bool chainWasTouched() { return ! chain.isEmpty() && (measuredState.isEmpty() || chainState() != measuredState); }
    void askToReplace (std::function<void()> then)
    {
        dialogs::ask (this, "Replace the chain?", "You changed the chain in The Workshop. This puts a freshly measured one in its place.", { "Replace it", "Keep mine" }, [then] (int a) { if (a == 0) then(); });
    }
    void loadMeasured()
    {
        const auto rig = correction::rig (panel.report);
        player.setChain (nullptr); chainAttached = false;
        if (rig.isEmpty()) chain.clear(); else chain.load (rig);
        chainChanged();
        measuredState = chainState();
    }
    void measure()
    {
        if (chainWasTouched()) { askToReplace ([this] { measureNow(); }); return; }
        measureNow();
    }
    void measureNow()
    {
        if (busy.isRunning() || doc.isEmpty()) return;
        const auto s = doc.selectionOrAll(); const auto song = doc.get();
        if ((double) s.length() < song->rate * 3.0) { say ("Select at least three seconds to measure"); return; }
        const auto where = s.length() == doc.length() ? juce::String ("Whole song") : look::clock ((double) s.a / song->rate, 0) + " to " + look::clock ((double) s.b / song->rate, 0);
        const int style = panel.style.getSelectedId() - 1; const bool finish = panel.finish.getToggleState();
        auto r = std::make_shared<correction::Report>();
        busy.run ("Listening", true, [=] (auto&, auto&) { *r = correction::measure (song->read (s.a, s.b), song->rate, style, finish); }, [this, r, where] (bool cancelled)
        {
            if (cancelled) return;
            applied = {}; player.setEarlier (nullptr, 1.0f);
            panel.showReport (*r, where);
            loadMeasured();
        });
    }
    void openWorkshop()
    {
        if (workshopWindow != nullptr) { workshopWindow->toFront (true); return; }
        workshopWindow = std::make_unique<WorkshopWindow> (chain.processor(), [this] { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe) safe->workshopWindow = nullptr; }); });
        workshopWindow->centreAroundComponent (this, workshopWindow->getWidth(), workshopWindow->getHeight());
        workshopWindow->setVisible (true); workshopWindow->toFront (true);
    }
    void apply (std::function<void()> then)
    {
        if (busy.isRunning() || chain.isEmpty() || doc.isEmpty()) return;
        stop();
        const auto song = doc.get(); const auto s = doc.selectionOrAll();
        auto state = chainState();
        player.setChain (nullptr); chainAttached = false;
        chain.prepare (song->rate);
        auto out = std::make_shared<juce::AudioBuffer<float>>(); auto gain = std::make_shared<float> (1.0f); auto fine = std::make_shared<bool> (false);
        busy.run ("Applying the chain", true, [=, this] (auto& progress, auto& halt)
        {
            *fine = chain.render (*song, s, *out, progress, halt);
            if (! *fine) return;
            const auto was = loudness::measure (song->read (s.a, s.b), song->rate, &halt), is = loudness::measure (*out, song->rate, &halt);
            if (was.valid && is.valid && was.lufs > -70 && is.lufs > -70) *gain = juce::jlimit (0.06f, 16.0f, juce::Decibels::decibelsToGain ((float) (is.lufs - was.lufs)));
        }, [this, song, s, state, out, gain, fine, then] (bool)
        {
            if (! *fine || doc.get() != song) { chainWasEmpty = true; chainChanged(); return; }
            applied = {};
            doc.put (s, std::move (*out), "Correction", true);
            applied = { song, doc.get(), *gain, state };
            player.hearAfter = true;
            followCorrection (doc.get()); refresh();
            say ("Applied " + juce::String (s.length() == doc.length() ? "to the whole song" : "to the selection") + ". Undo takes it back.");
            if (then) then();
        });
    }

    // ---------------------------------------------------------------- opening and saving
    juce::Array<juce::File> recentFiles() const { juce::Array<juce::File> f; for (int i = 0; i < recent.getNumFiles(); ++i) f.add (recent.getFile (i)); return f; }
    void recentMenu()
    {
        juce::PopupMenu m; m.addSectionHeader ("Lately");
        for (const auto& f : recentFiles()) m.addItem (f.getFileName(), [this, f] { openFile (f); });
        if (recent.getNumFiles() == 0) m.addItem ("Nothing yet", false, false, {});
        m.showMenuAsync (below (bOpen));
    }
    juce::File folder() const { if (file != juce::File()) return file.getParentDirectory(); const juce::File f (settings.getValue ("folder")); return f.isDirectory() ? f : juce::File::getSpecialLocation (juce::File::userMusicDirectory); }
    void chooseSong()
    {
        chooser = std::make_unique<juce::FileChooser> ("Open a song", folder(), audiofiles::openPattern());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
        {
            const auto f = c.getResult(); if (f == juce::File()) return;
            settings.setValue ("folder", f.getParentDirectory().getFullPathName()); openFile (f);
        });
    }
    void applyFirst (const juce::String& verb, std::function<void()> then)
    {
        if (chain.isEmpty()) { then(); return; }
        dialogs::ask (this, "The correction isn't applied yet", "You hear the chain while the song plays, but it is not part of the song until you apply it.",
                      { "Apply it, then " + verb, juce::String (verb == "save" ? "Save" : "Export") + " without it", "Cancel" }, [this, then] (int a) { if (a == 0) apply (then); else if (a == 1) then(); });
    }
    void save (std::function<void()> then)
    {
        if (doc.isEmpty() || busy.isRunning()) return;
        applyFirst ("save", [this, then]
        {
            if (! audiofiles::canSaveOver (file)) { saveCopy (then); return; }
            if (mayReplace) { write (file, audiofiles::optionsFor (file, bits, isFloat), then); return; }
            if (! doc.isDirty()) { say ("Nothing has changed"); if (then) then(); return; }
            dialogs::ask (this, "Replace the original?", file.getFileName() + " is the file you opened. Saving over it can't be undone once you close the song.", { "Save a copy", "Replace it", "Cancel" }, [this, then] (int a)
            {
                if (a == 0) saveCopy (then); else if (a == 1) write (file, audiofiles::optionsFor (file, bits, isFloat), then);
            });
        });
    }
    void saveCopy (std::function<void()> then)
    {
        if (doc.isEmpty() || busy.isRunning()) return;
        const auto o = audiofiles::optionsFor (file, bits, isFloat);
        pickTarget ("Save a copy", folder().getNonexistentChildFile (file.getFileNameWithoutExtension() + " edit", audiofiles::extension (o.format), false), [this, then, o] (juce::File f)
        {
            auto p = o;
            if (f.hasFileExtension ("wav")) p.format = audiofiles::Format::wav; else if (f.hasFileExtension ("aif;aiff")) p.format = audiofiles::Format::aiff; else if (f.hasFileExtension ("flac")) p.format = audiofiles::Format::flac;
            else f = f.getSiblingFile (f.getFileName() + audiofiles::extension (p.format));
            write (f, p, then);
        });
    }
    void pickTarget (const juce::String& title, const juce::File& suggestion, std::function<void (juce::File)> then)
    {
        chooser = std::make_unique<juce::FileChooser> (title, suggestion, "*.wav;*.aiff;*.aif;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                              [then] (const juce::FileChooser& c) { if (c.getResult() != juce::File()) then (c.getResult()); });
    }
    static juce::String overs (int n) { return n == 0 ? juce::String() : ". " + juce::String (n) + (n == 1 ? " sample was" : " samples were") + " over full scale and held there."; }
    void write (const juce::File& f, audiofiles::SaveOptions o, std::function<void()> then)
    {
        auto r = std::make_shared<audiofiles::Saved>(); const auto song = doc.get();
        busy.run ("Saving", false, [=] (auto&, auto&) { *r = audiofiles::save (*song, f, o); }, [this, r, f, o, then] (bool)
        {
            if (r->error.isNotEmpty()) { dialogs::tell (this, "Not saved", r->error); return; }
            file = f; bits = o.bits; isFloat = o.bits == 32; channels = 2; mayReplace = true;
            recent.addFile (f); settings.setValue ("recent", recent.toString()); start.setRecent (recentFiles());
            doc.markSaved(); say ("Saved" + overs (r->overs));
            if (then) then();
        });
    }
    void exportSong()
    {
        if (doc.isEmpty() || busy.isRunning()) return;
        applyFirst ("export", [this]
        {
            auto* w = new juce::AlertWindow ("Export", {}, juce::MessageBoxIconType::NoIcon, this);
            w->addComboBox ("format", { "WAV", "AIFF", "FLAC" }, "Format"); w->addComboBox ("bits", { "16 bit, for CD", "24 bit", "32 bit float, WAV only" }, "Depth");
            juce::StringArray parts { "Whole song" }; if (! doc.selection.empty()) parts.add ("Selection");
            w->addComboBox ("part", parts, "Part");
            w->getComboBoxComponent ("format")->setSelectedItemIndex (settings.getIntValue ("exportFormat", 0)); w->getComboBoxComponent ("bits")->setSelectedItemIndex (settings.getIntValue ("exportBits", 1));
            w->addButton ("Export", 1, juce::KeyPress (juce::KeyPress::returnKey)); w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            look::setKind (*w->getButton (0), look::golden);
            w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
            {
                if (r != 1) return;
                const int f = w->getComboBoxComponent ("format")->getSelectedItemIndex(), b = w->getComboBoxComponent ("bits")->getSelectedItemIndex(); const bool part = w->getComboBoxComponent ("part")->getSelectedItemIndex() == 1;
                settings.setValue ("exportFormat", f); settings.setValue ("exportBits", b);
                audiofiles::SaveOptions o { (audiofiles::Format) f, b == 0 ? 16 : b == 1 || f != 0 ? 24 : 32 };
                exportTo (o, part);
            }), true);
        });
    }
    void exportTo (audiofiles::SaveOptions o, bool part)
    {
        const auto ext = audiofiles::extension (o.format);
        pickTarget ("Export", folder().getNonexistentChildFile (file.getFileNameWithoutExtension() + (part ? " part" : " master"), ext, false), [this, o, ext, part] (juce::File f)
        {
            if (! f.hasFileExtension (ext) && ! (o.format == audiofiles::Format::aiff && f.hasFileExtension ("aif"))) f = f.getSiblingFile (f.getFileName() + ext);
            if (f == file && ! part && ! mayReplace) { dialogs::tell (this, "Choose another name", "That is the file you opened. Save replaces it; Export writes a new one."); return; }
            auto song = std::make_shared<Song> (*doc.get());
            if (part)
            {
                const auto s = doc.selection; song->pieces = doc.get()->cutOut (s.a, s.b); song->markers.clear();
                for (auto m : doc.get()->markers) if (m.at >= s.a && m.at < s.b) { m.at -= s.a; song->markers.push_back (m); }
                song->finish();
            }
            auto r = std::make_shared<audiofiles::Saved>();
            busy.run ("Exporting", false, [=] (auto&, auto&) { *r = audiofiles::save (*song, f, o); }, [this, r, f] (bool)
            {
                if (r->error.isNotEmpty()) dialogs::tell (this, "Not exported", r->error); else say ("Exported " + f.getFileName() + overs (r->overs));
            });
        });
    }
};
}
