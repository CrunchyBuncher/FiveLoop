#include "PluginEditor.h"

using namespace looper;
using juce::Colour;
using juce::Rectangle;
using juce::String;

namespace
{
const Colour kRed (0xffff3b46), kGreen (0xff3dffa0), kYellow (0xffffd23d), kPink (0xffe08cff), kBlue (0xff4d8dff),
             kPanel (0xff182c35), kSilver (0xffd9d0bd), kOff (0xff45606a), kInk (0xfff3ead8),
             kBrass (0xffd9a55b), kMuted (0xffa4b5b5), kWell (0xff0e1b21), kEdge (0xff3b5661), kLcd (0xff1c1710), kLcdInk (0xffffc46b);

juce::Font face (float size, bool bold = true) { return juce::Font (juce::FontOptions ("Arial", size, bold ? juce::Font::bold : juce::Font::plain)); }
juce::Font lcdFace (float size) { return juce::Font (juce::FontOptions ("Consolas", size, juce::Font::bold)); }
Rectangle<float> centred (float x, float y, float w, float h) { return { x - w / 2, y - h / 2, w, h }; }
constexpr double kClearHold = LooperProcessor::kClearHold;

// Where things sit in one track strip. Strips share a fixed width, so they get slimmer from 5 (roomy) to 9 (tight).
constexpr float kStripsX = 77, kStripsW = 1519;
struct Strip
{
    float left, x, pillX, pillW, stopW, faderX, faderW, numberX, playY, ring;     // ring = size of the big button, 1 = full
    Strip (int t, int count)
    {
        const float w = kStripsW / (float) count, slim = kStripsW / (float) kTracks, wide = kStripsW / (float) kMinTracks;
        auto fit = [k = (w - slim) / (wide - slim)] (float atNine, float atFive) { return atNine + (atFive - atNine) * k; };
        left = kStripsX + w * (float) t; x = left + w / 2;
        pillX = x + fit (-38, -65);   pillW = fit (78, 92);   stopW = fit (74, 88);
        faderX = x + fit (43, 71);    faderW = fit (58, 92);
        numberX = x + fit (-62, -105); playY = fit (795, 783); ring = fit (0.68f, 1.0f);
    }
};
}

LooperEditor::LooperEditor (LooperProcessor& p) : AudioProcessorEditor (p), proc (p), set (p.settings), engine (p.engine)
{
    auto add = [this] (Id id, int n, float x, float y, float w, float h) { controls.push_back ({ id, n, centred (x, y, w, h) }); };
    add (Id::InKnob, 0, 159, 158, 150, 150);
    add (Id::TrKnob, 0, 1510, 158, 150, 150);
    add (Id::InEdit, 0, 317, 205, 48, 48);
    add (Id::TrEdit, 0, 1353, 205, 48, 48);
    for (int i = 0; i < 4; ++i)
    {
        add (Id::InFx, i, 90 + 75.5f * (float) i, 301, 54, 54);
        add (Id::TrFx, i, 1352 + 76.0f * (float) i, 301, 54, 54);
        add (Id::Knob, i, 682 + 102.6f * (float) i, 306, 76, 76);
    }
    add (Id::Menu, 0, 633, 134, 40, 40);   add (Id::Loop, 0, 633, 204, 40, 40);
    add (Id::Exit, 0, 1035, 133, 40, 40);  add (Id::Enter, 0, 1118, 133, 40, 40);
    add (Id::Left, 0, 1035, 204, 40, 40);  add (Id::Right, 0, 1118, 204, 40, 40);
    add (Id::Output, 0, 1240, 114, 80, 80); add (Id::RhyEdit, 0, 1210, 204, 40, 40);
    add (Id::All, 0, 429, 301, 92, 48);    add (Id::Undo, 0, 552, 301, 92, 48);
    add (Id::Tap, 0, 1118, 301, 92, 48);   add (Id::Rhythm, 0, 1240, 301, 92, 48);
    add (Id::Fewer, 0, 38.5f, 783, 56, 56); add (Id::More, 0, 1638, 783, 56, 56);
    fixedControls = controls.size();
    layoutTracks();
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio (1680.0 / 930.0);
    setResizeLimits (840, 465, 2520, 1395);
    setSize (1176, 651);
    proc.holdCleared = -1;                  // old news
    startTimerHz (30);
}

void LooperEditor::layoutTracks()
{
    const int count = set.geti (G_TRACKS);
    if (count == shown) return;
    const size_t size = fixedControls + 5 * (size_t) count;
    for (auto& p : presses)                 // surviving controls keep their index; let go of any that disappear
        if (p.control >= (int) size)
        {
            if (auto* q = paramFor (controls[(size_t) p.control])) q->endChangeGesture();
            p.control = -1;
        }
    shown = count;
    controls.resize (fixedControls);
    for (int t = 0; t < count; ++t)
    {
        const Strip s (t, count);
        controls.push_back ({ Id::FxBtn, t, centred (s.pillX, 429, s.pillW, 48) });
        controls.push_back ({ Id::TrackBtn, t, centred (s.pillX, 505, s.pillW, 48) });
        controls.push_back ({ Id::Stop, t, centred (s.pillX, 618, s.stopW, s.stopW) });
        controls.push_back ({ Id::Fader, t, centred (s.faderX, 524, s.faderW, 260) });
        controls.push_back ({ Id::Play, t, centred (s.x, s.playY, 130 * s.ring, 130 * s.ring) });
    }
    for (auto& c : controls) if (const auto id = buttonId (c); id.isNotEmpty()) c.button = &proc.param (id);
    if (page == Page::Track && pageArg >= count) show (Page::Home);
    background = {};
    repaint();
}

//============================================================================== pages
void LooperEditor::show (Page p, int which) { page = p; pageArg = which; sub = 0; }

std::vector<int> LooperEditor::pageIds() const
{
    switch (page)
    {
        case Page::Track:
        {
            std::vector<int> v;
            for (int s : { T_MEASURE, T_SYNC, T_SYNCMODE, T_DUB, T_PAN, T_PLAYLEVEL, T_START, T_STOP, T_REVERSE, T_ONESHOT, T_PLAYMODE, T_FX }) v.push_back (trackId (pageArg, s));
            return v;
        }
        case Page::Loop:   return { G_RECACTION, G_QUANTIZE, G_AUTOREC, G_SENS, G_FADEIN, G_FADEOUT };
        case Page::Menu:   return { G_SYNCSRC, G_FOLLOW, G_LATENCY, G_THRU, G_INMODE, G_TRMODE };
        case Page::Rhythm: return { G_RHYPATTERN, G_RHYLEVEL, G_BEAT, G_TEMPO };
        case Page::Mixer:  return { G_INGAIN, G_RHYLEVEL, G_THRU, G_LATENCY };
        case Page::Fx:
        {
            const int s = pageArg, b = set.geti (s ? G_TRBANK : G_INBANK), i = set.geti (s ? G_TRTARGET : G_INTARGET);
            return { fxId (s, b, i, F_TYPE), fxId (s, b, i, F_P1), fxId (s, b, i, F_P2), fxId (s, b, i, F_P3) };
        }
        case Page::Home: break;
    }
    return { G_TEMPO, G_RHYLEVEL, G_INGAIN, G_QUANTIZE };
}

