#pragma once

// Windows: the title bar in ink, like the rest of the app (the system draws it white unless asked). Windows 10 takes the
// dark mode flag; Windows 11 also takes the caption and text colours. Elsewhere this does nothing.
#include <juce_gui_basics/juce_gui_basics.h>

namespace cuttingroom
{

inline void inkTitleBar (juce::Component& window)
{
   #if JUCE_WINDOWS
    auto* peer = window.getPeer();
    if (peer == nullptr) return;
    using SetAttr = long (__stdcall*) (void*, unsigned long, const void*, unsigned long);
    static juce::DynamicLibrary dwm ("dwmapi.dll");
    static auto set = (SetAttr) dwm.getFunction ("DwmSetWindowAttribute");
    if (set == nullptr) return;
    auto* h = peer->getNativeHandle();
    const int on = 1;
    if (set (h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof (on)) != 0)
        set (h, 19 /* the same, before Windows 10 20H1 */, &on, sizeof (on));
    const unsigned long bar = 0x0026211e, text = 0x00dce6e9, border = 0x0026211e;   // COLORREF is 0x00BBGGRR
    set (h, 35 /* DWMWA_CAPTION_COLOR */, &bar, sizeof (bar));
    set (h, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof (text));
    set (h, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof (border));
   #else
    juce::ignoreUnused (window);
   #endif
}
}
