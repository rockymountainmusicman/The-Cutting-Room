#pragma once
// Measures a selection against a music style and picks the effects that correct it. The measuring and the choosing are the shared
// correction engine in correction/engine; this is the part of it the editor sees.
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>
#include <vector>

namespace cuttingroom
{

namespace correction
{
    struct Finding
    {
        juce::String title, detail, action, numbers;
        juce::String effect;            // empty: nothing in the chain treats it, it is only something to know
        bool on = false;                // the person's switch
        bool suggested = false;         // a matter of taste, not a fault: starts switched off
    };
    struct Report
    {
        std::vector<Finding> findings;
        juce::StringArray notes;
        std::vector<double> hz, mix, target, after;       // dB per third of an octave
        double from = 25.0, to = 16000.0;                 // the range the engine judges
        struct Engine;
        std::shared_ptr<const Engine> engine;
    };

    juce::StringArray styles();
    // takes a few seconds per minute of audio: call it from a background thread. 'finish' adds the style's own colour and space.
    Report measure (const juce::AudioBuffer<float>& audio, double rate, int style, bool finish);
    // the chain from the findings that are switched on, as a Workshop rig; empty when nothing is on
    juce::String rig (const Report&);
}
}
