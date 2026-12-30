// Offline tests for the looper engine. Developer tool only; not part of the plugin.
#include "../src/engine/LooperEngine.h"
#include <cstdio>
#include <functional>
#include <random>
using namespace looper;

static int failures = 0, checks = 0;
#define CHECK(x) do { ++checks; if (! (x)) { ++failures; std::printf ("  FAIL line %d: %s\n", __LINE__, #x); } } while (0)
#define NEAR(a, b, tol) do { ++checks; double A = (a), B = (b); if (! (std::abs (A - B) <= (tol))) { ++failures; std::printf ("  FAIL line %d: %s = %g, expected %g\n", __LINE__, #a, A, B); } } while (0)

struct Rig
{
    Settings s; LooperEngine e { s }; HostInfo h; long long t = 0;
    std::function<float (long long)> src = [] (long long) { return 0.0f; };
    std::vector<float> out;                       // every left output sample, indexed by time
    bool hostRuns = false; double hostStart = 0;
    Rig() { s.set (G_THRU, 0); s.set (G_SYNCSRC, 0); s.set (G_RHYLEVEL, 0); e.prepare (48000, 512); }
    void run (long long n, int block = 128)
    {
        std::vector<float> a ((size_t) block), l ((size_t) block), r ((size_t) block);
        while (n > 0)
        {
            int m = (int) std::min<long long> (n, block);
            for (int i = 0; i < m; ++i) a[(size_t) i] = src (t + i);
            h.playing = hostRuns; h.ppq = (t - hostStart) / 48000.0 * h.bpm / 60.0;
            h.barStart = std::floor (h.ppq / 4.0) * 4.0;
            e.process (a.data(), a.data(), l.data(), r.data(), m, h);
            out.insert (out.end(), l.begin(), l.begin() + m);
            t += m; n -= m;
        }
        e.refill();
    }
    void play (int k) { e.post (Cmd::Play, k); }
    void stop (int k) { e.post (Cmd::Stop, k); }
    State st (int k) { return (State) e.status[k].state.load(); }
    float peak (long long a, long long b) { float p = 0; for (auto i = a; i < b; ++i) p = std::max (p, std::abs (out[(size_t) i])); return p; }
    long long first (long long from, float thr = 0.1f) { for (auto i = from; i < (long long) out.size(); ++i) if (std::abs (out[(size_t) i]) > thr) return i; return -1; }
};
static float dc (long long) { return 0.25f; }

