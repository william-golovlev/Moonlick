// Loads the built Moonlick.vst3 the way a DAW would and checks its MIDI behaviour:
// it plays with the host transport, follows chords held on its input (like Scaler 3 routed in),
// never echoes the input, closes every note when the transport stops, and survives a state round trip.
#include <juce_audio_processors/juce_audio_processors.h>
#include <set>

struct TestPlayHead : juce::AudioPlayHead
{
    double ppq = 0, bpm = 100; bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p; p.setIsPlaying (playing); p.setBpm (bpm); p.setPpqPosition (ppq);
        p.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        return p;
    }
};

struct Event { double ppq; int pitch, vel; bool on; };

static int failures = 0;
static void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
    if (! ok) ++failures;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2) { std::cout << "usage: MoonlickHostTest <path to Moonlick.vst3>" << std::endl; return 2; }

    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> types;
    vst3.findAllTypesForFile (types, juce::String (argv[1]));
    if (types.isEmpty()) { std::cout << "could not load " << argv[1] << std::endl; return 1; }

    juce::AudioPluginFormatManager fm;
    fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::String err;
    const double sr = 48000; const int bs = 512;
    auto plugin = fm.createPluginInstance (*types[0], sr, bs, err);
    if (plugin == nullptr) { std::cout << "instantiate failed: " << err << std::endl; return 1; }

    std::cout << "Loaded " << plugin->getName() << " (" << types[0]->pluginFormatName << ", " << types[0]->category << ")" << std::endl;
    check (plugin->acceptsMidi(), "accepts MIDI (for Scaler's chords)");
    check (plugin->producesMidi(), "produces MIDI (for your instrument track)");
    check (plugin->getTotalNumOutputChannels() == 2, "stereo preview output");

    TestPlayHead ph;
    plugin->setPlayHead (&ph);
    plugin->enableAllBuses();
    plugin->prepareToPlay (sr, bs);

    juce::AudioBuffer<float> audio (2, bs);
    std::vector<Event> evs;
    double peak = 0;
    const double perBlock = bs / sr * ph.bpm / 60.0;

    auto runBars = [&] (double bars, juce::MidiBuffer input = {})
    {
        const int blocks = (int) std::ceil (bars * 4.0 / perBlock);   // count blocks: the clock stands still when stopped
        bool first = true;
        for (int b = 0; b < blocks; ++b)
        {
            juce::MidiBuffer m;
            if (first) { m = input; first = false; }
            plugin->processBlock (audio, m);
            for (const auto e : m)
            {
                const auto msg = e.getMessage();
                const double at = ph.ppq + e.samplePosition / sr * ph.bpm / 60.0;
                if (msg.isNoteOn()) evs.push_back ({ at, msg.getNoteNumber(), msg.getVelocity(), true });
                else if (msg.isNoteOff()) evs.push_back ({ at, msg.getNoteNumber(), 0, false });
            }
            peak = std::max (peak, (double) audio.getMagnitude (0, bs));
            if (ph.playing) ph.ppq += perBlock;
        }
    };
    auto onsIn = [&] (double a, double b) { std::vector<Event> r; for (auto& e : evs) if (e.on && e.ppq >= a && e.ppq < b) r.push_back (e); return r; };
    auto chordMsg = [] (std::initializer_list<int> ps, bool on) { juce::MidiBuffer m; for (int p : ps) m.addEvent (on ? juce::MidiMessage::noteOn (1, p, (juce::uint8) 1) : juce::MidiMessage::noteOff (1, p), 0); return m; };

    std::cout << "\nPlaying with the host transport, no chords coming in" << std::endl;
    runBars (8);
    const auto free8 = onsIn (0, 32);
    check (free8.size() >= 8, "plays its riff in time with the host (" + juce::String ((int) free8.size()) + " notes in 8 bars)");
    check (peak > 0.001, "preview synth makes sound");

    std::cout << "\nScaler holds A minor, then E major (outside the key)" << std::endl;
    const double a0 = ph.ppq;
    runBars (4, chordMsg ({ 57, 60, 64 }, true));
    const double e0 = ph.ppq;
    juce::MidiBuffer change = chordMsg ({ 57, 60, 64 }, false);
    change.addEvents (chordMsg ({ 52, 56, 59 }, true), 0, -1, 0);
    runBars (4, change);
    const double e1 = ph.ppq;

    auto strongOk = [&] (double a, double b, std::set<int> pcs, int& total)
    {
        int bad = 0; total = 0;
        for (auto& e : onsIn (a, b))
        {
            const double inBar = std::fmod (e.ppq, 4.0);
            if (std::abs (inBar) < 2e-3 || std::abs (inBar - 2.0) < 2e-3 || std::abs (inBar - 4.0) < 2e-3) { ++total; if (! pcs.count (e.pitch % 12)) ++bad; }
        }
        return bad == 0;
    };
    int nA = 0, nE = 0;
    const bool okA = strongOk (a0 + 0.01, e0, { 9, 0, 4 }, nA), okE = strongOk (e0 + 0.01, e1, { 4, 8, 11 }, nE);
    check (okA && nA > 0, "notes on the strong beats are A minor chord tones (" + juce::String (nA) + " checked)");
    check (okE && nE > 0, "notes on the strong beats are E major chord tones (" + juce::String (nE) + " checked)");
    int gNat = 0; for (auto& e : onsIn (e0 + 0.01, e1)) if (e.pitch % 12 == 7) ++gNat;
    check (gNat == 0, "no G natural clashing with E major's G sharp");
    int echoed = 0; for (auto& e : evs) if (e.on && e.vel == 1) ++echoed;
    check (echoed == 0, "Scaler's own chord notes are not passed through");
    check (! onsIn (e0, e1).empty(), "keeps playing after the chord change");

    std::cout << "\nTransport stops" << std::endl;
    ph.playing = false;
    runBars (0.1);
    std::map<int, int> open;
    for (auto& e : evs) open[e.pitch] += e.on ? 1 : -1;
    int stuck = 0; for (auto& [p, c] : open) if (c > 0) stuck += c;
    check (stuck == 0, "every note is closed when the transport stops");
    const auto before = evs.size();
    runBars (0.1);
    check (evs.size() == before, "silent while stopped");

    std::cout << "\nSaving and loading a project" << std::endl;
    juce::MemoryBlock state;
    plugin->getStateInformation (state);
    auto second = fm.createPluginInstance (*types[0], sr, bs, err);
    second->setStateInformation (state.getData(), (int) state.getSize());
    juce::MemoryBlock state2;
    second->getStateInformation (state2);
    check (state.getSize() > 100 && state == state2, "state round trip (" + juce::String ((int) state.getSize()) + " bytes)");

    plugin->releaseResources();
    std::cout << "\n" << (failures == 0 ? "ALL CHECKS PASSED" : juce::String (failures) + " CHECK(S) FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
