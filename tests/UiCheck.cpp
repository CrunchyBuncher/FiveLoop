// Drives the panel with synthetic mouse events and saves screenshots.
#include "../src/PluginEditor.h"
#include <cstdio>
#define NOMINMAX
#include <windows.h>
int main (int, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    LooperProcessor p; p.setPlayConfigDetails (2, 2, 48000, 480); p.prepareToPlay (48000, 480);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    ed->setSize (1512, 837); const float k = 0.9f; long long n = 0; int fails = 0;
    auto run = [&] (int s) { for (; s > 0; s -= 480) { juce::AudioBuffer<float> b (2, 480); juce::MidiBuffer m; for (int i = 0; i < 480; ++i, ++n) for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.4f * std::sin ((float) n * 0.03f)); p.processBlock (b, m); } };
    auto ev = [&] (float x, float y, float dx, float dy, bool right) { auto src = juce::Desktop::getInstance().getMainMouseSource(); auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (src, { (x + dx) * k, (y + dy) * k }, right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier, 0, 0, 0, 0, 0, ed.get(), ed.get(), now, { x * k, y * k }, now, 1, dy != 0); };
    auto click = [&] (float x, float y, bool right = false) { ed->mouseDown (ev (x, y, 0, 0, right)); ed->mouseUp (ev (x, y, 0, 0, right)); run (480); };
    auto drag = [&] (float x, float y, float dy) { ed->mouseDown (ev (x, y, 0, 0, false)); ed->mouseDrag (ev (x, y, 0, dy, false)); ed->mouseUp (ev (x, y, 0, dy, false)); run (480); };
    auto check = [&] (bool ok, const char* w) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", w); fails += ! ok; };
    auto shot = [&] (const char* name) { auto f = juce::File (argv[1]).getChildFile (name); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f), o); };
    auto st = [&] (int t) { return (looper::State) p.engine.status[t].state.load(); };
    auto play = [&] (int t) { click (233.0f + 300.0f * (float) t, 783); };
    using S = looper::State;

    shot ("1-idle.png");
    play (0); check (st (0) == S::Recording, "click records"); run (96000); play (0); check (st (0) == S::Playing, "click plays"); run (24000);
    play (1); run (96000); play (1); run (96000); play (1); check (st (1) == S::Overdub, "click overdubs"); run (3000);
    play (2); run (70000); click (467 + 600 - 300, 618); play (3); run (30000);
    check (st (3) == S::Recording, "track 4 records");
    drag (904, 424, 80); check (std::abs (p.param ("level3").getValue() - 0.6f) < 0.02f, "fader drags");
    click (90, 301); click (1504, 301); check (p.settings.on (looper::fxId (0, 0, 0, looper::F_ON)), "input FX A on");
    shot ("2-playing.png");
    click (552, 301); shot ("3-undo-mode.png"); play (1); check (p.engine.status[1].canRedo, "undo mode + play = undo"); click (552, 301);
    click (468, 505); shot ("4-track-page.png");
    click (1428, 301, true); shot ("5-fx-page.png");
    drag (682, 306, -30); 
    ed->mouseDown (ev (167, 618, 0, 0, false)); run (480); auto t0 = juce::Time::getMillisecondCounter();
    while (juce::Time::getMillisecondCounter() - t0 < 2300) { MSG m; while (PeekMessage (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessage (&m); } Sleep (5); }
    run (480); ed->mouseUp (ev (167, 618, 0, 0, false)); check (st (0) == S::Empty, "holding stop for 2 s clears");
    auto a = juce::Time::getMillisecondCounterHiRes(); for (int i = 0; i < 20; ++i) ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
    const double full = (juce::Time::getMillisecondCounterHiRes() - a) / 20;
    juce::Image im (juce::Image::ARGB, 1512, 837, true); a = juce::Time::getMillisecondCounterHiRes();   // what one ordinary frame redraws, worst case
    for (int i = 0; i < 20; ++i) { juce::Graphics g (im); juce::RectangleList<int> l ({ 621, 88, 260, 134 });
        for (int t = 0; t < 5; ++t) { l.add ((int) ((129 + 300 * t) * k), 611, 188, 188); l.add ((int) ((298 + 300 * t) * k), 374, 11, 195); }
        g.reduceClipRegion (l); ed->paint (g); }
    std::printf ("      %.1f ms per moving-parts repaint\n", (juce::Time::getMillisecondCounterHiRes() - a) / 20);

    // more and fewer tracks
    using juce::KeyPress; auto count = [&] { return p.settings.geti (looper::G_TRACKS); };
    auto playN = [&] (int t) { click (77.0f + 1519.0f / (float) count() * ((float) t + 0.5f), 790); };
    click (1035, 133); click (38, 783); check (count() == 5, "cannot go below 5 tracks");
    check (! ed->keyPressed (KeyPress ('6')) && ! ed->keyPressed (KeyPress ('y')), "keys of hidden tracks are left to the host");
    click (1638, 783); check (count() == 6, "plus adds a track"); shot ("6-six-tracks.png");
    for (int i = 0; i < 5; ++i) click (1638, 783);
    check (count() == 9, "stops at 9 tracks");
    check (ed->keyPressed (KeyPress ('9')) && ed->keyPressed (KeyPress ('o')), "keys 9 and O belong to track 9");
    playN (8); check (st (8) == S::Recording, "track 9 records"); run (96000); playN (8); run (48000); check (st (8) == S::Playing, "track 9 plays");
    juce::Thread::sleep (1900); shot ("7-nine-tracks.png");      // wait for the last message to leave the screen
    click (38, 783); check (count() == 9, "a track with a loop is not removed"); shot ("8-refused.png");

    juce::MemoryBlock nine; p.getStateInformation (nine);
    { LooperProcessor q; q.prepareToPlay (48000, 480); q.setStateInformation (nine.getData(), (int) nine.getSize());
      check (q.settings.geti (looper::G_TRACKS) == 9 && q.engine.snapshot (8).len > 0, "nine tracks survive save and load"); q.engine.unpin(); }
    { juce::MidiBuffer m; m.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0); juce::AudioBuffer<float> b (2, 480); b.clear(); p.processBlock (b, m); check (st (8) == S::Stopped, "MIDI note 60 stops track 9"); }
    p.engine.post (looper::Cmd::Clear, 8); run (480); click (38, 783); check (count() == 8, "minus removes an empty track");

    // A project from before tracks 6-9: no "tracks" setting, no t6-t9 settings, audio for five tracks only.
    { LooperProcessor o; o.prepareToPlay (48000, 480); juce::MemoryBlock now5, old; o.getStateInformation (now5);
      juce::MemoryInputStream in (now5, false); const int a1 = in.readInt(), a2 = in.readInt(); auto tree = juce::ValueTree::fromXml (in.readString()); auto s = tree.getChildWithName ("SETTINGS");
      for (int i = s.getNumProperties(); --i >= 0;) { auto key = s.getPropertyName (i).toString(); if (key == "tracks" || (key[0] == 't' && key[1] >= '6' && key[1] <= '9')) s.removeProperty (key, nullptr); }
      for (int i = tree.getNumChildren(); --i >= 0;) { auto id = tree.getChild (i)["id"].toString(); if (id.isNotEmpty() && id.getLastCharacter() >= '6' && id.getLastCharacter() <= '9') tree.removeChild (i, nullptr); }
      { juce::MemoryOutputStream w (old, false); w.writeInt (a1); w.writeInt (a2); w.writeString (tree.toXmlString()); w.write (static_cast<const char*> (now5.getData()) + in.getPosition(), (size_t) in.getNumBytesRemaining() - 4 * 4); }
      p.setStateInformation (old.getData(), (int) old.getSize()); run (480);
      check (count() == 5 && st (0) == S::Empty && st (8) == S::Empty && p.param ("level9").getValue() == 1.0f, "older five-track projects load as five tracks"); }
    std::printf ("      %.1f ms per full repaint\n%d failures\n", full, fails); return fails != 0;
}
