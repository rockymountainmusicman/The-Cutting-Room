#pragma once
// "The Cutting Room --self-test": the player, The Workshop's chain, and a measured correction through the real effects, with no
// window and no sound device. The builds run it.
#include "engine/Chain.h"
#include "correction/Correction.h"
#include <cstdio>

namespace cuttingroom
{

namespace selftest
{
    inline int failed = 0;
    inline void check (bool ok, const juce::String& what) { if (! ok) ++failed; std::printf ("%s  %s\n", ok ? "ok    " : "FAILED", what.toRawUTF8()); std::fflush (stdout); }
    inline bool near (double a, double b, double by) { return std::abs (a - b) <= by; }

    // something like a mix: a bass line, chords, a beat and air, a little different left and right
    inline juce::AudioBuffer<float> music (double sr, double seconds, double ringHz = 0)
    {
        const int n = (int) (sr * seconds);
        juce::AudioBuffer<float> b (2, n);
        juce::Random r (7);
        double low[2] {}, ring = 0;
        const double roots[] = { 55, 65.4, 49, 73.4 };
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr, beat = std::fmod (t * 2.0, 1.0), root = roots[(int) (t / 2.0) % 4], two = juce::MathConstants<double>::twoPi;
            double m = 0.16 * std::sin (two * root * t) * (0.6 + 0.4 * std::exp (-3 * beat));
            for (int k = 2; k < 14; ++k) m += 0.09 / k * std::sin (two * root * k * 1.003 * t + k);
            m += 0.22 * std::exp (-22 * beat) * std::sin (two * (50 + 60 * std::exp (-40 * beat)) * beat / 2);
            if (ringHz > 0) ring = 0.05 * std::sin (two * ringHz * t);
            for (int c = 0; c < 2; ++c)
            {
                const double white = r.nextDouble() * 2 - 1; low[c] += 0.25 * (white - low[c]);
                b.setSample (c, i, (float) (0.8 * (m + ring) + 0.02 * low[c] * (1 + 3 * std::exp (-15 * beat)) + 0.006 * white));
            }
        }
        return b;
    }
    inline std::vector<float> playAll (Player& p, double rate, int n, int block)
    {
        std::vector<float> v; juce::AudioBuffer<float> b (2, block);
        while ((int) v.size() < n) { p.process (b.getArrayOfWritePointers(), block); v.insert (v.end(), b.getReadPointer (0), b.getReadPointer (0) + block); }
        juce::ignoreUnused (rate); v.resize ((size_t) n); return v;
    }
    inline double rms (const std::vector<float>& v, int a, int b) { double s = 0; for (int i = a; i < b; ++i) s += (double) v[(size_t) i] * v[(size_t) i]; return 10 * std::log10 (s / (b - a) + 1e-15); }
    inline SongPtr songOf (juce::AudioBuffer<float>&& b, double sr) { Document d; d.open (std::move (b), sr, {}); return d.get(); }

