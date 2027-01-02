// Drives the panel with synthetic mouse events and saves screenshots.
#include "../src/PluginEditor.h"
#include <cstdio>
#define NOMINMAX
#include <windows.h>
int main (int, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    Hotkeys::file = juce::File (argv[1]).getChildFile ("test.settings"); Hotkeys::file.deleteFile();      // leave the user's own keys alone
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
    auto& panel = dynamic_cast<LooperEditor&> (*ed);
    auto choose = [&] (float x, float y, const juce::String& text) { auto m = panel.menuAt ({ x, y }); for (juce::PopupMenu::MenuItemIterator i (m, true); i.next();) if (i.getItem().text.startsWith (text) && i.getItem().action) { i.getItem().action(); return true; } return false; };
    auto pump = [] (juce::uint32 ms) { auto from = juce::Time::getMillisecondCounter(); while (juce::Time::getMillisecondCounter() - from < ms) { MSG m; while (PeekMessage (&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage (&m); DispatchMessage (&m); } Sleep (5); } };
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
    choose (1428, 301, "Edit this FX"); shot ("5-fx-page.png");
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

    // right-click: the DAW's own menu for the control's parameter
    struct FakeMenu : juce::HostProvidedContextMenu { juce::String& linked; juce::String name; FakeMenu (juce::String& l, juce::String n) : linked (l), name (n) {}
        juce::PopupMenu getEquivalentPopupMenu() const override { juce::PopupMenu m; m.addItem ("Link to controller...", [&l = linked, n = name] { l = n; }); return m; }
        void showNativeMenu (juce::Point<int>) const override {} };
    struct FakeHost : juce::AudioProcessorEditorHostContext { mutable juce::String linked;
        std::unique_ptr<juce::HostProvidedContextMenu> getContextMenuForParameter (const juce::AudioProcessorParameter* q) const override { return std::make_unique<FakeMenu> (linked, q->getName (99)); } } daw;
    check (! choose (90, 301, "Link to controller"), "no link item when the DAW offers no menu");
    panel.setHostContext (&daw);
    auto links = [&] (float x, float y, const char* name) { daw.linked = {}; const bool ok = choose (x, y, "Link to controller") && daw.linked == name; if (! ok) std::printf ("      wanted %s, got %s\n", name, daw.linked.toRawUTF8()); check (ok, name); };
    const float x1 = 77.0f + 1519.0f / 18.0f;
    links (x1, 795, "Track 1 Rec/Play"); links (x1 - 38, 618, "Track 1 Stop"); links (x1 - 38, 429, "Track 1 FX On/Off"); links (x1 + 43, 524, "Track 1 Level");
    links (429, 301, "All Start/Stop"); links (1240, 301, "Rhythm Start/Stop"); links (1118, 301, "Tap Tempo"); links (552, 301, "Track 1 Undo/Redo");
    links (90, 301, "Input FX A On/Off"); links (1580, 301, "Track FX D On/Off"); links (159, 158, "Input FX Knob"); links (1510, 158, "Track FX Knob"); links (1240, 114, "Output Level");
    check (panel.menuAt ({ 633, 134 }).getNumItems() == 0, "page buttons have no menu");
    const auto before = st (0); click (633, 134, true); check (st (0) == before && panel.menuAt ({ 5, 5 }).getNumItems() == 0, "right-click elsewhere does nothing");
    panel.setHostContext (nullptr);

    // the newer linkable buttons fire when their parameter goes from off to on
    auto push = [&] (const char* id) { p.param (id).setValueNotifyingHost (1); run (480); p.param (id).setValueNotifyingHost (0); run (480); };
    const bool fx1 = p.settings.on (looper::trackId (0, looper::T_FX)); push ("fx1"); check (p.settings.on (looper::trackId (0, looper::T_FX)) != fx1, "linked track FX button toggles once");
    const int fxB = looper::fxId (0, p.settings.geti (looper::G_INBANK), 1, looper::F_ON); const bool wasB = p.settings.on (fxB);
    push ("infxon2"); check (p.settings.on (fxB) != wasB, "linked input FX B toggles"); if (wasB) push ("infxon2"); pump (200);
    check (std::abs (p.param ("infx").getValue() * 100 - p.settings.get (fxB - looper::F_ON + looper::F_P1)) < 0.5f, "the FX knob follows the newly selected FX");
    { LooperProcessor q; q.prepareToPlay (48000, 480); q.settings.set (looper::G_SYNCSRC, 0);
      for (int i = 0; i < 4; ++i) { juce::AudioBuffer<float> b (2, 480); juce::MidiBuffer m; b.clear(); for (float v : { 1.0f, 0.0f }) { q.param ("tap").setValueNotifyingHost (v); q.processBlock (b, m); } pump (400); }
      const float bpm = q.settings.get (looper::G_TEMPO); std::printf ("      tapped %.1f bpm\n", bpm); check (bpm > 135 && bpm < 155, "linked tap button sets the tempo"); }

    // holding a linked stop button
    { LooperProcessor q; q.setPlayConfigDetails (2, 2, 48000, 480); q.prepareToPlay (48000, 480); std::unique_ptr<juce::AudioProcessorEditor> e (q.createEditor()); e->setSize (1512, 837);
      auto go = [&] (int s) { for (; s > 0; s -= 480) { juce::AudioBuffer<float> b (2, 480); juce::MidiBuffer m; for (int i = 0; i < 480; ++i) for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.3f); q.processBlock (b, m); } };
      auto hold = [&] (const char* id, bool down) { q.param (id).setValueNotifyingHost (down ? 1.0f : 0.0f); };
      auto state = [&] { return (S) q.engine.status[0].state.load(); };
      auto look = [&] { return e->createComponentSnapshot (e->getLocalBounds(), true, 1.0f); };
      auto reds = [&] { auto im = look(); int n2 = 0; for (int y = 505; y < 607; ++y) for (int x = 98; x < 202; ++x) { auto c = im.getPixelAt (x, y); n2 += c.getRed() > 200 && c.getGreen() < 100; } return n2; };
      hold ("play1", true); go (480); hold ("play1", false); go (48000); hold ("play1", true); go (480); hold ("play1", false); go (4800);
      const int none = reds(); hold ("stop1", true); go (480); check (state() == S::Stopped, "linked stop button stops at once");
      go (48000); const int half = reds(); go (38400); const int most = reds(); std::printf ("      ring pixels %d, %d, %d\n", none, half, most);
      check (none == 0 && half > 100 && most > half, "the ring fills while it is held"); check (state() == S::Stopped, "not cleared before 2 s");
      { auto f = juce::File (argv[1]).getChildFile ("12-linked-hold.png"); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (look(), o); }
      hold ("stop1", false); go (48000 * 3); check (state() == S::Stopped && reds() == 0, "letting go early keeps the loop");
      juce::MemoryBlock heldState; hold ("stop1", true); go (480); q.getStateInformation (heldState); q.setStateInformation (heldState.getData(), (int) heldState.getSize()); go (48000 * 3);
      check (state() == S::Stopped, "a project saved with the button down keeps its loop"); hold ("stop1", false); go (480);
      hold ("stop1", true); go (48000 * 2 + 960); check (state() == S::Empty && reds() == 0, "holding a linked stop button for 2 s clears"); hold ("stop1", false); go (480); }

    // changing hotkeys
    check (choose (x1, 795, "Change key (now 1)") && ed->keyPressed (KeyPress (KeyPress::F5Key)), "a new key can be chosen");
    check (ed->keyPressed (KeyPress (KeyPress::F5Key)) && ! ed->keyPressed (KeyPress ('1')), "the new key replaces the old one"); shot ("9-key-set.png");
    check (Hotkeys().code (Hotkeys::Play) == KeyPress::F5Key, "keys are remembered");
    choose (x1 - 38, 618, "Change key"); shot ("10-key-learn.png"); ed->keyPressed (KeyPress ('z')); shot ("11-key-moved.png");
    check (Hotkeys().code (Hotkeys::Stop) == 'Z' && Hotkeys().code (Hotkeys::Undo) == 0, "a key in use moves to its new button");
    choose (429, 301, "Change key"); ed->keyPressed (KeyPress (KeyPress::escapeKey)); check (Hotkeys().code (Hotkeys::All) == '0' && ! ed->keyPressed (KeyPress (KeyPress::escapeKey)), "Esc cancels");
    choose (429, 301, "Remove key"); check (! ed->keyPressed (KeyPress ('0')), "a key can be removed");
    choose (429, 301, "Reset all keys"); check (ed->keyPressed (KeyPress ('0')) && ed->keyPressed (KeyPress ('1')) && Hotkeys().code (Hotkeys::Undo) == 'Z', "reset brings the default keys back");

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
