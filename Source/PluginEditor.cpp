#include "PluginEditor.h"

namespace
{
    constexpr int designW = 1376, designH = 768;
    const juce::Rectangle<int> eqArea { 233, 401, 286, 226 }, noteArea { 500, 180, 408, 90 };

    juce::Font font(float size) { return juce::Font(juce::FontOptions(size, juce::Font::bold)); }

    float toMeter(float gain)
    {
        return juce::jlimit(0.0f, 1.0f, (juce::Decibels::gainToDecibels(gain, -60.0f) + 60.0f) / 60.0f);
    }
}

VoiceLookAndFeel::VoiceLookAndFeel()
{
    setColour(juce::Slider::thumbColourId, dark);
    setColour(juce::Slider::trackColourId, teal);
    setColour(juce::Slider::backgroundColourId, track);
    setColour(juce::ComboBox::backgroundColourId, background);
    setColour(juce::ComboBox::textColourId, dark);
    setColour(juce::ComboBox::arrowColourId, dark);
    setColour(juce::ComboBox::outlineColourId, track);
    setColour(juce::TextButton::buttonColourId, background);
    setColour(juce::TextButton::textColourOffId, dark);
    setColour(juce::PopupMenu::backgroundColourId, card);
    setColour(juce::PopupMenu::textColourId, dark);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, teal);
}

void VoiceLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos,
                                        float startAngle, float endAngle, juce::Slider&)
{
    const auto area = juce::Rectangle<int>(x, y, w, h).toFloat().reduced(4.0f);
    const auto c = area.getCentre();
    const float r = juce::jmin(area.getWidth(), area.getHeight()) * 0.5f;
    const float angle = startAngle + pos * (endAngle - startAngle);
    const juce::PathStrokeType stroke(5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    auto arc = [&](float to, juce::Colour colour)
    {
        juce::Path p;
        p.addCentredArc(c.x, c.y, r, r, 0.0f, startAngle, to, true);
        g.setColour(colour);
        g.strokePath(p, stroke);
    };
    arc(endAngle, track);
    arc(angle, teal);

    const float body = r - 7.0f;
    g.setColour(dark);
    g.fillEllipse(c.x - body, c.y - body, body * 2.0f, body * 2.0f);
    g.setColour(juce::Colours::white);
    g.drawLine({ c.getPointOnCircumference(body * 0.55f, angle),
                 c.getPointOnCircumference(body * 0.88f, angle) }, 3.0f);
}

void VoiceLookAndFeel::drawToggleButton(juce::Graphics& g, juce::ToggleButton& b, bool, bool)
{
    const auto r = b.getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(b.getToggleState() ? dark : track);
    g.fillRoundedRectangle(r, r.getHeight() * 0.5f);
    const float d = r.getHeight() - 6.0f;
    g.setColour(juce::Colours::white);
    g.fillEllipse(b.getToggleState() ? r.getRight() - d - 3.0f : r.getX() + 3.0f, r.getY() + 3.0f, d, d);
}

void BarMeter::update()
{
    const float next = juce::jmax(source(), value * 0.85f); // caída suave
    if (std::abs(next - value) > 0.001f) { value = next; repaint(); }
}

void BarMeter::paint(juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour(VoiceLookAndFeel::dark);
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(VoiceLookAndFeel::teal);
    const bool horizontal = getWidth() > getHeight();
    g.fillRoundedRectangle(horizontal ? r.withWidth(r.getWidth() * value)
                                      : r.removeFromBottom(r.getHeight() * value), 3.0f);
}

VoicePanel::VoicePanel(VoiceProcessorAudioProcessor& p) : processor(p)
{
    setSize(designW, designH);

    // Barra superior
    addAndMakeVisible(presets);
    presets.setBounds(550, 24, 303, 36);
    presets.setTextWhenNothingSelected("PRESET");
    presets.onChange = [this]
    {
        if (presets.getSelectedId() > 0)
            processor.loadPreset(presetFolder().getChildFile(presets.getText() + ".xml"));
    };
    addAndMakeVisible(saveButton);
    saveButton.setBounds(866, 24, 76, 36);
    saveButton.onClick = [this] { savePresetDialog(); };
    refreshPresets();

    fader("inGain", { 1076, 18, 134, 22 });
    fader("outGain", { 1076, 44, 134, 22 });
    meter({ 1218, 22, 132, 6 },  [&p] { return toMeter(p.inMeter[0].load()); });
    meter({ 1218, 30, 132, 6 },  [&p] { return toMeter(p.inMeter[1].load()); });
    meter({ 1218, 48, 132, 6 },  [&p] { return toMeter(p.outMeter[0].load()); });
    meter({ 1218, 56, 132, 6 },  [&p] { return toMeter(p.outMeter[1].load()); });

    // 1. Preamp / HPF
    toggle("preOn", 305, 101);
    knob("preDrive", "DRIVE", 132, 140, 144);
    knob("preHpf", "HPF", 283, 158, 70);
    combo("preMode", { 232, 270, 104, 28 });

    // 2. Pitch
    toggle("pitchOn", 966, 101);
    knob("retune", "RETUNE", 434, 142, 68);
    knob("humanize", "HUMANIZE", 434, 235, 68);
    knob("vibrato", "VIBRATO", 964, 142, 68);
    knob("flex", "FLEX", 964, 235, 68);
    combo("key", { 530, 140, 70, 28 });
    combo("scale", { 650, 140, 110, 28 });
    text("LOW LATENCY", { 760, 144, 110, 20 });
    toggle("lowLatency", 874, 143);

    // 3. Air
    toggle("airOn", 1295, 101);
    knob("airGain", "AIR dB", 1192, 138, 144);
    combo("airFreq", { 1140, 290, 110, 28 });

    // 4. HPF & Gate
    toggle("gateOn", 155, 361);
    knob("gateHpf", "HPF", 84, 401, 68);
    knob("gateThr", "THRESHOLD", 84, 490, 68);
    knob("gateAtt", "ATTACK", 84, 579, 68);
    knob("gateRel", "RELEASE", 84, 650, 68);
    meter({ 156, 410, 12, 290 }, [&p] { return toMeter(p.gateLevel.load()); });

    // 5. EQ
    toggle("eqOn", 483, 361);
    knob("eqLow", "LOW", 260, 648, 66);
    knob("eqMid", "MID", 337, 648, 66);
    knob("eqHigh", "HIGH", 412, 648, 66);
    knob("eqTrim", "TRIM", 487, 648, 66);

    // 6. De-Esser
    toggle("deOn", 676, 361);
    knob("deFreq", "FREQUENCY", 601, 405, 66);
    knob("deThr", "THRESHOLD", 601, 497, 66);
    knob("deAmt", "AMOUNT", 601, 589, 66);
    combo("deMode", { 566, 690, 76, 28 });
    text("LISTEN", { 650, 714, 62, 18 });
    toggle("deListen", 660, 690);
    meter({ 682, 415, 12, 235 }, [&p] { return juce::jlimit(0.0f, 1.0f, p.deReductionDb.load() / 24.0f); });

    // 7. Compresor
    toggle("compOn", 871, 361);
    meter({ 754, 405, 151, 18 }, [&p] { return juce::jlimit(0.0f, 1.0f, p.compReductionDb.load() / 24.0f); });
    text("GAIN REDUCTION", { 754, 426, 151, 18 });
    knob("compThr", "THRESHOLD", 789, 450, 64);
    knob("compRatio", "RATIO", 869, 450, 64);
    knob("compAtt", "ATTACK", 789, 542, 64);
    knob("compRel", "RELEASE", 869, 542, 64);
    knob("compMakeup", "MAKEUP", 829, 628, 64);
    combo("compMode", { 774, 716, 110, 24 });

    // 8. Space
    toggle("spaceOn", 1111, 361);
    combo("spaceMode", { 949, 405, 195, 36 });
    knob("decay", "DECAY", 979, 465, 62);
    knob("tone", "TONE", 1046, 465, 62);
    knob("duck", "DUCK", 1113, 465, 62);
    knob("time", "TIME", 997, 560, 66);
    knob("feedback", "FEEDBACK", 1089, 560, 66);
    knob("spaceMix", "MIX", 1046, 650, 62);

    // 9. Output
    toggle("outOn", 1301, 361);
    meter({ 1201, 420, 10, 160 }, [&p] { return toMeter(p.inMeter[0].load()); });
    meter({ 1217, 420, 10, 160 }, [&p] { return toMeter(p.inMeter[1].load()); });
    meter({ 1288, 420, 10, 160 }, [&p] { return toMeter(p.outMeter[0].load()); });
    meter({ 1304, 420, 10, 160 }, [&p] { return toMeter(p.outMeter[1].load()); });
    text("INPUT", { 1184, 582, 60, 18 });
    text("OUTPUT", { 1270, 582, 66, 18 });
    knob("outGain", "GAIN", 1218, 614, 64);
    text("LIMITER", { 1270, 660, 66, 18 });
    toggle("limiterOn", 1282, 636);
    fader("outFader", { 1184, 710, 154, 26 });

    startTimerHz(30);
}

VoicePanel::~VoicePanel() { stopTimer(); }

void VoicePanel::knob(const char* id, const juce::String& label, int cx, int y, int size)
{
    auto* s = new juce::Slider(juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox);
    components.add(s);
    addAndMakeVisible(s);
    s->setBounds(cx - size / 2, y, size, size);
    s->setPopupDisplayEnabled(true, true, this);
    sliderLinks.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.apvts, id, *s));
    s->textFromValueFunction = [](double v) { return juce::String(v, 1); };
    text(label, { cx - 50, y + size, 100, 18 });
}

