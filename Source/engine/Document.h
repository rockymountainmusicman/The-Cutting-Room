#pragma once
// The song being edited.
//
// The song is a list of pieces, and each piece points into a take: audio that is never changed once it exists. An edit makes a new
// list (and, when it changes the sound, one new take for the changed part), so undo only has to go back to an older list, the
// original recording is always still there, and the audio thread can keep reading the list it has.
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <unordered_set>
#include <vector>
#include "ClickRepair.h"
#include "Loudness.h"

namespace cuttingroom
{

struct Take
{
    explicit Take (juce::AudioBuffer<float>&& b) : audio (std::move (b)) { buildPeaks(); }

    const juce::AudioBuffer<float> audio;                       // always two channels
    static constexpr int kSmall = 64, kBig = 2048;              // samples per entry of the two overviews
    struct Peak { float lo = 0.0f, hi = 0.0f; void add (float v) { lo = std::min (lo, v); hi = std::max (hi, v); } void add (Peak p) { lo = std::min (lo, p.lo); hi = std::max (hi, p.hi); } };

    // lowest and highest value in [from, from + len)
    Peak range (int ch, juce::int64 from, juce::int64 len) const
    {
        Peak p { 1.0e9f, -1.0e9f };
        juce::int64 i = juce::jmax ((juce::int64) 0, from);
        const juce::int64 end = juce::jmin ((juce::int64) audio.getNumSamples(), from + len);
        const float* x = audio.getReadPointer (ch);
        while (i < end)
        {
            if (i % kBig == 0 && i + kBig <= end)          { p.add (big[ch][(size_t) (i / kBig)]); i += kBig; }
            else if (i % kSmall == 0 && i + kSmall <= end) { p.add (small[ch][(size_t) (i / kSmall)]); i += kSmall; }
            else p.add (x[i++]);
        }
        return p.lo > p.hi ? Peak {} : p;
    }

private:
    std::vector<Peak> small[2], big[2];
    void buildPeaks()
    {
        const int n = audio.getNumSamples();
        for (int c = 0; c < 2; ++c)
        {
            const float* x = audio.getReadPointer (c);
            small[c].resize ((size_t) (n / kSmall + 1)); big[c].resize ((size_t) (n / kBig + 1));
            for (int i = 0; i < n; i += kSmall)
            {
                const auto r = juce::FloatVectorOperations::findMinAndMax (x + i, juce::jmin (kSmall, n - i));
                small[c][(size_t) (i / kSmall)] = { r.getStart(), r.getEnd() };
            }
            for (int i = 0; i < n; i += kBig)
            {
                const auto r = juce::FloatVectorOperations::findMinAndMax (x + i, juce::jmin (kBig, n - i));
                big[c][(size_t) (i / kBig)] = { r.getStart(), r.getEnd() };
            }
        }
    }
};

struct Piece { std::shared_ptr<const Take> take; juce::int64 from = 0, length = 0; };
struct Marker { juce::int64 at = 0; juce::String name; };

// one state of the song; never changed once made
struct Song
{
    double rate = 44100.0;
    std::vector<Piece> pieces;
    std::vector<juce::int64> starts;       // where each piece begins
    std::vector<Marker> markers;           // in order of time
    juce::int64 length = 0;

    void finish()
    {
        starts.clear(); length = 0;
        for (const auto& p : pieces) { starts.push_back (length); length += p.length; }
        for (auto& m : markers) m.at = juce::jlimit ((juce::int64) 0, length, m.at);
        std::stable_sort (markers.begin(), markers.end(), [] (const Marker& a, const Marker& b) { return a.at < b.at; });
    }
    size_t pieceAt (juce::int64 pos) const { return (size_t) juce::jmax ((std::ptrdiff_t) 0, std::upper_bound (starts.begin(), starts.end(), pos) - starts.begin() - 1); }

