#pragma once
// TheRemedy, part 1: measuring a piece of audio (JUCE-free, header only).
//
// Everything the chain maker decides on is a number measured here, and the same functions measure the result again after
// every correction, so a plugin only stays in the chain if it can be shown to have helped.
#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

namespace remedy
{
constexpr double kPi = 3.14159265358979323846;
inline double db (double power)  { return 10.0 * std::log10 (power + 1e-15); }
inline double lin (double decibels) { return std::pow (10.0, decibels / 20.0); }

struct Audio
{
    std::vector<float> l, r;
    double sr = 48000.0;
    int size() const { return (int) l.size(); }
};

inline double percentile (std::vector<double> v, double p)
{
    if (v.empty()) return -150.0;
    const size_t k = (size_t) std::lround (std::clamp (p, 0.0, 1.0) * (double) (v.size() - 1));
    std::nth_element (v.begin(), v.begin() + (long) k, v.end());
    return v[k];
}

// ------------------------------------------------------------------ FFT
class Fft
{
public:
    explicit Fft (int n) : size (n), tw ((size_t) n / 2), rev ((size_t) n)
    {
        for (int i = 0; i < n / 2; ++i) tw[(size_t) i] = std::polar (1.0f, (float) (-2.0 * kPi * i / n));
        for (int i = 1, j = 0; i < n; ++i) { int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; rev[(size_t) i] = j; }
    }
    void run (std::complex<float>* x) const
    {
        for (int i = 0; i < size; ++i) if (i < rev[(size_t) i]) std::swap (x[i], x[rev[(size_t) i]]);
        for (int len = 2; len <= size; len <<= 1)
            for (int i = 0, half = len / 2, step = size / len; i < size; i += len)
                for (int j = 0; j < half; ++j)
                {
                    const auto w = tw[(size_t) (j * step)], b = x[i + j + half];
                    const std::complex<float> v { b.real() * w.real() - b.imag() * w.imag(), b.real() * w.imag() + b.imag() * w.real() };
                    x[i + j + half] = x[i + j] - v;
                    x[i + j] += v;
                }
    }
    const int size;
private:
    std::vector<std::complex<float>> tw;
    std::vector<int> rev;
};

// Mean power of the two channels in every bin, frame by frame (Hann). A sine of amplitude 1 sums to 0.5 over its bins.
// The two channels go through one complex FFT.
struct Frames
{
    int n = 0, hop = 0, bins = 0, count = 0;
    double sr = 48000.0;
    std::vector<float> p;          // count x bins
    const float* frame (int f) const { return p.data() + (size_t) f * (size_t) bins; }
    double hz (int k) const { return k * sr / n; }
};

inline Frames spectra (const Audio& a, int n, int hop)
{
    Frames s;
    s.n = n; s.hop = hop; s.bins = n / 2 + 1; s.sr = a.sr;
    s.count = a.size() >= n ? 1 + (a.size() - n) / hop : 0;
    s.p.resize ((size_t) s.count * (size_t) s.bins);
    const Fft fft (n);
    std::vector<float> w ((size_t) n);
    for (int i = 0; i < n; ++i) w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / n));
    std::vector<std::complex<float>> x ((size_t) n);
    const float scale = (float) (2.0 / ((double) n * n * 0.375));   // so that the sum over the bins is the mean square
    for (int f = 0; f < s.count; ++f)
    {
        const size_t at = (size_t) f * (size_t) hop;
        for (size_t i = 0; i < (size_t) n; ++i) x[i] = { a.l[at + i] * w[i], a.r[at + i] * w[i] };
        fft.run (x.data());
        float* out = s.p.data() + (size_t) f * (size_t) s.bins;
        // |L|^2 + |R|^2 = (|X(k)|^2 + |X(n-k)|^2) / 2, and the mean of the channels is half of that
        for (int k = 0; k < s.bins; ++k) out[k] = 0.25f * scale * (std::norm (x[(size_t) k]) + std::norm (x[(size_t) ((n - k) % n)]));
    }
    return s;
}

