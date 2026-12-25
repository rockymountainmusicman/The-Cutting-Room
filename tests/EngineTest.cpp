// Editing, measuring, opening and saving, without the window.
#include "engine/AudioFiles.h"
#include <cstdio>

using namespace cuttingroom;

static int failed = 0;
#define CHECK(x) do { if (! (x)) { ++failed; std::printf ("FAILED line %d: %s\n", __LINE__, #x); } } while (false)
static bool near (double a, double b, double by) { return std::abs (a - b) <= by; }

static juce::AudioBuffer<float> sine (double rate, double seconds, double hz, double dBFS, double right = 1.0)
{
    juce::AudioBuffer<float> b (2, (int) (rate * seconds));
    for (int i = 0; i < b.getNumSamples(); ++i)
    {
        const float v = (float) (std::pow (10.0, dBFS / 20.0) * std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));
        b.setSample (0, i, v); b.setSample (1, i, (float) right * v);
    }
    return b;
}
static juce::AudioBuffer<float> counting (int n)                 // every sample says where it came from
{
    juce::AudioBuffer<float> b (2, n);
    for (int i = 0; i < n; ++i) { b.setSample (0, i, (float) i / 1048576.0f); b.setSample (1, i, (float) -i / 1048576.0f); }
    return b;
}
static double at (const Document& d, juce::int64 i) { return d.get()->read (i, i + 1).getSample (0, 0) * 1048576.0; }
static bool same (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    if (a.getNumSamples() != b.getNumSamples()) return false;
    for (int c = 0; c < 2; ++c) for (int i = 0; i < a.getNumSamples(); ++i) if (! juce::exactlyEqual (a.getSample (c, i), b.getSample (c, i))) return false;
    return true;
}
static float biggestStep (const juce::AudioBuffer<float>& b)
{
    float m = 0;
    for (int i = 1; i < b.getNumSamples(); ++i) m = juce::jmax (m, std::abs (b.getSample (0, i) - b.getSample (0, i - 1)));
    return m;
}

static void loudnessTests()
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto m = loudness::measure (sine (sr, 10, 997, -23), sr);
        CHECK (near (m.lufs, -23.0, 0.1)); CHECK (near (m.truePeakDb, -23.0, 0.1)); CHECK (near (m.range, 0.0, 0.1)); CHECK (near (m.correlation, 1.0, 1e-6));
    }
    CHECK (near (loudness::measure (sine (48000, 2, 500, -10, -1.0), 48000).correlation, -1.0, 1e-6));
    {   // a tone at a quarter of the rate, 45 degrees off: its samples stop at -3 dB, the wave does not
        juce::AudioBuffer<float> b (2, 48000);
        for (int i = 0; i < b.getNumSamples(); ++i) for (int c = 0; c < 2; ++c) b.setSample (c, i, (float) std::sin (juce::MathConstants<double>::halfPi * i + juce::MathConstants<double>::pi / 4));
        CHECK (near (b.getMagnitude (0, 48000), 0.7071, 0.001)); CHECK (near (loudness::measure (b, 48000).truePeakDb, 0.0, 0.25));
    }
    {   // Tech 3342, test 1: 20 s at -20 dB, then 20 s at -30 dB: 10 LU
        auto a = sine (48000, 20, 1000, -20); const auto q = sine (48000, 20, 1000, -30);
        juce::AudioBuffer<float> b (2, a.getNumSamples() * 2);
        for (int c = 0; c < 2; ++c) { b.copyFrom (c, 0, a, c, 0, a.getNumSamples()); b.copyFrom (c, a.getNumSamples(), q, c, 0, a.getNumSamples()); }
        CHECK (near (loudness::measure (b, 48000).range, 10.0, 1.0));
    }
    juce::AudioBuffer<float> none (2, 48000); none.clear();
    CHECK (loudness::measure (none, 48000).lufs < -100);
}