    // copies [pos, pos + n) to two channels; silence before the start and after the end. Safe on the audio thread.
    void read (juce::int64 pos, int n, float* const* out) const
    {
        for (int done = 0; done < n;)
        {
            const juce::int64 at = pos + done;
            int m = n - done;
            if (at < 0 || at >= length || pieces.empty())
            {
                if (at < 0) m = (int) juce::jmin ((juce::int64) m, -at);
                for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clear (out[c] + done, m);
            }
            else
            {
                const auto i = pieceAt (at);
                const auto& p = pieces[i];
                const juce::int64 in = at - starts[i];
                m = (int) juce::jmin ((juce::int64) m, p.length - in);
                for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::copy (out[c] + done, p.take->audio.getReadPointer (c, (int) (p.from + in)), m);
            }
            done += m;
        }
    }
    juce::AudioBuffer<float> read (juce::int64 a, juce::int64 b) const
    {
        juce::AudioBuffer<float> out (2, (int) juce::jmax ((juce::int64) 0, b - a));
        if (out.getNumSamples() > 0) read (a, out.getNumSamples(), out.getArrayOfWritePointers());
        return out;
    }
    Take::Peak range (int ch, juce::int64 from, juce::int64 len) const
    {
        Take::Peak p;
        bool any = false;
        const juce::int64 end = juce::jmin (length, from + len);
        for (juce::int64 at = juce::jmax ((juce::int64) 0, from); at < end;)
        {
            const auto i = pieceAt (at);
            const juce::int64 in = at - starts[i], m = juce::jmin (end - at, pieces[i].length - in);
            const auto q = pieces[i].take->range (ch, pieces[i].from + in, m);
            if (any) p.add (q); else { p = q; any = true; }
            at += m;
        }
        return p;
    }
    std::vector<Piece> cutOut (juce::int64 a, juce::int64 b) const          // the pieces that make up [a, b)
    {
        std::vector<Piece> v;
        for (size_t i = 0; i < pieces.size(); ++i)
        {
            const juce::int64 s = juce::jmax (a, starts[i]), e = juce::jmin (b, starts[i] + pieces[i].length);
            if (e > s) v.push_back ({ pieces[i].take, pieces[i].from + s - starts[i], e - s });
        }
        return v;
    }
};
using SongPtr = std::shared_ptr<const Song>;

struct Span
{
    juce::int64 a = 0, b = 0;
    juce::int64 length() const { return b - a; }
    bool empty() const { return b <= a; }
    bool operator== (const Span& o) const { return a == o.a && b == o.b; }
    bool operator!= (const Span& o) const { return ! (*this == o); }
};

enum class Curve { smooth = 0, straight, slowStart, fastStart };
inline float curveAt (Curve c, float t)             // 0 .. 1 -> 0 .. 1
{
    switch (c)
    {
        case Curve::straight:  return t;
        case Curve::slowStart: return t * t;
        case Curve::fastStart: return std::sqrt (t);
        case Curve::smooth:    break;
    }
    return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * t);
}

class Document : public juce::ChangeBroadcaster
{
public:
    Document() { auto s = std::make_shared<Song>(); s->finish(); song = s; saved = s; }

    SongPtr get() const { return song; }
    double rate() const { return song->rate; }
    juce::int64 length() const { return song->length; }
    bool isEmpty() const { return song->length == 0; }

    void open (juce::AudioBuffer<float>&& audio, double sampleRate, std::vector<Marker> markers)
    {
        auto s = std::make_shared<Song>();
        s->rate = sampleRate;
        const juce::int64 n = audio.getNumSamples();
        if (n > 0) s->pieces.push_back ({ std::make_shared<const Take> (std::move (audio)), 0, n });
        s->markers = std::move (markers);
        s->finish();
        past.clear(); future.clear();
        song = s; saved = s; selection = {}; cursor = 0; lastEdit = {};
        ++generation;
        sendSynchronousChangeMessage();
    }

    // ---- selection and cursor (part of what undo brings back)
    Span selection;
    juce::int64 cursor = 0;
    void select (Span s)
    {
        s.a = juce::jlimit ((juce::int64) 0, length(), s.a); s.b = juce::jlimit ((juce::int64) 0, length(), s.b);
        if (s.b < s.a) std::swap (s.a, s.b);
        selection = s; cursor = s.a;
        sendSynchronousChangeMessage();
    }
    void setCursor (juce::int64 at) { select ({ at, at }); }
    Span selectionOrAll() const { return selection.empty() ? Span { 0, length() } : selection; }