int main()
{
    std::puts ("free loop: length, content, tempo");
    {
        Rig r; r.src = [] (long long t) { return t == 5000 ? 1.0f : 0.0f; };
        r.play (0); r.run (96000); CHECK (r.st (0) == State::Recording);
        r.play (0); r.run (96000 * 3); CHECK (r.st (0) == State::Playing);
        CHECK (r.first (96000) == 96000 + 5000);
        CHECK (r.first (96000 + 5001) == 96000 * 2 + 5000);
        NEAR (r.e.bpmNow.load(), 120, 0.01);
    }
    std::puts ("overdub, undo, redo, all levels");
    {
        Rig r; r.src = dc;
        r.play (0); r.run (48000); r.play (0); r.src = [] (long long) { return 0.0f; }; r.run (48000);
        NEAR (r.out[r.out.size() - 1000], 0.25, 1e-4);     // not the very last sample: that is the loop seam
        r.src = dc; r.play (0); r.run (24000); CHECK (r.st (0) == State::Overdub);
        r.play (0); r.src = [] (long long) { return 0.0f; }; r.run (48000);
        r.run (12000); NEAR (r.out.back(), 0.25, 1e-3);          // untouched second half
        r.run (24000); NEAR (r.out.back(), 0.5, 1e-3);           // overdubbed first half
        CHECK (r.e.status[0].canUndo.load());
        r.e.post (Cmd::Undo, 0); r.run (48000); NEAR (r.peak (r.t - 47000, r.t), 0.25, 1e-3); CHECK (r.e.status[0].canRedo.load());
        r.e.post (Cmd::Undo, 0); r.run (48000); NEAR (r.peak (r.t - 47000, r.t), 0.5, 1e-3);
        r.e.post (Cmd::Undo, 0); r.play (0); r.run (100); CHECK (r.st (0) == State::Overdub);
    }
    std::puts ("undo and redo of the first recording; clear");
    {
        Rig r; r.src = dc; r.play (1); r.run (48000); r.play (1); r.src = [] (long long) { return 0.0f; }; r.run (10000);
        r.e.post (Cmd::Undo, 1); r.run (1000); CHECK (r.st (1) == State::Empty); NEAR (r.out.back(), 0, 1e-6); CHECK (! r.e.status[1].content.load());
        r.e.post (Cmd::Undo, 1); r.run (48000); CHECK (r.st (1) == State::Playing); NEAR (r.out[r.out.size() - 1000], 0.25, 1e-3);
        r.stop (1); r.run (2000); CHECK (r.st (1) == State::Stopped); NEAR (r.out.back(), 0, 1e-6);
        r.play (1); r.run (2000); NEAR (r.out.back(), 0.25, 1e-3);
        r.e.post (Cmd::Clear, 1); r.run (200); CHECK (r.st (1) == State::Empty); CHECK (! r.e.status[1].canUndo.load());
    }
    std::puts ("second track rounds to whole measures, early and late presses stay in time");
    for (int slop : { -3000, 3000 })
    {
        Rig r; r.play (0); r.run (96000); r.play (0); r.run (96000);         // silent 1-measure loop at 120
        const long long t0 = r.t; r.src = [t0] (long long t) { return t == t0 + 1000 ? 1.0f : 0.0f; };
        r.play (1); r.run (192000 + slop); r.play (1); r.run (400000);
        CHECK (r.st (1) == State::Playing); CHECK (r.e.status[1].measures.load() == 2);
        if (slop < 0) CHECK (r.first (t0 + 100000) == t0 + 192000 + 1000);   // a late press is still recording at this point
        CHECK (r.first (t0 + 193001) == t0 + 384000 + 1000);
    }
    std::puts ("press slightly off the bar: ALL START keeps tracks aligned");
    {
        Rig r; r.src = [] (long long t) { return t == 20 ? 0.5f : 0.0f; };
        r.play (0); r.run (96000); r.play (0); r.run (96000 + 4000);          // 4000 samples late
        r.src = [] (long long t) { return t == 96000 * 3 + 20 ? 0.3f : 0.0f; };    // hit exactly on the next bar
        r.play (1); r.run (96000); r.play (1); r.run (96000 * 2);
        r.src = [] (long long) { return 0.0f; };
        r.e.post (Cmd::AllStartStop); r.run (5000); CHECK (r.st (0) == State::Stopped && r.st (1) == State::Stopped);
        const long long t0 = r.t; r.e.post (Cmd::AllStartStop); r.run (96000 * 2);
        NEAR (r.out[(size_t) (t0 + 96020)], 0.8, 0.001);                       // both hits on the same sample
    }
    std::puts ("quantize, fixed measures, auto length, stop while armed");
    {
        Rig r; r.s.set (G_QUANTIZE, 1); r.e.post (Cmd::Rhythm); r.run (10000);
        r.play (0); r.run (1000); CHECK (r.st (0) == State::Armed); r.stop (0); r.run (100); CHECK (r.st (0) == State::Empty);
        r.s.set (trackId (0, T_MEASURE), 3);                                  // 2 measures
        r.src = [] (long long t) { return t == 96020 ? 1.0f : 0.0f; };
        r.play (0); r.run (96000 - r.t + 500); CHECK (r.st (0) == State::Recording);
        r.run (192000); CHECK (r.st (0) == State::Playing); CHECK (r.e.status[0].measures.load() == 2);
        CHECK (r.first (200000) == 96020 + 192000);
        r.run (200000); CHECK (r.first (290000) == 96020 + 384000);
    }
    std::puts ("DAW sync: record on host grid, follow transport");
    {
        Rig r; r.s.set (G_SYNCSRC, 1); r.s.set (G_QUANTIZE, 1); r.h.bpm = 133.7;
        const double bar = 48000 * 60 / 133.7 * 4;
        r.hostStart = 7777; r.run (7777, 7777); r.hostRuns = true; r.run (30000, 441);
        const double b1 = 7777 + bar; r.src = [b1] (long long t) { return t == (long long) std::ceil (b1) + 30 ? 1.0f : 0.0f; };
        r.play (0); r.run ((long long) (bar * 1.5), 441); r.play (0); r.run ((long long) (bar * 400), 441);
        CHECK (r.e.status[0].measures.load() == 1);
        long long last = -1; for (long long i = (long long) r.out.size() - 1; i > 0; --i) if (r.out[(size_t) i] > 0.2f) { last = i; break; }
        double err = std::fmod ((double) last - b1 - 30, bar); if (err > bar / 2) err -= bar;
        std::printf ("  drift after 400 bars: %.1f samples\n", err); NEAR (err, 0, 4);
        r.hostRuns = false; r.run (4000); CHECK (r.st (0) == State::Stopped);
        r.hostStart = (double) r.t; const long long t0 = r.t; r.src = [] (long long) { return 0.0f; };
        r.hostRuns = true; r.run (48000, 441); CHECK (r.st (0) == State::Playing); NEAR ((double) (r.first (t0) - t0), 30, 3);
        r.h.bpm = 90; r.run (1000); CHECK (r.e.tempoMismatch.load());
    }
    std::puts ("latency compensation shifts recordings earlier and keeps the tail");
    {
        Rig r; r.s.set (G_LATENCY, 50);                                        // 2400 samples
        r.src = [] (long long t) { return t == 2400 + 5000 || t == 96000 + 1000 ? 1.0f : 0.0f; };
        r.play (0); r.run (96000); r.play (0); r.run (96000 * 2);
        CHECK (r.first (96000) == 96000 + 5000); CHECK (r.first (96000 + 5001) == 96000 * 2 - 2400 + 1000);
        r.src = [] (long long t) { return t == 96000 * 3 + 10000 ? 1.0f : 0.0f; };
        r.play (0); r.run (96000); r.play (0); r.run (96000);
        CHECK (r.first (96000 * 4 + 5001) == 96000 * 4 + 10000 - 2400);
    }
    std::puts ("stop modes, one-shot, reverse, replace, rec>dub, single, auto rec");
    {
        Rig r; r.src = dc; r.play (0); r.run (48000); r.play (0); r.run (1000);
        r.s.set (trackId (0, T_STOP), 2); r.stop (0); r.run (1000); CHECK (r.st (0) == State::Playing); CHECK (r.e.status[0].pending.load());
        r.run (48000); CHECK (r.st (0) == State::Stopped);
        r.s.set (trackId (0, T_ONESHOT), 1); r.play (0); r.run (47000); CHECK (r.st (0) == State::Playing); r.run (2000); CHECK (r.st (0) == State::Stopped);
        r.s.set (trackId (0, T_ONESHOT), 0); r.s.set (trackId (0, T_STOP), 1); r.s.set (G_FADEOUT, 0); r.play (0); r.run (5000);
        r.stop (0); r.run (100); CHECK (r.st (0) == State::Playing); r.run (48000); CHECK (r.st (0) == State::Stopped);
    }
    {
        Rig r; r.src = [] (long long t) { return t == 1000 ? 1.0f : 0.0f; }; r.play (0); r.run (48000); r.play (0); r.s.set (trackId (0, T_REVERSE), 1); r.run (96000);
        CHECK (r.first (48000) == 48000 + 47999 - 1000); r.play (0); r.run (100); CHECK (r.st (0) == State::Playing);
    }
    {
        Rig r; r.src = dc; r.play (0); r.run (48000); r.play (0); r.run (1000); r.s.set (trackId (0, T_DUB), 1);
        r.src = [] (long long) { return 0.1f; }; r.play (0); r.run (60000); r.play (0); r.run (50000); NEAR (r.out.back(), 0.1, 1e-3);
    }
    {
        Rig r; r.src = dc; r.s.set (G_RECACTION, 1); r.play (0); r.run (48000); r.play (0); r.run (500); CHECK (r.st (0) == State::Overdub);
        r.src = [] (long long) { return 0.0f; }; r.play (0); r.run (96000);
        r.e.post (Cmd::Undo, 0); r.run (48000); NEAR (r.peak (r.t - 47000, r.t), 0.25, 1e-3);
    }
    {
        Rig r; r.src = dc; for (int k = 0; k < 2; ++k) r.s.set (trackId (k, T_PLAYMODE), 1);
        r.play (0); r.run (48000); r.play (0); r.run (1000); r.play (1); r.run (1000); CHECK (r.st (0) == State::Stopped && r.st (1) == State::Recording);
    }
    {
        Rig r; r.s.set (G_AUTOREC, 1); r.play (0); r.run (20000); CHECK (r.st (0) == State::Armed); r.src = dc; r.run (1000); CHECK (r.st (0) == State::Recording);
    }
    std::puts ("no clicks: sine loop seam, start, stop, dub edges, undo");
    {
        Rig r; r.src = [] (long long t) { return 0.5f * (float) std::sin (t * 0.0277); };
        r.play (0); r.run (50123); r.play (0); r.run (150000); r.stop (0); r.run (9000); r.play (0); r.run (60000);
        r.play (0); r.run (20000); r.play (0); r.run (100000);
        float step = 0; for (size_t i = 1; i < r.out.size(); ++i) step = std::max (step, std::abs (r.out[i] - r.out[i - 1]));
        std::printf ("  largest sample step %.4f\n", step); CHECK (step < 0.035f);
    }
    std::puts ("a hit exactly on the loop start keeps its attack, first repeat and every later one");
    {
        Rig r; r.src = [] (long long t) { return t < 400 ? 0.5f : 0.0f; };
        r.play (0); r.run (48000); r.play (0); r.run (100000);
        for (long long b : { 48000, 96000 }) { NEAR (r.out[(size_t) b + 25], 0.5, 1e-3); NEAR (r.out[(size_t) b + 390], 0.5, 1e-3); }
        NEAR (r.out[96000], 0.5, 1e-3);
    }
    std::puts ("save/load round trip and sample-rate change");
    {
        Rig r; r.src = [] (long long t) { return t == 9000 ? 1.0f : 0.0f; }; r.play (2); r.run (96000); r.play (2); r.run (1000);
        auto s = r.e.snapshot (2); LooperEngine::Loaded d; for (int i = 0; i < s.len; ++i) { d.l.push_back (s.chunks[(size_t) (i / kChunk)]->s[0][i % kChunk]); d.r.push_back (0); }
        d.lenExact = s.lenExact; d.off = s.off; d.synced = s.synced; d.measures = s.measures; r.e.unpin();
        Rig q; q.e.setClock (r.e.clock().measureLen, false); q.e.load (0, d); q.run (100); CHECK (q.st (0) == State::Stopped);
        auto t0 = q.t; q.play (0); q.run (96000); CHECK (q.first (t0) == t0 + 9000);
        q.e.prepare (96000, 512); q.play (0); t0 = q.t; q.run (192000); NEAR ((double) (q.first (t0) - t0), 18000, 2);
    }
    std::puts ("tracks 6-9 only respond once added");
    {
        Rig r; r.src = dc; r.play (5); r.run (1000); CHECK (r.st (5) == State::Empty);
        r.s.set (G_TRACKS, 6); r.play (5); r.play (6); r.run (1000); CHECK (r.st (5) == State::Recording); CHECK (r.st (6) == State::Empty);
    }
    std::puts ("fuzz: random buttons, settings and block sizes");
    {
        std::mt19937 g (7); Rig r; r.s.set (G_THRU, 1); r.s.set (G_RHYLEVEL, 50);
        r.src = [] (long long t) { return 0.2f * (float) std::sin (t * 0.05); };
        bool ok = true;
        for (int i = 0; i < 30000 && ok; ++i)
        {
            r.out.clear();
            int c = (int) (g() % 14);
            if (c < 7) r.e.post ((Cmd) (c == 6 ? 0 : c), (int) (g() % kTracks));
            if (c == 7) { int id = (int) (g() % kSettings); auto& ds = descs()[(size_t) id]; r.s.set (id, ds.min + (ds.max - ds.min) * (float) (g() % 1001) / 1000.0f); }
            if (c == 8) { r.hostRuns = ! r.hostRuns; r.hostStart = (double) r.t; }
            if (c == 9 && g() % 20 == 0) r.h.bpm = 60 + g() % 140;
            r.run (g() % 6000, 1 + (int) (g() % 700));
            if (i % 50 == 0) { r.e.snapshot ((int) (g() % kTracks)); r.e.unpin(); }
            for (float x : r.out) if (! std::isfinite (x) || std::abs (x) > 1e5f) { ok = false; std::printf ("  bad sample %g at step %d\n", x, i); break; }
        }
        CHECK (ok);
    }
    std::puts ("speed: 9 overdubbing tracks, all 8 FX on");
    {
        Rig r; r.s.set (G_TRACKS, kTracks); r.src = dc; for (int i = 0; i < kTracks; ++i) r.play (i); r.run (96000); for (int i = 0; i < kTracks; ++i) r.play (i); r.run (100000); for (int i = 0; i < kTracks; ++i) r.play (i);
        r.run (128); CHECK (r.st (kTracks - 1) == State::Overdub);
        for (int s = 0; s < 2; ++s) for (int i = 0; i < 4; ++i) r.s.set (fxId (s, 0, i, F_ON), 1);
        auto a = std::chrono::steady_clock::now(); r.run (480000);
        double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - a).count();
        std::printf ("  10 s of audio in %.0f ms (%.1f%% of one core)\n", ms, ms / 100.0); CHECK (ms < 2500);
    }
    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
