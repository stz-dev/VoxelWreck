// Poured liquids: water and fuel in single voxel cells holding 1..8 parts, flowing like in Minecraft
// but with the amount conserved: a cell falls first, then spreads to lower neighbours and runs toward
// nearby drops; thin puddles stop spreading and slowly evaporate / soak in. Fuel floats on water,
// catches fire from burning voxels and spreads the flames along the puddle; water puts fires out.
// The big lakes are a separate, static system (World::waterH).
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include "physics.h"

namespace {
struct Cell {
    uint8_t amt;   // 1..8
    uint8_t type;  // LQ_WATER / LQ_FUEL
    uint8_t burn;  // >0: burning fuel, counts the remaining burn steps of one part
    uint8_t still; // ticks without change (stops evaporation from starting while it still flows)
};
std::unordered_map<int, Cell> s_cells;
std::vector<int> s_keys;
const size_t MAX_CELLS = 60000;
const uint8_t BURN_STEPS = 14;  // steps (1/12 s) one part of fuel burns: a full cell burns ~10 s
float s_acc = 0.f;
uint32_t s_tick = 0;
bool s_changed = false;

inline bool solidAt(int x, int y, int z) {
    if (!World::inside(x, y, z)) return true;
    return W->mat[World::idx(x, y, z)] != 0;
}
inline bool lakeAt(int x, int y, int z) { return y < W->waterH[z * WX + x]; }
inline Cell* cellAt(int wi) {
    auto it = s_cells.find(wi);
    return it == s_cells.end() ? nullptr : &it->second;
}
// how much of `type` the cell at (x,y,z) can still take
int room(int x, int y, int z, int type) {
    if (solidAt(x, y, z)) return 0;
    if (lakeAt(x, y, z)) return type == LQ_WATER ? 8 : 0;  // water joins the lake, fuel floats on it
    Cell* c = cellAt(World::idx(x, y, z));
    if (!c) return 8;
    if (c->type != type) return 0;
    return 8 - c->amt;
}
void put(int x, int y, int z, int type, int n, uint8_t burn) {
    if (n <= 0) return;
    if (lakeAt(x, y, z)) return;  // merged into the lake
    int wi = World::idx(x, y, z);
    Cell* c = cellAt(wi);
    if (!c) {
        if (s_cells.size() >= MAX_CELLS) return;
        s_cells[wi] = Cell{(uint8_t)std::min(8, n), (uint8_t)type, burn, 0};
    } else {
        c->amt = (uint8_t)std::min(8, c->amt + n);
        c->still = 0;
        if (burn && !c->burn) c->burn = burn;
    }
    s_changed = true;
}
const int DX[4] = {1, -1, 0, 0}, DZ[4] = {0, 0, 1, -1};

// direction (0..3) toward the nearest drop within 4 cells over flat floor, -1 if none (Minecraft's flow search)
int dropDir(int x, int y, int z, int type) {
    int best = -1, bestD = 5;
    for (int d = 0; d < 4; d++) {
        for (int k = 1; k < bestD; k++) {
            int nx = x + DX[d] * k, nz = z + DZ[d] * k;
            if (solidAt(nx, y, nz)) break;
            if (room(nx, y - 1, nz, type) > 0 && !solidAt(nx, y - 1, nz)) {
                best = d;
                bestD = k;
                break;
            }
        }
    }
    return best;
}

int s_burning = 0;  // burning cells in the last step (keeps the flame particles within a budget)
void step() {
    int burningNow = 0;
    float fxProb = std::min(1.f, 14.f / std::max(1, s_burning));
    s_keys.clear();
    s_keys.reserve(s_cells.size());
    for (auto& kv : s_cells) s_keys.push_back(kv.first);
    std::sort(s_keys.begin(), s_keys.end());  // bottom layers first: a falling column moves in one pass
    s_tick++;
    for (int wi : s_keys) {
        auto it = s_cells.find(wi);
        if (it == s_cells.end()) continue;
        Cell& c = it->second;
        int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
        if (W->mat[wi]) {  // something was built here: the liquid is pushed up
            Cell cc = c;
            s_cells.erase(it);
            if (y + 1 < WY && !solidAt(x, y + 1, z)) put(x, y + 1, z, cc.type, cc.amt, cc.burn);
            s_changed = true;
            continue;
        }
        int before = c.amt;
        // fuel lying on top of water sinks no further; water under fuel swaps places (fuel floats)
        if (c.type == LQ_WATER && y + 1 < WY) {
            if (Cell* up = cellAt(World::idx(x, y + 1, z)))
                if (up->type == LQ_FUEL) std::swap(c, *up);
        }
        int type = c.type;
        // 1. fall
        if (y > 0) {
            int r = room(x, y - 1, z, type);
            if (r > 0) {
                int n = std::min<int>(r, c.amt);
                put(x, y - 1, z, type, n, c.burn);
                c.amt -= (uint8_t)n;
            }
        }
        // 2. spread sideways: toward a drop nearby, else even out with lower neighbours
        if (c.amt > 0) {
            bool supported = y == 0 || solidAt(x, y - 1, z) || room(x, y - 1, z, type) == 0;
            if (supported) {
                int d = c.amt > 1 || s_tick % 4 == 0 ? dropDir(x, y, z, type) : -1;
                if (d >= 0) {
                    int nx = x + DX[d], nz = z + DZ[d];
                    int r = room(nx, y, nz, type);
                    int n = std::min<int>(r, std::max(1, (int)c.amt / 2 + (c.amt == 1)));
                    if (n > 0) {
                        put(nx, y, nz, type, n, c.burn);
                        c.amt -= (uint8_t)n;
                    }
                } else if (c.amt > 1) {
                    int o = (int)(s_tick + wi) & 3;
                    for (int k = 0; k < 4 && c.amt > 1; k++) {
                        int dd = (o + k) & 3;
                        int nx = x + DX[dd], nz = z + DZ[dd];
                        if (solidAt(nx, y, nz)) continue;
                        Cell* nb = cellAt(World::idx(nx, y, nz));
                        int na = nb ? nb->amt : 0;
                        if (nb && nb->type != type) continue;
                        if (lakeAt(nx, y, nz)) {
                            if (type == LQ_WATER) { c.amt--; s_changed = true; }
                            continue;
                        }
                        if (na + 1 < c.amt) {
                            put(nx, y, nz, type, 1, c.burn);
                            c.amt--;
                        }
                    }
                }
            }
        }
        // 3. burning fuel: uses itself up, spreads the fire to the puddle and to what stands in it
        if (c.amt > 0 && c.type == LQ_FUEL) {
            if (!c.burn) {  // catches fire from a burning voxel next to it
                for (int k = 0; k < 6 && !c.burn; k++) {
                    int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3), nz = z + (k == 4) - (k == 5);
                    if (World::inside(nx, ny, nz) && W->heat.get(World::idx(nx, ny, nz)) > 30) c.burn = BURN_STEPS;
                    else if (Cell* nb = World::inside(nx, ny, nz) ? cellAt(World::idx(nx, ny, nz)) : nullptr)
                        if (nb->burn && frnd() < 0.6f) c.burn = BURN_STEPS;
                }
            } else {
                if (--c.burn == 0) {
                    c.amt--;
                    c.burn = c.amt ? BURN_STEPS : 0;
                }
                // set fire to the floor / walls next to it
                if (frnd() < 0.25f) {
                    int k = (int)(frnd() * 6);
                    int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3), nz = z + (k == 4) - (k == 5);
                    if (World::inside(nx, ny, nz) && W->mat[World::idx(nx, ny, nz)]) igniteSphere(V3(nx + .5f, ny + .5f, nz + .5f), 0.8f, 0.7f);
                }
                burningNow++;
                if (frnd() < 0.5f * fxProb)
                    spawnEffect(V3(x + frnd(), y + c.amt / 8.f, z + frnd()), V3(frnd2() * 1.5f, 6 + frnd() * 6, frnd2() * 1.5f), 0.35f + frnd() * 0.35f,
                                1.4f + frnd() * 1.4f, 255, (uint8_t)(120 + frnd() * 90), 30, 2);
                if (frnd() < 0.08f * fxProb)
                    spawnEffect(V3(x + .5f, y + 3.f, z + .5f), V3(frnd2() * 2, 6 + frnd() * 4, frnd2() * 2), 3.f + frnd() * 2.f, 2.5f, 30, 28, 26, 1);
                s_changed = true;
            }
        }
        // 4. water puts out the fire around it
        if (c.amt > 0 && c.type == LQ_WATER && (s_tick + wi) % 3 == 0) {
            for (int k = 0; k < 6; k++) {
                int nx = x + (k == 0) - (k == 1), ny = y + (k == 2) - (k == 3), nz = z + (k == 4) - (k == 5);
                if (!World::inside(nx, ny, nz)) continue;
                int ni = World::idx(nx, ny, nz);
                if (W->heat.get(ni)) extinguishSphere(V3(nx + .5f, ny + .5f, nz + .5f), 1.2f);
                if (Cell* nb = cellAt(ni))
                    if (nb->burn) nb->burn = 0;
            }
        }
        // 5. thin, settled puddles dry up / soak into the ground (keeps the cell count bounded)
        if (c.amt == before) c.still = (uint8_t)std::min(255, c.still + 1);
        else c.still = 0, s_changed = true;
        if (c.amt == 1 && c.still > 40 && frnd() < (c.type == LQ_WATER ? 0.004f : 0.002f)) c.amt = 0;
        if (c.amt == 0) {
            s_cells.erase(wi);
            s_changed = true;
        }
    }
    s_burning = burningNow;
}
}  // namespace