// ------------------------------------------------------------------ frequency bands
struct Bands
{
    std::vector<double> hz;
    std::vector<int> lo, hi;       // bins lo .. hi-1
    double perOctave = 3;
    int size() const { return (int) hz.size(); }
};

inline Bands makeBands (const Frames& f, double perOctave, double from, double to)
{
    Bands b;
    b.perOctave = perOctave;
    to = std::min (to, f.sr * 0.46);
    for (int i = 0;; ++i)
    {
        const double c = from * std::pow (2.0, i / perOctave);
        if (c > to) break;
        const double h = std::pow (2.0, 0.5 / perOctave), bin = f.sr / f.n;
        int lo = (int) std::lround (c / h / bin), hi = (int) std::lround (c * h / bin);
        if (hi <= lo) hi = lo + 1;
        b.hz.push_back (c); b.lo.push_back (std::max (1, lo)); b.hi.push_back (std::min (f.bins, std::max (hi, 2)));
    }
    return b;
}

inline double bandPower (const float* bins, const Bands& b, int i)
{
    double s = 0;
    for (int k = b.lo[(size_t) i]; k < b.hi[(size_t) i]; ++k) s += bins[k];
    // bands narrower than a bin or two are rounded to whole bins: scale to the width they should have
    return s;
}

// ------------------------------------------------------------------ loudness (ITU-R BS.1770) and dynamics
struct KFilter
{
    double b[2][3], a[2][2], z[2][2] {};
    explicit KFilter (double fs)
    {
        {
            const double K = std::tan (kPi * 1681.974450955533 / fs), Q = 0.7071752369554196, Vh = std::pow (10.0, 3.999843853973347 / 20.0), Vb = std::pow (Vh, 0.4996667741545416), a0 = 1 + K / Q + K * K;
            b[0][0] = (Vh + Vb * K / Q + K * K) / a0; b[0][1] = 2 * (K * K - Vh) / a0; b[0][2] = (Vh - Vb * K / Q + K * K) / a0;
            a[0][0] = 2 * (K * K - 1) / a0; a[0][1] = (1 - K / Q + K * K) / a0;
        }
        const double K = std::tan (kPi * 38.13547087602444 / fs), Q = 0.5003270373238773, a0 = 1 + K / Q + K * K;
        b[1][0] = 1; b[1][1] = -2; b[1][2] = 1; a[1][0] = 2 * (K * K - 1) / a0; a[1][1] = (1 - K / Q + K * K) / a0;
    }
    double run (double x)
    {
        for (int s = 0; s < 2; ++s)
        {
            const double y = b[s][0] * x + z[s][0];
            z[s][0] = b[s][1] * x - a[s][0] * y + z[s][1];
            z[s][1] = b[s][2] * x - a[s][1] * y;
            x = y;
        }
        return x;
    }
};

struct Dynamics
{
    double lufs = -150;            // gated loudness
    double spread = 0;             // LU between the loud moments and the quiet ones (95th to 15th percentile of 0.4 s blocks)
    double peakDb = -150;
    double crest = 0;              // peak against the gated loudness
    double punch = 0;              // how far the 5 ms peaks stand over the 0.4 s level (median), what compression takes away
};

