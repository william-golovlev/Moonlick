// Plays the same short phrase with every built-in instrument sound and writes each to a WAV file,
// printing its peak and loudness so the instruments can be heard side by side and kept at similar levels.
// usage: MoonlickSoundTest <output folder>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/Sounds.h"
#include <cmath>
#include <iostream>

int main (int argc, char** argv)
{
    const juce::File dir (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]) : juce::File::getCurrentWorkingDirectory());
    dir.createDirectory();
    const double sr = 48000, bpm = 100;
    const int block = 256;
    // a phrase per register: start beat, length in beats, offset from the instrument's middle note, velocity
    struct N { double at, len; int off, vel; };
    const std::vector<N> phrase = { { 0, 1, 0, 90 }, { 1, 0.5, 4, 80 }, { 1.5, 0.5, 7, 85 }, { 2, 2, 12, 100 },
                                    { 4, 0.25, 7, 70 }, { 4.5, 0.75, 4, 75 }, { 5.5, 2.5, 0, 95 } };
    const double seconds = 10.5;
    int failures = 0;
    std::cout << "model       peak dB   rms dB" << std::endl;

    for (int mi = 0; mi < (int) ml::Model::count; ++mi)
    {
        const auto model = (ml::Model) mi;
        const juce::String id = ml::modelName (model);
        const int mid = id == "bass" || id == "acid" ? 43 : id == "piano" || id == "pad" || id == "rhodes" || id == "wurli" || id == "stab" ? 60 : 67;
        ml::PreviewEngine eng;
        eng.prepare (sr, block);
        eng.setModel (model);
        const int total = (int) (seconds * sr);
        juce::AudioBuffer<float> out (2, total);
        out.clear();
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = juce::jmin (block, total - pos);
            juce::MidiBuffer midi;
            auto at = [&] (double beat) { return (int) std::llround (beat * 60.0 / bpm * sr) - pos; };
            for (auto& x : phrase)
            {
                if (const int s = at (x.at); s >= 0 && s < n) midi.addEvent (juce::MidiMessage::noteOn (1, mid + x.off, (juce::uint8) x.vel), s);
                if (const int e = at (x.at + x.len); e >= 0 && e < n) midi.addEvent (juce::MidiMessage::noteOff (1, mid + x.off), e);
            }
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, pos, n);
            eng.render (view, midi, n, bpm);
        }
        const float peak = out.getMagnitude (0, total);
        const float rms = (out.getRMSLevel (0, 0, (int) (8 * 60 / bpm * sr)) + out.getRMSLevel (1, 0, (int) (8 * 60 / bpm * sr))) * 0.5f;
        bool finite = true;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < total; ++i) if (! std::isfinite (out.getSample (c, i))) finite = false;
        const bool ok = finite && peak > 0.02f && peak < 1.0f;
        if (! ok) ++failures;
        std::cout << id.paddedRight (' ', 10) << juce::String (juce::Decibels::gainToDecibels (peak), 1).paddedLeft (' ', 8)
                  << juce::String (juce::Decibels::gainToDecibels (rms), 1).paddedLeft (' ', 9) << (ok ? "" : "   FAIL") << std::endl;

        juce::WavAudioFormat wav;
        auto file = dir.getChildFile (juce::String (mi + 1).paddedLeft ('0', 2) + "-" + id + ".wav");
        file.deleteFile();
        if (auto stream = std::unique_ptr<juce::OutputStream> (file.createOutputStream()))
            if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
                writer->writeFromAudioSampleBuffer (out, 0, total);
    }
    // the genre grooves on the drum kit, and the chord pad (velocity 36, as the plugin plays it), four bars each
    auto save = [&] (const juce::AudioBuffer<float>& out, const juce::String& name)
    {
        juce::WavAudioFormat wav;
        auto file = dir.getChildFile (name + ".wav");
        file.deleteFile();
        if (auto stream = std::unique_ptr<juce::OutputStream> (file.createOutputStream()))
            if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
                writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
    };
    auto report = [&] (const juce::AudioBuffer<float>& out, const juce::String& name)
    {
        const float peak = out.getMagnitude (0, out.getNumSamples());
        const float rms = (out.getRMSLevel (0, 0, out.getNumSamples()) + out.getRMSLevel (1, 0, out.getNumSamples())) * 0.5f;
        const bool ok = peak > 0.02f && peak < 1.0f;
        if (! ok) ++failures;
        std::cout << name.paddedRight (' ', 18) << juce::String (juce::Decibels::gainToDecibels (peak), 1).paddedLeft (' ', 8)
                  << juce::String (juce::Decibels::gainToDecibels (rms), 1).paddedLeft (' ', 9) << (ok ? "" : "   FAIL") << std::endl;
        save (out, name);
    };
    const std::vector<std::pair<juce::String, std::vector<std::pair<juce::String, std::vector<int>>>>> grooves = {
        { "balearic", { { "kick", { 0, 8 } }, { "stick-m", { 4, 12 } }, { "hhclosed", { 2, 6, 10, 14 } }, { "cabasa", { 0, 2, 4, 6, 8, 10, 12, 14 } } } },
        { "downtempo", { { "kick", { 0, 7, 10 } }, { "snare-m", { 4, 12 } }, { "hhclosed", { 0, 2, 4, 6, 8, 10, 12, 14 } } } },
        { "psychill", { { "kick", { 0, 8 } }, { "snare-m", { 4, 12 } }, { "hhclosed-short", { 1, 2, 3, 5, 6, 7, 9, 10, 11, 13, 14, 15 } }, { "conga-m", { 3, 11 } } } },
        { "lounge", { { "kick", { 0, 10 } }, { "stick-m", { 4, 12 } }, { "ride", { 0, 4, 6, 8, 12, 14 } } } },
        { "organic", { { "kick", { 0, 4, 8, 12 } }, { "clap", { 4, 12 } }, { "hhopen", { 2, 6, 10, 14 } }, { "conga-l", { 3, 7, 11 } }, { "tambourine", { 1, 5, 9, 13 } } } } };
    const int barLen = (int) (4 * 60 / bpm * sr), total = barLen * 4;
    std::cout << std::endl << "groove / pad        peak dB   rms dB" << std::endl;
    for (const auto kitName : { "warm", "punchy", "electronic" })   // every kit should sit at about the same loudness
    for (auto& [genre, kit] : grooves)
    {
        ml::DrumEngine drums;
        drums.prepare (sr);
        drums.setKit (ml::kitFor (kitName));
        juce::AudioBuffer<float> out (2, total);
        out.clear();
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = juce::jmin (block, total - pos);
            for (auto& [name, steps] : kit)
            {
                ml::Drum d;
                if (! ml::drumFor (name, d)) { std::cout << "unknown drum " << name << std::endl; ++failures; continue; }
                const float vel = (name == "kick" ? 90.0f : name.startsWith ("hh") || name == "cabasa" || name == "tambourine" ? 45.0f : 70.0f) / 127.0f;
                for (int bar = 0; bar < 4; ++bar)
                    for (int st : steps)
                        if (const int at = bar * barLen + st * barLen / 16 - pos; at >= 0 && at < n) drums.trigger (d, vel, at);
            }
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, pos, n);
            drums.render (view, n);
        }
        report (out, juce::String (kitName).substring (0, 4) + "-" + genre);
    }
    {
        ml::PreviewEngine pad;
        pad.prepare (sr, block);
        pad.setLevel (0.22f, false);   // as the plugin plays it under the part
        pad.setModel (ml::Model::pad);
        const std::vector<std::vector<int>> chords = { { 55, 57, 59, 60 }, { 52, 53, 57, 60 }, { 52, 55, 59, 60 }, { 52, 55, 59, 62 } };
        juce::AudioBuffer<float> out (2, total);
        out.clear();
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = juce::jmin (block, total - pos);
            juce::MidiBuffer midi;
            for (int bar = 0; bar < 4; ++bar)
                if (const int at = bar * barLen - pos; at >= 0 && at < n)
                {
                    if (bar > 0) for (int p : chords[(size_t) bar - 1]) midi.addEvent (juce::MidiMessage::noteOff (1, p), at);
                    for (int p : chords[(size_t) bar]) midi.addEvent (juce::MidiMessage::noteOn (1, p, (juce::uint8) 36), at);
                }
            juce::AudioBuffer<float> view (out.getArrayOfWritePointers(), 2, pos, n);
            pad.render (view, midi, n, bpm);
        }
        report (out, "chord-pad");
    }

    std::cout << (failures == 0 ? "ALL SOUNDS OK" : "SOME SOUNDS FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
