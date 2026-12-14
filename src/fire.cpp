// Fire: flammable voxels catch fire, spread it to their neighbours (mostly upward),
// glow, smoke and finally burn away (wood leaves charcoal). Burnt-out supports
// trigger the structural check, so a burning house really collapses.
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include "enemy.h"
#include "physics.h"

namespace {
struct Burn {
    int wi;
    float t, tick;
};
std::vector<Burn> s_burn;
const size_t MAX_BURN = 7000;

bool canBurn(int wi, uint8_t m) {
    if (g_mats[m].flammable <= 0.f) return false;
    int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
    return !(y < W->waterH[z * WX + x]);  // under water
}

void markTex(int wi) {
    int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
    W->texDirty[((y / CS) * NCZ + z / CS) * NCX + x / CS] = 1;
}

bool ignite(int wi) {
    uint8_t m = W->mat[wi];
    if (!m || W->heat.get(wi) || !canBurn(wi, m) || s_burn.size() >= MAX_BURN) return false;
    W->heat.set(wi, 60);
    s_burn.push_back(Burn{wi, 0.f, frnd() * 0.3f});
    markTex(wi);
    return true;
}
}  // namespace

int fireCount() { return (int)s_burn.size(); }

// burnt-out voxels, grouped per 32^3 chunk; a few chunks are remeshed and re-checked per frame
// (one box over two far apart fires used to re-check everything between them every frame)
struct Box { int x0, y0, z0, x1, y1, z1; };
static std::unordered_map<int, Box> s_pend;
static void flushBurnt() {
    int budget = 6;
    for (auto it = s_pend.begin(); it != s_pend.end() && budget > 0; budget--) {
        const Box& bb = it->second;
        W->markDirtyBox(bb.x0 - 1, bb.y0 - 1, bb.z0 - 1, bb.x1 + 1, bb.y1 + 1, bb.z1 + 1);
        detachRegion(bb.x0 - 1, bb.y0 - 1, bb.z0 - 1, bb.x1 + 1, bb.y1 + 1, bb.z1 + 1);
        structQueue(bb.x0, bb.y0, bb.z0, bb.x1, bb.y1, bb.z1, 0.5f);
        it = s_pend.erase(it);
    }
}

int igniteSphere(V3 c, float r, float chance) {
    int n = 0;
    for (int y = (int)std::floor(c.y - r); y <= (int)std::floor(c.y + r); y++)
        for (int z = (int)std::floor(c.z - r); z <= (int)std::floor(c.z + r); z++)
            for (int x = (int)std::floor(c.x - r); x <= (int)std::floor(c.x + r); x++) {
                if (!World::inside(x, y, z)) continue;
                V3 d(x + .5f - c.x, y + .5f - c.y, z + .5f - c.z);
                if (dot(d, d) > r * r) continue;
                int wi = World::idx(x, y, z);
                uint8_t m = W->mat[wi];
                if (!m || frnd() > chance * std::min(1.f, g_mats[m].flammable * 1.5f)) continue;
                if (ignite(wi)) n++;
            }
    return n;
}

int extinguishSphere(V3 c, float r) {
    int n = 0;
    for (auto& b : s_burn) {
        int x = b.wi % WX, z = (b.wi / WX) % WZ, y = b.wi / (WX * WZ);
        V3 d(x + .5f - c.x, y + .5f - c.y, z + .5f - c.z);
        if (dot(d, d) > r * r) continue;
        W->heat.set(b.wi, 0);
        markTex(b.wi);
        b.t = -1e9f;  // removed below
        n++;
        if (frnd() < 0.3f) spawnEffect(V3(x + .5f, y + .5f, z + .5f), V3(frnd2(), 4 + frnd() * 4, frnd2()), 1.5f, 1.5f, 200, 200, 205, 1);
    }
    s_burn.erase(std::remove_if(s_burn.begin(), s_burn.end(), [](const Burn& b) { return b.t < -1e8f; }), s_burn.end());
    return n;
}

