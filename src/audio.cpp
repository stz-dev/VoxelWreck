// Software mixer + procedural sound synthesis (see audio.h).
#include "audio.h"
#include "world.h"
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>
#include <vector>

class World;
extern World* W;

namespace {
const int RATE = 44100, FRAMES = 512, NBUF = 8, MAXV = 64;
const float PI2 = 6.2831853f;

std::vector<float> s_snd[SND_COUNT];
// one-shot sounds have NVAR takes synthesized with different noise, picked at random so a
// burst of the same sound does not sound mechanical
const int NVAR = 3;
std::vector<float> s_var[SND_COUNT][NVAR];
struct Voice {
    int id = -1;
    int var = 0;
    float lpA = 1.f, lpL = 0, lpR = 0;  // air absorption / occlusion low-pass (1 = open)
    unsigned serial = 0;  // start order: the oldest copy of a sound is replaced first
    double pos = 0;
    float pitch = 1, gl = 0, gr = 0;
    bool loop = false;
};
Voice s_v[MAXV];
Voice s_loop[LC_COUNT];
float s_loopTarget[LC_COUNT][2];  // smoothed gains for loops
std::mutex s_m;
V3 s_lp, s_lf(0, 0, -1);
float s_master = 0.8f;
bool s_ok = false;

// ---- synthesis helpers
uint32_t s_seed = 22222;
inline float rnd() {
    s_seed = s_seed * 1664525u + 1013904223u;
    return ((s_seed >> 8) & 0xFFFF) / 32768.f - 1.f;
}
std::vector<float> buf(float sec) { return std::vector<float>((size_t)(sec * RATE), 0.f); }
// one-pole low-pass in place, cutoff may vary over time through a callback
template <class F>
void lowpass(std::vector<float>& b, F cutoffAt) {
    float y = 0;
    for (size_t i = 0; i < b.size(); i++) {
        float fc = cutoffAt(i / (float)RATE);
        float a = 1.f - std::exp(-PI2 * fc / RATE);
        y += (b[i] - y) * a;
        b[i] = y;
    }
}
void highpass(std::vector<float>& b, float fc) {
    float a = std::exp(-PI2 * fc / RATE), y = 0, px = 0;
    for (auto& x : b) {
        y = a * (y + x - px);
        px = x;
        x = y;
    }
}
void normalizeTo(std::vector<float>& b, float peak) {
    float m = 1e-6f;
    for (float x : b) m = std::max(m, std::fabs(x));
    for (float& x : b) x *= peak / m;
}
// make the end of a loop flow into its start
void makeLoop(std::vector<float>& b, float fadeSec) {
    size_t F = (size_t)(fadeSec * RATE);
    if (b.size() < 2 * F) return;
    size_t n = b.size() - F;
    for (size_t i = 0; i < F; i++) {
        float t = i / (float)F;
        b[i] = b[i] * t + b[n + i] * (1.f - t);
    }
    b.resize(n);
}

void synthOnce() {
    // explosion: deep boom + rumbling noise that darkens as it decays
    {
        auto b = buf(2.6f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = rnd() * std::exp(-t * 1.8f) * (t < 0.01f ? t / 0.01f : 1.f);
        }
        lowpass(b, [](float t) { return 2500.f * std::exp(-t * 3.f) + 90.f; });
        normalizeTo(b, 0.8f);
        float ph = 0;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            ph += PI2 * (70.f * std::exp(-t * 2.f) + 28.f) / RATE;
            b[i] += std::sin(ph) * std::exp(-t * 3.5f) * 0.9f;
        }
        normalizeTo(b, 1.f);
        s_snd[SND_EXPLODE] = b;
    }
    // rifle: sharp crack + short body + tail
    auto gun = [](float len, float crack, float body, float lp) {
        auto b = buf(len);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = rnd() * (std::exp(-t * crack) + 0.35f * std::exp(-t * body));
        }
        lowpass(b, [lp](float t) { return lp * std::exp(-t * 6.f) + 300.f; });
        normalizeTo(b, 1.f);
        return b;
    };
    s_snd[SND_SHOT] = gun(0.55f, 60.f, 9.f, 7000.f);
    s_snd[SND_SHOTGUN] = gun(0.85f, 35.f, 6.f, 4500.f);
    s_snd[SND_SMG] = gun(0.3f, 90.f, 14.f, 6000.f);
    {  // sniper: heavy crack with a long echo tail
        auto b = gun(1.6f, 70.f, 5.f, 9000.f);
        for (size_t i = (size_t)(0.18f * RATE); i < b.size(); i++) b[i] += b[i - (size_t)(0.18f * RATE)] * 0.35f;
        normalizeTo(b, 1.f);
        s_snd[SND_SNIPER] = b;
    }
    // hammer: thud
    {
        auto b = buf(0.3f);
        float ph = 0;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            ph += PI2 * (110.f - t * 120.f) / RATE;
            b[i] = std::sin(ph) * std::exp(-t * 22.f) + rnd() * 0.6f * std::exp(-t * 60.f);
        }
        lowpass(b, [](float) { return 1800.f; });
        normalizeTo(b, 1.f);
        s_snd[SND_HAMMER] = b;
    }
    // rubble crash: many small grains of crumbling material
    {
        auto b = buf(1.6f);
        for (int g = 0; g < 260; g++) {
            float t0 = std::pow((rnd() + 1.f) * 0.5f, 1.8f) * 1.3f;
            float amp = 0.3f + 0.7f * (rnd() + 1.f) * 0.5f;
            float dec = 30.f + (rnd() + 1.f) * 60.f;
            size_t s0 = (size_t)(t0 * RATE);
            for (size_t i = 0; i < (size_t)(0.12f * RATE) && s0 + i < b.size(); i++)
                b[s0 + i] += rnd() * amp * std::exp(-(i / (float)RATE) * dec) * std::exp(-t0 * 1.5f);
        }
        lowpass(b, [](float t) { return 1600.f * std::exp(-t * 1.2f) + 250.f; });
        normalizeTo(b, 1.f);
        s_snd[SND_CRASH] = b;
    }
    // glass: bright tinkles
    {
        auto b = buf(1.2f);
        for (int k = 0; k < 18; k++) {
            float f = 2200.f + (rnd() + 1.f) * 2600.f, t0 = (rnd() + 1.f) * 0.25f, dec = 6.f + (rnd() + 1.f) * 8.f;
            for (size_t i = (size_t)(t0 * RATE); i < b.size(); i++) {
                float t = i / (float)RATE - t0;
                b[i] += std::sin(PI2 * f * t) * std::exp(-t * dec) * 0.25f;
            }
        }
        for (size_t i = 0; i < (size_t)(0.05f * RATE); i++) b[i] += rnd() * std::exp(-i / (float)RATE * 80.f);
        highpass(b, 900.f);
        normalizeTo(b, 0.9f);
        s_snd[SND_GLASS] = b;
    }
    // footstep / landing
    auto thump = [](float len, float dec, float lp) {
        auto b = buf(len);
        for (size_t i = 0; i < b.size(); i++) b[i] = rnd() * std::exp(-(i / (float)RATE) * dec);
        lowpass(b, [lp](float) { return lp; });
        normalizeTo(b, 1.f);
        return b;
    };
    s_snd[SND_STEP] = thump(0.13f, 45.f, 700.f);
    s_snd[SND_LAND] = thump(0.3f, 18.f, 450.f);
    // rocket launch: whoosh
    {
        auto b = buf(1.1f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = rnd() * std::min(1.f, t * 25.f) * std::exp(-t * 2.5f);
        }
        lowpass(b, [](float t) { return 3000.f * std::exp(-t * 2.f) + 400.f; });
        normalizeTo(b, 1.f);
        s_snd[SND_ROCKET] = b;
    }
    // thunder: long rolling rumble
    {
        auto b = buf(5.f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            float env = std::min(1.f, t * 6.f) * std::exp(-t * 0.8f) * (0.6f + 0.4f * std::sin(t * 7.f + std::sin(t * 2.3f) * 3.f));
            b[i] = rnd() * env;
        }
        lowpass(b, [](float t) { return 900.f * std::exp(-t * 1.5f) + 80.f; });
        lowpass(b, [](float) { return 400.f; });
        normalizeTo(b, 1.f);
        s_snd[SND_THUNDER] = b;
    }
    // splash
    {
        auto b = buf(0.7f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = rnd() * std::exp(-t * 7.f) * std::min(1.f, t * 60.f);
        }
        highpass(b, 600.f);
        lowpass(b, [](float t) { return 5000.f * std::exp(-t * 3.f) + 800.f; });
        normalizeTo(b, 0.8f);
        s_snd[SND_SPLASH] = b;
    }
    // click / beep
    {
        auto b = buf(0.07f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = std::sin(PI2 * 1400.f * t) * std::exp(-t * 60.f);
        }
        s_snd[SND_CLICK] = b;
    }
    {
        auto b = buf(0.35f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = rnd() * std::sin(3.14159f * t / 0.35f);
        }
        lowpass(b, [](float t) { return 600.f + t * 3000.f; });
        normalizeTo(b, 0.6f);
        s_snd[SND_THROW] = b;
    }
    // metal clang: inharmonic partials with long ring
    {
        auto b = buf(1.4f);
        const float fr[6] = {310.f, 523.f, 811.f, 1187.f, 1622.f, 2290.f};
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            float v = 0;
            for (int k = 0; k < 6; k++) v += std::sin(PI2 * fr[k] * t + k) * std::exp(-t * (3.f + k * 1.6f)) / (1.f + k * 0.4f);
            b[i] = v + rnd() * 0.8f * std::exp(-t * 90.f);
        }
        normalizeTo(b, 0.9f);
        s_snd[SND_METAL] = b;
    }
    // wood knock: hollow resonance + crack
    {
        auto b = buf(0.45f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = (std::sin(PI2 * 240.f * t) * 0.8f + std::sin(PI2 * 410.f * t) * 0.4f) * std::exp(-t * 16.f) + rnd() * std::exp(-t * 70.f) * 0.7f;
        }
        lowpass(b, [](float) { return 3200.f; });
        normalizeTo(b, 1.f);
        s_snd[SND_WOOD] = b;
    }
    // ricochet: falling whine
    {
        auto b = buf(0.5f);
        float ph = 0;
        float f0 = 2600.f + rnd() * 900.f;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            ph += PI2 * f0 * std::exp(-t * 2.2f) / RATE;
            b[i] = std::sin(ph) * std::exp(-t * 7.f) * 0.6f + rnd() * std::exp(-t * 120.f);
        }
        normalizeTo(b, 0.8f);
        s_snd[SND_RICOCHET] = b;
    }
    // creak: groaning metal / wood under load (slow pitch wobble, rough)
    {
        auto b = buf(1.8f);
        float ph = 0;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            float f = 110.f + 40.f * std::sin(t * 3.f + rnd() * 0.02f) + 25.f * t;
            ph += PI2 * f / RATE;
            float saw = std::fmod(ph / PI2, 1.f) * 2.f - 1.f;
            float env = std::sin(3.14159f * t / 1.8f);
            b[i] = (saw * 0.6f + rnd() * 0.25f) * env * (0.6f + 0.4f * std::sin(t * 23.f));
        }
        lowpass(b, [](float) { return 1400.f; });
        normalizeTo(b, 0.8f);
        s_snd[SND_CREAK] = b;
    }
    // whoosh: fire catching / fast air
    {
        auto b = buf(0.9f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = rnd() * std::sin(3.14159f * std::min(1.f, t / 0.9f)) * (1.f - t / 0.9f * 0.5f);
        }
        lowpass(b, [](float t) { return 400.f + 2600.f * std::sin(3.14159f * std::min(1.f, t / 0.9f)); });
        normalizeTo(b, 0.9f);
        s_snd[SND_WHOOSH] = b;
    }
    // zap: railgun discharge (rising sweep + crackle)
    {
        auto b = buf(0.9f);
        float ph = 0;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            ph += PI2 * (180.f + 2200.f * std::exp(-t * 6.f)) / RATE;
            b[i] = (std::sin(ph) + 0.5f * std::sin(ph * 2.01f)) * std::exp(-t * 4.f) + rnd() * 0.6f * std::exp(-t * 9.f);
        }
        normalizeTo(b, 1.f);
        s_snd[SND_ZAP] = b;
    }
    // thunk: grenade launcher
    {
        auto b = buf(0.4f);
        float ph = 0;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            ph += PI2 * (160.f * std::exp(-t * 9.f) + 55.f) / RATE;
            b[i] = std::sin(ph) * std::exp(-t * 14.f) + rnd() * std::exp(-t * 50.f) * 0.5f;
        }
        lowpass(b, [](float) { return 2000.f; });
        normalizeTo(b, 1.f);
        s_snd[SND_THUNK] = b;
    }
    // debris patter: many small stones landing
    {
        auto b = buf(1.2f);
        for (int k = 0; k < 45; k++) {
            size_t s0 = (size_t)((rnd() + 1.f) * 0.5f * (b.size() - 3000) * (0.2f + 0.8f * (k / 45.f)));
            float a = (0.3f + (rnd() + 1.f) * 0.35f) * (1.f - k / 60.f);
            float f = 600.f + (rnd() + 1.f) * 900.f;
            for (size_t i = 0; i < 2500; i++) {
                float t = i / (float)RATE;
                b[s0 + i] += (std::sin(PI2 * f * t) * 0.5f + rnd()) * a * std::exp(-t * 90.f);
            }
        }
        lowpass(b, [](float) { return 4000.f; });
        normalizeTo(b, 0.8f);
        s_snd[SND_DEBRIS] = b;
    }
    // door / hinge: short squeak + knock
    {
        auto b = buf(0.6f);
        float ph = 0;
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            ph += PI2 * (700.f + 300.f * std::sin(t * 9.f)) / RATE;
            b[i] = std::sin(ph) * 0.3f * std::exp(-t * 5.f) * (t < 0.35f ? 1.f : 0.f);
            if (t > 0.4f) b[i] += (std::sin(PI2 * 200.f * t) + rnd() * 0.5f) * std::exp(-(t - 0.4f) * 30.f);
        }
        normalizeTo(b, 0.8f);
        s_snd[SND_DOOR] = b;
    }
    // ---- loops
    {  // fire: brown roar + crackles
        auto b = buf(3.3f);
        float br = 0;
        for (size_t i = 0; i < b.size(); i++) {
            br = br * 0.995f + rnd() * 0.05f;
            b[i] = br;
        }
        lowpass(b, [](float) { return 500.f; });
        normalizeTo(b, 0.5f);
        for (int k = 0; k < 160; k++) {
            size_t s0 = (size_t)((rnd() + 1.f) * 0.5f * (b.size() - 2000));
            float a = 0.2f + (rnd() + 1.f) * 0.3f;
            for (size_t i = 0; i < 300; i++) b[s0 + i] += rnd() * a * std::exp(-(float)i / 40.f);
        }
        makeLoop(b, 0.3f);
        normalizeTo(b, 0.9f);
        s_snd[SND_L_FIRE] = b;
    }
    auto motor = [](float f0, float noise, float lp) {  // periodic engine: harmonics + exhaust noise
        auto b = buf(2.f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            float v = 0;
            for (int h = 1; h <= 8; h++) v += std::sin(PI2 * f0 * h * t + h * 0.7f) / h * (h % 2 ? 1.f : 0.6f);
            b[i] = v * (0.8f + 0.2f * std::sin(PI2 * f0 * 0.5f * t)) + rnd() * noise;
        }
        lowpass(b, [lp](float) { return lp; });
        normalizeTo(b, 0.9f);
        return b;
    };
    s_snd[SND_L_ENGINE] = motor(45.f, 0.6f, 1200.f);   // 2 s contains whole periods: loops seamlessly
    s_snd[SND_L_PLANE] = motor(90.f, 0.9f, 2400.f);
    {  // rain
        auto b = buf(3.f);
        for (auto& x : b) x = rnd();
        highpass(b, 1200.f);
        lowpass(b, [](float) { return 7000.f; });
        for (int k = 0; k < 900; k++) {
            size_t s0 = (size_t)((rnd() + 1.f) * 0.5f * (b.size() - 400));
            for (size_t i = 0; i < 200; i++) b[s0 + i] += rnd() * 0.6f * std::exp(-(float)i / 25.f);
        }
        makeLoop(b, 0.4f);
        normalizeTo(b, 0.7f);
        s_snd[SND_L_RAIN] = b;
    }
    {  // torch hiss
        auto b = buf(2.f);
        for (auto& x : b) x = rnd();
        highpass(b, 2500.f);
        makeLoop(b, 0.2f);
        normalizeTo(b, 0.6f);
        s_snd[SND_L_TORCH] = b;
    }
    {  // flamethrower roar
        auto b = buf(2.f);
        for (auto& x : b) x = rnd();
        lowpass(b, [](float) { return 900.f; });
        makeLoop(b, 0.2f);
        normalizeTo(b, 0.9f);
        s_snd[SND_L_FLAME] = b;
    }
    {  // laser hum (whole periods in 1 s)
        auto b = buf(1.f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            b[i] = 0.6f * std::sin(PI2 * 220.f * t) + 0.3f * std::sin(PI2 * 660.f * t) + 0.15f * std::sin(PI2 * 1320.f * t + std::sin(PI2 * 6.f * t));
        }
        s_snd[SND_L_LASER] = b;
    }
    {  // helicopter rotor: blade chop (whole periods in 2 s) over turbine whine
        auto b = buf(2.f);
        for (size_t i = 0; i < b.size(); i++) {
            float t = i / (float)RATE;
            float chop = std::pow(std::fabs(std::sin(3.14159f * 11.f * t)), 6.f);
            b[i] = rnd() * (0.15f + chop) + 0.15f * std::sin(PI2 * 1500.f * t);
        }
        lowpass(b, [](float) { return 900.f; });
        normalizeTo(b, 0.9f);
        s_snd[SND_L_ROTOR] = b;
    }
    {  // wind
        auto b = buf(4.f);
        for (auto& x : b) x = rnd();
        lowpass(b, [](float t) { return 300.f + 250.f * std::sin(t * 1.6f) * std::sin(t * 0.7f); });
        makeLoop(b, 0.8f);
        normalizeTo(b, 0.7f);
        s_snd[SND_L_WIND] = b;
    }
}

