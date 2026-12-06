// A tiny VST3 instrument used only by the host test: it stands in for "one of your own instruments",
// so the test can check that Moonlick finds it, loads it, plays the part through it and saves its settings.
// It plays a sine for every held note and keeps a short text as its state.
#if defined (_WIN32)
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#else
 #include <dlfcn.h>
#endif
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <cstdlib>

// A copy installed under a name containing "Crash" crashes the moment anything loads it, like a badly behaved
// plugin. The host test uses it to check that such a plugin can't take Moonlick (or the DAW) down while scanning.
static int crashMarker = 0;
static const bool crashIfCopiedAsCrashy = []
{
    std::string path;
   #if defined (_WIN32)
    HMODULE m = nullptr;
    wchar_t buf[2048] {};
    if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) &crashMarker, &m))
        GetModuleFileNameW (m, buf, 2047);
    path = juce::String (buf).toStdString();
   #else
    Dl_info info {};
    if (dladdr (&crashMarker, &info) && info.dli_fname != nullptr) path = info.dli_fname;
   #endif
    if (path.find ("Crash") != std::string::npos) std::abort();
    return true;
}();

class TestSynth : public juce::AudioProcessor
{
public:
    TestSynth() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

    void prepareToPlay (double sr, int) override { sampleRate = sr; held.fill (false); }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        buffer.clear();
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.isNoteOn()) held[(size_t) msg.getNoteNumber()] = true;
            else if (msg.isNoteOff()) held[(size_t) msg.getNoteNumber()] = false;
            else if (msg.isAllNotesOff() || msg.isAllSoundOff()) held.fill (false);
        }
        midi.clear();
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            float s = 0;
            for (int p = 0; p < 128; ++p)
                if (held[(size_t) p]) s += 0.1f * (float) std::sin (phase * juce::MidiMessage::getMidiNoteInHertz (p));
            phase += juce::MathConstants<double>::twoPi / sampleRate;
            for (int c = 0; c < buffer.getNumChannels(); ++c) buffer.setSample (c, i, s);
        }
    }

    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    const juce::String getName() const override { return "ML Test Sine"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& d) override { d.replaceAll (state.toRawUTF8(), state.getNumBytesAsUTF8()); }
    void setStateInformation (const void* data, int size) override { state = juce::String::fromUTF8 ((const char*) data, size); }

private:
    juce::String state { "test-synth-settings-42" };
    std::array<bool, 128> held {};
    double sampleRate = 48000, phase = 0;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestSynth(); }
