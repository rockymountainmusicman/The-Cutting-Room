#pragma once
// The song as a waveform: an overview of all of it, and the part being worked on, with the ruler and the markers.
#include "Look.h"
#include "../engine/Document.h"

namespace cuttingroom
{

// what part of the song is on screen, shared by the overview and the big view
struct View
{
    double from = 0.0, perPixel = 1.0;       // samples
    int width = 1;                           // pixels of the big view
    double to() const { return from + perPixel * width; }
    float x (double sample) const { return (float) ((sample - from) / perPixel); }
    double sample (float px) const { return from + (double) px * perPixel; }
    void limit (juce::int64 length)
    {
        const double most = juce::jmax (1.0, (double) length / juce::jmax (1, width));
        perPixel = juce::jlimit (juce::jmin (1.0 / 40.0, most), most, perPixel);
        from = juce::jlimit (0.0, juce::jmax (0.0, (double) length - perPixel * width), from);
    }
};

class Overview : public juce::Component, public juce::SettableTooltipClient
{
public:
    Overview (Document& d, View& v) : doc (d), view (v) { setTooltip ("The whole song. Drag to move the view below."); setBufferedToImage (true); }
    std::function<void()> onViewChanged;

    void paint (juce::Graphics& g) override
    {
        g.fillAll (look::strip);
        const auto song = doc.get();
        const float h = (float) getHeight() - 2.0f;
        g.setColour (look::ink); g.fillRect (0.0f, h, (float) getWidth(), 2.0f);
        if (song->length == 0) return;
        const float x0 = px (view.from), x1 = px (juce::jmin ((double) song->length, view.to()));
        const juce::Rectangle<float> box (x0, 6.0f, juce::jmax (6.0f, x1 - x0), h - 12.0f);
        g.setColour (look::paper); g.fillRect (box);
        if (! doc.selection.empty()) { g.setColour (look::yellow); const float a = px ((double) doc.selection.a), b = px ((double) doc.selection.b); g.fillRect (a, 6.0f, juce::jmax (1.5f, b - a), h - 12.0f); }
        g.setColour (look::ink);
        const float mid = h * 0.5f, half = h * 0.5f - 10.0f;
        for (float x = kEdge; x < (float) getWidth() - kEdge; x += 2.0f)
        {
            const auto a = (juce::int64) sample (x), l = juce::jmax ((juce::int64) 1, (juce::int64) (sample (x + 2.0f) - sample (x)));
            auto p = song->range (0, a, l); p.add (song->range (1, a, l));
            const float t = juce::jlimit (-1.0f, 1.0f, p.hi) * half, b = juce::jlimit (-1.0f, 1.0f, p.lo) * half;
            g.fillRect (x, mid - t - 0.5f, 1.1f, t - b + 1.0f);
        }
        for (const auto& m : song->markers) g.fillRect (px ((double) m.at) - 0.8f, 0.0f, 1.6f, 6.0f);
        g.drawRect (box, 2.0f);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const double at = sample (e.position.x);
        grab = at >= view.from && at <= view.to() ? at - view.from : view.perPixel * view.width * 0.5;
        mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        view.from = sample (e.position.x) - grab; view.limit (doc.length());
        if (onViewChanged) onViewChanged();
    }
    float px (double s) const { return kEdge + (float) (s / juce::jmax ((juce::int64) 1, doc.length())) * ((float) getWidth() - 2 * kEdge); }

private:
    static constexpr float kEdge = 14.0f;
    Document& doc; View& view; double grab = 0;
    double sample (float x) const { return (double) (x - kEdge) / juce::jmax (1.0f, (float) getWidth() - 2 * kEdge) * (double) doc.length(); }
};

class WaveView : public juce::Component, private juce::Timer
{
public:
    static constexpr int kRuler = 54;