inline Dynamics dynamics (const Audio& a)
{
    Dynamics d;
    const int n = a.size(), step = std::max (1, (int) (a.sr * 0.1)), tiny = std::max (1, (int) (a.sr * 0.005));
    KFilter kl (a.sr), kr (a.sr);
    std::vector<double> tenth, top;
    double acc = 0, peak = 0, cur = 0, best = 0;
    int inTiny = 0;
    for (int i = 0; i < n; ++i)
    {
        const double l = kl.run (a.l[(size_t) i]), r = kr.run (a.r[(size_t) i]);
        acc += l * l + r * r;
        cur += l * l + r * r;
        peak = std::max ({ peak, std::abs ((double) a.l[(size_t) i]), std::abs ((double) a.r[(size_t) i]) });
        if (++inTiny == tiny) { best = std::max (best, cur / tiny); cur = 0; inTiny = 0; }
        if ((i + 1) % step == 0) { tenth.push_back (acc / step); top.push_back (best); acc = 0; best = 0; }
    }
    d.peakDb = 20.0 * std::log10 (peak + 1e-9);
    std::vector<double> blocks, punches;
    for (size_t i = 0; i + 4 <= tenth.size(); ++i)
    {
        const double p = 0.25 * (tenth[i] + tenth[i + 1] + tenth[i + 2] + tenth[i + 3]);
        blocks.push_back (p);
        punches.push_back (db (std::max ({ top[i], top[i + 1], top[i + 2], top[i + 3] })) - db (p));
    }
    auto gated = [&] (double gate) { double s = 0; int c = 0; for (double p : blocks) if (-0.691 + db (p) > gate) { s += p; ++c; } return c > 0 ? -0.691 + db (s / c) : -150.0; };
    const double first = gated (-70.0);
    d.lufs = gated (first - 10.0);
    std::vector<double> loud, pun;
    for (size_t i = 0; i < blocks.size(); ++i) if (-0.691 + db (blocks[i]) > d.lufs - 18.0) { loud.push_back (db (blocks[i])); pun.push_back (punches[i]); }
    if (loud.size() >= 5) { d.spread = percentile (loud, 0.95) - percentile (loud, 0.15); d.punch = percentile (pun, 0.5); }
    d.crest = d.peakDb - d.lufs;
    return d;
}

// ------------------------------------------------------------------ tone: the long-term spectrum of the parts that play
inline std::vector<double> longTerm (const Frames& f, const Bands& b)
{
    std::vector<double> level ((size_t) f.count);
    double mean = 0;
    for (int i = 0; i < f.count; ++i) { double s = 0; for (int k = 1; k < f.bins; ++k) s += f.frame (i)[k]; level[(size_t) i] = s; mean += s / std::max (1, f.count); }
    std::vector<double> out ((size_t) b.size(), 0.0);
    int used = 0;
    for (int i = 0; i < f.count; ++i)
    {
        if (level[(size_t) i] < mean * 0.03) continue;            // 15 dB under the average: a gap
        ++used;
        for (int k = 0; k < b.size(); ++k) out[(size_t) k] += bandPower (f.frame (i), b, k);
    }
    for (auto& v : out) v = db (v / std::max (1, used));
    return out;
}

// ------------------------------------------------------------------ noise between the notes
struct Noise
{
    bool found = false;            // a steady floor that can be told apart from the music
    double level = -150;           // dB, mean square
    double below = 150;            // how far under the playing level it lies
    std::vector<int> frames;       // start samples of the quiet frames
    int frameSize = 2048;
    double flatness = 0;
    bool hiss = false;             // no gap, but a steady floor in the highs, under the notes: level, below and frames are of the highs alone
};

inline Audio highsOnly (const Audio& a, double hz = 6000)
{
    Audio o = a;
    for (auto* c : { &o.l, &o.r })
        for (int pass = 0; pass < 2; ++pass)
        {
            const double g = std::tan (kPi * hz / a.sr), h = 1 / (1 + std::sqrt (2.0) * g + g * g); double s1 = 0, s2 = 0;
            for (auto& x : *c) { const double y = (x - (std::sqrt (2.0) + g) * s1 - s2) * h, b = g * y + s1; s1 = g * y + b; const double l = g * b + s2; s2 = g * b + l; x = (float) y; }
        }
    return o;
}

