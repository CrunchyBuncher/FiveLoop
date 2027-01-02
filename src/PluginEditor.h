#pragma once
#include "PluginProcessor.h"
#include "Hotkeys.h"

// The whole panel is drawn in one component using a fixed 1680 x 930 design space, scaled to the window.
class LooperEditor : public juce::AudioProcessorEditor, public juce::TooltipClient, private juce::Timer
{
public:
    explicit LooperEditor (LooperProcessor&);
    ~LooperEditor() override { stopTimer(); }

    void paint (juce::Graphics&) override;
    void resized() override { background = {}; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool) override;
    juce::String getTooltip() override;
    juce::PopupMenu menuAt (juce::Point<float> designPosition);     // the right-click menu; empty where there is nothing to link

private:
    enum class Id { Play, Stop, TrackBtn, FxBtn, Fader, InFx, TrFx, InEdit, TrEdit, InKnob, TrKnob, Output,
                    Menu, Loop, Exit, Enter, Left, Right, All, Undo, Knob, Tap, RhyEdit, Rhythm, Fewer, More };
    struct Control { Id id; int n; juce::Rectangle<float> r; juce::AudioProcessorParameter* button = nullptr; };     // button = the on/off parameter a controller can hold down
    enum class Page { Home, Track, Loop, Menu, Rhythm, Fx, Mixer };
    struct Press { int control = -1; float lastY = 0, carry = 0; double time = 0; bool held = false; };

    void timerCallback() override;
    void layoutTracks();                   // rebuilds the track strips when the number of tracks changes
    void press (const Control&);
    void addLinks (juce::PopupMenu&, const juce::String& paramId) const;      // the DAW's own items, such as "Link to controller"
    int actionFor (const Control&) const;                                     // its Hotkeys action, or -1
    static juce::String actionName (int action);
    void learnKey (int action);
    void stopLearning() { learning = -1; noteUntil = 0; }
    void turn (const Control&, float pixels, float& carry, bool fine);
    void show (Page, int which = 0);
    std::vector<int> pageIds() const;
    std::vector<int> visibleIds() const;
    juce::String label (int id) const;
    juce::String valueText (int id) const;
    juce::String title() const;
    void message (juce::String text) { note = text; noteUntil = juce::Time::getMillisecondCounterHiRes() + 1800; }
    const Control* hit (juce::Point<float>) const;
    float scale() const { return (float) getWidth() / 1680.0f; }
    static juce::String buttonId (const Control&);         // its on/off parameter, or empty
    bool isPressed (const Control&) const;                 // by mouse, key or linked controller
    double stopHeld (int track) const;                     // ms, however it is being held; 0 = not held
    juce::AudioProcessorParameter* paramFor (const Control&) const;

    void drawStatic (juce::Graphics&) const;
    void drawLcd (juce::Graphics&) const;
    void pill (juce::Graphics&, const Control&, juce::String, juce::Colour, bool lit) const;
    void round (juce::Graphics&, const Control&, juce::Colour, bool lit) const;
    void knob (juce::Graphics&, juce::Rectangle<float>, float value, bool pointer) const;

    LooperProcessor& proc;
    looper::Settings& set;
    looper::LooperEngine& engine;
    std::vector<Control> controls;
    juce::Image background;
    std::array<Press, 10> presses;         // one per mouse/touch source
    std::array<bool, Hotkeys::Count> keys {};       // which ones are down
    juce::SharedResourcePointer<Hotkeys> hotkeys;
    int learning = -1;                     // the action waiting for its new key
    double clearKeyTime[looper::kTracks] {};
    int shown = 0;                         // number of track strips on the panel
    size_t fixedControls = 0;              // controls before the first track strip
    Page page = Page::Home;
    int pageArg = 0, sub = 0, fxSection = 0;
    bool undoMode = false, bankMode[2] { false, false };
    bool blink = false, fastBlink = false;
    int frame = 0;
    juce::uint64 lastLook = 0;
    juce::String note; double noteUntil = 0;
    juce::TooltipWindow tips { this, 900 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperEditor)
};
