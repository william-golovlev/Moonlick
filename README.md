# Moonlick

**Free MIDI idea generator for chill electronic and lounge music. VST3 for Windows and macOS, plus AU for Logic and GarageBand.**

![Moonlick v0.2.0 with Psychill selected: genre cards, instrument, piano roll and the Generate button](docs/screenshot.png)

Pick a genre and an instrument, press **Generate**, and Moonlick writes a melody, riff or chord part that fits. Drag the loop or a full song onto a track and play it with your own instruments.

## Download

**[Download Moonlick v0.2.0 for Windows or Mac](../../releases/latest)** (free)

## What it does

- **Five genres:** Balearic, Downtempo, Psychill, Lounge Jazz and Organic House. Each has its own tempo, swing and phrasing rules.
- **Instruments:** over 20 parts, including sax, muted trumpet, flute, nylon guitar, Rhodes, vibraphone, kalimba, handpan, pads, plucks, acid line and upright bass. Each one plays the way it usually would in that genre.
- **Generate** gives a new rhythm and new notes. **Variation** keeps the rhythm and changes the notes.
- **Note style:** Auto, Stabs, Licks, Flowing or Long notes. Also choose the key, the scale (minor, Dorian, major, Lydian, Mixolydian) and the mood.
- **Loop or full song:** a 4-bar loop, or a song with intro, main loop, breakdown and outro.
- **Checked before you hear it.** Every idea must be in key, on the chords, loop cleanly and be playable. If it isn't, Moonlick quietly makes another one.
- **Edit the notes** in the piano roll: click to add, drag to move, drag the end to resize, double-click to delete.
- **Follows your chords.** Send chords into Moonlick's MIDI input (for example from Scaler) and the riff moves onto the chord that's playing.
- **Plays in time** with your DAW's transport.

The built-in sounds are quick sketches so you can hear the idea. For the real sound, press **＋ Load plugin** and pick one of the VST3 instruments installed on your computer: Moonlick plays the part through it. You can also drag the MIDI onto a track with your own instrument, or route Moonlick's MIDI output to one if your DAW allows it.

## Install

### Windows

