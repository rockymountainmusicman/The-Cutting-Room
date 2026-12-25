#pragma once
// The strip along the bottom: the reels, the meters and the numbers.
#include "Look.h"
#include "../engine/Document.h"

namespace cuttingroom
{

// Two reels that hold as much tape as there is song left and played, and turn with it.
class Reels : public juce::Component, public juce::SettableTooltipClient
{
public:
    Reels() { setTooltip ("Drag to pull the tape by hand and hear it: right is forwards, left is backwards. A quick pull winds further."); setMouseCursor (juce::MouseCursor::DraggingHandCursor); }
    std::function<void()> onGrab, onLetGo;
    std::function<void (double)> onWind;                          // by this many seconds
    void set (double seconds, double length)
    {
        if (std::abs (seconds - now) < 0.002 && juce::approximatelyEqual (length, total)) return;
        now = seconds; total = length; repaint();
    }
    void paint (juce::Graphics& g) override
    {
        const float part = total > 0 ? (float) juce::jlimit (0.0, 1.0, now / total) : 0.0f;
        const float full = 60.0f, bare = 27.0f;                   // the tape's area stays the same as it moves from reel to reel
        auto radius = [&] (float share) { return std::sqrt (bare * bare + share * (full * full - bare * bare)); };
        const float left = radius (1.0f - part), right = radius (part), cy = (float) getHeight() * 0.5f - 3.0f;
        const juce::Point<float> a (72.0f, cy), b (258.0f, cy);
        g.setColour (look::ink);
        const float floorY = cy + 69.0f;
        g.drawLine (a.x, floorY, b.x, floorY, 2.2f);
        reel (g, a, total > 0 ? left : 0.0f, (float) (-now * kTape / left));
        reel (g, b, total > 0 ? right : 0.0f, (float) (-now * kTape / right));
        g.setColour (look::ink); g.fillRect (150.0f, floorY - 15.0f, 30.0f, 19.0f);
        g.setColour (look::yellow); g.fillRect (156.0f, floorY - 9.5f, 7.0f, 8.0f); g.fillRect (167.0f, floorY - 9.5f, 7.0f, 8.0f);
    }
    void mouseDown (const juce::MouseEvent& e) override { was = e.position; time = juce::Time::getMillisecondCounterHiRes(); pace = 0; if (onGrab) onGrab(); }
    void mouseUp (const juce::MouseEvent&) override { if (onLetGo) onLetGo(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        // the tape moves with the mouse, at the speed the reels show. A quick pull goes up to three times as far.
        const double by = e.position.x - was.x, ms = juce::Time::getMillisecondCounterHiRes(), took = juce::jmax (4.0, ms - time) * 0.001;
        pace += juce::jmin (1.0, took / 0.05) * (std::abs (by) / took - pace);
        if (onWind) onWind (by / kTape * (1.0 + juce::jlimit (0.0, 2.0, (pace - 300.0) / 300.0)));
        was = e.position; time = ms;
    }
private:
    static constexpr double kTape = 95.0;                         // this much tape goes by in a second
    double now = -1, total = 0, time = 0, pace = 0; juce::Point<float> was;
    static void reel (juce::Graphics& g, juce::Point<float> c, float tape, float angle)
    {
        constexpr float R = 66.0f;
        auto ring = [&g, c] (float r, float w) { g.drawEllipse (c.x - r, c.y - r, 2 * r, 2 * r, w); };
        auto disc = [&g, c] (float r) { g.fillEllipse (c.x - r, c.y - r, 2 * r, 2 * r); };
        g.setColour (look::paper); disc (R); g.setColour (look::ink); ring (R, 2.4f);
        if (tape > 0) { g.setColour (look::wood); disc (tape); g.setColour (look::ink); for (float r = 27.0f; r < tape; r += 2.6f) ring (r, 1.0f); ring (tape, 1.0f); }
        for (int k = 0; k < 3; ++k)
        {
            juce::Path p;
            p.startNewSubPath (22.0f, -7.0f); p.lineTo (R - 2.0f, -12.0f); p.quadraticTo (R + 0.4f, 0.0f, R - 2.0f, 12.0f); p.lineTo (22.0f, 7.0f); p.closeSubPath();
            const auto t = juce::AffineTransform::rotation (angle + (float) k * juce::MathConstants<float>::twoPi / 3.0f).translated (c.x, c.y);
            g.setColour (look::paper); g.fillPath (p, t); g.setColour (look::ink); g.strokePath (p, juce::PathStrokeType (1.8f), t);
        }
        g.setColour (look::paper); disc (22.5f); g.setColour (look::ink); ring (22.5f, 2.2f);
        g.setColour (look::yellow); disc (9.0f); g.setColour (look::ink); ring (9.0f, 1.8f);
    }
};

class Meters : public juce::Component, public juce::SettableTooltipClient
{
public:
    Meters() { setTooltip ("What you hear now, one step per dB. The dot shows how well it survives in mono: to the right is safe, left of the middle it thins out. Click to clear the red."); }
    void push (float l, float r, float corr)                      // called at 30 a second
    {
        const float in[2] = { l, r };
        bool move = false;
        for (int c = 0; c < 2; ++c)
        {
            const float d = juce::Decibels::gainToDecibels (in[c], -90.0f);
            const float next = juce::jmax (d, level[c] - 0.9f);
            if (d >= hold[c]) { hold[c] = d; held[c] = 40; } else if (--held[c] < 0) hold[c] = juce::jmax (-90.0f, hold[c] - 1.0f);
            if (in[c] > 1.0f) over[c] = true;
            move = move || (int) next != (int) level[c]; level[c] = next;
        }
        if (std::abs (corr - mono) > 0.005f) { mono += 0.3f * (corr - mono); move = true; }
        if (move) repaint();
    }
    void mouseDown (const juce::MouseEvent&) override { over[0] = over[1] = false; repaint(); }
    void paint (juce::Graphics& g) override
    {
        for (int c = 0; c < 2; ++c)
        {
            const float y = 6.0f + 31.0f * (float) c;
            g.setColour (look::ink); g.setFont (look::title (16.0f)); g.drawText (c == 0 ? "L" : "R", juce::Rectangle<float> (0, y, 16, 23), juce::Justification::centredLeft);
            g.fillRect (18.0f, y, 236.0f, 23.0f);
            for (int i = 0; i < kSteps; ++i)
            {
                const float at = (float) (i - kSteps + 1 + kAbove);
                const bool lit = level[c] >= at - 1.0f || (int) std::floor (hold[c]) == (int) at - 1;
                g.setColour (at > 0 ? (lit || over[c] ? look::hot.brighter (0.25f) : juce::Colour (0xff4a3230)) : lit ? look::yellow : juce::Colour (0xff3a3d42));
                g.fillRect (x (i), y + 4.0f, 3.1f, 15.0f);
            }
        }
        g.setColour (look::ink); g.setFont (look::text (13.0f));
        for (int d : { -40, -30, -20, -10, 0 }) g.drawText (juce::String (d), juce::Rectangle<float> (x (d + kSteps - 1 - kAbove) - 16.0f, 66.0f, 32.0f, 16.0f), juce::Justification::centred);
        g.drawText ("Mono safe", juce::Rectangle<float> (18, 90, 70, 18), juce::Justification::centredLeft);
        g.drawLine (92, 99, 254, 99, 1.6f); g.drawLine (173, 94, 173, 104, 1.6f);
        const float px = 173.0f + 77.0f * juce::jlimit (-1.0f, 1.0f, mono);
        g.setColour (mono < 0 ? look::hot : look::yellow); g.fillEllipse (px - 6, 93, 12, 12); g.setColour (look::ink); g.drawEllipse (px - 6, 93, 12, 12, 1.6f);
    }
private:
    static constexpr int kSteps = 48, kAbove = 3;
    static float x (int i) { return 22.0f + 4.8f * (float) i; }
    float level[2] { -90, -90 }, hold[2] { -90, -90 }, mono = 1; int held[2] { 0, 0 }; bool over[2] { false, false };
};

class Numbers : public juce::Component, public juce::SettableTooltipClient
{
public:
    Numbers() { setTooltip ("LUFS is loudness as streaming services count it. True peak includes the peaks between samples; keep it at or under -1 dB for streaming. Range is the distance between the quiet and the loud passages."); }
    void set (const loudness::Result& whole, const loudness::Result& part, bool hasPart) { w = whole; p = part; two = hasPart; repaint(); }
    void paint (juce::Graphics& g) override
    {
        g.setColour (look::ink); g.setFont (look::text (14.5f));
        const float c1 = 90, c2 = 176, cw = 80;
        g.drawText ("Song", juce::Rectangle<float> (c1, 0, cw, 22), juce::Justification::centredRight); g.drawText ("Selection", juce::Rectangle<float> (c2, 0, cw, 22), juce::Justification::centredRight);
        const char* names[] = { "Loudness, LUFS", "True peak, dB", "Range, LU" };
        for (int i = 0; i < 3; ++i)
        {
            const float y = 25.0f + 29.0f * (float) i;
            g.setColour (look::ink.withAlpha (0.35f)); g.fillRect (0.0f, y - 1.5f, c2 + cw, 1.0f);
            g.setColour (look::ink); g.setFont (look::text (15.0f)); g.drawText (names[i], juce::Rectangle<float> (0, y, 122, 27), juce::Justification::centredLeft);
            for (int k = 0; k < 2; ++k)
            {
                const auto& r = k == 0 ? w : p; const bool show = r.valid && (k == 0 || two);
                const double v = i == 0 ? r.lufs : i == 1 ? r.truePeakDb : r.range;
                const juce::String s = ! show ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) : i < 2 && v < -100 ? juce::String ("silent") : (i == 1 && v > 0 ? "+" : "") + juce::String (v, 1);
                g.setColour (show && i == 1 && v > 0 ? look::hot : look::ink); g.setFont (look::strong (16.5f));
                g.drawText (s, juce::Rectangle<float> (k == 0 ? c1 : c2, y, cw, 27), juce::Justification::centredRight);
            }
        }
    }
private:
    loudness::Result w, p; bool two = false;
};
}
