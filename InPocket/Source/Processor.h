#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine.h"

struct Loaded
{
    ip::Audio audio; ip::Analysis an; ip::Tempo tempo;
    juce::String name, path; double nameBpm = 0;
    std::vector<std::pair<float, float>> peaks; int peakStep = 256;   // overview for drawing
    juce::MemoryBlock packed;                                         // stored inside the project
};

struct Rendered
{
    juce::AudioBuffer<float> audio; ip::Plan plan; double sr = 44100, hostBpm = 120;
    double samplesPerBeat() const { return 60.0 / hostBpm * sr; }
};

struct Edit   // what the person set by hand, or what was found for them
{
    double start = 0, end = 0, srcBpm = 120;
    juce::String bpmFrom;
    bool useCustom = false; std::vector<double> custom; std::map<int, double> pins;
};

class Processor : public juce::AudioProcessor, private juce::AudioProcessorValueTreeState::Listener, private juce::Thread
{
public:
    Processor(); ~Processor() override;
    const juce::String getName() const override { return "InPocket"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; } int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {} const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
    void prepareToPlay (double, int) override; void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool hasEditor() const override { return true; } juce::AudioProcessorEditor* createEditor() override;
    void getStateInformation (juce::MemoryBlock&) override; void setStateInformation (const void*, int) override;

    // ---- used by the window
    void loadFile (const juce::File&);
    std::shared_ptr<const Loaded> getLoaded() const { const juce::ScopedLock l (lock); return loaded; }
    std::shared_ptr<const Rendered> getRendered() const { const juce::SpinLock::ScopedLockType l (swap); return rendered; }
    Edit getEdit() const { const juce::ScopedLock l (lock); return edit; }
    void setEdit (const Edit&);
    void autoStartEnd(); void fileStart();
    void preview (int slice) { previewReq = slice; }
    void stopPreview() { previewReq = -2; }
    double hostBpm() const { return bpm.load(); } bool hostKnown() const { return bpmKnown.load(); }
    bool busy() const { return working.load(); }
    juce::String getError() const { const juce::ScopedLock l (lock); return error; }
    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }
    static double gridBeats (int index, double beatsPerBar);
    ip::Settings settings (const Edit&) const;
    juce::File exportAudio (int slice); juce::File exportMidi();

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<int> version { 0 }, activeSlice { -1 };
    std::atomic<double> playBeat { -1.0 };

private:
    struct Voice
    {
        std::shared_ptr<const Rendered> r; double pos = 0, end = 0; int delay = 0, note = -1, slice = -1;
        float gain = 0, vel = 1; bool releasing = false, song = false, on = false;
    };
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    void parameterChanged (const juce::String&, float) override; void run() override;
    void doLoad (const juce::File&, juce::MemoryBlock packed, juce::String name, bool keepEdit);
    void doRender(); void defaultEdit (Edit&, const Loaded&) const;
    void startVoice (const std::shared_ptr<const Rendered>&, int slice, int note, float vel, int delay, double skip, bool song, double songPos);
    void renderVoices (juce::AudioBuffer<float>&, int from, int n);

    juce::CriticalSection lock; juce::SpinLock swap;
    std::shared_ptr<const Loaded> loaded; std::shared_ptr<const Rendered> rendered;
    std::vector<std::shared_ptr<const Rendered>> keepAlive;   // so the audio thread never frees memory
    Edit edit; juce::String error;
    struct Req { bool want = false, keepEdit = false; juce::File file; juce::MemoryBlock packed; juce::String name; } req;
    std::array<Voice, 24> voices;
    std::atomic<double> bpm { 120.0 }, sr { 44100.0 }, beatsPerBar { 4.0 }; std::atomic<bool> bpmKnown { false }, working { false };
    std::atomic<int> dirty { 0 }, done { 0 }, previewReq { -1 };
    double nextSongPos = -1e18; const Rendered* songSource = nullptr; bool wasPlaying = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Processor)
};
