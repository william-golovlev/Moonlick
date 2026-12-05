#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <BinaryData.h>
#include <cmath>

MoonlickProcessor::MoonlickProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    active.reserve (128);
    for (int i = 0; i < 12; ++i) preview.addVoice (new PreviewVoice());
    preview.addSound (new PreviewSound());
    // a starting riff so the plugin plays something before the UI is ever opened
    setRiff (juce::JSON::parse (juce::String::fromUTF8 (BinaryData::defaultriff_json, BinaryData::defaultriff_jsonSize)));
}

bool MoonlickProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void MoonlickProcessor::prepareToPlay (double sr, int)
{
    sampleRate = sr;
    preview.setCurrentPlaybackSampleRate (sr);
    active.clear(); wasRunning = false; lastPpqEnd = -1.0;
}

void MoonlickProcessor::setRiff (const juce::var& v)
{
    auto r = ml::riffFromVar (v);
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
    juce::MidiBuffer out;

    if (! run)
    {
        if (wasRunning) allNotesOff (out, 0);
        wasRunning = false; playingNow = false; lastPpqEnd = -1.0;
    }
    else
    {
        if (! hostPlaying) { ppq = internalPpq; internalPpq += n / sampleRate * bpm / 60.0; }
        else modeSong = riff.mode == "song" ? 1 : 0;
        const double perSample = bpm / 60.0 / sampleRate, ppqEnd = ppq + n * perSample;
        if (wasRunning && std::abs (ppq - lastPpqEnd) > 0.05) allNotesOff (out, 0); // the host jumped
        emitNotes (riff, ppq, ppqEnd, perSample, n, out);
        lastPpqEnd = ppqEnd; wasRunning = true; playingNow = true;

        const double L = riff.bars * 4.0;
        if (modeSong.load())
        {
            const double cyc = L * (double) riff.arrangement.size(), at = std::fmod (std::max (0.0, ppq), cyc);
            posSection = (int) (at / L); posStep = std::fmod (at, L) * 4.0;
        }
        else { posSection = -1; posStep = std::fmod (std::max (0.0, ppq), L) * 4.0; }
    }

    // 3) hear it (optional) and send it on
    if (riff.preview)
    {
        previewMidi.clear();
        previewMidi.addEvents (out, 0, n, 0);
        preview.renderNextBlock (buffer, previewMidi, 0, n);
    }
    else if (! out.isEmpty()) preview.allNotesOff (0, false);
    midi.swapWith (out);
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
    juce::MemoryOutputStream os (dest, false);
    t.writeToStream (os);
}

void MoonlickProcessor::setStateInformation (const void* data, int size)
{
    auto t = juce::ValueTree::readFromData (data, (size_t) size);
    if (! t.isValid()) return;
    const auto r = t.getProperty ("riff").toString();
    if (r.isNotEmpty()) setRiff (juce::JSON::parse (r));
    setUiState (t.getProperty ("ui").toString());
}

juce::AudioProcessorEditor* MoonlickProcessor::createEditor() { return new MoonlickEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MoonlickProcessor(); }
