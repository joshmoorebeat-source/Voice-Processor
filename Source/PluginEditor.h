#pragma once
#include "PluginProcessor.h"
#include <functional>

// Colores y dibujo de perillas e interruptores
class VoiceLookAndFeel : public juce::LookAndFeel_V4
{
public:
    static inline const juce::Colour background { 0xffe4e2dc }, card { 0xfff7f6f2 },
        dark { 0xff222a30 }, teal { 0xff2a9d9e }, track { 0xffc5c5c2 };

    VoiceLookAndFeel();
    void drawRotarySlider(juce::Graphics&, int x, int y, int w, int h, float pos,
                          float startAngle, float endAngle, juce::Slider&) override;
    void drawToggleButton(juce::Graphics&, juce::ToggleButton&, bool, bool) override;
};

// Medidor de barra: la función devuelve un valor entre 0 y 1
class BarMeter : public juce::Component
{
public:
    explicit BarMeter(std::function<float()> s) : source(std::move(s)) {}
    void update();
    void paint(juce::Graphics&) override;

private:
    std::function<float()> source;
    float value = 0.0f;
};

// Lienzo de diseño fijo (1376 x 768); el editor lo escala
class VoicePanel : public juce::Component, private juce::Timer
{
public:
    explicit VoicePanel(VoiceProcessorAudioProcessor&);
    ~VoicePanel() override;
    void paint(juce::Graphics&) override;

private:
    void timerCallback() override;
    void knob(const char* id, const juce::String& text, int cx, int y, int size);
    void toggle(const char* id, int x, int y);
    void combo(const char* id, juce::Rectangle<int>);
    void fader(const char* id, juce::Rectangle<int>);
    void meter(juce::Rectangle<int>, std::function<float()>);
    void text(const juce::String&, juce::Rectangle<int>);
    void refreshPresets();
    void savePresetDialog();
    juce::File presetFolder() const;

    VoiceProcessorAudioProcessor& processor;
    juce::OwnedArray<juce::Component> components;
    juce::Array<BarMeter*> meters;

    juce::ComboBox presets;
    juce::TextButton saveButton { "SAVE" };
    std::unique_ptr<juce::FileChooser> chooser;

    // Los attachments van al final: se destruyen antes que sus controles
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliderLinks;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonLinks;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboLinks;
};

class VoiceProcessorAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit VoiceProcessorAudioProcessorEditor(VoiceProcessorAudioProcessor&);
    ~VoiceProcessorAudioProcessorEditor() override;
    void resized() override;

private:
    VoiceLookAndFeel look;
    VoicePanel panel;
};
