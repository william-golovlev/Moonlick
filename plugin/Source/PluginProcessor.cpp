#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <BinaryData.h>
#include <cmath>

MoonlickProcessor::MoonlickProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    active.reserve (128);
    hostMidi.ensureSize (4096); hostPart.ensureSize (4096);
    catalog->addChangeListener (this);
    // a starting riff so the plugin plays something before the UI is ever opened
    setRiff (juce::JSON::parse (juce::String::fromUTF8 (BinaryData::defaultriff_json, BinaryData::defaultriff_jsonSize)));
}

MoonlickProcessor::~MoonlickProcessor()
{
    catalog->removeChangeListener (this);
    cancelPendingUpdate();
    stopTimer();
    ownWindow.reset();          // the plugin's editor goes before the plugin
    const juce::ScopedLock l (hostLock);
    hosted.reset();
}

bool MoonlickProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void MoonlickProcessor::prepareToPlay (double sr, int maxBlock)
{
    sampleRate = sr; blockSize = juce::jmax (1, maxBlock);
    preview.prepare (sr, blockSize);
    preview.setLevel (0.63f, true);     // headroom for the pad and the groove underneath
    bedSound.prepare (sr, blockSize);
    bedSound.setLevel (0.22f, false);   // a soft bed under the part
    drums.prepare (sr);
    bedHeld.clear(); bedKey = {};
    active.clear(); wasRunning = false; lastPpqEnd = -1.0;
    const juce::ScopedLock l (hostLock);
    if (hosted != nullptr)
    {
        hosted->prepareToPlay (sr, blockSize);
        hostBuf.setSize (juce::jmax (2, hosted->getTotalNumInputChannels(), hosted->getTotalNumOutputChannels()), blockSize);
    }
}

void MoonlickProcessor::releaseResources()
{
    const juce::ScopedLock l (hostLock);
    if (hosted != nullptr) hosted->releaseResources();
}

void MoonlickProcessor::setRiff (const juce::var& v)
{
    auto r = ml::riffFromVar (v);
    preview.setModel (ml::modelFor (r->inst));
    if (r->own != wantedOwn) { wantedOwn = r->own; triggerAsyncUpdate(); }
    { const juce::ScopedLock l (stateLock); riffJson = juce::JSON::toString (v, true); }
    {
        const juce::SpinLock::ScopedLockType lock (riffLock);
        pendingRiff = r;
    }
    keepAlive.push_back (r);
    while (keepAlive.size() > 8) keepAlive.pop_front();
}

void MoonlickProcessor::setTransport (bool play, const juce::String& mode)
{
    if (play) { internalPpq = 0.0; modeSong = mode == "song" ? 1 : 0; }
    internalPlay = play;
}

MoonlickProcessor::Position MoonlickProcessor::getPosition() const
{
    Position p;
    p.playing = playingNow.load();
    p.step = posStep.load();
    p.mode = modeSong.load() ? "song" : "loop";
    std::shared_ptr<ml::Riff> r;
    { const juce::SpinLock::ScopedLockType lock (riffLock); r = pendingRiff; }
    if (r != nullptr)
    {
        const int idx = posSection.load();
        p.sec = p.mode == "song" && idx >= 0 && idx < (int) r->arrangement.size() ? r->arrangement[(size_t) idx] : r->sec;
    }
    if (liveValid.load())
    {
        ml::Chord c; c.root = liveRoot.load(); c.quality = liveQuality.load();
        p.live = ml::chordName (c);
    }
    p.own = wantedOwn;
    p.ownError = ownError;
    if (hostedOn.load() && hosted != nullptr) { p.ownName = hosted->getName(); p.ownWindow = ownWindow != nullptr; }
    return p;
}

void MoonlickProcessor::allNotesOff (juce::MidiBuffer& out, int offset)
{
    for (auto& a : active) out.addEvent (juce::MidiMessage::noteOff (1, a.pitch), offset);
    active.clear();
}

void MoonlickProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();

    {   // pick up a new riff if the UI sent one (never wait for the lock on the audio thread)
        const juce::SpinLock::ScopedTryLockType lock (riffLock);
        if (lock.isLocked() && pendingRiff != audioRiff) audioRiff = pendingRiff;
    }
    if (audioRiff == nullptr) { midi.clear(); return; }
    const auto& riff = *audioRiff;

    // 1) the chord being held on the input becomes the live chord; the input itself is not passed on
    bool changed = false;
    for (const auto m : midi)
    {
        const auto msg = m.getMessage();
        if (msg.isNoteOn()) { held[(size_t) msg.getNoteNumber()] = true; changed = true; }
        else if (msg.isNoteOff()) { held[(size_t) msg.getNoteNumber()] = false; changed = true; }
        else if (msg.isAllNotesOff() || msg.isAllSoundOff()) { held.fill (false); changed = true; }
    }
    midi.clear();
    if (changed)
    {
        std::vector<int> h;
        for (int p = 0; p < 128; ++p) if (held[(size_t) p]) h.push_back (p);
        if (h.size() >= 2) // a single note is not a chord; keep the last chord between Scaler's chords
        {
            live = ml::detectChord (h);
            liveRoot = live.root; liveQuality = live.quality; liveValid = true;
        }
    }

    // 2) where are we: the host's transport, or our own clock when the UI's Play is pressed
    bool hostPlaying = false; double ppq = 0.0, bpm = riff.bpm;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            hostPlaying = pos->getIsPlaying();
            if (auto b = pos->getBpm()) bpm = *b;
            if (auto q = pos->getPpqPosition()) ppq = *q;
        }
    const bool run = hostPlaying || internalPlay.load();
    juce::MidiBuffer out, bedMidi;

    if (! run)
    {
        if (wasRunning) allNotesOff (out, 0);
        bedOff (bedMidi, 0);
        wasRunning = false; playingNow = false; lastPpqEnd = -1.0;
    }
    else
    {
        if (! hostPlaying) { ppq = internalPpq; internalPpq += n / sampleRate * bpm / 60.0; }
        else modeSong = riff.mode == "song" ? 1 : 0;
        const double perSample = bpm / 60.0 / sampleRate, ppqEnd = ppq + n * perSample;
        if (wasRunning && std::abs (ppq - lastPpqEnd) > 0.05) allNotesOff (out, 0); // the host jumped
        emitNotes (riff, ppq, ppqEnd, perSample, n, out);
        emitBacking (riff, ppq, ppqEnd, perSample, n, bedMidi);
        lastPpqEnd = ppqEnd; wasRunning = true; playingNow = true;

        const double L = riff.bars * 4.0;
        if (modeSong.load())
        {
            const double cyc = L * (double) riff.arrangement.size(), at = std::fmod (std::max (0.0, ppq), cyc);
            posSection = (int) (at / L); posStep = std::fmod (at, L) * 4.0;
        }
        else { posSection = -1; posStep = std::fmod (std::max (0.0, ppq), L) * 4.0; }
    }

    // 3) hear it: your own instrument if one is loaded, else Moonlick's sound (if it is on); then send it on
    const bool own = hostedOn.load();
    // the mixer: instrument, chords and beat volumes; the pad sits low under the part, the groove is felt
    if (own || hostWasOn) renderHosted (buffer, out, n, riff.mixLead);
    preview.setLevel (0.63f * riff.mixLead, true);
    if (! own && riff.preview) preview.render (buffer, out, n, bpm);
    else preview.allNotesOff();
    bedSound.setModel (ml::modelFor (riff.bedInst));
    bedSound.setLevel (0.22f * riff.mixChords, false);
    bedSound.render (buffer, bedMidi, n, bpm);
    drums.setKit (ml::kitFor (riff.kit));
    drums.setLevel (riff.mixBeat);
    drums.render (buffer, n);
    // a ceiling, so the part, the pad and the groove together never clip; transparent below -1 dB
    for (int c = 0; c < buffer.getNumChannels(); ++c)
    {
        auto* d = buffer.getWritePointer (c);
        for (int i = 0; i < n; ++i)
            if (const float a = std::abs (d[i]); a > 0.89f) d[i] = std::copysign (0.89f + 0.11f * std::tanh ((a - 0.89f) / 0.11f), d[i]);
    }
    midi.swapWith (out);
}

void MoonlickProcessor::bedOff (juce::MidiBuffer& bedMidi, int offset)
{
    for (int p : bedHeld) bedMidi.addEvent (juce::MidiMessage::noteOff (1, p), offset);
    bedHeld.clear(); bedKey = {};
}

