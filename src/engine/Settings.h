#pragma once
// Every value that the LCD menus can edit lives here as one flat table of atomics.
// The UI writes them, the audio thread reads them, and the processor saves them by key.
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

namespace looper
{
constexpr int kTracks = 9, kMinTracks = 5;      // the engine always has kTracks; G_TRACKS says how many are in use
constexpr int kBanks = 4, kSlots = 4;

enum TrackSetting { T_REVERSE, T_ONESHOT, T_PAN, T_PLAYLEVEL, T_START, T_STOP, T_DUB, T_PLAYMODE,
                    T_MEASURE, T_SYNC, T_SYNCMODE, T_FX, T_COUNT };

enum GlobalSetting { G_RECACTION = kTracks * T_COUNT, G_QUANTIZE, G_AUTOREC, G_SENS, G_FADEIN, G_FADEOUT,
                     G_THRU, G_INGAIN, G_SYNCSRC, G_FOLLOW, G_LATENCY, G_TEMPO,
                     G_RHYPATTERN, G_RHYLEVEL, G_BEAT,
                     G_INBANK, G_TRBANK, G_INTARGET, G_TRTARGET, G_INMODE, G_TRMODE, G_TRACKS, G_FXBASE };

enum FxField { F_ON, F_TYPE, F_P1, F_P2, F_P3, F_COUNT };
constexpr int kSettings = G_FXBASE + 2 * kBanks * kSlots * F_COUNT;

enum FxType { FX_LPF, FX_HPF, FX_PHASER, FX_FLANGER, FX_TRANSPOSE, FX_LOFI, FX_SLICER, FX_DELAY, FX_REVERB, FX_REPEAT, FX_TYPES };

inline int trackId (int track, int s) { return track * T_COUNT + s; }
inline int fxId (int section, int bank, int slot, int field) { return G_FXBASE + (((section * kBanks) + bank) * kSlots + slot) * F_COUNT + field; }

inline const char* const* fxParamNames (int type)
{
    static const char* const n[FX_TYPES][3] = {
        { "CUTOFF", "RESO", "MIX" }, { "CUTOFF", "RESO", "MIX" }, { "RATE", "DEPTH", "MIX" }, { "RATE", "DEPTH", "MIX" },
        { "PITCH", "GRAIN", "MIX" }, { "BITS", "S.RATE", "MIX" }, { "RATE", "DUTY", "DEPTH" }, { "TIME", "FEEDBK", "MIX" },
        { "TIME", "TONE", "MIX" }, { "LENGTH", "DECAY", "MIX" } };
    return n[type];
}

// Note lengths in beats, selected by a 0-100 knob.
constexpr float kNotes[] = { 4.0f, 2.0f, 1.0f, 0.75f, 0.5f, 1.0f / 3.0f, 0.25f, 0.125f };
inline const char* noteName (int i) { static const char* const n[] = { "1/1", "1/2", "1/4", "1/8D", "1/8", "1/8T", "1/16", "1/32" }; return n[i]; }
inline int noteIndex (float p) { int i = (int) (p * 0.0799f); return i < 0 ? 0 : i > 7 ? 7 : i; }

struct Desc { std::string key, label; float min, max, def, step; std::vector<std::string> choices; std::string unit; };

constexpr int kMeasureCounts[] = { 0, 0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32 };   // AUTO, FREE, then fixed lengths

inline const std::vector<Desc>& descs()
{
    static const std::vector<Desc> table = []
    {
        std::vector<Desc> d ((size_t) kSettings);
        auto choice = [&] (int id, std::string key, std::string label, std::vector<std::string> c, int def)
        { d[(size_t) id] = { key, label, 0.0f, (float) c.size() - 1.0f, (float) def, 1.0f, c, "" }; };
        auto num = [&] (int id, std::string key, std::string label, float lo, float hi, float def, float step, std::string unit)
        { d[(size_t) id] = { key, label, lo, hi, def, step, {}, unit }; };

        const std::vector<std::string> onOff { "OFF", "ON" };
        const std::vector<std::string> fades { "1/4", "1/2", "1 MEAS", "2 MEAS", "4 MEAS", "8 MEAS" };
        const std::vector<std::string> abcd { "A", "B", "C", "D" };

        for (int t = 0; t < kTracks; ++t)
        {
            auto k = "t" + std::to_string (t + 1) + ".";
            choice (trackId (t, T_REVERSE),   k + "reverse",  "REVERSE", onOff, 0);
            choice (trackId (t, T_ONESHOT),   k + "oneshot",  "1SHOT", onOff, 0);
            num    (trackId (t, T_PAN),       k + "pan",      "PAN", -50, 50, 0, 1, "");
            num    (trackId (t, T_PLAYLEVEL), k + "level",    "PLAY LEV", 0, 200, 100, 1, "");
            choice (trackId (t, T_START),     k + "start",    "START", { "IMMED", "FADE" }, 0);
            choice (trackId (t, T_STOP),      k + "stop",     "STOP", { "IMMED", "FADE", "LOOP" }, 0);
            choice (trackId (t, T_DUB),       k + "dub",      "DUB MODE", { "OVERDUB", "REPLACE1", "REPLACE2" }, 0);
            choice (trackId (t, T_PLAYMODE),  k + "mode",     "PLAYMODE", { "MULTI", "SINGLE" }, 0);
            choice (trackId (t, T_MEASURE),   k + "measure",  "MEASURE", { "AUTO", "FREE", "1", "2", "3", "4", "6", "8", "12", "16", "24", "32" }, 1);
            choice (trackId (t, T_SYNC),      k + "sync",     "LOOPSYNC", onOff, 1);
            choice (trackId (t, T_SYNCMODE),  k + "syncmode", "SYNCMODE", { "IMMED", "MEASURE" }, 0);
            choice (trackId (t, T_FX),        k + "fx",       "FX", onOff, 1);
        }

        choice (G_RECACTION, "recaction", "REC ACT", { "REC>PLAY", "REC>DUB" }, 0);
        choice (G_QUANTIZE,  "quantize",  "QUANTIZE", { "OFF", "MEASURE" }, 0);
        choice (G_AUTOREC,   "autorec",   "AUTO REC", onOff, 0);
        num    (G_SENS,      "sens",      "SENS", 1, 100, 50, 1, "");
        choice (G_FADEIN,    "fadein",    "FADE IN", fades, 2);
        choice (G_FADEOUT,   "fadeout",   "FADE OUT", fades, 2);
        choice (G_THRU,      "thru",      "IN THRU", onOff, 1);
        num    (G_INGAIN,    "ingain",    "INPUT", 0, 200, 100, 1, "");
        choice (G_SYNCSRC,   "syncsrc",   "CLOCK", { "INTERNAL", "DAW" }, 1);
        choice (G_FOLLOW,    "follow",    "DAW PLAY", { "IGNORE", "FOLLOW" }, 1);
        num    (G_LATENCY,   "latency",   "REC COMP", 0, 300, 0, 1, "ms");
        num    (G_TEMPO,     "tempo",     "TEMPO", 40, 300, 120, 0.1f, "");
        choice (G_RHYPATTERN, "rhythm",   "PATTERN", { "CLICK", "ROCK", "4 FLOOR", "HIP HOP", "DnB" }, 1);
        num    (G_RHYLEVEL,  "rhylevel",  "RHYTHM", 0, 100, 60, 1, "");
        choice (G_BEAT,      "beat",      "BEAT", { "2/4", "3/4", "4/4", "5/4", "6/4", "7/4" }, 2);
        choice (G_INBANK,    "inbank",    "BANK", abcd, 0);
        choice (G_TRBANK,    "trbank",    "BANK", abcd, 0);
        choice (G_INTARGET,  "intarget",  "TARGET", abcd, 0);
        choice (G_TRTARGET,  "trtarget",  "TARGET", abcd, 0);
        choice (G_INMODE,    "inmode",    "MODE", { "SINGLE", "MULTI" }, 1);
        choice (G_TRMODE,    "trmode",    "MODE", { "SINGLE", "MULTI" }, 1);
        num    (G_TRACKS,    "tracks",    "TRACKS", kMinTracks, kTracks, kMinTracks, 1, "");

        const std::vector<std::string> types { "LPF", "HPF", "PHASER", "FLANGER", "TRANSPOSE", "LO-FI", "SLICER", "DELAY", "REVERB", "REPEAT" };
        const int defs[2][4] = { { FX_REVERB, FX_DELAY, FX_TRANSPOSE, FX_LPF }, { FX_LPF, FX_HPF, FX_SLICER, FX_REPEAT } };
        const float p[FX_TYPES][3] = { { 45, 40, 100 }, { 45, 30, 100 }, { 35, 70, 50 }, { 25, 60, 50 }, { 0, 50, 100 },
                                       { 35, 40, 100 }, { 80, 50, 100 }, { 55, 45, 40 }, { 60, 60, 35 }, { 55, 0, 100 } };
        for (int s = 0; s < 2; ++s) for (int b = 0; b < kBanks; ++b) for (int i = 0; i < kSlots; ++i)
        {
            auto k = std::string (s ? "tr" : "in") + abcd[(size_t) b] + abcd[(size_t) i] + ".";
            int ty = (defs[s][i] + b * 3) % FX_TYPES;
            choice (fxId (s, b, i, F_ON), k + "on", "SW", onOff, 0);
            choice (fxId (s, b, i, F_TYPE), k + "type", "FX TYPE", types, ty);
            for (int f = 0; f < 3; ++f)
                num (fxId (s, b, i, F_P1 + f), k + "p" + std::to_string (f + 1), "P", 0, 100, p[ty][f], 1, "");
        }
        return d;
    }();
    return table;
}

class Settings
{
public:
    Settings() { for (int i = 0; i < kSettings; ++i) v[i].store (descs()[(size_t) i].def); }
    float get (int id) const { return v[id].load (std::memory_order_relaxed); }
    int   geti (int id) const { return (int) std::lround (get (id)); }
    bool  on (int id) const { return get (id) > 0.5f; }
    void  set (int id, float x)
    {
        auto& d = descs()[(size_t) id];
        if (! std::isfinite (x)) return;
        v[id].store (x < d.min ? d.min : x > d.max ? d.max : x, std::memory_order_relaxed);
    }
    void toggle (int id) { set (id, on (id) ? 0.0f : 1.0f); }
private:
    std::atomic<float> v[kSettings];
};
}
