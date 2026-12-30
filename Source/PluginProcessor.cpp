#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <complex>

namespace
{
    using Coef = juce::dsp::IIR::ArrayCoefficients<float>;

    float dbToGain(float db) noexcept { return juce::Decibels::decibelsToGain(db, -100.0f); }
    float gainToDb(float g) noexcept  { return juce::Decibels::gainToDecibels(g, -100.0f); }

    // Coeficiente de un suavizador de un polo (tiempo en ms)
    float onePole(float ms, double sampleRate) noexcept
    {
        return std::exp(-1.0f / (float) (juce::jmax(0.01f, ms) * 0.001 * sampleRate));
    }

    float safeFreq(float f, double sampleRate) noexcept
    {
        return juce::jmin(f, (float) (sampleRate * 0.45));
    }
}

// =====================================================================
// PitchTuner: detección YIN + desplazamiento por línea de retardo
// sincronizada con el periodo
// =====================================================================
void PitchTuner::prepare(double sampleRate)
{
    sr = sampleRate;
    decim = juce::jmax(1, juce::roundToInt(sr / 22050.0));
    decSr = sr / decim;
    tauMin = (int) (decSr / 1000.0);
    tauMax = (int) (decSr / 70.0);

    for (auto& r : ring) r.assign((size_t) ringSize, 0.0f);
    history.assign((size_t) (window + tauMax), 0.0f);
    linear = history;
    diff.assign((size_t) tauMax + 1, 0.0f);

    antiAlias.set(Coef::makeLowPass(sr, safeFreq(4000.0f, sr)));
    amount.reset(sr, 0.02);
    latency = latencyFor(false);
    reset();
}

void PitchTuner::reset()
{
    for (auto& r : ring) std::fill(r.begin(), r.end(), 0.0f);
    std::fill(history.begin(), history.end(), 0.0f);
    antiAlias.reset();
    writePos = anPos = decCount = hopCount = 0;
    delay = oldDelay = (float) latency;
    period = (float) (sr / 200.0);
    f0 = correction = sustain = fade = lfoPhase = 0.0f;
    ratio = 1.0f;
    lastNote = -1;
    amount.setCurrentAndTargetValue(0.0f);
}

float PitchTuner::read(int ch, float d) const noexcept
{
    float pos = (float) writePos - d;
    if (pos < 0.0f) pos += (float) ringSize;
    const int i = (int) pos;
    const float frac = pos - (float) i;
    const auto& r = ring[(size_t) ch];
    return r[(size_t) (i & ringMask)] * (1.0f - frac) + r[(size_t) ((i + 1) & ringMask)] * frac;
}

