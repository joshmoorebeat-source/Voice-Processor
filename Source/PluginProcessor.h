#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

// ===================== Parámetros =====================
// F(id, nombre, min, max, defecto, centroSkew (0 = lineal))
// B(id, nombre, defecto)      C(id, nombre, "op1|op2", índiceDefecto)
#define VP_PARAMS(F, B, C) \
    F(inGain, "Input Trim", -24, 24, 0, 0) \
    B(preOn, "Preamp On", true) \
    C(preMode, "Preamp Mode", "Tube|Warm|Clean", 0) \
    F(preDrive, "Preamp Drive", 0, 24, 6, 0) \
    F(preHpf, "Preamp HPF", 20, 300, 20, 90) \
    B(pitchOn, "Pitch On", true) \
    C(key, "Key", "C|C#|D|D#|E|F|F#|G|G#|A|A#|B", 7) \
    C(scale, "Scale", "Major|Minor|Chromatic|Custom", 0) \
    F(retune, "Retune ms", 0, 400, 40, 80) \
    F(humanize, "Humanize", 0, 100, 20, 0) \
    F(vibrato, "Vibrato cents", 0, 100, 0, 0) \
    F(flex, "Flex", 0, 100, 0, 0) \
    B(lowLatency, "Low Latency", false) \
    B(noteC, "Note C", true) B(noteCs, "Note C#", true) B(noteD, "Note D", true) \
    B(noteDs, "Note D#", true) B(noteE, "Note E", true) B(noteF, "Note F", true) \
    B(noteFs, "Note F#", true) B(noteG, "Note G", true) B(noteGs, "Note G#", true) \
    B(noteA, "Note A", true) B(noteAs, "Note A#", true) B(noteB, "Note B", true) \
    B(airOn, "Air On", true) \
    F(airGain, "Air dB", -6, 12, 0, 0) \
    C(airFreq, "Air Freq", "2.5 kHz|5 kHz|10 kHz|20 kHz|40 kHz", 0) \
    B(gateOn, "HPF Gate On", false) \
    F(gateHpf, "Gate HPF", 20, 300, 80, 90) \
    F(gateThr, "Gate Threshold", -80, 0, -50, 0) \
    F(gateAtt, "Gate Attack", 0.1f, 50, 2, 5) \
    F(gateRel, "Gate Release", 10, 1000, 150, 150) \
    B(eqOn, "EQ On", true) \
    F(fSub, "Sub Freq", 30, 90, 60, 0)          F(gSub, "Sub dB", -18, 18, 0, 0) \
    F(f100, "100 Freq", 70, 250, 100, 0)        F(g100, "100 dB", -18, 18, 0, 0) \
    F(f400, "400 Freq", 200, 800, 400, 0)       F(g400, "400 dB", -18, 18, 0, 0) \
    F(f1k, "1k Freq", 600, 2000, 1000, 0)       F(g1k, "1k dB", -18, 18, 0, 0) \
    F(f3k, "3k Freq", 1800, 5000, 3000, 0)      F(g3k, "3k dB", -18, 18, 0, 0) \
    F(f8k, "8k Freq", 5000, 16000, 8000, 0)     F(g8k, "8k dB", -18, 18, 0, 0) \
    F(eqLow, "EQ Low", -12, 12, 0, 0) \
    F(eqMid, "EQ Mid", -12, 12, 0, 0) \
    F(eqHigh, "EQ High", -12, 12, 0, 0) \
    F(eqTrim, "EQ Trim", -18, 18, 0, 0) \
    B(deOn, "DeEsser On", false) \
    F(deFreq, "DeEsser Freq", 2000, 12000, 6500, 5000) \
    F(deThr, "DeEsser Threshold", -60, 0, -30, 0) \
    F(deAmt, "DeEsser Amount", 0, 100, 50, 0) \
    C(deMode, "DeEsser Mode", "Soft|Deep", 0) \
    B(deListen, "DeEsser Listen", false) \
    B(compOn, "Comp On", false) \
    F(compThr, "Comp Threshold", -60, 0, -18, 0) \
    F(compRatio, "Comp Ratio", 1, 20, 3, 4) \
    F(compAtt, "Comp Attack", 0.1f, 100, 10, 10) \
    F(compRel, "Comp Release", 10, 1000, 120, 120) \
    F(compMakeup, "Comp Makeup", 0, 24, 0, 0) \
    C(compMode, "Comp Mode", "Punch|Smooth", 0) \
    B(spaceOn, "Space On", false) \
    C(spaceMode, "Space Mode", "Reverb|Delay", 0) \
    F(decay, "Decay", 0, 100, 50, 0) \
    F(tone, "Tone", 0, 100, 60, 0) \
    F(duck, "Duck", 0, 100, 30, 0) \
    F(time, "Delay Time ms", 20, 2000, 350, 350) \
    F(feedback, "Feedback", 0, 90, 30, 0) \
    F(spaceMix, "Space Mix", 0, 100, 25, 0) \
    B(outOn, "Output On", true) \
    F(outGain, "Output Gain", -24, 24, 0, 0) \
    B(limiterOn, "Limiter", true) \
    F(outFader, "Output Fader", -60, 12, 0, -12)

#define VP_ENUM(id, ...) id,
enum class P : int { VP_PARAMS(VP_ENUM, VP_ENUM, VP_ENUM) count };
#undef VP_ENUM

// ===================== Biquad sin asignaciones =====================
struct Biquad
{
    using Coeffs = std::array<float, 6>; // b0 b1 b2 a0 a1 a2

