#pragma once
// One FX slot (A, B, C or D). All effect types share one stereo delay buffer that is allocated in prepare().
#include "Settings.h"
#include <algorithm>

namespace looper
{
class FxSlot
{
public:
    void prepare (double sampleRate)
    {
        sr = (float) sampleRate;
        size = (int) (sampleRate * 6.0) + 8;          // 1/1 note at 40 BPM
        buf[0].assign ((size_t) size, 0.0f);
        buf[1].assign ((size_t) size, 0.0f);
        reset();
        mix = 0.0f;
    }

    void reset()
    {
        filled = 0; w = 0; lfo = 0; hold = 0; rep = 0; repLen = 0; grain = 0;
        for (int c = 0; c < 2; ++c) { s1[c] = s2[c] = held[c] = fb[c] = 0; for (auto& x : ap[c]) x = 0; }
        for (auto& x : damp) x = 0;
        sliceGain = 1;
    }

    // Called every few samples with the current settings.
    void update (int newType, bool on, float a, float b, float c, float beatSamples)
    {
        target = (on && newType == type) ? 1.0f : 0.0f;
        if (newType != type && mix <= 0.0f) { type = newType; reset(); }
        if (! on && mix <= 0.0f) { if (dirty) { reset(); dirty = false; } return; }
        beat = beatSamples;
        p1 = a * 0.01f; p2 = b * 0.01f; p3 = c * 0.01f;
        note = std::clamp (kNotes[noteIndex (a)] * beat, 32.0f, (float) size - 8.0f);
        if (type == FX_LPF || type == FX_HPF)
        {
            float f = std::min (20.0f * std::pow (1000.0f, p1), sr * 0.45f);
            g = std::tan (3.14159265f * f / sr);
            k = 2.0f - 1.9f * p2;
        }
    }

    void process (float& l, float& r, double beatPos)
    {
        if (mix <= 0.0f && target <= 0.0f) return;
        dirty = true;
        const float step = 1.0f / (0.005f * sr);
        mix = target > mix ? std::min (target, mix + step) : std::max (target, mix - step);

        float x[2] = { l, r }, y[2] = { l, r };
        run (x, y, beatPos);
        l += (y[0] - l) * mix;
        r += (y[1] - r) * mix;
    }

private:
    // Reads d samples back. Cells that were not written since the last reset read as silence,
    // which avoids clearing the whole buffer on the audio thread.
    float tap (int c, float d) const
    {
        d = std::clamp (d, 1.0f, (float) size - 4.0f);
        int i = (int) d; float f = d - (float) i;
        return at (c, i) * (1.0f - f) + at (c, i + 1) * f;
    }
    float at (int c, int back) const
    {
        if (back > filled) return 0.0f;
        int i = w - back; if (i < 0) i += size;
        return buf[c][(size_t) i];
    }
    void push (float a, float b)
    {
        buf[0][(size_t) w] = a; buf[1][(size_t) w] = b;
        if (++w >= size) w = 0;
        if (filled < size - 1) ++filled;
    }