int liquidAdd(int x, int y, int z, int type, int amount, bool burning) {
    int added = 0;
    for (int yy = y; yy < WY && amount > 0 && yy < y + 6; yy++) {  // overflow stacks up
        int r = room(x, yy, z, type);
        if (r <= 0) {
            if (solidAt(x, yy, z)) continue;
            break;
        }
        int n = std::min(r, amount);
        put(x, yy, z, type, n, burning ? BURN_STEPS : 0);
        amount -= n;
        added += n;
    }
    return added;
}

int liquidAt(int x, int y, int z, int* type) {
    if (!World::inside(x, y, z)) return 0;
    Cell* c = cellAt(World::idx(x, y, z));
    if (!c) return 0;
    if (type) *type = c->type;
    return c->amt;
}

int liquidTake(V3 p, float r, int type, int maxAmount) {
    int got = 0;
    for (int y = (int)(p.y - r); y <= (int)(p.y + r) && got < maxAmount; y++)
        for (int z = (int)(p.z - r); z <= (int)(p.z + r) && got < maxAmount; z++)
            for (int x = (int)(p.x - r); x <= (int)(p.x + r) && got < maxAmount; x++) {
                if (!World::inside(x, y, z)) continue;
                int wi = World::idx(x, y, z);
                Cell* c = cellAt(wi);
                if (!c || c->type != type || c->burn) continue;
                int n = std::min<int>(c->amt, maxAmount - got);
                c->amt -= (uint8_t)n;
                got += n;
                if (!c->amt) s_cells.erase(wi);
                s_changed = true;
            }
    return got;
}

