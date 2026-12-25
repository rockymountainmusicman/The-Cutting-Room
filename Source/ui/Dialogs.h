#pragma once
// Questions, the wait screen, the gain slider and the start screen.
#include "Look.h"
#include <atomic>
#include <thread>

namespace cuttingroom
{

namespace dialogs
{
    // a question with two or three answers; the last one is also what Escape means. 'answer' gets the index.
    inline void ask (juce::Component* over, const juce::String& title, const juce::String& message, const juce::StringArray& answers, std::function<void (int)> answer)
    {
        auto* w = new juce::AlertWindow (title, message, juce::MessageBoxIconType::NoIcon, over);
        for (int i = 0; i < answers.size(); ++i)
        {
            const bool last = i == answers.size() - 1;
            w->addButton (answers[i], i, last ? juce::KeyPress (juce::KeyPress::escapeKey) : juce::KeyPress(), i == 0 ? juce::KeyPress (juce::KeyPress::returnKey) : juce::KeyPress());
            if (i == 0 && answers.size() > 1) if (auto* b = w->getButton (0)) look::setKind (*b, look::golden);
        }
        w->enterModalState (true, juce::ModalCallbackFunction::create ([answer] (int r) { if (answer) answer (r); }), true);
    }
    inline void tell (juce::Component* over, const juce::String& title, const juce::String& message) { ask (over, title, message, { "OK" }, {}); }
    inline void askText (juce::Component* over, const juce::String& title, const juce::String& text, std::function<void (juce::String)> answer)
    {
        auto* w = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon, over);
        w->addTextEditor ("t", text); w->getTextEditor ("t")->applyFontToAllText (look::text (15.0f)); w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey)); w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        look::setKind (*w->getButton (0), look::golden); for (int i = 0; i < 2; ++i) w->getButton (i)->setWantsKeyboardFocus (false);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, answer] (int r) { if (r == 1) answer (w->getTextEditorContents ("t").trim()); }), true);
        // once the window is really there: some systems hand the keyboard over a moment later
        juce::Timer::callAfterDelay (120, [safe = juce::Component::SafePointer<juce::TextEditor> (w->getTextEditor ("t"))] { if (safe != nullptr) { safe->grabKeyboardFocus(); safe->selectAll(); } });
    }
}

// Covers the window while something long runs on a thread of its own.
class Busy : public juce::Component, private juce::Timer
{
public:
    using Work = std::function<void (std::atomic<float>& progress, const std::atomic<bool>& stop)>;
    Busy() { addAndMakeVisible (cancel); cancel.setWantsKeyboardFocus (false); cancel.onClick = [this] { stop = true; cancel.setEnabled (false); }; setVisible (false); }
    ~Busy() override { stop = true; if (thread.joinable()) thread.join(); }

    bool isRunning() const { return running; }
    // 'done (cancelled)' comes back on the message thread
    void run (const juce::String& what, bool canCancel, Work work, std::function<void (bool)> done)
    {
        jassert (! running);
        if (thread.joinable()) thread.join();
        title = what; progress = -1.0f; stop = false; finished = false; running = true; after = std::move (done); began = juce::Time::getMillisecondCounter();
        cancel.setVisible (canCancel); cancel.setEnabled (true);
        setAlpha (0.0f); setVisible (true); toFront (false);           // short jobs never flash the panel
        thread = std::thread ([this, work = std::move (work)] { work (progress, stop); finished = true; });
        startTimerHz (30);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (look::fog.withAlpha (0.55f));
        const auto r = box().toFloat();
        g.setColour (look::pan); g.fillRect (r); g.setColour (look::ink); g.drawRect (r, 2.0f);
        g.setFont (look::title (22.0f)); g.drawText (title, r.withTrimmedTop (20).withHeight (34), juce::Justification::centred);
        const auto bar = juce::Rectangle<float> (r.getX() + 40, r.getY() + 74, r.getWidth() - 80, 14);
        g.fillRect (bar);
        const float p = progress;
        const float t = (float) std::fmod ((juce::Time::getMillisecondCounter() - began) / 1600.0, 1.0);
        g.setColour (look::yellow);
        if (p >= 0) g.fillRect (bar.reduced (3.0f).withWidth ((bar.getWidth() - 6.0f) * p));
        else { g.saveState(); g.reduceClipRegion (bar.reduced (3.0f).toNearestInt()); g.fillRect (bar.getX() + (bar.getWidth() + 80.0f) * t - 80.0f, bar.getY() + 3.0f, 80.0f, 8.0f); g.restoreState(); }
    }
    void resized() override { cancel.setBounds (box().withTrimmedTop (106).withSizeKeepingCentre (110, 34)); }
private:
    juce::TextButton cancel { "Cancel" };
    juce::String title; std::atomic<float> progress { -1.0f }; std::atomic<bool> stop { false }, finished { false }; bool running = false;
    std::function<void (bool)> after; juce::uint32 began = 0; std::thread thread;
    juce::Rectangle<int> box() const { return getLocalBounds().withSizeKeepingCentre (420, 164); }
    void timerCallback() override
    {
        if (finished)
        {
            stopTimer(); thread.join(); running = false; setVisible (false);
            auto f = std::move (after); after = {}; if (f) f (stop);
            return;
        }
        if (juce::Time::getMillisecondCounter() - began > 250) { setAlpha (1.0f); repaint(); }
    }
};