    // ---- undo
    bool canUndo() const { return ! past.empty(); }
    bool canRedo() const { return ! future.empty(); }
    juce::String undoName() const { return past.empty() ? juce::String() : past.back().name; }
    juce::String redoName() const { return future.empty() ? juce::String() : future.back().name; }
    void undo() { step (past, future); }
    void redo() { step (future, past); }
    bool isDirty() const { return song != saved; }
    void markSaved() { saved = song; sendSynchronousChangeMessage(); }
    int  getGeneration() const { return generation; }       // changes whenever the sound does
    juce::String lastEdit;                                   // for the status line

    // ---- cutting
    void cut (Span s) { if (valid (s)) { clipboard = song->cutOut (s.a, s.b); clipboardRate = song->rate; removeAndJoin (s, joinLength(), "Cut"); } }
    void copy (Span s) { if (valid (s)) { clipboard = song->cutOut (s.a, s.b); clipboardRate = song->rate; sendSynchronousChangeMessage(); } }
    void remove (Span s) { if (valid (s)) removeAndJoin (s, joinLength(), "Delete"); }
    // takes the selection out and blends the two sides over 'ms'
    void crossfade (Span s, double ms) { if (valid (s)) removeAndJoin (s, (int) std::lround (ms * 0.001 * song->rate), "Crossfade"); }
    bool canPaste() const { return ! clipboard.empty() && juce::approximatelyEqual (clipboardRate, song->rate); }
    void paste()
    {
        if (! canPaste()) return;
        juce::int64 n = 0;
        for (const auto& p : clipboard) n += p.length;
        const Span at = selection.empty() ? Span { cursor, cursor } : selection;
        // a few milliseconds of fade at both ends of what goes in, so neither join clicks
        Song piece; piece.rate = song->rate; piece.pieces = clipboard; piece.finish();
        const int f = (int) juce::jmin ((juce::int64) joinLength(), n / 2);
        std::vector<Piece> in;
        if (f > 0)
        {
            auto head = piece.read (0, f), tail = piece.read (n - f, n), before = song->read (at.a, at.a + f), after = song->read (at.b - f, at.b);
            blend (before, head); blend (tail, after);      // what was there runs on under the new start, and up to the old end
            in.push_back (asPiece (std::move (before)));
            for (auto& p : piece.cutOut (f, n - f)) in.push_back (p);
            in.push_back (asPiece (std::move (tail)));
        }
        else in = clipboard;
        commit (replaced (at, in), "Paste", { at.a, at.a + n });
    }
    void trim (Span s)
    {
        if (! valid (s)) return;
        auto n = std::make_shared<Song> (*song);
        n->pieces = song->cutOut (s.a, s.b);
        n->markers.clear();
        for (auto m : song->markers) if (m.at >= s.a && m.at < s.b) { m.at -= s.a; n->markers.push_back (m); }
        n->finish();
        commit (n, "Trim", { 0, 0 });
    }