std::vector<int> LooperEditor::visibleIds() const
{
    auto v = pageIds();
    const int from = sub * 4;
    return { v.begin() + juce::jmin (from, (int) v.size()), v.begin() + juce::jmin (from + 4, (int) v.size()) };
}

String LooperEditor::label (int id) const
{
    if (id == G_INMODE) return "IN FX";
    if (id == G_TRMODE) return "TRACK FX";
    if (id >= G_FXBASE)
    {
        const int f = (id - G_FXBASE) % F_COUNT;
        if (f >= F_P1) return fxParamNames (set.geti (id - f + F_TYPE))[f - F_P1];
    }
    return String (descs()[(size_t) id].label);
}

String LooperEditor::valueText (int id) const
{
    const auto& d = descs()[(size_t) id];
    const float v = set.get (id);
    if (id == G_TEMPO) return String (engine.bpmNow.load(), 1);
    if (! d.choices.empty()) return String (d.choices[(size_t) set.geti (id)]);
    if (id < kTracks * T_COUNT && id % T_COUNT == T_PAN) return v == 0 ? String ("CENTER") : (v < 0 ? "L" : "R") + String ((int) std::abs (v));
    if (id >= G_FXBASE && (id - G_FXBASE) % F_COUNT == F_P1)
    {
        const int type = set.geti (id - F_P1 + F_TYPE);
        if (type == FX_SLICER || type == FX_DELAY || type == FX_REPEAT) return noteName (noteIndex (v));
        if (type == FX_TRANSPOSE) { const int s = juce::roundToInt (v * 0.24f) - 12; return (s > 0 ? "+" : "") + String (s); }
        if (type == FX_LPF || type == FX_HPF) { const double hz = 20.0 * std::pow (1000.0, v * 0.01); return hz < 1000 ? String ((int) hz) + "Hz" : String (hz / 1000, 1) + "k"; }
    }
    return String (juce::roundToInt (v)) + String (d.unit);
}

String LooperEditor::title() const
{
    switch (page)
    {
        case Page::Track:  return "TRACK " + String (pageArg + 1);
        case Page::Loop:   return "LOOP: REC/PLAY";
        case Page::Menu:   return "MENU: SYSTEM";
        case Page::Rhythm: return "RHYTHM";
        case Page::Mixer:  return "MIXER";
        case Page::Fx:
        {
            const int s = pageArg;
            return String (s ? "TRACK FX " : "INPUT FX ") + "ABCD"[set.geti (s ? G_TRBANK : G_INBANK)] + "-" + "ABCD"[set.geti (s ? G_TRTARGET : G_INTARGET)];
        }
        case Page::Home: break;
    }
    return {};
}

//============================================================================== input
const LooperEditor::Control* LooperEditor::hit (juce::Point<float> p) const
{
    for (auto& c : controls) if (c.r.contains (p)) return &c;
    return nullptr;
}

juce::AudioProcessorParameter* LooperEditor::paramFor (const Control& c) const
{
    switch (c.id)
    {
        case Id::Fader:  return &proc.param ("level" + String (c.n + 1));
        case Id::Output: return &proc.param ("output");
        case Id::InKnob: return &proc.param ("infx");
        case Id::TrKnob: return &proc.param ("trfx");
        default: return nullptr;
    }
}

String LooperEditor::buttonId (const Control& c)
{
    const auto n = String (c.n + 1);
    switch (c.id)
    {
        case Id::Play:   return "play" + n;
        case Id::Stop:   return "stop" + n;
        case Id::FxBtn:  return "fx" + n;
        case Id::InFx:   return "infxon" + n;
        case Id::TrFx:   return "trfxon" + n;
        case Id::All:    return "all";
        case Id::Rhythm: return "rhythm";
        case Id::Tap:    return "tap";
        default: return {};
    }
}

bool LooperEditor::isPressed (const Control& c) const
{
    for (auto& p : presses) if (p.control >= 0 && controls[(size_t) p.control].id == c.id && controls[(size_t) p.control].n == c.n) return true;
    if (const int a = actionFor (c); a >= 0 && keys[(size_t) a]) return true;
    return c.button != nullptr && c.button->getValue() > 0.5f;
}

double LooperEditor::stopHeld (int t) const
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    double ms = proc.stopHeld[t].load();
    if (clearKeyTime[t] > 0) ms = juce::jmax (ms, now - clearKeyTime[t]);
    for (auto& p : presses)
        if (p.control >= 0 && ! p.held && controls[(size_t) p.control].id == Id::Stop && controls[(size_t) p.control].n == t) ms = juce::jmax (ms, now - p.time);
    return ms;
}

void LooperEditor::press (const Control& c)
{
    switch (c.id)
    {
        case Id::Play: engine.post (undoMode ? Cmd::Undo : Cmd::Play, c.n); break;
        case Id::Stop: engine.post (Cmd::Stop, c.n); break;
        case Id::FxBtn: set.toggle (trackId (c.n, T_FX)); break;
        case Id::TrackBtn: show (Page::Track, c.n); break;
        case Id::All: engine.post (Cmd::AllStartStop); break;
        case Id::Undo: undoMode = ! undoMode; break;
        case Id::Rhythm: engine.post (Cmd::Rhythm); break;
        case Id::RhyEdit: show (Page::Rhythm); break;
        case Id::Tap:
            if (! proc.tapTempo()) message (engine.tempoLocked ? "TEMPO LOCKED BY LOOPS" : "TEMPO COMES FROM DAW");
            break;
        case Id::More: set.set (G_TRACKS, (float) (shown + 1)); break;      // the caller re-lays out the panel
        case Id::Fewer:
            if (shown <= kMinTracks) break;
            if ((State) engine.status[shown - 1].state.load() != State::Empty) message ("CLEAR TRACK " + String (shown) + " FIRST");
            else set.set (G_TRACKS, (float) (shown - 1));
            break;
        case Id::Menu: show (Page::Menu); break;
        case Id::Loop: show (Page::Loop); break;
        case Id::Exit: show (Page::Home); break;
        case Id::Enter: show (Page::Mixer); break;
        case Id::Left: sub = juce::jmax (0, sub - 1); break;
        case Id::Right: sub = juce::jmin (((int) pageIds().size() - 1) / 4, sub + 1); break;
        case Id::InEdit: case Id::TrEdit:
        {
            const int s = c.id == Id::TrEdit;
            if (bankMode[s]) bankMode[s] = false; else show (Page::Fx, s);
            break;
        }
        case Id::InFx: case Id::TrFx:
        {
            const int s = c.id == Id::TrFx;
            const int bankId = s ? G_TRBANK : G_INBANK;
            if (bankMode[s]) { set.set (bankId, (float) c.n); proc.syncFxKnob (s); break; }
            if (proc.switchFx (s, c.n)) proc.syncFxKnob (s);
            break;
        }
        default: break;
    }
}

