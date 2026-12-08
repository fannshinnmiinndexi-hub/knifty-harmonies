# Knifty Harmonies, VST3

The page's engine as a VST3 insert effect for Cubase. `source/harmonizer.h` is the `Harmonizer` from `index.html`, ported line by line; on the same input, notes and random seed it gives exactly the same samples as the JS (checked with `test/port_test.*`).

## In Cubase

1. Put the voice on an audio track and insert **Knifty Harmonies** (vendor Knifty, category Pitch Shift).
2. Make a MIDI track and set its output to Knifty Harmonies.
3. Play or record chords on the MIDI track. The held notes sing the voice.

For live singing, turn on monitoring on the audio track. On a mono track the plugin runs mono, so Width does nothing; use a stereo track to keep it.

The nine page presets are in Cubase's preset browser for the plugin. They live in `Documents\VST3 Presets\Knifty\Knifty Harmonies`.

## What changed from the page

- Since 1.2.0 the plugin's window is the page itself, in WebView2 (as Knifty Guitar's; see [its `vst3/README.md`](https://github.com/fannshinnmiinndexi-hub/knifty-guitar/blob/main/vst3/README.md) for the WebView2 SDK). `ui/host.js` is loaded before the page's scripts and gives the page stand-ins for Web Audio: the sliders, modes, Voices and presets become the plugin's parameters, and the piano, the computer keys and the songs play the plugin live (not recorded). The microphone and file buttons are hidden, since the voice is the track. The piano also lights the notes the MIDI track holds, and the status line shows the voice's pitch. `index.html` itself is not changed.
- **Voices** is the note stack the presets used to hide (unison, plus octave, octaves around, and so on), now a control of its own. **Mouth follows** is the page's `track`.

The sound is the page's, to the last stage (since 2026-11-14). `source/page_out.h` is what Chrome does after the Harmonizer: the ConvolverNode with the page's 2.4 s noise impulse, scaled as Chrome scales it, and Chrome's DynamicsCompressorNode with its make-up gain (ported from Blink). The engine always works in the page's 128-frame blocks, whatever block size Cubase uses. Checked against Chrome itself: the difference is more than 110 dB under the signal at 44.1, 48 and 96 kHz.

- The page draws its reverb noise anew on every load; the plugin keeps one fixed draw.
- Everything comes out 128 frames plus 6 ms late (the block and the compressor's look-ahead). The plugin reports this latency, so Cubase lines it up.
- Like the page, the output can go a little over 0 dBFS (1.05 measured). In Cubase that does no harm before the master; the page clips there.
- Before 2026-11-14 the plugin had its own reverb and a -1 dB guard instead (`source/fx.h`, still used by the old mode of `test/out_stage_test`). That made it about 1 dB quieter, with a different reverb.

## Building

Needs CMake, Ninja, MinGW-w64 g++ and Steinberg's VST3 SDK (MIT licence) at `../../vocoder-build/vst3sdk`. One local fix was made to the SDK for MinGW: in `public.sdk/source/vst/utility/alignedalloc.h`, the two `_MSC_VER` checks also accept `__MINGW32__`. The SDK's validator and module info tool are linked `-static`, so they don't pick up another program's MinGW runtime DLLs.

```
cmake -S . -B ../../vocoder-build/out -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C ../../vocoder-build/out
```

The build runs Steinberg's validator on the plugin. The result is `../../vocoder-build/out/VST3/Release/KniftyHarmonies.vst3`. Copy that folder to `%LOCALAPPDATA%\Programs\Common\VST3` (no admin needed) or `C:\Program Files\Common Files\VST3` (needs admin), only one of the two. `python presets/make_presets.py <folder>` writes the presets.

`editor_host plugin.vst3 seconds [midi]` opens the window outside Cubase, with a steady sung tone as the voice, and prints how loud the harmonies are each second.

`offline_host` (built along with the plugin) runs a recording through the built plugin the way a host does, for testing without Cubase. Notes can be timed (`57@0:2.5`).

To check the output stage against Chrome (needs ffmpeg and Chrome or Edge):

```
node test/page_chain_test.mjs ../../vocoder-build/out/bin/out_stage_test.exe <a voice recording> <scratch folder>
```

Example MIDI, a voice and listening files are in `../examples/`.
