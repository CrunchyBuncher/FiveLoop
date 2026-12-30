#pragma once
// Five to nine track looper modelled on the RC-505 mkII's documented behaviour. No JUCE in here, so it can be unit tested.
//
// Audio lives in fixed-size chunks. Each track has two layers (what you hear, and the undo/redo layer) that share
// chunks; overdubbing copies a chunk only when it first writes to it. Undo is therefore just a pointer swap.
//
// Threads: process() runs on the audio thread. Buttons go through a lock-free queue (post()). `lock` is only held
// by other threads for very short pointer copies (saving/loading a project).
#include "Settings.h"
#include "Fx.h"
#include "Rhythm.h"
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

namespace looper
{
constexpr int kChunk = 4096;

struct Chunk { float s[2][kChunk]; Chunk* next = nullptr; Chunk* allNext = nullptr; };

enum class State { Empty, Armed, Recording, Playing, Overdub, Stopped, PlayWait };
enum class Cmd { Play, Stop, Clear, Undo, AllStartStop, Rhythm, StopAll };

struct HostInfo { bool playing = false; double bpm = 120, ppq = 0, barStart = 0; int num = 4, den = 4; };

struct Status      // audio thread -> UI
{
    std::atomic<int> state { 0 };
    std::atomic<bool> pending { false }, canUndo { false }, canRedo { false }, content { false };
    std::atomic<float> pos { 0 }, level { 0 }, seconds { 0 };
    std::atomic<int> measures { 0 };
};

struct Controls    // continuous controls, written by the processor before process()
{
    float fader[kTracks] { 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float output = 1;
};

struct TrackSnapshot { std::vector<Chunk*> chunks; double lenExact = 0; int len = 0, off = 0, measures = 0; bool synced = false; };

class LooperEngine
{
public:
    explicit LooperEngine (Settings& s) : set (s) { for (int i = 0; i < 64; ++i) freeChunk (allocate()); }
    ~LooperEngine() { for (auto* c = all.load(); c;) { auto* n = c->allNext; delete c; c = n; } }

    //============================================================ other threads
    void prepare (double newRate, int)
    {
        Guard g (lock);
        if (newRate == sr && prepared) return;
        double ratio = prepared ? newRate / sr : 1.0;
        sr = newRate;
        maxChunks = (int) std::min (kMaxChunks * 1.0, std::ceil (sr * 600.0 / kChunk));
        for (auto& f : inFx) f.prepare (sr);
        for (auto& f : trFx) f.prepare (sr);
        rhythm.prepare (sr);
        fadeLen = std::max (8, (int) (sr * 0.005));
        for (int c = 0; c < 2; ++c)
        {
            for (auto& ring : preRing) ring[c].assign ((size_t) fadeLen, 0.0f);
            for (auto& t : tracks) t.pre[c].assign ((size_t) fadeLen, 0.0f);
        }
        if (ratio != 1.0) for (auto& t : tracks) resample (t, ratio);
        measureLen *= ratio; phase *= ratio;
        prepared = true;
    }

    bool post (Cmd c, int track = 0)
    {
        std::lock_guard<std::mutex> g (postMutex);        // UI-side only; the audio thread never takes this
        int w = qw.load(), n = (w + 1) % kQueue;
        if (n == qr.load()) return false;
        queue[w] = { c, track };
        qw.store (n);
        return true;
    }

    // Keeps a reserve of chunks ready so recording does not allocate. Call from a timer.
    void refill()
    {
        for (int budget = 128; budget > 0; --budget)
        {
            int w = sw.load(), n = (w + 1) % kSupply;
            if (n == srd.load()) return;
            supply[w] = allocate();
            sw.store (n);
        }
    }

    // Copies chunk pointers and stops chunks being recycled until unpin().
    TrackSnapshot snapshot (int t)
    {
        Guard g (lock);
        ++pins;
        auto& k = tracks[t];
        TrackSnapshot s;
        if (k.cur.present && k.len > 0 && k.state != State::Recording)
        {
            s.chunks.assign (k.cur.c.begin(), k.cur.c.begin() + (k.len + kChunk - 1) / kChunk);
            s.lenExact = k.lenExact; s.len = k.len; s.off = k.off; s.measures = k.measures; s.synced = k.synced;
        }
        return s;
    }
    void unpin()
    {
        Guard g (lock);
        if (--pins > 0) return;
        while (deferred) { auto* n = deferred->next; deferred->next = freeList; freeList = deferred; deferred = n; }
    }