void VoicePanel::fader(const char* id, juce::Rectangle<int> bounds)
{
    auto* s = new juce::Slider(juce::Slider::LinearHorizontal, juce::Slider::NoTextBox);
    components.add(s);
    addAndMakeVisible(s);
    s->setBounds(bounds);
    s->setPopupDisplayEnabled(true, false, this);
    sliderLinks.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.apvts, id, *s));
}

void VoicePanel::toggle(const char* id, int x, int y)
{
    auto* b = new juce::ToggleButton();
    components.add(b);
    addAndMakeVisible(b);
    b->setBounds(x, y, 42, 22);
    buttonLinks.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor.apvts, id, *b));
}

void VoicePanel::combo(const char* id, juce::Rectangle<int> bounds)
{
    auto* c = new juce::ComboBox();
    components.add(c);
    addAndMakeVisible(c);
    c->setBounds(bounds);
    if (auto* param = dynamic_cast<juce::AudioParameterChoice*>(processor.apvts.getParameter(id)))
        c->addItemList(param->choices, 1);
    comboLinks.push_back(std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor.apvts, id, *c));
}

void VoicePanel::meter(juce::Rectangle<int> bounds, std::function<float()> source)
{
    auto* m = new BarMeter(std::move(source));
    components.add(m);
    meters.add(m);
    addAndMakeVisible(m);
    m->setBounds(bounds);
}

void VoicePanel::text(const juce::String& t, juce::Rectangle<int> bounds)
{
    auto* l = new juce::Label({}, t);
    components.add(l);
    addAndMakeVisible(l);
    l->setBounds(bounds);
    l->setFont(font(13.0f));
    l->setJustificationType(juce::Justification::centred);
    l->setColour(juce::Label::textColourId, VoiceLookAndFeel::dark);
    l->setBorderSize({});
    l->setInterceptsMouseClicks(false, false);
}