void PitchTuner::analyse(const Settings& s) noexcept
{
    const int n = (int) history.size();
    float energy = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        linear[(size_t) i] = history[(size_t) ((anPos + i) % n)];
        energy += linear[(size_t) i] * linear[(size_t) i];
    }

    int best = -1;
    if (energy / (float) n > 1.0e-5f)
    {
        float running = 0.0f;
        diff[0] = 1.0f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            float sum = 0.0f;
            for (int i = 0; i < window; ++i)
            {
                const float d = linear[(size_t) i] - linear[(size_t) (i + tau)];
                sum += d * d;
            }
            running += sum;
            diff[(size_t) tau] = running > 0.0f ? sum * (float) tau / running : 1.0f;
        }

        for (int tau = juce::jmax(2, tauMin); tau < tauMax; ++tau)
        {
            if (diff[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < tauMax && diff[(size_t) tau + 1] < diff[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        }
    }

    const float dt = (float) (hop / decSr);
    float desired = 0.0f;
    float tauMs = 60.0f;

    if (best > 0)
    {
        const float a = diff[(size_t) best - 1], b = diff[(size_t) best], c = diff[(size_t) best + 1];
        const float denom = a - 2.0f * b + c;
        const float refined = (float) best + (std::abs(denom) > 1.0e-9f ? 0.5f * (a - c) / denom : 0.0f);

        f0 = (float) decSr / refined;
        period = (float) sr / f0;
        const float midi = 69.0f + 12.0f * std::log2(f0 / 440.0f);

        int target = -1;
        float bestDist = 100.0f;
        const int centre = juce::roundToInt(midi);
        for (int note = centre - 6; note <= centre + 6; ++note)
        {
            if (! s.allowed[(size_t) (((note % 12) + 12) % 12)]) continue;
            // Histéresis: favorece la nota anterior
            const float dist = std::abs((float) note - midi) - (note == lastNote ? 0.15f : 0.0f);
            if (dist < bestDist) { bestDist = dist; target = note; }
        }

        if (target >= 0)
        {
            sustain = target == lastNote ? sustain + dt : 0.0f;
            lastNote = target;

            desired = (float) target - midi;
            const float away = juce::jlimit(0.0f, 1.0f, (std::abs(desired) - 0.1f) / 0.4f);
            desired *= 1.0f - s.flex * 0.01f * away;

            // Humanize: corrección más lenta en notas sostenidas
            tauMs = s.retuneMs + s.humanize * 3.0f * juce::jlimit(0.0f, 1.0f, sustain / 0.3f);
        }
    }
    else
    {
        f0 = 0.0f;
        lastNote = -1;
        sustain = 0.0f;
    }

    const float alpha = tauMs < 0.5f ? 1.0f : 1.0f - std::exp(-dt * 1000.0f / tauMs);
    correction += alpha * (desired - correction);
    detectedHz.store(f0);
    targetNote.store(lastNote);
}

void PitchTuner::process(juce::AudioBuffer<float>& buffer, const Settings& s) noexcept
{
    const int numCh = juce::jmin(2, buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();

    const int newLatency = latencyFor(s.lowLatency);
    if (newLatency != latency)
    {
        latency = newLatency;
        delay = oldDelay = (float) latency;
        fade = 0.0f;
    }

    amount.setTargetValue(s.enabled ? 1.0f : 0.0f);

    lfoPhase += juce::MathConstants<float>::twoPi * 5.5f * (float) numSamples / (float) sr;
    if (lfoPhase > juce::MathConstants<float>::twoPi) lfoPhase -= juce::MathConstants<float>::twoPi;
    const float vib = f0 > 0.0f ? s.vibratoCents * 0.01f * std::sin(lfoPhase) : 0.0f;
    ratio = std::pow(2.0f, (correction + vib) / 12.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        float mono = 0.0f;
        for (int ch = 0; ch < numCh; ++ch)
        {
            const float x = buffer.getSample(ch, i);
            ring[(size_t) ch][(size_t) writePos] = x;
            mono += x;
        }
        mono = antiAlias.process(0, mono / (float) numCh);

        if (++decCount >= decim)
        {
            decCount = 0;
            history[(size_t) anPos] = mono;
            anPos = (anPos + 1) % (int) history.size();
            if (++hopCount >= hop) { hopCount = 0; analyse(s); }
        }

        const float g = amount.getNextValue();
        if (g <= 0.0f)
        {
            delay = oldDelay = (float) latency;
            fade = 0.0f;
        }
        else
        {
            delay = juce::jmax(2.0f, delay + 1.0f - ratio);
            oldDelay = juce::jmax(2.0f, oldDelay + 1.0f - ratio);

            // Saltos de un periodo para que el retardo no se aleje de la latencia
            const float T = juce::jmin(period, 2.0f * (float) (latency - 4));
            const float lo = (float) latency - 0.5f * T, hi = (float) latency + 0.5f * T;
            if (fade <= 0.0f && (delay < lo || delay > hi))
            {
                oldDelay = delay;
                delay += delay < lo ? T : -T;
                fadeLen = fade = juce::jmax(1.0f, juce::jmin(0.5f * T, (float) (0.004 * sr)));
            }
        }

        const float oldWeight = juce::jmax(0.0f, fade / fadeLen);
        for (int ch = 0; ch < numCh; ++ch)
        {
            const float fixed = read(ch, (float) latency);
            const float shifted = read(ch, delay) * (1.0f - oldWeight) + read(ch, oldDelay) * oldWeight;
            buffer.setSample(ch, i, fixed + g * (shifted - fixed));
        }

        if (fade > 0.0f) fade -= 1.0f;
        writePos = (writePos + 1) & ringMask;
    }
}

// =====================================================================
// Procesador
// =====================================================================
VoiceProcessorAudioProcessor::VoiceProcessorAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "VoiceProcessorState", createLayout())
{
#define VP_PTR(id, ...) raw[(size_t) P::id] = apvts.getRawParameterValue(#id);
    VP_PARAMS(VP_PTR, VP_PTR, VP_PTR)
#undef VP_PTR
    startTimerHz(10);
}

VoiceProcessorAudioProcessor::~VoiceProcessorAudioProcessor() { stopTimer(); }

juce::AudioProcessorValueTreeState::ParameterLayout VoiceProcessorAudioProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto addFloat = [&](const char* id, const char* name, float lo, float hi, float def, float centre)
    {
        juce::NormalisableRange<float> range(lo, hi);
        if (! juce::exactlyEqual(centre, 0.0f)) range.setSkewForCentre(centre);
        layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, 1 }, name, range, def));
    };
    auto addBool = [&](const char* id, const char* name, bool def)
    {
        layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { id, 1 }, name, def));
    };
    auto addChoice = [&](const char* id, const char* name, const char* options, int def)
    {
        layout.add(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID { id, 1 }, name, juce::StringArray::fromTokens(options, "|", ""), def));
    };

