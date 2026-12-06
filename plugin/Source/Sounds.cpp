#include "Sounds.h"
#include <cmath>

namespace ml
{
namespace
{
constexpr float twoPi = juce::MathConstants<float>::twoPi;
inline float mtof (float m) { return 440.0f * std::exp2 ((m - 69.0f) / 12.0f); }
// per-sample multiplier that falls by 60 dB in `seconds`
inline float decayMult (float seconds, float sr) { return seconds <= 0 ? 0.0f : std::pow (0.001f, 1.0f / (seconds * sr)); }

struct Svf   // Zavalishin's TPT state-variable filter
{
    float g = 0, k = 1, a1 = 0, a2 = 0, a3 = 0, ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0;
    void set (float fc, float q, float sr)
    {
        g = std::tan (juce::MathConstants<float>::pi * juce::jlimit (20.0f, sr * 0.45f, fc) / sr);
        k = 1.0f / q; a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    void process (float x)
    {
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2 * v1 - ic1; ic2 = 2 * v2 - ic2; lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
    void reset() { ic1 = ic2 = 0; }
};

inline float blep (float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

struct Sound : juce::SynthesiserSound
{
    bool appliesToNote (int) override { return true; }
    bool appliesToChannel (int) override { return true; }
};

class Voice : public juce::SynthesiserVoice
{
public:
    explicit Voice (const std::atomic<int>& m) : modelRef (m) { line.assign (lineSize, 0.0f); }
    bool canPlaySound (juce::SynthesiserSound*) override { return true; }
    void pitchWheelMoved (int) override {}
    void controllerMoved (int, int) override {}
    void startNote (int note, float velocity, juce::SynthesiserSound*, int) override;
    void stopNote (float, bool allowTail) override
    {
        if (allowTail) released = true;
        else { clearCurrentNote(); level = 0; }
    }
    void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override
    {
        if (! isVoiceActive()) return;
        auto* L = out.getWritePointer (0);
        auto* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
        for (int i = start; i < start + num; ++i)
        {
            const float s = tick();
            L[i] += s * panL;
            if (R != nullptr) R[i] += s * panR;
            if (done) { clearCurrentNote(); break; }
        }
    }

private:
    static constexpr int lineSize = 1 << 14, lineMask = lineSize - 1, maxP = 12, maxO = 4;

    float tick();
    float noise() { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * (1.0f / 2147483648.0f); }
    void partial (float ratio, float amp, float t60)
    {
        if (nP >= maxP) return;
        const double omega = juce::MathConstants<double>::twoPi * f * ratio / sr;
        if (omega >= juce::MathConstants<double>::pi * 0.9) return;   // above Nyquist
        pRe[nP] = 1.0; pIm[nP] = 0.0; pC[nP] = std::cos (omega); pS[nP] = std::sin (omega);
        pAmp[nP] = amp; pMul[nP] = decayMult (t60, sr); ++nP;
    }
    void osc (int type, float ratio, float amp, float cents = 0)
    {
        if (nO >= maxO) return;
        oType[nO] = type; oRatio[nO] = ratio * std::exp2 (cents / 1200.0f); oAmp[nO] = amp; oPh[nO] = (float) nO * 0.37f; ++nO;
    }
    void pluck (float damp, float t60, float bright, float pos);

    const std::atomic<int>& modelRef;
    Model m = Model::nylon;
    float sr = 48000, f = 440, vel = 0.8f, t = 0, dt = 1.0f / 48000, gain = 1, panL = 1, panR = 1;
    uint32_t seed = 22222;
    bool released = false, done = false;

    // amplitude envelope: linear attack, then towards `sus` with the decay, then the release
    float level = 0, attack = 0.002f, sus = 1, dMul = 1, rMul = 0.999f;
    bool inAttack = true;

    // modal partials (struck bars, piano strings, tines), as rotating phasors
    int nP = 0;
    double pRe[maxP] {}, pIm[maxP] {}, pC[maxP] {}, pS[maxP] {};
    float pAmp[maxP] {}, pMul[maxP] {};

    // oscillators for winds and synths: 0 saw, 1 square, 2 triangle, 3 sine
    int nO = 0, oType[maxO] {};
    float oRatio[maxO] {}, oAmp[maxO] {}, oPh[maxO] {};

    // two-operator FM (electric pianos, bells)
    bool fm = false;
    float carPh = 0, modPh = 0, modRatio = 1, index = 0, indexFloor = 0, indexMul = 1;

    // plucked string (Karplus-Strong)
    bool ks = false;
    std::vector<float> line;
    int w = 0;
    float ksLoss = 1, ksDamp = 0.3f, ksLp = 0, ksBuzz = 0, ksDc = 0, ksDcIn = 0;

    // filter, its sweep, a formant, noise, pitch movement
    bool useFilter = false, useFormant = false;
    Svf filt, form, nfilt, body;
    float fc0 = 1000, fc1 = 1000, fcTime = 0.1f, q = 0.7f, formMix = 0, lpMix = 1, bodyMix = 0;
    float noiseAmt = 0, chiff = 0, chiffMul = 0, drive = 0;
    float glide = 0, glideTime = 0.05f, vibDepth = 0, vibRate = 5, vibDelay = 0.3f, tremDepth = 0, tremRate = 5;
    float pitchMul = 1;
    int ctl = 0;
};

void Voice::pluck (float damp, float t60, float bright, float pos)
{
    ks = true; ksDamp = damp; ksLp = 0; ksDc = ksDcIn = 0;
    std::fill (line.begin(), line.end(), 0.0f);
    const int P = juce::jlimit (2, lineSize - 2, (int) std::round (sr / f));
    // per pass around the loop the string loses this much
    ksLoss = std::pow (0.001f, 1.0f / (t60 * f));
    // the pluck: noise, softened by how bright the attack is, with a notch at the plucking point
    std::vector<float> exc ((size_t) P);
    float lp = 0, mean = 0;
    for (auto& e : exc) { lp += bright * (noise() - lp); e = lp; mean += lp; }
    mean /= (float) P;
    const int off = juce::jlimit (1, P - 1, (int) (pos * (float) P));
    w = P + 8;
    std::vector<float> shaped ((size_t) P);
    double energy = 0;
    for (int k = 0; k < P; ++k)
    {
        shaped[(size_t) k] = (exc[(size_t) k] - mean) - 0.8f * (k >= off ? exc[(size_t) (k - off)] - mean : 0.0f);
        energy += shaped[(size_t) k] * shaped[(size_t) k];
    }
    // the same strength of pluck whatever its brightness, without stray spikes
    const float norm = 0.5f / (float) std::sqrt (energy / P + 1.0e-9);
    for (int k = 0; k < P; ++k)
        line[(size_t) ((w - P + k) & lineMask)] = std::tanh (shaped[(size_t) k] * norm * 0.8f) * 1.25f;
}

void Voice::startNote (int note, float velocity, juce::SynthesiserSound*, int)
{
    m = (Model) modelRef.load();
    sr = (float) getSampleRate(); dt = 1.0f / sr;
    vel = juce::jlimit (0.05f, 1.0f, velocity);
    f = mtof ((float) note);
    t = 0; released = done = false; level = 0; inAttack = true;
    nP = nO = 0; fm = ks = useFilter = useFormant = false;
    noiseAmt = chiff = drive = glide = vibDepth = tremDepth = formMix = bodyMix = 0; lpMix = 1;
    filt.reset(); form.reset(); nfilt.reset(); body.reset();
    pitchMul = 1; ctl = 0; seed = 22222u + (uint32_t) note * 7919u;
    // spread notes a little across the stereo field: low notes centre, high notes wider
    const float pan = juce::jlimit (-0.35f, 0.35f, ((float) note - 64.0f) / 60.0f);
    panL = std::sqrt (0.5f - pan * 0.5f) * 1.41f; panR = std::sqrt (0.5f + pan * 0.5f) * 1.41f;

    float A = 0.002f, D = 0, S = 1, Rel = 0.2f;
    const float hi = f / 261.6f;   // 1 at middle C
    switch (m)
    {
        case Model::piano:
        {
            const float base = juce::jlimit (1.5f, 12.0f, 7.0f * std::pow (hi, -0.6f));
            const float B = 0.00035f, tilt = 1.7f - 0.9f * vel;
            for (int n = 1; n <= 8; ++n)
                partial ((float) n * std::sqrt (1.0f + B * (float) (n * n)), std::pow ((float) n, -tilt), base / (1.0f + 0.55f * (float) (n - 1)));
            partial (1.0008f, 0.45f, base * 0.8f);   // the second string, slightly out: a slow beat
            partial (2.0021f, 0.2f, base * 0.5f);
            noiseAmt = 0.25f * vel; chiffMul = decayMult (0.012f, sr); chiff = 1;
            nfilt.set (f * 3, 1.0f, sr);
            A = 0.001f; S = 1; Rel = 0.22f; gain = 0.33f;
            break;
        }
        case Model::rhodes:
            fm = true; modRatio = 1; index = 0.6f + 2.6f * vel * vel; indexFloor = 0.25f; indexMul = decayMult (1.4f, sr);
            partial (14.0f, 0.2f * vel, 0.07f);           // the tine's bell
            A = 0.002f; S = 0; D = juce::jlimit (1.6f, 6.0f, 4.5f * std::pow (hi, -0.5f)); Rel = 0.25f; gain = 0.42f;
            break;
        case Model::wurli:
            fm = true; modRatio = 1; index = 1.0f + 2.2f * vel; indexFloor = 0.6f; indexMul = decayMult (0.9f, sr);
            drive = 1.8f; tremDepth = 0.16f; tremRate = 5.6f;
            A = 0.002f; S = 0; D = juce::jlimit (1.2f, 4.0f, 3.0f * std::pow (hi, -0.5f)); Rel = 0.14f; gain = 0.42f;
            break;
        case Model::nylon:
            pluck (0.42f - 0.12f * vel, juce::jlimit (1.2f, 6.0f, 4.0f * std::pow (f / 110.0f, -0.5f)), 0.18f + 0.3f * vel, 0.18f);
            body.set (180.0f, 1.2f, sr); bodyMix = 0.5f;
            A = 0.0005f; Rel = 0.35f; gain = 0.55f;
            break;
        case Model::steel:   // lap steel: bright, long, slides into the note, sings with vibrato
            pluck (0.2f, 7.0f, 0.5f + 0.3f * vel, 0.12f);
            glide = -1.0f; glideTime = 0.07f; vibDepth = 0.12f; vibRate = 5.4f; vibDelay = 0.25f;
            A = 0.0005f; Rel = 0.45f; gain = 0.5f;
            break;
        case Model::sitar:   // bright string with the bridge's buzz and a bend into the note
            pluck (0.14f, 5.0f, 0.7f, 0.08f);
            ksBuzz = 0.012f; glide = -1.5f; glideTime = 0.12f; vibDepth = 0.08f; vibRate = 6.0f; vibDelay = 0.35f;
            A = 0.0005f; Rel = 0.6f; gain = 0.45f;
            break;
        case Model::harp:    // round, ringing strings that keep sounding after the note
            pluck (0.3f, juce::jlimit (2.0f, 8.0f, 6.0f * std::pow (f / 220.0f, -0.4f)), 0.3f + 0.2f * vel, 0.32f);
            A = 0.001f; Rel = 1.4f; gain = 0.6f;
            break;
        case Model::bass:    // upright pizzicato: a dark, short pluck with a woody thump
            pluck (0.55f, 1.6f, 0.08f + 0.08f * vel, 0.25f);
            partial (1.0f, 0.5f, 0.7f);
            body.set (110.0f, 1.0f, sr); bodyMix = 0.4f;
            A = 0.001f; Rel = 0.15f; gain = 0.8f;
            break;
        case Model::kalimba:
            partial (1.0f, 1.0f, 1.8f); partial (5.4f, 0.28f * vel, 0.22f); partial (11.1f, 0.12f * vel, 0.07f);
            noiseAmt = 0.3f * vel; chiffMul = decayMult (0.004f, sr); chiff = 1; nfilt.set (3500.0f, 0.8f, sr);
            A = 0.0005f; Rel = 1.0f; gain = 0.45f;
            break;
        case Model::marimba:
        {
            const float t1 = juce::jlimit (0.35f, 2.5f, 1.4f * std::pow (hi, -0.7f));
            partial (1.0f, 1.0f, t1); partial (4.0f, 0.35f * vel, t1 * 0.25f); partial (9.9f, 0.12f * vel, t1 * 0.08f);
            noiseAmt = 0.25f * vel; chiffMul = decayMult (0.008f, sr); chiff = 1; nfilt.set (700.0f, 0.7f, sr);
            A = 0.001f; Rel = 0.5f; gain = 0.5f;
            break;
        }
        case Model::vibes:
            partial (1.0f, 1.0f, 5.0f); partial (4.0f, 0.3f * vel, 1.1f); partial (10.0f, 0.1f * vel, 0.25f);
            tremDepth = 0.32f; tremRate = 4.6f;
            A = 0.001f; Rel = 0.7f; gain = 0.42f;
            break;
        case Model::handpan: // soft hand strike on a tuned steel field: octave and twelfth overtones that beat slowly
            partial (1.0f, 1.0f, 3.6f); partial (2.0f, 0.45f, 2.2f); partial (2.003f, 0.12f, 2.0f); partial (3.0f, 0.22f * vel, 1.2f);
            noiseAmt = 0.4f * vel; chiffMul = decayMult (0.01f, sr); chiff = 1; nfilt.set (320.0f, 0.8f, sr);
            A = 0.004f; Rel = 1.3f; gain = 0.4f;
            break;
        case Model::bell:
            fm = true; modRatio = 3.5f; index = 2.4f * vel; indexFloor = 0.1f; indexMul = decayMult (1.2f, sr);
            A = 0.001f; S = 0; D = 1.9f; Rel = 0.6f; gain = 0.38f;
            break;
        case Model::sax:     // reedy saw/square through a breathy mouth, scoops in, vibrato on long notes
            osc (0, 1, 0.75f); osc (1, 1, 0.25f, 3);
            useFilter = true; fc0 = f * (2.5f + 6.0f * vel); fc1 = f * (2.0f + 4.5f * vel); fcTime = 0.25f; q = 1.1f;
            useFormant = true; form.set (1250.0f, 2.2f, sr); formMix = 0.6f;
            noiseAmt = 0.05f + 0.05f * (1 - vel); nfilt.set (2400.0f, 1.0f, sr);
            glide = -0.5f; glideTime = 0.06f; vibDepth = 0.16f; vibRate = 5.2f; vibDelay = 0.3f; drive = 1.4f;
            A = 0.04f; S = 0.85f; D = 0.5f; Rel = 0.09f; gain = 0.34f;
            break;
        case Model::trumpet: // Harmon-muted: thin, nasal and close
            osc (0, 1, 1.0f);
            useFilter = true; fc0 = f * 14; fc1 = f * 8; fcTime = 0.08f; q = 0.8f;
            useFormant = true; form.set (1750.0f, 4.5f, sr); formMix = 1.6f; lpMix = 0.2f;
            noiseAmt = 0.025f; nfilt.set (3000.0f, 1.2f, sr);
            vibDepth = 0.08f; vibRate = 5.6f; vibDelay = 0.35f; drive = 1.2f;
            A = 0.025f; S = 0.8f; D = 0.4f; Rel = 0.07f; gain = 0.36f;
            break;
        case Model::flute:   // nearly pure tone with breath and a chiff at the start
            osc (3, 1, 1.0f); osc (3, 2, 0.18f); osc (3, 3, 0.06f);
            noiseAmt = 0.1f; nfilt.set (juce::jmin (f * 2.0f, 6000.0f), 1.5f, sr); chiff = 1; chiffMul = decayMult (0.05f, sr);
            vibDepth = 0.1f; vibRate = 5.0f; vibDelay = 0.35f;
            A = 0.06f; S = 0.9f; D = 0.6f; Rel = 0.12f; gain = 0.42f;
            break;
        case Model::panflute:
            osc (3, 1, 1.0f); osc (3, 3, 0.05f);
            noiseAmt = 0.22f; nfilt.set (juce::jmin (f * 1.5f, 5000.0f), 1.0f, sr); chiff = 1.6f; chiffMul = decayMult (0.07f, sr);
            vibDepth = 0.06f; vibRate = 4.8f; vibDelay = 0.4f;
            A = 0.04f; S = 0.85f; D = 0.5f; Rel = 0.15f; gain = 0.42f;
            break;
        case Model::pad:
            osc (0, 1, 0.5f, -13); osc (0, 1, 0.5f, 13); osc (0, 1, 0.4f, 4); osc (2, 2, 0.3f);
            useFilter = true; fc0 = 700; fc1 = 1300; fcTime = 2.0f; q = 0.7f;
            A = 0.7f; S = 1; Rel = 1.4f; gain = 0.2f;
            break;
        case Model::pluck:
            osc (0, 1, 0.6f, -7); osc (0, 1, 0.6f, 7);
            useFilter = true; fc0 = 400 + vel * 4200; fc1 = 500; fcTime = 0.28f; q = 3.0f;
            A = 0.003f; S = 0; D = 0.55f; Rel = 0.2f; gain = 0.42f;
            break;
        case Model::saw:
            osc (0, 1, 0.5f, -9); osc (0, 1, 0.5f, 9); osc (1, 0.5f, 0.35f);
            useFilter = true; fc0 = fc1 = 1300 + 1600 * vel; q = 1.4f;
            vibDepth = 0.15f; vibRate = 5.2f; vibDelay = 0.3f;
            A = 0.025f; S = 1; Rel = 0.3f; gain = 0.3f;
            break;
        case Model::acid:
            osc (0, 1, 1.0f);
            useFilter = true; fc0 = 240 + (vel > 0.8f ? 2600.0f : 1300.0f) * vel; fc1 = 260; fcTime = 0.2f; q = 8.0f; drive = 2.5f;
            A = 0.004f; S = 1; Rel = 0.05f; gain = 0.32f;
            break;
        case Model::stab:
            osc (0, 1, 0.5f, -11); osc (0, 1, 0.5f, 11); osc (1, 1, 0.35f);
            useFilter = true; fc0 = 2600 * (0.6f + 0.4f * vel); fc1 = 800; fcTime = 0.22f; q = 2.0f;
            A = 0.003f; S = 0.35f; D = 0.25f; Rel = 0.15f; gain = 0.32f;
            break;
        case Model::count: break;
    }
    attack = juce::jmax (A, 0.0005f); sus = S; dMul = D > 0 ? decayMult (D, sr) : 1.0f; rMul = decayMult (Rel, sr);
    if (useFilter) filt.set (fc0, q, sr);
    // level trims, measured with MoonlickSoundTest so every instrument sits at about the same loudness
    static const float trimDb[] = { -10.8f, -6.5f, -5.9f,  1.4f, 2.4f, 9.0f, 0.7f, -8.2f,  -5.8f, -3.7f, -7.0f, -7.9f, -4.5f,
                                    -8.4f, -10.1f, -11.8f, -11.4f,  1.3f, 0.3f, -6.2f, -12.4f, 0.5f };
    static_assert (sizeof (trimDb) / sizeof (trimDb[0]) == (size_t) Model::count);
    gain *= juce::Decibels::decibelsToGain (trimDb[(int) m]) * (0.35f + 0.65f * vel);
}

float Voice::tick()
{
    t += dt;
    // control rate: pitch movement and the filter sweep every 16 samples
    if ((ctl++ & 15) == 0)
    {
        float semis = 0;
        if (glide != 0 && t < glideTime) semis += glide * (1.0f - t / glideTime);
        if (vibDepth > 0 && t > vibDelay)
            semis += vibDepth * juce::jmin (1.0f, (t - vibDelay) / 0.4f) * std::sin (twoPi * vibRate * t);
        pitchMul = std::exp2 (semis / 12.0f);
        if (useFilter)
        {
            const float fc = t < fcTime ? fc0 * std::pow (fc1 / fc0, t / fcTime) : fc1;
            filt.set (fc, q, sr);
        }
    }

    // amplitude envelope
    if (released) { level *= rMul; if (inAttack) inAttack = false; }
    else if (inAttack) { level += dt / attack; if (level >= 1) { level = 1; inAttack = false; } }
    else level = sus + (level - sus) * dMul;
    if ((! inAttack && level < 0.0002f) && (released || sus == 0)) { done = true; return 0; }

    float s = 0;

    for (int i = 0; i < nP; ++i)
    {
        const double re = pRe[i] * pC[i] - pIm[i] * pS[i], im = pRe[i] * pS[i] + pIm[i] * pC[i];
        pRe[i] = re; pIm[i] = im;
        s += (float) im * pAmp[i];
        pAmp[i] *= pMul[i];
    }

    if (nO > 0)
    {
        float o = 0;
        for (int i = 0; i < nO; ++i)
        {
            const float inc = juce::jmin (0.45f, f * oRatio[i] * pitchMul * dt);
            float& ph = oPh[i];
            switch (oType[i])
            {
                case 0: o += oAmp[i] * (2 * ph - 1 - blep (ph, inc)); break;
                case 1: { float p2 = ph + 0.5f; if (p2 >= 1) p2 -= 1;
                          o += oAmp[i] * ((2 * ph - 1 - blep (ph, inc)) - (2 * p2 - 1 - blep (p2, inc))) * 0.5f; break; }
                case 2: o += oAmp[i] * (ph < 0.5f ? 4 * ph - 1 : 3 - 4 * ph); break;
                default: o += oAmp[i] * std::sin (twoPi * ph); break;
            }
            ph += inc; if (ph >= 1) ph -= 1;
        }
        s += o;
    }

    if (fm)
    {
        const float mod = std::sin (twoPi * modPh) * index;
        s += std::sin (twoPi * carPh + mod);
        carPh += f * dt; if (carPh >= 1) carPh -= 1;
        modPh += f * modRatio * dt; if (modPh >= 1) modPh -= 1;
        index = indexFloor + (index - indexFloor) * indexMul;
    }

    if (ks)
    {
        // delay = one period, less the loop filter's own delay; the buzz shortens it on loud peaks
        const float lpDelay = ksDamp / (1.0f - ksDamp);
        float D = sr / (f * pitchMul) - lpDelay;
        if (ksBuzz > 0) D *= 1.0f - ksBuzz * juce::jmin (1.0f, std::abs (ksLp) * 3.0f);
        D = juce::jlimit (2.0f, (float) lineSize - 4, D);
        const float rp = (float) w - D;
        const int i0 = (int) std::floor (rp);
        const float fr = rp - (float) i0;
        const float a = line[(size_t) (i0 & lineMask)], b = line[(size_t) ((i0 + 1) & lineMask)];
        const float y = a + (b - a) * fr;
        ksLp = (1 - ksDamp) * y + ksDamp * ksLp;
        line[(size_t) (w & lineMask)] = ksLp * ksLoss;
        w = (w + 1) & lineMask;
        // block DC that the loop can build up
        ksDc = y - ksDcIn + 0.995f * ksDc; ksDcIn = y;
        float k = ksDc;
        if (bodyMix > 0) { body.process (k); k += body.bp * bodyMix; }
        s += k;
    }

    if (noiseAmt > 0)
    {
        nfilt.process (noise());
        const float breath = useFilter || nO > 0 ? noiseAmt : 0.0f;
        s += nfilt.bp * (breath + noiseAmt * chiff * 2.0f);
        chiff *= chiffMul;
    }

    if (useFilter)
    {
        filt.process (s);
        float y = filt.lp * lpMix;
        if (useFormant) { form.process (filt.lp); y += form.bp * formMix; }
        s = y;
    }
    else if (useFormant) { form.process (s); s = s * lpMix + form.bp * formMix; }

    if (drive > 0) s = std::tanh (s * drive) / std::tanh (drive);
    if (tremDepth > 0) s *= 1.0f - tremDepth * (0.5f + 0.5f * std::sin (twoPi * tremRate * t));

    return s * level * gain;
}
}

Model modelFor (const juce::String& id)
{
    static const std::pair<const char*, Model> table[] = {
        { "piano", Model::piano }, { "rhodes", Model::rhodes }, { "wurli", Model::wurli },
        { "nylon", Model::nylon }, { "steel", Model::steel }, { "sitar", Model::sitar }, { "harp", Model::harp }, { "bass", Model::bass },
        { "kalimba", Model::kalimba }, { "marimba", Model::marimba }, { "vibes", Model::vibes }, { "handpan", Model::handpan }, { "arp", Model::bell },
        { "sax", Model::sax }, { "trumpet", Model::trumpet }, { "flute", Model::flute }, { "panflute", Model::panflute },
        { "pad", Model::pad }, { "pluck", Model::pluck }, { "sawlead", Model::saw }, { "acid", Model::acid }, { "stab", Model::stab } };
    for (auto& [name, model] : table)
        if (id == name) return model;
    return Model::nylon;
}

const char* modelName (Model m)
{
    static const char* names[] = { "piano", "rhodes", "wurli", "nylon", "steel", "sitar", "harp", "bass", "kalimba", "marimba", "vibes",
                                   "handpan", "arp", "sax", "trumpet", "flute", "panflute", "pad", "pluck", "sawlead", "acid", "stab" };
    const int i = (int) m;
    return i >= 0 && i < (int) Model::count ? names[i] : "?";
}

PreviewEngine::PreviewEngine()
{
    for (int i = 0; i < 16; ++i) synth.addVoice (new Voice (model));
    synth.addSound (new Sound());
    synth.setNoteStealingEnabled (true);
}

void PreviewEngine::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    synth.setCurrentPlaybackSampleRate (sampleRate);
    bus.setSize (2, juce::jmax (1, maxBlockSize), false, true, true);
    juce::Reverb::Parameters p;
    p.roomSize = 0.62f; p.damping = 0.5f; p.wetLevel = 0.2f; p.dryLevel = 1.0f; p.width = 1.0f;
    reverb.setParameters (p);
    reverb.setSampleRate (sampleRate);
    reverb.reset();
    echoL.assign ((size_t) (sampleRate * 2.1), 0.0f);
    echoR.assign ((size_t) (sampleRate * 2.1), 0.0f);
    echoPos = 0; echoLp = 0;
}

void PreviewEngine::allNotesOff() { synth.allNotesOff (0, false); }

void PreviewEngine::render (juce::AudioBuffer<float>& out, const juce::MidiBuffer& midi, int n, double bpm)
{
    if (bus.getNumSamples() < n) bus.setSize (2, n, false, true, true);   // only if the host broke its promise
    bus.clear (0, n);
    synth.renderNextBlock (bus, midi, 0, n);

    // a soft dotted-eighth echo, ping-ponged, darker on each repeat
    auto* L = bus.getWritePointer (0);
    auto* R = bus.getWritePointer (1);
    const int size = (int) echoL.size();
    if (size > 0 && echoOn)
    {
        const int d = juce::jlimit (1, size - 1, (int) (60.0 / juce::jmax (30.0, bpm) * 0.75 * sr));
        for (int i = 0; i < n; ++i)
        {
            const int rp = (echoPos - d + size) % size;
            const float el = echoL[(size_t) rp], er = echoR[(size_t) rp];
            echoLp += 0.35f * ((L[i] + R[i]) * 0.5f - echoLp);
            echoL[(size_t) echoPos] = echoLp + er * 0.3f;
            echoR[(size_t) echoPos] = el * 0.9f;
            L[i] += el * 0.16f; R[i] += er * 0.16f;
            echoPos = (echoPos + 1) % size;
        }
    }
    reverb.processStereo (L, R, n);
    // round off the odd pluck transient instead of letting it clip
    for (auto* ch : { L, R })
        for (int i = 0; i < n; ++i)
        {
            const float x = ch[i], ax = std::abs (x);
            if (ax > 0.7f) ch[i] = std::copysign (0.7f + 0.3f * std::tanh ((ax - 0.7f) / 0.3f), x);
        }

    for (int c = 0; c < out.getNumChannels(); ++c)
        out.addFrom (c, 0, bus, juce::jmin (c, 1), 0, n, level);
}

// ---------------------------------------------------------------------------------------------------
bool drumFor (const juce::String& name, Drum& out)
{
    static const std::pair<const char*, Drum> table[] = {
        { "kick", Drum::kick }, { "snare", Drum::snare }, { "snare-m", Drum::snare }, { "stick", Drum::stick }, { "stick-m", Drum::stick },
        { "clap", Drum::clap }, { "hhclosed", Drum::hhClosed }, { "hhclosed-short", Drum::hhShort }, { "hhopen", Drum::hhOpen },
        { "ride", Drum::ride }, { "cabasa", Drum::cabasa }, { "shaker", Drum::cabasa }, { "tambourine", Drum::tambourine },
        { "conga-m", Drum::congaMid }, { "conga-h", Drum::congaMid }, { "conga-l", Drum::congaLow } };
    for (auto& [n, d] : table)
        if (name == n) { out = d; return true; }
    return false;
}

Kit kitFor (const juce::String& name)
{
    if (name == "warm") return Kit::warm;
    if (name == "electronic") return Kit::electronic;
    return Kit::punchy;
}

void DrumEngine::prepare (double sampleRate) { sr = (float) sampleRate; reset(); }

void DrumEngine::trigger (Drum d, float velocity, int offset)
{
    // reuse a free slot, else the oldest hit
    Hit* slot = nullptr;
    for (auto& h : hits) if (! h.on) { slot = &h; break; }
    if (slot == nullptr) { slot = &hits[0]; for (auto& h : hits) if (h.t > slot->t) slot = &h; }
    *slot = Hit {};
    slot->on = true; slot->d = d; slot->vel = juce::jlimit (0.05f, 1.0f, velocity); slot->wait = juce::jmax (0, offset);
    static const float pans[] = { 0, 0.05f, -0.15f, 0.1f, 0.3f, 0.3f, 0.3f, -0.35f, -0.4f, 0.4f, -0.25f, -0.25f };
    slot->pan = pans[(int) d];
    for (int i = 0; i < 6; ++i) slot->metal[i] = (float) i * 0.17f;
}

float DrumEngine::tick (Hit& h)
{
    const float t = h.t, dt = 1.0f / sr;
    h.t += dt;
    auto env = [t] (float decay) { return std::exp (-t / decay); };
    auto hp = [&h] (float x, float a) { const float y = a * (h.hp1 + x - h.hpIn); h.hpIn = x; h.hp1 = y; return y; };
    auto bp = [&h, this] (float x, float fc, float q)   // a cheap state-variable band-pass
    {
        const float f = 2.0f * std::sin (juce::MathConstants<float>::pi * juce::jmin (fc, sr * 0.2f) / sr);
        h.bpLow += f * h.bpBand; const float high = x - h.bpLow - h.bpBand / q; h.bpBand += f * high; return h.bpBand;
    };
    auto metallic = [&h, this] (float base)              // six detuned square waves, the 808 hat trick
    {
        static const float ratios[] = { 1.0f, 1.4471f, 1.6170f, 1.9265f, 2.5028f, 2.6637f };
        float s = 0;
        for (int i = 0; i < 6; ++i) { h.metal[i] += base * ratios[i] / sr; if (h.metal[i] >= 1) h.metal[i] -= 1; s += h.metal[i] < 0.5f ? 1.0f : -1.0f; }
        return s / 6.0f;
    };
    float s = 0, len = 1;
    switch (h.d)
    {
        case Drum::kick:
        {
            if (kit == Kit::electronic)   // long 808 boom with a slow pitch drop
            {
                const float f = 46.0f + 80.0f * std::exp (-t / 0.06f);
                h.ph += f / sr; if (h.ph >= 1) h.ph -= 1;
                s = std::sin (juce::MathConstants<float>::twoPi * h.ph) * env (0.6f) * 1.1f + noise() * env (0.002f) * 0.2f;
                s = std::tanh (s * 1.6f); len = 1.6f; break;
            }
            const bool punchy = kit == Kit::punchy;   // a faster, deeper sweep, more click and more drive
            const float f = (punchy ? 50.0f : 48.0f) + (punchy ? 150.0f : 110.0f) * std::exp (-t / (punchy ? 0.028f : 0.035f));
            h.ph += f / sr; if (h.ph >= 1) h.ph -= 1;
            s = std::sin (juce::MathConstants<float>::twoPi * h.ph) * env (punchy ? 0.3f : 0.32f) * 1.1f
              + noise() * env (punchy ? 0.004f : 0.003f) * (punchy ? 0.45f : 0.25f);
            s = std::tanh (s * (punchy ? 1.9f : 1.3f)); len = 0.9f; break;
        }
        case Drum::snare:
        {
            if (kit == Kit::electronic)   // two tuned bodies and a bright hiss, like an 808 snare
            {
                h.ph += 180.0f / sr; if (h.ph >= 1) h.ph -= 1;
                const float body = std::sin (juce::MathConstants<float>::twoPi * h.ph) + 0.6f * std::sin (juce::MathConstants<float>::twoPi * h.ph * 1.83f);
                s = body * env (0.07f) * 0.4f + hp (noise(), 0.75f) * env (0.18f) * 0.6f;
                len = 0.8f; break;
            }
            const bool punchy = kit == Kit::punchy;
            h.ph += (punchy ? 200.0f : 185.0f) / sr; if (h.ph >= 1) h.ph -= 1;
            s = std::sin (juce::MathConstants<float>::twoPi * h.ph) * env (punchy ? 0.07f : 0.06f) * (punchy ? 0.65f : 0.5f)
              + hp (noise(), punchy ? 0.85f : 0.9f) * env (punchy ? 0.13f : 0.15f) * (punchy ? 0.75f : 0.55f);
            if (punchy) s = std::tanh (s * 1.4f);
            len = 0.7f; break;
        }
        case Drum::stick:
            h.ph += 820.0f / sr; if (h.ph >= 1) h.ph -= 1;
            s = std::sin (juce::MathConstants<float>::twoPi * h.ph) * env (0.025f) * 0.6f + bp (noise(), 1900, 3) * env (0.03f) * 1.2f;
            len = 0.25f; break;
        case Drum::clap:
        {
            const float burst = t < 0.03f ? std::exp (-std::fmod (t, 0.01f) / 0.003f) : std::exp (-(t - 0.03f) / 0.14f);
            s = bp (noise(), 1150, 1.4f) * burst * 1.6f; len = 0.8f; break;
        }
        case Drum::hhClosed: s = hp (metallic (hatHz()) + noise() * 0.5f, 0.6f) * env (kit == Kit::electronic ? 0.035f : 0.045f) * 0.7f; len = 0.4f; break;
        case Drum::hhShort:  s = hp (metallic (hatHz()) + noise() * 0.5f, 0.6f) * env (0.022f) * 0.7f; len = 0.25f; break;
        case Drum::hhOpen:   s = hp (metallic (hatHz()) + noise() * 0.5f, 0.6f) * env (kit == Kit::electronic ? 0.35f : 0.28f) * 0.55f; len = 1.6f; break;
        case Drum::ride:     s = bp (metallic (410) + noise() * 0.3f, 4800, 1.2f) * env (0.8f) * 0.5f
                                 + std::sin (juce::MathConstants<float>::twoPi * 3150.0f * t) * env (0.4f) * 0.06f; len = 3.5f; break;
        case Drum::cabasa:
        {
            const float a = juce::jmin (1.0f, t / 0.008f);
            s = hp (noise(), 0.35f) * a * env (0.05f) * 0.45f; len = 0.35f; break;
        }
        case Drum::tambourine:
            s = hp (metallic (690) * 0.6f + noise() * 0.6f, 0.4f) * env (0.16f) * 0.5f; len = 0.9f; break;
        case Drum::congaMid:
        case Drum::congaLow:
        {
            const float f0 = h.d == Drum::congaMid ? 235.0f : 170.0f;
            h.ph += f0 * (1.0f + 0.25f * std::exp (-t / 0.01f)) / sr; if (h.ph >= 1) h.ph -= 1;
            s = std::sin (juce::MathConstants<float>::twoPi * h.ph) * env (0.2f) * 0.8f + bp (noise(), 900, 2) * env (0.006f) * 0.3f;
            len = 1.2f; break;
        }
        case Drum::count: break;
    }
    if (t > len) h.on = false;
    return s * h.vel;
}

void DrumEngine::render (juce::AudioBuffer<float>& out, int n)
{
    auto* L = out.getWritePointer (0);
    auto* R = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    for (auto& h : hits)
    {
        if (! h.on) continue;
        // the kits sit at about the same loudness; the default is clearly louder than the old soft kit (0.3)
        const float base = (kit == Kit::warm ? 0.42f : kit == Kit::punchy ? 0.5f : 0.46f) * level;
        const float gl = base * std::sqrt (1.0f - h.pan), gr = base * std::sqrt (1.0f + h.pan);
        for (int i = 0; i < n && h.on; ++i)
        {
            if (h.wait > 0) { --h.wait; continue; }
            const float s = tick (h);
            L[i] += s * gl;
            if (R != nullptr) R[i] += s * gr;
        }
    }
}
}
