#pragma once
// TheRemedy, part 2: The Workshop's own effects, run offline (JUCE-free).
//
// A slot here is what a slot in a Workshop rig is: an effect id and its host parameters by id. render() feeds them to the
// same DSP headers the plugins are built from, so what is measured and heard here is what The Workshop will do.
#include "Measure.h"
#include <map>
#include <memory>
#if defined (__SSE2__) || defined (_M_X64)
 #include <immintrin.h>
 #define REMEDY_SSE 1
#endif
#include "quiet/dsp/QuietDsp.h"
#include "gatekeeper/dsp/GateDsp.h"
#include "ufeq/dsp/UfeqDsp.h"
#include "commander/dsp/CommanderDsp.h"
#include "uf76/dsp/OpticalComp.h"
#include "thedarkone/dsp/DarkDsp.h"
#include "dynamo/dsp/DynamoEngine.h"
#include "wyde/dsp/WydeDsp.h"
#include "steward/dsp/LevelRider.h"
#include "bulbs/dsp/BulbsDsp.h"
#include "oxyde/dsp/OxydeDsp.h"
#include "ultimatefx/dsp/UltimateEngine.h"
#include "spark/Adaa.h"
#if __has_include("dynamo/dsp/Adaa.h")
 #define REMEDY_SPLIT 1          // the effects after the second round against aliasing (December 2026)
#endif