#define VP_F(id, name, lo, hi, def, centre) addFloat(#id, name, lo, hi, def, centre);
#define VP_B(id, name, def) addBool(#id, name, def);
#define VP_C(id, name, options, def) addChoice(#id, name, options, def);
    VP_PARAMS(VP_F, VP_B, VP_C)
#undef VP_F
#undef VP_B
#undef VP_C
    return layout;
}

bool VoiceProcessorAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return in == out || in == juce::AudioChannelSet::mono();
}

void VoiceProcessorAudioProcessor::prepareToPlay(double sampleRate, int)
{
    // El audio se procesa en trozos de chunkSize: vale cualquier tamaño de bloque del host
    sr = sampleRate;
    currentSr.store(sampleRate);

    scratch.setSize(2, chunkSize);
    reverbBuffer.setSize(2, chunkSize);
    delayBuffer.setSize(2, (int) (sr * 2.0) + 4);

    oversampling = std::make_unique<juce::dsp::Oversampling<float>>(
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
    oversampling->initProcessing((size_t) chunkSize);

    tuner.prepare(sr);
    reverb.prepare({ sr, (juce::uint32) chunkSize, 2 });

    inputGain.reset(sr, 0.02);
    driveGain.reset(sr * 2.0, 0.02);
    preMix.reset(sr * 2.0, 0.02);
    finalGain.reset(sr, 0.02);
    delaySamples.reset(sr, 0.15);

    inputGain.setCurrentAndTargetValue(dbToGain(get(P::inGain)));
    driveGain.setCurrentAndTargetValue(dbToGain(get(P::preDrive)));
    preMix.setCurrentAndTargetValue(isOn(P::preOn) ? 1.0f : 0.0f);
    finalGain.setCurrentAndTargetValue(dbToGain(get(P::outGain) + get(P::outFader)));
    delaySamples.setCurrentAndTargetValue((float) (get(P::time) * 0.001 * sr));

    const P onParams[] = { P::airOn, P::gateOn, P::eqOn, P::deOn, P::compOn, P::spaceOn, P::outOn };
    for (int i = 0; i < numModules; ++i)
    {
        moduleMix[(size_t) i].reset(sr, 0.02);
        moduleMix[(size_t) i].setCurrentAndTargetValue(isOn(onParams[i]) ? 1.0f : 0.0f);
    }

    for (auto* f : { &preHpf, &dcBlock, &airShelf, &gateHpf, &deDetect, &deListen, &deShelf })
        f->reset();
    for (auto& f : eq) f.reset();
    dcBlock.set(Coef::makeHighPass(sr * 2.0, 10.0f));

    delayBuffer.clear();
    delayLp = {};
    delayWrite = 0;
    gateEnv = deEnv = compPower = compGr = duckEnv = 0.0f;
    gateGain = limiterGain = 1.0f;
    gateOpen = false;

    const int latency = tuner.latencyFor(isOn(P::lowLatency))
                      + juce::roundToInt(oversampling->getLatencyInSamples());
    pendingLatency.store(latency);
    setLatencySamples(latency);
}

void VoiceProcessorAudioProcessor::releaseResources()
{
    oversampling.reset();
    reverb.reset();
    scratch.setSize(0, 0);
    reverbBuffer.setSize(0, 0);
    delayBuffer.setSize(0, 0);
}

void VoiceProcessorAudioProcessor::timerCallback()
{
    // setLatencySamples no debe llamarse desde el hilo de audio
    const int latency = pendingLatency.load();
    if (latency != getLatencySamples())
        setLatencySamples(latency);
}

void VoiceProcessorAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numCh = juce::jmin(2, getTotalNumOutputChannels(), buffer.getNumChannels());
    const int total = buffer.getNumSamples();
    if (numCh == 0 || total == 0 || oversampling == nullptr) return;

    if (getTotalNumInputChannels() == 1 && numCh == 2)
        buffer.copyFrom(1, 0, buffer, 0, 0, total);

    for (int ch = 0; ch < 2; ++ch)
    {
        const int source = juce::jmin(ch, numCh - 1);
        inMeter[(size_t) ch].store(buffer.getMagnitude(source, 0, total));
    }

    for (int start = 0; start < total; start += chunkSize)
    {
        // Vista sobre el buffer del host: no asigna memoria
        juce::AudioBuffer<float> chunk(buffer.getArrayOfWritePointers(), numCh, start,
                                       juce::jmin(chunkSize, total - start));
        processChunk(chunk);
    }

    for (int ch = 0; ch < 2; ++ch)
    {
        const int source = juce::jmin(ch, numCh - 1);
        outMeter[(size_t) ch].store(buffer.getMagnitude(source, 0, total));
    }
}