    struct Loaded { std::vector<float> l, r; double lenExact = 0; int off = 0, measures = 0; bool synced = false; };
    void load (int t, const Loaded& d)
    {
        int n = std::min ((int) d.l.size(), kMaxChunks * kChunk);
        std::vector<Chunk*> v;
        for (int i = 0; i < n; i += kChunk)
        {
            auto* c = allocate();
            int m = std::min (kChunk, n - i);
            std::copy_n (d.l.data() + i, m, c->s[0]);
            std::copy_n (d.r.data() + i, m, c->s[1]);
            v.push_back (c);
        }
        Guard g (lock);
        auto& k = tracks[t];
        clear (k);
        if (n <= 0) return;
        std::copy (v.begin(), v.end(), k.cur.c.begin());
        k.cur.present = true; k.len = n;
        k.lenExact = d.lenExact >= n && d.lenExact < n + 1 ? d.lenExact : n;
        k.off = d.off; k.synced = d.synced; k.measures = d.measures;
        k.state = State::Stopped;
        ++k.rev;
    }

    struct Clock { double measureLen, sampleRate; bool host; };
    Clock clock() { Guard g (lock); return { measureLen, sr, sourceHost }; }
    void  setClock (double len, bool host) { Guard g (lock); if (len > 16) measureLen = len; sourceHost = host; }

    unsigned revision (int t) const { return tracks[t].rev.load(); }

    //============================================================ published state
    Status status[kTracks];
    std::atomic<bool> rhythmOn { false }, hostClock { false }, tempoLocked { false }, tempoMismatch { false }, anyActive { false };
    std::atomic<float> bpmNow { 120 }, beatNow { 0 }, inLevel { 0 }, outLevel { 0 };
    Controls controls;

    //============================================================ audio thread
    void command (Cmd c, int t)
    {
        t = std::clamp (t, 0, kTracks - 1);
        if (t >= set.geti (G_TRACKS) && (c == Cmd::Play || c == Cmd::Undo)) return;     // MIDI or automation for a hidden track
        switch (c)
        {
            case Cmd::Play:  pressPlay (tracks[t], t); break;
            case Cmd::Stop:  pressStop (tracks[t], t); break;
            case Cmd::Clear: clear (tracks[t]); break;
            case Cmd::Undo:  undo (tracks[t], t); break;
            case Cmd::Rhythm:
                rhythmRunning = ! rhythmRunning;
                if (rhythmRunning && ! hostGrid && ! anySyncedContent()) { phase = 0; measure = 0; seen = -1; }
                break;
            case Cmd::AllStartStop: if (active()) stopAll(); else startAll(); break;
            case Cmd::StopAll: stopAll(); break;
        }
    }

    // Queue a button press from the audio thread itself (host automation, MIDI). Runs at the start of process().
    void postFromAudioThread (Cmd c, int track) { if (rtCount < (int) rt.size()) rt[(size_t) rtCount++] = { c, track }; }

    void process (const float* inL, const float* inR, float* outL, float* outR, int n, const HostInfo& host)
    {
        Guard g (lock);
        updateClock (host, n);
        for (int r = qr.load(); r != qw.load();)
        {
            auto q = queue[r];
            r = (r + 1) % kQueue; qr.store (r);
            command (q.cmd, q.track);
        }
        for (int i = 0; i < rtCount; ++i) command (rt[(size_t) i].cmd, rt[(size_t) i].track);
        rtCount = 0;
        cacheSettings();

        float peakIn = 0, peakOut = 0, peakTr[kTracks] {};
        for (int i = 0; i < n; ++i)
        {
            if (measure != seen || phase < 1.0) { seen = measure; onMeasure(); }

            const double beatPos = ((double) measure + phase / measureLen) * beatsPerMeasure;
            if ((fxTick++ & 15) == 0) updateFx();

            const float dry[2] = { inL[i] * inGain, inR[i] * inGain };
            float wet[2] = { dry[0], dry[1] };
            for (auto& f : inFx) f.process (wet[0], wet[1], beatPos);
            peakIn = std::max (peakIn, std::max (std::abs (dry[0]), std::abs (dry[1])));

            float plain[2] {}, bus[2] {};
            for (int t = 0; t < kTracks; ++t)
            {
                auto& k = tracks[t];
                float o[2] {};
                tick (k, t, k.fx ? wet : dry, o);
                k.gainL += (k.targetL - k.gainL) * smooth; k.gainR += (k.targetR - k.gainR) * smooth;
                o[0] *= k.gainL; o[1] *= k.gainR;
                peakTr[t] = std::max (peakTr[t], std::max (std::abs (o[0]), std::abs (o[1])));
                auto* b = k.fx ? bus : plain;
                b[0] += o[0]; b[1] += o[1];
            }
            for (int c = 0; c < 2; ++c)
            { preRing[0][c][(size_t) (now % fadeLen)] = dry[c]; preRing[1][c][(size_t) (now % fadeLen)] = wet[c]; }
            for (auto& f : trFx) f.process (bus[0], bus[1], beatPos);

            const float d = rhythm.process (rhythmRunning, phase / measureLen, beatsPerMeasure, rhythmPattern) * rhythmGain;
            outGain += (controls.output - outGain) * smooth;
            thruGain += (thruTarget - thruGain) * smooth;
            outL[i] = (wet[0] * thruGain + plain[0] + bus[0] + d) * outGain;
            outR[i] = (wet[1] * thruGain + plain[1] + bus[1] + d) * outGain;
            peakOut = std::max (peakOut, std::max (std::abs (outL[i]), std::abs (outR[i])));

            ++now;
            phase += 1.0;
            if (phase >= measureLen) { phase -= measureLen; ++measure; }
        }
        publish (peakIn, peakOut, peakTr);
    }

private:
    static constexpr int kMaxChunks = 28200, kQueue = 256, kSupply = 512;   // 10 minutes at 192 kHz