void LooperEditor::turn (const Control& c, float px, float& carry, bool fine)
{
    if (auto* p = paramFor (c))
    {
        const float range = (c.id == Id::Fader ? 200.0f : 260.0f) * (fine ? 5.0f : 1.0f);
        p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + px / range));
        return;
    }
    if (c.id != Id::Knob) return;
    const auto ids = visibleIds();
    if (c.n >= (int) ids.size()) return;
    const int id = ids[(size_t) c.n];
    if (id == G_TEMPO && (engine.tempoLocked || set.geti (G_SYNCSRC) == 1)) { message (engine.tempoLocked ? "TEMPO LOCKED BY LOOPS" : "TEMPO COMES FROM DAW"); return; }
    const auto& d = descs()[(size_t) id];
    const bool coarse = ! d.choices.empty();
    const float unit = coarse ? 1.0f : (id == G_TEMPO ? (fine ? 0.1f : 1.0f) : d.step);
    const float perStep = coarse ? 22.0f : (fine ? 12.0f : 2.2f);
    carry += px;
    const int steps = (int) (carry / perStep);
    if (steps == 0) return;
    carry -= (float) steps * perStep;
    set.set (id, set.get (id) + (float) steps * unit);
    if (id >= G_FXBASE)
    {
        const int f = (id - G_FXBASE) % F_COUNT;
        if (f == F_P1) proc.syncFxKnob (pageArg);
    }
}

//============================================================================== right-click menu and hotkeys
int LooperEditor::actionFor (const Control& c) const
{
    switch (c.id)
    {
        case Id::Play:   return Hotkeys::Play + c.n;
        case Id::Stop:   return Hotkeys::Stop + c.n;
        case Id::All:    return Hotkeys::All;
        case Id::Undo:   return Hotkeys::Undo;
        case Id::Rhythm: return Hotkeys::Rhythm;
        default: return -1;
    }
}

String LooperEditor::actionName (int a)
{
    if (a < Hotkeys::All) return "TRACK " + String (a % kTracks + 1) + (a < Hotkeys::Stop ? " REC/PLAY" : " STOP");
    return a == Hotkeys::All ? "ALL START/STOP" : a == Hotkeys::Undo ? "UNDO/REDO" : "RHYTHM";
}

void LooperEditor::learnKey (int action)
{
    learning = action;
    for (auto& t : clearKeyTime) t = 0;
    note = "PRESS A KEY: " + actionName (action);
    noteUntil = std::numeric_limits<double>::infinity();
    grabKeyboardFocus();
}

void LooperEditor::addLinks (juce::PopupMenu& menu, const String& paramId) const
{
    auto* context = getHostContext();
    std::shared_ptr<juce::HostProvidedContextMenu> host (context != nullptr ? context->getContextMenuForParameter (&proc.param (paramId)) : nullptr);
    if (host == nullptr) { menu.addItem ("Link this from the DAW's parameter list", false, false, nullptr); return; }
    const auto items = host->getEquivalentPopupMenu();
    if (items.getNumItems() == 0)           // the DAW only offers its own menu window
    {
        menu.addItem ("DAW options...", [this, host] { host->showNativeMenu (getMouseXYRelative()); });
        return;
    }
    for (juce::PopupMenu::MenuItemIterator i (items); i.next();) menu.addItem (i.getItem());
}

juce::PopupMenu LooperEditor::menuAt (juce::Point<float> pos)
{
    juce::PopupMenu m;
    const auto* c = hit (pos);
    if (c == nullptr) return m;
    const auto n = String (c->n + 1);
    auto link = [&] (const String& id) { m.addSectionHeader (proc.param (id).getName (99)); addLinks (m, id); };
    auto linkSub = [&] (const String& id) { juce::PopupMenu s; addLinks (s, id); m.addSubMenu (proc.param (id).getName (99), s); };
    switch (c->id)
    {
        case Id::Play:   link (buttonId (*c)); linkSub ("undo" + n); break;
        case Id::Stop:   link (buttonId (*c)); linkSub ("clear" + n); break;
        case Id::Undo:   for (int t = 1; t <= shown; ++t) linkSub ("undo" + String (t)); break;
        case Id::All: case Id::Rhythm: case Id::Tap: case Id::FxBtn: link (buttonId (*c)); break;
        case Id::InFx: case Id::TrFx:
        {
            const int s = c->id == Id::TrFx, slot = c->n;
            m.addItem ("Edit this FX", [this, s, slot] { proc.selectFx (s, slot); show (Page::Fx, s); });
            link (buttonId (*c));
            break;
        }
        case Id::Fader: case Id::Output: case Id::InKnob: case Id::TrKnob:
            link (static_cast<juce::RangedAudioParameter*> (paramFor (*c))->getParameterID());
            break;
        default: return m;
    }
    if (const int a = actionFor (*c); a >= 0)
    {
        const auto key = hotkeys->text (a);
        m.addSectionHeader ("Keyboard");
        m.addItem (key.isEmpty() ? String ("Set key...") : "Change key (now " + key + ")...", [this, a] { learnKey (a); });
        m.addItem ("Remove key", key.isNotEmpty(), false, [this, a] { hotkeys->assign (a, 0); });
        m.addItem ("Reset all keys to default", [this] { hotkeys->reset(); message ("KEYS RESET"); });
    }
    return m;
}

void LooperEditor::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto pos = e.position / scale();
    auto* c = hit (pos);
    const auto i = (size_t) juce::jlimit (0, 9, e.source.getIndex());
    if (learning >= 0) stopLearning();
    if (! c) return;
    if (e.mods.isPopupMenu())
    {
        if (auto m = menuAt (pos); m.getNumItems() > 0)
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition().withDeletionCheck (*this));
        return;
    }
    presses[i] = { (int) (c - controls.data()), pos.y, 0, juce::Time::getMillisecondCounterHiRes(), false };
    if (auto* p = paramFor (*c)) p->beginChangeGesture();
    press (*c);
    layoutTracks();
    repaint();
}