void synthAll() {
    const uint32_t seeds[NVAR] = {22222u, 9119u, 4242421u};
    for (int k = 0; k < NVAR; k++) {
        s_seed = seeds[k];
        synthOnce();
        for (int id = 0; id < SND_COUNT; id++) s_var[id][k] = s_snd[id];
    }
}

// ---- mixing
float sampleAt(const std::vector<float>& b, double pos) {
    size_t i = (size_t)pos;
    float f = (float)(pos - i);
    float a = b[i % b.size()], c = b[(i + 1) % b.size()];
    return a + (c - a) * f;
}

void mix(short* out) {
    static float acc[FRAMES * 2];
    std::fill(acc, acc + FRAMES * 2, 0.f);
    std::lock_guard<std::mutex> lk(s_m);
    auto run = [&](Voice& v, float gl0, float gl1, float gr0, float gr1) {
        const auto& b = v.loop ? s_snd[v.id] : s_var[v.id][v.var];
        if (b.empty() || !std::isfinite(v.pos) || v.pos < -RATE * 4.0) { v.id = -1; return; }
        for (int i = 0; i < FRAMES; i++) {
            if (v.pos < 0) {  // still travelling: distant sounds arrive late (speed of sound)
                v.pos += 1.0;
                continue;
            }
            if (!v.loop && v.pos >= b.size() - 1) { v.id = -1; return; }
            float s = sampleAt(b, v.pos);
            float t = i / (float)FRAMES;
            float sl = s * (gl0 + (gl1 - gl0) * t), sr = s * (gr0 + (gr1 - gr0) * t);
            if (v.lpA < 0.999f) {  // far away / behind walls: highs are absorbed
                v.lpL += (sl - v.lpL) * v.lpA;
                v.lpR += (sr - v.lpR) * v.lpA;
                sl = v.lpL;
                sr = v.lpR;
            }
            acc[i * 2] += sl;
            acc[i * 2 + 1] += sr;
            v.pos += v.pitch;
            if (v.loop && v.pos >= b.size()) v.pos -= b.size();
        }
    };
    for (auto& v : s_v)
        if (v.id >= 0) run(v, v.gl, v.gl, v.gr, v.gr);
    for (int c = 0; c < LC_COUNT; c++) {
        Voice& v = s_loop[c];
        if (v.id < 0) continue;
        // glide towards the requested gains to avoid clicks
        float gl0 = s_loopTarget[c][0], gr0 = s_loopTarget[c][1];
        float gl1 = gl0 + (v.gl - gl0) * 0.35f, gr1 = gr0 + (v.gr - gr0) * 0.35f;
        s_loopTarget[c][0] = gl1;
        s_loopTarget[c][1] = gr1;
        if (gl1 + gr1 < 1e-4f && v.gl + v.gr < 1e-4f) continue;
        run(v, gl0, gl1, gr0, gr1);
    }
    for (int c = 0; c < LC_COUNT; c++)  // never let a bad value stick in the gain glide
        for (float& g : s_loopTarget[c])
            if (!std::isfinite(g)) g = 0.f;
    for (int i = 0; i < FRAMES * 2; i++) {
        float x = acc[i] * s_master;
        if (!std::isfinite(x)) x = 0.f;
        x = x / (1.f + std::fabs(x) * 0.6f) * 1.3f;  // soft limiter: many explosions never clip harshly
        out[i] = (short)std::max(-32767.f, std::min(32767.f, x * 32767.f));
    }
}