    struct SpinLock
    {
        std::atomic_flag f = ATOMIC_FLAG_INIT;
        void lock() { for (int i = 0; f.test_and_set (std::memory_order_acquire); ++i) if (i > 200) std::this_thread::yield(); }
        void unlock() { f.clear (std::memory_order_release); }
    };
    using Guard = std::lock_guard<SpinLock>;

    struct Layer { std::vector<Chunk*> c = std::vector<Chunk*> ((size_t) kMaxChunks, nullptr); bool present = false; };

    struct Track
    {
        Layer cur, alt;                      // alt is the undo (or, after an undo, the redo) layer
        bool altValid = false, undone = false;
        State state = State::Empty;
        int len = 0, off = 0, lpos = 0, measures = 0;
        double lenExact = 0, frac = 0;
        bool synced = false, wantSync = false;
        double grid = 0;                     // measure length this loop was recorded against
        long long origin = 0;                // measure at which this loop's start lines up

        // recording
        long long count = 0;                 // samples since record was pressed
        double target = 0;                   // finish at this length, 0 = open ended
        bool finishing = false;              // button already pressed, waiting for the measure to complete
        State after = State::Playing;
        long long post = 0; bool tail = false;   // late (latency compensated) samples still to be written
        int latency = 0;
        std::vector<float> pre[2];           // input just before recording began, for the loop seam

        // overdubbing
        long long dubFrom = -1, dubTo = -1;
        float dub = 0;

        // playback
        float env = 0, envTarget = 0, envStep = 1;
        bool stopAtEnd = false, stopping = false;

        // settings cached per block
        bool reverse = false, oneshot = false, fx = true;
        int dubMode = 0;
        float gainL = 0, gainR = 0, targetL = 0, targetR = 0;
        std::atomic<unsigned> rev { 0 };
    };

    //------------------------------------------------------------ chunks
    Chunk* allocate()
    {
        auto* c = new Chunk();
        c->allNext = all.load();
        while (! all.compare_exchange_weak (c->allNext, c)) {}
        return c;
    }
    Chunk* takeRaw()
    {
        if (freeList) { auto* c = freeList; freeList = c->next; return c; }
        int r = srd.load();
        if (r != sw.load()) { auto* c = supply[r]; srd.store ((r + 1) % kSupply); return c; }
        return allocate();                   // reserve exhausted: better a possible glitch than lost audio
    }
    Chunk* take() { auto* c = takeRaw(); std::fill_n (&c->s[0][0], 2 * kChunk, 0.0f); return c; }
    void freeChunk (Chunk* c)
    {
        if (! c) return;
        auto*& list = pins > 0 ? deferred : freeList;
        c->next = list; list = c;
    }
    void dropAlt (Track& k)
    {
        for (int i = 0; i < kMaxChunks; ++i)
        {
            if (! k.alt.c[i] && ! k.cur.c[i]) break;
            if (k.alt.c[i] != k.cur.c[i]) freeChunk (k.alt.c[i]);
            k.alt.c[i] = nullptr;
        }
        k.alt.present = false; k.altValid = k.undone = false;
    }
    void dropCur (Track& k)                  // call dropAlt first
    {
        for (int i = 0; i < kMaxChunks && k.cur.c[i]; ++i) { freeChunk (k.cur.c[i]); k.cur.c[i] = nullptr; }
        k.cur.present = false;
    }

    //------------------------------------------------------------ helpers
    bool active() const
    {
        for (auto& k : tracks) if (k.state != State::Empty && k.state != State::Stopped) return true;
        return false;
    }
    bool anyContent (const Track* except = nullptr) const
    {
        for (auto& k : tracks) if (&k != except && (k.cur.present || k.state == State::Recording)) return true;
        return false;
    }
    bool anySyncedContent (const Track* except = nullptr) const
    {
        for (auto& k : tracks) if (&k != except && k.synced && (k.cur.present || k.state == State::Recording)) return true;
        return false;
    }
    bool gridActive (const Track* except = nullptr) const { return hostGrid || rhythmRunning || anySyncedContent (except); }
    bool othersRunning (const Track* except) const
    {
        for (auto& k : tracks)
            if (&k != except && k.synced && (k.state == State::Playing || k.state == State::Overdub || k.state == State::Recording)) return true;
        return false;
    }
    int opt (int t, int s) const { return set.geti (trackId (t, s)); }
    static int wrap (long long p, int len) { auto r = p % len; return (int) (r < 0 ? r + len : r); }
    double fadeSamples (int id) const { static const double m[] = { 0.25, 0.5, 1, 2, 4, 8 }; return m[std::clamp (set.geti (id), 0, 5)] * measureLen; }