void LooperEditor::mouseDrag (const juce::MouseEvent& e)
{
    auto& p = presses[(size_t) juce::jlimit (0, 9, e.source.getIndex())];
    if (p.control < 0) return;
    const float y = e.position.y / scale();
    turn (controls[(size_t) p.control], p.lastY - y, p.carry, e.mods.isShiftDown());
    p.lastY = y;
}

void LooperEditor::mouseUp (const juce::MouseEvent& e)
{
    auto& p = presses[(size_t) juce::jlimit (0, 9, e.source.getIndex())];
    if (p.control >= 0) if (auto* q = paramFor (controls[(size_t) p.control])) q->endChangeGesture();
    p.control = -1;
    repaint();
}

void LooperEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    auto* c = hit (e.position / scale());
    if (! c || e.mods.isPopupMenu()) return;
    if (auto* p = paramFor (*c)) { p->setValueNotifyingHost (p->getDefaultValue()); return; }
    const auto ids = visibleIds();
    if (c->id == Id::Knob && c->n < (int) ids.size()) set.set (ids[(size_t) c->n], descs()[(size_t) ids[(size_t) c->n]].def);
}

void LooperEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    auto* c = hit (e.position / scale());
    if (! c) return;
    float carry = 0;
    const bool stepped = c->id == Id::Knob && c->n < (int) visibleIds().size() && ! descs()[(size_t) visibleIds()[(size_t) c->n]].choices.empty();
    const float px = stepped ? (w.deltaY > 0 ? 22.5f : w.deltaY < 0 ? -22.5f : 0.0f) : w.deltaY * 50.0f;
    if (auto* p = paramFor (*c)) p->beginChangeGesture();
    turn (*c, px, carry, e.mods.isShiftDown());
    if (auto* p = paramFor (*c)) p->endChangeGesture();
}

bool LooperEditor::keyPressed (const juce::KeyPress& k)
{
    const bool combo = k.getModifiers().isCtrlDown() || k.getModifiers().isAltDown();
    if (learning >= 0)
    {
        if (k.getKeyCode() == juce::KeyPress::escapeKey) { stopLearning(); return true; }
        if (combo) return true;                            // single keys only: keep waiting
        const int action = std::exchange (learning, -1), code = Hotkeys::codeOf (k);
        const int loser = hotkeys->assign (action, code);
        keys[(size_t) action] = true;                      // still held from choosing it, so it must not play yet
        if (loser >= 0) keys[(size_t) loser] = false;
        message (hotkeys->text (action) + " = " + actionName (action) + (loser >= 0 ? "\n(WAS " + actionName (loser) + ")" : String()));
        return true;
    }
    if (combo) return false;
    const int i = hotkeys->find (Hotkeys::codeOf (k));
    if (i < 0) return false;
    return i >= Hotkeys::All || i % kTracks < shown;        // keys of hidden tracks go to the host. The action itself happens in keyStateChanged, without key repeat
}

bool LooperEditor::keyStateChanged (bool)
{
    const auto mods = juce::ModifierKeys::getCurrentModifiers();
    bool used = false;
    for (int i = 0; i < (int) keys.size(); ++i)
    {
        const bool down = hotkeys->isDown (i);
        const bool was = std::exchange (keys[(size_t) i], down);
        if (down == was || learning >= 0) continue;
        const int t = i % kTracks;
        const bool play = i < kTracks, stop = ! play && i < 2 * kTracks;
        if ((play || stop) && t >= shown) continue;
        used = true;
        if (! down || mods.isCtrlDown() || mods.isAltDown()) { if (stop) clearKeyTime[t] = 0; continue; }
        if (play) engine.post (undoMode ? Cmd::Undo : Cmd::Play, t);
        else if (stop) { engine.post (Cmd::Stop, t); clearKeyTime[t] = juce::Time::getMillisecondCounterHiRes(); }
        else if (i == Hotkeys::All) engine.post (Cmd::AllStartStop);
        else if (i == Hotkeys::Undo) undoMode = ! undoMode;
        else engine.post (Cmd::Rhythm);
    }
    return used || learning >= 0;
}

void LooperEditor::timerCallback()
{
    layoutTracks();                         // the host may have loaded a project with a different number of tracks
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (auto& p : presses)
    {
        if (p.control < 0 || p.held) continue;
        const auto& c = controls[(size_t) p.control];
        if (c.id == Id::Stop && now - p.time > kClearHold) { p.held = true; engine.post (Cmd::Clear, c.n); message ("TRACK " + String (c.n + 1) + " CLEARED"); }
        if ((c.id == Id::InEdit || c.id == Id::TrEdit) && now - p.time > 700) { p.held = true; bankMode[c.id == Id::TrEdit] = true; message ("PRESS A-D TO PICK BANK"); }
    }
    for (int i = 0; i < (int) keys.size(); ++i)        // a key let go while another window had the keyboard
        if (keys[(size_t) i] && ! hotkeys->isDown (i))
        {
            keys[(size_t) i] = false;
            if (i >= Hotkeys::Stop && i < Hotkeys::All) clearKeyTime[i - Hotkeys::Stop] = 0;
        }
    if (const int t = proc.holdCleared.exchange (-1); t >= 0) message ("TRACK " + String (t + 1) + " CLEARED");
    for (int t = 0; t < kTracks; ++t)
        if (clearKeyTime[t] > 0 && now - clearKeyTime[t] > kClearHold) { clearKeyTime[t] = 0; engine.post (Cmd::Clear, t); message ("TRACK " + String (t + 1) + " CLEARED"); }
    ++frame;
    blink = (frame / 8) % 2 == 0; fastBlink = (frame / 3) % 2 == 0;

    // Repaint everything only when a light, knob or page changed; otherwise just the parts that move.
    juce::uint64 h = 1469598103934665603ull;
    auto mix = [&h] (juce::uint64 v) { h = (h ^ v) * 1099511628211ull; };
    auto mixF = [&mix] (float v) { mix ((juce::uint64) (juce::int64) std::lround (v * 1000.0f)); };
    for (int i = 0; i < kSettings; ++i) mixF (set.get (i));
    bool pending = false, holding = false;
    for (auto& st : engine.status) { mix ((juce::uint64) st.state.load()); mix (st.canUndo); mix (st.canRedo); mix (st.content); mix (st.pending); pending = pending || st.pending; }
    if (pending) { mix (blink); mix (fastBlink); }
    for (auto& c : controls) if (auto* q = paramFor (c)) mixF (q->getValue());
    for (auto& c : controls) mix (isPressed (c));
    for (int t = 0; t < shown; ++t) { const bool held = stopHeld (t) > 0; mix (held); holding = holding || held; }
    mix ((juce::uint64) page); mix ((juce::uint64) pageArg); mix ((juce::uint64) sub);
    mix (undoMode); mix (bankMode[0]); mix (bankMode[1]); mix (engine.rhythmOn); mix (engine.anyActive);
    if (h != lastLook || holding) { lastLook = h; repaint(); return; }

    auto area = [this] (Rectangle<float> r) { repaint ((r * scale()).getSmallestIntegerContainer().expanded (1)); };
    if (frame % 2 == 0) { area ({ 690, 98, 288, 148 }); area (centred (1118, 301, 112, 68)); }
    for (int t = 0; t < shown; ++t)
    {
        const auto& st = engine.status[t];
        if ((State) st.state.load() == State::Empty && st.level.load() < 0.001f) continue;
        const Strip s (t, shown);
        area (centred (s.x, s.playY, 208 * s.ring, 208 * s.ring));
        area (centred (s.faderX, 524, 12, 216));
    }
}

