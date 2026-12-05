#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <deque>
#include "RiffEngine.h"

// A quiet sine-ish keys voice so you can hear the riff without routing anything. Off with "Preview sound".
struct PreviewSound : juce::SynthesiserSound
{
    bool appliesToNote (int) override { return true; }
    bool appliesToChannel (int) override { return true; }
};

struct PreviewVoice : juce::SynthesiserVoice
{
    bool canPlaySound (juce::SynthesiserSound* s) override { return dynamic_cast<PreviewSound*> (s) != nullptr; }
    void startNote (int note, float vel, juce::SynthesiserSound*, int) override
    {
        phase = 0; inc = juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz (note) / getSampleRate();
        level = 0.16 * vel; env = 0; attack = true; releasing = false;
        decay = std::pow (0.25, 1.0 / getSampleRate());          // about -12 dB per second while held
        release = std::pow (0.001, 1.0 / (0.25 * getSampleRate()));
    }
    void stopNote (float, bool allowTail) override { if (allowTail) releasing = true; else clearCurrentNote(); }
    void pitchWheelMoved (int) override {}
    void controllerMoved (int, int) override {}
    void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override
    {
        if (! isVoiceActive()) return;
        for (int i = start; i < start + num; ++i)
        {
            if (attack) { env += 0.004; if (env >= 1.0) { env = 1.0; attack = false; } }
            else env *= releasing ? release : decay;
            const double s = (std::sin (phase) + 0.3 * std::sin (2 * phase) + 0.08 * std::sin (3 * phase)) * level * env;
            phase += inc;
            for (int c = 0; c < out.getNumChannels(); ++c) out.addSample (c, i, (float) s);
            if (! attack && env < 1.0e-4) { clearCurrentNote(); break; }
        }
    }
    double phase = 0, inc = 0, level = 0, env = 0, decay = 1, release = 1;
    bool attack = false, releasing = false;
};

class MoonlickProcessor : public juce::AudioProcessor
{
public:
    MoonlickProcessor();

    void prepareToPlay (double sampleRate, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Moonlick"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- message thread ----
    void setRiff (const juce::var& riffObject);
    void setTransport (bool play, const juce::String& mode);
    void setUiState (const juce::String& s) { const juce::ScopedLock l (stateLock); uiState = s; }
    juce::String getUiState() const { const juce::ScopedLock l (stateLock); return uiState; }

    struct Position { bool playing = false; juce::String sec; double step = 0; juce::String mode; juce::String live; };
    Position getPosition() const;

private:
    void allNotesOff (juce::MidiBuffer& out, int offset);
    void emitNotes (const ml::Riff& riff, double ppqStart, double ppqEnd, double ppqPerSample, int numSamples, juce::MidiBuffer& out);

    // riff shared with the audio thread; old versions are kept alive here so the audio thread never frees memory
    juce::SpinLock riffLock;
    std::shared_ptr<ml::Riff> pendingRiff, audioRiff;
    std::deque<std::shared_ptr<ml::Riff>> keepAlive;
    juce::String riffJson, uiState;
    juce::CriticalSection stateLock;

    // transport
    std::atomic<bool> internalPlay { false }, playingNow { false }, liveValid { false };
    std::atomic<int> modeSong { 0 }, posSection { 0 }, liveRoot { -1 }, liveQuality { 0 };
    std::atomic<double> posStep { 0.0 };
    double sampleRate = 48000.0, internalPpq = 0.0, lastPpqEnd = -1.0;
    bool wasRunning = false;

    // live chords from the incoming MIDI (Scaler 3)
    std::array<bool, 128> held {};
    ml::Chord live;

    struct Active { int pitch; double endPpq; };
    std::vector<Active> active;

    juce::Synthesiser preview;
    juce::MidiBuffer previewMidi;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MoonlickProcessor)
};