void MoonlickProcessor::emitBacking (const ml::Riff& riff, double ppqStart, double ppqEnd, double perSample, int n, juce::MidiBuffer& bedMidi)
{
    auto offsetOf = [&] (double at) { return juce::jlimit (0, n - 1, (int) std::floor ((at - ppqStart) / perSample)); };
    const bool song = modeSong.load() != 0 && ! riff.arrangement.empty();
    const double L = riff.bars * 4.0;
    // which section and bar of the riff is playing at a given beat
    auto where = [&] (double at, juce::String& sec, int& bar)
    {
        at = std::max (0.0, at);
        if (song)
        {
            const double cyc = L * (double) riff.arrangement.size(), a = std::fmod (at, cyc);
            sec = riff.arrangement[(size_t) juce::jlimit (0, (int) riff.arrangement.size() - 1, (int) (a / L))];
            bar = (int) (std::fmod (a, L) / 4.0);
        }
        else { sec = riff.sec; bar = (int) (std::fmod (at, L) / 4.0); }
    };

    // the pad: the chord being played in (Scaler) if there is one, else the riff's own chords, bar by bar
    if (! riff.chordsOn) bedOff (bedMidi, 0);
    else
    {
        auto update = [&] (double at, int offset)
        {
            juce::String sec; int bar = 0; where (at + 1.0e-6, sec, bar);
            std::vector<int> v; juce::String key;
            if (live.valid())
            {
                key = "live " + juce::String (live.root) + " " + juce::String (live.quality);
                // up to four chord tones between D3 and F#4, nearest the middle, one of each
                std::vector<int> c;
                for (int p = 50; p <= 66; ++p) if (live.has (p)) c.push_back (p);
                std::sort (c.begin(), c.end(), [] (int a, int b) { return std::abs (a - 58) < std::abs (b - 58); });
                std::array<bool, 12> used {};
                for (int p : c) if (v.size() < 4 && ! used[(size_t) ml::pc (p)]) { v.push_back (p); used[(size_t) ml::pc (p)] = true; }
            }
            else
            {
                key = sec + " " + juce::String (bar) + " " + juce::String (std::floor (at / 4.0));
                if (auto it = riff.bed.find (sec); it != riff.bed.end() && bar < (int) it->second.size()) v = it->second[(size_t) bar];
            }
            if (key == bedKey) return;
            for (int p : bedHeld) bedMidi.addEvent (juce::MidiMessage::noteOff (1, p), offset);
            bedHeld = v; bedKey = key;
            const auto vel = (juce::uint8) (sec == "breakdown" ? 44 : 36);
            for (int p : v) bedMidi.addEvent (juce::MidiMessage::noteOn (1, p, vel), offset);
        };
        update (ppqStart, 0);   // starting, or the live chord changed
        for (double b = std::ceil (ppqStart / 4.0) * 4.0; b < ppqEnd; b += 4.0)
            if (b > ppqStart) update (b, offsetOf (b));
    }

    // the groove: the genre's pattern each bar; none in the breakdown, only kick and hats in the intro and outro
    if (riff.beatOn)
    {
        const double swingPpq = riff.swing * 0.25 * 0.5;
        for (double b = std::floor (ppqStart / 4.0) * 4.0; b < ppqEnd; b += 4.0)
        {
            juce::String sec; int bar = 0; where (b + 1.0e-6, sec, bar);
            if (song && sec == "breakdown") continue;
            const bool sparse = song && (sec == "intro" || sec == "outro");
            for (auto& [name, steps] : riff.beat)
            {
                ml::Drum d;
                if (! ml::drumFor (name, d)) continue;
                if (sparse && d != ml::Drum::kick && ! name.startsWith ("hh")) continue;
                const float vel = (d == ml::Drum::kick ? 90.0f : name.startsWith ("hh") || d == ml::Drum::cabasa || d == ml::Drum::tambourine ? 45.0f : 70.0f) / 127.0f;
                for (double st : steps)
                {
                    const double at = b + st * 0.25 + (((int) std::floor (st)) % 2 == 1 ? swingPpq : 0.0);
                    if (at >= ppqStart && at < ppqEnd) drums.trigger (d, vel, offsetOf (at));
                }
            }
        }
    }
}

void MoonlickProcessor::renderHosted (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& notes, int n, float gain)
{
    const juce::ScopedTryLock l (hostLock);
    if (! l.isLocked() || hosted == nullptr) return;
    const bool on = hostedOn.load();
    auto& m = hostMidi;   // preallocated: no memory is allocated on the audio thread
    m.clear();
    if (on) m.addEvents (notes, 0, n, 0);
    else for (int ch = 1; ch <= 16; ++ch) m.addEvent (juce::MidiMessage::allNotesOff (ch), 0);   // it was just switched off
    if (on && ! hostWasOn) m.addEvent (juce::MidiMessage::allNotesOff (1), 0);
    hostWasOn = on;
    if (hostBuf.getNumSamples() < n) hostBuf.setSize (hostBuf.getNumChannels(), n, false, false, true);
    for (int done = 0; done < n;)
    {
        const int len = juce::jmin (n - done, hostBuf.getNumSamples());
        juce::AudioBuffer<float> chunk (hostBuf.getArrayOfWritePointers(), hostBuf.getNumChannels(), len);
        chunk.clear();
        auto& part = hostPart;
        part.clear();
        part.addEvents (m, done, len, -done);
        hosted->setPlayHead (getPlayHead());
        hosted->processBlock (chunk, part);
        const int outs = juce::jmin (2, hosted->getTotalNumOutputChannels());
        if (on && outs > 0)
            for (int c = 0; c < buffer.getNumChannels(); ++c)
                buffer.addFrom (c, done, chunk, juce::jmin (c, outs - 1), 0, len, gain);
        done += len;
    }
}

