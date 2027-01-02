// Loads the built .vst3 the way a DAW does and checks it from the outside.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdio>
using namespace juce;
static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); fails += ! ok; }

struct Head : AudioPlayHead
{
    bool playing = false; double ppq = 0;
    Optional<PositionInfo> getPosition() const override
    { PositionInfo p; p.setBpm (120.0); p.setTimeSignature (TimeSignature { 4, 4 }); p.setPpqPosition (ppq); p.setPpqPositionOfLastBarStart (std::floor (ppq / 4) * 4); p.setIsPlaying (playing); return p; }
};
struct Rig
{
    std::unique_ptr<AudioPluginInstance> p; Head head; MidiBuffer midi; float input = 0, peak = 0;
    void run (int samples) { peak = 0; for (; samples > 0; samples -= 480) {
        AudioBuffer<float> b (jmax (2, p->getTotalNumInputChannels(), p->getTotalNumOutputChannels()), 480);
        for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < 480; ++i) b.setSample (c, i, input);
        p->processBlock (b, midi); midi.clear(); peak = b.getMagnitude (0, 0, 480); if (head.playing) head.ppq += 480 / 24000.0; } }
    AudioProcessorParameter* param (const String& n) { for (auto* q : p->getParameters()) if (q->getName (99) == n) return q; std::printf ("FAIL no param %s\n", n.toRawUTF8()); ++fails; return nullptr; }
    void press (const String& n) { if (auto* q = param (n)) { q->setValue (1); run (480); q->setValue (0); run (480); } }
};

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    VST3PluginFormat fmt; OwnedArray<PluginDescription> found;
    fmt.findAllTypesForFile (found, argc > 1 ? argv[1] : "");
    check (found.size() == 1, "plugin scans"); if (found.isEmpty()) return 1;
    std::printf ("      %s | %s | instrument=%d\n", found[0]->name.toRawUTF8(), found[0]->category.toRawUTF8(), found[0]->isInstrument);
    check (! found[0]->isInstrument, "listed as an effect");
    String err;
    auto make = [&] (Rig& r) { r.p = fmt.createInstanceFromDescription (*found[0], 48000, 480, err); if (! r.p) return false; r.p->setPlayHead (&r.head); r.p->prepareToPlay (48000, 480); return true; };
    Rig a; check (make (a), "instantiates"); if (! a.p) return 1;

    a.input = 0.25f; a.run (4800); check (std::abs (a.peak - 0.25f) < 0.001f, "input passes through");
    a.press ("Track 1 Rec/Play"); a.run (48000); a.press ("Track 1 Rec/Play"); a.input = 0; a.run (24000);
    check (std::abs (a.peak - 0.25f) < 0.001f, "track 1 loops after host-button record");
    a.input = 0.25f; a.press ("Track 1 Rec/Play"); a.run (96000); a.press ("Track 1 Rec/Play"); a.input = 0; a.run (9600);
    check (a.peak > 0.49f, "overdub layers"); const float dubbed = a.peak;
    a.press ("Track 1 Undo/Redo"); a.run (4800); check (std::abs (a.peak - 0.25f) < 0.001f, "undo");
    a.press ("Track 1 Undo/Redo"); a.run (4800); check (std::abs (a.peak - dubbed) < 0.02f, "redo");
    a.param ("Track 1 Level")->setValue (0.5f); a.run (9600); check (std::abs (a.peak - dubbed * 0.25f) < 0.01f, "track volume");
    a.press ("Track 1 Stop"); a.run (4800); check (a.peak < 1e-4f, "stop");
    a.midi.addEvent (MidiMessage::noteOn (1, 36, 1.0f), 0); a.run (9600); check (a.peak > 0.1f, "MIDI note 36 plays track 1");
    const float before = a.peak;
    for (auto* n : { "Track 9 FX On/Off", "Input FX A On/Off", "Track FX D On/Off", "Tap Tempo" }) check (a.param (n) != nullptr, n);

    MemoryBlock state; auto t0 = Time::getMillisecondCounterHiRes(); a.p->getStateInformation (state);
    std::printf ("      state %d KB in %.1f ms\n", (int) state.getSize() / 1024, Time::getMillisecondCounterHiRes() - t0);
    Rig b; make (b); b.p->setStateInformation (state.getData(), (int) state.getSize()); b.run (9600);
    check (b.peak < 1e-4f, "reloaded project starts silent");
    b.press ("Track 1 Rec/Play"); b.run (9600); check (std::abs (b.peak - before) < 0.01f, "reloaded project still has its loop and volume");
    b.p->setStateInformation ("junk", 4); b.run (4800); check (b.peak > 0.1f, "corrupt state is ignored");

    Rig c; make (c); c.run (4800); c.head.playing = true; c.input = 0.25f; c.run (4800); c.press ("Track 2 Rec/Play"); c.run (190000); c.press ("Track 2 Rec/Play"); c.input = 0; c.run (20000);
    check (c.peak > 0.2f, "records against DAW transport");
    c.head.playing = false; c.run (9600); check (c.peak < 1e-4f, "stops with the DAW");
    c.head.ppq = 0; c.head.playing = true; c.run (9600); check (c.peak > 0.2f, "restarts with the DAW");
    std::unique_ptr<AudioProcessorEditor> ed (c.p->createEditorIfNeeded()); check (ed != nullptr && ed->getWidth() > 500, "editor opens"); ed.reset();
    std::printf ("%d failures\n", fails); return fails != 0;
}