1. Download `Moonlick-v0.2.0-win64.zip` from [Releases](../../releases/latest) and unzip it.
2. Copy the **`Moonlick.vst3`** folder to `C:\Program Files\Common Files\VST3\`.
3. Open your DAW and rescan plugins. Moonlick is listed as an instrument (VST3 › Instrument › Generator).

No DAW? Run **`Moonlick.exe`** for the standalone app.

> **"Windows protected your PC" / "Unknown publisher"?** Moonlick is free and isn't signed with a paid code-signing certificate, so Windows warns the first time. Click **More info › Run anyway**. To skip the warnings, right-click the downloaded zip › **Properties** › tick **Unblock** › OK, then unzip it.

**Needs:** Windows 10 or 11 (64-bit), a VST3 host, and the Microsoft Edge WebView2 Runtime. WebView2 comes with Windows 11 and most up-to-date Windows 10 PCs. If the window stays blank, [install WebView2](https://developer.microsoft.com/microsoft-edge/webview2/).

### macOS

1. Download `Moonlick-v0.2.0-mac.zip` from [Releases](../../releases/latest) and unzip it. It runs on Apple Silicon and Intel Macs with macOS 11 or later.
2. Copy **`Moonlick.vst3`** to `~/Library/Audio/Plug-Ins/VST3/` (Ableton Live and most DAWs) and **`Moonlick.component`** to `~/Library/Audio/Plug-Ins/Components/` (Logic Pro, GarageBand).
3. Moonlick is free and not notarised by Apple, so macOS blocks it the first time. In Terminal, run:
   ```
   xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Moonlick.vst3 ~/Library/Audio/Plug-Ins/Components/Moonlick.component
   ```
4. Rescan plugins in your DAW. `Moonlick.app` is the standalone version.

In Logic, the AU loads as an instrument and plays its own preview sound; Logic can't send an instrument plugin's MIDI to another track. To drive your own instruments, use the VST3 in Ableton Live.

## Use it with Scaler 3 in Ableton Live

Moonlick is made to sit next to Scaler: Scaler writes the chords and the song, Moonlick adds the organic riff on top.

1. **Track A:** Scaler 3.
2. **Track B:** Moonlick. Set *MIDI From* to Track A › Scaler 3, and *Monitor* to *In*.
3. **Track C:** your instrument. Set *MIDI From* to Track B › Moonlick.
4. In Moonlick, open **Preview sound** and turn off Moonlick's own sound, so you only hear your instrument.

You can also drop a Scaler chord export (`.mid`) onto Moonlick. Only the chord progression is read; if you exported multitrack, Moonlick picks the chords track and ignores the rest.

## Found a bug?

**[Email a bug report](mailto:williamgolovlev@gmail.com?subject=Moonlick%20bug%3A%20&body=Moonlick%20version%3A%200.2.0%0APlugin%20%28VST3%29%20or%20standalone%20app%3A%0ADAW%20and%20version%3A%0AWindows%20version%3A%0A%0AWhat%20happened%3A%0A%0ASteps%20to%20reproduce%3A%0A1.%0A2.%0A%0AWhat%20you%20expected%3A%0A%0A%28Attach%20a%20screenshot%20or%20the%20.mid%20file%20if%20you%20can.%29)** (opens your email app with the details to fill in), or [open an issue](../../issues/new?template=bug_report.md).

Please include your DAW and version, your Windows version, and the steps that cause the problem.

## How it works

Moonlick doesn't run a neural network. It's a generative music system: hand-written musical rules for each instrument role, shaped by statistics from about 9,000 phrases of real jazz solos in the [Weimar Jazz Database](https://jazzomat.hfm-weimar.de). Those statistics include which interval comes next, rhythm patterns, phrase shapes, and loudness by beat position. Only aggregate statistics are used, and no melody from any solo is reproduced.

Every idea goes through a generate-and-test loop. In testing, 6,600 ideas across 22 instruments, 5 genres, 5 scales and 5 note styles all passed the checks, about 94% on the first try.

Built with [JUCE](https://juce.com). The interface runs in Microsoft WebView2.

## Build from source

Windows, 64-bit. All build tools go inside the project folder, so deleting `toolchain/`, `vendor/` and `build/` removes everything again.

1. Clone with the JUCE submodule: `git clone --recursive https://github.com/william-golovlev/Moonlick.git`
2. Get the compiler without installing Visual Studio: in `toolchain/`, run [portable-msvc.py](https://gist.github.com/mmozeiko/7f3162ec2988e81e56d5c4e22cde9977) (`python portable-msvc.py --vs 2022`, then accept Microsoft's Build Tools licence). It unpacks MSVC and the Windows SDK into `toolchain/msvc`.
3. Unzip [CMake](https://cmake.org/download/) to `toolchain/cmake`, and put [Ninja](https://github.com/ninja-build/ninja/releases) in `toolchain/bin`.
4. Unzip the [Microsoft.Web.WebView2](https://www.nuget.org/packages/Microsoft.Web.WebView2) NuGet package into `toolchain/webview2/Microsoft.Web.WebView2.<version>/`.
5. Run `build.bat`. The plugin ends up in `build/Moonlick_artefacts/Release/VST3/`.

Test it with `build/MoonlickHostTest_artefacts/Release/MoonlickHostTest.exe <path to Moonlick.vst3>`, and with [pluginval](https://github.com/Tracktion/pluginval).

The interface is `design/mockup.html`. Open it in a browser (served from a local web server) to work on the UI and the generator without building the plugin.

## Licence

Moonlick's code is licensed under the [GNU AGPLv3](LICENSE), the open-source licence of the JUCE framework it is built on. The phrasing data in `design/data/phrasing.json` is derived from the Weimar Jazz Database and is licensed under the [ODbL 1.0](design/data/NOTICE.md).

## Credits

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Phrasing statistics are derived from the Weimar Jazz Database (Jazzomat Research Project, HfM Weimar), ODbL 1.0.

Made by [William Golovlev](https://william-golovlev.github.io).