    // ---- changing the sound of a part
    // 'work' changes the buffer in place. 'edges': blend into the untouched sound on both sides over a few milliseconds.
    void change (Span s, const juce::String& name, bool edges, const std::function<void (juce::AudioBuffer<float>&)>& work)
    {
        if (! valid (s)) return;
        auto b = song->read (s.a, s.b);
        work (b);
        put (s, std::move (b), name, edges);
    }
    void put (Span s, juce::AudioBuffer<float>&& b, const juce::String& name, bool edges)
    {
        jassert (b.getNumSamples() == (int) s.length());
        if (edges) meetTheSides (s, b);
        commit (replaced (s, { asPiece (std::move (b)) }), name, selection);
    }
    void silence (Span s) { change (s, "Silence", true, [] (auto& b) { b.clear(); }); }
    void reverse (Span s) { change (s, "Reverse", true, [] (auto& b) { b.reverse (0, b.getNumSamples()); }); }
    void gain (Span s, float dB, const juce::String& name = "Gain") { change (s, name, true, [dB] (auto& b) { b.applyGain (juce::Decibels::decibelsToGain (dB, -120.0f)); }); }
    void fade (Span s, bool in, Curve c)
    {
        change (s, in ? "Fade in" : "Fade out", false, [in, c] (juce::AudioBuffer<float>& b)
        {
            const int n = b.getNumSamples();
            for (int ch = 0; ch < 2; ++ch)
            {
                float* x = b.getWritePointer (ch);
                for (int i = 0; i < n; ++i) { const float t = ((float) i + 0.5f) / (float) n; x[i] *= curveAt (c, in ? t : 1.0f - t); }
            }
        });
    }
    // peaks to a true-peak level. Returns the gain in dB.
    float normalizePeak (Span s, double targetDb)
    {
        if (! valid (s)) return 0.0f;
        const auto m = loudness::measure (song->read (s.a, s.b), song->rate);
        if (m.truePeakDb < -100.0) return 0.0f;
        const float g = (float) (targetDb - m.truePeakDb);
        gain (s, g, "Normalize");
        return g;
    }
    // to a loudness, but never past -1 dB true peak. 'held' says the peaks stopped it short.
    float normalizeLoudness (Span s, double targetLufs, bool& held)
    {
        held = false;
        if (! valid (s)) return 0.0f;
        const auto m = loudness::measure (song->read (s.a, s.b), song->rate);
        if (m.lufs < -100.0) return 0.0f;
        double g = targetLufs - m.lufs;
        if (m.truePeakDb + g > -1.0) { g = juce::jmin (g, juce::jmax (-1.0 - m.truePeakDb, juce::jmin (g, 0.0))); held = g < targetLufs - m.lufs - 0.05; }
        gain (s, (float) g, "Normalize");
        return (float) g;
    }
    int repairClicks (Span s, float sensitivity)
    {
        if (! valid (s)) return 0;
        auto b = song->read (s.a, s.b);
        const auto found = clickrepair::find (b, song->rate, sensitivity);
        if (found.empty()) return 0;
        clickrepair::repair (b, found, song->rate);
        put (s, std::move (b), "Repair clicks", false);
        return (int) found.size();
    }

    // ---- markers
    void addMarker (juce::int64 at, const juce::String& name)
    {
        auto n = std::make_shared<Song> (*song);
        n->markers.push_back ({ at, name }); n->finish();
        commit (n, "Add marker", selection, false);
    }
    void setMarkers (std::vector<Marker> m, const juce::String& name)
    {
        auto n = std::make_shared<Song> (*song);
        n->markers = std::move (m); n->finish();
        commit (n, name, selection, false);
    }

    size_t memoryLimit = (size_t) 3 << 30;                   // how much audio undo may hold on to, in bytes

private:
    struct Step { SongPtr song; Span selection; juce::int64 cursor; juce::String name; bool sound; };
    SongPtr song, saved;
    std::vector<Step> past, future;
    std::vector<Piece> clipboard;
    double clipboardRate = 0.0;
    int generation = 0;

    bool valid (Span s) const { return s.a >= 0 && s.b <= length() && ! s.empty(); }
    int joinLength() const { return (int) (song->rate * 0.005); }                   // 5 ms: too short to hear, long enough not to click
    static Piece asPiece (juce::AudioBuffer<float>&& b) { const juce::int64 n = b.getNumSamples(); return { std::make_shared<const Take> (std::move (b)), 0, n }; }

    void step (std::vector<Step>& from, std::vector<Step>& to)
    {
        if (from.empty()) return;
        auto s = from.back(); from.pop_back();
        to.push_back ({ song, selection, cursor, s.name, s.sound });
        song = s.song; selection = s.selection; cursor = s.cursor;
        if (s.sound) ++generation;
        lastEdit = {};
        sendSynchronousChangeMessage();
    }
    void commit (std::shared_ptr<Song> next, const juce::String& name, Span newSelection, bool sound = true)
    {
        past.push_back ({ song, selection, cursor, name, sound });
        future.clear();
        song = next; lastEdit = name;
        selection = { juce::jlimit ((juce::int64) 0, song->length, newSelection.a), juce::jlimit ((juce::int64) 0, song->length, newSelection.b) };
        cursor = juce::jlimit ((juce::int64) 0, song->length, newSelection.empty() ? newSelection.a : selection.a);
        if (sound) ++generation;
        forgetOldest();
        sendSynchronousChangeMessage();
    }
    void forgetOldest()                                      // undo steps go, oldest first, once they hold too much audio
    {
        auto held = [this] (size_t from)
        {
            std::unordered_set<const Take*> seen; size_t bytes = 0;
            for (size_t i = from; i < past.size(); ++i)
                for (const auto& p : past[i].song->pieces)
                    if (seen.insert (p.take.get()).second) bytes += (size_t) p.take->audio.getNumSamples() * 2 * sizeof (float);
            return bytes;
        };
        size_t drop = 0;
        while (drop + 1 < past.size() && held (drop) > memoryLimit) ++drop;
        past.erase (past.begin(), past.begin() + (std::ptrdiff_t) drop);
    }