void igniteLiquid(V3 p, float r) {
    for (auto& kv : s_cells) {
        if (kv.second.type != LQ_FUEL || kv.second.burn) continue;
        int wi = kv.first;
        int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
        V3 d = V3(x + .5f, y + .5f, z + .5f) - p;
        if (dot(d, d) < r * r) kv.second.burn = BURN_STEPS;
    }
}

bool liquidBurningNear(V3 p, float r) {
    int x0 = (int)(p.x - r), x1 = (int)(p.x + r), z0 = (int)(p.z - r), z1 = (int)(p.z + r), y0 = (int)(p.y - r), y1 = (int)(p.y + r);
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (!World::inside(x, y, z)) continue;
                Cell* c = cellAt(World::idx(x, y, z));
                if (c && c->burn) return true;
            }
    return false;
}

void liquidUpdate(float dt) {
    if (s_cells.empty()) return;
    s_acc += dt;
    int n = 0;
    while (s_acc >= 1.f / 12.f && n < 2) {  // 12 steps per second, never more than 2 per frame
        s_acc -= 1.f / 12.f;
        step();
        n++;
    }
    if (s_acc > 0.5f) s_acc = 0;
}

int liquidCount() { return (int)s_cells.size(); }

void liquidReset() {
    s_cells.clear();
    s_changed = true;
}

