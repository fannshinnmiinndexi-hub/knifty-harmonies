# Knifty Harmonies

English | [中文](README.zh.md)

<p>
  <a href="https://github.com/fannshinnmiinndexi-hub/knifty-harmonies/releases/latest"><img alt="Version 1.2.0" src="https://img.shields.io/badge/version-1.2.0-d97757?style=flat-square"></a>
  <img alt="VST3, Windows x64" src="https://img.shields.io/badge/VST3-Windows%20x64-3b82c4?style=flat-square">
  <img alt="Plays in the browser" src="https://img.shields.io/badge/browser-one%20HTML%20file-3a9f6b?style=flat-square">
  <img alt="No recorded sounds inside" src="https://img.shields.io/badge/royalties-none-3a9f6b?style=flat-square">
  <a href="https://claude.com/claude-code"><img alt="Built with Claude Code" src="https://img.shields.io/badge/built%20with-Claude%20Code-d97757?style=flat-square"></a>
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-7a7870?style=flat-square"></a>
</p>

Sing one line. The notes you hold sing it back in your own voice. A harmonizer and vocoder for the browser and for Cubase, on one engine. Sister of [Knifty Guitar](https://github.com/fannshinnmiinndexi-hub/knifty-guitar) and [Knifty Drums](https://github.com/fannshinnmiinndexi-hub/knifty-drums).

<img alt="The page: the piano holding A, C, E and A, the four songs, the Harmonies, Vocoder and Both modes, the nine presets with First take chosen, and the sliders" src="docs/images/page.png" width="640">

## Listen

Click to play in the browser. A dry a cappella voice, then the same voice with the **First take** preset on Am, F, C, G at 90 BPM, as the page renders it.

| | |
|---|---|
| The voice, dry | [voice-dry.mp3](https://raw.githubusercontent.com/fannshinnmiinndexi-hub/knifty-harmonies/main/docs/audio/voice-dry.mp3) |
| With Knifty Harmonies | [harmonies-first-take.mp3](https://raw.githubusercontent.com/fannshinnmiinndexi-hub/knifty-harmonies/main/docs/audio/harmonies-first-take.mp3) |

The voice is "Solstice" by Mr_Yesterday ([ccmixter.org](https://ccmixter.org/files/Mr_Yesterday/56995)), [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/), cut from 2.5 s in. Both files are brought down to -1 dB peak; nothing else is changed.

## How it works

It finds the pitch of the voice, cuts out one glottal pulse at a time (a grain two periods long), and replays those grains at the rate of each held note. The grain keeps the shape of the mouth; the rate sets the pitch. So the chord sings with your vowels and consonants, not a synth's.

- **Harmonies:** your voice copied at the held notes. **Vocoder:** a synth shaped by your mouth. **Both** together.
- **Presets** set everything at once: First take, Cathedral, Giants and children, Alien swarm, Monster, Robot, Robot choir, Both worlds, Whisper cloud. The sliders: Harmonies and Your own voice (the levels), Formant (mouth size), Width, Detune, Reverb, Rough, Scatter, Wobble. **Freeze** keeps singing the last sound.

## In the browser

Double-click `index.html`. Pick **Microphone** (use headphones) or **Open a recording**, then hold notes: the piano, the letters on the keys (Z and X change octave), or a MIDI keyboard. **Hold notes** keeps a chord until you click it again. The four songs play chord progressions for you.

## In Cubase

Download `KniftyHarmonies-v1.2.0-win64.zip` from [the latest release](https://github.com/fannshinnmiinndexi-hub/knifty-harmonies/releases/latest). Unzip, put `KniftyHarmonies.vst3` in `%LOCALAPPDATA%\Programs\Common\VST3` (no admin needed) or `C:\Program Files\Common Files\VST3`, and put the files from `Presets` in `Documents\VST3 Presets\Knifty\Knifty Harmonies`. Then:

1. Put the voice on an audio track and insert **Knifty Harmonies** there (vendor Knifty, category Pitch Shift).
2. Make a MIDI track and set its output to Knifty Harmonies.
3. Play or record chords on the MIDI track. The held notes sing the voice.

To hear it at once, use `examples/`: the voice on the audio track, `harmonies-example.mid` on the MIDI track. The plugin's window is the page itself, and the difference from the page's sound is more than 110 dB below the signal. Building it and how it differs from the page: [`vst3/README.md`](vst3/README.md).

## Files

- `index.html`: the page and its engine, the `Harmonizer` class, in one file
- `vst3/`: the plugin. `source/harmonizer.h` is the same `Harmonizer` ported line by line to C++ and checked sample for sample against the JS; `source/page_out.h` is Chrome's reverb and compressor stage; `test/` the checks
- `examples/`: a voice, a MIDI file and how to use them
- `docs/`: the picture and the audio above

## Licence

The code is under the MIT licence, in `LICENSE`. The plugin holds no recorded sounds: it shapes the voice you give it, so music made with it is yours and nothing is owed. The example voice is "Solstice" by Mr_Yesterday, CC BY 3.0: if you pass that file on or publish something made with it, give the credit above.

Parts by others: the compressor and reverb normalization in `vst3/source/page_out.h` are ported from Blink (Chromium), BSD licence, with its notice in the file. The build uses Steinberg's VST3 SDK (MIT) and Microsoft's WebView2 SDK (BSD), which are not included. VST is a registered trademark of Steinberg Media Technologies GmbH.