inline Noise noiseIn (const Audio& a, double play, double steady, double from, double to)
{
    Noise z;
    z.frameSize = a.sr <= 50000 ? 2048 : a.sr <= 100000 ? 4096 : 8192;          // as Quiet On The Set uses
    const int n = z.frameSize, hop = n / 4;
    std::vector<double> lev; std::vector<int> at;
    double mean = 0;
    // a gentle high-pass, so that rumble does not hide the gaps
    std::vector<double> sq ((size_t) a.size() + 1, 0.0);
    const double c = std::exp (-2 * kPi * 100.0 / a.sr); double xl = 0, yl = 0, xr = 0, yr = 0;
    for (int i = 0; i < a.size(); ++i)
    {
        yl = c * (yl + a.l[(size_t) i] - xl); xl = a.l[(size_t) i];
        yr = c * (yr + a.r[(size_t) i] - xr); xr = a.r[(size_t) i];
        sq[(size_t) i + 1] = sq[(size_t) i] + 0.5 * (yl * yl + yr * yr);
    }
    for (int i = 0; i + n <= a.size(); i += hop)
    {
        const double p = (sq[(size_t) (i + n)] - sq[(size_t) i]) / n;
        if (p < 1e-11) continue;                                                 // digital silence is not noise
        lev.push_back (db (p)); at.push_back (i); mean += p;
    }
    if (lev.size() < 40) return z;
    if (play < -190) play = db (mean / (double) lev.size());
    const double p2 = percentile (lev, 0.02), p8 = percentile (lev, 0.08);
    z.level = 0.5 * (p2 + p8);
    z.below = play - z.level;
    // real noise has a flat bottom: the quietest moments are all equally loud. The tail of a note is not flat.
    if (p8 - p2 > steady || z.below < 12.0) return z;
    for (size_t i = 0; i < lev.size(); ++i) if (lev[i] <= p2 + steady + 0.5) z.frames.push_back (at[i]);
    if (z.frames.size() < 6) return z;
    // and noise has no tones: averaged over the gaps, neighbouring bins are about as loud as each other
    const Fft fft (n);
    std::vector<std::complex<float>> x ((size_t) n);
    std::vector<double> acc ((size_t) n / 2, 0.0);
    for (int at0 : z.frames)
    {
        for (int i = 0; i < n; ++i) { const float w = (float) (0.5 - 0.5 * std::cos (2 * kPi * i / n)); x[(size_t) i] = { a.l[(size_t) (at0 + i)] * w, a.r[(size_t) (at0 + i)] * w }; }
        fft.run (x.data());
        for (int k = 1; k < n / 2; ++k) acc[(size_t) k] += std::norm (x[(size_t) k]) + std::norm (x[(size_t) (n - k)]);
    }
    double flat = 0; int bands = 0;
    for (double lo = from; lo < to; lo *= 1.26)
    {
        double g = 0, m = 0; int c = 0;
        for (int k = (int) (lo * n / a.sr); k < (int) (lo * 1.26 * n / a.sr); ++k) { g += std::log (acc[(size_t) k] + 1e-30); m += acc[(size_t) k] + 1e-30; ++c; }
        if (c > 2) { flat += std::exp (g / c) / (m / c); ++bands; }
    }
    z.flatness = flat / std::max (1, bands);
    z.found = z.flatness > 0.62;
    return z;
}

inline Noise noiseFloor (const Audio& a)
{
    auto z = noiseIn (a, -200, 3.5, 400, 6000);
    if (z.found || a.sr < 40000) return z;
    double p = 0;
    for (int i = 0; i < a.size(); ++i) p += 0.5 * ((double) a.l[(size_t) i] * a.l[(size_t) i] + (double) a.r[(size_t) i] * a.r[(size_t) i]);
    const auto h = noiseIn (highsOnly (a), db (p / std::max (1, a.size())), 1.2, 7000, 12000);
    if (! h.found) return z;
    z = h; z.hiss = true;
    return z;
}

// the level (dB) of the audio in the gaps found before (the same moments, so before and after can be compared)
inline double levelIn (const Audio& a, const std::vector<int>& starts, int n)
{
    double s = 0;
    for (int at : starts) for (int i = at + n / 4; i < at + 3 * n / 4 && i < a.size(); ++i) s += 0.5 * ((double) a.l[(size_t) i] * a.l[(size_t) i] + (double) a.r[(size_t) i] * a.r[(size_t) i]);
    return db (s / std::max (1.0, (double) starts.size() * n / 2));
}

