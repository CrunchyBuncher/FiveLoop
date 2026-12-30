#pragma once
// Small synthesised drum machine, driven by the engine's measure clock.
#include <cmath>
#include <cstdint>

namespace looper
{
class Rhythm
{
public:
    void prepare (double sampleRate) { sr = (float) sampleRate; stop(); }
    void stop() { kick = snare = hat = click = 1e9f; lastStep = -1; }

    // phase is 0..1 within the measure
    float process (bool running, double phase, int beats, int pattern)
    {
        if (running)
        {
            int steps = beats * 4;
            int step = std::min (steps - 1, (int) (phase * steps));
            if (step != lastStep) { lastStep = step; trigger (step, beats, pattern); }
        }
        else lastStep = -1;

        const float dt = 1.0f / sr, twoPi = 6.2831853f;
        float o = 0;
        seed = seed * 1664525u + 1013904223u;
        float noise = (float) (int32_t) seed / 2147483648.0f;
        float hp = noise - lastNoise; lastNoise = noise;
        if (kick < 0.4f)  { o += std::sin (twoPi * (48.0f * kick + 6.0f * (1 - std::exp (-kick * 35.0f)))) * std::exp (-kick * 9.0f) * 0.9f; kick += dt; }
        if (snare < 0.3f) { o += (noise * 0.45f * std::exp (-snare * 18.0f) + std::sin (twoPi * 190.0f * snare) * 0.35f * std::exp (-snare * 25.0f)); snare += dt; }
        if (hat < 0.1f)   { o += hp * 0.18f * std::exp (-hat * 70.0f); hat += dt; }
        if (click < 0.06f) { o += std::sin (twoPi * clickHz * click) * std::exp (-click * 80.0f) * 0.6f; click += dt; }
        return o;
    }

private:
    void trigger (int step, int beats, int pattern)
    {
        // 16 steps, bit 0 = first step
        static const uint16_t K[] = { 0, 0x0501, 0x1111, 0x0481, 0x0401 };
        static const uint16_t S[] = { 0, 0x1010, 0x1010, 0x1010, 0x1010 };
        static const uint16_t H[] = { 0, 0x5555, 0x4444, 0x5555, 0x5555 };
        if (pattern <= 0)
        {
            if (step % 4 == 0) { clickHz = step == 0 ? 1760.0f : 1100.0f; click = 0; }
            return;
        }
        int s = step % 16;
        bool pickup = beats % 4 != 0 && step == 0;
        if (((K[pattern] >> s) & 1) || pickup) kick = 0;
        if ((S[pattern] >> s) & 1) snare = 0;
        if ((H[pattern] >> s) & 1) hat = 0;
    }

    float sr = 48000, kick = 1e9f, snare = 1e9f, hat = 1e9f, click = 1e9f, clickHz = 1000, lastNoise = 0;
    uint32_t seed = 1;
    int lastStep = -1;
};
}
