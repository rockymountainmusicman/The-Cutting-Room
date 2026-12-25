#pragma once
// TheRemedy, part 4: from measurements to a chain.
//
// For every fault that is found, the effects that could treat it are tried on the audio itself, at settings worked out from
// the measurements. The result is measured again. The best one goes into the chain, and if none helps enough, or the cure
// costs more than the fault, the step is left out and the report says so.
#include "Fx.h"
#include "Styles.h"
#include <sstream>

namespace remedy
{
struct Contender { std::string name, note; double score = 0; Slot slot; };
struct Finding
{
    std::string id, title, detail;      // what was heard
    std::string unit;
    double before = 0, after = 0;       // the number that shows it
    std::string action;                 // what was done, in words
    bool treated = false;
    bool suggested = false;             // a matter of taste, not a fault: its slot is in the chain but switched off (Slot::on == false)
    int slot = -1;                      // which slot of the chain treats it
    std::vector<int> bands;             // if set, only these bands of that slot's uFEQ belong to this finding (for switching it off)
    std::vector<Contender> tried;       // best first
};
struct Options { int source = srcMix, style = 0; double strength = 0.7; bool finish = false; int dynPick = -1; };
struct Report
{
    std::vector<Finding> findings;
    std::vector<Slot> chain;
    std::vector<double> hz, toneBefore, toneAfter, target;
    Dynamics dynBefore, dynAfter;
    Stereo stBefore, stAfter;
    double noiseBefore = -150, noiseAfter = -150;
    std::vector<std::string> notes;
};

inline std::string num (double v, int dec = 1) { char b[32]; std::snprintf (b, sizeof b, "%.*f", dec, v); std::string s = b; if (s == "-0.0" || s == "-0") s = s.substr (1); return s; }
inline std::string hzText (double f) { return f >= 1000 ? num (f / 1000, f >= 10000 ? 0 : 1) + " kHz" : num (f, 0) + " Hz"; }
inline double snap (double v, double step) { return std::round (v / step) * step; }

// ------------------------------------------------------------------ tone
struct Tone { std::vector<double> hz, level, target, error; double off = 0; };       // error: smoothed, inside the judged range; off: how far outside the tolerance (rms)

struct ToneGoal { int source = srcMix, style = 0; const std::vector<double>* reference = nullptr; };

inline std::vector<double> smooth (const std::vector<double>& v)
{
    std::vector<double> o (v.size());
    for (int i = 0; i < (int) v.size(); ++i)
    {
        double s = 0, w = 0;
        for (int j = -2; j <= 2; ++j) if (i + j >= 0 && i + j < (int) v.size()) { const double k = 1.0 / (1 + j * j * 0.5); s += k * v[(size_t) (i + j)]; w += k; }
        o[(size_t) i] = s / w;
    }
    return o;
}

// recordings differ most at the two ends of the range, so more is allowed there
inline double tolerance (const Source& s, double hz) { return s.tolerance + (hz > 6000 ? 2.0 : hz < 80 ? 2.0 : 0.0); }
// a range that is far too quiet is missing, not badly balanced: an instrument that has no lows is no fault to correct
inline double present (double error) { return std::clamp ((error + 15.0) / 6.0, 0.0, 1.0); }

inline Tone tone (const Audio& a, const ToneGoal& goal)
{
    Tone t;
    const auto& src = source (goal.source);
    int n = 8192; while (n / a.sr < 0.12) n *= 2;
    const auto f = spectra (a, n, n / 2);
    const auto b = makeBands (f, 3, 25, 17000);
    t.hz = b.hz;
    t.level = longTerm (f, b);
    for (size_t i = 0; i < b.hz.size(); ++i) t.target.push_back (goal.reference != nullptr && i < goal.reference->size() ? (*goal.reference)[i] : targetAt (goal.source, goal.style, b.hz[i]));
    // line the two up over the middle, where most of the loudness is
    std::vector<double> diff;
    for (size_t i = 0; i < b.hz.size(); ++i) if (b.hz[i] >= std::max (100.0, src.from) && b.hz[i] <= std::min (5000.0, src.to)) diff.push_back (t.level[i] - t.target[i]);
    double m = 0; for (double d : diff) m += d / (double) diff.size();
    for (auto& v : t.target) v += m;
    std::vector<double> e;
    for (size_t i = 0; i < b.hz.size(); ++i) e.push_back (t.level[i] - t.target[i]);
    t.error = smooth (e);
    double s = 0; int c = 0;
    for (size_t i = 0; i < b.hz.size(); ++i)
    {
        if (b.hz[i] < src.from || b.hz[i] > src.to) { t.error[i] = 0; continue; }
        const double over = std::max (0.0, std::abs (t.error[i]) - tolerance (src, b.hz[i])) * present (t.error[i]);
        s += over * over; ++c;
    }
    t.off = std::sqrt (s / std::max (1, c));
    return t;
}

inline double toneChange (const std::vector<double>& x, const std::vector<double>& y, const std::vector<double>& hz, const std::vector<double>* noise = nullptr)     // dB rms, level taken out; bands that are mostly noise don't count
{
    const double top = *std::max_element (x.begin(), x.end());
    double m = 0, w = 0, s = 0;
    auto counts = [&] (size_t i) { return x[i] > top - 35 && hz[i] > 50 && (noise == nullptr || x[i] > (*noise)[i] + 10); };
    for (size_t i = 0; i < x.size(); ++i) if (counts (i)) { m += y[i] - x[i]; w += 1; }
    m /= std::max (1.0, w);
    for (size_t i = 0; i < x.size(); ++i) if (counts (i)) s += (y[i] - x[i] - m) * (y[i] - x[i] - m);
    return std::sqrt (s / std::max (1.0, w));
}

// Broad bands whose summed curve comes closest to the wanted one (least squares; gains in dB add up nearly linearly)
inline Slot fitEq (const std::vector<double>& hz, const std::vector<double>& want, double from, double to, double sr, double limit = 6.0)
{
    struct B { int type; double hz, q; };
    static const B kit[] { { ufeq::lowShelf, 90, 0.7 }, { ufeq::bell, 220, 0.9 }, { ufeq::bell, 500, 0.9 }, { ufeq::bell, 1100, 0.9 }, { ufeq::bell, 2500, 0.9 }, { ufeq::bell, 5200, 0.9 }, { ufeq::highShelf, 9000, 0.7 } };
    Slot s; s.fx = "ufeq"; s.job = "tone";
    std::vector<B> use;
    for (const auto& b : kit) if (b.hz >= from * 0.8 && b.hz <= to * 1.1) use.push_back (b);
    const int m = (int) use.size();
    std::vector<double> gain ((size_t) m, 0.0);
    std::vector<size_t> pts;
    for (size_t i = 0; i < hz.size(); ++i) if (hz[i] >= from && hz[i] <= to) pts.push_back (i);
    auto shape = [&] (int k, double g, double f) { ufeq::Band b; b.on = true; b.type = use[(size_t) k].type; b.freq = use[(size_t) k].hz; b.q = use[(size_t) k].q; b.gainDb = g; return ufeq::responseDb (ufeq::design (b, sr), sr, f); };
    std::vector<std::vector<double>> unit ((size_t) m);
    for (int k = 0; k < m; ++k) for (size_t i : pts) unit[(size_t) k].push_back (shape (k, 3.0, hz[i]) / 3.0);
    for (int round = 0; round < 60; ++round)                          // coordinate descent, gains kept inside the limit and lightly held back
        for (int k = 0; k < m; ++k)
        {
            double a = 0, b = 0.25;
            for (size_t i = 0; i < pts.size(); ++i)
            {
                double rest = want[pts[i]];
                for (int j = 0; j < m; ++j) if (j != k) rest -= gain[(size_t) j] * unit[(size_t) j][i];
                a += rest * unit[(size_t) k][i]; b += unit[(size_t) k][i] * unit[(size_t) k][i];
            }
            gain[(size_t) k] = std::clamp (a / b, -limit, limit);
        }
    for (int k = 0; k < m; ++k) if (std::abs (gain[(size_t) k]) >= 0.6) addBand (s, use[(size_t) k].type, use[(size_t) k].hz, gain[(size_t) k], use[(size_t) k].q);
    return s;
}

inline std::string eqWords (const Slot& s)
{
    std::string t;
    for (int i = 0; i < ufeq::kNumBands; ++i)
    {
        const auto b = eqBand (s, i);
        if (! b.on) continue;
        if (! t.empty()) t += ", ";
        if (b.type == ufeq::highPass) t += "high-pass at " + hzText (b.freq);
        else if (b.type == ufeq::notch) t += "notch " + hzText (b.freq);
        else t += (b.gainDb > 0 ? "+" : "") + num (b.gainDb) + " dB " + (b.type == ufeq::lowShelf ? "below " : b.type == ufeq::highShelf ? "above " : "at ") + hzText (b.freq);
    }
    return t;
}

// ------------------------------------------------------------------ dynamics: every candidate has one amount to turn up
struct Candidate { std::string name; Family family; Slot slot; std::string key; double lo, hi; bool rising; const char* outKey; };   // rising: a higher value compresses more

inline std::vector<Candidate> compressors (int src, int sty, double rmsDb)
{
    std::vector<Candidate> c;
    const bool drums = src == srcDrums, lows = src == srcMix || src == srcBass || src == srcDrums;
    const double hp = lows ? 90 : 20;
    auto dyn = [&] (const char* name, Family f, int style, int mode, double ratio, double attack, double release, double character)
    {
        Slot s; s.fx = "dynamo"; s.job = "dynamics";
        s.p = { { "style", style }, { "mode", mode }, { "ratio", ratio }, { "attack", attack }, { "release", release }, { "character", character }, { "schpf", lows ? 90 : 0 }, { "mix", 1 }, { "link", 1 }, { "output", 0 }, { "makeup", 0 }, { "input", 0 } };
        c.push_back ({ std::string ("TheDynamo, ") + name, f, s, "threshold", rmsDb - 28, rmsDb + 12, false, "output" });
    };
    if (src != srcMix)
    {
        Slot u; u.fx = "uf76"; u.job = "dynamics"; u.p = { { "attack", drums ? 0.2 : 0.45 }, { "release", drums ? 0.8 : 0.5 }, { "ratio", 0 }, { "color", 0.2 } };
        c.push_back ({ "The Black and Blue", famOpto, u, "input", std::max (-12.0, -34 - rmsDb), 24, true, "output" });
        Slot f; f.fx = "commander"; f.job = "dynamics"; f.p = { { "ratio", 1 }, { "attack", drums ? 0.8 : 0.5 }, { "release", drums ? 120 : 220 }, { "colour", 25 }, { "schpf", hp } };
        c.push_back ({ "TheCommander", famFet, f, "threshold", rmsDb - 26, rmsDb + 14, false, "output" });
        dyn ("Glow Leveler", famOpto, 7, 0, 3, 10, 500, 0.4);
        dyn ("Marlow Bridge A", famBridge, 3, 1, 3, 8, 300, 0.4);
        dyn ("Snapline VCA", famVca, 12, 1, 4, drums ? 15 : 6, 200, 0.5);
    }
    else
    {
        Slot d; d.fx = "darkone"; d.job = "dynamics"; d.p = { { "optoOn", 1 }, { "discOn", 0 }, { "schpf", 1 }, { "xfmr", 0 } };
        c.push_back ({ "TheDarkOne, optical", famOpto, d, "optoThr", rmsDb - 26, std::min (0.0, rmsDb + 12), false, "output" });
        Slot v; v.fx = "darkone"; v.job = "dynamics"; v.p = { { "optoOn", 0 }, { "discOn", 1 }, { "ratio", 1 }, { "attack", 5 }, { "recover", 5 }, { "schpf", 1 }, { "xfmr", 0 } };
        c.push_back ({ "TheDarkOne, discrete", famVca, v, "discThr", rmsDb - 22, std::min (0.0, rmsDb + 14), false, "output" });
        dyn ("Ridgeline Bus", famVca, 14, 0, 2, 30, 300, 0.3);
        dyn ("Quicksilver", famTube, 17, 1, 2.5, 25, 600, 0.3);
    }
    Slot r; r.fx = "steward"; r.job = "dynamics"; r.p = { { "auto", 1 }, { "speed", 0.35 }, { "limiter", 0 }, { "ref", 2 }, { "gate", std::clamp (std::round (rmsDb - 24), -70.0, -30.0) } };
    r.p["target"] = std::clamp (snap (rmsDb + 18, 0.1), -12.0, 6.0);
    c.push_back ({ "The Steward, riding the level", famRider, r, "range", 3, 14, true, nullptr });
    (void) sty;
    return c;
}

inline const char* familyName (Family f)
{
    static const char* n[] { "optical", "FET", "VCA", "tube", "diode-bridge", "level riding" };
    return n[(int) f];
}

// ------------------------------------------------------------------ the finishing touches of a style
inline Slot colourSlot (int sty, int src, double lufs)
{
    const auto& y = style (sty);
    const double push = std::clamp (-18.0 - lufs, -12.0, 12.0);          // the same colour whatever the level of the recording
    Slot s; s.job = "colour";
    if (y.tubeDrive10 > 0 && (src == srcVocal || src == srcElectric || src == srcAcoustic || src == srcKeys))
    {
        s.fx = "bulbs";
        s.p = { { "tube", y.tube }, { "mode", 0 }, { "drive", std::clamp (snap (y.tubeDrive10 * 0.1 + push / 3.0, 0.1), 0.0, 8.0) }, { "mix", 60 } };
    }
    else
    {
        s.fx = "oxyde";
        s.p = { { "machine", y.machine }, { "speed", y.speed }, { "drive", std::clamp (snap (y.drive + push, 0.1), -12.0, 20.0) }, { "wow", 20 }, { "flutter", 20 }, { "bump", src == srcAcoustic ? 40 : 70 } };
    }
    return s;
}

inline Slot spaceSlot (int sty, int src)
{
    const auto& y = style (sty);
    Slot s; s.fx = "ultimatefx"; s.job = "space";
    static const double share[kSources] { 0.35, 1.0, 0.8, 1.0, 0.0, 0.7, 0.9 };
    ufx::Processor e;                                                    // the machine's own starting settings, then the style's
    e.loadStyleDefaults (y.verb);
    for (int i = 0; i < ufx::kParams; ++i) s.p[ufx::paramInfo()[(size_t) i].id] = e.get (i);
    s.p["program"] = y.verbProgram; s.p["decay"] = y.decay * (src == srcDrums ? 0.6 : 1.0); s.p["predelay"] = src == srcDrums ? 0 : y.predelay;
    s.p["mix"] = snap (y.wet * share[src], 0.01); s.p["lowcut"] = 200; s.p["hicut"] = y.tilt < -0.5 ? 6000 : 9000;
    return s;
}

// ------------------------------------------------------------------ the whole examination
inline Report examine (const Audio& in, const Options& o, const std::vector<double>* reference = nullptr)
{
    Report rep;
    const auto& src = source (o.source);
    const ToneGoal goal { o.source, o.style, reference };
    const double k = std::clamp (o.strength, 0.0, 1.0);
    Audio a = in;
    auto keep = [&] (Finding& f, Slot s, Audio&& out) { f.treated = true; f.slot = (int) rep.chain.size(); rep.chain.push_back (std::move (s)); a = std::move (out); };

    // what only differs from the style, and isn't broken, goes into the chain switched off, and the audio stays as it is
    auto suggest = [&] (Finding& f, Slot s) { f.suggested = true; f.treated = false; f.slot = (int) rep.chain.size(); s.on = false; rep.chain.push_back (std::move (s)); };
    auto settle = [&] (Finding& f, Slot s, Audio&& out, bool fault) { if (fault) keep (f, std::move (s), std::move (out)); else suggest (f, std::move (s)); };
    const bool mix = o.source == srcMix;

    rep.dynBefore = dynamics (a);
    rep.stBefore = stereo (a);
    const auto noise0 = noiseFloor (a);
    {
        const auto t = tone (a, goal);
        rep.hz = t.hz; rep.toneBefore = t.level; rep.target = t.target;
    }
    if (rep.dynBefore.lufs < -80) { rep.notes.push_back ("The selection is silent."); rep.toneAfter = rep.toneBefore; rep.dynAfter = rep.dynBefore; rep.stAfter = rep.stBefore; return rep; }

    if (const int c = clippedPeaks (a); c >= 5)
    {
        Finding f; f.id = "clip"; f.title = "Clipped peaks"; f.unit = "peaks"; f.before = f.after = c;
        f.detail = std::to_string (c) + " peaks are cut off flat. None of your effects can rebuild them, so record this part again with less input level if you can.";
        rep.findings.push_back (f);
    }

    // ---- rumble, hum and resonances: one clean-up uFEQ
    {
        Slot eq; eq.fx = "ufeq"; eq.job = "cleanup";
        const int n = a.sr > 50000 ? 16384 : 8192;
        const auto fr = spectra (a, n, n / 2);
        Finding rumble, hum, res;
        const double under = energyBelow (fr, src.highPass * 0.75);
        const auto h = findHum (a);
        const auto peaks = resonances (fr);
        const bool doRumble = under > (mix ? -26 : -36), doHum = ! h.hz.empty();
        std::vector<int> rumbleBands, humBands, cutBands;
        if (doRumble) rumbleBands.push_back (addBand (eq, ufeq::highPass, src.highPass, 0, 0.71, 3));
        if (doHum) for (double hz : h.hz) if (hz > src.highPass * 0.9 || ! doRumble) humBands.push_back (addBand (eq, ufeq::notch, hz, 0, std::clamp (hz / 5.0, 8.0, 40.0)));
        std::vector<Peak> cut;
        for (const auto& p : peaks)
        {
            bool isHum = false;
            for (double hz : h.hz) isHum = isHum || std::abs (p.hz - hz) < 6;
            const double g = -std::min (10.0, (p.excess - 2.0) * (0.45 + 0.55 * k));
            if (! isHum && g < -1.5) { cut.push_back (p); cutBands.push_back (addBand (eq, ufeq::bell, p.hz, g, p.q)); }
        }
        if (doRumble || doHum || ! cut.empty())
        {
            Audio out = render (eq, a);
            const auto fr2 = spectra (out, n, n / 2);
            const int at = (int) rep.chain.size();
            if (doRumble)
            {
                rumble.id = "rumble"; rumble.title = "Rumble"; rumble.unit = "dB under the music"; rumble.before = -under; rumble.after = -energyBelow (fr2, src.highPass * 0.75);
                rumble.detail = "There is energy under " + hzText (src.highPass) + " that a " + std::string (o.source == srcMix ? "mix" : "track like this") + " doesn't need.";
                rumble.action = "High-pass at " + hzText (src.highPass); rumble.treated = true; rumble.slot = at; rumble.bands = rumbleBands;
                rep.findings.push_back (rumble);
            }
            if (doHum)
            {
                hum.id = "hum"; hum.title = "Mains hum"; hum.unit = "dBFS"; hum.before = humLevel (a, h); hum.after = humLevel (out, h);
                hum.detail = std::to_string ((int) h.base) + " Hz hum with " + std::to_string (h.hz.size()) + " tones that never stop.";
                hum.action = "Narrow notches on the hum's tones"; hum.treated = true; hum.slot = at; hum.bands = humBands;
                rep.findings.push_back (hum);
            }
            for (size_t ci = 0; ci < cut.size(); ++ci)
            {
                const auto& p = cut[ci];
                Finding f; f.id = "resonance"; f.title = "Resonance at " + hzText (p.hz); f.unit = "dB too loud"; f.before = p.excess; f.after = excessAt (fr2, p.hz);
                f.detail = "It stands out all the way through, whatever note is played.";
                f.action = num (-std::min (10.0, (p.excess - 2.0) * (0.45 + 0.55 * k))) + " dB at " + hzText (p.hz); f.treated = true; f.slot = at; f.bands = { cutBands[ci] };
                rep.findings.push_back (f);
            }
            rep.chain.push_back (eq);
            a = std::move (out);
        }
    }

    // ---- noise between the notes: suppressor or gate, whichever costs the music less
    {
        const auto z = noiseFloor (a);
        const double wantBelow = o.source == srcMix ? 62 : 66;
        if (z.found && z.below < (z.hiss ? 56 : wantBelow))
        {
            Finding f; f.id = "noise"; f.title = "Background noise"; f.unit = "dB under the music"; f.before = z.below;
            const double need = std::clamp ((wantBelow - z.below) * (0.4 + 0.6 * k), 6.0, 24.0);
            if (z.hiss) f.title = "Hiss";
            f.detail = z.hiss ? "A steady hiss lies under the notes, " + num (z.below, 0) + " dB down." : "A steady noise sits " + num (z.below, 0) + " dB under the playing.";
            const auto fr = spectra (a, 8192, 4096); const auto b = makeBands (fr, 3, 25, 17000);
            const auto t0 = longTerm (fr, b);
            auto gaps = [&] (const Audio& x) { return z.hiss ? levelIn (highsOnly (x), z.frames, z.frameSize) : levelIn (x, z.frames, z.frameSize); };
            const double g0 = gaps (a);
            std::vector<double> floorBands ((size_t) b.size(), 0.0);
            {
                int used = 0;
                for (int at : z.frames) { const int i = at / 4096; if (i >= fr.count || at % 4096 > 2048) continue; ++used; for (int j = 0; j < b.size(); ++j) floorBands[(size_t) j] += bandPower (fr.frame (i), b, j); }
                for (auto& v : floorBands) v = used > 0 ? db (v / used) : -150;
            }
            std::vector<std::pair<Contender, Audio>> tried;
            auto attempt = [&] (const char* name, Slot s, double extra)
            {
                Audio out = render (s, a);
                const double drop = g0 - gaps (out);
                const double cost = toneChange (t0, longTerm (spectra (out, 8192, 4096), b), b.hz, &floorBands);
                Contender c; c.name = name; c.slot = s; c.score = std::max (0.0, need - drop) / 1.5 + 1.5 * cost + extra;
                c.note = num (std::max (0.0, drop), 0) + " dB quieter gaps, " + num (cost, 1) + " dB change to the tone";
                tried.push_back ({ c, std::move (out) });
            };
            // the noise print, from the gaps themselves, in Quiet On The Set's own units
            Slot q; q.fx = "quiet"; q.job = "noise"; q.p = { { "mode", quiet::modePrint }, { "reduction", snap (need, 0.5) }, { "sensitivity", 5 }, { "smoothing", 60 } };
            {
                const int n = z.frameSize, bins = n / 2 + 1;
                Fft fft (n); std::vector<double> acc ((size_t) bins, 0.0); std::vector<std::complex<float>> x ((size_t) n);
                int used = 0;
                std::vector<int> frames = z.frames;
                std::vector<std::vector<float>> each;                              // hiss under notes: every bin's own quiet moments tell its noise
                if (z.hiss) { frames.clear(); const int hop = std::max (n / 2, (a.size() - n) / 390); for (int at = 0; at + n <= a.size(); at += hop) frames.push_back (at); each.resize ((size_t) bins); }
                for (int at : frames)
                {
                    if (++used > 400) { --used; break; }
                    for (int i = 0; i < n; ++i) { const float w = (float) std::sqrt (0.5 - 0.5 * std::cos (2 * kPi * i / n)); x[(size_t) i] = { a.l[(size_t) (at + i)] * w, a.r[(size_t) (at + i)] * w }; }
                    fft.run (x.data());
                    for (int j = 0; j < bins; ++j) { const double p = 0.25 * (std::norm (x[(size_t) j]) + std::norm (x[(size_t) ((n - j) % n)])) * 2.0 / n; acc[(size_t) j] += p; if (z.hiss) each[(size_t) j].push_back ((float) p); }
                }
                if (z.hiss)
                {
                    std::vector<double> q10 ((size_t) bins);
                    for (int j = 0; j < bins; ++j) { std::vector<double> v (each[(size_t) j].begin(), each[(size_t) j].end()); q10[(size_t) j] = percentile (std::move (v), 0.1) / (rep.stBefore.mono ? 0.105 : 0.2); }     // the 10% point of noise power, against its mean
                    std::vector<double> top; for (int j = (int) (7000 * n / a.sr); j < (int) (12000 * n / a.sr); ++j) top.push_back (q10[(size_t) j]);
                    const double cap = 1.5 * percentile (std::move (top), 0.5);      // a note that never stops is not noise
                    for (int j = 0; j < bins; ++j) { double s = 0; int c = 0; for (int i = std::max (0, j - 6); i <= std::min (bins - 1, j + 6); ++i) { s += std::min (cap, q10[(size_t) i]); ++c; } acc[(size_t) j] = s / c * std::max (1, used); }
                }
                q.printNyquist = a.sr * 0.5; q.print.resize (quiet::kGrid);
                for (int g = 0; g < quiet::kGrid; ++g)
                {
                    const double pos = (double) g / (quiet::kGrid - 1) * (bins - 1); const int j = std::min ((int) pos, bins - 2); const double t = pos - j;
                    q.print[(size_t) g] = (float) (((1 - t) * acc[(size_t) j] + t * acc[(size_t) j + 1]) / std::max (1, used));
                }
            }
            attempt ("Quiet On The Set", q, 0);
            if (! mix && o.source != srcKeys && ! z.hiss)
            {
                double pk = 0;                                                    // the gate opens just over the noise's own peaks
                for (int at : z.frames) for (int i = 0; i < z.frameSize; ++i) pk = std::max ({ pk, std::abs ((double) a.l[(size_t) (at + i)]), std::abs ((double) a.r[(size_t) (at + i)]) });
                Slot g; g.fx = "gatekeeper"; g.job = "noise";
                g.p = { { "mode", gk::expander }, { "threshold", std::clamp (snap (20 * std::log10 (pk + 1e-9) + 6, 0.5), -80.0, 0.0) }, { "ratio", 4 }, { "knee", 6 }, { "range", snap (need, 0.5) }, { "attack", o.source == srcDrums ? 0.2 : 1.5 }, { "hold", 60 }, { "release", o.source == srcDrums ? 120 : 250 } };
                attempt ("GateKeeper", g, std::clamp ((38 - z.below) / 6, 0.0, 4.0));     // the noise stays under the notes: worse the louder it is
            }
            std::sort (tried.begin(), tried.end(), [] (const auto& x, const auto& y) { return x.first.score < y.first.score; });
            for (auto& t : tried) f.tried.push_back (t.first);
            const double drop = g0 - gaps (tried[0].second);
            f.after = f.before + drop;
            if (drop > 3)
            {
                f.action = tried[0].first.slot.fx == "quiet" ? std::string (z.hiss ? "Learned the hiss from under the notes" : "Learned the noise from the gaps") + ", takes it down by up to " + num (need, 0) + " dB" : "Opens for the playing, turns the gaps down by up to " + num (need, 0) + " dB";
                settle (f, tried[0].first.slot, std::move (tried[0].second), ! mix || z.below < 45);
            }
            else { f.after = f.before; f.action = "Tried, but it didn't lower the noise enough to be worth it"; }
            rep.findings.push_back (f);
        }
        else if (! z.found && noise0.found == false && o.source != srcMix)
            rep.notes.push_back ("No clean gap in this selection, so noise couldn't be judged. Include a second where nothing plays.");
    }

    // ---- esses: GateKeeper as a ducker, keyed from the highs
    if (o.source == srcVocal)
    {
        const auto e = esses (a);
        if (e.excess > -4 && e.share > 0.004 && e.share < 0.35 && e.keyDb > -90)
        {
            Finding f; f.id = "ess"; f.title = "Sharp esses"; f.unit = "dB against the voice"; f.before = e.excess;
            f.detail = "The strong esses come within " + num (std::abs (e.excess), 0) + " dB of the voice itself.";
            const auto fr = spectra (a, 8192, 4096); const auto b = makeBands (fr, 3, 25, 17000); const auto t0 = longTerm (fr, b);
            const double want = std::clamp ((e.excess + 5) * (0.5 + 0.5 * k), 2.0, 7.0);
            Contender best; Audio bestOut; double bestDrop = 0; best.score = 1e9;
            auto body = [&] (const Audio& x) { double s = 0; int c = 0; for (size_t i = 0; i < e.on.size(); ++i) if (! e.on[i]) for (int j = 0; j < e.hop; ++j) { const size_t q = i * (size_t) e.hop + (size_t) j; s += (double) x.l[q] * x.l[q]; ++c; } return db (s / std::max (1, c)); };
            auto ess = [&] (const Audio& x) { double s = 0; int c = 0; for (size_t i = 0; i < e.on.size(); ++i) if (e.on[i]) for (int j = e.hop / 2; j < 3 * e.hop / 2; ++j) { const size_t q = i * (size_t) e.hop + (size_t) j; if (q < x.l.size()) { s += (double) x.l[q] * x.l[q]; ++c; } } return db (s / std::max (1, c)); };
            const double body0 = body (a), ess0 = ess (a);
            for (double over : { 0.0, 3.0, 6.0, 9.0, 12.0 })
            {
                Slot g; g.fx = "gatekeeper"; g.job = "ess";
                g.p = { { "mode", gk::ducker }, { "threshold", std::clamp (snap (e.keyDb + over, 0.5), -80.0, 0.0) }, { "range", snap (want, 0.5) }, { "attack", 2 }, { "hold", 0 }, { "release", 40 }, { "schpf", 2000 }, { "hysteresis", 3 }, { "knee", 3 } };
                Audio out = render (g, a);
                const double drop = ess0 - ess (out), harm = std::abs (body0 - body (out));
                const double score = std::max (0.0, want * 0.7 - drop) + 4 * std::max (0.0, harm - 0.2);
                if (score < best.score) { best.score = score; best.name = "GateKeeper"; best.slot = g; best.note = num (drop) + " dB off the esses, " + num (harm) + " dB off the rest"; bestOut = std::move (out); bestDrop = drop; }
            }
            f.tried.push_back (best);
            f.after = e.excess - bestDrop;
            if (bestDrop > 1.2 && best.score < want) { f.action = "Ducks the voice by up to " + num (want) + " dB only while an ess is sounding"; keep (f, best.slot, std::move (bestOut)); }
            else { f.after = f.before; f.action = "Tried ducking the esses, but it pulled the voice down with them. Left alone"; }
            rep.findings.push_back (f);
        }
    }

    // ---- level that jumps about: a contest between the compressors
    {
        const auto d0 = dynamics (a);
        const double want = spreadWanted (o.source, o.style);
        if (d0.spread > want + (o.source == srcMix ? 2.5 : 1.5) && a.size() > 3 * a.sr)
        {
            Finding f; f.id = "dynamics"; f.title = "Uneven level"; f.unit = "LU between loud and quiet"; f.before = d0.spread;
            f.detail = "The loud moments stand " + num (d0.spread) + " LU over the quiet ones. " + std::string (style (o.style).name) + (o.source == srcMix ? " mixes" : " tracks like this") + " usually sit nearer " + num (want, 0) + ".";
            const double goalSpread = d0.spread - (d0.spread - want) * (0.35 + 0.65 * k);
            const auto fr = spectra (a, 8192, 4096); const auto b = makeBands (fr, 3, 25, 17000); const auto t0 = longTerm (fr, b);
            const auto fav = o.source == srcMix ? style (o.style).mix : o.source == srcVocal ? style (o.style).vocal : style (o.style).inst;
            std::vector<std::pair<Contender, Audio>> tried;
            std::vector<double> reached;
            for (auto& c : compressors (o.source, o.style, d0.lufs))
            {
                double lo = c.lo, hi = c.hi, x = 0; Audio out; Dynamics d;
                for (int i = 0; i < (c.family == famRider ? 4 : 6); ++i)
                {
                    x = 0.5 * (lo + hi);
                    c.slot.p[c.key] = snap (x, 0.1);
                    out = render (c.slot, a);
                    d = dynamics (out);
                    if (std::abs (d.spread - goalSpread) < 0.25) break;
                    const bool more = d.spread > goalSpread;                    // needs more compression
                    if (more == c.rising) lo = x; else hi = x;
                }
                if (c.outKey != nullptr)
                {
                    const double up = std::clamp (snap (d0.lufs - d.lufs, 0.1), c.slot.fx == "darkone" ? -12.0 : -24.0, c.slot.fx == "darkone" ? 12.0 : 24.0);
                    c.slot.p[c.outKey] = up;                                     // the last thing in all of these effects, so there's no need to run them again
                    for (auto* ch : { &out.l, &out.r }) for (auto& x : *ch) x *= (float) lin (up);
                    d.lufs += up;
                }
                const double cost = toneChange (t0, longTerm (spectra (out, 8192, 4096), b), b.hz), miss = std::abs (d.spread - goalSpread), punch = std::max (0.0, d0.punch - d.punch - 0.5), jumpy = std::max (0.0, d.punch - d0.punch - 1.5);
                Contender t; t.name = c.name; t.slot = c.slot;
                t.score = miss + 0.8 * cost + (o.source == srcDrums ? 1.2 : 0.7) * punch + 0.5 * jumpy - (c.family == fav ? 0.7 : 0.0);
                t.note = num (d.spread) + " LU left, " + num (cost) + " dB change to the tone, " + num (std::max (0.0, d0.punch - d.punch)) + " dB less punch" + (c.family == fav ? std::string (", the usual ") + familyName (fav) + " choice for " + style (o.style).name : "");
                tried.push_back ({ t, std::move (out) }); reached.push_back (d.spread);
            }
            std::vector<int> order; for (int i = 0; i < (int) tried.size(); ++i) order.push_back (i);
            std::sort (order.begin(), order.end(), [&] (int x, int y) { return tried[(size_t) x].first.score < tried[(size_t) y].first.score; });
            for (int i : order) f.tried.push_back (tried[(size_t) i].first);
            const int pick = order[(size_t) std::clamp (o.dynPick, 0, (int) order.size() - 1)];
            f.after = reached[(size_t) pick];
            if (f.before - f.after > 0.7)
            {
                f.action = tried[(size_t) pick].first.name + " evens it out by " + num (f.before - f.after) + " LU";
                settle (f, tried[(size_t) pick].first.slot, render (tried[(size_t) pick].first.slot, a), ! mix || d0.spread > want + 6);
            }
            else { f.after = f.before; f.action = "No compressor improved this without doing harm. Left alone"; }
            rep.findings.push_back (f);
        }
    }

    // ---- a top end that isn't there can't be turned up: Spark Exciter makes a new one
    {
        const auto t = tone (a, goal);
        double cutHz = 0;
        if (src.to >= 8000)
            for (size_t i = t.hz.size(); i-- > 0;)
            {
                if (t.hz[i] > src.to) continue;
                if (t.level[i] < t.target[i] - 14) cutHz = t.hz[i]; else break;
            }
        if (cutHz > 0 && cutHz < 11000)
        {
            Finding f; f.id = "air"; f.title = "Missing top end"; f.unit = "dB under the target up there";
            auto lack = [&] (const Tone& x) { double s = 0; int c = 0; for (size_t i = 0; i < x.hz.size(); ++i) if (x.hz[i] >= cutHz && x.hz[i] <= std::min (src.to, cutHz * 2.0)) { s += x.target[i] - x.level[i]; ++c; } return s / std::max (1, c); };
            f.before = lack (t);
            f.detail = "Almost nothing is left above " + hzText (cutHz) + ". An EQ would only raise hiss there.";
            Slot s; s.fx = "spark"; s.job = "air";
            const double freq = std::clamp (snap (cutHz * 0.55, 10), 1500.0, 9000.0);
            double hp = 0;
            { LrHighPass h; h.set (freq, a.sr); std::vector<double> v; for (float x : a.l) { const double y = std::abs (h.run (x)); hp = std::max (hp, y); } }
            s.p = { { "freq", freq }, { "drive", std::clamp (snap (-20 * std::log10 (hp + 1e-6), 0.5), 0.0, 36.0) }, { "character", 45 } };
            double lo = 2, hi = 70; Audio out;
            const double goalLack = f.before - std::min (f.before - 4, 12.0) * (0.4 + 0.6 * k);
            for (int i = 0; i < 6; ++i)
            {
                const double x = 0.5 * (lo + hi);
                s.p["amount"] = snap (x, 0.5); out = render (s, a);
                const auto t2 = tone (out, goal);
                if (lack (t2) > goalLack && t2.off < t.off + 0.6) lo = x; else hi = x;
            }
            const auto t2 = tone (out, goal);
            f.after = lack (t2);
            if (f.before - f.after > 2 && t2.off < t.off + 0.6) { f.action = "New harmonics above " + hzText (freq) + ", made from what is there"; settle (f, s, std::move (out), ! mix); }
            else { f.action = "The exciter couldn't fill it without harshness. Left alone"; f.after = f.before; }
            rep.findings.push_back (f);
        }
    }

    // ---- tone against the style's curve, or the reference
    {
        auto t = tone (a, goal);
        if (t.off > 0.6)
        {
            Finding f; f.id = "tone"; f.unit = "dB outside the target"; f.before = t.off;
            size_t worst = 0;
            for (size_t i = 0; i < t.hz.size(); ++i)
                if (t.hz[i] >= src.from && t.hz[i] <= src.to && std::abs (t.error[i]) * present (t.error[i]) > std::abs (t.error[worst]) * present (t.error[worst])) worst = i;
            const double wh = t.hz[worst];
            f.title = t.error[worst] > 0 ? (wh < 140 ? "Heavy low end" : wh < 700 ? "Boxy" : wh < 2500 ? "Honky mids" : "Harsh top")
                                         : (wh < 250 ? "Thin low end" : wh < 2500 ? "Hollow mids" : "Dull");
            // finished records differ widely inside one style: only a mix far from all of them is called wrong
            const bool fault = ! mix || reference != nullptr || t.off > (style (o.style).tilt <= -0.8 ? 3.2 : 2.2);
            f.detail = "Furthest from " + std::string (reference != nullptr ? "your reference" : style (o.style).name) + " around " + hzText (t.hz[worst]) + ", " + num (std::abs (t.error[worst])) + " dB " + (t.error[worst] > 0 ? "too loud." : "too quiet.");
            std::vector<double> want (t.hz.size(), 0.0);
            for (size_t i = 0; i < t.hz.size(); ++i)
            {
                const double e = t.error[i], soft = std::max (0.0, std::abs (e) - 0.6 * tolerance (src, t.hz[i]));
                want[i] = (e > 0 ? -soft : soft) * (0.3 + 0.6 * k) * present (e);
            }
            Slot s = fitEq (t.hz, want, src.from, src.to, a.sr);
            if (! s.p.empty())
            {
                Audio out = render (s, a);
                double level = std::clamp (snap (dynamics (a).lufs - dynamics (out).lufs, 0.1), -12.0, 12.0);     // the same loudness, so it is judged by tone
                s.p["output"] = level;
                for (auto* c : { &out.l, &out.r }) for (auto& x : *c) x *= (float) lin (level);
                const auto t2 = tone (out, goal);
                f.after = t2.off;
                if (t2.off < t.off * 0.85) { f.action = eqWords (s); settle (f, s, std::move (out), fault); }
                else { f.after = f.before; f.action = "Broad EQ didn't bring it closer. Left alone"; }
            }
            else { f.after = f.before; f.action = "Too small to be worth an EQ"; }
            rep.findings.push_back (f);
        }
    }

    // ---- stereo
    if (! rep.stBefore.mono)
    {
        const auto s0 = stereo (a);
        Slot w; w.fx = "wyde"; w.job = "width"; w.p = { { "width", 100 } };
        Finding f; f.id = "width"; f.unit = "dB, sides against the middle"; f.before = s0.sideDb;
        if (s0.correlation < 0.0 && s0.sideDb > 0)
        {
            w.p["width"] = std::clamp (snap (100 * lin (-3 - s0.sideDb), 1), 20.0, 100.0);
            f.title = "Out of phase"; f.detail = "The two sides work against each other (correlation " + num (s0.correlation, 2) + "), so it would thin out in mono.";
            f.action = "Width down to " + num (w.p["width"], 0) + "%";
        }
        else if (s0.lowSideDb > -12)
        {
            w.p["bass"] = 120; f.title = "Wide low end"; f.unit = "dB, low sides against the middle"; f.before = s0.lowSideDb;
            f.detail = "The bass under 120 Hz is spread between the speakers."; f.action = "Lows under 120 Hz moved to the middle";
        }
        else if (o.source == srcMix && s0.sideDb < -17)
        {
            w.p["width"] = snap (100 + 45 * k, 1); w.p["bass"] = 120;
            f.title = "Narrow image"; f.detail = "The sides are " + num (-s0.sideDb, 0) + " dB under the middle."; f.action = "Width up to " + num (w.p["width"], 0) + "%, lows kept in the middle";
        }
        if (! f.title.empty())
        {
            Audio out = render (w, a);
            const auto s1 = stereo (out);
            f.after = f.title == "Wide low end" ? s1.lowSideDb : s1.sideDb;
            const bool wrong = f.title == "Out of phase" || (f.title == "Wide low end" && (! mix || s0.lowSideDb > -3));
            settle (f, w, std::move (out), wrong);
            rep.findings.push_back (f);
        }
    }

    // ---- the style's finish
    if (o.finish)
    {
        const double before = dynamics (a).lufs;
        for (int i = 0; i < 2; ++i)
        {
            Slot s = i == 0 ? colourSlot (o.style, o.source, before) : spaceSlot (o.style, o.source);
            if (i == 0 && style (o.style).drive == 0 && style (o.style).tubeDrive10 == 0) continue;
            if (i == 1 && s.p["mix"] < 0.01) continue;
            Audio out = render (s, a);
            const double g = std::clamp (snap (before - dynamics (out).lufs, 0.1), -12.0, 12.0);
            s.p["output"] = g;
            for (auto* c : { &out.l, &out.r }) for (auto& x : *c) x *= (float) lin (g);
            Finding f; f.id = i == 0 ? "colour" : "space"; f.title = std::string (style (o.style).name) + (i == 0 ? " colour" : " space");
            f.detail = i == 0 ? "Part of the style, not a correction." : style (o.style).sound;
            f.action = i == 0 ? (s.fx == "bulbs" ? "Tube warmth, driven to suit this recording's level" : "Tape, driven to suit this recording's level")
                              : std::string (ufx::machines()[(size_t) style (o.style).verb].name) + ", " + num (s.p["decay"]) + " s, " + num (s.p["mix"] * 100, 0) + "% wet";
            keep (f, s, std::move (out));
            rep.findings.push_back (f);
        }
    }

    // ---- level and balance, last
    {
        const auto d = dynamics (a);
        const double balance = rep.stBefore.mono ? 0 : stereo (a).balanceDb;
        const double want = o.source == srcMix ? rep.dynBefore.lufs : -18.0;      // single tracks go to the usual working level
        auto place = [&] (double pan, const char* title, const std::string& detail, bool fault)
        {
            double now = d.lufs;
            if (pan != 0) { Audio t = a; const float gl = (float) (pan > 0 ? 1 - pan : 1), gr = (float) (pan < 0 ? 1 + pan : 1); for (auto& x : t.l) x *= gl; for (auto& x : t.r) x *= gr; now = dynamics (t).lufs; }
            const double up = snap (std::clamp (want - now, -24.0, 24.0), 0.1);
            Slot s; s.fx = "steward"; s.job = "level"; s.p = { { "auto", 0 }, { "manual", up }, { "limiter", 1 }, { "ceiling", -1 } }; s.pan = pan;
            Audio out = render (s, a);
            Finding f; f.id = pan != 0 ? "balance" : "level"; f.title = title; f.detail = detail;
            f.unit = pan != 0 ? "dB between the sides" : "LUFS"; f.before = pan != 0 ? std::abs (balance) : rep.dynBefore.lufs; f.after = pan != 0 ? std::abs (stereo (out).balanceDb) : dynamics (out).lufs;
            f.action = std::string (pan != 0 ? "Balance corrected, " : "") + (up >= 0 ? "+" : "") + num (up) + " dB, peaks held at -1 dBFS";
            settle (f, s, std::move (out), fault);
            rep.findings.push_back (f);
        };
        // the same music, only louder on one side, is a fault. Different music on the two sides may be the arrangement.
        const bool lean = mix && std::abs (balance) > 1.2, wrong = lean && stereo (a).correlation > 0.8 && std::abs (balance) > 2;
        if (lean) place (snap (std::clamp (balance > 0 ? 1 - lin (-balance) : lin (balance) - 1, -0.7, 0.7), 0.001), balance > 0 ? "Leans to the left" : "Leans to the right",
                         "One side is " + num (std::abs (balance)) + " dB louder" + (wrong ? "." : ", though the two sides also play different things, so it may be meant that way."), wrong);
        bool changed = false; for (const auto& s : rep.chain) changed = changed || s.on;
        const double up = want - d.lufs;
        if (! wrong && (std::abs (up) > 1.0 || (d.peakDb + up > -1.0 && (changed || ! mix))))
            place (0, std::abs (rep.dynBefore.lufs - want) > 1 ? (rep.dynBefore.lufs < want ? "Low level" : "Hot level") : "Level", mix ? "Kept as loud as it was, so you can compare fairly." : "Set to -18 LUFS, a comfortable level for mixing.", true);
    }

    const auto t = tone (a, goal);
    rep.toneAfter = t.level;
    rep.dynAfter = dynamics (a);
    rep.stAfter = stereo (a);
    if (noise0.found) { rep.noiseBefore = -noise0.below; const auto z = levelIn (a, noise0.frames, noise0.frameSize); double p = 0; for (int i = 0; i < a.size(); ++i) p += 0.5 * ((double) a.l[(size_t) i] * a.l[(size_t) i] + (double) a.r[(size_t) i] * a.r[(size_t) i]); rep.noiseAfter = z - db (p / a.size()); }
    bool any = false; for (const auto& s : rep.chain) any = any || s.on;
    if (! any) rep.notes.push_back (rep.chain.empty() ? "Nothing here needs correcting for this style." : "Nothing is broken here. The suggestions are matters of taste, and they are switched off.");
    return rep;
}

// ------------------------------------------------------------------ a style's ready-made chain, without any audio (made for -18 LUFS)
inline std::vector<Slot> styleTemplate (int src, int sty)
{
    std::vector<Slot> c;
    const auto& S = source (src); const auto& y = style (sty);
    {
        std::vector<double> hz, want;
        for (int i = 0; i < 29; ++i) { hz.push_back (25 * std::pow (2.0, i / 3.0)); want.push_back (0.6 * (targetAt (src, sty, hz.back()) - targetAt (src, 0, hz.back()))); }
        Slot e; e.fx = "ufeq"; e.job = "tone";
        addBand (e, ufeq::highPass, S.highPass, 0, 0.71, 2);
        const auto fit = fitEq (hz, want, S.from, S.to, 48000);
        for (int i = 0; i < ufeq::kNumBands; ++i) { const auto b = eqBand (fit, i); if (b.on) addBand (e, b.type, b.freq, b.gainDb, b.q); }
        if (src == srcVocal) addBand (e, ufeq::bell, 3200, 1.5, 0.9);
        if (src == srcElectric || src == srcAcoustic) addBand (e, ufeq::bell, 300, -1.5, 1.0);
        c.push_back (e);
    }
    {
        const auto fav = src == srcMix ? y.mix : src == srcVocal ? y.vocal : y.inst;
        auto list = compressors (src, sty, -18);
        const Candidate* pick = nullptr;
        for (const auto& k : list) if (k.family == fav && pick == nullptr) pick = &k;
        if (pick == nullptr && fav == famTube) for (const auto& k : list) if (k.family == famBridge || k.family == famOpto) { pick = &k; break; }
        if (pick != nullptr)
        {
            Slot s = pick->slot;
            // about 3 dB of gain reduction on the loud moments of a -18 LUFS track, 2 dB on a mix
            if (s.fx == "uf76") { s.p["input"] = 3; s.p["output"] = 0; }
            else if (s.fx == "steward") s.p["range"] = 4;
            else { s.p[pick->key] = src == srcMix ? -16 : s.fx == "commander" ? -14 : -17; s.p[pick->outKey] = src == srcMix ? 1 : 2; }
            c.push_back (s);
        }
    }
    if (y.drive != 0 || y.tubeDrive10 != 0) c.push_back (colourSlot (sty, src, -18));
    if (auto s = spaceSlot (sty, src); s.p["mix"] >= 0.01) c.push_back (s);
    Slot l; l.fx = "steward"; l.job = "level"; l.p = { { "auto", 0 }, { "manual", 0 }, { "limiter", 1 }, { "ceiling", -1 } };
    c.push_back (l);
    return c;
}
}
