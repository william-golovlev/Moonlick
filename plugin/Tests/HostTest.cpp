// Loads the built Moonlick.vst3 the way a DAW would and checks its MIDI behaviour:
// it plays with the host transport, follows chords held on its input (like Scaler 3 routed in),
// never echoes the input, closes every note when the transport stops, and survives a state round trip.
#include <juce_audio_processors/juce_audio_processors.h>
#include <set>
#include <cstdlib>
#include <cmath>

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
    if (argc < 2) { std::cout << "usage: MoonlickHostTest <path to Moonlick.vst3> [path to a test instrument .vst3]" << std::endl; return 2; }

    // With a test instrument, Moonlick looks for plugins only in its folder and keeps its plugin list in a
    // temporary folder, so the test never touches your own plugins or your saved list.
    const juce::File testSynth = argc > 2 ? juce::File (juce::String (argv[2])) : juce::File();
    const auto testData = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MoonlickHostTestData");
    if (testSynth.exists())
    {
        testData.deleteRecursively();
        auto setEnv = [] (const char* k, const juce::String& v)
        {
           #if JUCE_WINDOWS
            _putenv_s (k, v.toRawUTF8());   // also sets it for the whole process, where the plugin reads it
           #else
            setenv (k, v.toRawUTF8(), 1);
           #endif
        };
        // the folder Moonlick scans: the test instrument, and a copy of it that crashes whenever it is loaded
        // (without the moduleinfo.json that would let a scan skip loading it), like a badly behaved plugin
        const auto plugins = testData.getChildFile ("plugins");
        plugins.createDirectory();
        testSynth.copyDirectoryTo (plugins.getChildFile (testSynth.getFileName()));
        const auto crashy = plugins.getChildFile ("ML Crash Test.vst3");
        testSynth.copyDirectoryTo (crashy);
        crashy.getChildFile ("Contents/Resources/moduleinfo.json").deleteFile();
        for (auto& f : crashy.findChildFiles (juce::File::findFiles, true, testSynth.getFileName()))   // Windows names the binary after the bundle
            f.moveFileTo (f.getSiblingFile (crashy.getFileName()));
        setEnv ("MOONLICK_VST3_PATH", plugins.getFullPathName());
        setEnv ("MOONLICK_DATA_DIR", testData.getFullPathName());
    }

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
    check (peak < 1.0, "the part, the pad and the groove together don't clip (peak " + juce::String (peak, 2) + ")");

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

    std::cout << "\nBeat and chords, with Moonlick's own instrument sound off" << std::endl;
    // A copy of the project with the lead's preview sound off, with or without the pad and the groove.
    auto runBacking = [&] (bool backing, std::vector<int>& pitches)
    {
        // the host keeps Moonlick's own state, base64, inside its VST3 state XML; JUCE's wrapper adds a tail after it
        auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
        auto* comp = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
        if (comp == nullptr) return -1.0;
        juce::MemoryBlock raw;
        raw.fromBase64Encoding (comp->getAllSubText());
        juce::MemoryInputStream in (raw, false);
        auto tree = juce::ValueTree::readFromStream (in);
        const auto used = (size_t) in.getPosition();
        auto riff = juce::JSON::parse (tree.getProperty ("riff").toString());
        if (auto* o = riff.getDynamicObject())
        {
            o->setProperty ("preview", false);
            if (! backing) { o->setProperty ("bed", juce::var()); o->setProperty ("beat", juce::var()); }
        }
        tree.setProperty ("riff", juce::JSON::toString (riff, true), nullptr);
        juce::MemoryBlock rebuilt;
        { juce::MemoryOutputStream os (rebuilt, false); tree.writeToStream (os); os.write (static_cast<const char*> (raw.getData()) + used, raw.getSize() - used); }
        comp->deleteAllTextElements();
        comp->addTextElement (rebuilt.toBase64Encoding());
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (*xml, mb);
        auto p = fm.createPluginInstance (*types[0], sr, bs, err);
        TestPlayHead h; h.bpm = 108;
        p->setPlayHead (&h); p->enableAllBuses(); p->prepareToPlay (sr, bs);
        p->setStateInformation (mb.getData(), (int) mb.getSize());
        double pk = 0; const double per = bs / sr * h.bpm / 60.0;
        for (int b = 0; b < (int) (16.0 / per); ++b)
        {
            juce::MidiBuffer m;
            p->processBlock (audio, m);
            for (const auto e : m) if (e.getMessage().isNoteOn()) pitches.push_back (e.getMessage().getNoteNumber());
            pk = std::max (pk, (double) audio.getMagnitude (0, bs));
            for (int c = 0; c < audio.getNumChannels(); ++c)
                for (int i = 0; i < bs; ++i)
                    if (! std::isfinite (audio.getSample (c, i))) pk = 99;
            h.ppq += per;
        }
        p->releaseResources();
        return pk;
    };
    std::vector<int> withBacking, without;
    const double pkOn = runBacking (true, withBacking), pkOff = runBacking (false, without);
    check (pkOn > 0.02 && pkOn < 1.0, "the pad and the groove are heard (peak " + juce::String (pkOn, 2) + ")");
    check (pkOff < 1.0e-4, "silent with the pad, the groove and the instrument sound all off (peak " + juce::String (pkOff, 5) + ")");
    check (! withBacking.empty() && withBacking == without,
           "the pad and the groove are never sent out as MIDI (" + juce::String ((int) withBacking.size()) + " notes either way)");

    if (testSynth.exists())
    {
        std::cout << "\nYour own instrument (a test VST3 standing in for it)" << std::endl;
        juce::OwnedArray<juce::PluginDescription> synthTypes;
        vst3.findAllTypesForFile (synthTypes, testData.getChildFile ("plugins").getChildFile (testSynth.getFileName()).getFullPathName());
        check (! synthTypes.isEmpty(), "the test instrument loads on its own");
        if (! synthTypes.isEmpty())
        {
            const auto ownId = synthTypes[0]->createIdentifierString();
            // Moonlick's own saved state, unwrapped from the host's VST3 state (and wrapped again)
            auto unwrap = [] (const juce::MemoryBlock& st, juce::MemoryBlock* tail) -> juce::ValueTree
            {
                auto xml = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
                auto* comp = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
                if (comp == nullptr) return {};
                juce::MemoryBlock raw; raw.fromBase64Encoding (comp->getAllSubText());
                juce::MemoryInputStream in (raw, false);
                auto tree = juce::ValueTree::readFromStream (in);
                if (tail != nullptr) tail->replaceAll (static_cast<const char*> (raw.getData()) + in.getPosition(), raw.getSize() - (size_t) in.getPosition());
                return tree;
            };
            auto wrap = [&] (const juce::MemoryBlock& like, const juce::ValueTree& tree, const juce::MemoryBlock& tail)
            {
                auto xml = juce::AudioProcessor::getXmlFromBinary (like.getData(), (int) like.getSize());
                auto* comp = xml->getChildByName ("IComponent");
                juce::MemoryBlock raw;
                { juce::MemoryOutputStream os (raw, false); tree.writeToStream (os); os.write (tail.getData(), tail.getSize()); }
                comp->deleteAllTextElements(); comp->addTextElement (raw.toBase64Encoding());
                juce::MemoryBlock out; juce::AudioProcessor::copyXmlToBinary (*xml, out); return out;
            };
            auto withOwn = [&] (const juce::String& own)
            {
                juce::MemoryBlock tail;
                auto tree = unwrap (state, &tail);
                auto riff = juce::JSON::parse (tree.getProperty ("riff").toString());
                if (auto* o = riff.getDynamicObject())
                {
                    o->setProperty ("preview", false);       // only your instrument should be heard
                    o->setProperty ("bed", juce::var()); o->setProperty ("beat", juce::var());
                    o->setProperty ("own", own);
                }
                tree.setProperty ("riff", juce::JSON::toString (riff, true), nullptr);
                return wrap (state, tree, tail);
            };

            auto p = fm.createPluginInstance (*types[0], sr, bs, err);
            TestPlayHead h; h.bpm = 108;
            p->setPlayHead (&h); p->enableAllBuses(); p->prepareToPlay (sr, bs);
            const auto st = withOwn (ownId);
            p->setStateInformation (st.getData(), (int) st.getSize());
            const double per = bs / sr * h.bpm / 60.0;
            auto play = [&] (int ms)   // let Moonlick's message thread work (scan, load) while the host plays
            {
                double pk = 0; std::vector<int> outNotes;
                const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
                while (juce::Time::getMillisecondCounter() < until)
                {
                    juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
                    juce::MidiBuffer m;
                    p->processBlock (audio, m);
                    for (const auto e : m) if (e.getMessage().isNoteOn()) outNotes.push_back (e.getMessage().getNoteNumber());
                    pk = std::max (pk, (double) audio.getMagnitude (0, bs));
                    h.ppq += per;
                }
                return std::make_pair (pk, (int) outNotes.size());
            };
            const auto [loadedPeak, notesOut] = play (12000);
            check (loadedPeak > 0.01, "Moonlick finds your instrument, loads it and plays the part through it (peak " + juce::String (loadedPeak, 2) + ")");
            check (notesOut > 0, "the part still goes out as MIDI too (" + juce::String (notesOut) + " notes)");
            check (testData.getChildFile ("plugins.xml").existsAsFile(), "the list of your instruments is saved for next time");
            const auto listXml = testData.getChildFile ("plugins.xml").loadFileAsString();
            check (listXml.contains ("ML Crash Test") && listXml.contains ("BLACKLISTED"),
                   "a plugin that crashes while it is scanned is skipped, and Moonlick (your DAW) keeps running");

            juce::MemoryBlock saved; p->getStateInformation (saved);
            const auto savedTree = unwrap (saved, nullptr);
            // the instrument's settings, as Moonlick keeps them: its VST3 state, which holds the test synth's text
            juce::MemoryBlock ownState; ownState.fromBase64Encoding (savedTree.getProperty ("ownState").toString());
            juce::MemoryBlock inner;
            if (auto x = juce::AudioProcessor::getXmlFromBinary (ownState.getData(), (int) ownState.getSize()))
                if (auto* c = x->getChildByName ("IComponent")) inner.fromBase64Encoding (c->getAllSubText());
            check (savedTree.getProperty ("own").toString() == ownId && inner.toString().contains ("test-synth-settings-42"),
                   "your instrument and its settings are saved with the project");

            const auto off = withOwn ("");
            p->setStateInformation (off.getData(), (int) off.getSize());
            play (300);
            const auto [offPeak, notesOff] = play (1500);
            check (offPeak < 1.0e-4, "back to Moonlick's own sound: your instrument stops (peak " + juce::String (offPeak, 5) + ")");
            p->releaseResources();
        }
        testData.deleteRecursively();
    }

    plugin->releaseResources();
    std::cout << "\n" << (failures == 0 ? "ALL CHECKS PASSED" : juce::String (failures) + " CHECK(S) FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