float g_fireProf[3];
void fireUpdate(float dt, float rain) {
    double ft0 = profNow();
    flushBurnt();
    double ft1 = profNow();
    g_fireProf[0] = std::max(g_fireProf[0], (float)(ft1 - ft0));
    static std::vector<int> burntOut;
    burntOut.clear();
    size_t n = s_burn.size();
    // visual budget: a few flames per frame spread over all burning voxels
    float fxProb = std::min(1.f, 220.f / std::max<size_t>(1, n)) * std::min(1.f, dt * 30.f);
    for (size_t i = 0; i < n; i++) {
        Burn& b = s_burn[i];
        uint8_t m = W->mat[b.wi];
        if (!m) {  // destroyed by something else
            W->heat.set(b.wi, 0);
            b.t = -1e9f;
            continue;
        }
        const MaterialInfo& mi = g_mats[m];
        b.t += dt * (1.f + rain * 0.6f);
        int x = b.wi % WX, z = (b.wi / WX) % WZ, y = b.wi / (WX * WZ);
        V3 p(x + .5f, y + .5f, z + .5f);
        float life = b.t / mi.burnTime;  // 0..1
        if (frnd() < fxProb) {
            float s = 1.2f + frnd() * 1.6f;
            spawnEffect(p + V3(frnd2() * 0.5f, 0.6f, frnd2() * 0.5f), V3(frnd2() * 2, 5 + frnd() * 6, frnd2() * 2), 0.35f + frnd() * 0.4f, s, 255,
                        (uint8_t)(120 + frnd() * 100), 40, 2);
            if (frnd() < 0.35f)
                spawnEffect(p + V3(0, 2.5f, 0), V3(frnd2() * 2, 6 + frnd() * 5, frnd2() * 2), 3.f + frnd() * 3.f, 2.f + frnd() * 2.f, 50, 48, 46, 1);
        }
        b.tick -= dt;
        if (b.tick <= 0) {
            b.tick = 0.3f + frnd() * 0.15f;
            // water puts it out at once; rain puts out what is under the open sky
            bool out = y < W->waterH[z * WX + x];
            if (!out && rain > 0.15f && frnd() < rain * 0.22f) {
                bool open = true;
                for (int yy = y + 1; yy < std::min(WY, y + 40) && open; yy++)
                    if (W->mat[World::idx(x, yy, z)]) open = false;
                out = open;
            }
            if (out) {
                W->heat.set(b.wi, 0);
                markTex(b.wi);
                b.t = -1e9f;
                if (frnd() < 0.5f) spawnEffect(p + V3(0, 1, 0), V3(frnd2(), 4 + frnd() * 4, frnd2()), 1.5f, 1.4f, 200, 200, 205, 1);
                continue;
            }
            uint8_t h = (uint8_t)std::min(255.f, 90.f + 165.f * std::sin(std::min(1.f, life) * 3.14159f) + frnd() * 30.f);
            if (h != W->heat.get(b.wi)) {
                W->heat.set(b.wi, std::max<uint8_t>(h, 40));
                markTex(b.wi);
            }
            // spread: flames climb, so neighbours above are much more likely to catch
            for (int k = 0; k < 3; k++) {
                int dx = (int)(frnd() * 3) - 1, dz = (int)(frnd() * 3) - 1;
                int dy = frnd() < 0.55f ? 1 + (frnd() < 0.4f) : (int)(frnd() * 2) - 1;
                int nx = x + dx, ny = y + dy, nz = z + dz;
                if (!World::inside(nx, ny, nz)) continue;
                int ni = World::idx(nx, ny, nz);
                uint8_t nm = W->mat[ni];
                if (!nm || W->heat.get(ni)) continue;
                if (frnd() < g_mats[nm].flammable * 0.45f * (1.f - rain * 0.75f)) ignite(ni);
            }
        }
        if (life >= 1.f) {
            burntOut.push_back(b.wi);
            b.t = -1e9f;
        }
    }
    s_burn.erase(std::remove_if(s_burn.begin(), s_burn.end(), [](const Burn& b) { return b.t < -1e8f; }), s_burn.end());
    g_fireProf[1] = std::max(g_fireProf[1], (float)(profNow() - ft1));
    if (burntOut.empty()) return;
    // burnt-out voxels are grouped per 32^3 chunk: one bounding box over two far apart fires
    // used to remesh, re-check and re-analyse everything between them every frame
    for (int wi : burntOut) {
        int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
        uint8_t m = W->mat[wi];
        W->heat.set(wi, 0);
        repairLog(wi, m, W->shade[wi]);
        if (m == M_WOOD && frnd() < 0.45f) {
            W->mat[wi] = M_CHAR;
            W->shade[wi] = makeShade((int)(frnd() * 3), 26 + (int)(frnd() * 12));
        } else {
            W->mat[wi] = 0;
            if (frnd() < 0.25f) spawnEffect(V3(x + .5f, y + .5f, z + .5f), V3(frnd2(), 3, frnd2()), 0.6f, 0.25f, 255, 150, 60, 3);
        }
        int key = ((y / CS) * NCZ + z / CS) * NCX + x / CS;
        auto it = s_pend.find(key);
        if (it == s_pend.end()) s_pend[key] = Box{x, y, z, x, y, z};
        else {
            Box& bb = it->second;
            bb.x0 = std::min(bb.x0, x); bb.y0 = std::min(bb.y0, y); bb.z0 = std::min(bb.z0, z);
            bb.x1 = std::max(bb.x1, x); bb.y1 = std::max(bb.y1, y); bb.z1 = std::max(bb.z1, z);
        }
    }
    g_destroyed += (long long)burntOut.size();
}

// Fire lights: burning voxels are clustered on a coarse grid; the biggest clusters become
// point lights at their centroid (stable positions, brightness from the size of the blaze).
int fireLights(V3* out, float* strength, int maxN) {
    struct Acc { V3 sum; int n; };
    static std::unordered_map<int, Acc> cells;
    cells.clear();
    for (auto& b : s_burn) {
        int x = b.wi % WX, z = (b.wi / WX) % WZ, y = b.wi / (WX * WZ);
        int key = ((y / 16) * 128 + z / 16) * 128 + x / 16;
        Acc& a = cells[key];
        a.sum += V3(x + .5f, y + 1.5f, z + .5f);
        a.n++;
    }
    std::vector<std::pair<int, V3>> list;
    list.reserve(cells.size());
    for (auto& kv : cells) list.push_back({kv.second.n, kv.second.sum / (float)kv.second.n});
    int n = std::min<int>(maxN, (int)list.size());
    std::partial_sort(list.begin(), list.begin() + n, list.end(), [](const std::pair<int, V3>& a, const std::pair<int, V3>& b) { return a.first > b.first; });
    for (int i = 0; i < n; i++) {
        out[i] = list[i].second;
        strength[i] = std::min(4.f, 0.5f + std::sqrt((float)list[i].first) * 0.3f);
    }
    return n;
}

void fireReset() {
    s_burn.clear();
    s_pend.clear();
}