    //------------------------------------------------------------ clock
    void updateClock (const HostInfo& h, int blockSize)
    {
        const bool useHost = set.geti (G_SYNCSRC) == 1;
        const bool content = anyContent();
        const bool allowed = useHost && (! content || sourceHost);
        const bool was = hostWasPlaying;
        hostWasPlaying = h.playing;
        hostGrid = allowed && h.playing;

        bool mismatch = false;
        if (hostGrid)
        {
            const double quarters = h.num * 4.0 / h.den;
            const double len = sr * 60.0 / std::max (1.0, h.bpm) * quarters;
            if (! content) { measureLen = len; beatsPerMeasure = std::max (1, h.num); }
            mismatch = std::abs (len - measureLen) > len * 0.0005;
            if (! mismatch)
            {
                double p = std::fmod (h.ppq - h.barStart, quarters); if (p < 0) p += quarters;
                p *= measureLen / quarters;
                if (! was) { phase = p; measure = 0; seen = p < 1.0 ? -1 : 0; }
                else
                {
                    double d = p - phase;
                    if (d > measureLen / 2) d -= measureLen; else if (d < -measureLen / 2) d += measureLen;
                    if (std::abs (d) > 2.0)
                    {
                        phase += d;
                        if (phase < 0) { phase += measureLen; --measure; }
                        if (phase >= measureLen) { phase -= measureLen; ++measure; }
                    }
                }
            }
        }
        else if (! content)
        {
            // With the DAW clock selected, use its tempo even while its transport is stopped.
            beatsPerMeasure = useHost ? std::max (1, h.num) : set.geti (G_BEAT) + 2;
            double len = useHost ? sr * 60.0 / std::max (1.0, h.bpm) * h.num * 4.0 / h.den
                                 : sr * 60.0 / set.get (G_TEMPO) * beatsPerMeasure;
            if (len != measureLen) { phase *= len / measureLen; measureLen = len; }
        }
        if (allowed && content && set.on (G_FOLLOW))
        {
            if (h.playing && ! was) followStart (blockSize);
            if (! h.playing && was) stopAll();
        }
        tempoMismatch = mismatch;
    }

    void followStart (int)
    {
        for (int t = 0; t < kTracks; ++t)
        {
            auto& k = tracks[t];
            if (! k.cur.present || k.state == State::Recording) continue;
            endDub (k, true);
            k.state = State::PlayWait; k.envTarget = 0; k.stopAtEnd = k.stopping = false;
        }
    }

    void onMeasure()
    {
        for (int t = 0; t < kTracks; ++t)
        {
            auto& k = tracks[t];
            if (k.state == State::Armed && ! k.finishing) beginRecord (k, t);
            else if (k.state == State::PlayWait) { k.origin = measure; run (k, t, 0); }
        }
    }

    //------------------------------------------------------------ buttons
    void pressPlay (Track& k, int t)
    {
        switch (k.state)
        {
            case State::Empty:
                if (set.on (G_AUTOREC)) { k.state = State::Armed; k.finishing = true; }     // finishing = "waiting for sound"
                else if (opt (t, T_SYNC) && gridActive (&k) && (set.on (G_QUANTIZE) || opt (t, T_SYNCMODE) == 1))
                { k.state = State::Armed; k.finishing = false; }
                else beginRecord (k, t);
                break;
            case State::Armed: break;
            case State::Recording: finishRecord (k, set.geti (G_RECACTION) == 1 ? State::Overdub : State::Playing); break;
            case State::Playing:
                if (k.stopping) { k.stopping = k.stopAtEnd = false; k.envTarget = 1; k.envStep = 1.0f / (float) fadeLen; }
                else if (opt (t, T_ONESHOT)) run (k, t, 0);
                else if (! opt (t, T_REVERSE)) beginDub (k);
                break;
            case State::Overdub: endDub (k, false); k.state = State::Playing; break;
            case State::Stopped: start (k, t); break;
            case State::PlayWait: break;
        }
    }

    void pressStop (Track& k, int t)
    {
        switch (k.state)
        {
            case State::Armed: k.state = k.cur.present ? State::Stopped : State::Empty; k.finishing = false; break;
            case State::PlayWait: k.state = State::Stopped; break;
            case State::Recording: finishRecord (k, State::Stopped); break;
            case State::Overdub: endDub (k, false); k.state = State::Playing; [[fallthrough]];
            case State::Playing:
            {
                int mode = opt (t, T_STOP);
                if (k.stopping || mode == 0) halt (k);
                else
                {
                    k.stopping = true;
                    if (mode == 2) k.stopAtEnd = true;
                    else { k.envTarget = 0; k.envStep = (float) (1.0 / std::max (1.0, fadeSamples (G_FADEOUT))); }
                }
                break;
            }
            default: break;
        }
    }