template <typename Fn>
void VoiceProcessorAudioProcessor::runModule(int index, P onParam,
                                             juce::AudioBuffer<float>& buf, Fn&& fn) noexcept
{
    auto& mix = moduleMix[(size_t) index];
    mix.setTargetValue(isOn(onParam) ? 1.0f : 0.0f);

    if (! mix.isSmoothing() && mix.getTargetValue() < 0.5f)
        return;

    const bool fading = mix.isSmoothing();
    if (fading)
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            scratch.copyFrom(ch, 0, buf, ch, 0, buf.getNumSamples());

    fn(buf);

    if (fading)
        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            const float g = mix.getNextValue();
            for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            {
                const float dry = scratch.getSample(ch, i);
                buf.setSample(ch, i, dry + g * (buf.getSample(ch, i) - dry));
            }
        }
}

void VoiceProcessorAudioProcessor::processChunk(juce::AudioBuffer<float>& buf) noexcept
{
    inputGain.setTargetValue(dbToGain(get(P::inGain)));
    inputGain.applyGain(buf, buf.getNumSamples());

    preamp(buf);   // bypass integrado para mantener la latencia constante

    PitchTuner::Settings s;
    s.enabled = isOn(P::pitchOn);
    s.lowLatency = isOn(P::lowLatency);
    s.retuneMs = get(P::retune);
    s.humanize = get(P::humanize);
    s.vibratoCents = get(P::vibrato);
    s.flex = get(P::flex);

    const int key = choice(P::key), scale = choice(P::scale);
    constexpr int major = 0xAB5, minor = 0x5AD; // bit n = semitono n sobre la tónica
    for (int note = 0; note < 12; ++note)
    {
        const int degree = (note - key + 12) % 12;
        if (scale == 0)      s.allowed[(size_t) note] = ((major >> degree) & 1) != 0;
        else if (scale == 1) s.allowed[(size_t) note] = ((minor >> degree) & 1) != 0;
        else if (scale == 2) s.allowed[(size_t) note] = true;
        else                 s.allowed[(size_t) note] = raw[(size_t) P::noteC + (size_t) note]->load() > 0.5f;
    }
    tuner.process(buf, s);
    pendingLatency.store(tuner.latencyFor(s.lowLatency)
                         + juce::roundToInt(oversampling->getLatencyInSamples()));

    runModule(mAir,   P::airOn,   buf, [this](auto& b) { air(b); });
    runModule(mGate,  P::gateOn,  buf, [this](auto& b) { gate(b); });
    runModule(mEq,    P::eqOn,    buf, [this](auto& b) { equaliser(b); });
    runModule(mDe,    P::deOn,    buf, [this](auto& b) { deEsser(b); });
    runModule(mComp,  P::compOn,  buf, [this](auto& b) { compressor(b); });
    runModule(mSpace, P::spaceOn, buf, [this](auto& b) { space(b); });
    runModule(mOut,   P::outOn,   buf, [this](auto& b) { output(b); });

    if (! isOn(P::gateOn)) { gateReductionDb.store(0.0f); gateLevel.store(0.0f); }
    if (! isOn(P::deOn))   deReductionDb.store(0.0f);
    if (! isOn(P::compOn)) compReductionDb.store(0.0f);
}