String LooperEditor::getTooltip()
{
    auto* c = hit (getMouseXYRelative().toFloat() / scale());
    if (! c) return {};
    const auto n = c->n + 1;
    const int action = actionFor (*c);
    const auto key = action >= 0 && hotkeys->code (action) != 0 ? "  (key " + hotkeys->text (action) + ")" : String();
    const String link = action >= 0 ? ".\nRight-click to link a controller or change the key" : ".\nRight-click to link a controller";
    switch (c->id)
    {
        case Id::Play: return undoMode ? "Undo / redo track " + String (n) + "  (green = undo, red = redo)" : "Record > play > overdub" + key + link;
        case Id::Stop: return "Stop. Hold 2 seconds to clear the track" + key + link;
        case Id::More: return shown < kTracks ? "Add a track" : "All " + String (kTracks) + " tracks are in use";
        case Id::Fewer: return shown > kMinTracks ? "Remove track " + String (shown) + " (clear it first)" : "The looper has at least " + String (kMinTracks) + " tracks";
        case Id::TrackBtn: return "Track " + String (n) + " settings";
        case Id::FxBtn: return "Send this track through the FX (on/off)" + link;
        case Id::Fader: return "Track volume. Double-click to reset" + link;
        case Id::InFx: case Id::TrFx: return "FX on/off. Right-click to edit it or link a controller";
        case Id::InEdit: case Id::TrEdit: return "Edit the selected FX. Hold, then press A-D to change bank";
        case Id::InKnob: case Id::TrKnob: return "Controls the selected (pink) FX" + link;
        case Id::Output: return "Output level" + link;
        case Id::Undo: return "Undo mode: then press a track's play button" + key + link;
        case Id::All: return "Start or stop all tracks" + key + link;
        case Id::Tap: return "Tap tempo (when CLOCK is INTERNAL)" + link;
        case Id::Rhythm: return "Built-in rhythm on/off" + key + link;
        case Id::RhyEdit: return "Rhythm settings";
        case Id::Menu: return "System: DAW clock, latency compensation, input thru";
        case Id::Loop: return "Recording: rec action, quantize, auto rec, fades";
        case Id::Exit: return "Back to the main screen";
        case Id::Enter: return "Mixer";
        case Id::Left: case Id::Right: return "Previous / next page";
        case Id::Knob: return "Drag up/down. Changes the value shown above it on the screen. Shift = fine";
    }
    return {};
}

//============================================================================== drawing
void LooperEditor::knob (juce::Graphics& g, Rectangle<float> r, float v, bool pointer) const
{
    g.setColour (juce::Colours::black.withAlpha (0.6f)); g.fillEllipse (r.expanded (5).translated (0, 4));
    g.setGradientFill ({ Colour (0xff4d6a75), r.getX(), r.getY(), Colour (0xff101f26), r.getX(), r.getBottom(), false });
    g.fillEllipse (r);
    const auto c = r.getCentre(); const float R = r.getWidth() / 2;
    g.setColour (Colour (0xff0c181d));
    for (int i = 0; i < 40; ++i)
    {
        const float a = (float) i * juce::MathConstants<float>::twoPi / 40;
        g.drawLine ({ c.getPointOnCircumference (R * 0.88f, a), c.getPointOnCircumference (R, a) }, 1.6f);
    }
    auto in = r.reduced (R * 0.17f);
    g.setGradientFill ({ Colour (0xff36525d), in.getX(), in.getY(), Colour (0xff1b3039), in.getRight(), in.getBottom(), false });
    g.fillEllipse (in);
    if (pointer)
    {
        const float a = (v - 0.5f) * 5.0f;
        g.setColour (kBrass.brighter (0.25f));
        g.drawLine ({ c.getPointOnCircumference (R * 0.56f, a), c.getPointOnCircumference (R * 0.8f, a) }, juce::jmax (2.5f, R * 0.06f));
    }
}

static void glow (juce::Graphics& g, const juce::Path& p, Colour c, float w, bool lit)
{
    if (lit)
        for (float e : { 14.0f, 9.0f, 5.0f }) { g.setColour (c.withAlpha (0.10f)); g.strokePath (p, juce::PathStrokeType (w + e)); }
    g.setColour (lit ? c.brighter (0.35f) : kOff);
    g.strokePath (p, juce::PathStrokeType (w));
}

void LooperEditor::pill (juce::Graphics& g, const Control& c, String text, Colour col, bool lit) const
{
    auto r = c.r.reduced (5); if (isPressed (c)) r = r.reduced (1.5f);
    juce::Path p; p.addRoundedRectangle (r, r.getHeight() / 2);
    g.setColour (lit ? col.withAlpha (0.10f).overlaidWith (Colour (0x22000000)) : kWell); g.fillPath (p);
    glow (g, p, col, 4.5f, lit);
    g.setColour (lit ? col.brighter (0.5f) : kMuted);
    const auto lines = juce::StringArray::fromLines (text);
    g.setFont (face (lines.size() > 1 ? 12.5f : 16.0f));
    const float h = 12.5f; float y = r.getCentreY() - h * (float) lines.size() / 2;
    for (auto& l : lines) { g.drawText (l, Rectangle<float> (r.getX(), lines.size() > 1 ? y : r.getY(), r.getWidth(), lines.size() > 1 ? h : r.getHeight()), juce::Justification::centred, false); y += h; }
}

