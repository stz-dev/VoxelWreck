// Circuits: wire voxels carry power from levers and buttons to lamps and C4 charges.
// Power is recomputed by a flood fill over the wire voxels (26-connected, so diagonal steps
// along a staircase still conduct) a few times per second and whenever something changes.
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include "audio.h"
#include "game.h"

int g_circuitMode = CM_WIRE;
const char* CIRCUIT_NAMES[CM_COUNT] = {"Wire (hold LMB to draw)", "Lever", "Button", "Lamp", "Remove"};
std::vector<uint32_t> g_poweredCells;

namespace {
std::unordered_set<uint32_t> s_pow;
bool s_dirty = true;
float s_tick = 0, s_check = 0;
int s_lastWire[3] = {0, 0, 0};
bool s_haveLast = false;
const int MAX_DEVICES = 300;
const size_t MAX_WIRE = 40000;

inline bool isWire(int x, int y, int z) { return World::inside(x, y, z) && W->mat[World::idx(x, y, z)] == M_WIRE; }
bool sourceOn(const DeviceDef& d) { return (d.type == DEV_LEVER && d.on) || (d.type == DEV_BUTTON && d.timer > 0); }

void recompute() {
    s_pow.clear();
    std::vector<uint32_t> q;
    auto seed = [&](int x, int y, int z) {
        if (!isWire(x, y, z)) return;
        uint32_t k = (uint32_t)World::idx(x, y, z);
        if (s_pow.insert(k).second) q.push_back(k);
    };
    for (auto& d : W->devices)
        if (sourceOn(d))
            for (int dy = -2; dy <= 2; dy++)
                for (int dz = -2; dz <= 2; dz++)
                    for (int dx = -2; dx <= 2; dx++) seed(d.x + dx, d.y + dy, d.z + dz);
    for (size_t h = 0; h < q.size() && s_pow.size() < MAX_WIRE; h++) {
        int i = (int)q[h];
        int x = i % WX, z = (i / WX) % WZ, y = i / (WX * WZ);
        for (int dy = -1; dy <= 1; dy++)
            for (int dz = -1; dz <= 1; dz++)
                for (int dx = -1; dx <= 1; dx++)
                    if (dx | dy | dz) seed(x + dx, y + dy, z + dz);
    }
    g_poweredCells = q;
}

// the empty cell in front of the surface hit by the ray, and the solid cell behind it
bool targetCells(V3 eye, V3 dir, int out[3], int sup[3], bool worldOnly = true) {
    RayHit h;
    if (!raycastAll(eye, dir, 40.f, h)) return false;
    if (worldOnly && h.bodyId) {
        message("Circuits only go on fixed blocks (not on loose objects)");
        return false;
    }
    V3 a = h.pos - dir * 0.3f, b = h.pos + dir * 0.3f;
    out[0] = (int)std::floor(a.x); out[1] = (int)std::floor(a.y); out[2] = (int)std::floor(a.z);
    sup[0] = (int)std::floor(b.x); sup[1] = (int)std::floor(b.y); sup[2] = (int)std::floor(b.z);
    return World::inside(out[0], out[1], out[2]);
}
}  // namespace

V3 deviceCenter(const DeviceDef& d) { return V3(d.x + 0.5f, d.y + 0.5f, d.z + 0.5f); }

void powerDirty() { s_dirty = true; }

void powerReset() {
    s_pow.clear();
    g_poweredCells.clear();
    s_dirty = true;
    s_haveLast = false;
    for (auto& d : W->devices) {
        d.timer = 0;
        d.powered = 0;
        if (d.type == DEV_BUTTON) d.on = 0;
    }
}