    void halt (Track& k)
    {
        k.state = State::Stopped; k.stopping = k.stopAtEnd = false;
        k.envTarget = 0; k.envStep = 1.0f / (float) fadeLen;
    }

    void stopAll()
    {
        for (int t = 0; t < kTracks; ++t)
        {
            auto& k = tracks[t];
            if (k.state == State::Playing || k.state == State::Overdub) { endDub (k, false); halt (k); }
            else pressStop (k, t);
        }
    }

    void startAll()
    {
        const bool grid = hostGrid || rhythmRunning;
        if (! grid) { phase = 0; measure = 0; seen = 0; }
        for (int t = 0; t < kTracks; ++t)
        {
            auto& k = tracks[t];
            if (! k.cur.present) continue;
            if (grid && k.synced && opt (t, T_SYNCMODE) == 1) { k.state = State::PlayWait; continue; }
            k.origin = measure;
            run (k, t, grid && k.synced ? phase : 0.0);
        }
    }

    void start (Track& k, int t)
    {
        if (k.synced && (hostGrid || rhythmRunning || othersRunning (&k)))
        {
            if (opt (t, T_SYNCMODE) == 1) { k.state = State::PlayWait; stopSingles (t); return; }
            run (k, t, (double) (measure - k.origin) * measureLen + phase);   // drop back in, in time
            return;
        }
        if (k.synced) { phase = 0; measure = 0; seen = 0; for (auto& o : tracks) o.origin = 0; }
        run (k, t, 0);
    }

    void run (Track& k, int t, double at)
    {
        if (k.len <= 0) return;
        if (opt (t, T_ONESHOT)) at = 0;
        at = std::fmod (at, k.lenExact); if (at < 0) at += k.lenExact;
        k.lpos = std::min (k.len - 1, (int) at);
        k.frac = 0;
        k.state = State::Playing; k.stopping = k.stopAtEnd = false;
        k.env = 0; k.envTarget = 1;
        k.envStep = opt (t, T_START) == 1 ? (float) (1.0 / std::max (1.0, fadeSamples (G_FADEIN))) : at < 1.0 ? attackStep() : 1.0f / (float) fadeLen;
        stopSingles (t);
    }

    void stopSingles (int t)
    {
        if (opt (t, T_PLAYMODE) != 1) return;
        for (int o = 0; o < kTracks; ++o)
        {
            auto& k = tracks[o];
            if (o != t && opt (o, T_PLAYMODE) == 1 && (k.state == State::Playing || k.state == State::Overdub || k.state == State::PlayWait))
            { endDub (k, false); halt (k); }
        }
    }

    void clear (Track& k)
    {
        dropAlt (k); dropCur (k);
        k.state = State::Empty;
        k.len = k.lpos = k.off = k.measures = 0; k.lenExact = 0; k.count = 0;
        k.tail = k.finishing = k.stopping = k.stopAtEnd = false;
        k.env = k.envTarget = k.dub = 0; k.dubFrom = k.dubTo = -1; k.synced = false;
        ++k.rev;
    }

    void undo (Track& k, int t)
    {
        if (k.state == State::Armed) { pressStop (k, t); return; }
        if (k.state == State::Recording) { clear (k); return; }
        if (! k.altValid) return;
        const bool wasRunning = k.state == State::Playing || k.state == State::Overdub;
        k.dub = 0; k.dubFrom = k.dubTo = -1; k.tail = false;
        std::swap (k.cur, k.alt);
        k.undone = ! k.undone;
        ++k.rev;
        if (! k.cur.present) { k.state = State::Empty; k.env = k.envTarget = 0; k.stopping = k.stopAtEnd = false; }
        else if (k.state == State::Empty)                            // redo of a first recording
        {
            if (! anyContent (&k) && k.synced && k.grid > 0) measureLen = k.grid;
            start (k, t);
        }
        else if (wasRunning) k.state = State::Playing;
    }

    //------------------------------------------------------------ recording
    void beginRecord (Track& k, int t)
    {
        const bool sync = opt (t, T_SYNC) != 0;
        const bool grid = gridActive (&k);
        const int measureOpt = std::clamp (opt (t, T_MEASURE), 0, 11);
        clear (k);
        if (! anyContent()) sourceHost = hostGrid;
        k.synced = sync && (grid || measureOpt >= 2);
        if (k.synced && ! grid) { phase = 0; measure = 0; seen = 0; }
        if (k.synced)
        {
            const bool late = phase < measureLen / 2;                // which bar line did the player mean?
            k.off = (int) std::lround (late ? phase : phase - measureLen);
            k.origin = late ? measure : measure + 1;
            if (measureOpt >= 2) k.target = kMeasureCounts[measureOpt] * measureLen;
            else if (measureOpt == 0) k.target = autoLength (&k);
            else k.target = 0;
        }
        else { k.target = 0; k.origin = 0; }
        k.wantSync = sync;
        k.latency = (int) (set.get (G_LATENCY) * 0.001 * sr);
        k.after = set.geti (G_RECACTION) == 1 ? State::Overdub : State::Playing;
        k.finishing = false;
        k.state = State::Recording;
        stopSingles (t);
    }