void LooperEditor::round (juce::Graphics& g, const Control& c, Colour col, bool lit) const
{
    auto r = c.r.reduced (6); if (isPressed (c)) r = r.reduced (1.5f);
    juce::Path p; p.addEllipse (r);
    g.setGradientFill ({ Colour (0xff213a44), r.getX(), r.getY(), Colour (0xff0f1e25), r.getX(), r.getBottom(), false }); g.fillPath (p);
    glow (g, p, col, r.getWidth() > 60 ? 6.0f : 4.0f, lit);
}

void LooperEditor::drawStatic (juce::Graphics& g) const
{
    g.fillAll (Colour (0xff0d181d));
    Rectangle<float> top (13, 12, 1647, 640), low (77, 365, 1519, 547);
    g.setGradientFill ({ Colour (0xff27434f), 0, 12, kPanel, 0, 380, false }); g.fillRoundedRectangle (top, 18);
    g.setColour (kEdge); g.drawRoundedRectangle (top, 18, 2);
    g.setGradientFill ({ Colour (0xff1c323c), 0, 365, Colour (0xff12222a), 0, 912, false }); g.fillRoundedRectangle (low, 18);
    g.setColour (kEdge); g.drawRoundedRectangle (low, 18, 1.5f);
    g.setColour (kBrass.darker (0.25f)); g.fillRect (34.0f, 351.0f, 1602.0f, 9.0f);
    for (int i = 1; i < shown; ++i)
    {
        const float x = Strip (i, shown).left;
        g.setColour (Colour (0xff0d181d)); g.fillRect (x - 5, 366.0f, 9.0f, 545.0f);
        g.setColour (kEdge); g.fillRect (x - 6, 366.0f, 1.5f, 545.0f);
    }

    // header band
    g.setColour (kBrass); g.fillRect (166.0f, 60.0f, 1338.0f, 3.0f);
    juce::Path band; band.startNewSubPath (540, 60); band.lineTo (1140, 60); band.lineTo (1090, 84); band.lineTo (590, 84); band.closeSubPath(); g.fillPath (band);
    g.setColour (kWell); g.setFont (face (20)); g.drawText (String (shown) + "-TRACK LOOPER", Rectangle<float> (590, 61, 500, 22), juce::Justification::centred);
    g.setColour (kInk); g.setFont (juce::Font (juce::FontOptions ("Arial", 27, juce::Font::bold | juce::Font::italic)));
    g.drawText ("FiveLoop", Rectangle<float> (256, 74, 220, 32), juce::Justification::left);

    auto text = [&] (String s, float x, float y, float size, Colour c = kInk) { g.setColour (c); g.setFont (face (size)); g.drawText (s, centred (x, y, 220, size + 6), juce::Justification::centred); };
    auto tag = [&] (String s, float x, float y) { g.setColour (kSilver); g.drawRoundedRectangle (centred (x, y, 56, 20), 10, 1.5f); text (s, x, y, 13); };
    tag ("EDIT", 316, 149); text ("(FX BANK: HOLD)", 316, 168, 11);
    tag ("EDIT", 1353, 149); text ("(FX BANK: HOLD)", 1353, 168, 11);
    text ("INPUT FX", 297, 247, 19, kBrass); text ("TRACK FX", 1375, 247, 19, kBrass);
    g.setColour (kBrass); g.fillRect (166.0f, 258.0f, 178.0f, 2.5f); g.fillRect (1326.0f, 258.0f, 178.0f, 2.5f);

    for (auto& [s, y] : { std::pair<const char*, float> { "MENU", 134.0f }, { "LOOP", 204.0f } })
    { g.setColour (kSilver); g.drawRoundedRectangle (centred (604, y, 100, 42), 21, 1.5f); text (s, 590, y, 14); }
    text ("EXIT", 1035, 106, 13); text ("ENTER", 1118, 106, 13);
    text (String::fromUTF8 ("\xe2\x97\x80"), 1035, 175, 13); text (String::fromUTF8 ("\xe2\x96\xb6"), 1118, 175, 13);
    text ("OUTPUT", 1172, 82, 12.5f); text ("LEVEL", 1172, 96, 12.5f);
    tag ("EDIT", 1258, 204); text ("RHYTHM", 1240, 247, 17);
    for (int i = 0; i < 4; ++i) text (String (i + 1), 682 + 102.6f * (float) i, 261, 11, kMuted);

    for (float x : { 159.0f, 1510.0f })
    {
        g.setColour (kSilver); juce::Path a; a.addCentredArc (x, 158, 98, 98, 0, x < 800 ? 0.35f : 3.5f, x < 800 ? 2.8f : 5.9f, true); g.strokePath (a, juce::PathStrokeType (3));
    }

    g.setColour (kEdge); g.fillRoundedRectangle (684, 92, 300, 160, 5);

    text ("TRACKS", 38.5f, 826, 11, kMuted); text ("TRACKS", 1638, 826, 11, kMuted);

    for (int t = 0; t < shown; ++t)
    {
        const Strip s (t, shown);
        text ("CLEAR: HOLD", s.pillX, 558, 11);
        g.setColour (kInk); g.setFont (juce::Font (juce::FontOptions ("Arial", 34, juce::Font::bold | juce::Font::italic)));
        g.drawText (String (t + 1), centred (s.numberX, 682, 40, 40), juce::Justification::centred);
        g.setColour (Colour (0xff152830)); g.fillRect (centred (s.faderX, 524, s.faderW + 2, 262));
        g.setColour (kEdge); g.drawRect (centred (s.faderX, 524, s.faderW + 2, 262), 1.5f);
        g.setColour (Colour (0xff091318)); g.fillRect (centred (s.faderX, 524, 16, 220));
        g.setColour (kMuted.withAlpha (0.55f));
        for (int i = 0; i <= 10; ++i) { const float y = 424.0f + 20.0f * (float) i; g.fillRect (s.faderX - s.faderW / 2 + 6, y, i % 5 ? 8.0f : 14.0f, 1.5f); }
        auto r = centred (s.x, s.playY, 224 * s.ring, 224 * s.ring);
        g.setGradientFill ({ Colour (0xff22404b), r.getX(), r.getY(), Colour (0xff0d1b21), r.getX(), r.getBottom(), false }); g.fillEllipse (r);
        g.setColour (kEdge); g.drawEllipse (r, 2);
    }
}

