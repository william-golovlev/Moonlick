# Changelog

## v0.2.0

- Every instrument now has its own built-in sound in the plugin (before, they all played the same sine tone): plucked strings for nylon guitar, lap steel, sitar, harp and upright bass; struck bars for kalimba, marimba, vibraphone and handpan; piano, Rhodes and Wurlitzer keys; breathy sax, muted trumpet, flute and pan flute; and the synth pad, pluck, saw lead, acid line and chord stab. A soft echo and room sit behind them.
- **＋ Load plugin** now lists the VST3 instruments installed on your computer and plays the part with the one you pick, inside Moonlick. The list is found automatically the first time and saved; press **Rescan** after installing something new. **⧉** opens the instrument's own window, and its settings are saved with your project.
- **Beat** and **Chords** now play in the plugin too: a light groove for each genre (synthesised kick, snare, side stick, clap, hats, ride, shaker, tambourine and congas) and a soft pad on the chords. The pad follows the chord coming in from Scaler when there is one. Both are only heard in Moonlick and are never sent out as MIDI; switch them off under **Preview sound**.
- Your plugins are looked at in a separate helper program (`MoonlickScanner`, inside the plugin) while Moonlick builds the list, so a plugin that crashes while being scanned can no longer close your DAW; it's skipped instead.
- Organic House now starts on Grand Piano and Psychill on Acid Line. The instrument name is no longer italic.
- The standalone app has its own Moonlick icon (a crescent moon) instead of the default one.
- Each version now gets its own release with only its own downloads.
- The moving background now changes with the genre. Psychill had no picture, which stopped the animation for every genre after you picked it.

## v0.1.0 (first release)

- VST3 instrument and standalone app for Windows (64-bit).
- Five genres: Balearic, Downtempo, Psychill, Lounge Jazz, Organic House.
- Over 20 instrument parts with genre-specific playing styles.
- Generate and Variation; note styles Auto, Stabs, Licks, Flowing, Long notes; key, scale and mood.
- Loop (4 bars) or full song (intro, main loop, breakdown, outro).
- Piano-roll editing.
- Follows incoming chords on the MIDI input (e.g. from Scaler) and plays in time with the host.
- Every idea is checked: in key, on the chords, loops cleanly, playable.