    double autoLength (const Track* self) const
    {
        for (auto& k : tracks) if (&k != self && k.synced && k.cur.present && k.len > 0 && opt ((int) (&k - tracks.data()), T_MEASURE) == 0) return k.lenExact;
        return 0;
    }

    void finishRecord (Track& k, State after)
    {
        k.after = after;
        if (k.finishing) return;
        k.finishing = true;
        if (k.target > 0) return;                                    // fixed length: runs to its end
        if (k.synced) k.target = std::max (1.0, std::round ((double) k.count / measureLen)) * measureLen;
        else          k.target = (double) std::max<long long> (k.count, (long long) (sr * 0.1));
        if (k.count >= (long long) k.target) finalize (k);
    }

    void finalize (Track& k)
    {
        k.lenExact = k.target;
        k.len = std::max (fadeLen * 2, (int) k.lenExact);
        k.cur.present = true; k.finishing = false;
        if (! k.synced && k.wantSync && ! gridActive (&k))           // first loop sets the tempo
        {
            k.synced = true;
            int m = 1;
            while (m < 64 && bpmFor (k.lenExact / m) < 75.0) m *= 2;
            measureLen = k.lenExact / m;
            measure = k.count / (long long) std::max (1.0, measureLen);
            phase = std::fmod ((double) k.count, measureLen);
            seen = measure; k.origin = 0;
            set.set (G_TEMPO, (float) bpmFor (measureLen));
        }
        k.grid = measureLen;
        k.measures = k.synced ? (int) std::lround (k.lenExact / measureLen) : 0;
        k.lpos = wrap (k.count + k.off, k.len); k.frac = 0;

        k.post = std::max<long long> (0, k.count - k.latency);
        k.tail = true;
        const int keep = (k.len + kChunk - 1) / kChunk;
        for (int i = keep; i < kMaxChunks && k.cur.c[i]; ++i) { freeChunk (k.cur.c[i]); k.cur.c[i] = nullptr; }
        for (int i = 0; i < keep; ++i) if (! k.cur.c[i]) k.cur.c[i] = take();
        if (k.post >= k.len) { k.tail = false; seam (k); }
        k.altValid = true; k.undone = false; k.alt.present = false;            // undo = back to an empty track
        ++k.rev;

        k.env = 0; k.envTarget = 1; k.envStep = attackStep();
        k.state = State::Playing; k.stopping = k.stopAtEnd = false;
        const int t = (int) (&k - tracks.data());
        if (k.after == State::Stopped) { k.state = State::Stopped; k.envTarget = 0; }
        else if (k.after == State::Overdub && ! opt (t, T_REVERSE) && ! opt (t, T_ONESHOT)) beginDub (k);
    }
    float attackStep() const { return (float) (1.0 / (0.0004 * sr)); }
    double bpmFor (double len) const { return 60.0 * sr * beatsPerMeasure / len; }

    // Blends the last few ms of the loop into what was heard just before recording began. The loop point is then
    // continuous, and the loop start (often a drum hit exactly on the beat) keeps its attack.
    void seam (Track& k)
    {
        for (int i = 0; i < fadeLen; ++i)
        {
            const float w = (float) (i + 1) / (float) fadeLen;
            const int p = k.len - fadeLen + i;
            Chunk* a = k.cur.c[(size_t) (p / kChunk)];
            Chunk* b = k.alt.c[(size_t) (p / kChunk)];
            for (int c = 0; c < 2; ++c)
            {
                const float x = k.pre[c][(size_t) i] * w;
                if (a) a->s[c][p % kChunk] = a->s[c][p % kChunk] * (1 - w) + x;
                if (b && b != a) b->s[c][p % kChunk] = b->s[c][p % kChunk] * (1 - w) + x;
            }
        }
        ++k.rev;
    }

    static float read (const Layer& l, int i, int c) { auto* p = l.c[(size_t) (i / kChunk)]; return p ? p->s[c][i % kChunk] : 0.0f; }

    //------------------------------------------------------------ overdubbing
    void beginDub (Track& k)
    {
        dropAlt (k);
        for (int i = 0; i < kMaxChunks && k.cur.c[i]; ++i) k.alt.c[i] = k.cur.c[i];
        k.alt.present = true; k.altValid = true; k.undone = false;
        k.latency = std::min ((int) (set.get (G_LATENCY) * 0.001 * sr), k.len - 1);
        k.dubFrom = now + k.latency; k.dubTo = -1;
        k.state = State::Overdub;
    }
    void endDub (Track& k, bool cut)
    {
        if (k.dubFrom < 0) return;
        if (cut) { k.dubFrom = k.dubTo = -1; k.dub = 0; }
        else if (k.dubTo < 0) k.dubTo = now + k.latency;
    }

