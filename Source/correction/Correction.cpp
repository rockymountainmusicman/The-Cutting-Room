#include "Correction.h"
#include "engine/Remedy.h"
#include "engine/Rig.h"

namespace cuttingroom::correction
{
struct Report::Engine { remedy::Report report; };

static juce::String number (double v, int decimals)
{
    const juce::String s (v, decimals);
    return s.trimCharactersAtStart ("-0.").isEmpty() ? s.trimCharactersAtStart ("-") : s;
}

juce::StringArray styles()
{
    juce::StringArray s;
    for (int i = 0; i < remedy::kStyles; ++i) s.add (remedy::style (i).name);
    return s;
}

Report measure (const juce::AudioBuffer<float>& audio, double rate, int style, bool finish)
{
    const juce::ScopedNoDenormals noDenormals;
    remedy::Audio a;
    a.sr = rate;
    const int n = audio.getNumSamples();
    a.l.assign (audio.getReadPointer (0), audio.getReadPointer (0) + n);
    a.r.assign (audio.getReadPointer (1), audio.getReadPointer (1) + n);

    remedy::Options o;
    o.source = remedy::srcMix; o.style = style; o.finish = finish;
    auto engine = std::make_shared<Report::Engine>();
    engine->report = remedy::examine (a, o);
    const auto& r = engine->report;

    Report out;
    for (const auto& f : r.findings)
    {
        Finding k;
        k.title = f.title; k.detail = f.detail; k.action = f.action;
        const int dec = f.unit == "peaks" ? 0 : 1;
        const auto was = number (f.before, dec), is = number (f.after, dec);
        k.numbers = was == is ? was + " " + juce::String (f.unit) : was + " to " + is + " " + juce::String (f.unit);
        if ((f.treated || f.suggested) && f.slot >= 0 && f.slot < (int) r.chain.size()) { k.effect = remedy::fxName (r.chain[(size_t) f.slot].fx); k.on = f.treated; k.suggested = f.suggested; }
        out.findings.push_back (k);
    }
    for (const auto& s : r.notes) out.notes.add (s);
    out.hz = r.hz; out.mix = r.toneBefore; out.target = r.target; out.after = r.toneAfter;
    const auto& src = remedy::source (o.source);
    out.from = src.from; out.to = src.to;
    out.engine = engine;
    return out;
}

juce::String rig (const Report& report)
{
    if (report.engine == nullptr) return {};
    const auto& r = report.engine->report;
    std::vector<remedy::Slot> chain;
    for (int i = 0; i < (int) r.chain.size(); ++i)
    {
        auto slot = r.chain[(size_t) i];
        bool wanted = false;
        for (size_t f = 0; f < r.findings.size(); ++f)
        {
            if (r.findings[f].slot != i) continue;
            if (report.findings[f].on) { wanted = true; continue; }
            for (int band : r.findings[f].bands)                    // a Scalpel shared by several findings: only this one's bands go
                slot.p["b" + std::to_string (band + 1) + "on"] = 0;
        }
        if (wanted) { slot.on = true; chain.push_back (slot); }
    }
    return chain.empty() ? juce::String() : juce::String (remedy::rigXml (chain));
}
}
