#pragma once
// Pick a style, measure, see what was found, switch off what you don't agree with, apply.
#include "Look.h"
#include "../correction/Correction.h"

namespace cuttingroom
{

class CorrectionPanel : public juce::Component
{
public:
    CorrectionPanel()
    {
        style.addItemList (correction::styles(), 1); style.setSelectedId (1, juce::dontSendNotification);
        style.setTitle ("Music style"); style.setTooltip ("The kind of music the measurement aims at");
        measure.setTooltip ("Listen to the selection, or the whole song when nothing is selected, and work out what to correct");
        finish.setTooltip ("Also add this style's own tape or tube colour and a little of its room. Taste, not a correction.");
        apply.setTooltip ("Write the chain's sound into the song. Undo takes it back.");
        workshop.setTooltip ("See the chain, change any effect, or build one of your own");
        look::setKind (measure, look::golden); look::setKind (apply, look::dark);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &style, &measure, &finish, &workshop, &apply, &viewport }) { addAndMakeVisible (c); c->setMouseClickGrabsKeyboardFocus (false); }
        viewport.setViewedComponent (&list, false); viewport.setScrollBarsShown (true, false); viewport.setScrollBarThickness (9);
        measure.onClick = [this] { if (onMeasure) onMeasure(); };
        apply.onClick = [this] { if (onApply) onApply(); };
        workshop.onClick = [this] { if (onWorkshop) onWorkshop(); };
        update();
    }
    ~CorrectionPanel() override { viewport.setViewedComponent (nullptr, false); }

    std::function<void()> onMeasure, onApply, onWorkshop, onSwitched;
    juce::ComboBox style;
    juce::ToggleButton finish { "Add the style's colour and space" };

    correction::Report report;
    void showReport (correction::Report r, const juce::String& where) { report = std::move (r); measured = true; applied = false; place = where; rebuild(); }
    void forget() { report = {}; measured = applied = false; place = {}; rebuild(); }
    void setApplied (bool a) { if (applied == a) return; applied = a; rebuild(); }

    // what surrounds the panel: is there a song, a selection, a chain?
    void setState (bool song, bool selection, const juce::StringArray& chain)
    {
        if (song == hasSong && selection == hasSelection && chain == effects) return;
        hasSong = song; hasSelection = selection; effects = chain; update();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (look::pan);
        g.setColour (look::ink);
        const int w = getWidth() - 2 * kEdge;
        g.setFont (look::title (25.0f)); g.drawText ("Correction", kEdge, 14, 200, 32, juce::Justification::centredLeft);
        g.setFont (look::text (14.5f)); g.drawText (place, kEdge + 140, 16, w - 140, 30, juce::Justification::centredRight);
        paintCurve (g, curve.toFloat());

        const auto body = viewport.getBounds();
        if (! measured || (report.findings.empty() && ! applied))
        {
            g.setFont (look::text (15.5f)); g.setColour (look::ink);
            const juce::String s = ! hasSong ? "Open a song to begin."
                                 : ! measured ? "Select a part of the song, pick the style and press Measure. What stands out is listed here, each with the effect that corrects it."
                                 : report.notes.isEmpty() ? juce::String ("Nothing here needs correcting for this style.") : report.notes.joinIntoString (" ");
            g.drawFittedText (s, body.reduced (0, 10).withHeight (100), juce::Justification::topLeft, 5, 1.0f);
        }
        g.setColour (look::ink); g.fillRect (kEdge, getHeight() - 98, w, 2);
        g.setFont (look::label (14.5f));
        g.drawFittedText (applied ? "Applied. Compare Before and After, or undo." : effects.isEmpty() ? juce::String ("No chain loaded") : effects.joinIntoString (", then "),
                          kEdge, getHeight() - 92, w, 34, juce::Justification::centredLeft, 2, 0.85f);
    }
    void resized() override
    {
        const int w = getWidth() - 2 * kEdge;
        measure.setBounds (getWidth() - kEdge - 98, 54, 98, 34); style.setBounds (kEdge, 54, w - 108, 34);
        finish.setBounds (kEdge, 95, w, 26);
        curve = { kEdge, 128, w, 112 };
        viewport.setBounds (kEdge, 266, w, juce::jmax (40, getHeight() - 98 - 270));
        workshop.setBounds (kEdge, getHeight() - 52, w / 2 - 5, 36); apply.setBounds (kEdge + w / 2 + 5, getHeight() - 52, w - w / 2 - 5, 36);
        layoutRows();
    }