bool liquidTakeChanged() {
    bool c = s_changed;
    s_changed = false;
    return c;
}

// surface mesh: x y z kind (1 fuel, 2 burning fuel, 3 poured water; 0 = the lakes) and the face normal
void liquidMesh(std::vector<float>& v) {
    v.clear();
    auto quad = [&](V3 a, V3 b, V3 c, V3 d, float kind, V3 n) {
        V3 q[6] = {a, b, c, a, c, d};
        for (auto& p : q) {
            float f[7] = {p.x, p.y, p.z, kind, n.x, n.y, n.z};
            v.insert(v.end(), f, f + 7);
        }
    };
    for (auto& kv : s_cells) {
        int wi = kv.first;
        const Cell& c = kv.second;
        int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
        float kind = c.type == LQ_WATER ? 3.f : c.burn ? 2.f : 1.f;
        Cell* above = y + 1 < WY ? cellAt(World::idx(x, y + 1, z)) : nullptr;
        float top = above ? y + 1.f : y + std::max(0.12f, c.amt / 8.f);
        float X0 = (float)x, X1 = x + 1.f, Z0 = (float)z, Z1 = z + 1.f, Y0 = (float)y;
        if (!above) quad(V3(X0, top, Z0), V3(X0, top, Z1), V3(X1, top, Z1), V3(X1, top, Z0), kind, V3(0, 1, 0));
        for (int d = 0; d < 4; d++) {
            int nx = x + DX[d], nz = z + DZ[d];
            if (solidAt(nx, y, nz)) continue;
            Cell* nb = cellAt(World::idx(nx, y, nz));
            float nt = nb ? (nb->amt / 8.f + y) : Y0;
            if (nb && nt >= top - 0.01f) continue;
            float lo = std::max(Y0, nt);
            if (d == 0) quad(V3(X1, lo, Z0), V3(X1, top, Z0), V3(X1, top, Z1), V3(X1, lo, Z1), kind, V3(1, 0, 0));
            if (d == 1) quad(V3(X0, lo, Z1), V3(X0, top, Z1), V3(X0, top, Z0), V3(X0, lo, Z0), kind, V3(-1, 0, 0));
            if (d == 2) quad(V3(X1, lo, Z1), V3(X1, top, Z1), V3(X0, top, Z1), V3(X0, lo, Z1), kind, V3(0, 0, 1));
            if (d == 3) quad(V3(X0, lo, Z0), V3(X0, top, Z0), V3(X1, top, Z0), V3(X1, lo, Z0), kind, V3(0, 0, -1));
        }
    }
}

// burning fuel as light sources (clustered like the voxel fires)
int liquidLights(V3* out, float* strength, int maxN) {
    struct Acc { V3 sum; int n; };
    std::unordered_map<int, Acc> cl;
    for (auto& kv : s_cells) {
        if (!kv.second.burn) continue;
        int wi = kv.first;
        int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
        Acc& a = cl[((y / 16) * 256 + z / 16) * 256 + x / 16];
        a.sum += V3(x + .5f, y + 2.f, z + .5f);
        a.n++;
    }
    int n = 0;
    for (auto& kv : cl) {
        if (n >= maxN) break;
        out[n] = kv.second.sum / (float)kv.second.n;
        strength[n] = std::min(3.5f, 0.6f + std::sqrt((float)kv.second.n) * 0.35f);
        n++;
    }
    return n;
}
