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
    std::printf ("      %.1f ms per full repaint\n%d failures\n", full, fails); return fails != 0;
}