    //------------------------------------------------------------ one track, one sample
    void tick (Track& k, int t, const float* in, float* out)
    {
        if (k.state == State::Armed && k.finishing && std::max (std::abs (in[0]), std::abs (in[1])) > autoThreshold) beginRecord (k, t);

        if (k.state == State::Recording)
        {
            long long p = k.count - k.latency;
            if (p == 0)
                for (int c = 0; c < 2; ++c) for (int i = 0; i < fadeLen; ++i)
                    k.pre[c][(size_t) i] = preRing[k.fx ? 1 : 0][c][(size_t) ((now + i) % fadeLen)];
            if (p >= 0)
            {
                auto& c = k.cur.c[(size_t) (p / kChunk)];
                if (! c) c = take();
                c->s[0][p % kChunk] = in[0]; c->s[1][p % kChunk] = in[1];
            }
            ++k.count;
            if (k.target > 0 && k.count >= (long long) k.target) finalize (k);
            else if (k.count >= (long long) (maxChunks - 1) * kChunk)
            { k.target = k.synced ? std::max (1.0, std::floor ((double) k.count / measureLen)) * measureLen : (double) k.count; finalize (k); }
            return;
        }
        if (k.len <= 0) return;

        if (k.tail)
        {
            auto* c = k.cur.c[(size_t) (k.post / kChunk)];
            if (c) { c->s[0][k.post % kChunk] = in[0]; c->s[1][k.post % kChunk] = in[1]; }
            if (++k.post >= k.len) { k.tail = false; seam (k); }
        }

        float duck = 1;
        const int idx = wrap ((long long) k.lpos - k.off, k.len);
        if (k.env > 0 || k.envTarget > 0)
        {
            const int r = k.reverse ? k.len - 1 - idx : idx;
            out[0] = read (k.cur, r, 0); out[1] = read (k.cur, r, 1);
            k.env = k.envTarget > k.env ? std::min (k.envTarget, k.env + k.envStep) : std::max (k.envTarget, k.env - k.envStep);
            if (k.stopping && ! k.stopAtEnd && k.env <= 0) halt (k);
        }

        if (k.dubFrom >= 0)
        {
            const bool open = now >= k.dubFrom && (k.dubTo < 0 || now < k.dubTo);
            const float step = 1.0f / (float) fadeLen;
            k.dub = open ? std::min (1.0f, k.dub + step) : std::max (0.0f, k.dub - step);
            if (k.dub > 0)
            {
                const int w = wrap ((long long) idx - k.latency, k.len), ci = w / kChunk, i = w % kChunk;
                if (k.cur.c[ci] == k.alt.c[ci])                       // first touch: copy, keep the original for undo
                {
                    auto* c = takeRaw();
                    std::copy_n (&k.cur.c[ci]->s[0][0], 2 * kChunk, &c->s[0][0]);
                    k.cur.c[ci] = c;
                }
                auto* c = k.cur.c[ci];
                const float keep = k.dubMode == 0 ? 1.0f : 1.0f - k.dub;
                c->s[0][i] = c->s[0][i] * keep + in[0] * k.dub;
                c->s[1][i] = c->s[1][i] * keep + in[1] * k.dub;
                if (k.dubMode == 2) duck = 1.0f - k.dub;
            }
            else if (! open && k.dubTo >= 0 && now >= k.dubTo) { k.dubFrom = k.dubTo = -1; ++k.rev; }
        }
        out[0] *= k.env * duck; out[1] *= k.env * duck;

        // lenExact can have a fraction of a sample; repeating the odd sample keeps long sessions from drifting.
        if (++k.lpos >= k.len)
        {
            k.frac += k.lenExact - k.len;
            if (k.frac >= 1.0) { k.frac -= 1.0; k.lpos = k.len - 1; }
            else
            {
                k.lpos = 0;
                if (k.stopAtEnd || (k.oneshot && k.state == State::Playing)) halt (k);
            }
        }
    }

    //------------------------------------------------------------ per block
    void cacheSettings()
    {
        smooth = 1.0f - std::exp (-1.0f / (0.004f * (float) sr));
        inGain = set.get (G_INGAIN) * 0.01f;
        thruTarget = set.on (G_THRU) ? 1.0f : 0.0f;
        const float rl = set.get (G_RHYLEVEL) * 0.01f; rhythmGain = rl * rl;
        rhythmPattern = set.geti (G_RHYPATTERN);
        autoThreshold = std::pow (10.0f, -(10.0f + set.get (G_SENS) * 0.5f) / 20.0f);
        for (int t = 0; t < kTracks; ++t)
        {
            auto& k = tracks[t];
            k.reverse = opt (t, T_REVERSE) != 0; k.oneshot = opt (t, T_ONESHOT) != 0;
            k.fx = opt (t, T_FX) != 0; k.dubMode = opt (t, T_DUB);
            const float v = controls.fader[t] * controls.fader[t] * set.get (trackId (t, T_PLAYLEVEL)) * 0.01f;
            const float pan = set.get (trackId (t, T_PAN)) / 50.0f;
            k.targetL = v * std::min (1.0f, 1.0f - pan); k.targetR = v * std::min (1.0f, 1.0f + pan);
        }
    }

