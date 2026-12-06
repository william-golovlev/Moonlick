#include "RiffEngine.h"
#include <cmath>

namespace ml
{
static const char* noteNames[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

const std::vector<QualityDef>& chordQualities()
{
    static const std::vector<QualityDef> q {
        { "",     { 0, 4, 7 } },     { "m",    { 0, 3, 7 } },     { "7",    { 0, 4, 7, 10 } },
        { "maj7", { 0, 4, 7, 11 } }, { "m7",   { 0, 3, 7, 10 } }, { "6",    { 0, 4, 7, 9 } },
        { "sus2", { 0, 2, 7 } },     { "sus4", { 0, 5, 7 } },     { "dim",  { 0, 3, 6 } },
        { "m7b5", { 0, 3, 6, 10 } }, { "7sus4",{ 0, 5, 7, 10 } }, { "maj9", { 0, 4, 7, 11, 2 } },
        { "m9",   { 0, 3, 7, 10, 2 } }
    };
    return q;
}

const std::vector<Note>* Riff::notesFor (const juce::String& s) const
{
    auto it = sections.find (s);
    return it == sections.end() ? nullptr : &it->second;
}

Chord Riff::chordAt (const juce::String& s, int bar) const
{
    auto it = chords.find (s);
    if (it == chords.end() || it->second.empty()) return {};
    return it->second[(size_t) (bar % (int) it->second.size())];
}

std::shared_ptr<Riff> riffFromVar (const juce::var& v)
{
    auto r = std::make_shared<Riff>();
    if (! v.isObject()) return r;
    r->bars = juce::jlimit (1, 64, (int) v.getProperty ("bars", 4));
    r->sec = v.getProperty ("sec", "main").toString();
    r->role = v.getProperty ("role", "lead").toString();
    r->mode = v.getProperty ("mode", "loop").toString();
    r->inst = v.getProperty ("inst", "nylon").toString();
    r->own = v.getProperty ("own", "").toString();
    r->key = ((int) v.getProperty ("key", 9) % 12 + 12) % 12;
    r->bpm = juce::jlimit (30.0, 300.0, (double) v.getProperty ("bpm", 100.0));
    r->swing = juce::jlimit (0.0, 1.0, (double) v.getProperty ("swing", 0.0));
    r->preview = (bool) v.getProperty ("preview", true);

    r->bedInst = v.getProperty ("bedInst", "pad").toString();
    r->kit = v.getProperty ("kit", "punchy").toString();
    if (auto* mix = v.getProperty ("mix", {}).getDynamicObject())
    {
        auto vol = [mix] (const char* k) { return (float) juce::jlimit (0.0, 2.5, mix->hasProperty (k) ? (double) mix->getProperty (k) : 1.0); };   // up to +8 dB
        r->mixLead = vol ("lead"); r->mixChords = vol ("chords"); r->mixBeat = vol ("beat");
    }
    if (auto* obj = v.getProperty ("bed", {}).getDynamicObject())
    {
        r->chordsOn = true;
        for (auto& prop : obj->getProperties())
        {
            std::vector<std::vector<int>> bars;
            if (auto* arr = prop.value.getArray())
                for (auto& bar : *arr)
                {
                    std::vector<int> ps;
                    if (auto* a = bar.getArray()) for (auto& p : *a) ps.push_back (juce::jlimit (0, 127, (int) p));
                    bars.push_back (std::move (ps));
                }
            r->bed[prop.name.toString()] = std::move (bars);
        }
    }
    if (auto* obj = v.getProperty ("beat", {}).getDynamicObject())
    {
        r->beatOn = true;
        for (auto& prop : obj->getProperties())
        {
            std::vector<double> steps;
            if (auto* arr = prop.value.getArray()) for (auto& st : *arr) steps.push_back ((double) st);
            r->beat.emplace_back (prop.name.toString(), std::move (steps));
        }
    }

    if (auto* sc = v.getProperty ("scale", {}).getArray())
        for (auto& s : *sc) r->scale[(size_t) pc ((int) s)] = true;

    if (auto* obj = v.getProperty ("sections", {}).getDynamicObject())
        for (auto& prop : obj->getProperties())
        {
            std::vector<Note> notes;
            if (auto* arr = prop.value.getArray())
                for (auto& n : *arr)
                    if (auto* a = n.getArray(); a != nullptr && a->size() >= 4)
                        notes.push_back ({ (double) (*a)[0], (double) (*a)[1], juce::jlimit (0, 127, (int) (*a)[2]), juce::jlimit (1, 127, (int) (*a)[3]) });
            r->sections[prop.name.toString()] = std::move (notes);
        }

    if (auto* obj = v.getProperty ("chords", {}).getDynamicObject())
        for (auto& prop : obj->getProperties())
        {
            std::vector<Chord> cs;
            if (auto* arr = prop.value.getArray())
                for (auto& c : *arr)
                    if (auto* a = c.getArray(); a != nullptr && a->size() >= 2)
                    {
                        Chord ch; ch.root = pc ((int) (*a)[0]);
                        for (int i = 1; i < a->size(); ++i) ch.pcs[(size_t) pc ((int) (*a)[i])] = true;
                        cs.push_back (ch);
                    }
            r->chords[prop.name.toString()] = std::move (cs);
        }

    if (auto* arr = v.getProperty ("arrangement", {}).getArray())
        for (auto& s : *arr) r->arrangement.push_back (s.toString());
    if (r->arrangement.empty()) r->arrangement.push_back (r->sec);
    return r;
}

Chord detectChord (const std::vector<int>& held)
{
    Chord best;
    if (held.empty()) return best;
    std::array<double, 12> w {};
    int low = 128;
    for (int p : held) { w[(size_t) pc (p)] += 1.0; low = std::min (low, p); }
    double tot = 0; for (auto x : w) tot += x;
    double bestScore = -1e9;
    const auto& qs = chordQualities();
    for (int r = 0; r < 12; ++r)
        for (int qi = 0; qi < (int) qs.size(); ++qi)
        {
            std::array<bool, 12> set {};
            for (int iv : qs[(size_t) qi].intervals) set[(size_t) ((r + iv) % 12)] = true;
            double s = 0;
            for (int k = 0; k < 12; ++k) s += set[(size_t) k] ? w[(size_t) k] : -0.7 * w[(size_t) k];
            for (int k = 0; k < 12; ++k) if (set[(size_t) k] && w[(size_t) k] == 0) s -= tot * 0.12;
            if (pc (low) == r) s += tot * 0.25;
            if (s > bestScore) { bestScore = s; best.root = r; best.quality = qi; best.pcs = set; }
        }
    return best;
}

juce::String chordName (const Chord& c)
{
    if (! c.valid()) return {};
    return juce::String (noteNames[c.root]) + chordQualities()[(size_t) c.quality].name;
}

static int nearestChordTone (int p, const Chord& c)
{
    for (int d = 0; d <= 6; ++d)
    {
        if (c.has (p - d)) return p - d;
        if (c.has (p + d)) return p + d;
    }
    return p;
}

int fitNote (const Note& n, const Chord& rc, const Chord& live, const Riff& r)
{
    if (! live.valid()) return n.p;
    const bool chordal = r.role == "chord" || r.role == "pick" || r.role == "pad" || r.role == "bass" || r.role == "arp" || r.role == "ost";
    int p = n.p;

    if (chordal && rc.valid())
    {
        int d = pc (live.root - rc.root);
        if (d > 6) d -= 12;
        p += d;                       // the figure moves with the chord
    }

    const bool strong = std::fmod (n.t, 8.0) == 0.0 || n.len >= 4.0 || r.role == "bass" || r.role == "pad" || r.role == "chord";
    if (strong)
        return live.has (p) ? p : nearestChordTone (p, live);

    if (live.has (p)) return p;
    // a scale note right next to a chord tone that is outside the key would clash (G against E major's G#)
    for (int d : { 1, -1 })
        if (live.has (p + d) && ! r.inScale (p + d)) return p + d;
    if (r.inScale (p)) return p;
    for (int d : { -1, 1 })
        if (r.inScale (p + d) || live.has (p + d)) return p + d;
    return nearestChordTone (p, live);
}
}