class GainBox : public juce::Component
{
public:
    explicit GainBox (std::function<void (float)> onApply)
    {
        slider.setRange (-24.0, 24.0, 0.1); slider.setValue (0.0); slider.setDoubleClickReturnValue (true, 0.0);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 28); slider.setTextValueSuffix (" dB"); slider.setNumDecimalPlacesToDisplay (1); slider.setTitle ("Gain");
        apply.onClick = [this, onApply] { const auto v = (float) slider.getValue(); if (auto* c = findParentComponentOfClass<juce::CallOutBox>()) c->dismiss(); onApply (v); };
        look::setKind (apply, look::golden);
        addAndMakeVisible (slider); addAndMakeVisible (apply); setSize (400, 50);
    }
    void resized() override { apply.setBounds (getWidth() - 76, 8, 72, 34); slider.setBounds (4, 4, getWidth() - 92, 42); }
private:
    juce::Slider slider; juce::TextButton apply { "Apply" };
};

// what stands where the waveform will be, before there is a song
class StartScreen : public juce::Component
{
public:
    StartScreen() { addAndMakeVisible (open); look::setKind (open, look::golden); open.setWantsKeyboardFocus (false); open.onClick = [this] { if (onOpen) onOpen ({}); }; }
    std::function<void (juce::File)> onOpen;                      // an empty file: ask which
    void setRecent (const juce::Array<juce::File>& files)
    {
        recent.clear();
        for (int i = 0; i < juce::jmin (5, files.size()); ++i)
        {
            auto* b = recent.add (new juce::TextButton (files[i].getFileName())); b->setTooltip (files[i].getFullPathName()); b->setWantsKeyboardFocus (false);
            b->onClick = [this, f = files[i]] { if (onOpen) onOpen (f); };
            addAndMakeVisible (b);
        }
        resized(); repaint();
    }
    void setHover (bool h) { if (hover != h) { hover = h; repaint(); } }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (look::paper);
        g.setColour (look::ink.withAlpha (0.10f));                // a quiet engraved groove across the empty tape
        for (float x = 0; x < (float) getWidth(); x += 4.0f) { const float h = 26.0f + 18.0f * std::sin (x * 0.021f) * std::sin (x * 0.0047f); g.fillRect (x, (float) top() - 110.0f - h, 1.4f, 2 * h); }
        if (hover) { g.setColour (look::yellow); g.drawRect (getLocalBounds().reduced (8), 5); }
        g.setColour (look::ink);
        g.setFont (look::title (38.0f)); g.drawText ("Drop a song here", 0, top() - 34, getWidth(), 50, juce::Justification::centred);
        g.setFont (look::text (17.0f)); g.drawText ("WAV, AIFF, FLAC, or MP3 where the system reads it. Your file is not touched until you save.", 0, top() + 20, getWidth(), 26, juce::Justification::centred);
        if (! recent.isEmpty()) { g.setFont (look::label (15.0f)); g.drawText ("Lately", 0, top() + 132, getWidth(), 22, juce::Justification::centred); }
    }
    void resized() override
    {
        open.setBounds (getWidth() / 2 - 75, top() + 68, 150, 42);
        for (int i = 0; i < recent.size(); ++i) recent[i]->setBounds (getWidth() / 2 - 190, top() + 160 + 42 * i, 380, 36);
    }
private:
    juce::TextButton open { "Open a song" }; juce::OwnedArray<juce::TextButton> recent; bool hover = false;
    int top() const { return juce::jmax (150, getHeight() / 2 - 110); }
};
}