    // the song with [s.a, s.b) swapped for 'in'. Markers after it move along; markers inside a part that changes length go.
    std::shared_ptr<Song> replaced (Span s, const std::vector<Piece>& in) const
    {
        auto n = std::make_shared<Song>();
        n->rate = song->rate;
        n->pieces = song->cutOut (0, s.a);
        juce::int64 len = 0;
        for (const auto& p : in) if (p.length > 0) { n->pieces.push_back (p); len += p.length; }
        for (auto& p : song->cutOut (s.b, song->length)) n->pieces.push_back (p);
        const juce::int64 moved = len - s.length();
        for (auto m : song->markers)
        {
            if (moved != 0 && m.at > s.a && m.at < s.b) continue;
            if (m.at >= s.b && ! (s.empty() && m.at == s.a && moved == 0)) m.at += moved;
            n->markers.push_back (m);
        }
        n->finish();
        return n;
    }

    // out becomes out fading into in. For music that is alike on both sides a plain power crossfade would swell in the middle, so the
    // two gains are corrected by how alike the sides are.
    static void blend (juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& in)
    {
        const int n = out.getNumSamples();
        double oo = 0, ii = 0, oi = 0;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) { const double a = out.getSample (c, i), b = in.getSample (c, i); oo += a * a; ii += b * b; oi += a * b; }
        const double alike = oo > 1.0e-12 && ii > 1.0e-12 ? juce::jlimit (0.0, 1.0, oi / std::sqrt (oo * ii)) : 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = ((double) i + 0.5) / n, w = juce::MathConstants<double>::halfPi * t;
            const double fix = 1.0 / std::sqrt (1.0 + alike * std::sin (2.0 * w));
            const float gOut = (float) (std::cos (w) * fix), gIn = (float) (std::sin (w) * fix);
            for (int c = 0; c < 2; ++c) out.setSample (c, i, out.getSample (c, i) * gOut + in.getSample (c, i) * gIn);
        }
    }
    void removeAndJoin (Span s, int fade, const juce::String& name)
    {
        // the blend sits half on each side of the join, over sound that is really there: past the cut on the left, before it on the right
        const juce::int64 left = s.a, right = length() - s.b;
        juce::int64 half = juce::jmin ((juce::int64) fade / 2, left, right);
        half = juce::jmin (half, s.length());
        if (half < 1) { commit (replaced (s, {}), name, { s.a, s.a }); return; }
        auto out = song->read (s.a - half, s.a + half), in = song->read (s.b - half, s.b + half);
        blend (out, in);
        const auto join = asPiece (std::move (out));
        auto n = replaced (s, {});                            // markers from the plain cut, sound with the blend
        n->pieces = song->cutOut (0, s.a - half);
        n->pieces.push_back (join);
        for (auto& p : song->cutOut (s.b + half, length())) n->pieces.push_back (p);
        n->finish();
        commit (n, name, { s.a, s.a });
    }
    void meetTheSides (Span s, juce::AudioBuffer<float>& b) const
    {
        const int n = b.getNumSamples(), f = juce::jmin (joinLength(), n / 2);
        if (f < 1) return;
        auto ramp = [&] (juce::int64 at, int off, bool intoNew)
        {
            const auto old = song->read (at, at + f);
            for (int i = 0; i < f; ++i)
            {
                float w = curveAt (Curve::smooth, ((float) i + 0.5f) / (float) f);
                if (! intoNew) w = 1.0f - w;
                for (int c = 0; c < 2; ++c) b.setSample (c, off + i, b.getSample (c, off + i) * w + old.getSample (c, i) * (1.0f - w));
            }
        };
        if (s.a > 0) ramp (s.a, 0, true);
        if (s.b < length()) ramp (s.b - f, n - f, false);
    }
};
}