bool poweredNear(V3 p, int reach) {
    int cx = (int)std::floor(p.x), cy = (int)std::floor(p.y), cz = (int)std::floor(p.z);
    for (auto& d : W->devices)
        if (sourceOn(d) && std::abs(d.x - cx) <= reach + 1 && std::abs(d.y - cy) <= reach + 1 && std::abs(d.z - cz) <= reach + 1) return true;
    if (s_pow.empty()) return false;
    for (int dy = -reach; dy <= reach; dy++)
        for (int dz = -reach; dz <= reach; dz++)
            for (int dx = -reach; dx <= reach; dx++) {
                int x = cx + dx, y = cy + dy, z = cz + dz;
                if (World::inside(x, y, z) && s_pow.count((uint32_t)World::idx(x, y, z))) return true;
            }
    return false;
}

void powerUpdate(float dt) {
    for (auto& d : W->devices)
        if (d.type == DEV_BUTTON && d.timer > 0) {
            d.timer -= dt;
            if (d.timer <= 0) {
                d.timer = 0;
                d.on = 0;
                s_dirty = true;
                playAt(SND_CLICK, deviceCenter(d), 0.4f, 0.7f);
            }
        }
    // a device whose cell got filled or whose mounting block is gone falls off
    s_check -= dt;
    if (s_check <= 0) {
        s_check = 0.4f;
        size_t n0 = W->devices.size();
        W->devices.erase(std::remove_if(W->devices.begin(), W->devices.end(),
                                        [](const DeviceDef& d) {
                                            return W->get(d.x, d.y, d.z) != M_AIR || W->get(d.x + d.sx, d.y + d.sy, d.z + d.sz) == M_AIR;
                                        }),
                         W->devices.end());
        if (W->devices.size() != n0) s_dirty = true;
        s_dirty = s_dirty || !s_pow.empty();  // wires may have been cut by explosions
    }
    s_tick -= dt;
    if (s_dirty && s_tick <= 0) {
        s_tick = 0.08f;
        s_dirty = false;
        recompute();
    }
    // consumers
    for (auto& d : W->devices) {
        if (d.type != DEV_LAMP) continue;
        uint8_t p = poweredNear(deviceCenter(d), 2) ? 1 : 0;
        if (p != d.powered) {
            d.powered = p;
            d.on = p;
            playAt(SND_CLICK, deviceCenter(d), 0.25f, p ? 1.6f : 1.2f);
        }
    }
    int k = 0;
    for (auto& ch : g_charges)
        if (!ch.armed && poweredNear(ch.p, 2)) {
            ch.armed = true;
            ch.fuse = 0.05f + 0.04f * k++;
        }
}

int devicePick(V3 eye, V3 dir, float maxT) {
    int best = -1;
    float bt = maxT;
    for (size_t i = 0; i < W->devices.size(); i++) {
        V3 c = deviceCenter(W->devices[i]);
        float t = dot(c - eye, dir);
        if (t < 0 || t > bt) continue;
        if (length(eye + dir * t - c) < 1.6f) {
            bt = t;
            best = (int)i;
        }
    }
    return best;
}

void deviceUse(int i) {
    DeviceDef& d = W->devices[i];
    if (d.type == DEV_LEVER) {
        d.on = !d.on;
        playAt(SND_CLICK, deviceCenter(d), 0.8f, d.on ? 1.3f : 0.9f);
        message(d.on ? "Lever ON" : "Lever OFF");
    } else if (d.type == DEV_BUTTON) {
        d.on = 1;
        d.timer = 1.0f;
        playAt(SND_CLICK, deviceCenter(d), 0.8f, 1.5f);
    } else {
        message(d.on ? "Lamp: powered" : "Lamp: connect it to a lever or button with wire");
        return;
    }
    s_dirty = true;
    s_tick = 0;
}