namespace remedy
{
struct Slot
{
    std::string fx;                                 // the effect's id in The Workshop
    std::string job;                                // what it is there for: "noise", "cleanup", "tone" ...
    std::map<std::string, double> p;                // host parameters, only those that differ from the plugin's defaults
    double pan = 0;                                 // the slot's own balance in The Workshop
    bool on = true;
    double printNyquist = 0;                        // Quiet On The Set's learned noise
    std::vector<float> print;
    double get (const char* id, double def) const { auto it = p.find (id); return it != p.end() ? it->second : def; }
};

inline const char* fxName (const std::string& id)
{
    static const std::map<std::string, const char*> n {
        { "quiet", "Quiet On The Set" }, { "gatekeeper", "GateKeeper" }, { "ufeq", "The Scalpel" }, { "commander", "TheCommander" }, { "uf76", "The Black and Blue" },
        { "darkone", "TheDarkOne" }, { "dynamo", "TheDynamo" }, { "wyde", "TheWyde" }, { "steward", "The Steward" }, { "spark", "Spark Exciter" },
        { "bulbs", "TheBulbs" }, { "oxyde", "Oxyde" }, { "ultimatefx", "UltimateFX" } };
    auto it = n.find (id);
    return it != n.end() ? it->second : "";
}

inline ufeq::Band eqBand (const Slot& s, int i)
{
    const std::string b = "b" + std::to_string (i + 1);
    ufeq::Band k;
    k.on = s.get ((b + "on").c_str(), 0) > 0.5;       k.type = (int) s.get ((b + "type").c_str(), 0);
    k.freq = s.get ((b + "freq").c_str(), ufeq::defaultFreq (i)); k.gainDb = s.get ((b + "gain").c_str(), 0);
    k.q = s.get ((b + "q").c_str(), 1);               k.slope = (int) s.get ((b + "slope").c_str(), 1);
    k.channel = (int) s.get ((b + "chan").c_str(), 0);
    return k;
}
inline int addBand (Slot& s, int type, double hz, double gain, double q, int slope = 1, int chan = 0)
{
    int i = 0;
    while (i < ufeq::kNumBands && s.p.count ("b" + std::to_string (i + 1) + "on")) ++i;
    if (i >= ufeq::kNumBands) return -1;
    const std::string b = "b" + std::to_string (i + 1);
    s.p[b + "on"] = 1; s.p[b + "type"] = type; s.p[b + "freq"] = std::round (hz * 10) / 10; s.p[b + "gain"] = std::round (gain * 10) / 10;
    s.p[b + "q"] = std::round (q * 100) / 100; s.p[b + "slope"] = slope; s.p[b + "chan"] = chan;
    return i;
}

// Spark Exciter keeps its signal path in its plugin class, on JUCE's Linkwitz-Riley filter. The same path without JUCE:
struct LrHighPass
{
    double g = 0, h = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0;
    void set (double fc, double fs) { g = std::tan (kPi * fc / fs); h = 1.0 / (1.0 + std::sqrt (2.0) * g + g * g); }
    double run (double x)
    {
        const double R2 = std::sqrt (2.0);
        double y = (x - (R2 + g) * s1 - s2) * h, b = g * y + s1; s1 = g * y + b; double l = g * b + s2; s2 = g * b + l;
        double y2 = (y - (R2 + g) * s3 - s4) * h, b2 = g * y2 + s3; s3 = g * y2 + b2; double l2 = g * b2 + s4; s4 = g * b2 + l2;
        return y2;
    }
};

struct SparkCurve
{
    double b = 0, tb = 0;
    void set (double bias) { b = bias; tb = std::tanh (bias); }
    double f (double x) const { return std::tanh (x + b) - tb; }
    double F1 (double x) const { return ufx::adaa::logCosh (x + b) - tb * x; }
    double F2 (double x) const { return ufx::adaa::logCoshIntegral (x + b) - 0.5 * tb * x * x; }
};

inline void renderSpark (const Slot& s, Audio& a)
{
    const double freq = std::min (s.get ("freq", 3000), a.sr * 0.45), drive = lin (s.get ("drive", 12)), amount = s.get ("amount", 30) * 0.01, out = lin (s.get ("output", 0));
    const double b = s.get ("character", 35) * 0.01 * 0.9, tb = std::tanh (b), norm = 1.0 / (1.0 - tb * tb);
    for (auto* ch : { &a.l, &a.r })
    {
        LrHighPass in, back; in.set (freq, a.sr); back.set (freq, a.sr);
       #if REMEDY_SPLIT
        ufx::adaa::SplitShaper<SparkCurve> sat; sat.curve.set (b); sat.prepare (a.sr, 8000.0, 1.0 + std::abs (tb));
       #else
        ufx::adaa::Shaper<SparkCurve> sat; sat.curve.set (b); sat.reset();
       #endif
        ufx::adaa::LinearMatch dry; dry.reset();
        for (auto& x : *ch)
        {
            const double w = back.run (sat.process (in.run (x) * drive) * norm);
            x = (float) ((dry.process (x) + w * amount) * out);
        }
    }
}

inline void setDynamo (dynamo::Processor& e, const Slot& s)
{
    e.style = (int) s.get ("style", 9); e.mode = (int) s.get ("mode", 0);
    auto f = [&] (std::atomic<float>& v, const char* id, double def) { v = (float) s.get (id, def); };
    f (e.inputDb, "input", 0); f (e.thresholdDb, "threshold", -18); f (e.ratio, "ratio", 4); f (e.attackMs, "attack", 10); f (e.releaseMs, "release", 250);
    f (e.outputDb, "output", 0); f (e.mix, "mix", 1); f (e.character, "character", 0.5); f (e.scHpfHz, "schpf", 0); f (e.link, "link", 1);
    f (e.rangeDb, "range", 40); f (e.holdMs, "hold", 50); f (e.attackAmt, "attackamt", 0); f (e.sustainAmt, "sustainamt", 0); f (e.makeupDb, "makeup", 0);
    e.autoRelease = s.get ("autorelease", 0) > 0.5;
}

// moves the audio earlier by the effect's delay, as a host does
inline void unlag (Audio& a, int lag)
{
    if (lag <= 0) return;
    for (auto* c : { &a.l, &a.r }) { c->erase (c->begin(), c->begin() + std::min ((long) lag, (long) c->size())); }
}

// filters that ring out into silence would crawl through denormal numbers; a plugin host switches them off too
struct NoDenormals
{
   #if REMEDY_SSE
    const unsigned was = _mm_getcsr();
    NoDenormals() { _mm_setcsr (was | 0x8040u); }
    ~NoDenormals() { _mm_setcsr (was); }
   #endif
};

inline Audio render (const Slot& s, Audio a)
{
    [[maybe_unused]] const NoDenormals quick;
    if (! s.on) return a;
    const int n0 = a.size();
    const double sr = a.sr;
    int lag = 0;
    auto pad = [&] (int extra) { a.l.resize ((size_t) (n0 + extra), 0.0f); a.r.resize ((size_t) (n0 + extra), 0.0f); lag = extra; };
    constexpr int block = 512;

    if (s.fx == "quiet")
    {
        auto d = std::make_unique<quiet::Denoiser>();
        d->prepare (sr);
        if (s.printNyquist > 0) { quiet::NoisePrint np; np.nyquist = s.printNyquist; np.power = s.print; d->setPrint (np); }
        quiet::Params p;
        p.mode = (int) s.get ("mode", quiet::modeBoth); p.reductionDb = s.get ("reduction", 18); p.sensitivityDb = s.get ("sensitivity", 6);
        p.releaseMs = s.get ("release", 150); p.smoothing = s.get ("smoothing", 50) / 100; p.lowHz = s.get ("low", 20); p.highHz = s.get ("high", 20000);
        p.mix = s.get ("mix", 100) / 100; p.outputDb = s.get ("output", 0); p.link = s.get ("link", 1) > 0.5;
        d->update (p);
        pad (d->latencySamples());
        for (int i = 0; i < a.size(); ++i) d->process (a.l[(size_t) i], a.r[(size_t) i]);
    }
    else if (s.fx == "gatekeeper")
    {
        gk::Gate g; gk::Params p;
        p.mode = (int) s.get ("mode", 0); p.thresholdDb = s.get ("threshold", -40); p.hysteresisDb = s.get ("hysteresis", 4); p.rangeDb = s.get ("range", 100);
        p.ratio = s.get ("ratio", 4); p.kneeDb = s.get ("knee", 0); p.attackMs = s.get ("attack", 1); p.holdMs = s.get ("hold", 20); p.releaseMs = s.get ("release", 120);
        p.lookaheadMs = s.get ("lookahead", 0); p.scGainDb = s.get ("scgain", 0); p.scHpfHz = s.get ("schpf", 20); p.scLpfHz = s.get ("sclpf", 20000);
        p.link = s.get ("link", 100) / 100; p.mix = s.get ("mix", 100) / 100; p.outputDb = s.get ("output", 0);
        g.update (p); g.prepare (sr);
        pad (g.latencySamples());
        for (int i = 0; i < a.size(); ++i) { float& l = a.l[(size_t) i]; float& r = a.r[(size_t) i]; g.process (l, r, l, r); }
    }
    else if (s.fx == "ufeq")
    {
        auto eq = std::make_unique<ufeq::Equalizer>();
        eq->prepare (sr);
        for (int i = 0; i < ufeq::kNumBands; ++i) eq->setBand (i, eqBand (s, i));
        eq->doneUpdating();
        const float g = (float) lin (s.get ("output", 0));
        for (int i = 0; i < n0; ++i) { float& l = a.l[(size_t) i]; float& r = a.r[(size_t) i]; eq->process (l, r); l *= g; r *= g; }
    }
    else if (s.fx == "commander")
    {
        cmdr::Compander c; cmdr::Params p;
        p.mode = (int) s.get ("mode", 0); p.ratio = (int) s.get ("ratio", 1); p.inputDb = s.get ("input", 0); p.thresholdDb = s.get ("threshold", -18);
        p.attackMs = s.get ("attack", 0.2); p.releaseMs = s.get ("release", 250); p.outputDb = s.get ("output", 0); p.colour = s.get ("colour", 35) / 100;
        p.mix = s.get ("mix", 100) / 100; p.expThresholdDb = s.get ("expthr", -50); p.expRatio = s.get ("expratio", 2); p.expRangeDb = s.get ("exprange", 40);
        p.scHpfHz = s.get ("schpf", 20); p.link = s.get ("link", 1) > 0.5;
        c.prepare (sr); c.update (p);
        for (int i = 0; i < n0; ++i) c.process (a.l[(size_t) i], a.r[(size_t) i]);
    }
    else if (s.fx == "uf76")
    {
        uf76::OpticalCompressor c; uf76::Params p;
        p.active = true; p.link = s.get ("link", 1) > 0.5; p.inputDb = s.get ("input", 6); p.outputDb = s.get ("output", 0); p.attack = s.get ("attack", 0.5);
        p.release = s.get ("release", 0.5); p.ratioIndex = (int) s.get ("ratio", 0); p.color = s.get ("color", 0.3);
        c.setTarget (p); c.prepare (sr);
        for (int i = 0; i < n0; ++i) { double x[2] { a.l[(size_t) i], a.r[(size_t) i] }; c.processFrame (x, 2); a.l[(size_t) i] = (float) x[0]; a.r[(size_t) i] = (float) x[1]; }
    }
    else if (s.fx == "darkone")
    {
        dark::Compressor c; dark::Settings p;
        p.optoOn = s.get ("optoOn", 1) > 0.5; p.optoThresholdDb = s.get ("optoThr", -18); p.optoGainDb = s.get ("optoGain", 0); p.discreteOn = s.get ("discOn", 1) > 0.5;
        p.discreteThresholdDb = s.get ("discThr", -12); p.ratio = (int) s.get ("ratio", 1); p.attack = (int) s.get ("attack", 3); p.recover = (int) s.get ("recover", 5);
        p.discreteGainDb = s.get ("discGain", 0); p.dualMono = s.get ("mode", 0) > 0.5; p.sidechainHpf = (int) s.get ("schpf", 0); p.transformer = (int) s.get ("xfmr", 0);
        p.inputDb = s.get ("input", 0); p.outputDb = s.get ("output", 0); p.mix = s.get ("mix", 100) / 100;
        c.prepare (sr); c.setSettings (p);
        double l[block], r[block];
        for (int at = 0; at < n0; at += block)
        {
            const int m = std::min (block, n0 - at);
            for (int i = 0; i < m; ++i) { l[i] = a.l[(size_t) (at + i)]; r[i] = a.r[(size_t) (at + i)]; }
            c.process (l, r, m);
            for (int i = 0; i < m; ++i) { a.l[(size_t) (at + i)] = (float) l[i]; a.r[(size_t) (at + i)] = (float) r[i]; }
        }
    }
    else if (s.fx == "dynamo")
    {
        dynamo::Processor e; e.prepare (sr); setDynamo (e, s);
        for (int at = 0; at < n0; at += block) e.process (a.l.data() + at, a.r.data() + at, std::min (block, n0 - at));
    }
    else if (s.fx == "wyde")
    {
        wyde::Widener w; w.prepare (sr); wyde::Params p;
        p.width = s.get ("width", 140); p.midDb = s.get ("mid", 0); p.sideDb = s.get ("side", 0); p.bassMonoHz = s.get ("bass", 20); p.airDb = s.get ("air", 0);
        p.spread = s.get ("spread", 0); p.outDb = s.get ("output", 0);
        w.update (p);
        for (int i = 0; i < n0; ++i) w.processSample (a.l[(size_t) i], a.r[(size_t) i]);
    }
    else if (s.fx == "steward")
    {
        static const double refs[] { -24, -20, -18, -16, -14 };
        steward::LevelRider c; steward::Params p;
        p.active = true; p.autoLevel = s.get ("auto", 1) > 0.5; p.limiter = s.get ("limiter", 1) > 0.5; p.targetVu = s.get ("target", 0); p.refDbfs = refs[std::clamp ((int) s.get ("ref", 2), 0, 4)];
        p.speed = s.get ("speed", 0.5); p.rangeDb = s.get ("range", 12); p.manualDb = s.get ("manual", 0); p.ceilingDb = s.get ("ceiling", -1); p.gateLufs = s.get ("gate", -50);
        c.setTarget (p); c.prepare (sr);
        pad (c.getLatencySamples());
        for (int i = 0; i < a.size(); ++i) { double x[2] { a.l[(size_t) i], a.r[(size_t) i] }; c.processFrame (x, 2); a.l[(size_t) i] = (float) x[0]; a.r[(size_t) i] = (float) x[1]; }
    }
    else if (s.fx == "spark") renderSpark (s, a);
    else if (s.fx == "bulbs")
    {
        bulbs::Params p;
        p.tube = (int) s.get ("tube", 2); p.pentode = s.get ("mode", 0) > 0.5; p.drive = s.get ("drive", 3); p.bias = s.get ("bias", 0);
        const double hpHz = s.get ("hp", 20), lpHz = s.get ("lp", 20000), mix = s.get ("mix", 100) / 100, out = lin (s.get ("output", 0));
        auto table = std::make_unique<bulbs::CurveTable>();
        const auto op = bulbs::makeOperating (p);
        for (auto* ch : { &a.l, &a.r })
        {
            bulbs::Stage st; st.prepare (sr); st.reset(); st.setCurve (table.get());
            if (ch == &a.l) table->update (op);
            st.curveChanged();
            decltype (bulbs::highPass (sr, hpHz)) k = bulbs::highPass (sr, hpHz);
            bulbs::Biquad hp; hp.k = k;
            bulbs::PostFilter post; post.set (sr, p.tube, lpHz);
            ufx::adaa::LinearMatch dry, dry2; dry.reset(); dry2.reset();
            for (auto& x : *ch)
            {
                double d = dry.process (x);
               #if REMEDY_SPLIT
                d = dry2.process (d);
               #endif
                const double h = hpHz > 21 ? hp.process (x) : (double) x;
                x = (float) ((d * (1 - mix) + post.process (st.process (h, op)) * mix) * out);
            }
        }
    }
    else if (s.fx == "oxyde")
    {
        auto t = std::make_unique<oxyde::Tape>(); oxyde::Params p;
        p.machine = (int) s.get ("machine", 0); p.speed = (int) s.get ("speed", 2); p.driveDb = s.get ("drive", 0); p.bias = s.get ("bias", 50) / 100; p.bump = s.get ("bump", 100) / 100;
        p.wow = s.get ("wow", 100) / 100; p.flutter = s.get ("flutter", 100) / 100; p.hiss = s.get ("hiss", 0) / 100; p.outputDb = s.get ("output", 0); p.mix = s.get ("mix", 100) / 100;
        p.autoGain = s.get ("autogain", 1) > 0.5;
        t->prepare (sr); t->update (p);
        pad (t->latencySamples());
        for (int i = 0; i < a.size(); ++i) t->process (a.l[(size_t) i], a.r[(size_t) i]);
    }
    else if (s.fx == "ultimatefx")
    {
        auto e = std::make_unique<ufx::Processor>();
        for (int i = 0; i < ufx::kParams; ++i) { const auto& pi = ufx::paramInfo()[(size_t) i]; if (s.p.count (pi.id)) e->set (i, (float) s.p.at (pi.id)); }
        e->prepare (sr);
        for (int at = 0; at < n0; at += block) e->process (a.l.data() + at, a.r.data() + at, std::min (block, n0 - at));
    }

    unlag (a, lag);
    if (s.pan != 0)
    {
        const float gl = (float) (s.pan > 0 ? 1 - s.pan : 1), gr = (float) (s.pan < 0 ? 1 + s.pan : 1);
        for (auto& x : a.l) x *= gl;
        for (auto& x : a.r) x *= gr;
    }
    return a;
}
}
