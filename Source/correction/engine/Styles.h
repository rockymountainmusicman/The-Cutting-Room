#pragma once
// TheRemedy, part 3: what the result should be like, per music style and per kind of track.
//
// Full mixes: 1/3-octave levels following P. Pestana et al., "Spectral Characteristics of Popular Commercial Recordings
// 1950-2010" (AES 135, 2013): the average number-one single falls about 5 dB per octave from 100 Hz to 4 kHz (2 dB per octave
// in 1/3-octave bands) and faster above. The tilt of Pop, Rock, Electronic, Hip-hop, Jazz, Folk and R&B is 0.7 times the
// difference between the slopes in their Table 2. Everything marked "ours" is a starting point set by ear and habit, to be
// tuned: Metal, Country, Blues and Classical, the low-end lifts, the dynamics, and the curves of the single instruments.
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace remedy
{
enum SourceId { srcMix = 0, srcVocal, srcElectric, srcAcoustic, srcBass, srcDrums, srcKeys, kSources };

struct Source
{
    const char* name;
    std::vector<std::pair<double, double>> curve;   // Hz, dB per 1/3 octave
    double tolerance;                               // dB either side that is left alone
    double tiltShare;                               // how much of the style's tilt applies
    double highPass;                                // nothing useful lives under this
    double spread;                                  // LU between loud and quiet moments, before the style's factor
    double from, to;                                // the range that is judged
};

inline const Source& source (int i)
{
    static const Source s[kSources] {
        { "Full mix",        { {25,-16},{40,-5},{50,-2},{63,0},{100,0},{250,-2.6},{500,-4.6},{1000,-6.6},{2000,-8.6},{4000,-10.8},{8000,-14.8},{12500,-18.5},{16000,-23} }, 3.0, 1.0, 28, 6.5, 45, 13000 },
        { "Vocal",           { {80,-22},{125,-7},{160,-4},{250,-1},{500,0},{1000,-4},{2000,-7.5},{4000,-10},{6300,-12},{10000,-15},{16000,-23} }, 3.5, 0.5, 80, 8, 160, 12000 },
        { "Electric guitar", { {80,-12},{125,-4},{200,-1},{400,0},{800,-1},{1600,-2},{3150,-4},{5000,-11},{8000,-24} }, 3.5, 0.5, 75, 8, 125, 5000 },
        { "Acoustic guitar", { {80,-10},{125,-2},{200,0},{400,-3},{800,-6},{1600,-8},{3150,-10},{6300,-14},{10000,-18},{16000,-26} }, 3.5, 0.6, 70, 8, 125, 12000 },
        { "Bass",            { {31,-12},{40,-4},{63,0},{100,0},{200,-4},{400,-10},{800,-16},{1600,-22},{3150,-28},{5000,-36} }, 4.0, 0.4, 30, 5, 40, 2500 },
        { "Drums",           { {31,-14},{40,-5},{63,0},{100,-1},{200,-5},{400,-8},{800,-9},{1600,-9},{3150,-9},{6300,-10},{10000,-12},{16000,-18} }, 3.5, 0.6, 30, 7, 50, 14000 },
        { "Keys",            { {40,-14},{63,-6},{100,-2},{200,0},{400,-1},{800,-4},{1600,-9},{3150,-14},{6300,-20},{10000,-26} }, 4.5, 0.5, 30, 9, 80, 8000 } };
    return s[std::clamp (i, 0, kSources - 1)];
}

enum Family { famOpto = 0, famFet, famVca, famTube, famBridge, famRider };
struct Style
{
    const char* name;
    double tilt;               // dB per octave around 1 kHz
    double low;                // dB around 55 Hz
    double spreadMix;          // LU, for a full mix
    Family vocal, inst, mix;   // the compressor this kind of record usually reaches for (ours)
    int tube, tubeDrive10;     // TheBulbs: tube and drive x 10 (0 = tape instead)
    int machine, speed, drive; // Oxyde
    int verb, verbProgram;     // UltimateFX machine and program
    double decay, predelay, wet;
    const char* sound;         // one line for the page
};

constexpr int kStyles = 11;
inline const Style& style (int i)
{
    static const Style s[kStyles] {
        { "Pop",               0.0,   1.0,  6.0, famFet,    famVca,    famVca,    0, 20, 0, 3, 3,  6, 2, 1.6, 40, 0.13, "Bright, controlled and close, with a clean plate behind the voice" },
        { "Rock",             -0.15,  0.0,  6.0, famFet,    famFet,    famVca,    2, 30, 4, 2, 6,  2, 0, 1.4, 20, 0.12, "Forward mids, fast FET grip, tape weight and a bright plate" },
        { "Metal",             0.6,   0.0,  4.5, famFet,    famFet,    famVca,    2, 35, 4, 3, 5,  5, 3, 0.8, 10, 0.08, "Tight lows, hard control and a short, small room" },
        { "Blues",            -0.8,  -1.0,  8.0, famOpto,   famTube,   famTube,   3, 35, 4, 2, 5,  2, 1, 1.5, 15, 0.13, "Warm tubes, gentle opto levelling and a dark plate" },
        { "Country",          -0.1,  -1.0,  7.0, famOpto,   famOpto,   famVca,    0, 20, 0, 2, 3,  2, 0, 1.5, 30, 0.12, "Clear and upfront, smooth levelling and a bright plate" },
        { "Folk / acoustic",  -1.0,  -3.0,  9.0, famOpto,   famOpto,   famTube,   0, 15, 0, 2, 2,  5, 2, 1.4, 20, 0.12, "Natural tone, light hands and a wooden chamber" },
        { "Hip-hop",           0.54,  4.0,  5.5, famFet,    famVca,    famVca,    1, 30, 4, 3, 5,  6, 3, 0.6, 10, 0.08, "Big sub, crisp top, a voice that never moves back" },
        { "R&B / soul",       -0.4,   2.0,  7.0, famOpto,   famOpto,   famTube,   1, 25, 0, 2, 4,  7, 1, 2.0, 35, 0.16, "Silky top, round lows and a rich plate" },
        { "Electronic",        0.83,  3.0,  5.0, famVca,    famVca,    famVca,    4, 25, 3, 3, 4,  3, 1, 2.6, 25, 0.16, "Extended lows and air, steady level, a wide moving hall" },
        { "Jazz",             -1.5,  -2.0, 11.0, famOpto,   famOpto,   famTube,   0, 12, 0, 3, 1,  5, 2, 1.3, 15, 0.11, "Dark and open, barely touched, in a small chamber" },
        { "Classical",        -2.0,  -3.0, 16.0, famRider,  famRider,  famRider,  0,  0, 0, 3, 0,  6, 0, 2.4, 25, 0.10, "Full dynamics, no colour, a large quiet hall" } };
    return s[std::clamp (i, 0, kStyles - 1)];
}

inline double targetAt (int src, int sty, double hz)
{
    const auto& s = source (src); const auto& y = style (sty);
    const auto& c = s.curve;
    double v;
    if (hz <= c.front().first) v = c.front().second - 12.0 * std::log2 (c.front().first / hz);
    else if (hz >= c.back().first) v = c.back().second - 12.0 * std::log2 (hz / c.back().first);
    else
    {
        size_t i = 1;
        while (c[i].first < hz) ++i;
        const double t = std::log (hz / c[i - 1].first) / std::log (c[i].first / c[i - 1].first);
        v = c[i - 1].second + t * (c[i].second - c[i - 1].second);
    }
    v += s.tiltShare * y.tilt * std::log2 (std::clamp (hz, 100.0, 8000.0) / 1000.0);
    if (src == srcMix || src == srcBass || src == srcDrums) { const double o = std::log2 (hz / 55.0); v += (src == srcMix ? 1.0 : 0.6) * y.low * std::exp (-o * o); }
    return v;
}
inline double spreadWanted (int src, int sty)
{
    if (src == srcMix) return style (sty).spreadMix;
    return source (src).spread * std::clamp (style (sty).spreadMix / 6.5, 0.75, 1.9);
}
}
