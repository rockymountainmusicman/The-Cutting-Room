#pragma once
// Plays the song: at any device sample rate, looped or not, before or after the correction at matched loudness.
//
// "After" is one of two things:
//   a chain is loaded and not applied yet: the song goes through The Workshop's chain while it plays;
//   it has just been applied: the song itself is the "after", and the song from before the change is the "before".
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Document.h"
#include "Scrub.h"

namespace cuttingroom
{

class Player : public juce::AudioIODeviceCallback
{
public:
    // ---- message thread
    void setSong (SongPtr s)
    {
        keep (s);
        const bool newRate = song == nullptr || ! juce::approximatelyEqual (song->rate, s->rate);
        { const juce::SpinLock::ScopedLockType l (songLock); song = s; }
        if (newRate) rateChanged = true;
    }
    // the song before the last applied correction (nullptr = none), and the gain that makes it as loud as the song now
    void setEarlier (SongPtr s, float gain) { keep (s); const juce::SpinLock::ScopedLockType l (songLock); earlier = s; earlierGain = gain; }
    // the chain must be prepared at the song's rate for kBlock samples. nullptr = no chain.
    void setChain (juce::AudioProcessor* p) { const juce::ScopedLock l (chainLock); chain = p; resetMatch(); }
    void restartMatch() { matchReset = true; }          // the chain has new settings: measure its loudness afresh

    void play (juce::int64 start) { position = start; jumped = true; playing = true; }
    void stop() { playing = false; }
    bool isPlaying() const { return playing; }
    void moveTo (juce::int64 where) { position = where; jumped = true; }
    // the tape in the hand: the song sounds as it is pulled to and fro. A song that was playing waits, and goes on when it is let go.
    void grab (double at) { hand = at; grabbed = true; held = true; }
    void pullTo (double at) { hand = at; }
    void letGo (juce::int64 at) { moveTo (at); held = false; }
    juce::int64 getPosition() const { return shown; }   // what is heard now
    // looped: round and round the span. Not looped: a song that plays into the span stops at its end.
    void setLoop (bool on, Span s) { const juce::SpinLock::ScopedLockType l (songLock); looping = on && s.length() > 64; loop = s; }

    std::atomic<bool> hearAfter { false }, matchLoudness { true };
    std::atomic<float> matchDb { 0.0f };                // what matching does to "after" now, for display
    std::atomic<float> peak[2] { 0.0f, 0.0f };          // read with exchange (0)
    std::atomic<float> correlation { 1.0f };

    static constexpr int kBlock = 256;