void VoicePanel::paint(juce::Graphics& g)
{
    g.fillAll(VoiceLookAndFeel::background);

    struct Card { const char* title; int x, y, w, h; };
    const Card cards[] = {
        { "PREAMP / HPF", 27, 87, 333, 244 },   { "PITCH / TUNE", 375, 87, 646, 244 },
        { "AIR / TONE", 1036, 87, 313, 244 },   { "HPF & GATE", 27, 348, 177, 397 },
        { "VOICE EQ", 218, 348, 316, 397 },     { "DE-ESSER", 548, 348, 177, 397 },
        { "COMPRESSOR", 739, 348, 180, 397 },   { "SPACE", 934, 348, 225, 397 },
        { "OUTPUT", 1173, 348, 176, 397 } };

    g.setFont(font(17.0f));
    for (const auto& c : cards)
    {
        g.setColour(VoiceLookAndFeel::card);
        g.fillRoundedRectangle((float) c.x, (float) c.y, (float) c.w, (float) c.h, 12.0f);
        g.setColour(VoiceLookAndFeel::dark);
        g.drawText(c.title, c.x + 14, c.y + 14, c.w - 20, 22, juce::Justification::centredLeft);
    }

    g.setFont(font(26.0f));
    g.drawText("VOICE PROCESSOR", 30, 24, 320, 36, juce::Justification::centredLeft);
    g.setFont(font(14.0f));
    g.drawText("IN", 1040, 19, 34, 20, juce::Justification::centredRight);
    g.drawText("OUT", 1040, 45, 34, 20, juce::Justification::centredRight);

    // Hueco del teclado: de momento muestra la nota objetivo
    const int note = processor.tuner.getTargetNote();
    g.setColour(VoiceLookAndFeel::dark);
    g.fillRoundedRectangle(noteArea.toFloat(), 8.0f);
    g.setColour(juce::Colours::white);
    g.setFont(font(32.0f));
    g.drawText(note < 0 ? juce::String("--") : juce::MidiMessage::getMidiNoteName(note, true, true, 4),
               noteArea, juce::Justification::centred);

    // Curva de respuesta (solo lectura por ahora)
    g.setColour(VoiceLookAndFeel::dark);
    g.fillRoundedRectangle(eqArea.toFloat(), 8.0f);
    juce::Path curve;
    for (int x = 0; x <= eqArea.getWidth(); x += 2)
    {
        const float freq = 30.0f * std::pow(16000.0f / 30.0f, (float) x / (float) eqArea.getWidth());
        const float db = juce::jlimit(-24.0f, 24.0f, processor.getResponseDb(freq, true));
        const juce::Point<float> pt ((float) (eqArea.getX() + x),
                                     (float) eqArea.getCentreY() - db / 24.0f * (float) eqArea.getHeight() * 0.48f);
        if (x == 0) curve.startNewSubPath(pt); else curve.lineTo(pt);
    }
    g.setColour(VoiceLookAndFeel::teal);
    g.strokePath(curve, juce::PathStrokeType(2.5f));
}

void VoicePanel::timerCallback()
{
    for (auto* m : meters) m->update();
    repaint(eqArea);
    repaint(noteArea);
}

juce::File VoicePanel::presetFolder() const
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("MiEstudio/VoiceProcessor/Presets");
}

void VoicePanel::refreshPresets()
{
    presets.clear(juce::dontSendNotification);
    int id = 1;
    for (const auto& f : presetFolder().findChildFiles(juce::File::findFiles, false, "*.xml"))
        presets.addItem(f.getFileNameWithoutExtension(), id++);
}

void VoicePanel::savePresetDialog()
{
    presetFolder().createDirectory();
    chooser = std::make_unique<juce::FileChooser>("Guardar preset", presetFolder(), "*.xml");

    juce::Component::SafePointer<VoicePanel> safe(this);
    chooser->launchAsync(juce::FileBrowserComponent::saveMode
                             | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::warnAboutOverwriting,
                         [safe](const juce::FileChooser& fc)
                         {
                             const auto file = fc.getResult();
                             if (safe == nullptr || file == juce::File()) return;
                             safe->processor.savePreset(file.withFileExtension("xml"));
                             safe->refreshPresets();
                         });
}

VoiceProcessorAudioProcessorEditor::VoiceProcessorAudioProcessorEditor(VoiceProcessorAudioProcessor& p)
    : AudioProcessorEditor(&p), panel(p)
{
    setLookAndFeel(&look);
    addAndMakeVisible(panel);
    setResizable(true, true);
    setResizeLimits(designW / 2, designH / 2, designW * 2, designH * 2);
    getConstrainer()->setFixedAspectRatio((double) designW / designH);
    setSize(1100, 614);
}

VoiceProcessorAudioProcessorEditor::~VoiceProcessorAudioProcessorEditor() { setLookAndFeel(nullptr); }

void VoiceProcessorAudioProcessorEditor::resized()
{
    panel.setTransform(juce::AffineTransform::scale((float) getWidth() / (float) designW));
}
