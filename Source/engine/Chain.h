#pragma once
// The Workshop's chain, built in: loaded from a rig, heard while the song plays, and rendered into the song.
#include <TheWorkshop.h>
#include "Document.h"
#include "Player.h"

namespace cuttingroom
{

class Chain
{
public:
    Chain() { proc.setPlayConfigDetails (2, 2, 44100.0, Player::kBlock); proc.prepareToPlay (44100.0, Player::kBlock); }

    WorkshopProcessor& processor() { return proc; }
    void prepare (double rate)                                   // message thread; the player must not have the chain
    {
        proc.setNonRealtime (false);
        proc.setPlayConfigDetails (2, 2, rate, Player::kBlock);
        proc.prepareToPlay (rate, Player::kBlock);
    }
    bool isEmpty() const
    {
        for (int c = 0; c < WorkshopProcessor::kNumChains; ++c) if (proc.getNumSlots (c) > 0) return false;
        return true;
    }
    juce::StringArray effects() const
    {
        juce::StringArray names;
        for (int c : WorkshopProcessor::kDisplayOrder)
            for (int i = 0; i < proc.getNumSlots (c); ++i)
                if (auto* s = proc.getSlot (c, i); s != nullptr && ! s->bypass) names.add (s->name());
        return names;
    }
    // the rig as The Workshop saves it. Loads at once when called on the message thread.
    void load (const juce::String& rigXml)
    {
        if (auto xml = juce::parseXML (rigXml))
        {
            juce::MemoryBlock state;
            juce::AudioProcessor::copyXmlToBinary (*xml, state);
            proc.setStateInformation (state.getData(), (int) state.getSize());
        }
    }
    void clear() { load ("<WorkshopState/>"); }

    // [s.a, s.b) of the song through the chain, lined up in time. Any thread, but call prepare() first and keep the player off the chain.
    // Up to two seconds before the selection are played in first, so compressors and echoes are already settled at its start.
    bool render (const Song& song, Span s, juce::AudioBuffer<float>& out, std::atomic<float>& progress, const std::atomic<bool>& stop)
    {
        const juce::ScopedNoDenormals noDenormals;
        const int n = (int) s.length();
        out.setSize (2, n);
        const juce::int64 lead = juce::jmin (s.a, (juce::int64) (song.rate * 2.0));
        juce::AudioBuffer<float> silence (2, Player::kBlock);
        for (juce::int64 i = 0; i < (juce::int64) song.rate / 2; i += Player::kBlock) { silence.clear(); juce::MidiBuffer m; proc.processBlock (silence, m); }
        const int latency = proc.getLatencySamples();
        juce::int64 at = s.a - lead, write = -lead - latency;
        juce::AudioBuffer<float> b (2, Player::kBlock);
        while (write < n)
        {
            if (stop) return false;
            song.read (at, Player::kBlock, b.getArrayOfWritePointers());
            juce::MidiBuffer m;
            proc.processBlock (b, m);
            const int skip = (int) juce::jlimit ((juce::int64) 0, (juce::int64) Player::kBlock, -write);
            const int count = (int) juce::jmin ((juce::int64) Player::kBlock - skip, n - (write + skip));
            if (count > 0) for (int c = 0; c < 2; ++c) out.copyFrom (c, (int) (write + skip), b, c, skip, count);
            at += Player::kBlock; write += Player::kBlock;
            progress = (float) juce::jlimit (0.0, 1.0, (double) write / juce::jmax (1, n));
        }
        return true;
    }

private:
    WorkshopProcessor proc;
};
}