    // ---- audio device
    void audioDeviceAboutToStart (juce::AudioIODevice* d) override { deviceRate = d->getCurrentSampleRate(); prepare(); }
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int outs, int n, const juce::AudioIODeviceCallbackContext&) override
    {
        if (outs == 1)                                  // one speaker: the middle of both sides
        {
            float* two[2] = { out[0], mono.getWritePointer (0) };
            for (int done = 0; done < n;)
            {
                const int m = juce::jmin (n - done, mono.getNumSamples());
                float* o[2] = { two[0] + done, two[1] };
                process (o, m);
                for (int i = 0; i < m; ++i) o[0][i] = 0.5f * (o[0][i] + o[1][i]);
                done += m;
            }
            return;
        }
        if (outs >= 2 && out[0] != nullptr && out[1] != nullptr) process (out, n);
        for (int c = outs >= 2 ? 2 : 0; c < outs; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    }
    void prepareFor (double rate) { deviceRate = rate; prepare(); }       // tests, without a device

    // n samples at the device's rate
    void process (float* const* out, int n)
    {
        const juce::ScopedNoDenormals noDenormals;
        SongPtr now, before; float beforeGain; bool looped; Span lp;
        {
            const juce::SpinLock::ScopedTryLockType l (songLock);
            if (! l.isLocked()) { for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clear (out[c], n); return; }
            now = song; before = earlier; beforeGain = earlierGain; looped = looping; lp = loop;
        }
        const bool inHand = held, run = playing && ! inHand;
        if (now != nullptr && level <= 0.0f && (inHand || handLevel > 0.0f)) { scrubbed (*now, inHand, out, n); return; }
        if (now == nullptr || (! run && level <= 0.0f)) { idle (out, n); return; }
        if (rateChanged.exchange (false)) prepare();
        if (! inHand && jumped.exchange (false)) { at = position; have = 0; endsAt = -1; for (auto& r : resampler) r.reset(); }

        const double ratio = now->rate / deviceRate;
        if (std::abs (ratio - 1.0) < 1.0e-9)
        {
            for (int done = 0; done < n;)
            {
                const int m = juce::jmin (n - done, kBlock);
                float* o[2] = { out[0] + done, out[1] + done };
                render (*now, before.get(), beforeGain, looped, lp, o, m);
                done += m;
            }
        }
        else
            for (int done = 0; done < n;)
            {
                const int m = juce::jmin (n - done, 512), need = (int) std::ceil (m * ratio) + 8;
                while (have < need)
                {
                    float* o[2] = { staged.getWritePointer (0, have), staged.getWritePointer (1, have) };
                    render (*now, before.get(), beforeGain, looped, lp, o, kBlock);
                    have += kBlock;
                }
                int used = 0;
                for (int c = 0; c < 2; ++c) used = resampler[c].process (ratio, staged.getReadPointer (c), out[c] + done, m);
                for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::multiply (out[c] + done, 1.0f / 0.99f, m);       // its kernel cuts at 0.99 of the band, and is that much too quiet
                have -= used;
                for (int c = 0; c < 2; ++c) std::memmove (staged.getWritePointer (c), staged.getReadPointer (c, used), (size_t) have * sizeof (float));
                done += m;
            }

        // a few milliseconds up and down at play and stop, so neither clicks
        const float step = (float) (1.0 / (0.006 * deviceRate));
        for (int i = 0; i < n; ++i)
        {
            level = juce::jlimit (0.0f, 1.0f, level + (run ? step : -step));
            out[0][i] *= level; out[1][i] *= level;
        }
        meter (out, n);
        juce::int64 heard = at - have - (chainRan ? latency : 0);
        if (looped && heard < lp.a && at >= lp.a) heard += lp.length();
        shown = juce::jlimit ((juce::int64) 0, now->length, heard);
        if (run && ! looped && (heard >= now->length || (endsAt >= 0 && heard >= endsAt))) playing = false;
    }

private:
    juce::SpinLock songLock;
    SongPtr song, earlier;
    float earlierGain = 1.0f;
    bool looping = false; Span loop;
    std::vector<SongPtr> kept;                          // so the audio thread is never the one to free a song
    void keep (const SongPtr& s)
    {
        kept.erase (std::remove_if (kept.begin(), kept.end(), [] (const SongPtr& p) { return p.use_count() == 1; }), kept.end());
        if (s != nullptr) kept.push_back (s);
    }

    juce::CriticalSection chainLock;
    juce::AudioProcessor* chain = nullptr;

    std::atomic<bool> playing { false }, jumped { false }, rateChanged { false }, matchReset { false }, held { false }, grabbed { false };
    std::atomic<double> hand { 0.0 };
    std::atomic<juce::int64> position { 0 }, shown { 0 };

    // audio thread
    double deviceRate = 44100.0;
    juce::int64 at = 0, endsAt = -1;
    float level = 0.0f, mix = 0.0f, matchGain = 1.0f;
    int have = 0, latency = 0, ringAt = 0;
    bool chainRan = false;
    Scrub scrub;
    float handLevel = 0.0f;
    juce::AudioBuffer<float> staged { 2, 8192 }, dry { 2, kBlock }, wet { 2, kBlock }, ring { 2, 1 << 17 }, mono { 1, 4096 };
    juce::WindowedSincInterpolator resampler[2];
    juce::MidiBuffer midi;
    loudness::KWeight weigh[4];
    double dryPower = 0, wetPower = 0, heardFor = 0, songRate = 44100.0;
    double cll = 0, crr = 0, clr = 0;

    void prepare()
    {
        songRate = song != nullptr ? song->rate : 44100.0;
        const double most = 192000.0 / juce::jmax (8000.0, deviceRate) * 512.0 + kBlock * 2 + 64;
        if (staged.getNumSamples() < (int) most) staged.setSize (2, (int) most, false, true);
        for (auto& r : resampler) r.reset();
        have = 0; ring.clear();
        resetMatch();
    }
    void resetMatch()
    {
        for (auto& w : weigh) w = loudness::KWeight (songRate);
        dryPower = wetPower = heardFor = 0; matchGain = 1.0f;
    }
    void idle (float* const* out, int n)
    {
        for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::clear (out[c], n);
        if (jumped.exchange (false)) { at = position; have = 0; }
        shown = at; level = 0.0f;
    }

    void scrubbed (const Song& now, bool inHand, float* const* out, int n)
    {
        if (grabbed.exchange (false) && handLevel <= 0.0f) scrub.start (hand);
        scrub.render (now, hand, deviceRate, out, n);
        const float step = (float) (1.0 / (0.01 * deviceRate));
        for (int i = 0; i < n; ++i)
        {
            handLevel = juce::jlimit (0.0f, 1.0f, handLevel + (inHand ? step : -step));
            out[0][i] *= handLevel; out[1][i] *= handLevel;
        }
        meter (out, n);
        shown = juce::jlimit ((juce::int64) 0, now.length, (juce::int64) scrub.position());
    }

    // n <= kBlock samples at the song's rate
    void render (const Song& now, const Song* before, float beforeGain, bool looped, Span lp, float* const* out, int n)
    {
        const bool after = hearAfter;
        const Song& source = before != nullptr && ! after ? *before : now;
        for (int done = 0; done < n;)
        {
            int m = n - done;
            if (looped && at < lp.b) m = (int) juce::jmin ((juce::int64) m, lp.b - at);
            float* o[2] = { out[0] + done, out[1] + done };
            if (looped) endsAt = -1;
            else if (endsAt < 0 && ! lp.empty() && at >= lp.a && at < lp.b && at + m >= lp.b)
            {
                m = (int) (lp.b - at);
                source.read (at, m, o);
                at += m; done += m; endsAt = lp.b;
                continue;
            }
            if (endsAt >= 0) for (float* x : o) juce::FloatVectorOperations::clear (x, m);      // what is after the end is not heard
            else source.read (at, m, o);
            at += m; done += m;
            if (looped && at == lp.b) at = lp.a;
        }
        if (before != nullptr)
        {
            if (! after && matchLoudness) for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::multiply (out[c], beforeGain, n);
            chainRan = false;
            return;
        }

        const juce::ScopedTryLock l (chainLock);
        if (! l.isLocked() || chain == nullptr) { chainRan = false; mix = after ? 1.0f : 0.0f; matchDb = 0.0f; return; }
        chainRan = true;
        if (matchReset.exchange (false)) resetMatch();

        for (int c = 0; c < 2; ++c) wet.copyFrom (c, 0, out[c], n);
        juce::AudioBuffer<float> block (wet.getArrayOfWritePointers(), 2, n);
        midi.clear();
        chain->processBlock (block, midi);

        const int mask = ring.getNumSamples() - 1;
        latency = juce::jlimit (0, mask - kBlock, chain->getLatencySamples());
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
            {
                ring.setSample (c, (ringAt + i) & mask, out[c][i]);
                dry.setSample (c, i, ring.getSample (c, (ringAt + i - latency) & mask));
            }
        ringAt = (ringAt + n) & mask;

        // loudness of both, over the last ten seconds or so, leaving out the quiet moments
        double dp = 0, wp = 0;
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c)
            {
                const double d = weigh[c].run (dry.getSample (c, i)), w = weigh[2 + c].run (wet.getSample (c, i));
                dp += d * d; wp += w * w;
            }
        if (loudness::toLufs (dp / n) > -50.0)
        {
            heardFor = juce::jmin (10.0, heardFor + n / songRate);
            const double k = juce::jmin (1.0, n / songRate / heardFor);
            dryPower += k * (dp - dryPower); wetPower += k * (wp - wetPower);
        }
        const double wanted = wetPower > 1.0e-12 && dryPower > 1.0e-12 ? juce::jlimit (0.06, 16.0, std::sqrt (dryPower / wetPower)) : 1.0;
        const float target = matchLoudness ? (float) wanted : 1.0f;
        const float slow = (float) (1.0 - std::exp (-1.0 / (0.15 * songRate))), quick = (float) (1.0 / (0.01 * songRate));
        for (int i = 0; i < n; ++i)
        {
            matchGain += slow * (target - matchGain);
            mix = juce::jlimit (0.0f, 1.0f, mix + (after ? quick : -quick));
            for (int c = 0; c < 2; ++c) out[c][i] = dry.getSample (c, i) * (1.0f - mix) + wet.getSample (c, i) * matchGain * mix;
        }
        matchDb = juce::Decibels::gainToDecibels (matchGain);
    }

    void meter (float* const* out, int n)
    {
        for (int c = 0; c < 2; ++c)
        {
            const auto r = juce::FloatVectorOperations::findMinAndMax (out[c], n);
            const float p = juce::jmax (-r.getStart(), r.getEnd());
            float old = peak[c].load();
            while (p > old && ! peak[c].compare_exchange_weak (old, p)) {}
        }
        double ll = 0, rr = 0, lr = 0;
        for (int i = 0; i < n; ++i) { ll += out[0][i] * out[0][i]; rr += out[1][i] * out[1][i]; lr += out[0][i] * out[1][i]; }
        const double k = 1.0 - std::exp (-n / (0.4 * deviceRate));
        cll += k * (ll / n - cll); crr += k * (rr / n - crr); clr += k * (lr / n - clr);
        correlation = cll > 1.0e-9 && crr > 1.0e-9 ? (float) (clr / std::sqrt (cll * crr)) : 1.0f;
    }
};
}
