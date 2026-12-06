# Moonlick: what it is built from

Notes for write-ups. Everything below is free to use. There are no paid APIs and no AI tokens at runtime.

## What kind of "AI" this is

Moonlick does not run a neural network. It is a **generative music system**: hand-written musical rules shaped by **statistics learned from a dataset** of real jazz solos. You can describe it as symbolic, data-driven music generation:

- **A learned phrasing model.** About 9,000 phrases from the Weimar Jazz Database (sax and trumpet) were analysed by a Python script (`analyze_wjazzd.py`, run during development, not shipped). It produced:
  - First- and second-order **Markov interval models**: the next melodic step, given the previous one.
  - Distributions of **rhythm cells** (one-bar and two-bar onset patterns).
  - **Phrase contours** (fall, arch, rise), phrase and rest lengths, and how much longer the last note of a phrase is held.
  - **Loudness by metric position and pitch height**, and how chromatic notes resolve.

  Only aggregate statistics and short onset grids are kept (`design/data/phrasing.json`, 30 KB). No melody from any solo is reproduced.
- **Rule engines per instrument role**: lead, ostinato, handpan, arpeggio, fingerpicking, chords, pads and bass. Each genre has its own rules (space, syncopation, swing, layback, chromaticism). An "Instrument character" slider blends the learned model with generic rules.
- **A generate-and-test loop.** Every idea must pass musical checks (in key, on the chords, loops cleanly, playable). If it fails, it is regenerated, up to 40 times. In tests, 6,600 ideas across 22 instruments × 5 genres × 5 scales × 5 note styles all passed, about 94% of them on the first try.
- **Music analysis of user input**, used to follow Scaler 3:
  - Chord recognition by template matching, weighted by note duration, with a bonus when the lowest note is the root.
  - Key finding with the **Krumhansl–Schmuckler** key profiles.
  - Picking the chord track out of a multitrack MIDI export by a "chordiness" score.
  - Song-structure detection by grouping repeated chord blocks into parts.
- **Live chord fitting in the plugin (C++).** Incoming chords from Scaler are recognised in real time. Each riff note is moved onto the playing chord: chord-based parts follow the root, melodic parts keep their shape, and no note clashes a half step against a chord tone outside the key.

## Datasets

| Dataset | Used for | Licence |
|---|---|---|
| [Weimar Jazz Database (WJazzD) v2.1](https://jazzomat.hfm-weimar.de/dbformat/dboverview.html), Jazzomat Research Project, HfM Weimar | Phrasing statistics for sax and trumpet | Database [ODbL 1.0](https://opendatacommons.org/licenses/odbl/1.0/), contents DbCL 1.0 |
| Genre research (instrument choices per genre) | Default instrument and "rare in genre" lists | Sources: [Native Instruments on organic house](https://www.native-instruments.com/blogs/blog/organic-house-music), [Loopmasters Harmony Organic House](https://www.loopmasters.com/products/17455), [last.fm psychill](https://www.last.fm/tag/psychill/wiki), [Bandcamp Daily on Carbon Based Lifeforms](https://daily.bandcamp.com/carbon-based-lifeforms-balance-organic-and-synthetic-ambience) |

## Software

| Part | What | Licence |
|---|---|---|
| Plugin framework | [JUCE 9](https://juce.com): VST3 plus standalone, WebView UI, MIDI, preview synth, hosting your own VST3 instruments | AGPLv3 or the commercial JUCE licence (check before selling) |
| Plugin UI | The HTML/JS design mockup, run inside Microsoft **WebView2** | WebView2 SDK: BSD-style |
| Plugin preview sounds | Synthesised in C++ (`plugin/Source/Sounds.cpp`): Karplus-Strong plucked strings, modal struck bars, FM keys, filtered oscillators and breath noise for winds and synths. No samples. | Moonlick's own code |
| Browser preview sounds (mockup only) | [smplr](https://github.com/danigb/smplr) with the MusyngKite soundfont, Splendid Grand Piano, Wurlitzer EP, vibraphone and LM-2 drums | MIT; check each sample set's licence before shipping it |
| Compiler | MSVC 14.44 and Windows SDK 10.0.26100, unpacked locally with [portable-msvc](https://gist.github.com/mmozeiko/7f3162ec2988e81e56d5c4e22cde9977) | Visual Studio Build Tools licence |
| Build | CMake 3.31, Ninja 1.12 | BSD / Apache-2.0 |
| Validation | [pluginval](https://github.com/Tracktion/pluginval) (Tracktion) at strictness 5, plus a custom JUCE host test (`plugin/Tests/HostTest.cpp`) | GPLv3 (tool only, not shipped) |
| UI testing | Puppeteer-core driving Chrome and the plugin's WebView2 over the DevTools protocol | Apache-2.0 |
| Fonts | Fraunces (variable SOFT/WONK axes), IBM Plex Sans and Mono | SIL OFL |

## How it was built

I built Moonlick as the product owner and lead, with **Claude Code** (Anthropic's coding agent) as my main implementation partner. The split was:

- **What I owned.**
  - The product idea: a plugin that follows Scaler 3's chords inside Ableton and adds organic riffs, rather than competing with Scaler or Riffer.
  - The genre list and each genre's default instrument.
  - The UI direction and the call on every design iteration.
  - Scope decisions, for example:
    - read only the chord track of a Scaler export and ignore its melody and bass;
    - keep the electronic instruments;
    - let people load their own instrument plugin.
  - Engineering constraints, such as no paid APIs or AI calls at runtime and a build toolchain kept inside the project folder.
  - Hands-on testing. I played every version and reported what was wrong: layout shifts, distracting animations, effects that felt flat, controls that didn't make sense to a producer. Then I decided which fixes shipped.
- **What Claude did.**
  - Wrote most of the code to my specs: the dataset analysis script, the generator, the HTML mockups, the C++/JUCE plugin, the build setup and the automated tests.
  - Researched the options I chose between.
  - Ran the test suites and fixed the failures they found.

So the musical judgement, product decisions and quality bar are mine, and much of the typing is Claude's. Getting good output meant working through it the way you would with a fast junior engineer: clear requirements, short feedback loops, and not accepting a result until it sounded and looked right.

## Test results (2026-12-05, v0.1 plugin)

- **pluginval** strictness 5, including editor tests: SUCCESS.
- **Host test**, loading the VST3 like a DAW:
  - accepts MIDI, produces MIDI, stereo output
  - plays in time with the host transport
  - strong beats land on A minor, then E major chord tones while those chords are held on the input
  - no G natural against E major
  - input chords are not echoed
  - all notes close on stop
  - state round trip

  ALL CHECKS PASSED.
- **Generator stress test**: 6,600 ideas, 0 failures. Chord-clip mode: 220 riffs over a 16-bar multitrack Scaler-style file, 0 failures.
