#pragma once
#include "Processor.h"

namespace col
{
    const juce::Colour panel { 0xffd5dbe0 }, raised { 0xffe6eaed }, line { 0xffa9b4bd }, ink { 0xff16232e }, soft { 0xff52626f },
                       screen { 0xff101c26 }, wave { 0xff8fd6c4 }, waveDim { 0xff35505a }, amber { 0xffffb52e }, red { 0xffff6b4a }, text { 0xffdfe9ee };
}

struct Look : juce::LookAndFeel_V4
{
    Look();
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::Font (13.0f); }
    void drawLinearSlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
};

// A row of options, one of them lit
struct Choice : juce::Component, juce::SettableTooltipClient, private juce::AudioProcessorValueTreeState::Listener, private juce::AsyncUpdater
{
    Choice (Processor&, const char* id, juce::StringArray names); ~Choice() override;
    void paint (juce::Graphics&) override; void mouseDown (const juce::MouseEvent&) override;
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override { repaint(); if (onChange) onChange(); }
    int value() const { return (int) p.param (id); }
    Processor& p; const char* id; juce::StringArray names; bool big = false; std::function<void()> onChange;
};

struct WaveView : juce::Component, juce::SettableTooltipClient, private juce::ScrollBar::Listener
{
    explicit WaveView (Processor&);
    void paint (juce::Graphics&) override; void resized() override;
    void mouseDown (const juce::MouseEvent&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override; void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override; void mouseMagnify (const juce::MouseEvent&, float) override;
    void refresh(); void showAll(); void zoom (double factor, double at);
    double seconds() const { return L ? L->audio.seconds() : 1.0; }
    float xOf (double s) const; double sOf (float x) const;
    enum class Hit { None, Start, End, Marker }; struct Target { Hit h = Hit::None; int i = -1; };
    Target hit (juce::Point<float>) const; void useCustom (Edit&) const; void scrollBarMoved (juce::ScrollBar*, double) override; void syncBar();
    Processor& p; std::shared_ptr<const Loaded> L; std::shared_ptr<const Rendered> R; Edit e; Edit dragEdit; Target drag, over;
    double from = 0, len = 1; bool dropping = false, dragging = false, moved = false; juce::ScrollBar bar { false }; juce::Rectangle<int> plot; double playS = -1;
};

struct DragOut : juce::Component, juce::SettableTooltipClient
{
    DragOut (juce::String t, std::function<juce::File()> f) : text (t), make (std::move (f)) { setMouseCursor (juce::MouseCursor::DraggingHandCursor); }
    void paint (juce::Graphics&) override; void mouseDrag (const juce::MouseEvent&) override; void mouseUp (const juce::MouseEvent&) override { busy = false; repaint(); }
    juce::String text; std::function<juce::File()> make; bool busy = false;
};

class Editor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit Editor (Processor&); ~Editor() override;
    void paint (juce::Graphics&) override; void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override; void filesDropped (const juce::StringArray&, int, int) override;
    void fileDragEnter (const juce::StringArray&, int, int) override; void fileDragExit (const juce::StringArray&) override;
private:
    void timerCallback() override; void layoutMode(); void setBpm (double, juce::String); juce::String noteName (int) const;
    Processor& p; Look look; WaveView wave; int seen = -1; juce::String status;
    Choice mode, grid, sliceBy, playFrom, engine, hold, overlap, keySnap;
    juce::TextButton load { "Load" }, half { "/2" }, twice { "x2" }, same { "Same as project" }, autoFit { "Find start and end" }, fileStart { "Use file start" }, reset { "Reset markers" }, play { "Play" }, stop { "Stop" }, fit { "Zoom out" };
    juce::Label bpm; juce::Slider tighten, pitch, gain, root, songPos;
    DragOut dragAudio, dragMidi; std::unique_ptr<juce::FileChooser> chooser; juce::TooltipWindow tips { this, 600 };
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment; std::vector<std::unique_ptr<SA>> atts;
    struct Lab { juce::String t; juce::Rectangle<int> r; }; std::vector<Lab> labels;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};