// ---------- 1. Preamp / HPF ----------
void VoiceProcessorAudioProcessor::preamp(juce::AudioBuffer<float>& buf) noexcept
{
    const int mode = choice(P::preMode);
    driveGain.setTargetValue(dbToGain(get(P::preDrive)));
    preMix.setTargetValue(isOn(P::preOn) ? 1.0f : 0.0f);

    juce::dsp::AudioBlock<float> block(buf);
    auto up = oversampling->processSamplesUp(block)
                  .getSubsetChannelBlock(0, block.getNumChannels());
    const float bias = std::tanh(0.2f);

    for (size_t i = 0; i < up.getNumSamples(); ++i)
    {
        const float drive = driveGain.getNextValue();
        const float wet = preMix.getNextValue();
        const float comp = 1.0f / std::sqrt(drive);

        for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
        {
            auto* d = up.getChannelPointer(ch);
            const float x = d[i];
            float y = x * drive;                                        // Clean
            if (mode == 0)      y = (std::tanh(y + 0.2f) - bias) * comp; // Tube (asimétrico)
            else if (mode == 1) y = std::atan(1.2f * y) / 1.2f * comp;   // Warm (simétrico)
            y = dcBlock.process((int) ch, y);
            d[i] = x + wet * (y - x);
        }
    }

    oversampling->processSamplesDown(block);

    preHpf.set(Coef::makeHighPass(sr, get(P::preHpf)));
    for (int ch = 0; ch < buf.getNumChannels(); ++ch)
    {
        auto* d = buf.getWritePointer(ch);
        for (int i = 0; i < buf.getNumSamples(); ++i)
        {
            const float y = preHpf.process(ch, d[i]);
            d[i] += preMix.getCurrentValue() * (y - d[i]);
        }
    }
}

// ---------- 3. Air ----------
void VoiceProcessorAudioProcessor::air(juce::AudioBuffer<float>& buf) noexcept
{
    constexpr float freqs[] = { 2500.0f, 5000.0f, 10000.0f, 20000.0f, 40000.0f };
    const float f = safeFreq(freqs[juce::jlimit(0, 4, choice(P::airFreq))], sr);
    airShelf.set(Coef::makeHighShelf(sr, f, 0.6f, dbToGain(get(P::airGain))));
    airShelf.process(buf);
}