    void set(const Coeffs& c) noexcept
    {
        const float inv = 1.0f / c[3];
        b0 = c[0] * inv; b1 = c[1] * inv; b2 = c[2] * inv;
        a1 = c[4] * inv; a2 = c[5] * inv;
    }

    float process(int ch, float x) noexcept
    {
        const float y = b0 * x + z1[(size_t) ch];
        z1[(size_t) ch] = b1 * x - a1 * y + z2[(size_t) ch];
        z2[(size_t) ch] = b2 * x - a2 * y;
        return y;
    }

    void process(juce::AudioBuffer<float>& buf) noexcept
    {
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
        {
            auto* d = buf.getWritePointer(ch);
            for (int i = 0; i < buf.getNumSamples(); ++i)
                d[i] = process(ch, d[i]);
        }
    }

    void reset() noexcept { z1 = {}; z2 = {}; }

    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<float, 2> z1 {}, z2 {};
};

// ===================== Afinador monofónico =====================
class PitchTuner
{
public:
    struct Settings
    {
        bool enabled, lowLatency;
        std::array<bool, 12> allowed;
        float retuneMs, humanize, vibratoCents, flex;
    };

    void prepare(double sampleRate);
    void reset();
    void process(juce::AudioBuffer<float>& buffer, const Settings& s) noexcept;

    int latencyFor(bool low) const noexcept { return (int) (sr * (low ? 0.007 : 0.015)); }
    float getDetectedHz() const noexcept { return detectedHz.load(); }
    int getTargetNote() const noexcept { return targetNote.load(); }

private:
    void analyse(const Settings& s) noexcept;
    float read(int ch, float delaySamples) const noexcept;

    static constexpr int ringSize = 1 << 15, ringMask = ringSize - 1;
    static constexpr int window = 512, hop = 128;

    double sr = 44100.0, decSr = 22050.0;
    int decim = 2, decCount = 0, hopCount = 0, anPos = 0, tauMin = 20, tauMax = 320;
    int writePos = 0, latency = 661;
    float delay = 661, oldDelay = 661, period = 200, f0 = 0;
    float fade = 0, fadeLen = 1;
    float correction = 0, sustain = 0, ratio = 1, lfoPhase = 0;
    int lastNote = -1;

    std::array<std::vector<float>, 2> ring;
    std::vector<float> history, linear, diff;
    Biquad antiAlias;
    juce::SmoothedValue<float> amount;

    std::atomic<float> detectedHz { 0.0f };
    std::atomic<int> targetNote { -1 };
};

// ===================== Procesador =====================
class VoiceProcessorAudioProcessor : public juce::AudioProcessor,
                                     private juce::Timer
{
public:
    VoiceProcessorAudioProcessor();
    ~VoiceProcessorAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Presets en disco (llamar desde el hilo de mensajes)
    bool savePreset(const juce::File& file);
    bool loadPreset(const juce::File& file);

    // Respuesta en dB (HPF + EQ) para dibujar las curvas en el editor
    float getResponseDb(float freqHz, bool includeEq) const;

    juce::AudioProcessorValueTreeState apvts;
    PitchTuner tuner;

    // Medidores (lineales salvo las reducciones, en dB)
    std::array<std::atomic<float>, 2> inMeter {}, outMeter {};
    std::atomic<float> gateLevel { 0 }, gateReductionDb { 0 },
                       deReductionDb { 0 }, compReductionDb { 0 };

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;

    float get(P p) const noexcept { return raw[(size_t) p]->load(std::memory_order_relaxed); }
    bool isOn(P p) const noexcept { return get(p) > 0.5f; }
    int choice(P p) const noexcept { return juce::roundToInt(get(p)); }

    std::array<Biquad::Coeffs, 9> makeEqCoeffs(double sampleRate) const noexcept;

    void processChunk(juce::AudioBuffer<float>&) noexcept;
    void preamp(juce::AudioBuffer<float>&) noexcept;
    void air(juce::AudioBuffer<float>&) noexcept;
    void gate(juce::AudioBuffer<float>&) noexcept;
    void equaliser(juce::AudioBuffer<float>&) noexcept;
    void deEsser(juce::AudioBuffer<float>&) noexcept;
    void compressor(juce::AudioBuffer<float>&) noexcept;
    void space(juce::AudioBuffer<float>&) noexcept;
    void output(juce::AudioBuffer<float>&) noexcept;

    // Ejecuta un módulo con crossfade de bypass (sin clics)
    template <typename Fn>
    void runModule(int index, P onParam, juce::AudioBuffer<float>& buf, Fn&& fn) noexcept;

    static constexpr int chunkSize = 32;
    enum Module { mAir, mGate, mEq, mDe, mComp, mSpace, mOut, numModules };

    std::array<std::atomic<float>*, (size_t) P::count> raw {};
    std::array<juce::SmoothedValue<float>, numModules> moduleMix;
    juce::AudioBuffer<float> scratch, reverbBuffer, delayBuffer;
    std::atomic<double> currentSr { 44100.0 };
    double sr = 44100.0;

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampling;
    juce::SmoothedValue<float> inputGain, driveGain, preMix, finalGain, delaySamples;
    Biquad preHpf, dcBlock, airShelf, gateHpf, deDetect, deListen, deShelf;
    std::array<Biquad, 9> eq;
    juce::dsp::Reverb reverb;

    float gateEnv = 0, gateGain = 1;
    bool gateOpen = false;
    float deEnv = 0, compPower = 0, compGr = 0, duckEnv = 0, limiterGain = 1;
    std::array<float, 2> delayLp {};
    int delayWrite = 0;

    std::atomic<int> pendingLatency { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VoiceProcessorAudioProcessor)
};