bool devicePlace(int type, V3 eye, V3 dir) {
    int c[3], s[3];
    if (!targetCells(eye, dir, c, s)) return false;
    if (W->get(c[0], c[1], c[2]) != M_AIR) return false;
    if ((int)W->devices.size() >= MAX_DEVICES) {
        message("Too many circuit parts");
        return false;
    }
    for (auto& d : W->devices)
        if (d.x == c[0] && d.y == c[1] && d.z == c[2]) return false;
    int sx = s[0] - c[0], sy = s[1] - c[1], sz = s[2] - c[2];
    if (std::abs(sx) + std::abs(sy) + std::abs(sz) != 1) {  // diagonal hit: mount along the main axis of the view
        sx = sy = sz = 0;
        if (std::fabs(dir.y) >= std::fabs(dir.x) && std::fabs(dir.y) >= std::fabs(dir.z)) sy = dir.y > 0 ? 1 : -1;
        else if (std::fabs(dir.x) >= std::fabs(dir.z)) sx = dir.x > 0 ? 1 : -1;
        else sz = dir.z > 0 ? 1 : -1;
    }
    if (W->get(c[0] + sx, c[1] + sy, c[2] + sz) == M_AIR) return false;
    DeviceDef d;
    d.x = (int16_t)c[0]; d.y = (int16_t)c[1]; d.z = (int16_t)c[2];
    d.sx = (int8_t)sx; d.sy = (int8_t)sy; d.sz = (int8_t)sz;
    d.type = (uint8_t)type;
    W->devices.push_back(d);
    playAt(SND_CLICK, deviceCenter(d), 0.7f, 1.1f);
    s_dirty = true;
    return true;
}

static void setWire(int x, int y, int z) {
    if (!World::inside(x, y, z) || W->get(x, y, z) != M_AIR || (g_cellBlocked && g_cellBlocked(x, y, z))) return;
    for (auto& d : W->devices)
        if (d.x == x && d.y == y && d.z == z) return;
    W->setRaw(x, y, z, M_WIRE, makeShade((int)(hash3(x, y, z) % 4), 32));
    W->markDirtyBox(x - 1, y - 1, z - 1, x + 1, y + 1, z + 1);
}

void wirePaint(V3 eye, V3 dir, bool held) {
    if (!held) {
        s_haveLast = false;
        return;
    }
    int c[3], s[3];
    if (!targetCells(eye, dir, c, s)) return;
    if (W->get(s[0], s[1], s[2]) == M_WIRE) return;  // aiming at the wire itself
    // fill the gap from the last painted cell so a fast stroke stays connected
    if (s_haveLast) {
        int dx = c[0] - s_lastWire[0], dy = c[1] - s_lastWire[1], dz = c[2] - s_lastWire[2];
        int n = std::max(std::abs(dx), std::max(std::abs(dy), std::abs(dz)));
        if (n > 1 && n <= 10)
            for (int i = 1; i < n; i++)
                setWire(s_lastWire[0] + (int)std::lround(dx * i / (float)n), s_lastWire[1] + (int)std::lround(dy * i / (float)n),
                        s_lastWire[2] + (int)std::lround(dz * i / (float)n));
    }
    setWire(c[0], c[1], c[2]);
    s_lastWire[0] = c[0]; s_lastWire[1] = c[1]; s_lastWire[2] = c[2];
    s_haveLast = true;
    s_dirty = true;
}

bool circuitRemove(V3 eye, V3 dir) {
    int di = devicePick(eye, dir, 40.f);
    RayHit h;
    bool hit = raycastAll(eye, dir, 40.f, h);
    if (di >= 0 && (!hit || length(deviceCenter(W->devices[di]) - eye) <= h.t + 1.5f)) {
        W->devices.erase(W->devices.begin() + di);
        s_dirty = true;
        return true;
    }
    if (hit && !h.bodyId) {
        V3 b = h.pos + dir * 0.3f;
        int x = (int)std::floor(b.x), y = (int)std::floor(b.y), z = (int)std::floor(b.z);
        if (W->get(x, y, z) == M_WIRE) {
            W->setRaw(x, y, z, M_AIR, SHADE_DEF);
            W->markDirtyBox(x - 1, y - 1, z - 1, x + 1, y + 1, z + 1);
            s_dirty = true;
            return true;
        }
    }
    return false;
}