void MoonlickProcessor::handleAsyncUpdate()
{
    const auto want = wantedOwn;
    if (want.isEmpty()) { hostedOn = false; ownError = {}; openWhenLoaded = false; return; }   // keep it loaded, in case it comes back
    if (want == hostedId && hosted != nullptr)
    {
        if (pendingStateId == want && pendingState.getSize() > 0)   // a saved state for the plugin that is already loaded
            hosted->setStateInformation (pendingState.getData(), (int) pendingState.getSize());
        pendingState.reset(); pendingStateId = {};
        hostedOn = true; ownError = {};
        if (std::exchange (openWhenLoaded, false)) openOwnWindow();
        return;
    }

    auto desc = catalog->find (want);
    if (! desc.has_value())
    {
        hostedOn = false;
        if (! catalog->checkedThisSession() || catalog->isScanning())
        {
            catalog->lookForNew();   // maybe it's new (or this is a new computer): look, then try again when that's done
            ownError = {};
            return;
        }
        openWhenLoaded = false;
        ownError = "couldn't find that plugin. Try Rescan";
        return;
    }
    juce::String err;
    auto inst = catalog->formats().createPluginInstance (*desc, sampleRate, blockSize, err);
    if (inst == nullptr)
    {
        hostedOn = false; openWhenLoaded = false;
        ownError = desc->name + " didn't load" + (err.isNotEmpty() ? ": " + err : juce::String());
        return;
    }
    inst->enableAllBuses();
    inst->setPlayHead (getPlayHead());
    inst->prepareToPlay (sampleRate, blockSize);
    if (pendingStateId == want && pendingState.getSize() > 0)
        inst->setStateInformation (pendingState.getData(), (int) pendingState.getSize());
    pendingState.reset(); pendingStateId = {};

    ownWindow.reset();
    {
        const juce::ScopedLock l (hostLock);
        std::swap (hosted, inst);
        hostBuf.setSize (juce::jmax (2, hosted->getTotalNumInputChannels(), hosted->getTotalNumOutputChannels()), blockSize);
        hostedId = want;
        hostWasOn = false;
    }
    hostedOn = true; ownError = {};
    inst.reset();   // the previous plugin, if any, outside the lock
    cacheOwnState();
    if (std::exchange (openWhenLoaded, false)) openOwnWindow();
}

void MoonlickProcessor::cacheOwnState()
{
    // runs on the message thread, where VST3 plugins expect to be asked for their state
    if (ownWindow == nullptr) stopTimer();
    if (hosted == nullptr || hostedId != wantedOwn) return;
    juce::MemoryBlock mb;
    hosted->getStateInformation (mb);
    const juce::ScopedLock l (cacheLock);
    ownStateCache = std::move (mb);
}

namespace
{
struct OwnWindow : juce::DocumentWindow
{
    OwnWindow (const juce::String& name, juce::AudioProcessorEditor* ed, std::function<void()> close)
        : juce::DocumentWindow (name, juce::Colours::black, juce::DocumentWindow::closeButton), onClose (std::move (close))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (ed, true);
        setResizable (ed->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setAlwaysOnTop (true);
        setVisible (true);
    }
    void closeButtonPressed() override { if (onClose) onClose(); }
    std::function<void()> onClose;
};
}

void MoonlickProcessor::openOwnWindow()
{
    if (wantedOwn.isEmpty()) return;
    if (! hostedOn.load() || hosted == nullptr || hostedId != wantedOwn) { openWhenLoaded = true; return; }   // still loading
    if (ownWindow != nullptr) { ownWindow->setMinimised (false); ownWindow->toFront (true); return; }
    if (! hosted->hasEditor()) { ownError = hosted->getName() + " has no window of its own"; return; }
    if (auto* ed = hosted->createEditorAndMakeActive())
    {
        juce::WeakReference<MoonlickProcessor> self (this);
        ownWindow = std::make_unique<OwnWindow> (hosted->getName() + " (Moonlick)", ed, [self]
        {
            juce::MessageManager::callAsync ([self] { if (auto* p = self.get()) { p->ownWindow.reset(); p->cacheOwnState(); } });
        });
        startTimer (4000);   // keep a fresh copy of its settings while you change them
    }
}