// ---------- 4. HPF & Gate ----------
void VoiceProcessorAudioProcessor::gate(juce::AudioBuffer<float>& buf) noexcept
{
    gateHpf.set(Coef::makeHighPass(sr, get(P::gateHpf)));
    gateHpf.process(buf);

    const float openThr = dbToGain(get(P::gateThr));
    const float closeThr = openThr * 0.63f; // histéresis de 4 dB
    const float att = onePole(get(P::gateAtt), sr);
    const float rel = onePole(get(P::gateRel), sr);
    const float detectorRel = onePole(10.0f, sr);
    float peak = 0.0f;

    for (int i = 0; i < buf.getNumSamples(); ++i)
    {
        float level = 0.0f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            level = juce::jmax(level, std::abs(buf.getSample(ch, i)));

        peak = juce::jmax(peak, level);
        gateEnv = juce::jmax(level, gateEnv * detectorRel);
        if (gateEnv > openThr) gateOpen = true;
        else if (gateEnv < closeThr) gateOpen = false;

        const float target = gateOpen ? 1.0f : 0.001f;
        const float c = target > gateGain ? att : rel;
        gateGain = target + c * (gateGain - target);

        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            buf.getWritePointer(ch)[i] *= gateGain;
    }

    gateLevel.store(peak);
    gateReductionDb.store(-gainToDb(gateGain));
}

// ---------- 5. Voice EQ ----------
std::array<Biquad::Coeffs, 9> VoiceProcessorAudioProcessor::makeEqCoeffs(double rate) const noexcept
{
    auto g = [this](P p) { return dbToGain(get(p)); };
    auto f = [this, rate](P p) { return safeFreq(get(p), rate); };

    return { Coef::makeLowShelf(rate, f(P::fSub), 0.707f, g(P::gSub)),
             Coef::makePeakFilter(rate, f(P::f100), 1.0f, g(P::g100)),
             Coef::makePeakFilter(rate, f(P::f400), 1.0f, g(P::g400)),
             Coef::makePeakFilter(rate, f(P::f1k), 1.0f, g(P::g1k)),
             Coef::makePeakFilter(rate, f(P::f3k), 1.0f, g(P::g3k)),
             Coef::makeHighShelf(rate, f(P::f8k), 0.707f, g(P::g8k)),
             Coef::makeLowShelf(rate, 150.0f, 0.707f, g(P::eqLow)),
             Coef::makePeakFilter(rate, 1200.0f, 0.7f, g(P::eqMid)),
             Coef::makeHighShelf(rate, safeFreq(6000.0f, rate), 0.707f, g(P::eqHigh)) };
}

void VoiceProcessorAudioProcessor::equaliser(juce::AudioBuffer<float>& buf) noexcept
{
    const auto coeffs = makeEqCoeffs(sr);
    for (size_t i = 0; i < eq.size(); ++i)
    {
        eq[i].set(coeffs[i]);
        eq[i].process(buf);
    }
    buf.applyGain(dbToGain(get(P::eqTrim)));
}

float VoiceProcessorAudioProcessor::getResponseDb(float freqHz, bool includeEq) const
{
    const double rate = currentSr.load();
    const auto z = std::polar(1.0, -juce::MathConstants<double>::twoPi * freqHz / rate);
    auto magnitudeDb = [z](const Biquad::Coeffs& c)
    {
        const auto num = (double) c[0] + z * ((double) c[1] + z * (double) c[2]);
        const auto den = (double) c[3] + z * ((double) c[4] + z * (double) c[5]);
        return gainToDb((float) std::abs(num / den));
    };

    float db = 0.0f;
    if (isOn(P::gateOn)) db += magnitudeDb(Coef::makeHighPass(rate, get(P::gateHpf)));
    if (includeEq && isOn(P::eqOn))
    {
        for (const auto& c : makeEqCoeffs(rate)) db += magnitudeDb(c);
        db += get(P::eqTrim);
    }
    return db;
}

