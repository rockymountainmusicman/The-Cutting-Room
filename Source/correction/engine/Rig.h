#pragma once
// TheRemedy, part 5: writing a chain as a Workshop rig (.wrig), byte for byte the way The Workshop stores its own.
#include "Fx.h"

namespace remedy
{
// JUCE's MemoryBlock::toBase64Encoding: "size.data", six bits at a time from the low end, with its own alphabet
inline std::string juceBase64 (const std::vector<unsigned char>& d)
{
    static const char* table = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+";
    std::string s = std::to_string (d.size()) + ".";
    const size_t chars = ((d.size() << 3) + 5) / 6;
    for (size_t i = 0; i < chars; ++i)
    {
        int v = 0;
        for (size_t b = 0; b < 6; ++b) { const size_t at = i * 6 + b; if ((at >> 3) < d.size() && (d[at >> 3] >> (at & 7)) & 1) v |= 1 << b; }
        s += table[v];
    }
    return s;
}

// AudioProcessor::copyXmlToBinary: a magic number, the length, the text and a zero
inline std::vector<unsigned char> juceBinary (const std::string& xml)
{
    std::vector<unsigned char> d;
    auto put = [&d] (unsigned v) { for (int i = 0; i < 4; ++i) d.push_back ((unsigned char) (v >> (8 * i))); };
    put (0x21324356u); put ((unsigned) xml.size());
    d.insert (d.end(), xml.begin(), xml.end());
    d.push_back (0);
    return d;
}

inline std::string number (double v) { char b[40]; std::snprintf (b, sizeof b, "%.8g", v); return b; }

inline std::string slotXml (const Slot& s)
{
    const std::string tag = s.fx == "dynamo" ? "TheDynamo" : s.fx == "ultimatefx" ? "UltimateFX" : "STATE";
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?> <" + tag + ">";
    for (const auto& [id, v] : s.p) x += "<PARAM id=\"" + id + "\" value=\"" + number (v) + "\"/>";
    if (s.printNyquist > 0)
    {
        std::vector<unsigned char> raw (s.print.size() * sizeof (float));
        std::copy_n (reinterpret_cast<const unsigned char*> (s.print.data()), raw.size(), raw.begin());
        x += "<PRINT nyquist=\"" + number (s.printNyquist) + "\" power=\"" + juceBase64 (raw) + "\"/>";
    }
    return x + "</" + tag + ">";
}

inline std::string rigXml (const std::vector<Slot>& chain)
{
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<WorkshopState selected=\"0\" selectedChain=\"0\">\n";
    for (const auto& s : chain)
        x += "  <Slot chain=\"0\" type=\"" + s.fx + "\" bypass=\"" + (s.on ? "0" : "1") + "\" side=\"0\" pan=\"" + number (s.pan) + "\" invert=\"0\" alignMs=\"0\" state=\"" + juceBase64 (juceBinary (slotXml (s))) + "\"/>\n";
    return x + "</WorkshopState>\n";
}
}