void LooperEditor::drawLcd (juce::Graphics& g) const
{
    Rectangle<float> r (692, 100, 284, 144);
    g.setGradientFill ({ kLcd.brighter (0.08f), r.getX(), r.getY(), kLcd, r.getX(), r.getBottom(), false }); g.fillRect (r);
    const Colour ink = kLcdInk;
    auto text = [&] (String s, float x, float y, float w, float h, float size, juce::Justification j, float alpha = 1.0f)
    { g.setColour (ink.withAlpha (alpha)); g.setFont (lcdFace (size)); g.drawText (s, Rectangle<float> (x, y, w, h), j, false); };
    const auto L = juce::Justification::centredLeft, R = juce::Justification::centredRight, C = juce::Justification::centred;

    const bool home = page == Page::Home;
    if (home)
    {
        const bool host = engine.hostClock;
        text (engine.tempoMismatch ? "DAW TEMPO CHANGED" : host ? "DAW" : engine.tempoLocked ? "LOOP" : set.geti (G_SYNCSRC) == 1 ? "DAW STOP" : "INT", 698, 102, 170, 18, 14, L);
        text (String::fromUTF8 ("\xe2\x99\xa9=") + String (engine.bpmNow.load(), 1), 870, 102, 100, 18, 14, R);
        const float w = 277.0f / (float) shown;
        const bool tight = shown > 6;           // no room for state and length side by side: show the state only
        for (int t = 0; t < shown; ++t)
        {
            auto& s = engine.status[t];
            const float x = 697.0f + w * (float) t;
            const auto st = (State) s.state.load();
            static const char* names[] = { "--", "WAIT", "REC", "PLAY", "DUB", "STOP", "WAIT" };
            text (String (t + 1), x, 121, 14, 18, 15, L);
            text (names[(int) st], tight ? x : x + 13, tight ? 156.0f : 121.0f, 40, tight ? 16.0f : 18.0f, tight ? 12.0f : 13.0f, L, st == State::Empty ? 0.45f : 1.0f);
            Rectangle<float> bar (x, 142, w - 5.4f, 12);
            g.setColour (ink.withAlpha (0.8f)); g.drawRect (bar, 1.2f);
            if (st != State::Empty) g.fillRect (bar.reduced (2).withWidth ((w - 9.4f) * juce::jlimit (0.0f, 1.0f, s.pos.load())));
            const int m = s.measures;
            if (! tight) text (st == State::Empty ? "" : m > 0 ? String (m) + " BAR" : String (s.seconds.load(), 1) + "s", x, 156, 52, 16, 12.5f, L);
        }
        if (undoMode) { g.setColour (ink); g.fillRect (697.0f, 175.0f, 274.0f, 18.0f); g.setColour (kLcd); g.setFont (lcdFace (13)); g.drawText ("UNDO/REDO: PRESS A TRACK", Rectangle<float> (697, 175, 274, 18), C); }
        else if (engine.rhythmOn || host || engine.anyActive)
        {
            const int beats = juce::jlimit (1, 16, host ? 4 : set.geti (G_BEAT) + 2);
            for (int i = 0; i < beats; ++i) { Rectangle<float> d (697.0f + 17.0f * (float) i, 179, 11, 11); g.setColour (ink); if (i == (int) engine.beatNow.load()) g.fillRect (d); else g.drawRect (d, 1.2f); }
        }
    }
    else
    {
        text (title(), 698, 103, 230, 22, 17, L);
        const int pages = ((int) pageIds().size() + 3) / 4;
        if (pages > 1) text (String (sub + 1) + "/" + String (pages), 920, 103, 50, 22, 15, R);
        g.setColour (ink.withAlpha (0.6f)); g.fillRect (697.0f, 127.0f, 274.0f, 1.5f);
    }

    const auto ids = visibleIds();
    for (int i = 0; i < (int) ids.size(); ++i)
    {
        const float x = 694.0f + 70.0f * (float) i;
        const int id = ids[(size_t) i];
        text (label (id), x, home ? 197.0f : 140.0f, 70, 18, 12.5f, C, 0.85f);
        const auto v = valueText (id);
        text (v, x, home ? 214.0f : 162.0f, 70, 26, v.length() > 8 ? 12.0f : v.length() > 6 ? 14.0f : 18.0f, C);
        const auto& d = descs()[(size_t) id];
        if (! home)
        {
            Rectangle<float> bar (x + 8, 200, 54, 9);
            g.setColour (ink.withAlpha (0.7f)); g.drawRect (bar, 1.0f);
            g.fillRect (bar.reduced (2).withWidth (50.0f * (set.get (id) - d.min) / juce::jmax (0.001f, d.max - d.min)));
        }
    }
    if (! home) text ("EXIT: BACK", 698, 222, 200, 18, 12, L, 0.6f);

    if (juce::Time::getMillisecondCounterHiRes() < noteUntil)
    {
        auto b = r.withSizeKeepingCentre (262, 44);
        g.setColour (ink); g.fillRect (b); g.setColour (kLcd); g.setFont (lcdFace (16)); g.drawFittedText (note, b.toNearestInt(), C, 2);
    }
}

