# InPocket

A sampler that puts vocals and samples in time with your project.

## Install on Windows

1. Unzip, then copy the whole `InPocket.vst3` folder to `C:\Program Files\Common Files\VST3`.
2. Rescan plugins in your DAW. InPocket is listed as an instrument.
3. Put it on an instrument or MIDI track.

The plugin isn't code-signed, so Windows may ask you to confirm. 64-bit VST3 hosts only.

## Full vocal

1. Drag the vocal in. It finds the first word, the end and the tempo.
2. Check **Sample BPM**. If the vocal has no beat behind it, tempo can't be heard reliably, so InPocket uses the file name (for example `Vox_140bpm`) or assumes your project's BPM. Click the number to type the right one.
3. Set **Comes in at** to the bar where the vocal should start.
4. Press play in your project. The vocal plays along by itself, from wherever you start.

Prefer to place a note? Set **Play from** to **Keys**. The first key plays everything; the next keys start from later phrases.

If the file is a stem exported from bar 1, press **Use file start** so the silence at the front is kept.

## Slices

1. Choose a **Slice length**: 2 bars down to 1/32.
2. **Grid** cuts at even lengths, moved to the nearest word. **Every word** cuts wherever a word starts.
3. Play the keys from C1 up (MIDI note 36, shown as C3 in FL Studio).

Up to 92 slices fit on the keys. For a long vocal, move the start marker or use a longer slice.

## Changing things by hand

| Do this | To |
| --- | --- |
| Drag the red markers | Move the start or end |
| Drag a slice line | Put the cut exactly where you want it. That point lands on the grid |
| Double-click (Full vocal, Every word) | Add a marker |
| Right-click a line | Remove or reset it |
| Scroll | Zoom. Shift + scroll moves sideways |
| Click the waveform | Hear that slice |
| Tighten | 100% pulls phrases and words onto the grid. Lower keeps more of the original feel |
| Key timing | Pulls the notes you play onto the grid while the project plays |
| Drag audio out | Drop the finished, in-time audio on a track |
| Drag MIDI out | Drop a pattern that plays the slices in order |

Samples are saved inside your project. Files you drag out are kept in `Documents/InPocket`.

## Limits

- Best within about 30% of the original tempo.
- When the project tempo changes, the sample is refitted in the background. Songs with a gradual tempo ramp won't follow smoothly.

## Build it for Mac (VST3 and AU, including Logic)

Put this folder in a GitHub repository. The included workflow builds it: open **Actions**, pick the latest run and download **InPocket-Mac**. Or, with Xcode and CMake installed:

    cmake -B build -G Xcode
    cmake --build build --config Release --target InPocket_VST3 InPocket_AU

The Mac build has not been tested. Built with JUCE 7 and Signalsmith Stretch. Licence: GPLv3.