// ------------------------------------------------------------------ mains hum
struct Hum { double base = 0; std::vector<double> hz; double strength = 0; };

inline Hum findHum (const Audio& a)
{
    Hum best;
    int n = 16384;
    while (n / a.sr < 0.3) n *= 2;
    const auto f = spectra (a, n, n / 2);
    if (f.count < 4) return best;
    // the quiet end of every bin over time: hum is always there, notes are not
    const int top = std::min (f.bins, (int) (700.0 * n / a.sr));
    std::vector<double> low ((size_t) top);
    std::vector<double> v ((size_t) f.count);
    for (int k = 0; k < top; ++k) { for (int i = 0; i < f.count; ++i) v[(size_t) i] = db (f.frame (i)[k]); low[(size_t) k] = percentile (v, 0.15); }
    for (double base : { 50.0, 60.0 })
    {
        Hum h; h.base = base;
        for (int m = 1; m <= 8; ++m)
        {
            const double hz = base * m;
            const int k = (int) std::lround (hz * n / a.sr);
            double pk = -200;
            for (int j = k - 1; j <= k + 1; ++j) pk = std::max (pk, low[(size_t) std::clamp (j, 0, top - 1)]);
            std::vector<double> around;
            for (int j = 5; j <= 9; ++j) { if (k - j > 0) around.push_back (low[(size_t) (k - j)]); if (k + j < top) around.push_back (low[(size_t) (k + j)]); }
            const double prom = pk - percentile (around, 0.5);
            if (prom > 12.0 && pk > -95.0) { h.hz.push_back (hz); h.strength = std::max (h.strength, prom); }
        }
        if (h.hz.size() >= 3 && h.hz.size() > best.hz.size()) best = h;
    }
    return best;
}

// how far the hum tones stand out, in dB (mean over the tones)
inline double humLevel (const Audio& a, const Hum& h)
{
    int n = 16384;
    while (n / a.sr < 0.3) n *= 2;
    const auto f = spectra (a, n, n / 2);
    double sum = 0;
    for (double hz : h.hz)
    {
        const int k = (int) std::lround (hz * n / a.sr);
        std::vector<double> v;
        for (int i = 0; i < f.count; ++i) v.push_back (db (std::max ({ f.frame (i)[k - 1], f.frame (i)[k], f.frame (i)[k + 1] })));
        sum += percentile (v, 0.15);
    }
    return h.hz.empty() ? -150 : sum / (double) h.hz.size();
}

// ------------------------------------------------------------------ resonances: peaks that stay whatever is played
// Notes move and a resonance doesn't, so it is looked for in the average of many moments, each counting the same, and has
// to be there in every third of the recording. (Tuned on 8 clean recordings and 48 with a peak added: no false alarm, 29 found.)
struct Peak { double hz = 0, excess = 0, q = 6, steady = 0; };