// ---------- 6. De-Esser ----------
void VoiceProcessorAudioProcessor::deEsser(juce::AudioBuffer<float>& buf) noexcept
{
    const float freq = safeFreq(get(P::deFreq), sr);
    deDetect.set(Coef::makeBandPass(sr, freq, 1.5f));
    deListen.set(Coef::makeBandPass(sr, freq, 1.5f));

    const float att = onePole(1.0f, sr), rel = onePole(60.0f, sr);
    for (int i = 0; i < buf.getNumSamples(); ++i)
    {
        float mono = 0.0f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            mono += buf.getSample(ch, i);
        const float x = std::abs(deDetect.process(0, mono / (float) buf.getNumChannels()));
        deEnv = x + (x > deEnv ? att : rel) * (deEnv - x);
    }

    const bool deep = choice(P::deMode) == 1;
    const float over = juce::jmax(0.0f, gainToDb(deEnv) - get(P::deThr));
    const float reduction = juce::jmin(over * (deep ? 0.9f : 0.5f),
                                       get(P::deAmt) * 0.01f * (deep ? 24.0f : 12.0f));
    deReductionDb.store(reduction);

    if (isOn(P::deListen))
    {
        deListen.process(buf); // se escucha solo la banda que detecta
        return;
    }

    deShelf.set(Coef::makeHighShelf(sr, freq * 0.75f, 0.707f, dbToGain(-reduction)));
    deShelf.process(buf);
}

// ---------- 7. Compresor ----------
void VoiceProcessorAudioProcessor::compressor(juce::AudioBuffer<float>& buf) noexcept
{
    const bool smooth = choice(P::compMode) == 1;
    const float threshold = get(P::compThr);
    const float slope = 1.0f - 1.0f / get(P::compRatio);
    const float knee = smooth ? 12.0f : 2.0f;
    const float att = onePole(get(P::compAtt) * (smooth ? 1.0f : 1.5f), sr);
    const float rel = onePole(get(P::compRel) * (smooth ? 1.5f : 1.0f), sr);
    const float rms = onePole(10.0f, sr);
    const float makeup = dbToGain(get(P::compMakeup));

    for (int i = 0; i < buf.getNumSamples(); ++i)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            peak = juce::jmax(peak, std::abs(buf.getSample(ch, i)));

        compPower = peak * peak + rms * (compPower - peak * peak);
        const float level = gainToDb(smooth ? std::sqrt(compPower) : peak);

        const float over = level - threshold;
        float target = 0.0f;
        if (over >= knee * 0.5f)      target = slope * over;
        else if (over > -knee * 0.5f) target = slope * juce::square(over + knee * 0.5f) / (2.0f * knee);

        compGr = target + (target > compGr ? att : rel) * (compGr - target);

        const float gain = dbToGain(-compGr) * makeup;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            buf.getWritePointer(ch)[i] *= gain;
    }
    compReductionDb.store(compGr);
}