// Plays until the device fails (unplugged headphones, driver reset), then reopens it.
bool runDevice(HANDLE ev) {
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = RATE;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = RATE * 4;
    HWAVEOUT wo;
    if (waveOutOpen(&wo, WAVE_MAPPER, &wf, (DWORD_PTR)ev, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) return false;
    static short data[NBUF][FRAMES * 2];
    WAVEHDR hdr[NBUF] = {};
    bool ok = true;
    for (int i = 0; i < NBUF && ok; i++) {
        hdr[i].lpData = (LPSTR)data[i];
        hdr[i].dwBufferLength = sizeof(data[i]);
        waveOutPrepareHeader(wo, &hdr[i], sizeof(WAVEHDR));
        mix(data[i]);
        ok = waveOutWrite(wo, &hdr[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
    }
    DWORD lastDone = GetTickCount();
    while (ok) {
        WaitForSingleObject(ev, 20);
        for (int i = 0; i < NBUF && ok; i++)
            if (hdr[i].dwFlags & WHDR_DONE) {
                mix(data[i]);
                ok = waveOutWrite(wo, &hdr[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
                lastDone = GetTickCount();
            }
        if (GetTickCount() - lastDone > 1500) ok = false;  // the device stopped consuming buffers
    }
    waveOutReset(wo);
    for (int i = 0; i < NBUF; i++) waveOutUnprepareHeader(wo, &hdr[i], sizeof(WAVEHDR));
    waveOutClose(wo);
    return true;
}

void audioThread() {
    // the mixer must never starve behind the physics / render threads
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HANDLE ev = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    for (;;) {
        runDevice(ev);
        Sleep(500);
    }
}

// distance at which a sound is at half volume: loud events carry much further
float refDist(int id) {
    switch (id) {
        case SND_EXPLODE: return 320.f;
        case SND_CRASH: return 170.f;
        case SND_SHOT: case SND_SHOTGUN: return 220.f;
        case SND_METAL: return 140.f;
        case SND_GLASS: case SND_WOOD: case SND_HAMMER: return 100.f;
        default: return 70.f;
    }
}

// is the straight line from the listener to the sound blocked by solid voxels?
float occlusion(V3 p) {
    if (!W) return 0.f;
    V3 d = p - s_lp;
    float L = length(d);
    if (L < 3.f) return 0.f;
    int steps = std::min(160, (int)(L / 2.f));
    int hits = 0;
    for (int i = 1; i < steps; i++) {
        V3 q = s_lp + d * ((float)i / steps);
        if (W->get((int)std::floor(q.x), (int)std::floor(q.y), (int)std::floor(q.z))) hits++;
    }
    return std::min(1.f, hits / 6.f);  // a thick wall muffles fully
}

void gains(int id, V3 p, float vol, float& gl, float& gr) {
    V3 d = p - s_lp;
    float dist = length(d);
    float rd = refDist(id);
    float att = vol / (1.f + (dist / rd) * (dist / rd));
    V3 right = normalize(cross(s_lf, V3(0, 1, 0)));
    float pan = dist > 1e-3f ? dot(d, right) / dist : 0.f;  // -1 left .. 1 right
    gl = att * std::sqrt(0.5f * (1.f - pan * 0.8f));
    gr = att * std::sqrt(0.5f * (1.f + pan * 0.8f));
}

unsigned s_serial = 0;
void start(int id, float gl, float gr, float pitch, float lpA = 1.f, double delay = 0) {
    // a NaN / infinite gain or pitch used to poison the mix buffer and silence everything
    if (!s_ok || id < 0 || id >= SND_COUNT || !std::isfinite(gl) || !std::isfinite(gr) || !std::isfinite(pitch)) return;
    gl = std::min(gl, 4.f);
    gr = std::min(gr, 4.f);
    pitch = std::max(0.05f, std::min(8.f, pitch));
    if (gl + gr < 0.003f) return;
    std::lock_guard<std::mutex> lk(s_m);
    // at most 6 copies of the same sound: a new one replaces the oldest copy, so a rubble
    // avalanche can never use up every voice and silence gunshots or explosions
    int same = 0;
    Voice* oldestSame = nullptr;
    Voice* freeV = nullptr;
    for (auto& v : s_v) {
        if (v.id < 0) { if (!freeV) freeV = &v; continue; }
        if (v.id == id) {
            same++;
            if (!oldestSame || v.serial < oldestSame->serial) oldestSame = &v;
        }
    }
    Voice* best = same >= 6 ? oldestSame : freeV;
    if (!best) {  // all busy: replace the voice that matters least (quiet and nearly finished)
        float bestScore = 1e9f;
        for (auto& v : s_v) {
            const auto& b = s_snd[v.id];
            float left = b.empty() ? 0.f : 1.f - (float)(v.pos / b.size());
            float score = (v.gl + v.gr) * left;
            if (score < bestScore) { bestScore = score; best = &v; }
        }
    }
    best->id = id;
    best->var = (int)((s_serial * 2654435761u >> 16) % NVAR);
    best->lpA = lpA;
    best->lpL = best->lpR = 0;
    best->serial = ++s_serial;
    best->pos = -delay;
    best->pitch = pitch;
    best->gl = gl;
    best->gr = gr;
    best->loop = false;
}
}  // namespace

namespace {
std::vector<float> s_defSnd[SND_COUNT];
std::vector<float> s_defVar[SND_COUNT][NVAR];
}
const char* soundName(int id) {
    static const char* N[SND_COUNT] = {"explode", "shot", "shotgun", "hammer", "crash", "glass", "step", "land",
        "rocket", "thunder", "splash", "click", "throw", "metal", "wood",
        "ricochet", "creak", "whoosh", "zap", "thunk", "sniper", "smg", "debris", "door",
        "loop_fire", "loop_engine", "loop_plane", "loop_rain", "loop_torch", "loop_flame", "loop_laser", "loop_wind", "loop_rotor"};
    return id >= 0 && id < SND_COUNT ? N[id] : "";
}
// a mod's recording replaces every take of a sound (mono, 44.1 kHz)
void audioSetSound(int id, const std::vector<float>& smp) {
    if (id < 0 || id >= SND_COUNT || smp.empty()) return;
    std::lock_guard<std::mutex> lk(s_m);
    for (auto& v : s_v)
        if (v.id == id) v.id = -1;
    s_snd[id] = smp;
    for (int k = 0; k < NVAR; k++) s_var[id][k] = smp;
}
void audioResetSounds() {
    std::lock_guard<std::mutex> lk(s_m);
    for (auto& v : s_v) v.id = -1;
    for (int id = 0; id < SND_COUNT; id++) {
        s_snd[id] = s_defSnd[id];
        for (int k = 0; k < NVAR; k++) s_var[id][k] = s_defVar[id][k];
    }
}

void audioInit() {
    if (s_ok) return;
    synthAll();
    for (int id = 0; id < SND_COUNT; id++) {
        s_defSnd[id] = s_snd[id];
        for (int k = 0; k < NVAR; k++) s_defVar[id][k] = s_var[id][k];
    }
    for (auto& l : s_loop) l.loop = true;
    s_ok = true;
    std::thread(audioThread).detach();
}

void audioSetListener(V3 pos, V3 fwd) {
    s_lp = pos;
    if (length(V3(fwd.x, 0, fwd.z)) > 1e-3f) s_lf = normalize(V3(fwd.x, 0, fwd.z));
}
void audioSetMaster(float v) { s_master = v; }

void play2D(int id, float vol, float pitch) { start(id, vol * 0.7071f, vol * 0.7071f, pitch); }
void playAt(int id, V3 p, float vol, float pitch) {
    float gl, gr;
    gains(id, p, vol, gl, gr);
    float dist = length(p - s_lp);
    float occ = occlusion(p);
    // air absorbs high frequencies with distance; walls do much more (and cost some volume)
    float fc = 16000.f / (1.f + dist / 120.f) * (1.f - occ * 0.85f);
    float lpA = 1.f - std::exp(-PI2 * std::max(300.f, fc) / RATE);
    gl *= 1.f - occ * 0.45f;
    gr *= 1.f - occ * 0.45f;
    double delay = dist > 40.f ? (dist - 40.f) / 3430.0 * RATE : 0.0;  // 343 m/s
    start(id, gl, gr, pitch * (0.97f + 0.06f * ((s_serial % 7) / 6.f)), lpA, delay);
}
void playImpact(unsigned char mat, V3 p, float vol, float pitch) {
    switch (soundClass(mat)) {
        case 3: playAt(SND_GLASS, p, vol, pitch * (mat == M_ICE ? 0.7f : 1.f)); break;
        case 2: playAt(SND_METAL, p, vol * 0.8f, pitch * (mat == M_HEAVYMETAL ? 0.7f : 1.f)); break;
        case 1: playAt(SND_WOOD, p, vol, pitch); break;
        case 4: playAt(SND_HAMMER, p, vol * 0.7f, pitch * 0.8f); break;
        default: playAt(vol > 0.5f ? SND_CRASH : SND_HAMMER, p, vol, pitch); break;
    }
}
void setLoop(int ch, int id, float vol, float pitch) {
    if (!s_ok || ch < 0 || ch >= LC_COUNT || id < 0 || id >= SND_COUNT) return;
    if (!std::isfinite(vol) || !std::isfinite(pitch)) return;
    vol = std::min(vol, 4.f);
    pitch = std::max(0.05f, std::min(8.f, pitch));
    std::lock_guard<std::mutex> lk(s_m);
    Voice& v = s_loop[ch];
    if (v.id != id && vol > 0) {
        v.id = id;
        v.pos = 0;
        s_loopTarget[ch][0] = s_loopTarget[ch][1] = 0;  // fade the new sound in, no click
    }
    v.pitch = pitch;
    v.gl = v.gr = std::max(0.f, vol) * 0.7071f;
}
void setLoopAt(int ch, int id, V3 p, float vol, float pitch) {
    float gl, gr;
    gains(id, p, vol, gl, gr);
    setLoop(ch, id, std::sqrt(gl * gl + gr * gr), pitch);
}