struct Average { Bands b; std::vector<double> parts[3], all; bool ok = false; };         // dB per bin, 1/12-octave bands
inline Average averageShape (const Frames& f)
{
    Average v;
    v.b = makeBands (f, 12, 100, 12000);
    const int nb = v.b.size();
    if (nb < 30) return v;
    std::vector<std::vector<double>> use;
    std::vector<double> total;
    double mean = 0;
    for (int i = 0; i < f.count; ++i) { double s = 0; for (int k = 0; k < nb; ++k) s += bandPower (f.frame (i), v.b, k); total.push_back (s); mean += s / f.count; }
    for (int i = 0; i < f.count; ++i)
    {
        if (total[(size_t) i] <= mean * 0.05 || total[(size_t) i] <= 0) continue;
        std::vector<double> x;
        for (int k = 0; k < nb; ++k) x.push_back (bandPower (f.frame (i), v.b, k) / (v.b.hi[(size_t) k] - v.b.lo[(size_t) k]) / total[(size_t) i]);
        use.push_back (std::move (x));
    }
    if (use.size() < 18) return v;
    auto shape = [&] (size_t from, size_t to)
    {
        std::vector<double> a ((size_t) nb, 0.0), o ((size_t) nb);
        for (size_t i = from; i < to; ++i) for (int k = 0; k < nb; ++k) a[(size_t) k] += use[i][(size_t) k];
        for (auto& x : a) x = db (x / (double) (to - from));
        for (int k = 0; k < nb; ++k) o[(size_t) k] = 0.25 * a[(size_t) std::max (0, k - 1)] + 0.5 * a[(size_t) k] + 0.25 * a[(size_t) std::min (nb - 1, k + 1)];
        return o;
    };
    for (size_t p = 0; p < 3; ++p) v.parts[p] = shape (use.size() * p / 3, use.size() * (p + 1) / 3);
    v.all = shape (0, use.size());
    v.ok = true;
    return v;
}
// how far band k stands over its surroundings; `edge` is the same against the louder side only (the end of a band-limited recording is no peak)
inline double standsOut (const std::vector<double>& L, int k, double* edge = nullptr)
{
    double a = 0, b = 0; int ca = 0, cb = 0;
    for (int j = 4; j <= 8; ++j) { if (k - j >= 0) { a += L[(size_t) (k - j)]; ++ca; } if (k + j < (int) L.size()) { b += L[(size_t) (k + j)]; ++cb; } }
    if (ca == 0 || cb == 0) return -99;
    a /= ca; b /= cb;
    if (edge != nullptr) *edge = L[(size_t) k] - std::max (a, b);
    return L[(size_t) k] - 0.5 * (a + b);
}

inline std::vector<Peak> resonances (const Frames& f)
{
    std::vector<Peak> found;
    const auto v = averageShape (f);
    if (! v.ok) return found;
    const int nb = v.b.size();
    std::vector<double> e ((size_t) nb), edge ((size_t) nb);
    for (int k = 0; k < nb; ++k) e[(size_t) k] = standsOut (v.all, k, &edge[(size_t) k]);
    for (int k = 12; k + 4 < nb; ++k)
    {
        const size_t K = (size_t) k;
        if (e[K] < 6.5 || edge[K] < 2.5 || e[K] < e[K - 1] || e[K] <= e[K + 1]) continue;
        const double steady = std::min ({ standsOut (v.parts[0], k), standsOut (v.parts[1], k), standsOut (v.parts[2], k) });
        if (steady < 3.5) continue;
        int w = 1;                                                               // width at half the excess
        for (int j = k - 1; j >= 0 && e[(size_t) j] > e[K] / 2; --j) ++w;
        for (int j = k + 1; j < nb && e[(size_t) j] > e[K] / 2; ++j) ++w;
        double s = 0, t = 0;                                                      // the centre of the peak
        for (int j = k - 1; j <= k + 1; ++j) { const double p = std::pow (10.0, v.all[(size_t) j] / 10); s += p * std::log (v.b.hz[(size_t) j]); t += p; }
        found.push_back ({ std::exp (s / t), e[K], std::clamp (17.0 / w, 2.5, 12.0), steady });
    }
    std::sort (found.begin(), found.end(), [] (const Peak& x, const Peak& y) { return x.excess > y.excess; });
    if (found.size() > 4) found.resize (4);
    return found;
}

inline double excessAt (const Frames& f, double hz)            // the same number for one frequency
{
    const auto v = averageShape (f);
    if (! v.ok) return 0;
    int k = 0;
    for (int i = 0; i < v.b.size(); ++i) if (std::abs (std::log (v.b.hz[(size_t) i] / hz)) < std::abs (std::log (v.b.hz[(size_t) k] / hz))) k = i;
    return standsOut (v.all, k);
}

// ------------------------------------------------------------------ esses: bursts of high end over the voice
struct Ess { double excess = 0; double share = 0; std::vector<char> on; double keyDb = -60; int hop = 512; };

