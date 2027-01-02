#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "engine/LooperEngine.h"

class LooperProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    LooperProcessor();
    ~LooperProcessor() override { stopTimer(); }

    void prepareToPlay (double rate, int block) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "FiveLoop"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    // Loops keep sounding without input, so tell the host never to put the plugin to sleep.
    double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // UI helpers (message thread)
    void selectFx (int section, int slot);      // makes a slot the target of the big knob
    void syncFxKnob (int section);
    bool switchFx (int section, int slot);      // on/off in the current bank; true when now on (then sync the knob). Any thread
    bool tapTempo (double now = juce::Time::getMillisecondCounterHiRes());      // false when the tempo cannot be changed right now
    juce::RangedAudioParameter& param (const juce::String& id) { return *params.getParameter (id); }

    // Holding a stop button clears its track. Holds on a linked controller are timed on the audio thread, so they work with the panel closed.
    static constexpr double kClearHold = 2000.0;           // ms, as on the hardware
    std::atomic<float> stopHeld[looper::kTracks] {};       // ms the linked stop button has been held so far, 0 = not held
    std::atomic<int> holdCleared { -1 };                   // the track such a hold just cleared, for the panel's message

    looper::Settings settings;
    looper::LooperEngine engine { settings };
    juce::AudioProcessorValueTreeState params;

private:
    void timerCallback() override;

    struct Trigger { std::atomic<float>* value; std::function<void()> fire; bool last = false; };     // fire runs on the audio thread
    std::vector<Trigger> triggers;
    std::atomic<bool> resync { true };
    std::atomic<bool> fxSwitched[2] { false, false };      // left by the audio thread for the timer
    std::atomic<double> tapped { 0 };
    std::atomic<float>* faders[looper::kTracks] {};
    std::atomic<float>* stops[looper::kTracks] {};
    std::atomic<float>* output = nullptr;
    std::atomic<float>* fxKnob[2] {};
    float lastKnob[2] { -1, -1 };
    looper::HostInfo host;

    struct Saved { unsigned rev = ~0u; juce::MemoryBlock audio; float scale = 1; int length = 0; double rate = 0; };
    Saved saved[looper::kTracks];
    std::mutex stateMutex;
    juce::Array<double> taps;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperProcessor)
};
