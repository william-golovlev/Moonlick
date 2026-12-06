#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <deque>
#include "RiffEngine.h"
#include "Sounds.h"
#include "PluginCatalog.h"

class MoonlickProcessor : public juce::AudioProcessor, private juce::AsyncUpdater, private juce::Timer, private juce::ChangeListener
{
public:
    MoonlickProcessor();
    ~MoonlickProcessor() override;

    void prepareToPlay (double sampleRate, int) override;
    void releaseResources() override;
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

    struct Position { bool playing = false; juce::String sec; double step = 0; juce::String mode; juce::String live;
                      juce::String own, ownName, ownError; bool ownWindow = false; };
    Position getPosition() const;

    // your own instrument plugin (message thread)
    PluginCatalog& getCatalog() { return *catalog; }
    void openOwnWindow();                // the hosted instrument's own window (opens once it has loaded)

private:
    void handleAsyncUpdate() override;   // loads or switches the hosted instrument on the message thread
    void timerCallback() override { cacheOwnState(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override   // the plugin scan moved on
    {
        if (wantedOwn.isNotEmpty() && (wantedOwn != hostedId || ! hostedOn.load()) && ! catalog->isScanning()) triggerAsyncUpdate();
    }
    void cacheOwnState();                // its settings, for hosts that save from another thread
    void renderHosted (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& notes, int n, float gain);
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

    ml::PreviewEngine preview;
    // the backing you hear while previewing: a pad on the chords and the genre's groove
    void emitBacking (const ml::Riff& riff, double ppqStart, double ppqEnd, double perSample, int n, juce::MidiBuffer& bedMidi);
    void bedOff (juce::MidiBuffer& bedMidi, int offset);
    ml::PreviewEngine bedSound;
    ml::DrumEngine drums;
    std::vector<int> bedHeld;
    juce::String bedKey;
    int blockSize = 512;

    // the instrument plugin that plays the part instead of the preview sound
    juce::SharedResourcePointer<PluginCatalog> catalog;
    juce::CriticalSection hostLock;                        // held by the message thread only to swap the instance
    std::unique_ptr<juce::AudioPluginInstance> hosted;
    juce::AudioBuffer<float> hostBuf;
    juce::String hostedId, wantedOwn, ownError, pendingStateId;
    juce::MemoryBlock pendingState, ownStateCache;
    juce::CriticalSection cacheLock;
    juce::MidiBuffer hostMidi, hostPart;
    std::atomic<bool> hostedOn { false };
    bool hostWasOn = false;
    std::unique_ptr<juce::DocumentWindow> ownWindow;
    bool openWhenLoaded = false;          // ⧉ pressed (or a plugin just picked) before it finished loading

    JUCE_DECLARE_WEAK_REFERENCEABLE (MoonlickProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MoonlickProcessor)
};
