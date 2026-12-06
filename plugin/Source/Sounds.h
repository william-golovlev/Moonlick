#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>

// Moonlick's own preview sounds. Every instrument in the UI gets its own voice, built from small
// synthesis models (plucked strings, struck bars, FM keys, breathy winds, analogue-style synths), so a
// sax, a harp and a piano sound like different instruments without shipping any samples.
namespace ml
{
enum class Model : int
{
    piano, rhodes, wurli,
    nylon, steel, sitar, harp, bass,
    kalimba, marimba, vibes, handpan, bell,
    sax, trumpet, flute, panflute,
    pad, pluck, saw, acid, stab,
    count
};

// The UI's instrument id (sax, nylon, piano, ...) to its sound.
Model modelFor (const juce::String& instrumentId);
const char* modelName (Model);

class PreviewEngine
{
public:
    PreviewEngine();
    void prepare (double sampleRate, int maxBlockSize);
    void setModel (Model m) { model.store ((int) m); }
    Model getModel() const { return (Model) model.load(); }
    // Adds the sound of these notes (plus a little echo and room) to the buffer.
    void render (juce::AudioBuffer<float>& out, const juce::MidiBuffer& midi, int numSamples, double bpm);
    void allNotesOff();
    void setLevel (float gain, bool withEcho) { level = gain; echoOn = withEcho; }

private:
    float level = 1.0f;
    bool echoOn = true;
    juce::Synthesiser synth;
    std::atomic<int> model { (int) Model::nylon };
    juce::AudioBuffer<float> bus;
    juce::Reverb reverb;
    std::vector<float> echoL, echoR;
    int echoPos = 0;
    float echoLp = 0;
    double sr = 48000.0;
};

// A small synthesised drum kit for the genre grooves: kick, snare, side stick, clap, hats, ride,
// shakers, tambourine and congas.
enum class Drum : int { kick, snare, stick, clap, hhClosed, hhShort, hhOpen, ride, cabasa, tambourine, congaMid, congaLow, count };
bool drumFor (const juce::String& name, Drum& out);   // the UI's drum names (kick, stick-m, hhclosed, ...)

class DrumEngine
{
public:
    void prepare (double sampleRate);
    void trigger (Drum d, float velocity, int sampleOffset);   // offset into the next render
    void render (juce::AudioBuffer<float>& out, int numSamples);
    void reset() { for (auto& h : hits) h.on = false; }

private:
    struct Hit
    {
        bool on = false; Drum d = Drum::kick; float vel = 1, t = 0; int wait = 0; float pan = 0;
        float ph = 0, lp = 0, bpLow = 0, bpBand = 0, hp1 = 0, hpIn = 0; float metal[6] {};
    };
    float tick (Hit& h);
    float noise() { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * (1.0f / 2147483648.0f); }
    std::array<Hit, 24> hits {};
    float sr = 48000;
    uint32_t seed = 12345;
};
}
