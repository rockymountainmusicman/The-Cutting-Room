#pragma once
// Loudness (ITU-R BS.1770: LUFS), true peak, loudness range (EBU Tech 3342) and how well left and right add up in mono.
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace cuttingroom
{

namespace loudness
{
    // the two K-weighting filters, for any sample rate
    struct KWeight
    {
        struct Biquad
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        } shelf, highPass;

        explicit KWeight (double sr = 48000.0)
        {
            const double pi = juce::MathConstants<double>::pi;
            {
                const double f = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
                const double k = std::tan (pi * f / sr), vh = std::pow (10.0, g / 20.0), vb = std::pow (vh, 0.4996667741545416), a0 = 1.0 + k / q + k * k;
                shelf.b0 = (vh + vb * k / q + k * k) / a0; shelf.b1 = 2.0 * (k * k - vh) / a0; shelf.b2 = (vh - vb * k / q + k * k) / a0;
                shelf.a1 = 2.0 * (k * k - 1.0) / a0; shelf.a2 = (1.0 - k / q + k * k) / a0;
            }
            {
                const double f = 38.13547087602444, q = 0.5003270373238773;
                const double k = std::tan (pi * f / sr), a0 = 1.0 + k / q + k * k;
                highPass.b0 = 1.0; highPass.b1 = -2.0; highPass.b2 = 1.0;
                highPass.a1 = 2.0 * (k * k - 1.0) / a0; highPass.a2 = (1.0 - k / q + k * k) / a0;
            }
        }
        double run (double x) { return highPass.run (shelf.run (x)); }
    };

    inline double toLufs (double meanSquare) { return -0.691 + 10.0 * std::log10 (std::max (meanSquare, 1.0e-15)); }

    // four values between every two samples, with a 48-tap windowed sinc: the peak a converter will really make
    struct TruePeak
    {
        static constexpr int kPhases = 4, kTaps = 12;
        std::array<std::array<float, kTaps>, kPhases> h {};
        TruePeak()
        {
            const double pi = juce::MathConstants<double>::pi;
            for (int p = 0; p < kPhases; ++p)
            {
                double sum = 0.0;
                for (int t = 0; t < kTaps; ++t)
                {
                    const double x = (double) t - (kTaps / 2 - 1) - (double) p / kPhases;
                    const double w = 0.5 + 0.5 * std::cos (pi * x / (kTaps / 2 + 0.5));
                    const double v = (std::abs (x) < 1.0e-9 ? 1.0 : std::sin (pi * x) / (pi * x)) * w;
                    h[(size_t) p][(size_t) t] = (float) v; sum += v;
                }
                for (auto& v : h[(size_t) p]) v /= (float) sum;
            }
        }
        float of (const float* x, int n) const
        {
            float top = 0.0f;
            for (int i = 0; i < n; ++i) top = std::max (top, std::abs (x[i]));
            for (int i = 0; i + kTaps <= n; ++i)
            {
                // only near samples that could hide a higher peak (an inter-sample peak stays within about 2x of its neighbours)
                const float near = std::max (std::abs (x[i + kTaps / 2 - 1]), std::abs (x[i + kTaps / 2]));
                if (near * 2.0f < top) continue;
                for (int p = 1; p < kPhases; ++p)
                {
                    float y = 0.0f;
                    for (int t = 0; t < kTaps; ++t) y += h[(size_t) p][(size_t) t] * x[i + t];
                    top = std::max (top, std::abs (y));
                }
            }
            return top;
        }
    };

    struct Result
    {
        bool valid = false;
        double lufs = -120.0;         // integrated; -120 = silence
        double range = 0.0;           // LU; needs a few seconds of audio
        double truePeakDb = -120.0;
        double correlation = 1.0;     // +1 mono, 0 unrelated, below 0 it thins out in mono
    };

    // audio: two channels. 'stop' lets a newer measurement cancel this one.
    inline Result measure (const juce::AudioBuffer<float>& audio, double sr, const std::atomic<bool>* stop = nullptr)
    {
        Result r;
        const int n = audio.getNumSamples();
        if (n == 0 || audio.getNumChannels() < 2) return r;
        const float* x[2] = { audio.getReadPointer (0), audio.getReadPointer (1) };

        const int hop = std::max (1, (int) std::lround (sr * 0.1));
        std::vector<double> hops ((size_t) (n / hop + 1), 0.0);
        KWeight k[2] { KWeight (sr), KWeight (sr) };
        double ll = 0, rr = 0, lr = 0, all = 0;
        for (int i = 0; i < n; ++i)
        {
            if ((i & 0xffff) == 0 && stop != nullptr && stop->load()) return r;
            const double a = k[0].run (x[0][i]), b = k[1].run (x[1][i]), p = a * a + b * b;
            hops[(size_t) (i / hop)] += p; all += p;
            ll += (double) x[0][i] * x[0][i]; rr += (double) x[1][i] * x[1][i]; lr += (double) x[0][i] * x[1][i];
        }
        r.correlation = ll > 1.0e-9 && rr > 1.0e-9 ? lr / std::sqrt (ll * rr) : (ll + rr > 1.0e-9 ? 0.0 : 1.0);

        const int full = n / hop;
        auto blocks = [&] (int len)
        {
            std::vector<double> v;
            double sum = 0.0;
            for (int i = 0; i < full; ++i)
            {
                sum += hops[(size_t) i];
                if (i >= len) sum -= hops[(size_t) (i - len)];
                if (i >= len - 1) v.push_back (std::max (0.0, sum) / (double) (len * hop));
            }
            return v;
        };
        auto gated = [] (const std::vector<double>& v, double relative)     // the mean over the blocks both gates let through
        {
            double s = 0; size_t c = 0;
            for (double p : v) if (toLufs (p) > -70.0) { s += p; ++c; }
            if (c == 0) return std::pair<double, double> { 0.0, -70.0 };
            const double gate = std::max (-70.0, toLufs (s / (double) c) + relative);
            s = 0; c = 0;
            for (double p : v) if (toLufs (p) > gate) { s += p; ++c; }
            return std::pair<double, double> { c > 0 ? s / (double) c : 0.0, gate };
        };

        if (const auto b400 = blocks (4); ! b400.empty()) { const auto g = gated (b400, -10.0); r.lufs = g.first > 0 ? toLufs (g.first) : -120.0; }
        else r.lufs = all > 0 ? std::max (-120.0, toLufs (all / n)) : -120.0;      // shorter than one block
        if (const auto b3 = blocks (30); ! b3.empty())
        {
            const double gate = gated (b3, -20.0).second;
            std::vector<double> l;
            for (double p : b3) if (toLufs (p) > gate) l.push_back (toLufs (p));
            if (l.size() > 1)
            {
                std::sort (l.begin(), l.end());
                auto at = [&l] (double q) { return l[(size_t) std::lround (q * (double) (l.size() - 1))]; };
                r.range = at (0.95) - at (0.10);
            }
        }
        if (stop != nullptr && stop->load()) return r;
        static const TruePeak tp;
        const float top = std::max (tp.of (x[0], n), tp.of (x[1], n));
        r.truePeakDb = juce::Decibels::gainToDecibels ((double) top, -120.0);
        r.valid = true;
        return r;
    }
}
}