    WaveView (Document& d, View& v) : doc (d), view (v)
    {
        setBufferedToImage (true);
        setWantsKeyboardFocus (false);
        setTitle ("Waveform");
    }
    std::function<void()> onViewChanged;
    std::function<void (juce::int64)> onClick;                    // the cursor was put somewhere
    std::function<void (juce::Point<int>)> onMenu;                // right click, in screen coordinates
    std::function<void (int)> onMarkerMenu;                       // right click on a marker
    double secondsPerSample() const { return 1.0 / doc.rate(); }

    void zoom (double factor, double around)
    {
        const double keep = (around - view.from) / view.perPixel;
        view.perPixel *= factor; view.limit (doc.length());
        view.from = around - keep * view.perPixel; view.limit (doc.length());
        changed();
    }
    void zoomTo (Span s)
    {
        if (s.empty()) return;
        const double margin = (double) s.length() * 0.04;
        view.perPixel = ((double) s.length() + 2 * margin) / juce::jmax (1, view.width);
        view.from = (double) s.a - margin; view.limit (doc.length());
        changed();
    }
    void showAll() { view.from = 0; view.perPixel = 1.0e12; view.limit (doc.length()); changed(); }
    void reveal (juce::int64 at)                                  // pages along when the playhead leaves the view
    {
        if ((double) at >= view.from && (double) at <= view.to()) return;
        view.from = (double) at - view.perPixel * view.width * 0.05; view.limit (doc.length()); changed();
    }
    bool isDragging() const { return drag != Drag::none; }

    void resized() override { view.width = juce::jmax (1, getWidth()); view.limit (doc.length()); }