void LooperEditor::paint (juce::Graphics& g)
{
    const float px = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
    const int w = juce::roundToInt ((float) getWidth() * px), h = juce::roundToInt ((float) getHeight() * px);
    if (background.getWidth() != w || background.getHeight() != h)
    {
        background = juce::Image (juce::Image::RGB, juce::jmax (1, w), juce::jmax (1, h), false);
        juce::Graphics b (background);
        b.addTransform (juce::AffineTransform::scale ((float) w / 1680.0f));
        drawStatic (b);
    }
    g.drawImage (background, getLocalBounds().toFloat());
    g.addTransform (juce::AffineTransform::scale (scale()));
    if (g.clipRegionIntersects ({ 690, 98, 288, 148 })) drawLcd (g);

    for (auto& c : controls)
    {
        const int t = c.n;
        if (! g.clipRegionIntersects (c.r.expanded (c.id == Id::Play ? 40.0f : 16.0f).getSmallestIntegerContainer())) continue;
        switch (c.id)
        {
            case Id::InKnob: case Id::TrKnob: knob (g, c.r.reduced (10), paramFor (c)->getValue(), true); break;
            case Id::Output: knob (g, c.r.reduced (7), paramFor (c)->getValue(), true); break;
            case Id::Knob:
            {
                const auto ids = visibleIds();
                const bool used = t < (int) ids.size();
                const auto& d = descs()[(size_t) (used ? ids[(size_t) t] : 0)];
                knob (g, c.r.reduced (5), used ? (set.get (ids[(size_t) t]) - d.min) / juce::jmax (0.001f, d.max - d.min) : 0, used);
                break;
            }
            case Id::InFx: case Id::TrFx:
            {
                const int s = c.id == Id::TrFx, b = set.geti (s ? G_TRBANK : G_INBANK);
                const bool on = set.on (fxId (s, b, t, F_ON)), target = set.geti (s ? G_TRTARGET : G_INTARGET) == t;
                const bool lit = bankMode[s] ? b == t : on;
                const auto col = bankMode[s] ? kBlue : target ? kPink : kRed;
                round (g, c, col, lit);
                g.setColour (lit ? col.brighter (0.6f) : target ? kPink.withAlpha (0.7f) : kMuted); g.setFont (face (20));
                g.drawText (String::charToString ("ABCD"[t]), c.r, juce::Justification::centred);
                g.setColour (kMuted); g.setFont (face (10));
                g.drawText (String (descs()[(size_t) fxId (s, b, t, F_TYPE)].choices[(size_t) set.geti (fxId (s, b, t, F_TYPE))]), centred (c.r.getCentreX(), 335, 76, 12), juce::Justification::centred);
                break;
            }
            case Id::InEdit: case Id::TrEdit: round (g, c, kSilver, page == Page::Fx && pageArg == (c.id == Id::TrEdit)); break;
            case Id::Menu: round (g, c, kSilver, page == Page::Menu); break;
            case Id::Loop: round (g, c, kSilver, page == Page::Loop); break;
            case Id::RhyEdit: round (g, c, kSilver, page == Page::Rhythm); break;
            case Id::Enter: round (g, c, kSilver, page == Page::Mixer); break;
            case Id::Fewer: case Id::More:
            {
                const bool more = c.id == Id::More, can = more ? shown < kTracks : shown > kMinTracks;
                round (g, c, kSilver, can);
                g.setColour (can ? kSilver : kOff);
                g.fillRect (c.r.withSizeKeepingCentre (18, 4));
                if (more) g.fillRect (c.r.withSizeKeepingCentre (4, 18));
                break;
            }
            case Id::Exit: case Id::Left: case Id::Right: round (g, c, kSilver, false); break;
            case Id::All: pill (g, c, "ALL\nSTART/STOP", kGreen, engine.anyActive); break;
            case Id::Undo: pill (g, c, "UNDO/\nREDO", kSilver, undoMode); break;
            case Id::Tap: pill (g, c, "TAP\nTEMPO", kGreen, engine.beatNow.load() - std::floor (engine.beatNow.load()) < 0.2f); break;
            case Id::Rhythm: pill (g, c, "START/\nSTOP", kSilver, engine.rhythmOn); break;
            case Id::FxBtn: pill (g, c, "FX", kRed, set.on (trackId (t, T_FX))); break;
            case Id::TrackBtn: pill (g, c, "TRACK", kGreen, engine.status[t].content); break;

            case Id::Stop:
            {
                round (g, c, kSilver, true);
                g.setColour (kSilver); g.fillRect (c.r.withSizeKeepingCentre (19, 19));
                if (const double held = stopHeld (t); held > 0)          // progress of hold-to-clear
                {
                    const float f = (float) juce::jlimit (0.0, 1.0, held / kClearHold);
                    juce::Path a; a.addCentredArc (c.r.getCentreX(), c.r.getCentreY(), c.r.getWidth() / 2 - 6, c.r.getWidth() / 2 - 6, 0, 0, f * juce::MathConstants<float>::twoPi, true);
                    g.setColour (kRed); g.strokePath (a, juce::PathStrokeType (6));
                }
                break;
            }

            case Id::Fader:
            {
                const float v = paramFor (c)->getValue(), y = 624.0f - 200.0f * v, cx = c.r.getCentreX();
                const float m = juce::jlimit (0.0f, 1.0f, std::sqrt (engine.status[t].level.load()));
                g.setColour (kGreen.withAlpha (0.75f)); g.fillRect (cx - 3, 630 - 206 * m, 6.0f, 206 * m);
                auto cap = centred (cx, y, c.r.getWidth() - 12, 28);
                g.setColour (juce::Colours::black.withAlpha (0.6f)); g.fillRoundedRectangle (cap.translated (0, 6), 4);
                g.setGradientFill ({ Colour (0xfff0e6d2), cap.getX(), cap.getY(), Colour (0xffb5a88f), cap.getX(), cap.getBottom(), false }); g.fillRoundedRectangle (cap, 4);
                g.setColour (kWell); g.fillRect (centred (cx, y, c.r.getWidth() - 12, 4));
                break;
            }

            case Id::Play:
            {
                auto& s = engine.status[t];
                const auto st = (State) s.state.load();
                const auto active = st == State::Recording || st == State::Armed ? kRed : st == State::Overdub ? kYellow : kGreen;
                bool lit = st != State::Empty && st != State::Stopped;
                if (s.pending) lit = st == State::Armed ? fastBlink : blink;
                auto col = active;
                if (undoMode) { lit = s.canUndo || s.canRedo; col = s.canRedo ? kRed : kGreen; }

                // loop indicator: 24 segments showing position, brightness follows level
                const auto cc = c.r.getCentre();
                const float size = c.r.getWidth() / 130.0f;       // drawn at full size, scaled down on slim strips
                juce::Graphics::ScopedSaveState keep (g);
                g.addTransform (juce::AffineTransform::scale (size, size, cc.x, cc.y));
                const float pos = s.pos;
                for (int i = 0; i < 24; ++i)
                {
                    const float a0 = -2.55f + 5.1f * (float) i / 24.0f, a1 = a0 + 5.1f / 24.0f - 0.03f;
                    const bool on = st != State::Empty && ((float) i / 24.0f) < pos;
                    juce::Path a; a.addCentredArc (cc.x, cc.y, 90, 90, 0, a0, a1, true);
                    if (on) { g.setColour (active.withAlpha (0.13f)); g.strokePath (a, juce::PathStrokeType (24)); }
                    const bool dim = st == State::Stopped || st == State::PlayWait;
                    g.setColour (on ? (dim ? kOff.brighter (0.4f) : active.withMultipliedBrightness (0.75f + 0.25f * juce::jmin (1.0f, s.level.load() * 3))) : Colour (0xff2a4550));
                    g.strokePath (a, juce::PathStrokeType (13));
                }
                round (g, { c.id, c.n, c.r.withSizeKeepingCentre (130, 130), c.button }, col, lit);
                g.setColour (lit ? col.brighter (0.5f) : kMuted);
                juce::Path p; p.addTriangle (cc.x - 41, cc.y - 13, cc.x - 41, cc.y + 13, cc.x - 11, cc.y); g.fillPath (p);
                g.drawLine (cc.x - 8, cc.y + 14, cc.x + 9, cc.y - 14, 4); g.fillEllipse (cc.x + 14, cc.y - 12, 25, 25);
                break;
            }
        }
    }
}