static void editTests()
{
    const int n = 100000, f = (int) (48000 * 0.005) / 2;
    Document d; d.open (counting (n), 48000, { { 1000, "A" }, { 25000, "B" }, { 60000, "C" } });
    const auto whole = d.get()->read (0, n);
    CHECK (! d.isDirty() && ! d.canUndo());

    d.select ({ 20000, 30000 }); d.cut (d.selection);
    CHECK (d.length() == n - 10000); CHECK (near (at (d, 20000 - f - 1), 20000 - f - 1, 0.1)); CHECK (near (at (d, 20000 + f), 30000 + f, 0.1));
    CHECK (d.get()->markers.size() == 2 && d.get()->markers[1].at == 50000);          // B was inside the cut
    CHECK (d.selection.empty() && d.cursor == 20000); CHECK (d.isDirty());
    d.setCursor (70000); d.paste();
    CHECK (d.length() == n); CHECK (near (at (d, 75000), 25000, 0.1)); CHECK (near (at (d, 80000), 80000, 0.1)); CHECK (near (at (d, 69999), 79999, 0.1));
    CHECK (d.selection == (Span { 70000, 80000 }));
    d.undo(); d.undo();
    CHECK (same (d.get()->read (0, n), whole)); CHECK (! d.isDirty()); CHECK (d.selection == (Span { 20000, 30000 })); CHECK (d.get()->markers.size() == 3);
    d.redo(); CHECK (d.length() == n - 10000); d.undo();

    d.trim ({ 20000, 70000 });
    CHECK (d.length() == 50000 && near (at (d, 0), 20000, 0.1) && d.get()->markers.size() == 2 && d.get()->markers[0].at == 5000); d.undo();

    d.silence ({ 20000, 30000 });
    CHECK (d.length() == n && near (at (d, 25000), 0, 1e-6) && near (at (d, 19999), 19999, 0.1) && near (at (d, 30000), 30000, 0.1)); CHECK (d.get()->markers.size() == 3); d.undo();
    d.reverse ({ 20000, 30000 }); CHECK (near (at (d, 25000), 24999, 0.1)); d.undo();
    d.gain ({ 0, n }, -6.0206f); CHECK (near (at (d, 50000), 25000, 1.0)); d.undo();

    d.fade ({ 0, 10000 }, true, Curve::straight); CHECK (near (at (d, 0), 0, 0.01) && near (at (d, 5000), 2500, 1.0) && near (at (d, 10000), 10000, 0.1)); d.undo();
    d.fade ({ 90000, n }, false, Curve::smooth); CHECK (at (d, n - 1) < 1.0 && near (at (d, 90001), 90001, 1.0)); d.undo();
    CHECK (same (d.get()->read (0, n), whole));

    // the whole song, and the edges of it
    d.cut ({ 0, 500 }); CHECK (d.length() == n - 500 && near (at (d, 0), 500, 0.1)); d.undo();
    d.cut ({ n - 500, n }); CHECK (d.length() == n - 500); d.undo();
    d.cut ({ 0, n }); CHECK (d.isEmpty()); d.paste(); CHECK (d.length() == n && near (at (d, 5000), 5000, 0.1)); d.undo(); d.undo();
    d.cut ({ 500, 510 }); CHECK (d.length() == n - 10); d.undo();
    d.crossfade ({ 1000, 1100 }, 1000); CHECK (d.length() == n - 100); d.undo();

    // reads across pieces, before the start and after the end
    d.cut ({ 20000, 30000 });
    const auto r = d.get()->read (-100, d.length() + 100);
    CHECK (r.getSample (0, 50) == 0.0f && r.getSample (0, r.getNumSamples() - 1) == 0.0f && near (r.getSample (0, 100 + 40000) * 1048576.0, 50000, 0.1));
    for (int t = 0; t < 200; ++t)          // the drawn overview against the sound itself
    {
        const int a = juce::Random::getSystemRandom().nextInt ((int) d.length() - 9000), l = 1 + juce::Random::getSystemRandom().nextInt (8999);
        const auto p = d.get()->range (0, a, l); const auto q = d.get()->read (a, a + l).findMinMax (0, 0, l);
        CHECK (juce::exactlyEqual (p.lo, q.getStart()) && juce::exactlyEqual (p.hi, q.getEnd()));
    }

    // no edit may click: a loud low tone cut at the worst place
    Document s; s.open (sine (48000, 4, 100, -3), 48000, {});
    const float normal = biggestStep (s.get()->read (0, s.length()));
    s.cut ({ 48120, 96240 + 120 }); CHECK (biggestStep (s.get()->read (0, s.length())) < normal * 2.0f);
    s.silence ({ 30120, 40120 }); CHECK (biggestStep (s.get()->read (0, s.length())) < normal * 2.0f);
    s.copy ({ 10120, 20000 }); s.setCursor (60120); s.paste(); CHECK (biggestStep (s.get()->read (0, s.length())) < normal * 2.5f);

    // crossfading a sound into the same sound must not swell
    Document e; e.open (sine (48000, 4, 100, -6), 48000, {});
    e.crossfade ({ 48000, 96000 }, 500);
    CHECK (near (juce::Decibels::gainToDecibels (e.get()->read (0, e.length()).getMagnitude (0, (int) e.length())), -6.0, 0.1));

    // undo lets go of the oldest steps when they hold too much
    Document m; m.open (sine (48000, 2, 100, -6), 48000, {}); m.memoryLimit = 5u * 96000 * 8;
    for (int i = 0; i < 20; ++i) m.gain ({ 0, m.length() }, -0.1f);
    int steps = 0; while (m.canUndo()) { m.undo(); ++steps; }
    CHECK (steps >= 3 && steps <= 6);
}