// ---------- 8. Space ----------
void VoiceProcessorAudioProcessor::space(juce::AudioBuffer<float>& buf) noexcept
{
    const bool isDelay = choice(P::spaceMode) == 1;
    const int numCh = buf.getNumChannels(), n = buf.getNumSamples();
    const float tone = get(P::tone) * 0.01f;

    // La reverb inactiva recibe silencio, así su cola termina de forma natural
    for (int ch = 0; ch < numCh; ++ch)
    {
        if (isDelay) reverbBuffer.clear(ch, 0, n);
        else         reverbBuffer.copyFrom(ch, 0, buf, ch, 0, n);
    }

    juce::dsp::Reverb::Parameters rp;
    rp.roomSize = get(P::decay) * 0.01f;
    rp.damping = 1.0f - tone;
    rp.wetLevel = 0.33f;
    rp.dryLevel = 0.0f;
    rp.width = 1.0f;
    reverb.setParameters(rp);

    auto block = juce::dsp::AudioBlock<float>(reverbBuffer)
                     .getSubsetChannelBlock(0, (size_t) numCh)
                     .getSubBlock(0, (size_t) n);
    juce::dsp::ProcessContextReplacing<float> context(block);
    reverb.process(context);

    delaySamples.setTargetValue((float) (get(P::time) * 0.001 * sr));
    const float fb = get(P::feedback) * 0.01f;
    const float cutoff = safeFreq(500.0f * std::pow(24.0f, tone), sr);
    const float lpCoeff = 1.0f - std::exp(-juce::MathConstants<float>::twoPi * cutoff / (float) sr);
    const float mix = get(P::spaceMix) * 0.01f;
    const float duck = get(P::duck) * 0.01f;
    const float duckRel = onePole(200.0f, sr);
    const int size = delayBuffer.getNumSamples();

    for (int i = 0; i < n; ++i)
    {
        float level = 0.0f;
        for (int ch = 0; ch < numCh; ++ch)
            level = juce::jmax(level, std::abs(buf.getSample(ch, i)));
        duckEnv = juce::jmax(level, duckEnv * duckRel);
        const float duckGain = 1.0f - duck * juce::jlimit(0.0f, 1.0f, (gainToDb(duckEnv) + 40.0f) / 30.0f);

        float pos = (float) delayWrite - delaySamples.getNextValue();
        if (pos < 0.0f) pos += (float) size;
        const int i0 = (int) pos % size, i1 = (i0 + 1) % size;
        const float frac = pos - std::floor(pos);

        for (int ch = 0; ch < numCh; ++ch)
        {
            auto* line = delayBuffer.getWritePointer(ch);
            const float echo = line[i0] + frac * (line[i1] - line[i0]);
            delayLp[(size_t) ch] += lpCoeff * (echo - delayLp[(size_t) ch]);

            const float dry = buf.getSample(ch, i);
            line[delayWrite] = (isDelay ? dry : 0.0f) + fb * delayLp[(size_t) ch];

            const float wet = echo + reverbBuffer.getSample(ch, i);
            buf.setSample(ch, i, dry + wet * mix * duckGain);
        }
        delayWrite = (delayWrite + 1) % size;
    }
}

// ---------- 9. Output / Limiter ----------
void VoiceProcessorAudioProcessor::output(juce::AudioBuffer<float>& buf) noexcept
{
    finalGain.setTargetValue(dbToGain(get(P::outGain) + get(P::outFader)));
    finalGain.applyGain(buf, buf.getNumSamples());

    if (! isOn(P::limiterOn)) { limiterGain = 1.0f; return; }

    // Limitador de picos: ataque instantáneo, techo -0.3 dBFS
    const float ceiling = dbToGain(-0.3f);
    const float rel = onePole(50.0f, sr);

    for (int i = 0; i < buf.getNumSamples(); ++i)
    {
        float peak = 0.0f;
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            peak = juce::jmax(peak, std::abs(buf.getSample(ch, i)));

        const float needed = peak > ceiling ? ceiling / peak : 1.0f;
        limiterGain = juce::jmin(needed, 1.0f + rel * (limiterGain - 1.0f));

        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            buf.getWritePointer(ch)[i] *= limiterGain;
    }
}

// ===================== Estado y presets =====================
void VoiceProcessorAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary(*xml, destData);
}

void VoiceProcessorAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(apvts.state.getType()))
            apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

bool VoiceProcessorAudioProcessor::savePreset(const juce::File& file)
{
    auto xml = apvts.copyState().createXml();
    return xml != nullptr && xml->writeTo(file);
}

bool VoiceProcessorAudioProcessor::loadPreset(const juce::File& file)
{
    auto xml = juce::XmlDocument::parse(file);
    if (xml == nullptr || ! xml->hasTagName(apvts.state.getType()))
        return false;

    apvts.replaceState(juce::ValueTree::fromXml(*xml));
    return true;
}

juce::AudioProcessorEditor* VoiceProcessorAudioProcessor::createEditor()
{
    return new VoiceProcessorAudioProcessorEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new VoiceProcessorAudioProcessor();
}
