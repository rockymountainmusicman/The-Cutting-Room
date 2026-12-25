#pragma once
// The song pulled past the playback head by hand: slow, fast, forwards or backwards, with the pitch following the speed as on tape.
//
// The hand arrives as a position a few dozen times a second. The tape follows it like something with a little weight, so the steps
// between those moments are not heard. Without movement there is no sound, as with a real head.
#include "Document.h"

namespace cuttingroom
{

class Scrub
{
public:
    void start (double at) { pos = at; speed = 0; }
    double position() const { return pos; }                       // in samples of the song

    // n samples at the device's rate, on the way to target
    void render (const Song& song, double target, double deviceRate, float* const* out, int n)
    {
        for (int done = 0; done < n;)
        {
            const int m = juce::jmin (n - done, kBlock);
            const double dt = 1.0 / deviceRate, fastest = kFastest * song.rate;
            double where[kBlock], rate[kBlock], low = pos, high = pos, top = 0;
            for (int i = 0; i < m; ++i)
            {
                speed = juce::jlimit (-fastest, fastest, speed + dt * kGrip * (kGrip * (target - pos) - 2.0 * speed));
                pos += speed * dt;
                where[i] = pos; rate[i] = speed / song.rate;
                low = juce::jmin (low, pos); high = juce::jmax (high, pos); top = juce::jmax (top, std::abs (speed) * dt);
            }
            // above the song's own speed the kernel gets longer, which takes out what would fold back
            const double cut = 0.97 / juce::jmax (1.0, top), reach = kZeros / cut;
            const auto from = (juce::int64) std::floor (low - reach) - 1;
            const int need = (int) ((juce::int64) std::ceil (high + reach) + 2 - from);
            if (tape.getNumSamples() < need) tape.setSize (2, need);
            song.read (from, need, tape.getArrayOfWritePointers());
            for (int i = 0; i < m; ++i)
            {
                const double x = where[i] - (double) from;
                const int a = (int) std::ceil (x - reach), b = (int) std::floor (x + reach);
                double sum[2] = { 0, 0 };
                for (int k = a; k <= b; ++k)
                {
                    const float h = kernel (std::abs (x - k) * cut);
                    sum[0] += h * tape.getSample (0, k); sum[1] += h * tape.getSample (1, k);
                }
                const double s = std::abs (rate[i]);
                const double level = cut * s / std::sqrt (s * s + 0.04) / std::sqrt (juce::jmax (1.0, s / 3.0));      // silent at rest, and winding fast isn't a shriek
                out[0][done + i] = (float) (level * sum[0]); out[1][done + i] = (float) (level * sum[1]);
            }
            done += m;
        }
    }

private:
    static constexpr int kBlock = 64, kZeros = 12, kSteps = 256;
    static constexpr double kGrip = 32.0, kFastest = 24.0;
    double pos = 0, speed = 0;                                    // speed: samples of the song per second
    juce::AudioBuffer<float> tape { 2, 16384 };

    static float kernel (double x)                                // a sinc under a Blackman window; x in zero crossings
    {
        static const auto table = []
        {
            std::array<float, kZeros * kSteps + 2> t {};
            for (int i = 0; i < kZeros * kSteps; ++i)
            {
                const double u = (double) i / kSteps, p = juce::MathConstants<double>::pi * u, w = juce::MathConstants<double>::pi * u / kZeros;
                t[(size_t) i] = (float) ((i == 0 ? 1.0 : std::sin (p) / p) * (0.42 + 0.5 * std::cos (w) + 0.08 * std::cos (2 * w)));
            }
            return t;
        }();
        const double at = juce::jmin (x, (double) kZeros) * kSteps; const auto i = (size_t) at;
        return table[i] + (float) (at - (double) i) * (table[i + 1] - table[i]);
    }
};
}