static void levelTests()
{
    Document d; d.open (sine (44100, 5, 997, -20), 44100, {});
    CHECK (near (d.normalizePeak (d.selectionOrAll(), -1.0), 19.0, 0.1));
    CHECK (near (loudness::measure (d.get()->read (0, d.length()), 44100).truePeakDb, -1.0, 0.05)); d.undo();
    bool held = false;
    CHECK (near (d.normalizeLoudness (d.selectionOrAll(), -14, held), 6.0, 0.15)); CHECK (! held);
    CHECK (near (loudness::measure (d.get()->read (0, d.length()), 44100).lufs, -14.0, 0.05)); d.undo();
    d.normalizeLoudness (d.selectionOrAll(), 0, held); CHECK (held); CHECK (near (loudness::measure (d.get()->read (0, d.length()), 44100).truePeakDb, -1.0, 0.05));

    auto b = sine (44100, 2, 220, -12); b.setSample (0, 30000, 0.9f); b.setSample (1, 60000, -0.8f);
    Document c; c.open (std::move (b), 44100, {});
    CHECK (c.repairClicks (c.selectionOrAll(), 1.0f) == 2); CHECK (c.get()->read (0, c.length()).getMagnitude (0, (int) c.length()) < 0.27f);
    CHECK (c.repairClicks (c.selectionOrAll(), 1.0f) == 0);
}

static void fileTests()
{
    const auto dir = juce::File::createTempFile ("cuttingroom"); dir.createDirectory();
    Document d; d.open (sine (44100, 1, 440, -6, 0.5), 44100, { { 4410, "Verse" }, { 22050, juce::CharPointer_UTF8 ("Refr\xc3\xa4n") } });
    for (auto f : { audiofiles::Format::wav, audiofiles::Format::aiff, audiofiles::Format::flac })
        for (int bits : { 16, 24, 32 })
        {
            const auto file = dir.getChildFile ("t" + juce::String (bits) + audiofiles::extension (f));
            const auto s = audiofiles::save (*d.get(), file, { f, bits }); CHECK (s.error.isEmpty() && s.overs == 0);
            const auto o = audiofiles::open (file);
            CHECK (o.error.isEmpty() && o.rate == 44100.0 && o.channels == 2 && o.audio.getNumSamples() == 44100);
            CHECK (o.bits == (bits == 32 && f != audiofiles::Format::wav ? 24 : bits));
            const auto ref = d.get()->read (0, d.length());
            float worst = 0; for (int c = 0; c < 2; ++c) for (int i = 0; i < 44100; ++i) worst = juce::jmax (worst, std::abs (o.audio.getSample (c, i) - ref.getSample (c, i)));
            CHECK (worst < (bits == 16 ? 7.0e-5f : 3.0e-7f));
            if (f == audiofiles::Format::wav) CHECK (o.markers.size() == 2 && o.markers[0].at == 4410 && o.markers[0].name == "Verse" && o.markers[1].name == juce::String (juce::CharPointer_UTF8 ("Refr\xc3\xa4n")));
        }
    d.gain ({ 0, d.length() }, 12);
    CHECK (audiofiles::save (*d.get(), dir.getChildFile ("hot.wav"), { audiofiles::Format::wav, 24 }).overs > 0);
    CHECK (audiofiles::save (*d.get(), dir.getChildFile ("hot.wav"), { audiofiles::Format::wav, 32 }).overs == 0);
    dir.getChildFile ("junk.wav").replaceWithText ("not a sound");
    CHECK (audiofiles::open (dir.getChildFile ("junk.wav")).error.isNotEmpty()); CHECK (audiofiles::open (dir.getChildFile ("gone.wav")).error.isNotEmpty());
    CHECK (audiofiles::save (*d.get(), dir.getChildFile ("no/such/folder/a.wav"), {}).error.isNotEmpty());
    dir.deleteRecursively();
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    loudnessTests(); editTests(); levelTests(); fileTests();
    std::printf (failed == 0 ? "All engine tests passed\n" : "%d checks failed\n", failed);
    return failed == 0 ? 0 : 1;
}