    void updateFx()
    {
        const float beat = (float) (measureLen / beatsPerMeasure);
        for (int s = 0; s < 2; ++s)
        {
            const int b = set.geti (s ? G_TRBANK : G_INBANK);
            auto& slots = s ? trFx : inFx;
            for (int i = 0; i < kSlots; ++i)
                slots[(size_t) i].update (set.geti (fxId (s, b, i, F_TYPE)), set.on (fxId (s, b, i, F_ON)),
                                          set.get (fxId (s, b, i, F_P1)), set.get (fxId (s, b, i, F_P2)), set.get (fxId (s, b, i, F_P3)), beat);
        }
    }

    void publish (float in, float out, const float* tr)
    {
        auto meter = [] (std::atomic<float>& a, float v) { a.store (std::max (v, a.load (std::memory_order_relaxed) * 0.9f), std::memory_order_relaxed); };
        meter (inLevel, in); meter (outLevel, out);
        for (int t = 0; t < kTracks; ++t)
        {
            auto& k = tracks[t]; auto& s = status[t];
            const bool rec = k.state == State::Recording;
            s.state = (int) k.state;
            s.pending = k.state == State::Armed || k.state == State::PlayWait || k.stopping || (rec && k.finishing);
            s.canUndo = rec || (k.altValid && ! k.undone); s.canRedo = k.altValid && k.undone;
            s.content = k.cur.present;
            s.pos = rec ? (k.target > 0 ? (float) (k.count / k.target) : (float) std::fmod (k.count / sr, 1.0)) : k.len > 0 && k.cur.present ? (float) k.lpos / (float) k.len : 0.0f;
            s.seconds = (float) ((rec ? (double) k.count : k.cur.present ? (double) k.len : 0.0) / sr);
            s.measures = k.cur.present ? k.measures : 0;
            meter (s.level, tr[t]);
        }
        rhythmOn = rhythmRunning; hostClock = hostGrid; tempoLocked = anyContent(); anyActive = active();
        bpmNow = (float) bpmFor (measureLen); beatNow = (float) (phase / measureLen * beatsPerMeasure);
    }

    void resample (Track& k, double ratio)
    {
        if (! k.cur.present || k.len <= 0) { clear (k); return; }
        const int n = std::min ((int) (k.lenExact * ratio), kMaxChunks * kChunk);
        std::vector<float> v[2] { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
        for (int i = 0; i < n; ++i)
        {
            const double p = i / ratio; const int a = std::min ((int) p, k.len - 1), b = (a + 1) % k.len; const float f = (float) (p - (int) p);
            for (int c = 0; c < 2; ++c) v[c][(size_t) i] = read (k.cur, a, c) * (1 - f) + read (k.cur, b, c) * f;
        }
        const double exact = k.lenExact * ratio; const int off = (int) std::lround (k.off * ratio), m = k.measures; const bool sy = k.synced;
        clear (k);
        for (int i = 0; i < n; i += kChunk)
        {
            auto* c = take();
            for (int ch = 0; ch < 2; ++ch) std::copy_n (v[ch].data() + i, std::min (kChunk, n - i), c->s[ch]);
            k.cur.c[(size_t) (i / kChunk)] = c;
        }
        k.cur.present = true; k.len = n; k.lenExact = exact; k.off = off; k.measures = m; k.synced = sy; k.state = State::Stopped; ++k.rev;
    }

    //------------------------------------------------------------
    Settings& set;
    SpinLock lock;
    std::array<Track, kTracks> tracks;
    std::array<FxSlot, kSlots> inFx, trFx;
    Rhythm rhythm;
    std::vector<float> preRing[2][2];        // [dry/wet][channel], last fadeLen samples of input

    std::atomic<Chunk*> all { nullptr };
    Chunk* freeList = nullptr; Chunk* deferred = nullptr;
    int pins = 0;
    Chunk* supply[kSupply] {}; std::atomic<int> sw { 0 }, srd { 0 };

    struct Item { Cmd cmd; int track; } queue[kQueue] {};
    std::atomic<int> qw { 0 }, qr { 0 };
    std::array<Item, 64> rt {}; int rtCount = 0;
    std::mutex postMutex;

    double sr = 48000, measureLen = 96000, phase = 0;
    long long measure = 0, seen = 0, now = 0;
    int beatsPerMeasure = 4, fadeLen = 240, maxChunks = 7000, rhythmPattern = 0;
    bool prepared = false, hostGrid = false, hostWasPlaying = false, sourceHost = false, rhythmRunning = false;
    unsigned fxTick = 0;
    float smooth = 0.01f, inGain = 1, thruGain = 1, thruTarget = 1, outGain = 1, rhythmGain = 0.3f, autoThreshold = 0.05f;
};
}