    void run (const float* x, float* y, double beatPos)
    {
        const float twoPi = 6.2831853f;
        switch (type)
        {
            case FX_LPF: case FX_HPF:
                for (int c = 0; c < 2; ++c)
                {
                    float a1 = 1.0f / (1.0f + g * (g + k));
                    float v3 = x[c] - s2[c];
                    float v1 = a1 * s1[c] + g * a1 * v3;
                    float v2 = s2[c] + g * v1;
                    s1[c] = 2 * v1 - s1[c]; s2[c] = 2 * v2 - s2[c];
                    float o = type == FX_LPF ? v2 : x[c] - k * v1 - v2;
                    y[c] = x[c] + (o - x[c]) * p3;
                }
                break;

            case FX_PHASER:
            {
                lfo += (0.05f * std::pow (100.0f, p1)) / sr; if (lfo >= 1) lfo -= 1;
                float m = 0.5f + 0.5f * std::sin (twoPi * lfo);
                float f = 200.0f * std::pow (20.0f, m * p2);
                float t = std::tan (3.14159265f * std::min (f, sr * 0.4f) / sr), a = (t - 1) / (t + 1);
                for (int c = 0; c < 2; ++c)
                {
                    float v = x[c] + fb[c] * 0.5f;
                    for (int s = 0; s < 6; ++s) { float o = a * v + ap[c][s]; ap[c][s] = v - a * o; v = o; }
                    fb[c] = v;
                    y[c] = x[c] * (1 - p3) + v * p3;
                }
                break;
            }

            case FX_FLANGER:
            {
                lfo += (0.03f * std::pow (100.0f, p1)) / sr; if (lfo >= 1) lfo -= 1;
                float o[2];
                for (int c = 0; c < 2; ++c)
                    o[c] = tap (c, sr * (0.001f + 0.006f * p2 * (0.5f + 0.5f * std::sin (twoPi * (lfo + 0.2f * (float) c)))));
                push (x[0] + o[0] * 0.6f, x[1] + o[1] * 0.6f);
                for (int c = 0; c < 2; ++c) y[c] = x[c] * (1 - p3 * 0.5f) + o[c] * p3;
                break;
            }

            case FX_TRANSPOSE:   // two overlapping read heads, crossfaded
            {
                float semis = std::round (p1 * 24.0f) - 12.0f;
                float win = sr * (0.03f + 0.07f * p2);
                push (x[0], x[1]);
                grain += (1.0f - std::pow (2.0f, semis / 12.0f)) / win;
                grain -= std::floor (grain);
                float g2 = grain + 0.5f; if (g2 >= 1) g2 -= 1;
                float w1 = 0.5f - 0.5f * std::cos (twoPi * grain);
                for (int c = 0; c < 2; ++c)
                {
                    float o = semis == 0.0f ? x[c] : tap (c, 2 + grain * win) * w1 + tap (c, 2 + g2 * win) * (1 - w1);
                    y[c] = x[c] + (o - x[c]) * p3;
                }
                break;
            }

            case FX_LOFI:
            {
                hold += std::pow (2.0f, -5.0f * (1 - p2));
                float levels = std::pow (2.0f, 2.0f + 12.0f * p1);
                if (hold >= 1) { hold -= 1; for (int c = 0; c < 2; ++c) held[c] = std::round (x[c] * levels) / levels; }
                for (int c = 0; c < 2; ++c) y[c] = x[c] + (held[c] - x[c]) * p3;
                break;
            }

            case FX_SLICER:
            {
                double ph = beatPos / kNotes[noteIndex (p1 * 100)]; ph -= std::floor (ph);
                float t = ph < 0.05 + 0.9 * p2 ? 1.0f : 1.0f - p3;
                sliceGain += (t - sliceGain) * (1.0f / (0.0015f * sr));
                y[0] = x[0] * sliceGain; y[1] = x[1] * sliceGain;
                break;
            }

            case FX_DELAY:
            {
                float o[2] = { tap (0, note), tap (1, note) };
                push (x[0] + o[0] * p2 * 0.95f, x[1] + o[1] * p2 * 0.95f);
                y[0] = x[0] + o[0] * p3; y[1] = x[1] + o[1] * p3;
                break;
            }

            case FX_REVERB:      // four-line feedback delay network, two taps per buffer channel
            {
                static const float ms[4] = { 0.0297f, 0.0371f, 0.0411f, 0.0437f };
                float decay = 0.3f * std::pow (20.0f, p1), v[4], sum = 0;
                float cut = 0.05f + 0.9f * p2 * p2;
                // lines 0/1 use the first half of each channel's history, 2/3 the second
                const int half = size / 2;
                for (int i = 0; i < 4; ++i)
                {
                    int d = (int) (ms[i] * 1.6f * sr);
                    float t = line (i, d, half);
                    damp[i] += (t - damp[i]) * cut;
                    v[i] = damp[i] * std::pow (10.0f, -3.0f * ms[i] * 1.6f / decay);
                    sum += v[i];
                }
                for (int i = 0; i < 4; ++i)
                {
                    int base = i < 2 ? 0 : half;
                    buf[i & 1][(size_t) (base + w)] = v[i] - 0.5f * sum + x[i & 1] * 0.5f;
                }
                if (++w >= half) w = 0;
                if (filled < half - 1) ++filled;
                y[0] = x[0] * (1 - p3 * 0.4f) + (v[0] + v[2]) * p3;
                y[1] = x[1] * (1 - p3 * 0.4f) + (v[1] + v[3]) * p3;
                break;
            }

            case FX_REPEAT:      // captures one note length when switched on, then repeats it
            {
                if (repLen == 0) { repLen = std::max (64, (int) note); rep = 0; amp = 1.0f; captured = false; }
                if (! captured)
                {
                    push (x[0], x[1]);
                    if (++rep >= repLen) { captured = true; rep = 0; }
                }
                else
                {
                    int want = std::min (repLen, std::max (64, (int) note));   // turning the knob shortens the repeat
                    if (rep >= want) { rep = 0; amp *= 1.0f - 0.5f * p2; }
                    float e = std::min (1.0f, (float) std::min (rep, want - rep) / (0.002f * sr));
                    for (int c = 0; c < 2; ++c) y[c] = x[c] * (1 - p3) + at (c, repLen - rep) * e * amp * p3;
                    ++rep;
                }
                break;
            }
            default: break;
        }
    }

    float line (int i, int d, int half) const
    {
        if (d > filled) return 0.0f;
        int p = w - d; if (p < 0) p += half;
        return buf[i & 1][(size_t) ((i < 2 ? 0 : half) + p)];
    }

    float sr = 48000, mix = 0, target = 0, p1 = 0, p2 = 0, p3 = 0, beat = 24000, note = 1000, g = 0.1f, k = 1;
    int type = FX_LPF, size = 0, w = 0, filled = 0, rep = 0, repLen = 0;
    bool captured = false, dirty = false;
    float lfo = 0, hold = 0, grain = 0, sliceGain = 1, amp = 1;
    float s1[2] {}, s2[2] {}, held[2] {}, fb[2] {}, ap[2][6] {}, damp[4] {};
    std::vector<float> buf[2];
};
}