    inline int run()
    {
        const double sr = 48000;
        // ---- the player
        {
            auto song = songOf (music (sr, 4), sr);
            Player p; p.setSong (song); p.prepareFor (sr); p.play (0);
            const auto v = playAll (p, sr, 48000, 480);
            float worst = 0; const auto ref = song->read (0, 48000);
            for (int i = 1000; i < 48000; ++i) worst = juce::jmax (worst, std::abs (v[(size_t) i] - ref.getSample (0, i)));
            check (worst <= 0.0f, "plays the song bit for bit at the device's own rate");
            check (near ((double) p.getPosition(), 48000, 1), "the playhead is where the sound is");

            p.setLoop (true, { 10000, 20000 }); p.play (10000);
            const auto l = playAll (p, sr, 30000, 333); worst = 0;
            for (int i = 1000; i < 9000; ++i) worst = juce::jmax (worst, std::abs (l[(size_t) (i + 10000)] - l[(size_t) (i + 20000)]));
            check (worst <= 0.0f && p.getPosition() >= 10000 && p.getPosition() < 20000, "loops the selection exactly");
            p.setLoop (false, {}); p.play (song->length - 4800); playAll (p, sr, 9600, 480);
            check (! p.isPlaying(), "stops at the end");
        }
        for (double out : { 44100.0, 96000.0 })
        {
            juce::AudioBuffer<float> t (2, 96000);
            for (int i = 0; i < 96000; ++i) for (int c = 0; c < 2; ++c) t.setSample (c, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 1000 * i / sr)));
            Player p; p.setSong (songOf (std::move (t), sr)); p.prepareFor (out); p.play (0);
            const auto v = playAll (p, out, (int) out, 441);
            // what is left after taking a 1 kHz sine out
            double s = 0, k = 0, e = 0; const int a = (int) out / 4, z = (int) out / 4 * 3;
            for (int i = a; i < z; ++i) { const double w = juce::MathConstants<double>::twoPi * 1000 * i / out; s += v[(size_t) i] * std::sin (w); k += v[(size_t) i] * std::cos (w); }
            s *= 2.0 / (z - a); k *= 2.0 / (z - a);
            for (int i = a; i < z; ++i) { const double w = juce::MathConstants<double>::twoPi * 1000 * i / out; const double d = v[(size_t) i] - s * std::sin (w) - k * std::cos (w); e += d * d; }
            const double noise = 10 * std::log10 (e / (z - a) / 0.125);
            check (near (std::sqrt (s * s + k * k), 0.5, 0.005) && noise < -60, "plays at " + juce::String (out, 0) + " Hz in tune and clean (level " + juce::String (std::sqrt (s * s + k * k) / 0.5, 4) + ", noise " + juce::String (noise, 0) + " dB)");
            check (near ((double) p.getPosition(), sr, 1200), "and keeps time");
        }

        // ---- the tape in the hand
        {
            const double two = juce::MathConstants<double>::twoPi, dev = 44100;
            juce::AudioBuffer<float> t (2, 480000);
            for (int i = 0; i < t.getNumSamples(); ++i) for (int c = 0; c < 2; ++c) t.setSample (c, i, (float) (0.5 * std::sin (two * 500 * i / sr)));
            Player p; p.setSong (songOf (std::move (t), sr)); p.prepareFor (dev);
            std::vector<float> v; juce::AudioBuffer<float> b (2, 128); double at = 240000, due = 0; juce::Random r (3);
            // a mouse: a new position every 8 to 25 ms while the hand moves at this many times the song's speed
            auto pull = [&] (double speed, double seconds)
            {
                const size_t from = v.size(); double since = 0;
                for (int n = (int) (seconds * dev / 128); --n >= 0;)
                {
                    since += 128 / dev; due -= 128 / dev;
                    if (due <= 0) { at += speed * since * sr; since = 0; p.pullTo (at); due = 0.008 + 0.017 * r.nextDouble(); }
                    p.process (b.getArrayOfWritePointers(), 128); v.insert (v.end(), b.getReadPointer (0), b.getReadPointer (0) + 128);
                }
                return std::vector<float> (v.begin() + (std::ptrdiff_t) from, v.end());
            };
            auto pitch = [&] (const std::vector<float>& s) { int up = 0; const size_t a = s.size() / 3; for (size_t i = a; i < s.size(); ++i) up += s[i - 1] <= 0 && s[i] > 0; return up * dev / (double) (s.size() - a); };
            p.grab (at);
            const auto rest = pull (0, 0.3), ahead = pull (1, 1.5), back = pull (-1, 1.5), slow = pull (0.4, 1.5), quick = pull (3, 1);
            auto still = pull (0, 1);
            check (rms (rest, 0, (int) rest.size()) < -100, "the tape makes no sound at rest");
            check (near (pitch (ahead), 500, 12) && near (pitch (back), 500, 12) && near (pitch (slow), 200, 8) && near (pitch (quick), 1500, 40),
                   "pulled by hand, the pitch follows the speed (" + juce::String (pitch (ahead), 0) + ", back " + juce::String (pitch (back), 0) + ", slow " + juce::String (pitch (slow), 0) + ", quick " + juce::String (pitch (quick), 0) + " Hz)");
            check (rms (still, 22050, 40000) < -80 && near ((double) p.getPosition(), at, 2), "and it stops where the hand stops");
            pull (1, 0.5); p.letGo ((juce::int64) at); pull (0, 0.3);
            float jump = 0; for (size_t i = 2; i < v.size(); ++i) jump = juce::jmax (jump, std::abs (v[i] - 2 * v[i - 1] + v[i - 2]));
            check (jump < 0.06f, "without clicks (" + juce::String (jump, 3) + ")");         // a 1.5 kHz sine alone makes 0.023

            auto song = songOf (music (sr, 4), sr);
            Player q; q.setSong (song); q.prepareFor (sr); q.play (48000); playAll (q, sr, 9600, 480);
            q.grab ((double) q.getPosition()); playAll (q, sr, 4800, 480);
            check (q.isPlaying() && rms (playAll (q, sr, 4800, 480), 0, 4800) < -100, "a hand on the reel holds a playing song");
            q.letGo (96000); const auto on = playAll (q, sr, 9600, 480);
            check (rms (on, 4800, 9600) > -40 && near ((double) q.getPosition(), 96000 + 9600, 1000), "and it plays on from there when let go");
        }

        // ---- the chain
        Chain chain; chain.prepare (sr);
        auto song = songOf (music (sr, 8), sr);
        std::atomic<float> progress { 0 }; std::atomic<bool> stop { false };
        juce::AudioBuffer<float> out;
        check (chain.isEmpty(), "the chain starts empty");
        chain.render (*song, { 48000, 96000 }, out, progress, stop);
        {
            float worst = 0; const auto ref = song->read (48000, 96000);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 48000; ++i) worst = juce::jmax (worst, std::abs (out.getSample (c, i) - ref.getSample (c, i)));
            check (worst < 1.0e-6f, "an empty chain changes nothing");
        }
        auto& w = chain.processor();
        EffectType steward {}, eq {};
        const bool known = effectFromId ("steward", steward) && effectFromId ("ufeq", eq);
        check (known && w.addEffect (0, steward) == 0 && w.addEffect (0, eq) == 1 && ! chain.isEmpty(), "effects load");
        {   // The Steward without automatic level: a limiter with look-ahead, so the timing must be put right
            if (auto* s = chain.processor().getSlotProcessor (0, 0))
                for (auto* q : s->getParameters())
                    if (auto* id = dynamic_cast<juce::AudioProcessorParameterWithID*> (q); id != nullptr && id->paramID == "auto") q->setValueNotifyingHost (0.0f);
            chain.prepare (sr);
            chain.render (*song, { 96000, 192000 }, out, progress, stop);
            const auto ref = song->read (96000, 192000);
            double best = 0; int at = 99;
            for (int lag = -20; lag <= 20; ++lag)
            {
                double x = 0, y = 0, z = 0;
                for (int i = 5000; i < 90000; ++i) { const double a = ref.getSample (0, i), b = out.getSample (0, i + lag); x += a * b; y += a * a; z += b * b; }
                if (const double c = x / std::sqrt (y * z + 1e-12); c > best) { best = c; at = lag; }
            }
            check (at == 0 && best > 0.98, "the chain's delay is taken out (" + juce::String (w.getLatencySamples()) + " samples, off by " + juce::String (at) + ")");
        }
        {   // Before and After at the same loudness: push the level up 6 dB in the chain
            if (auto* s = w.getSlotProcessor (0, 1))
                for (auto* q : s->getParameters())
                    if (auto* id = dynamic_cast<juce::RangedAudioParameter*> (q); id != nullptr && id->paramID == "output") q->setValueNotifyingHost (id->convertTo0to1 (6.0f));
            w.moveSlot (0, 0, 1);                                   // the limiter first, so the boost is not held down
            chain.prepare (sr);
            Player p; p.setSong (song); p.prepareFor (sr); p.setChain (&w); p.play (0);
            const auto before = playAll (p, sr, 48000 * 4, 512);
            p.hearAfter = true; p.play (0); const auto matched = playAll (p, sr, 48000 * 4, 512);
            p.matchLoudness = false; p.play (0); const auto raw = playAll (p, sr, 48000 * 4, 512);
            const double b = rms (before, 48000, 192000), m = rms (matched, 48000, 192000), r = rms (raw, 48000, 192000);
            check (near (m, b, 0.7), "After is as loud as Before when matched (" + juce::String (m - b, 2) + " dB)"); check (r - b > 4.0, "and louder when not (" + juce::String (r - b, 2) + " dB)");
            p.setChain (nullptr);
        }
        chain.clear(); check (chain.isEmpty(), "the chain can be emptied");

        // ---- a measured correction
        {
            auto bad = songOf (music (sr, 12, 2100), sr);
            auto rep = correction::measure (bad->read (0, bad->length), sr, 1, false);
            int treated = 0, ringing = -1;
            for (size_t i = 0; i < rep.findings.size(); ++i)
            {
                std::printf ("          %s: %s [%s]\n", rep.findings[i].title.toRawUTF8(), rep.findings[i].action.toRawUTF8(), rep.findings[i].effect.toRawUTF8());
                if (rep.findings[i].on) ++treated;
                if (rep.findings[i].title.contains ("2.1 kHz")) ringing = (int) i;
            }
            check (ringing >= 0 && treated > 0, "a ringing tone is found");
            auto tone = [&] (const juce::AudioBuffer<float>& b)
            {
                double s = 0, c = 0; for (int i = 0; i < b.getNumSamples(); ++i) { const double k = juce::MathConstants<double>::twoPi * 2100 * i / sr; s += b.getSample (0, i) * std::sin (k); c += b.getSample (0, i) * std::cos (k); }
                return 10 * std::log10 ((s * s + c * c) / b.getNumSamples() / b.getNumSamples() + 1e-15);
            };
            const auto rig = correction::rig (rep);
            chain.load (rig); check (! chain.isEmpty(), "its chain loads in The Workshop: " + chain.effects().joinIntoString (", "));
            chain.prepare (sr); chain.render (*bad, { 0, bad->length }, out, progress, stop);
            const double with = tone (out);                         // the chain changes the level too, so compare with and without that one finding
            if (ringing >= 0)
            {
                rep.findings[(size_t) ringing].on = false;
                const auto less = correction::rig (rep);
                if (less.isEmpty()) chain.clear(); else chain.load (less);
                chain.prepare (sr); chain.render (*bad, { 0, bad->length }, out, progress, stop);
                const double without = tone (out);
                check (without - with > 6.0, "The Workshop's own effects turn the ring down, and its switch leaves it alone (" + juce::String (with - without, 1) + " dB)");
                for (auto& f : rep.findings) f.on = false;
                check (correction::rig (rep).isEmpty(), "with everything off there is no chain");
            }
        }
        std::printf (failed == 0 ? "All checks passed\n" : "%d checks failed\n", failed);
        return failed == 0 ? 0 : 1;
    }
}
}