private:
    static constexpr int kEdge = 20;
    juce::TextButton measure { "Measure" }, workshop { "Open The Workshop" }, apply { "Apply to song" };
    juce::Rectangle<int> curve;
    juce::Viewport viewport;
    juce::Component list;
    juce::String place;
    juce::StringArray effects;
    bool measured = false, applied = false, hasSong = false, hasSelection = false;

    struct Row : juce::Component, juce::SettableTooltipClient
    {
        Row (const correction::Finding& f, bool canSwitch) : finding (f)
        {
            setTooltip (f.detail + (f.suggested ? "\nNothing is wrong here. Switch it on if you like it better." : "") + (f.numbers.isNotEmpty() ? "\n" + f.numbers : juce::String()) + (f.action.isNotEmpty() ? "\n" + f.action : juce::String()));
            if (f.effect.isNotEmpty())
            {
                addAndMakeVisible (on); on.setToggleState (f.on, juce::dontSendNotification); on.setEnabled (canSwitch); on.setTitle (f.title); on.setMouseClickGrabsKeyboardFocus (false);
                on.setTooltip (getTooltip());
            }
        }
        void resized() override { on.setBounds (0, 0, 40, getHeight()); }
        void paint (juce::Graphics& g) override
        {
            g.setColour (look::ink.withAlpha (0.35f)); g.fillRect (0, 0, getWidth(), 1);
            const bool active = finding.effect.isEmpty() || on.getToggleState();
            g.setColour (look::ink.withAlpha (active ? 1.0f : 0.55f));
            const auto f = look::label (14.5f);
            const int right = finding.effect.isEmpty() ? 0 : look::widthOf (f, finding.effect) + 8;
            g.setFont (f); g.drawText (finding.effect, getWidth() - right - 4, 0, right, getHeight(), juce::Justification::centredRight);
            const int x = 47, w = getWidth() - x - right - 6;
            g.setFont (look::text (15.5f)); g.drawText (finding.title, x, 7, w, 20, juce::Justification::centredLeft, true);
            g.setFont (look::text (13.5f)); g.drawText ((finding.suggested ? "Taste: " : "") + (finding.action.isNotEmpty() ? finding.action : finding.numbers), x, 27, w, 18, juce::Justification::centredLeft, true);
        }
        correction::Finding finding; juce::ToggleButton on;
    };
    std::vector<std::unique_ptr<Row>> rows;

    void rebuild()
    {
        rows.clear();
        for (size_t i = 0; i < report.findings.size(); ++i)
        {
            auto r = std::make_unique<Row> (report.findings[i], ! applied);
            r->on.onClick = [this, i] { report.findings[i].on = rows[i]->on.getToggleState(); rows[i]->repaint(); if (onSwitched) onSwitched(); };
            list.addAndMakeVisible (*r); rows.push_back (std::move (r));
        }
        layoutRows(); update();
    }
    void layoutRows()
    {
        const int h = 52, all = h * (int) rows.size(), w = viewport.getWidth() - (all > viewport.getHeight() ? 12 : 0);
        list.setSize (w, all);
        for (int i = 0; i < (int) rows.size(); ++i) rows[(size_t) i]->setBounds (0, i * h, w, h);
    }
    void update()
    {
        measure.setEnabled (hasSong); workshop.setEnabled (hasSong);
        apply.setEnabled (hasSong && ! effects.isEmpty()); apply.setButtonText (hasSelection ? "Apply to selection" : "Apply to song");
        repaint();
    }

    void paintCurve (juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setColour (look::paper); g.fillRect (r);
        auto x = [r] (double hz) { return r.getX() + (float) (std::log (hz / 20.0) / std::log (1000.0)) * r.getWidth(); };
        g.setFont (look::text (13.0f));
        for (auto [hz, name] : { std::pair<double, const char*> { 100, "100 Hz" }, { 1000, "1 kHz" }, { 10000, "10 kHz" } })
        {
            g.setColour (look::ink.withAlpha (0.2f)); g.fillRect (x (hz), r.getY(), 1.0f, r.getHeight() - 17.0f);
            g.setColour (look::ink); g.drawText (name, juce::Rectangle<float> (x (hz) - 30, r.getBottom() - 18, 60, 16), juce::Justification::centred);
        }
        if (! report.hz.empty() && report.mix.size() == report.hz.size() && report.target.size() == report.hz.size())
        {
            double lo = 1e9, hi = -1e9;
            for (size_t i = 0; i < report.hz.size(); ++i) if (report.hz[i] >= report.from && report.hz[i] <= report.to) for (double v : { report.mix[i], report.target[i] }) { lo = juce::jmin (lo, v); hi = juce::jmax (hi, v); }
            const double span = juce::jmax (18.0, hi - lo), middle = 0.5 * (hi + lo);
            auto draw = [&] (const std::vector<double>& v, juce::Colour c, float w, bool dashed)
            {
                juce::Path p; bool first = true;
                for (size_t i = 0; i < v.size(); ++i)
                {
                    if (report.hz[i] < juce::jmax (20.0, report.from * 0.9) || report.hz[i] > 20000) continue;
                    const float px = x (report.hz[i]), py = juce::jlimit (r.getY() + 3, r.getBottom() - 18, r.getY() + (r.getHeight() - 18) * (float) (0.5 - (v[i] - middle) / (span * 1.15)));
                    if (first) p.startNewSubPath (px, py); else p.lineTo (px, py);
                    first = false;
                }
                g.setColour (c);
                if (dashed) { const float d[] = { 5, 4 }; juce::Path q; juce::PathStrokeType (w).createDashedStroke (q, p, d, 2); g.fillPath (q); }
                else g.strokePath (p.createPathWithRoundedCorners (6.0f), juce::PathStrokeType (w));
            };
            draw (report.mix, look::hot, 2.8f, false); draw (report.target, look::ink, 1.9f, true);
        }
        g.setColour (look::ink); g.drawRect (r, 1.6f);
        const float y = r.getBottom() + 12.0f;
        g.setFont (look::text (13.5f));
        g.setColour (look::hot); g.fillRect (r.getX(), y - 1.4f, 22.0f, 2.8f);
        g.setColour (look::ink); g.drawText (measured ? "As measured" : "Your mix", juce::Rectangle<float> (r.getX() + 29, y - 9, 90, 18), juce::Justification::centredLeft);
        for (int i = 0; i < 3; ++i) g.fillRect (r.getX() + 125 + 9.0f * (float) i, y - 1.0f, 5.0f, 2.0f);
        g.drawText ("Style target", juce::Rectangle<float> (r.getX() + 156, y - 9, 100, 18), juce::Justification::centredLeft);
    }
};
}
