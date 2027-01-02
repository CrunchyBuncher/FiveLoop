#pragma once
#include <juce_data_structures/juce_data_structures.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "engine/Settings.h"

// The computer-keyboard shortcuts. They belong to the user, not the project: one file, shared by every FiveLoop.
class Hotkeys
{
public:
    enum Action { Play = 0, Stop = looper::kTracks, All = 2 * looper::kTracks, Undo, Rhythm, Count };      // Play and Stop: one per track
    static inline juce::File file = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("FiveLoop/FiveLoop.settings");

    Hotkeys()
    {
        const auto store = open();
        for (int a = 0; a < Count; ++a) codes[(size_t) a] = store->getIntValue (name (a), defaultKey (a));
    }

    int code (int action) const { return codes[(size_t) action]; }       // 0 = no key
    bool isDown (int action) const { return code (action) != 0 && juce::KeyPress::isKeyCurrentlyDown (code (action)); }
    juce::String text (int action) const { return code (action) == 0 ? juce::String() : juce::KeyPress (code (action)).getTextDescription().toUpperCase(); }

    static int codeOf (const juce::KeyPress& k)
    {
        const int c = k.getKeyCode();
        return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
    }
    int find (int keyCode) const         // the action on this key, or -1
    {
        for (int a = 0; a < Count; ++a) if (keyCode != 0 && code (a) == keyCode) return a;
        return -1;
    }

    // A key does one thing only: returns the action that lost it, or -1. A code of 0 removes the action's key.
    int assign (int action, int keyCode)
    {
        const int loser = find (keyCode);
        if (loser >= 0) codes[(size_t) loser] = 0;
        codes[(size_t) action] = keyCode;
        save();
        return loser == action ? -1 : loser;
    }
    void reset() { for (int a = 0; a < Count; ++a) codes[(size_t) a] = defaultKey (a); save(); }

private:
    static int defaultKey (int a) { return "123456789QWERTYUIO0ZX"[a]; }
    static juce::String name (int a)
    {
        if (a < Stop) return "key.play" + juce::String (a + 1);
        if (a < All) return "key.stop" + juce::String (a - Stop + 1);
        return a == All ? "key.all" : a == Undo ? "key.undo" : "key.rhythm";
    }
    static std::unique_ptr<juce::PropertiesFile> open() { return std::make_unique<juce::PropertiesFile> (file, juce::PropertiesFile::Options()); }
    void save() const
    {
        auto store = open();
        for (int a = 0; a < Count; ++a) store->setValue (name (a), code (a));
        store->saveIfNeeded();
    }

    std::array<int, Count> codes {};
};