    void paint (juce::Graphics& g) override
    {
        const auto song = doc.get();
        g.fillAll (look::paper);
        paintRuler (g, *song);
        const auto area = getLocalBounds().withTrimmedTop (kRuler).toFloat();
        const float laneH = area.getHeight() * 0.5f;
        const float a = view.x ((double) doc.selection.a), b = view.x ((double) doc.selection.b);
        const auto lit = area.withX (juce::jmax (-20.0f, a)).withRight (juce::jmin (area.getRight() + 20.0f, juce::jmax (b, a + 1.0f)));
        if (! doc.selection.empty()) { g.setColour (look::yellow); g.fillRect (lit); }

        for (int c = 0; c < 2; ++c)
        {
            const auto lane = area.withY (area.getY() + laneH * (float) c).withHeight (laneH);
            const float mid = lane.getCentreY(), half = laneH * 0.5f - 8.0f;
            g.setColour (look::ink.withAlpha (0.28f));
            for (float level : { 1.0f, 0.5011872f })              // full scale and -6 dB
                for (float side : { -1.0f, 1.0f })
                    for (float x = 0; x < area.getRight(); x += 7.0f) g.fillRect (x, mid + side * level * half - 0.5f, 2.0f, 1.0f);
            {
                juce::Graphics::ScopedSaveState keep (g);
                g.reduceClipRegion (lane.toNearestInt());
                paintWave (g, *song, c, mid, half);
            }
            const juce::Rectangle<float> tag (8.0f, lane.getY() + 8.0f, 26.0f, 26.0f);
            g.setColour (look::paper); g.fillRect (tag); g.setColour (look::ink); g.drawRect (tag, 1.6f);
            g.setFont (look::title (17.0f)); g.drawText (c == 0 ? "L" : "R", tag, juce::Justification::centred);
        }
        g.setColour (look::ink); g.fillRect (0.0f, area.getY() + laneH - 1.0f, area.getWidth(), 2.0f);

        if (! doc.selection.empty())                              // [ ]
            for (int e = 0; e < 2; ++e)
            {
                const float x = e == 0 ? a : b, d = e == 0 ? 1.0f : -1.0f;
                if (x < -20.0f || x > area.getRight() + 20.0f) continue;
                juce::Path p; p.startNewSubPath (x + d * 13.0f, area.getY() + 3.0f); p.lineTo (x + d * 2.0f, area.getY() + 3.0f); p.lineTo (x + d * 2.0f, area.getBottom() - 3.0f); p.lineTo (x + d * 13.0f, area.getBottom() - 3.0f);
                g.strokePath (p, juce::PathStrokeType (hoverEdge == e || (drag == Drag::edge && movingEdge == e) ? 6.0f : 4.5f));
            }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int was = hoverEdge; hoverEdge = edgeAt (e.position);
        if (was != hoverEdge) repaint();
        setMouseCursor (hoverEdge >= 0 ? juce::MouseCursor::LeftRightResizeCursor : e.position.y < kRuler ? (markerAt (e.position) >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor) : juce::MouseCursor::IBeamCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { if (hoverEdge >= 0) { hoverEdge = -1; repaint(); } }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (doc.isEmpty()) return;
        const int m = markerAt (e.position);
        if (e.mods.isPopupMenu())
        {
            if (m >= 0) { if (onMarkerMenu) onMarkerMenu (m); return; }
            const auto at = here (e.position);
            if (doc.selection.empty() || at < doc.selection.a || at > doc.selection.b) { doc.setCursor (at); if (onClick) onClick (at); }
            if (onMenu) onMenu (e.getScreenPosition());
            return;
        }
        if (m >= 0) { drag = Drag::marker; movingMarker = m; return; }
        const int edge = edgeAt (e.position);
        const auto at = here (e.position);
        if (edge >= 0)      { drag = Drag::edge; movingEdge = edge; anchor = edge == 0 ? doc.selection.b : doc.selection.a; }
        else if (e.mods.isShiftDown()) { drag = Drag::select; const auto s = doc.selection; anchor = s.empty() ? doc.cursor : (std::abs (at - s.a) < std::abs (at - s.b) ? s.b : s.a); doc.select ({ anchor, at }); }
        else                { drag = Drag::select; anchor = at; moved = false; }
        last = e.position;
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag == Drag::none) return;
        last = e.position;
        if (drag == Drag::marker) return;
        if (drag == Drag::select && ! moved && std::abs (e.getDistanceFromDragStartX()) < 3) return;
        moved = true;
        apply();
        const bool outside = e.position.x < 0 || e.position.x > (float) getWidth();
        if (outside && ! isTimerRunning()) startTimerHz (40);
        if (! outside) stopTimer();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        stopTimer();
        const auto was = drag; drag = Drag::none;
        if (was == Drag::marker) { const auto song = doc.get(); if (juce::isPositiveAndBelow (movingMarker, (int) song->markers.size())) { const auto at = song->markers[(size_t) movingMarker].at; doc.setCursor (at); if (onClick) onClick (at); } }
        else if (was == Drag::select && ! moved && ! e.mods.isShiftDown()) { doc.setCursor (anchor); if (onClick) onClick (anchor); }
        else if (was != Drag::none && onClick) onClick (doc.selection.a);
        repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override    // the part between two markers
    {
        if (doc.isEmpty() || e.mods.isPopupMenu()) return;
        const auto at = here (e.position); const auto song = doc.get();
        Span s { 0, song->length };
        for (const auto& m : song->markers) { if (m.at <= at) s.a = m.at; else { s.b = m.at; break; } }
        doc.select (s); if (onClick) onClick (s.a);
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (doc.isEmpty()) return;
        if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        {
            const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
            view.from -= d * view.perPixel * view.width * 0.6; view.limit (doc.length()); changed();
        }
        else zoom (std::pow (0.35, (double) w.deltaY), view.sample (e.position.x));
    }
    void mouseMagnify (const juce::MouseEvent& e, float s) override { if (s > 0) zoom (1.0 / s, view.sample (e.position.x)); }

private:
    Document& doc; View& view;
    enum class Drag { none, select, edge, marker } drag = Drag::none;
    int hoverEdge = -1, movingEdge = 0, movingMarker = -1;
    juce::int64 anchor = 0; bool moved = false;
    juce::Point<float> last;

    juce::int64 here (juce::Point<float> p) const { return juce::jlimit ((juce::int64) 0, doc.length(), (juce::int64) std::llround (view.sample (p.x))); }
    void changed() { repaint(); if (onViewChanged) onViewChanged(); }
    void apply()
    {
        const auto at = here ({ juce::jlimit (0.0f, (float) getWidth(), last.x), last.y });
        doc.select ({ juce::jmin (anchor, at), juce::jmax (anchor, at) });
        if (drag == Drag::edge) movingEdge = at < anchor ? 0 : 1;
    }
    void timerCallback() override                                 // held past the edge: the view keeps going, faster further out
    {
        const float over = last.x < 0 ? last.x : last.x - (float) getWidth();
        view.from += juce::jlimit (-60.0f, 60.0f, over * 0.35f) * view.perPixel; view.limit (doc.length());
        apply(); changed();
    }
    int edgeAt (juce::Point<float> p) const
    {
        if (doc.selection.empty() || p.y < kRuler) return -1;
        const float a = std::abs (p.x - view.x ((double) doc.selection.a)), b = std::abs (p.x - view.x ((double) doc.selection.b));
        return juce::jmin (a, b) > 7.0f ? -1 : a <= b ? 0 : 1;
    }

    struct Tag { int marker; juce::Rectangle<float> box; };
    std::vector<Tag> tags (const Song& song) const
    {
        std::vector<Tag> t;
        const auto f = look::title (15.5f);
        for (int i = 0; i < (int) song.markers.size(); ++i)
        {
            const float x = view.x ((double) song.markers[(size_t) i].at);
            const float w = (float) juce::jmin (180, look::widthOf (f, song.markers[(size_t) i].name) + 16);
            if (x + w > 0 && x < (float) getWidth()) t.push_back ({ i, { x, 5.0f, w, 23.0f } });
        }
        for (size_t i = 0; i + 1 < t.size(); ++i) t[i].box.setWidth (juce::jmax (4.0f, juce::jmin (t[i].box.getWidth(), t[i + 1].box.getX() - t[i].box.getX() - 2.0f)));
        return t;
    }
    int markerAt (juce::Point<float> p) const
    {
        if (p.y > 30.0f) return -1;
        for (const auto& t : tags (*doc.get())) if (t.box.contains (p)) return t.marker;
        return -1;
    }

    void paintRuler (juce::Graphics& g, const Song& song)
    {
        g.setColour (look::strip); g.fillRect (0, 0, getWidth(), kRuler);
        g.setColour (look::ink); g.fillRect (0, kRuler - 2, getWidth(), 2);
        if (song.length == 0) return;
        const double perPx = view.perPixel / song.rate;           // seconds
        static const double steps[] = { 0.0001, 0.0005, 0.001, 0.005, 0.01, 0.05, 0.1, 0.5, 1, 5, 10, 30, 60, 300, 600, 1800, 3600 };
        double big = 3600; for (double s : steps) if (s / perPx >= 90.0) { big = s; break; }
        const int parts = juce::approximatelyEqual (big, 30.0) || juce::approximatelyEqual (big, 60.0) || juce::approximatelyEqual (big, 1800.0) ? 6 : 5;
        const double small = big / parts;
        const int decimals = big >= 1 ? 0 : big >= 0.1 ? 1 : big >= 0.01 ? 2 : big >= 0.001 ? 3 : 4;
        g.setFont (look::text (14.0f));
        for (auto i = (juce::int64) std::floor (view.from / song.rate / small); (double) i * small * song.rate <= view.to(); ++i)
        {
            const float x = view.x ((double) i * small * song.rate); const bool main = i % parts == 0;
            g.fillRect (x - 0.6f, (float) kRuler - (main ? 13.0f : 7.0f), 1.2f, main ? 12.0f : 6.0f);
            if (main && x < (float) getWidth() - 46.0f) g.drawText (look::clock ((double) i * small, decimals), juce::Rectangle<float> (x + 5.0f, (float) kRuler - 22.0f, 90.0f, 18.0f), juce::Justification::centredLeft);
        }
        for (const auto& t : tags (song))
        {
            g.setColour (look::ink); g.fillRect (t.box); g.fillRect (t.box.getX(), t.box.getY(), 1.6f, (float) kRuler - t.box.getY());
            g.setColour (look::paper); g.setFont (look::title (15.5f)); if (t.box.getWidth() > 18) g.drawText (song.markers[(size_t) t.marker].name, t.box.reduced (7.0f, 0.0f), juce::Justification::centredLeft, true);
        }
    }

    void paintWave (juce::Graphics& g, const Song& song, int c, float mid, float half)
    {
        g.setColour (look::ink);
        if (song.length == 0) return;
        const float endX = juce::jmin ((float) getWidth(), view.x ((double) song.length));
        if (view.perPixel >= 2.0)                                 // engraved: a fine line every other pixel
        {
            for (float x = 0; x < endX; x += 2.0f)
            {
                const auto a = (juce::int64) view.sample (x);
                const auto p = song.range (c, a, juce::jmax ((juce::int64) 1, (juce::int64) view.sample (x + 2.0f) - a));
                const float t = juce::jlimit (-1.0f, 1.0f, p.hi) * half, b = juce::jlimit (-1.0f, 1.0f, p.lo) * half;
                g.fillRect (x, mid - t - 0.4f, 1.15f, t - b + 0.8f);
            }
            g.fillRect (0.0f, mid - 0.5f, endX, 1.0f);
        }
        else                                                      // the wave itself, and every sample a dot when there is room
        {
            g.setColour (look::ink.withAlpha (0.35f)); g.fillRect (0.0f, mid - 0.5f, endX, 1.0f); g.setColour (look::ink);
            const auto a = juce::jmax ((juce::int64) 0, (juce::int64) view.from - 2), b = juce::jmin (song.length, (juce::int64) view.to() + 3);
            const auto s = song.read (a, b);
            juce::Path p;
            for (int i = 0; i < s.getNumSamples(); ++i)
            {
                const float x = view.x ((double) (a + i)), y = mid - juce::jlimit (-1.0f, 1.0f, s.getSample (c, i)) * half;
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                if (view.perPixel < 0.16) g.fillEllipse (x - 2.4f, y - 2.4f, 4.8f, 4.8f);
            }
            g.strokePath (p, juce::PathStrokeType (1.5f));
        }
    }
};

// the playhead and the edit cursor, on top, so the waveform is only drawn again when it changes
class Playhead : public juce::Component
{
public:
    Playhead (Document& d, View& v) : doc (d), view (v) { setInterceptsMouseClicks (false, false); }
    void set (juce::int64 at, bool isPlaying)
    {
        const float x = view.x ((double) at), c = view.x ((double) doc.cursor);
        if (juce::approximatelyEqual (x, headX) && juce::approximatelyEqual (c, cursorX) && isPlaying == playing) return;
        for (float q : { headX, x, cursorX, c }) repaint ((int) q - 11, 0, 22, getHeight());
        headX = x; cursorX = c; playing = isPlaying;
    }
    void paint (juce::Graphics& g) override
    {
        if (doc.isEmpty()) return;
        const float top = (float) WaveView::kRuler, h = (float) getHeight();
        if (doc.selection.empty()) { g.setColour (look::ink); g.fillRect (cursorX - 0.75f, top, 1.5f, h - top); }
        g.setColour (look::hot); g.fillRect (headX - 1.2f, top - 14.0f, 2.4f, h - top + 14.0f);
        juce::Path p; p.addTriangle (headX - 8.0f, top - 19.0f, headX + 8.0f, top - 19.0f, headX, top - 5.0f); g.fillPath (p);
    }
private:
    Document& doc; View& view; float headX = -100, cursorX = -100; bool playing = false;
};
}