inline Ess esses (const Audio& a)
{
    Ess e;
    const int n = 1024, hop = 512;
    const auto f = spectra (a, n, hop);
    if (f.count < 50) return e;
    std::vector<double> hi, body;
    for (int i = 0; i < f.count; ++i)
    {
        double h = 0, m = 0;
        for (int k = 1; k < f.bins; ++k) { const double z = f.hz (k); if (z > 4500 && z < 11000) h += f.frame (i)[k]; else if (z > 150 && z < 3500) m += f.frame (i)[k]; }
        hi.push_back (db (h)); body.push_back (db (m));
    }
    std::vector<double> loudBody;
    const double loud = percentile (body, 0.9);
    for (double v : body) if (v > loud - 20) loudBody.push_back (v);
    const double voice = percentile (loudBody, 0.6);
    std::vector<double> ess;
    e.on.assign ((size_t) f.count, 0);
    for (int i = 0; i < f.count; ++i)
        if (hi[(size_t) i] > body[(size_t) i] - 2.0 && hi[(size_t) i] > voice - 22.0) { ess.push_back (hi[(size_t) i]); e.on[(size_t) i] = 1; }
    e.share = (double) ess.size() / f.count;
    if (ess.size() < 8) return e;
    e.keyDb = percentile (ess, 0.75);
    e.excess = e.keyDb - voice;            // how loud the strong esses are against the voice
    return e;
}

// ------------------------------------------------------------------ stereo
struct Stereo
{
    bool mono = true;              // both channels the same
    double sideDb = -150;          // side against mid, whole band
    double lowSideDb = -150;       // side against mid under 120 Hz
    double correlation = 1;
    double balanceDb = 0;          // left minus right
};

inline Stereo stereo (const Audio& a)
{
    Stereo s;
    double ll = 0, rr = 0, lr = 0, m2 = 0, s2 = 0, ml = 0, sl = 0;
    double zm[4] {}, zs[4] {};
    const double c = 1.0 - std::exp (-2 * kPi * 120.0 / a.sr);
    for (int i = 0; i < a.size(); ++i)
    {
        const double l = a.l[(size_t) i], r = a.r[(size_t) i], m = 0.5 * (l + r), d = 0.5 * (l - r);
        ll += l * l; rr += r * r; lr += l * r; m2 += m * m; s2 += d * d;
        double x = m, y = d;
        for (int k = 0; k < 4; ++k) { zm[k] += c * (x - zm[k]); x = zm[k]; zs[k] += c * (y - zs[k]); y = zs[k]; }
        ml += x * x; sl += y * y;
    }
    const double n = std::max (1, a.size());
    s.sideDb = db (s2 / n) - db (m2 / n);
    s.lowSideDb = db (sl / n) - db (ml / n);
    if (db (ml / n) < db (m2 / n) - 40 && db (sl / n) < db (m2 / n) - 40) s.lowSideDb = -150;    // no lows to speak of
    s.correlation = ll > 0 && rr > 0 ? lr / std::sqrt (ll * rr) : 1.0;
    s.mono = s2 / n < 1e-10 || s.sideDb < -60;
    s.balanceDb = db (ll / n) - db (rr / n);
    return s;
}

// ------------------------------------------------------------------ clipped peaks (nothing in the chain can repair these)
inline int clippedPeaks (const Audio& a)
{
    int events = 0;
    for (const auto* c : { &a.l, &a.r })
    {
        float top = 0;
        for (float v : *c) top = std::max (top, std::abs (v));
        if (top < 0.1f) continue;
        int run = 0;
        for (size_t i = 0; i < c->size(); ++i)
        {
            const bool flat = std::abs ((*c)[i]) > top * 0.9995f;
            run = flat ? run + 1 : 0;
            if (run == 3) ++events;
        }
    }
    return events;
}

// how much energy lies under a frequency, against the whole (dB)
inline double energyBelow (const Frames& f, double hz)
{
    double lo = 0, all = 0;
    for (int i = 0; i < f.count; ++i) for (int k = 0; k < f.bins; ++k) { const double p = f.frame (i)[k]; all += p; if (f.hz (k) < hz) lo += p; }
    return db (lo) - db (all);
}
}
