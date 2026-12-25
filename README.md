# The Cutting Room

A two-track editor for finished mixes, by Umberfield Audio. Open a stereo song, cut it, clean it, measure it, correct it with The Workshop's
effects, and hear Before against After at the same loudness. Windows, Mac and Linux.

![The Cutting Room](docs/TheCuttingRoom.png)

## Edit
* **Cut, Copy, Paste, Trim, Silence, Reverse, Gain.** Every join is blended over a few milliseconds, so none of them click.
* **Fade in / Fade out** over the selection, or from the start to the cursor and from the cursor to the end. Right-click for other curves.
* **Crossfade** takes the selection out and blends what is before it into what is after it, over 10 ms to a second.
* **Normalize** to a true peak or to a loudness. The peaks stay under -1 dB either way.
* **Repair clicks** finds clicks and pops and draws the wave through them.
* **Markers** are saved inside WAV files. Double-click the waveform to select the part between two of them.
* **Undo** covers every step. The file you opened is not touched until you save over it.

## Correct
Select a passage, pick the style of music and press **Measure**. The panel lists what stands out against that style, each line with
the effect that treats it and a switch. **Open The Workshop** shows the chain itself, with all its effects, to change or to
build your own. **Before / After** plays both at the same loudness, so louder doesn't pass for better. **Apply** writes the chain's
sound into the selection or the song.

The measuring is young. Trust your ears first: it can suggest a small move that a good mix does not need.

## Check
Loudness (LUFS, BS.1770), true peak, loudness range and mono safety, for the whole song and for the selection.

## Keys
| Key | |
|---|---|
| Space | Play from the cursor, stop and go back |
| Drag the reels | Pull the tape by hand and hear it, forwards and backwards, at the speed of the hand |
| Shift + Space | Stop where you are |
| L, B, M | Loop, Before / After, marker |
| Mouse wheel, + and - | Zoom, down to single samples |
| Shift + wheel | Move along |
| W, F | Whole song, fill the view with the selection |
| Arrows, Home, End | Move the cursor |
| Delete, Ctrl + X C V T Z Y A | Delete, cut, copy, paste, trim, undo, redo, all |
| Ctrl + O S E, Ctrl + Shift + S | Open, save, export, save a copy |

## Files
Opens and saves WAV, AIFF and FLAC at 16, 24 and (WAV) 32-bit float. 16 bit is dithered. MP3 opens on Windows and Mac. On Windows
the sound card can be driven through ASIO.

## Build
```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```
CMake fetches JUCE and The Workshop, whose chain and effects are built in. GitHub Actions makes the Windows, Mac and Linux
installers on every push.

JUCE is AGPLv3 or commercial; see juce.com. The ASIO headers it carries have Steinberg's own terms. Fonts: Abril Fatface, Barlow and
Barlow Semi Condensed, SIL Open Font License (text in `assets`).