void MoonlickProcessor::emitNotes (const ml::Riff& riff, double ppqStart, double ppqEnd, double perSample, int n, juce::MidiBuffer& out)
{
    auto offsetOf = [&] (double ppqAt) { return juce::jlimit (0, n - 1, (int) std::floor ((ppqAt - ppqStart) / perSample)); };

    // note-offs that fall inside this block
    for (size_t i = 0; i < active.size();)
    {
        if (active[i].endPpq < ppqEnd)
        {
            out.addEvent (juce::MidiMessage::noteOff (1, active[i].pitch), offsetOf (active[i].endPpq));
            active[i] = active.back(); active.pop_back();
        }
        else ++i;
    }

    const double L = riff.bars * 4.0;
    const bool song = modeSong.load() != 0;
    const int parts = song ? (int) riff.arrangement.size() : 1;
    const double cycle = L * parts;
    const double swingPpq = riff.swing * 0.25 * 0.5;

    for (double base = std::floor (ppqStart / cycle) * cycle; base < ppqEnd; base += cycle)
        for (int k = 0; k < parts; ++k)
        {
            const juce::String sec = song ? riff.arrangement[(size_t) k] : riff.sec;
            const auto* notes = riff.notesFor (sec);
            if (notes == nullptr) continue;
            const double secBase = base + k * L;
            if (secBase > ppqEnd || secBase + L + 1.0 < ppqStart) continue;
            for (const auto& note : *notes)
            {
                const double start = secBase + note.t * 0.25 + (((int) std::floor (note.t)) % 2 == 1 ? swingPpq : 0.0);
                if (start < ppqStart || start >= ppqEnd) continue;
                const int bar = (int) std::floor (note.t / 16.0);
                const int pitch = juce::jlimit (0, 127, ml::fitNote (note, riff.chordAt (sec, bar), live, riff));
                const int off = offsetOf (start);
                for (size_t i = 0; i < active.size(); ++i)   // retrigger: close the same pitch first
                    if (active[i].pitch == pitch) { out.addEvent (juce::MidiMessage::noteOff (1, pitch), off); active[i] = active.back(); active.pop_back(); break; }
                out.addEvent (juce::MidiMessage::noteOn (1, pitch, (juce::uint8) note.v), off);
                if (active.size() < 128) active.push_back ({ pitch, start + std::max (0.05, note.len * 0.25 - 0.01) });
            }
        }
}

void MoonlickProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree t ("Moonlick");
    { const juce::ScopedLock l (stateLock); t.setProperty ("riff", riffJson, nullptr); t.setProperty ("ui", uiState, nullptr); }
    // your own instrument and its settings (its sound, preset, ...)
    if (wantedOwn.isNotEmpty())
    {
        t.setProperty ("own", wantedOwn, nullptr);
        if (pendingStateId == wantedOwn && pendingState.getSize() > 0)   // not loaded yet: keep what the project had
            t.setProperty ("ownState", pendingState.toBase64Encoding(), nullptr);
        else if (hosted != nullptr && hostedId == wantedOwn)
        {
            // VST3 plugins want to be asked on the message thread; a host saving from another thread gets the copy
            // made the last time it was (asking from here could deadlock with the plugin's own message-thread lock)
            if (juce::MessageManager::existsAndIsCurrentThread()) cacheOwnState();
            const juce::ScopedLock l (cacheLock);
            if (ownStateCache.getSize() > 0) t.setProperty ("ownState", ownStateCache.toBase64Encoding(), nullptr);
        }
    }
    juce::MemoryOutputStream os (dest, false);
    t.writeToStream (os);
}

void MoonlickProcessor::setStateInformation (const void* data, int size)
{
    auto t = juce::ValueTree::readFromData (data, (size_t) size);
    if (! t.isValid()) return;
    pendingState.reset(); pendingStateId = {};
    const auto own = t.getProperty ("own").toString();
    if (own.isNotEmpty() && t.hasProperty ("ownState"))
    {
        pendingState.fromBase64Encoding (t.getProperty ("ownState").toString());
        pendingStateId = own;
    }
    const auto r = t.getProperty ("riff").toString();
    if (r.isNotEmpty()) setRiff (juce::JSON::parse (r));
    triggerAsyncUpdate();
    setUiState (t.getProperty ("ui").toString());
}

juce::AudioProcessorEditor* MoonlickProcessor::createEditor() { return new MoonlickEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MoonlickProcessor(); }
