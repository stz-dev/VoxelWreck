// In-game map editor: free-flying camera, voxel brushes, prefabs, spawn markers,
// undo, and saving / loading maps (run-length encoded .vxm files).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include "game.h"

extern int g_levelGen;

V3 g_edCam(96.f, 70.f, 300.f);
float g_edYaw = 0.f, g_edPitch = -0.35f;

namespace {

enum EdTool {
    ED_CUBE, ED_SPHERE, ED_BOX, ED_ROOM, ED_LINE, ED_CYL, ED_PAINT, ED_FILL, ED_TERRAIN, ED_COPY,
    ED_PASTE, ED_SCATTER, ED_WATER, ED_PREFAB, ED_MARKER, ED_COUNT
};
const char* ED_TOOL_NAMES[ED_COUNT] = {"Cube", "Sphere", "Box", "Room", "Line", "Column", "Paint", "Fill",
                                       "Terrain", "Copy", "Paste", "Scatter", "Water", "Prefab", "Spawns"};
const char* ED_TOOL_HELP[ED_COUNT] = {
    "LMB place, RMB erase, wheel - size",
    "LMB place, RMB carve, wheel - radius",
    "LMB: corner A then corner B = fill, RMB: same = carve",
    "Hollow box with walls, floor and roof: corner A then B (wheel - wall thickness)",
    "LMB: start then end = solid line / beam (wheel - thickness), RMB: same = carve",
    "LMB: base centre, then a point at the top height (wheel - radius), RMB: carve",
    "LMB recolour voxels with the material, wheel - size",
    "LMB flood-fill the connected part of one material, RMB replace that material in a radius",
    "LMB raise ground, RMB lower ground (hold), wheel - radius",
    "Select a box (A then B) to copy, RMB = cut. Then use Paste",
    "LMB paste the clipboard, R rotate, M mirror",
    "LMB scatter trees, RMB scatter rocks, wheel - area",
    "LMB pour water up to the clicked height, RMB drain, wheel - size",
    "LMB place, [ ] choose prefab, R rotate",
    "LMB place, [ ] choose type, R rotate, RMB delete nearest",
};
enum Prefab { PF_TREE, PF_LAMP, PF_HOUSE, PF_HOUSE2, PF_HOUSE4, PF_TOWER, PF_SKYSCRAPER, PF_CONTAINER, PF_WATERTOWER, PF_HANGAR, PF_SOFA, PF_FACTORY, PF_FARM, PF_GASSTATION, PF_CRANE, PF_LIGHTHOUSE, PF_COUNT };
const char* PREFAB_NAMES[PF_COUNT] = {"Tree", "Street lamp", "House (1 floor)", "House (2 floors)", "Apartment block (4 floors)", "Concrete tower",
                                      "Skyscraper (7 floors)", "Shipping container", "Water tower", "Hangar", "Sofa",
                                   "Factory", "Farm (barn + silos)", "Gas station (refuel)", "Port crane", "Lighthouse"};
const int NMARK = VT_COUNT + 4;  // every vehicle type, the player spawn, then circuit parts
const char* markerName(int i) {
    static const char* DEV[3] = {"Lever", "Button", "Lamp (powered)"};
    return i < VT_COUNT ? VEHICLE_NAMES[i] : i == VT_COUNT ? "Player spawn" : DEV[std::min(2, i - VT_COUNT - 1)];
}
// prefabs: the built-in set pieces, then the MagicaVoxel models of the enabled mods
int prefabCount() { return PF_COUNT + (int)g_models.size(); }
const char* prefabName(int k) {
    static char buf[80];
    if (k < PF_COUNT) return PREFAB_NAMES[k];
    snprintf(buf, sizeof(buf), "Mod: %s", g_models[k - PF_COUNT].name.c_str());
    return buf;
}

// placeable materials in palette order
const uint8_t PALETTE[] = {M_CONCRETE, M_BRICK,  M_WOOD,   M_GLASS,  M_METAL,      M_PLASTER,     M_ROOF,  M_ASPHALT,
                           M_GRASS,    M_DIRT,   M_SAND,   M_LEAVES, M_LAMP,       M_RUBBER,      M_FABRIC, M_CHAR,
                           M_ROCK,     M_ICE,    M_PLASTIC, M_PAINT, M_HEAVYMETAL, M_HARDMETAL, M_HARDMASONRY, M_BEDROCK,
                           M_CUSTOM0, M_CUSTOM0 + 1, M_CUSTOM0 + 2, M_CUSTOM0 + 3, M_CUSTOM0 + 4, M_CUSTOM0 + 5, M_WIRE};
const int NPAL = sizeof(PALETTE);

int s_tool = ED_CUBE, s_matIdx = 0, s_size = 3, s_prefab = 0, s_marker = 0, s_rot = 0;
int s_color = -1;  // -1 = the material's own pattern, 0..3 = one fixed colour variant
bool s_boxStarted = false, s_boxErase = false;
int s_boxA[3];
bool s_palette = false;
bool s_haveTarget = false;
int s_hit[3], s_nrm[3];
char s_status[160] = "";
float s_statusT = 0;
bool s_mirror = false, s_inMirror = false;  // X symmetry
int s_mirrorX = 0;
bool s_air = false;  // place in mid-air at a fixed distance
float s_airDist = 40.f;
bool s_pasteMirror = false;

struct Clip {
    int sx = 0, sy = 0, sz = 0;
    std::vector<uint8_t> m, s;
    char name[64] = "";
};
Clip s_clip;

struct Change {
    int idx;
    uint8_t m, s;
};
struct Op {
    std::vector<Change> ch;
    std::vector<std::pair<int, uint8_t>> water;
    bool cars = false;
    std::vector<Spot> oldCars;
    V3 oldSpawn;
};
std::vector<Op> s_undo, s_redo;
Op* s_cur = nullptr;
int s_dx0, s_dy0, s_dz0, s_dx1, s_dy1, s_dz1;  // dirty box of the current op
bool s_lampTouched = false;

void status(const char* s) {
    snprintf(s_status, sizeof(s_status), "%s", s);
    s_statusT = 3.f;
}

void beginOp() {
    s_redo.clear();
    s_undo.emplace_back();
    if (s_undo.size() > 100) s_undo.erase(s_undo.begin());
    s_cur = &s_undo.back();
    s_dx0 = s_dy0 = s_dz0 = 1 << 30;
    s_dx1 = s_dy1 = s_dz1 = -(1 << 30);
    s_lampTouched = false;
}
void touch(int x, int y, int z) {
    s_dx0 = std::min(s_dx0, x); s_dy0 = std::min(s_dy0, y); s_dz0 = std::min(s_dz0, z);
    s_dx1 = std::max(s_dx1, x); s_dy1 = std::max(s_dy1, y); s_dz1 = std::max(s_dz1, z);
}
// shade < 0: chosen colour variant (or the material pattern); otherwise this exact shade
void setVoxS(int x, int y, int z, uint8_t m, int shade) {
    if (s_mirror && !s_inMirror) {
        int mx = 2 * s_mirrorX - x;
        if (mx != x) {
            s_inMirror = true;
            setVoxS(mx, y, z, m, shade);
            s_inMirror = false;
        }
    }
    if (!World::inside(x, y, z) || y == 0) return;  // keep the bedrock floor
    int i = World::idx(x, y, z);
    uint8_t om = W->mat[i];
    uint8_t ns = 0;
    bool fixed = m && (shade >= 0 || s_color >= 0);
    if (fixed) ns = shade >= 0 ? (uint8_t)shade : makeShade(s_color, 32 + (int)(hash3(x, y, z) % 9) - 4);
    if (om == m && (!fixed || W->shade[i] == ns)) return;
    if (s_cur) s_cur->ch.push_back(Change{i, om, W->shade[i]});
    if (om == M_LAMP || m == M_LAMP) s_lampTouched = true;
    W->put(x, y, z, m);
    if (fixed) W->shade[i] = ns;
    W->heat.set(i, 0);
    touch(x, y, z);
}
void setVox(int x, int y, int z, uint8_t m) { setVoxS(x, y, z, m, -1); }
void endOp() {
    if (!s_cur) return;
    if (s_dx1 >= s_dx0) W->markDirtyBox(s_dx0 - 1, s_dy0 - 1, s_dz0 - 1, s_dx1 + 1, s_dy1 + 1, s_dz1 + 1);
    if (s_lampTouched) {
        W->rebuildLamps();
        g_levelGen++;
    }
    if (s_cur->ch.empty() && s_cur->water.empty() && !s_cur->cars) s_undo.pop_back();
    s_cur = nullptr;
}
// applies an op backwards and records what it overwrote, so the result can be applied again (redo / undo)
void applyOp(Op& op, Op& inv) {
    s_dx0 = s_dy0 = s_dz0 = 1 << 30;
    s_dx1 = s_dy1 = s_dz1 = -(1 << 30);
    bool lamp = false;
    for (auto it = op.ch.rbegin(); it != op.ch.rend(); ++it) {
        inv.ch.push_back(Change{it->idx, W->mat[it->idx], W->shade[it->idx]});
        if (W->mat[it->idx] == M_LAMP || it->m == M_LAMP) lamp = true;
        W->mat[it->idx] = it->m;
        W->shade[it->idx] = it->s;
        int x = it->idx % WX, z = (it->idx / WX) % WZ, y = it->idx / (WX * WZ);
        touch(x, y, z);
    }
    for (auto it = op.water.rbegin(); it != op.water.rend(); ++it) {
        inv.water.push_back({it->first, W->waterH[it->first]});
        W->waterH[it->first] = it->second;
    }
    if (op.cars) {
        inv.cars = true;
        inv.oldCars = W->cars;
        inv.oldSpawn = W->playerSpawn;
        W->cars = op.oldCars;
        W->playerSpawn = op.oldSpawn;
    }
    if (s_dx1 >= s_dx0) W->markDirtyBox(s_dx0 - 1, s_dy0 - 1, s_dz0 - 1, s_dx1 + 1, s_dy1 + 1, s_dz1 + 1);
    if (lamp) W->rebuildLamps();
    g_levelGen++;
}
void undo() {
    if (s_undo.empty()) { status("Nothing to undo"); return; }
    Op op = std::move(s_undo.back());
    s_undo.pop_back();
    Op inv;
    applyOp(op, inv);
    s_redo.push_back(std::move(inv));
    status("Undone (Y - redo)");
}
void redo() {
    if (s_redo.empty()) { status("Nothing to redo"); return; }
    Op op = std::move(s_redo.back());
    s_redo.pop_back();
    Op inv;
    applyOp(op, inv);
    s_undo.push_back(std::move(inv));
    status("Redone");
}

V3 camDir() { return V3(std::sin(g_edYaw) * std::cos(g_edPitch), std::sin(g_edPitch), -std::cos(g_edYaw) * std::cos(g_edPitch)); }

// cell the brush works on: adjacent empty cell for placing, the hit cell for erasing / painting
void targetCell(bool place, int out[3]) {
    for (int a = 0; a < 3; a++) out[a] = s_hit[a] + (place ? s_nrm[a] : 0);
}
uint8_t curMat() { return PALETTE[s_matIdx]; }

void brush(bool place, bool sphere) {
    int c[3];
    targetCell(place, c);
    int r = s_size;
    beginOp();
    uint8_t m = curMat();
    float rr = (r + 0.5f) * (r + 0.5f);
    int lo = sphere ? -r : -(r - 1) / 2, hi = sphere ? r : r / 2;
    for (int y = lo; y <= hi; y++)
        for (int z = lo; z <= hi; z++)
            for (int x = lo; x <= hi; x++) {
                if (sphere && (float)(x * x + y * y + z * z) > rr) continue;
                int X = c[0] + x, Y = c[1] + y, Z = c[2] + z;
                if (place) {
                    if (W->get(X, Y, Z) == M_AIR || sphere) setVox(X, Y, Z, m);
                } else {
                    setVox(X, Y, Z, M_AIR);
                }
            }
    endOp();
}

void paint() {
    int r = s_size;
    beginOp();
    uint8_t m = curMat();
    for (int y = -r / 2; y <= r / 2; y++)
        for (int z = -r / 2; z <= r / 2; z++)
            for (int x = -r / 2; x <= r / 2; x++) {
                int X = s_hit[0] + x, Y = s_hit[1] + y, Z = s_hit[2] + z;
                if (World::inside(X, Y, Z) && W->get(X, Y, Z) != M_AIR) setVox(X, Y, Z, m);
            }
    endOp();
}

bool boxTooBig(const int a[3], const int b[3]) {
    long long vol = (long long)(std::abs(a[0] - b[0]) + 1) * (std::abs(a[1] - b[1]) + 1) * (std::abs(a[2] - b[2]) + 1);
    if (vol > 6000000) {
        status("Box is too big (max 6 million voxels)");
        return true;
    }
    return false;
}

void boxFill(const int a[3], const int b[3], bool erase, bool hollow) {
    int x0 = std::min(a[0], b[0]), x1 = std::max(a[0], b[0]);
    int y0 = std::min(a[1], b[1]), y1 = std::max(a[1], b[1]);
    int z0 = std::min(a[2], b[2]), z1 = std::max(a[2], b[2]);
    if (boxTooBig(a, b)) return;
    beginOp();
    uint8_t m = erase ? M_AIR : curMat();
    int t = std::max(1, std::min(8, s_size));
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (hollow && !erase) {
                    bool wall = x < x0 + t || x > x1 - t || y < y0 + t || y > y1 - t || z < z0 + t || z > z1 - t;
                    setVox(x, y, z, wall ? m : M_AIR);
                } else {
                    setVox(x, y, z, m);
                }
            }
    endOp();
}

void lineTool(const int a[3], const int b[3], bool erase) {
    beginOp();
    uint8_t m = erase ? M_AIR : curMat();
    int r = std::max(0, s_size - 1) / 2, hi = s_size / 2;
    int n = std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])}) * 2 + 1;
    if (n > 4000) n = 4000;
    for (int i = 0; i <= n; i++) {
        float t = i / (float)n;
        int px = (int)std::lround(a[0] + (b[0] - a[0]) * t), py = (int)std::lround(a[1] + (b[1] - a[1]) * t),
            pz = (int)std::lround(a[2] + (b[2] - a[2]) * t);
        for (int y = -r; y <= hi; y++)
            for (int z = -r; z <= hi; z++)
                for (int x = -r; x <= hi; x++) setVox(px + x, py + y, pz + z, m);
    }
    endOp();
}

void cylTool(const int a[3], const int b[3], bool erase) {
    beginOp();
    uint8_t m = erase ? M_AIR : curMat();
    int y0 = std::min(a[1], b[1]), y1 = std::max(a[1], b[1]);
    if (y0 == y1) y1 = y0 + s_size * 4;
    int r = s_size;
    float rr = (r + 0.5f) * (r + 0.5f);
    for (int y = y0; y <= y1; y++)
        for (int z = -r; z <= r; z++)
            for (int x = -r; x <= r; x++)
                if (x * x + z * z <= rr) setVox(a[0] + x, y, a[2] + z, m);
    endOp();
}

// flood fill of the connected region of one material (LMB) or replace in a sphere (RMB)
void fillTool(bool replaceRadius) {
    uint8_t from = W->get(s_hit[0], s_hit[1], s_hit[2]), to = curMat();
    if (!from || from == M_BEDROCK) return;
    beginOp();
    if (replaceRadius) {
        int r = s_size * 3;
        for (int y = -r; y <= r; y++)
            for (int z = -r; z <= r; z++)
                for (int x = -r; x <= r; x++)
                    if (x * x + y * y + z * z <= r * r && W->get(s_hit[0] + x, s_hit[1] + y, s_hit[2] + z) == from)
                        setVox(s_hit[0] + x, s_hit[1] + y, s_hit[2] + z, to);
    } else {
        std::vector<int> stack{World::idx(s_hit[0], s_hit[1], s_hit[2])};
        std::vector<uint8_t> seen;
        int visited = 0;
        static const int NB[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        // use the change list itself as the "visited" marker: a voxel is changed when first reached
        bool same = from == to;
        if (same) status("It is already this material");
        if (!same) {
            while (!stack.empty() && visited < 400000) {
                int v = stack.back();
                stack.pop_back();
                if (W->mat[v] != from) continue;
                int x = v % WX, z = (v / WX) % WZ, y = v / (WX * WZ);
                bool m0 = s_mirror;
                s_mirror = false;  // a flood fill already follows the connected shape
                setVox(x, y, z, to);
                s_mirror = m0;
                if (W->mat[v] == from) break;  // could not change it (bedrock floor): stop
                visited++;
                for (auto& n : NB) {
                    int nx = x + n[0], ny = y + n[1], nz = z + n[2];
                    if (World::inside(nx, ny, nz)) stack.push_back(World::idx(nx, ny, nz));
                }
            }
        }
        if (visited >= 400000) status("Fill stopped at 400 000 voxels");
    }
    endOp();
}

int columnTop(int x, int z) {
    for (int y = WY - 1; y > 0; y--)
        if (W->get(x, y, z)) return y;
    return 0;
}

void terrainTool(bool raise) {
    int r = std::max(2, s_size * 2);
    beginOp();
    bool m0 = s_mirror;
    for (int dz = -r; dz <= r; dz++)
        for (int dx = -r; dx <= r; dx++) {
            float d = std::sqrt((float)(dx * dx + dz * dz));
            if (d > r) continue;
            int x = s_hit[0] + dx, z = s_hit[2] + dz;
            if (!World::inside(x, 0, z)) continue;
            float k = 1.f - d / r;
            int delta = (int)std::lround(k * k * (3.f - 2.f * k) * 2.f);  // smooth bump
            if (delta <= 0) continue;
            int top = columnTop(x, z);
            uint8_t tm = W->get(x, top, z);
            if (!isTerrain(tm) && tm != M_ROCK && top > 0) continue;  // only shape the ground, never buildings
            if (!tm) tm = M_GRASS;
            if (raise) {
                uint8_t fillM = tm == M_GRASS ? M_DIRT : tm;
                if (tm == M_GRASS) setVox(x, top, z, M_DIRT);
                for (int y = top + 1; y <= std::min(WY - 2, top + delta); y++) setVox(x, y, z, y == top + delta ? tm : fillM);
            } else {
                int nt = std::max(1, top - delta);
                for (int y = top; y > nt; y--) setVox(x, y, z, M_AIR);
                if (tm == M_GRASS && W->get(x, nt, z)) setVox(x, nt, z, M_GRASS);
            }
        }
    s_mirror = m0;
    endOp();
}

void recordArea(int x0, int y0, int z0, int x1, int y1, int z1) {
    for (int yy = std::max(1, y0); yy < std::min(WY, y1); yy++)
        for (int zz = std::max(0, z0); zz <= std::min(WZ - 1, z1); zz++)
            for (int xx = std::max(0, x0); xx <= std::min(WX - 1, x1); xx++) {
                int i = World::idx(xx, yy, zz);
                s_cur->ch.push_back(Change{i, W->mat[i], W->shade[i]});
            }
    touch(x0, y0, z0);
    touch(x1, y1, z1);
}
void dropUnchanged() {
    std::vector<Change> keep;
    for (auto& ch : s_cur->ch)
        if (W->mat[ch.idx] != ch.m || W->shade[ch.idx] != ch.s) keep.push_back(ch);
    s_cur->ch.swap(keep);
}

void scatterTool(bool rocks) {
    int area = std::max(6, s_size * 6);
    int count = rocks ? s_size * 2 + 2 : std::max(2, s_size);
    beginOp();
    for (int k = 0; k < count; k++) {
        float a = frnd() * 6.2831f, d = std::sqrt(frnd()) * area;
        int x = s_hit[0] + (int)(std::cos(a) * d), z = s_hit[2] + (int)(std::sin(a) * d);
        if (x < 8 || z < 8 || x > WX - 9 || z > WZ - 9) continue;
        int top = columnTop(x, z);
        if (!isTerrain(W->get(x, top, z))) continue;
        if (rocks) {
            int r = 1 + (int)(frnd() * 4);
            for (int y = -r; y <= r; y++)
                for (int zz = -r; zz <= r; zz++)
                    for (int xx = -r; xx <= r; xx++) {
                        float q = (xx * xx + y * y * 1.6f + zz * zz) / (float)(r * r);
                        if (q <= 1.f + (frnd() - 0.5f) * 0.5f) setVox(x + xx, top + y + r / 2, z + zz, M_ROCK);
                    }
        } else {
            if (top != GROUND - 1 || W->get(x, GROUND, z)) continue;  // trees stand on the base ground level
            size_t before = s_cur->ch.size();
            recordArea(x - 14, GROUND - 1, z - 14, x + 14, GROUND + 70, z + 14);
            (void)before;
            W->tree(x, z);
        }
    }
    dropUnchanged();
    endOp();
    status(rocks ? "Rocks scattered" : "Trees planted");
}

void copyTool(const int a[3], const int b[3], bool cut) {
    if (boxTooBig(a, b)) return;
    int x0 = std::min(a[0], b[0]), x1 = std::max(a[0], b[0]);
    int y0 = std::min(a[1], b[1]), y1 = std::max(a[1], b[1]);
    int z0 = std::min(a[2], b[2]), z1 = std::max(a[2], b[2]);
    Clip& c = s_clip;
    c.sx = x1 - x0 + 1; c.sy = y1 - y0 + 1; c.sz = z1 - z0 + 1;
    c.m.assign((size_t)c.sx * c.sy * c.sz, 0);
    c.s.assign(c.m.size(), 0);
    int n = 0;
    for (int y = 0; y < c.sy; y++)
        for (int z = 0; z < c.sz; z++)
            for (int x = 0; x < c.sx; x++) {
                if (!World::inside(x0 + x, y0 + y, z0 + z)) continue;
                int wi = World::idx(x0 + x, y0 + y, z0 + z);
                size_t ci = ((size_t)y * c.sz + z) * c.sx + x;
                c.m[ci] = W->mat[wi];
                c.s[ci] = W->shade[wi];
                if (c.m[ci]) n++;
            }
    snprintf(c.name, sizeof(c.name), "selection %dx%dx%d", c.sx, c.sy, c.sz);
    if (cut) {
        int A[3] = {x0, y0, z0}, B[3] = {x1, y1, z1};
        boxFill(A, B, true, false);
    }
    char b2[120];
    snprintf(b2, sizeof(b2), "%s %d voxels (%dx%dx%d) - tool Paste to place", cut ? "Cut" : "Copied", n, c.sx, c.sy, c.sz);
    status(b2);
}

// clipboard cell (x,z) after rotation / mirror; returns false when outside
void pasteDims(int& w, int& d) {
    w = (s_rot & 1) ? s_clip.sz : s_clip.sx;
    d = (s_rot & 1) ? s_clip.sx : s_clip.sz;
}
void pasteOrigin(int o[3]) {
    int c[3], w, d;
    targetCell(true, c);
    pasteDims(w, d);
    o[0] = c[0] - w / 2;
    o[1] = c[1];
    o[2] = c[2] - d / 2;
}
void pasteTool() {
    if (s_clip.m.empty()) {
        status("Clipboard is empty: copy a box first or import a .vox model");
        return;
    }
    int o[3], w, d;
    pasteOrigin(o);
    pasteDims(w, d);
    beginOp();
    const Clip& c = s_clip;
    for (int y = 0; y < c.sy; y++)
        for (int z = 0; z < c.sz; z++)
            for (int x = 0; x < c.sx; x++) {
                size_t ci = ((size_t)y * c.sz + z) * c.sx + x;
                if (!c.m[ci]) continue;
                int lx = s_pasteMirror ? c.sx - 1 - x : x, lz = z, rx, rz;
                switch (s_rot) {
                    case 0: rx = lx; rz = lz; break;
                    case 1: rx = c.sz - 1 - lz; rz = lx; break;
                    case 2: rx = c.sx - 1 - lx; rz = c.sz - 1 - lz; break;
                    default: rx = lz; rz = c.sx - 1 - lx; break;
                }
                setVoxS(o[0] + rx, o[1] + y, o[2] + rz, c.m[ci], c.s[ci]);
            }
    endOp();
    status("Pasted");
}

// ---- MagicaVoxel .vox import (like Teardown: models are built in MagicaVoxel)
std::vector<std::string> s_voxFiles;
int s_voxNext = 0;
bool loadVox(const char* path, Clip& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t tmp[65536];
    size_t n;
    while ((n = fread(tmp, 1, sizeof(tmp), f)) > 0) d.insert(d.end(), tmp, tmp + n);
    fclose(f);
    if (d.size() < 20 || memcmp(d.data(), "VOX ", 4)) return false;
    auto rd = [&](size_t p) { uint32_t v; memcpy(&v, &d[p], 4); return v; };
    int sx = 0, sy = 0, sz = 0;
    std::vector<uint32_t> vox;  // x,y,z,i packed
    uint32_t pal[256];
    for (int i = 0; i < 256; i++) pal[i] = 0xFFFFFFFFu;  // default: white-ish
    bool havePal = false;
    size_t p = 8;
    while (p + 12 <= d.size()) {
        char id[5] = {0};
        memcpy(id, &d[p], 4);
        uint32_t cs = rd(p + 4), cc = rd(p + 8);
        size_t body = p + 12;
        if (!strcmp(id, "MAIN")) { p = body; continue; }
        if (body + cs > d.size()) break;
        if (!strcmp(id, "SIZE") && !sx) { sx = (int)rd(body); sy = (int)rd(body + 4); sz = (int)rd(body + 8); }
        else if (!strcmp(id, "XYZI") && vox.empty()) {
            uint32_t cnt = rd(body);
            for (uint32_t k = 0; k < cnt && body + 4 + k * 4 + 4 <= d.size(); k++) vox.push_back(rd(body + 4 + k * 4));
        } else if (!strcmp(id, "RGBA")) {
            for (int i = 0; i < 255; i++) pal[i + 1] = rd(body + i * 4);
            havePal = true;
        }
        p = body + cs + cc;
        (void)cc;
    }
    if (!sx || vox.empty()) return false;
    (void)havePal;
    // map each palette colour to the nearest material colour variant (the material decides how it breaks)
    uint8_t mapM[256], mapS[256];
    for (int i = 1; i < 256; i++) {
        int r = pal[i] & 255, g = (pal[i] >> 8) & 255, b = (pal[i] >> 16) & 255;
        int best = 1 << 30;
        mapM[i] = M_CONCRETE;
        mapS[i] = SHADE_DEF;
        for (int k = 0; k < NPAL; k++) {
            uint8_t m = PALETTE[k];
            if (m == M_BEDROCK || m == M_LAMP) continue;
            for (int v = 0; v < 4; v++) {
                const uint8_t* c = g_mats[m].pal[v];
                int dd = (c[0] - r) * (c[0] - r) + (c[1] - g) * (c[1] - g) + (c[2] - b) * (c[2] - b);
                if (dd < best) {
                    best = dd;
                    mapM[i] = m;
                    float lum = (c[0] + c[1] + c[2]) / 3.f + 1.f, tl = (r + g + b) / 3.f;
                    float var = std::max(0.02f, g_mats[m].var);
                    int br = 32 + (int)((tl / lum - 1.f) * 32.f / var);
                    mapS[i] = makeShade(v, br);
                }
            }
        }
    }
    // MagicaVoxel is z-up: our y = its z, our z = its y
    out.sx = sx; out.sy = sz; out.sz = sy;
    out.m.assign((size_t)out.sx * out.sy * out.sz, 0);
    out.s.assign(out.m.size(), 0);
    for (uint32_t v : vox) {
        int x = v & 255, y = (v >> 8) & 255, z = (v >> 16) & 255, ci = (v >> 24) & 255;
        if (x >= sx || y >= sy || z >= sz || !ci) continue;
        size_t idx = ((size_t)z * out.sz + y) * out.sx + x;
        out.m[idx] = mapM[ci];
        out.s[idx] = mapS[ci];
    }
    const char* nm = strrchr(path, '\\');
    snprintf(out.name, sizeof(out.name), "%s", nm ? nm + 1 : path);
    return true;
}
void importNextVox() {
    CreateDirectoryA("models", nullptr);
    s_voxFiles.clear();
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("models\\*.vox", &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do s_voxFiles.push_back(std::string("models\\") + fd.cFileName);
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    if (s_voxFiles.empty()) {
        status("Put MagicaVoxel .vox files into the 'models' folder next to the game");
        return;
    }
    const std::string& path = s_voxFiles[s_voxNext++ % s_voxFiles.size()];
    Clip c;
    if (!loadVox(path.c_str(), c)) {
        status("Could not read this .vox file");
        return;
    }
    s_clip = std::move(c);
    s_tool = ED_PASTE;
    char b[160];
    snprintf(b, sizeof(b), "Imported %s (%dx%dx%d) - LMB to place", s_clip.name, s_clip.sx, s_clip.sy, s_clip.sz);
    status(b);
}

void water(bool add) {
    beginOp();
    int r = std::max(1, s_size * 2);
    int level = add ? s_hit[1] + 1 + (s_nrm[1] > 0 ? 0 : 0) : 0;
    for (int z = -r; z <= r; z++)
        for (int x = -r; x <= r; x++) {
            int X = s_hit[0] + x, Z = s_hit[2] + z;
            if (!World::inside(X, 0, Z)) continue;
            int ci = Z * WX + X;
            uint8_t nv = add ? (uint8_t)std::max<int>(W->waterH[ci], std::min(WY - 1, level)) : 0;
            if (nv == W->waterH[ci]) continue;
            s_cur->water.push_back({ci, W->waterH[ci]});
            W->waterH[ci] = nv;
        }
    endOp();
    g_levelGen++;  // rebuild the water surface mesh
}

static void prefabExtent(int pf, int& ext, int& h) {
    ext = 0; h = 40;
    if (pf >= PF_COUNT && pf - PF_COUNT < (int)g_models.size()) {
        const VoxModel& m = g_models[pf - PF_COUNT];
        ext = std::max(m.sx, m.sz) / 2 + 2;
        h = m.sy + 2;
        return;
    }
    switch (pf) {
        case PF_TREE: ext = 14; h = 70; break;
        case PF_LAMP: ext = 10; h = 50; break;
        case PF_HOUSE: case PF_HOUSE2: ext = 60; h = 90; break;
        case PF_TOWER: ext = 50; h = 130; break;
        case PF_SKYSCRAPER: ext = 54; h = WY; break;
        case PF_HOUSE4: ext = 64; h = WY; break;
        case PF_CONTAINER: ext = 60; h = 20; break;
        case PF_WATERTOWER: ext = 30; h = 80; break;
        case PF_HANGAR: ext = 90; h = 55; break;
        case PF_SOFA: ext = 8; h = 8; break;
        case PF_FACTORY: ext = 150; h = 140; break;
        case PF_FARM: ext = 110; h = 80; break;
        case PF_GASSTATION: ext = 100; h = 32; break;
        case PF_CRANE: ext = 80; h = 110; break;
        case PF_LIGHTHOUSE: ext = 14; h = 92; break;
    }
}

void placePrefab() {
    int c[3];
    targetCell(true, c);
    int x = c[0], z = c[2];
    if (s_prefab >= prefabCount()) s_prefab = 0;
    if (s_prefab >= PF_COUNT) {  // mod model, standing on the clicked surface, turned with R
        const VoxModel& m = g_models[s_prefab - PF_COUNT];
        beginOp();
        int y0 = c[1];
        int bx0 = WX, bz0 = WZ, bx1 = 0, bz1 = 0;
        for (auto& v : m.vox) {
            int lx = v.x - m.sx / 2, lz = v.z - m.sz / 2, rx = lx, rz = lz;
            if (s_rot == 1) { rx = -lz; rz = lx; }
            else if (s_rot == 2) { rx = -lx; rz = -lz; }
            else if (s_rot == 3) { rx = lz; rz = -lx; }
            int wx = x + rx, wy = y0 + v.y, wz = z + rz;
            if (!World::inside(wx, wy, wz) || wy < 1) continue;
            int i = World::idx(wx, wy, wz);
            s_cur->ch.push_back(Change{i, W->mat[i], W->shade[i]});
            W->setRaw(wx, wy, wz, v.m, v.s);
            bx0 = std::min(bx0, wx); bz0 = std::min(bz0, wz); bx1 = std::max(bx1, wx); bz1 = std::max(bz1, wz);
        }
        if (bx1 >= bx0) {
            touch(bx0, y0, bz0);
            touch(bx1, y0 + m.sy, bz1);
        }
        endOp();
        status(prefabName(s_prefab));
        return;
    }
    beginOp();
    // prefabs write straight into the world; record the area for undo first
    int ext = 0, h = 40;
    prefabExtent(s_prefab, ext, h);
    int bx0 = x - ext, bx1 = x + ext, bz0 = z - ext, bz1 = z + ext;
    for (int yy = GROUND - 1; yy < std::min(WY, GROUND + h); yy++)
        for (int zz = std::max(0, bz0); zz <= std::min(WZ - 1, bz1); zz++)
            for (int xx = std::max(0, bx0); xx <= std::min(WX - 1, bx1); xx++) {
                int i = World::idx(xx, yy, zz);
                s_cur->ch.push_back(Change{i, W->mat[i], W->shade[i]});
            }
    size_t lampsBefore = W->lamps.size();
    switch (s_prefab) {
        case PF_TREE: W->tree(x, z); break;
        case PF_LAMP: W->streetLamp(x, z, s_rot == 0 ? 1 : s_rot == 2 ? -1 : 0, s_rot == 1 ? 1 : s_rot == 3 ? -1 : 0); break;
        case PF_HOUSE: W->house(x - 25, z - 20, 50, 40, 1, M_BRICK, M_WOOD, M_ROOF); break;
        case PF_HOUSE2: W->house(x - 28, z - 22, 56, 44, 2, M_PLASTER, M_WOOD, M_ROOF); break;
        case PF_TOWER: W->tower(x - 22, z - 22, 44, 5); break;
        case PF_SKYSCRAPER: W->tower(x - 25, z - 25, 50, 7); break;
        case PF_HOUSE4: W->house(x - 30, z - 25, 60, 50, 4, M_BRICK, M_CONCRETE, M_ROOF); break;
        case PF_CONTAINER: W->container(x - 12, z - 29, (s_rot & 1) ? 58 : 24, (s_rot & 1) ? 24 : 58, s_rot >= 2); break;
        case PF_WATERTOWER: W->waterTower(x - 10, z - 10); break;
        case PF_HANGAR: W->hangar(x - 43, z - 37, 86, 74); break;
        case PF_SOFA: W->sofa(x - 4, GROUND, z - 2); break;
        case PF_FACTORY: W->factory(x - 70, z - 35); break;
        case PF_FARM: W->farm(x - 50, z - 20); break;
        case PF_GASSTATION: W->gasStation(x - 50, z - 18); break;
        case PF_CRANE: W->crane(x - 4, z - 4); break;
        case PF_LIGHTHOUSE: W->lighthouse(x, z, false); break;
    }
    // drop unchanged voxels from the undo record
    std::vector<Change> keep;
    for (auto& ch : s_cur->ch)
        if (W->mat[ch.idx] != ch.m) keep.push_back(ch);
    s_cur->ch.swap(keep);
    touch(bx0, GROUND - 1, bz0);
    touch(bx1, GROUND + h, bz1);
    if (W->lamps.size() != lampsBefore) s_lampTouched = true;
    W->doors.clear();  // generator doors / hanging lamps are not editable objects
    W->hangLamps.clear();
    endOp();
    status(prefabName(s_prefab));
}

void placeMarker(bool remove) {
    beginOp();
    s_cur->cars = true;
    s_cur->oldCars = W->cars;
    s_cur->oldSpawn = W->playerSpawn;
    int c[3];
    targetCell(true, c);
    V3 p((float)c[0] + 0.5f, (float)c[1], (float)c[2] + 0.5f);
    if (remove) {
        int best = -1;
        float bd = 40.f;
        for (size_t i = 0; i < W->cars.size(); i++) {
            float d = length(W->cars[i].p - p);
            if (d < bd) { bd = d; best = (int)i; }
        }
        if (best >= 0) {
            W->cars.erase(W->cars.begin() + best);
            status("Spawn point removed");
        }
        // circuit parts: the nearest one goes too
        int bd2 = -1;
        float bdd = 12.f;
        for (size_t i = 0; i < W->devices.size(); i++) {
            float d = length(deviceCenter(W->devices[i]) - p);
            if (d < bdd) { bdd = d; bd2 = (int)i; }
        }
        if (bd2 >= 0) {
            W->devices.erase(W->devices.begin() + bd2);
            status("Circuit part removed");
        }
    } else if (s_marker == VT_COUNT) {
        W->playerSpawn = p;
        status("Player spawn set");
    } else if (s_marker > VT_COUNT) {
        // lever / button / lamp in the empty cell in front of the clicked face, mounted on that face
        if (W->get(c[0], c[1], c[2]) == M_AIR) {
            DeviceDef d;
            d.x = (int16_t)c[0]; d.y = (int16_t)c[1]; d.z = (int16_t)c[2];
            d.sx = (int8_t)-s_nrm[0]; d.sy = (int8_t)-s_nrm[1]; d.sz = (int8_t)-s_nrm[2];
            d.type = (uint8_t)(s_marker - VT_COUNT - 1);
            W->devices.push_back(d);
            status("Circuit part placed - connect it with Wire material (E in game: use)");
        }
    } else {
        float yaw = s_rot * 1.5708f;
        W->cars.push_back(Spot{p + V3(0, s_marker == VT_PLANE ? 4.f : 1.f, 0), yaw, s_marker});
        status("Vehicle spawn point added");
    }
    endOp();
}

}  // namespace

// ---------------------------------------------------------------- map files
static bool getRLE(FILE* f, uint8_t* d, size_t n) {
    size_t i = 0;
    while (i < n) {
        uint32_t run;
        uint8_t v;
        if (fread(&run, 4, 1, f) != 1 || fread(&v, 1, 1, f) != 1) return false;
        if (i + run > n) return false;
        memset(d + i, v, run);
        i += run;
    }
    return true;
}
template <class T>
static void putVec(FILE* f, const std::vector<T>& v) {
    uint32_t n = (uint32_t)v.size();
    fwrite(&n, 4, 1, f);
    if (n) fwrite(v.data(), sizeof(T), n, f);
}
template <class T>
static bool getVec(FILE* f, std::vector<T>& v) {
    uint32_t n;
    if (fread(&n, 4, 1, f) != 1 || n > 1000000) return false;
    v.resize(n);
    return !n || fread(v.data(), sizeof(T), n, f) == n;
}

bool mapFileExists(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

// ---- compression: a small LZ77 (64 KB window) over the voxel planes
static void putVarint(std::vector<uint8_t>& o, size_t v) {
    while (v >= 128) { o.push_back((uint8_t)(v | 128)); v >>= 7; }
    o.push_back((uint8_t)v);
}
static bool getVarint(const uint8_t*& p, const uint8_t* e, size_t& v) {
    v = 0;
    for (int sh = 0; p < e && sh < 63; sh += 7) {
        uint8_t b = *p++;
        v |= (size_t)(b & 127) << sh;
        if (!(b & 128)) return true;
    }
    return false;
}
static void lzCompress(const uint8_t* in, size_t n, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(n / 8 + 64);
    std::vector<int64_t> table(1 << 16, -1);
    auto rd32 = [&](size_t i) { uint32_t v; memcpy(&v, in + i, 4); return v; };
    size_t i = 0, anchor = 0;
    while (i + 4 <= n) {
        uint32_t v = rd32(i);
        uint32_t h = (v * 2654435761u) >> 16;
        int64_t c = table[h];
        table[h] = (int64_t)i;
        if (c >= 0 && i - (size_t)c <= 65535 && rd32((size_t)c) == v) {
            size_t len = 4;
            while (i + len < n && in[(size_t)c + len] == in[i + len]) len++;
            putVarint(out, i - anchor);
            out.insert(out.end(), in + anchor, in + i);
            putVarint(out, len - 4);
            uint16_t off = (uint16_t)(i - (size_t)c);
            out.push_back((uint8_t)off);
            out.push_back((uint8_t)(off >> 8));
            i += len;
            anchor = i;
        } else i++;
    }
    putVarint(out, n - anchor);
    out.insert(out.end(), in + anchor, in + n);
}
static bool lzDecompress(const uint8_t* p, size_t inN, uint8_t* out, size_t n) {
    const uint8_t* e = p + inN;
    size_t o = 0;
    while (o < n) {
        size_t lit;
        if (!getVarint(p, e, lit) || lit > n - o || lit > (size_t)(e - p)) return false;
        memcpy(out + o, p, lit);
        p += lit;
        o += lit;
        if (o >= n) break;
        size_t len;
        if (!getVarint(p, e, len) || e - p < 2) return false;
        len += 4;
        size_t off = p[0] | (size_t)p[1] << 8;
        p += 2;
        if (!off || off > o || len > n - o) return false;
        for (size_t k = 0; k < len; k++) out[o + k] = out[o + k - off];  // may overlap (runs)
        o += len;
    }
    return o == n;
}
static void putBlock(FILE* f, const uint8_t* raw, size_t n) {
    std::vector<uint8_t> c;
    lzCompress(raw, n, c);
    uint64_t hdr[2] = {(uint64_t)n, (uint64_t)c.size()};
    fwrite(hdr, 8, 2, f);
    if (!c.empty()) fwrite(c.data(), 1, c.size(), f);
}
static bool getBlock(FILE* f, uint8_t* raw, size_t n) {
    uint64_t hdr[2];
    if (fread(hdr, 8, 2, f) != 2 || hdr[0] != n || hdr[1] > (uint64_t)n * 2 + 1024) return false;
    std::vector<uint8_t> c((size_t)hdr[1]);
    if (!c.empty() && fread(c.data(), 1, c.size(), f) != c.size()) return false;
    return lzDecompress(c.data(), c.size(), raw, n);
}

bool saveMap(const char* path) {
    CreateDirectoryA("maps", nullptr);
    CreateDirectoryA("worlds", nullptr);
    std::string tmp = std::string(path) + ".tmp";  // written aside, then swapped in: a crash never eats the old file
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    fwrite("VXM2", 4, 1, f);
    int dims[3] = {WX, WY, WZ};
    fwrite(dims, 4, 3, f);
    // colours are stored as the difference to the procedural pattern of the material: almost all zero
    std::vector<uint8_t> sd;
    sd.reserve(W->mat.size() / 6);
    for (int y = 0; y < WY; y++)
        for (int z = 0; z < WZ; z++)
            for (int x = 0; x < WX; x++) {
                size_t i = (size_t)World::idx(x, y, z);
                uint8_t m = W->mat[i];
                if (m) sd.push_back((uint8_t)(W->shade[i] - shadeFor(m, x, y, z)));
            }
    uint64_t nsd = sd.size();
    putBlock(f, W->mat.data(), W->mat.size());
    fwrite(&nsd, 8, 1, f);
    putBlock(f, sd.data(), sd.size());
    putBlock(f, W->waterH.data(), W->waterH.size());
    putVec(f, W->lamps);
    putVec(f, W->cars);
    putVec(f, W->doors);
    putVec(f, W->hangLamps);
    fwrite(&W->playerSpawn, sizeof(V3), 1, f);
    fwrite("EXT1", 4, 1, f);
    int sz[2] = {W->sizeX, W->sizeZ};
    fwrite(sz, 4, 2, f);
    fwrite(g_custom, sizeof(CustomMat), NCUSTOM, f);
    putVec(f, W->fuelPumps);
    fwrite("DEV1", 4, 1, f);  // circuit parts
    putVec(f, W->devices);
    bool ok = !ferror(f);
    fclose(f);
    if (!ok) {
        DeleteFileA(tmp.c_str());
        return false;
    }
    return MoveFileExA(tmp.c_str(), path, MOVEFILE_REPLACE_EXISTING) != 0;
}

// size of the world a map file was made for (0 if it is not a map)
bool mapDims(const char* path, int& wx, int& wz) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    int dims[3];
    bool ok = fread(magic, 4, 1, f) == 1 && (!memcmp(magic, "VXM1", 4) || !memcmp(magic, "VXM2", 4)) && fread(dims, 4, 3, f) == 3 && dims[1] == WY;
    fclose(f);
    if (ok) { wx = dims[0]; wz = dims[2]; }
    return ok;
}

bool loadMap(const char* path) {
    structReset();  // no background analysis may read the grid while it is replaced
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char magic[4];
    int dims[3];
    // maps from a smaller world (same height) load into the north-west corner
    bool ok = fread(magic, 4, 1, f) == 1 && (!memcmp(magic, "VXM1", 4) || !memcmp(magic, "VXM2", 4)) && fread(dims, 4, 3, f) == 3 && dims[0] > 0 &&
              dims[0] <= WX && dims[1] == WY && dims[2] > 0 && dims[2] <= WZ;
    bool v2 = ok && magic[3] == '2';
    bool same = ok && dims[0] == WX && dims[2] == WZ;
    const int ox = ok ? dims[0] : 0, oz = ok ? dims[2] : 0;
    size_t n = (size_t)ox * WY * oz;
    std::vector<uint8_t> tm, ts, tw;
    uint8_t* m = W->mat.data();
    uint8_t* sh = W->shade.data();
    uint8_t* wh = W->waterH.data();
    if (ok && !same) {
        tm.resize(n);
        ts.resize(n);
        tw.resize((size_t)ox * oz);
        m = tm.data(); sh = ts.data(); wh = tw.data();
    }
    if (ok && !v2) ok = getRLE(f, m, n) && getRLE(f, sh, n) && getRLE(f, wh, (size_t)ox * oz);
    if (ok && v2) {
        uint64_t nsd = 0;
        std::vector<uint8_t> sd;
        ok = getBlock(f, m, n) && fread(&nsd, 8, 1, f) == 1 && nsd <= n;
        if (ok) {
            sd.resize((size_t)nsd);
            ok = getBlock(f, sd.data(), sd.size()) && getBlock(f, wh, (size_t)ox * oz);
        }
        if (ok) {  // rebuild the colours: procedural pattern + stored difference
            size_t k = 0;
            for (int y = 0; y < WY && ok; y++)
                for (int z = 0; z < oz; z++)
                    for (int x = 0; x < ox; x++) {
                        size_t i = ((size_t)y * oz + z) * ox + x;
                        uint8_t mm = m[i];
                        if (!mm) { sh[i] = SHADE_DEF; continue; }
                        if (k >= sd.size()) { ok = false; break; }
                        sh[i] = (uint8_t)(shadeFor(mm, x, y, z) + sd[k++]);
                    }
        }
    }
    if (ok && !same) {
        std::fill(W->mat.begin(), W->mat.end(), 0);
        std::fill(W->shade.begin(), W->shade.end(), SHADE_DEF);
        std::fill(W->waterH.begin(), W->waterH.end(), 0);
        for (int y = 0; y < WY; y++)
            for (int z = 0; z < oz; z++) {
                size_t src = ((size_t)y * oz + z) * ox;
                memcpy(&W->mat[World::idx(0, y, z)], &tm[src], ox);
                memcpy(&W->shade[World::idx(0, y, z)], &ts[src], ox);
            }
        for (int z = 0; z < oz; z++) memcpy(&W->waterH[(size_t)z * WX], &tw[(size_t)z * ox], ox);
        W->fill(0, 0, 0, WX, 1, WZ, M_BEDROCK);
    }
    ok = ok && getVec(f, W->lamps) && getVec(f, W->cars) && getVec(f, W->doors) && getVec(f, W->hangLamps);
    ok = ok && fread(&W->playerSpawn, sizeof(V3), 1, f) == 1;
    W->devices.clear();
    W->sizeX = ok ? dims[0] : WX;
    W->sizeZ = ok ? dims[2] : WZ;
    char ext[4];
    if (ok && fread(ext, 4, 1, f) == 1 && !memcmp(ext, "EXT1", 4)) {
        int sz[2];
        CustomMat cm[NCUSTOM];
        if (fread(sz, 4, 2, f) == 2) {
            W->sizeX = std::max(64, std::min(WX, sz[0]));
            W->sizeZ = std::max(64, std::min(WZ, sz[1]));
        }
        if (fread(cm, sizeof(CustomMat), NCUSTOM, f) == (size_t)NCUSTOM) {
            for (int i = 0; i < NCUSTOM; i++) g_custom[i] = cm[i];
            applyCustomMats();
        }
        if (!getVec(f, W->fuelPumps)) W->fuelPumps.clear();
        char dv[4];
        W->devices.clear();
        if (fread(dv, 4, 1, f) == 1 && !memcmp(dv, "DEV1", 4) && !getVec(f, W->devices)) W->devices.clear();
    }
    fclose(f);
    if (!ok) {
        W->generateRandom(1337);  // never leave a half-loaded world behind
        return false;
    }
    W->heat.clear();
    W->markAllDirty();
    return true;
}

// ---------------------------------------------------------------- editor
static const int MAP_SIZES[][2] = {{256, 256}, {384, 320}, {512, 448}, {768, 576}, {4096, 4096}};  // the last = whole world
static const int NMAPSIZES = 5;
static int s_newSize = NMAPSIZES - 1;
void editorEnter(bool fresh) {
    structReset();
    physReset();
    vehiclesReset();
    g_projs.clear();
    g_charges.clear();
    if (fresh) W->clearFlat(MAP_SIZES[s_newSize][0], MAP_SIZES[s_newSize][1]);
    g_levelGen++;
    s_undo.clear();
    s_boxStarted = false;
    g_edCam = W->playerSpawn + V3(0, 60, 60);
    g_edYaw = 0;
    g_edPitch = -0.5f;
    g_state = GS_EDITOR;
    setCapture(true);
    status(fresh ? "New empty map" : "Editing the current map");
}

bool editorPanelOpen() { return s_palette; }

void editorUpdate(float dt) {
    s_statusT -= dt;
    if (s_palette) {
        if (pressed(VK_TAB)) {
            s_palette = false;
            setCapture(true);
        }
        return;
    }
    if (pressed(VK_TAB)) {
        s_palette = true;
        setCapture(false);
        return;
    }
    // camera
    float sens = 0.0022f * S.sens;
    g_edYaw += g_mdx * sens;
    g_edPitch = std::max(-1.55f, std::min(1.55f, g_edPitch - g_mdy * sens));
    g_mdx = g_mdy = 0;
    V3 f = camDir();
    V3 r(std::cos(g_edYaw), 0, std::sin(g_edYaw));
    V3 mv;
    if (g_keys['W']) mv += f;
    if (g_keys['S']) mv -= f;
    if (g_keys['D']) mv += r;
    if (g_keys['A']) mv -= r;
    if (g_keys[VK_SPACE]) mv += V3(0, 1, 0);
    if (g_keys['C']) mv -= V3(0, 1, 0);
    float sp = g_keys[VK_SHIFT] ? 260.f : 90.f;
    g_edCam += normalize(mv) * (sp * dt);
    g_edCam.x = std::max(-50.f, std::min(WX + 50.f, g_edCam.x));
    g_edCam.y = std::max(2.f, std::min(WY + 120.f, g_edCam.y));
    g_edCam.z = std::max(-50.f, std::min(WZ + 50.f, g_edCam.z));

    // tool selection: 1-0 first ten tools, - / = cycle through all
    for (int i = 0; i < 10; i++)
        if (pressed(i == 9 ? '0' : '1' + i)) { s_tool = i; s_boxStarted = false; }
    if (pressed(VK_OEM_MINUS)) { s_tool = (s_tool + ED_COUNT - 1) % ED_COUNT; s_boxStarted = false; }
    if (pressed(VK_OEM_PLUS)) { s_tool = (s_tool + 1) % ED_COUNT; s_boxStarted = false; }
    if (pressed('Q')) s_matIdx = (s_matIdx + NPAL - 1) % NPAL;
    if (pressed('E')) s_matIdx = (s_matIdx + 1) % NPAL;
    if (pressed('R')) s_rot = (s_rot + 1) % 4;
    if (pressed('M')) s_pasteMirror = !s_pasteMirror;
    if (pressed('V')) s_color = s_color >= 3 ? -1 : s_color + 1;
    if (pressed(VK_OEM_4)) {  // [
        if (s_tool == ED_PREFAB) s_prefab = (s_prefab + prefabCount() - 1) % prefabCount();
        if (s_tool == ED_MARKER) s_marker = (s_marker + NMARK - 1) % NMARK;
    }
    if (pressed(VK_OEM_6)) {  // ]
        if (s_tool == ED_PREFAB) s_prefab = (s_prefab + 1) % prefabCount();
        if (s_tool == ED_MARKER) s_marker = (s_marker + 1) % NMARK;
    }
    if (g_wheel) {
        if (s_air && g_keys[VK_CONTROL]) s_airDist = std::max(6.f, std::min(300.f, s_airDist - g_wheel * 4.f));
        else s_size = std::max(1, std::min(24, s_size - g_wheel));
    }
    if (pressed('Z')) undo();
    if (pressed('Y')) redo();
    if (pressed('F')) {
        s_air = !s_air;
        status(s_air ? "Mid-air placement ON (Ctrl+wheel - distance)" : "Mid-air placement OFF");
    }

    float t;
    if (s_air) {
        V3 p = g_edCam + f * s_airDist;
        s_hit[0] = (int)std::floor(p.x); s_hit[1] = (int)std::floor(p.y); s_hit[2] = (int)std::floor(p.z);
        s_nrm[0] = s_nrm[1] = s_nrm[2] = 0;
        s_haveTarget = World::inside(s_hit[0], s_hit[1], s_hit[2]);
    } else {
        s_haveTarget = W->raycast(g_edCam, f, 600.f, s_hit, s_nrm, t);
    }
    if (pressed('X')) {
        s_mirror = !s_mirror;
        if (s_mirror) s_mirrorX = s_haveTarget ? s_hit[0] : (int)g_edCam.x;
        char b[80];
        snprintf(b, sizeof(b), s_mirror ? "X symmetry ON (mirror plane at x = %d)" : "X symmetry OFF", s_mirrorX);
        status(b);
    }
    if (pressed('G') && s_haveTarget) {  // eyedropper: material and colour variant
        int i0 = World::idx(s_hit[0], s_hit[1], s_hit[2]);
        uint8_t m = W->mat[i0];
        for (int i = 0; i < NPAL; i++)
            if (PALETTE[i] == m) s_matIdx = i;
        if (s_color >= 0) s_color = W->shade[i0] >> 6;
    }
    if (!g_captured || !s_haveTarget) return;
    bool lp = g_lmb && !g_lmbPrev, rp = g_rmb && !g_rmbPrev;
    // brushes repeat while held
    static float repeatT = 0;
    repeatT -= dt;
    bool lHold = g_lmb && repeatT <= 0, rHold = g_rmb && repeatT <= 0;
    auto twoClick = [&](bool place) -> int {  // 0 nothing, 1 LMB done, 2 RMB done; fills c2
        if (!(lp || rp)) return 0;
        bool erase = rp;
        int c[3];
        targetCell(place && !erase, c);
        if (!s_boxStarted) {
            memcpy(s_boxA, c, sizeof(c));
            s_boxStarted = true;
            s_boxErase = erase;
            status("Point A set - click point B (Esc menu cancels)");
            return 0;
        }
        s_boxStarted = false;
        return s_boxErase ? 2 : 1;
    };
    int c2[3];
    switch (s_tool) {
        case ED_CUBE:
        case ED_SPHERE:
            if (lp || lHold) { brush(true, s_tool == ED_SPHERE); repeatT = 0.12f; }
            else if (rp || rHold) { brush(false, s_tool == ED_SPHERE); repeatT = 0.12f; }
            break;
        case ED_PAINT:
            if (lp || lHold) { paint(); repeatT = 0.08f; }
            break;
        case ED_BOX:
        case ED_ROOM:
        case ED_LINE:
        case ED_CYL:
        case ED_COPY: {
            bool startedBefore = s_boxStarted;
            int k = twoClick(s_tool != ED_COPY);
            if (!k) break;
            (void)startedBefore;
            targetCell(!s_boxErase && s_tool != ED_COPY, c2);
            if (s_tool == ED_BOX) boxFill(s_boxA, c2, k == 2, false);
            else if (s_tool == ED_ROOM) boxFill(s_boxA, c2, k == 2, k == 1);
            else if (s_tool == ED_LINE) lineTool(s_boxA, c2, k == 2);
            else if (s_tool == ED_CYL) cylTool(s_boxA, c2, k == 2);
            else copyTool(s_boxA, c2, k == 2);
            break;
        }
        case ED_FILL:
            if (lp) fillTool(false);
            if (rp) fillTool(true);
            break;
        case ED_TERRAIN:
            if (lp || lHold) { terrainTool(true); repeatT = 0.1f; }
            else if (rp || rHold) { terrainTool(false); repeatT = 0.1f; }
            break;
        case ED_PASTE:
            if (lp) pasteTool();
            break;
        case ED_SCATTER:
            if (lp) scatterTool(false);
            if (rp) scatterTool(true);
            break;
        case ED_WATER:
            if (lp) water(true);
            if (rp) water(false);
            break;
        case ED_PREFAB:
            if (lp) placePrefab();
            break;
        case ED_MARKER:
            if (lp) placeMarker(false);
            if (rp) placeMarker(true);
            break;
    }
}

static void wireBox(float x0, float y0, float z0, float x1, float y1, float z1) {
    float v[8][3] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}};
    static const int e[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    glBegin(GL_LINES);
    for (auto& k : e) {
        glVertex3fv(v[k[0]]);
        glVertex3fv(v[k[1]]);
    }
    glEnd();
}
// translucent filled box (placement preview)
static void ghostBox(float x0, float y0, float z0, float x1, float y1, float z1, float r, float g, float b, float a) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glBegin(GL_QUADS);
    glColor4f(r, g, b, a);  // top
    glVertex3f(x0, y1, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y1, z1); glVertex3f(x0, y1, z1);
    glColor4f(r * 0.6f, g * 0.6f, b * 0.6f, a);  // bottom
    glVertex3f(x0, y0, z0); glVertex3f(x0, y0, z1); glVertex3f(x1, y0, z1); glVertex3f(x1, y0, z0);
    glColor4f(r * 0.85f, g * 0.85f, b * 0.85f, a);
    glVertex3f(x0, y0, z0); glVertex3f(x1, y0, z0); glVertex3f(x1, y1, z0); glVertex3f(x0, y1, z0);
    glVertex3f(x0, y0, z1); glVertex3f(x0, y1, z1); glVertex3f(x1, y1, z1); glVertex3f(x1, y0, z1);
    glColor4f(r * 0.75f, g * 0.75f, b * 0.75f, a);
    glVertex3f(x0, y0, z0); glVertex3f(x0, y1, z0); glVertex3f(x0, y1, z1); glVertex3f(x0, y0, z1);
    glVertex3f(x1, y0, z0); glVertex3f(x1, y0, z1); glVertex3f(x1, y1, z1); glVertex3f(x1, y1, z0);
    glEnd();
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

// vehicle models shown at their spawn markers (surface quads cached per type)
struct VPrev {
    std::vector<float> q;  // per vertex: x y z r g b
    int W = 0, L = 0;
    bool ok = false;
};
static void drawVehiclePreview(int type, V3 p, float yaw, float alpha) {
    static VPrev cache[VT_COUNT];
    if (type < 0 || type >= VT_COUNT) return;
    VPrev& c = cache[type];
    if (!c.ok) {
        c.ok = true;
        std::vector<VoxRec> v;
        vehiclePreviewVoxels(type, v, c.W, c.L);
        std::unordered_map<long long, uint8_t> occ;
        auto key = [](int x, int y, int z) { return ((long long)(x + 512) << 40) | ((long long)(y + 512) << 20) | (long long)(z + 512); };
        for (auto& r : v) occ[key(r.x, r.y, r.z)] = r.m;
        for (auto& r : v) {
            uint8_t col[3];
            voxelColor(r.m, r.s, col);
            for (int f = 0; f < 6; f++) {
                const int* n = FACE_N[f];
                if (occ.count(key(r.x + n[0], r.y + n[1], r.z + n[2]))) continue;
                const int* u = FACE_U[f];
                const int* w = FACE_V[f];
                float sh = n[1] > 0 ? 1.f : n[1] < 0 ? 0.55f : (n[0] ? 0.8f : 0.7f);
                int bx = r.x + (n[0] > 0), by = r.y + (n[1] > 0), bz = r.z + (n[2] > 0);
                static const int CA[4] = {0, 1, 1, 0}, CB[4] = {0, 0, 1, 1};
                for (int k = 0; k < 4; k++) {
                    c.q.push_back((float)(bx + u[0] * CA[k] + w[0] * CB[k]));
                    c.q.push_back((float)(by + u[1] * CA[k] + w[1] * CB[k]));
                    c.q.push_back((float)(bz + u[2] * CA[k] + w[2] * CB[k]));
                    c.q.push_back(col[0] / 255.f * sh);
                    c.q.push_back(col[1] / 255.f * sh);
                    c.q.push_back(col[2] / 255.f * sh);
                }
            }
        }
    }
    float cs = std::cos(yaw), sn = std::sin(yaw);
    float ox = c.W * 0.5f, oz = c.L * 0.5f;
    if (alpha < 1.f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    glBegin(GL_QUADS);
    for (size_t i = 0; i + 5 < c.q.size(); i += 6) {
        float lx = c.q[i] - ox, lz = c.q[i + 2] - oz;
        glColor4f(c.q[i + 3], c.q[i + 4], c.q[i + 5], alpha);
        glVertex3f(p.x + lx * cs + lz * sn, p.y + c.q[i + 1], p.z - lx * sn + lz * cs);
    }
    glEnd();
    if (alpha < 1.f) glDisable(GL_BLEND);
}

static void wireBoxI(const int a[3], const int b[3]) {
    wireBox((float)std::min(a[0], b[0]), (float)std::min(a[1], b[1]), (float)std::min(a[2], b[2]), (float)std::max(a[0], b[0]) + 1,
            (float)std::max(a[1], b[1]) + 1, (float)std::max(a[2], b[2]) + 1);
}

void editorDrawWorld(const float* vp) {
    glUseProgram(0);
    glBindVertexArray(0);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(vp);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_CULL_FACE);
    glLineWidth(2.f);
    // spawn markers
    glEnable(GL_DEPTH_TEST);
    for (auto& c : W->cars) drawVehiclePreview(c.type, c.p, c.yaw, 1.f);
    for (auto& c : W->cars) {
        bool plane = c.type == 3;
        glColor3f(plane ? 0.4f : 0.3f, plane ? 0.8f : 1.f, plane ? 1.f : 0.4f);
        float hw = plane ? 35.f : 6.f, hl = plane ? 32.f : 12.f;
        float s = std::sin(c.yaw), co = std::cos(c.yaw);
        float ex = std::fabs(co) * hw + std::fabs(s) * hl, ez = std::fabs(s) * hw + std::fabs(co) * hl;
        wireBox(c.p.x - ex, c.p.y - 1, c.p.z - ez, c.p.x + ex, c.p.y + 12, c.p.z + ez);
        glBegin(GL_LINES);
        glVertex3f(c.p.x, c.p.y + 13, c.p.z);
        glVertex3f(c.p.x + s * 20, c.p.y + 13, c.p.z + co * 20);
        glEnd();
    }
    if (W->sizeX < WX || W->sizeZ < WZ) {  // map border
        glColor3f(1.f, 0.3f, 0.3f);
        wireBox(0, (float)GROUND, 0, (float)W->sizeX, (float)GROUND + 30, (float)W->sizeZ);
    }
    V3 ps = W->playerSpawn;
    glColor3f(1.f, 0.85f, 0.2f);
    wireBox(ps.x - 3, ps.y, ps.z - 3, ps.x + 3, ps.y + 18, ps.z + 3);
    // symmetry plane
    if (s_mirror) {
        glColor4f(1.f, 0.3f, 0.9f, 1.f);
        float x = (float)s_mirrorX + 0.5f;
        float z0 = g_edCam.z - 150.f, z1 = g_edCam.z + 150.f;
        glBegin(GL_LINES);
        for (int y = 0; y <= WY; y += 16) { glVertex3f(x, (float)y, z0); glVertex3f(x, (float)y, z1); }
        for (float z = z0; z <= z1; z += 16.f) { glVertex3f(x, 0, z); glVertex3f(x, (float)WY, z); }
        glEnd();
    }
    if (!s_haveTarget) return;
    // brush preview
    int c[3];
    bool place = s_tool != ED_PAINT && s_tool != ED_FILL && s_tool != ED_TERRAIN && !(g_rmb);
    for (int a = 0; a < 3; a++) c[a] = s_hit[a] + (place && s_tool != ED_WATER ? s_nrm[a] : 0);
    glColor3f(1.f, 1.f, 1.f);
    switch (s_tool) {
        case ED_CUBE:
        case ED_PAINT: {
            int lo = -(s_size - 1) / 2, hi = s_size / 2;
            if (s_tool == ED_PAINT) { lo = -s_size / 2; hi = s_size / 2; }
            wireBox((float)c[0] + lo, (float)c[1] + lo, (float)c[2] + lo, (float)c[0] + hi + 1, (float)c[1] + hi + 1, (float)c[2] + hi + 1);
            if (s_tool == ED_CUBE) {
                uint8_t col[3];
                voxelColor(curMat(), s_color >= 0 ? makeShade(s_color, 32) : SHADE_DEF, col);
                ghostBox((float)c[0] + lo, (float)c[1] + lo, (float)c[2] + lo, (float)c[0] + hi + 1, (float)c[1] + hi + 1, (float)c[2] + hi + 1,
                         col[0] / 255.f, col[1] / 255.f, col[2] / 255.f, 0.4f);
            }
            break;
        }
        case ED_SPHERE: {
            uint8_t col[3];
            voxelColor(curMat(), s_color >= 0 ? makeShade(s_color, 32) : SHADE_DEF, col);
            // translucent sphere preview: stacked slices
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            for (int dy = -s_size; dy <= s_size; dy++) {
                float rr = std::sqrt(std::max(0.f, (float)(s_size * s_size - dy * dy)));
                glColor4f(col[0] / 255.f, col[1] / 255.f, col[2] / 255.f, 0.18f);
                glBegin(GL_TRIANGLE_FAN);
                glVertex3f(c[0] + .5f, c[1] + dy + .5f, c[2] + .5f);
                for (int i = 0; i <= 24; i++) {
                    float a = i / 24.f * 6.2831f;
                    glVertex3f(c[0] + .5f + std::cos(a) * rr, c[1] + dy + .5f, c[2] + .5f + std::sin(a) * rr);
                }
                glEnd();
            }
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
            break;
        }
        case ED_BOX:
        case ED_ROOM:
        case ED_COPY:
        case ED_LINE:
        case ED_CYL:
            if (s_boxStarted) {
                int b[3];
                for (int a = 0; a < 3; a++) b[a] = s_hit[a] + (s_boxErase || s_tool == ED_COPY ? 0 : s_nrm[a]);
                glColor3f(s_boxErase ? 1.f : 0.4f, s_boxErase ? 0.4f : 1.f, s_tool == ED_COPY ? 1.f : 0.4f);
                if (s_tool == ED_LINE) {
                    glBegin(GL_LINES);
                    glVertex3f(s_boxA[0] + .5f, s_boxA[1] + .5f, s_boxA[2] + .5f);
                    glVertex3f(b[0] + .5f, b[1] + .5f, b[2] + .5f);
                    glEnd();
                } else if (s_tool == ED_CYL) {
                    int y1 = b[1] == s_boxA[1] ? s_boxA[1] + s_size * 4 : b[1];
                    wireBox((float)s_boxA[0] - s_size, (float)std::min(s_boxA[1], y1), (float)s_boxA[2] - s_size, (float)s_boxA[0] + s_size + 1,
                            (float)std::max(s_boxA[1], y1) + 1, (float)s_boxA[2] + s_size + 1);
                } else {
                    wireBoxI(s_boxA, b);
                    if (!s_boxErase && s_tool != ED_COPY) {
                        uint8_t col[3];
                        voxelColor(curMat(), s_color >= 0 ? makeShade(s_color, 32) : SHADE_DEF, col);
                        ghostBox((float)std::min(s_boxA[0], b[0]), (float)std::min(s_boxA[1], b[1]), (float)std::min(s_boxA[2], b[2]),
                                 (float)std::max(s_boxA[0], b[0]) + 1, (float)std::max(s_boxA[1], b[1]) + 1, (float)std::max(s_boxA[2], b[2]) + 1,
                                 col[0] / 255.f, col[1] / 255.f, col[2] / 255.f, 0.35f);
                    }
                }
            } else {
                wireBox((float)c[0], (float)c[1], (float)c[2], (float)c[0] + 1, (float)c[1] + 1, (float)c[2] + 1);
            }
            break;
        case ED_PASTE:
            if (!s_clip.m.empty()) {
                int o[3], w, d;
                pasteOrigin(o);
                pasteDims(w, d);
                glColor3f(0.4f, 0.8f, 1.f);
                wireBox((float)o[0], (float)o[1], (float)o[2], (float)(o[0] + w), (float)(o[1] + s_clip.sy), (float)(o[2] + d));
                ghostBox((float)o[0], (float)o[1], (float)o[2], (float)(o[0] + w), (float)(o[1] + s_clip.sy), (float)(o[2] + d), 0.4f, 0.8f, 1.f, 0.22f);
            }
            break;
        case ED_TERRAIN:
        case ED_SCATTER: {
            float rr = s_tool == ED_TERRAIN ? (float)std::max(2, s_size * 2) : (float)std::max(6, s_size * 6);
            glColor3f(0.6f, 1.f, 0.5f);
            glBegin(GL_LINE_LOOP);
            for (int i = 0; i < 48; i++) {
                float a = i / 48.f * 6.2831f;
                glVertex3f(c[0] + .5f + std::cos(a) * rr, c[1] + 1.1f, c[2] + .5f + std::sin(a) * rr);
            }
            glEnd();
            break;
        }
        case ED_FILL:
            glColor3f(1.f, 0.8f, 0.3f);
            wireBox((float)c[0], (float)c[1], (float)c[2], (float)c[0] + 1, (float)c[1] + 1, (float)c[2] + 1);
            break;
        case ED_WATER: {
            int r = std::max(1, s_size * 2);
            glColor3f(0.3f, 0.6f, 1.f);
            wireBox((float)c[0] - r, (float)c[1] + 1, (float)c[2] - r, (float)c[0] + r + 1, (float)c[1] + 1.05f, (float)c[2] + r + 1);
            break;
        }
        case ED_MARKER:
            if (s_marker < VT_COUNT) drawVehiclePreview(s_marker, V3((float)c[0] + .5f, (float)c[1] + (s_marker == VT_PLANE ? 4.f : 1.f), (float)c[2] + .5f), s_rot * 1.5708f, 0.5f);
            else ghostBox((float)c[0] - 3, (float)c[1], (float)c[2] - 3, (float)c[0] + 3, (float)c[1] + 16, (float)c[2] + 3, 1.f, 0.85f, 0.2f, 0.35f);
            break;
        case ED_PREFAB: {
            int ext, h;
            prefabExtent(s_prefab, ext, h);
            glColor3f(0.9f, 0.7f, 1.f);
            wireBox((float)c[0] - ext * 0.6f, (float)GROUND, (float)c[2] - ext * 0.6f, (float)c[0] + ext * 0.6f, (float)GROUND + h * 0.8f, (float)c[2] + ext * 0.6f);
            ghostBox((float)c[0] - ext * 0.6f, (float)GROUND, (float)c[2] - ext * 0.6f, (float)c[0] + ext * 0.6f, (float)GROUND + h * 0.8f, (float)c[2] + ext * 0.6f,
                     0.8f, 0.6f, 1.f, 0.2f);
            break;
        }
        default:
            wireBox((float)c[0] - 3, (float)c[1], (float)c[2] - 3, (float)c[0] + 3, (float)c[1] + 10, (float)c[2] + 3);
    }
}

void editorDrawUI() {
    float cx = g_w * 0.5f, cy = g_h * 0.5f;
    // crosshair
    glLineWidth(2.f);
    glColor4f(1, 1, 1, 0.9f);
    glBegin(GL_LINES);
    glVertex2f(cx - 8, cy); glVertex2f(cx + 8, cy);
    glVertex2f(cx, cy - 8); glVertex2f(cx, cy + 8);
    glEnd();
    // tool bar (clickable while the Tab panel is open)
    float bw = std::min(112.f, (g_w - 40.f) / ED_COUNT - 4.f), bh = 34, x0 = cx - (bw * ED_COUNT + 4 * (ED_COUNT - 1)) * 0.5f, y0 = g_h - 50.f;
    for (int i = 0; i < ED_COUNT; i++) {
        float x = x0 + i * (bw + 4);
        bool sel = i == s_tool;
        bool hv = s_palette && uiHover(x, y0, bw, bh);
        uiRect(x, y0, bw, bh, sel ? 0.3f : hv ? 0.2f : 0.f, sel ? 0.22f : hv ? 0.2f : 0.f, sel ? 0.08f : hv ? 0.22f : 0.f, sel ? 0.85f : 0.55f);
        if (sel) uiFrame(x, y0, bw, bh, 0.95f, 0.62f, 0.15f, 1.f);
        char b[48];
        if (i < 10) snprintf(b, sizeof(b), "%d %s", (i + 1) % 10, ED_TOOL_NAMES[i]);
        else snprintf(b, sizeof(b), "%s", ED_TOOL_NAMES[i]);
        drawText(x + 6, y0 + 22, b, 1, 1, 1, sel ? 1.f : 0.75f);
        if (hv && s_click) { s_tool = i; s_boxStarted = false; }
    }
    // material swatch + colour variant
    uint8_t m = curMat();
    uint8_t col[3];
    voxelColor(m, s_color >= 0 ? makeShade(s_color, 32) : SHADE_DEF, col);
    uiRect(20, g_h - 124.f, 56, 56, col[0] / 255.f, col[1] / 255.f, col[2] / 255.f, 1.f);
    uiFrame(20, g_h - 124.f, 56, 56, 1, 1, 1, 0.8f);
    char b[256];
    snprintf(b, sizeof(b), "%s - %s   colour: %s", g_mats[m].name, tierName(g_mats[m].hardness),
             s_color < 0 ? "pattern" : s_color == 0 ? "A" : s_color == 1 ? "B" : s_color == 2 ? "C" : "D");
    drawText(88, g_h - 104.f, b, 1, 1, 1);
    char eb[120] = "";
    if (s_tool == ED_PREFAB) snprintf(eb, sizeof(eb), "Prefab: %s  rot %d", prefabName(s_prefab), s_rot * 90);
    if (s_tool == ED_MARKER) snprintf(eb, sizeof(eb), "Spawn: %s  rot %d", markerName(s_marker), s_rot * 90);
    if (s_tool == ED_PASTE)
        snprintf(eb, sizeof(eb), "Clipboard: %s  rot %d%s", s_clip.m.empty() ? "empty" : s_clip.name, s_rot * 90, s_pasteMirror ? "  mirrored" : "");
    snprintf(b, sizeof(b), "Size %d   %s%s%s", s_size, eb, s_mirror ? "   [X-SYMMETRY]" : "", s_air ? "   [MID-AIR]" : "");
    drawText(88, g_h - 82.f, b, 1, 0.85f, 0.5f);
    if (s_boxStarted && s_haveTarget) {
        int d[3];
        for (int a = 0; a < 3; a++) d[a] = std::abs(s_hit[a] - s_boxA[a]) + 1;
        snprintf(b, sizeof(b), "%d x %d x %d  (%.1f x %.1f x %.1f m)", d[0], d[1], d[2], d[0] / 10.f, d[1] / 10.f, d[2] / 10.f);
        drawText(cx + 20, cy + 52, b, 0.6f, 1.f, 0.6f);
    }
    drawText(cx - uiTextW(ED_TOOL_HELP[s_tool]) * 0.5f, y0 - 12, ED_TOOL_HELP[s_tool], 1, 0.9f, 0.6f);
    drawText(14, 26, "MAP EDITOR   WASD fly, Space/C up/down, Shift fast, Z undo, Y redo, Tab tools & materials, Esc menu", 1, 1, 0.85f);
    drawText(14, 48, "Q/E material, V colour, G pick, X symmetry, F mid-air, R rotate, M mirror, -/= tool", 0.8f, 0.8f, 0.85f);
    if (s_haveTarget) {
        snprintf(b, sizeof(b), "%d, %d, %d  %s", s_hit[0], s_hit[1], s_hit[2], g_mats[W->get(s_hit[0], s_hit[1], s_hit[2])].name);
        drawText(cx + 20, cy + 30, b, 0.85f, 0.9f, 1.f);
    }
    if (s_statusT > 0) drawText(cx - uiTextW(s_status) * 0.5f, cy - 60, s_status, 0.6f, 1.f, 0.6f, std::min(1.f, s_statusT));
    // Tab panel: materials and colour variants
    if (s_palette) {
        uiRect(0, 0, (float)g_w, (float)g_h - 60.f, 0, 0, 0, 0.6f);
        int cols = 6;
        float cw = 200, ch = 58, px = cx - cols * (cw + 8) * 0.5f, py = 120;
        drawTextBig(cx - 3.5f * g_bigW, 100, "MATERIALS", 1, 1, 1);
        for (int i = 0; i < NPAL; i++) {
            float x = px + (i % cols) * (cw + 8), y = py + (i / cols) * (ch + 8);
            bool hv = uiHover(x, y, cw, ch);
            uiRect(x, y, cw, ch, hv ? 0.25f : 0.1f, hv ? 0.25f : 0.1f, hv ? 0.28f : 0.12f, 0.92f);
            if (i == s_matIdx) uiFrame(x, y, cw, ch, 0.95f, 0.62f, 0.15f, 1.f);
            for (int v = 0; v < 4; v++) {  // the 4 colour variants of the material
                voxelColor(PALETTE[i], makeShade(v, 32), col);
                uiRect(x + 8 + (v & 1) * 21, y + 8 + (v >> 1) * 21, 20, 20, col[0] / 255.f, col[1] / 255.f, col[2] / 255.f, 1.f);
            }
            const MaterialInfo& mi = g_mats[PALETTE[i]];
            drawText(x + 60, y + 22, mi.name, 1, 1, 1);
            const char* tier = mi.hardness >= 99 ? "unbreakable" : mi.hardness >= 6 ? "explosives only" : mi.hardness >= 5 ? "hard" : mi.hardness >= 3 ? "medium" : "soft";
            snprintf(b, sizeof(b), "%s, %.1f kg%s", tier, mi.density, mi.flammable > 0 ? ", burns" : "");
            drawText(x + 60, y + 44, b, 0.7f, 0.75f, 0.8f);
            if (hv && s_click) s_matIdx = i;
        }
        float vy = py + ((NPAL + cols - 1) / cols) * (ch + 8) + 16;
        drawText(px, vy + 18, "Colour:", 1, 1, 1);
        const char* cn[5] = {"Pattern", "A", "B", "C", "D"};
        for (int v = -1; v < 4; v++) {
            float x = px + 90 + (v + 1) * 110;
            bool hv = uiHover(x, vy, 100, 30);
            uiRect(x, vy, 100, 30, hv ? 0.3f : 0.12f, hv ? 0.3f : 0.12f, hv ? 0.32f : 0.14f, 0.95f);
            if (v >= 0) {
                voxelColor(curMat(), makeShade(v, 32), col);
                uiRect(x + 6, vy + 6, 18, 18, col[0] / 255.f, col[1] / 255.f, col[2] / 255.f, 1.f);
            }
            if (v == s_color) uiFrame(x, vy, 100, 30, 0.95f, 0.62f, 0.15f, 1.f);
            drawText(x + 32, vy + 21, cn[v + 1], 1, 1, 1);
            if (hv && s_click) s_color = v;
        }
        drawText(px, vy + 64, "Click a material / colour / tool below.  Tab - close", 0.8f, 0.8f, 0.85f);
        // prefab / spawn pickers
        uint8_t cm = curMat();
        bool customOpen = cm >= M_CUSTOM0 && cm <= M_CUSTOM5;
        if (s_tool == ED_PREFAB || s_tool == ED_MARKER) {
            float ly = vy + (customOpen ? 290.f : 90.f);
            bool pf = s_tool == ED_PREFAB;
            int n = pf ? prefabCount() : NMARK;
            drawText(px, ly - 8, pf ? "Prefabs:" : "Spawn points:", 1.f, 0.8f, 0.4f);
            for (int k = 0; k < n; k++) {
                float bx = px + (k % 6) * (cw + 8), by = ly + (k / 6) * 34;
                if (uiButton(pf ? prefabName(k) : markerName(k), bx, by, cw, 28, pf ? s_prefab == k : s_marker == k)) {
                    if (pf) s_prefab = k;
                    else s_marker = k;
                }
            }
        }
        // user material editor: colour, behaviour of a base material, strength / weight, burns
        if (customOpen) {
            CustomMat& c = g_custom[cm - M_CUSTOM0];
            float ey = vy + 84, ex = px;
            uiRect(ex - 8, ey - 6, cols * (cw + 8), 196, 0.08f, 0.08f, 0.1f, 0.92f);
            snprintf(b, sizeof(b), "%s  -  your own material", g_mats[cm].name);
            drawText(ex, ey + 14, b, 1.f, 0.8f, 0.4f);
            bool changed = false;
            const char* chn[3] = {"Red", "Green", "Blue"};
            auto slider = [&](float sx, float sy, const char* label, float v01, float r, float g, float bl) -> float {
                drawText(sx, sy + 14, label, 0.9f, 0.9f, 0.95f);
                float bx = sx + 90, bw = 260;
                uiRect(bx, sy, bw, 18, 0.f, 0.f, 0.f, 0.6f);
                uiRect(bx, sy, bw * v01, 18, r, g, bl, 0.95f);
                if (g_lmb && uiHover(bx - 4, sy - 4, bw + 8, 26)) return std::max(0.f, std::min(1.f, (g_mx - bx) / bw));
                return -1.f;
            };
            for (int k = 0; k < 3; k++) {
                float nv = slider(ex, ey + 30 + k * 28, chn[k], c.rgb[k] / 255.f, k == 0, k == 1, k == 2);
                if (nv >= 0 && (uint8_t)(nv * 255) != c.rgb[k]) { c.rgb[k] = (uint8_t)(nv * 255); changed = true; }
            }
            uiRect(ex + 360, ey + 30, 64, 76, c.rgb[0] / 255.f, c.rgb[1] / 255.f, c.rgb[2] / 255.f, 1.f);
            float sv = slider(ex, ey + 30 + 3 * 28, "Strength", (std::log2(c.strengthMul) + 3.f) / 6.f, 0.9f, 0.6f, 0.2f);
            if (sv >= 0) { c.strengthMul = std::exp2(sv * 6.f - 3.f); changed = true; }
            float dv = slider(ex, ey + 30 + 4 * 28, "Weight", (std::log2(c.densityMul) + 3.f) / 6.f, 0.5f, 0.7f, 0.9f);
            if (dv >= 0) { c.densityMul = std::exp2(dv * 6.f - 3.f); changed = true; }
            snprintf(b, sizeof(b), "x%.2f   x%.2f", c.strengthMul, c.densityMul);
            drawText(ex + 360, ey + 136, b, 0.8f, 0.8f, 0.85f);
            // base behaviour
            static const uint8_t BASES[] = {M_CONCRETE, M_BRICK, M_WOOD, M_METAL, M_GLASS, M_PLASTIC, M_ROCK, M_RUBBER, M_FABRIC, M_ICE, M_HEAVYMETAL, M_HARDMETAL};
            float bx0 = ex + 460;
            drawText(bx0, ey + 14, "Behaves like:", 0.9f, 0.9f, 0.95f);
            for (int k = 0; k < (int)sizeof(BASES); k++) {
                float bx = bx0 + (k % 4) * 156, by = ey + 26 + (k / 4) * 34;
                if (uiButton(g_mats[BASES[k]].name, bx, by, 150, 28, c.base == BASES[k])) { c.base = BASES[k]; changed = true; }
            }
            if (uiButton(c.flammable ? "Burns: yes" : "Burns: like base", bx0, ey + 132, 200, 28, c.flammable != 0)) {
                c.flammable = !c.flammable;
                changed = true;
            }
            const MaterialInfo& mi = g_mats[cm];
            snprintf(b, sizeof(b), "%s, %.1f kg/voxel, carries %.0f kg", tierName(mi.hardness), mi.density, mi.strength);
            drawText(bx0 + 210, ey + 152, b, 0.7f, 0.75f, 0.8f);
            static bool s_recolor = false;
            if (changed) {
                applyCustomMats();
                s_recolor = true;
            }
            if (s_recolor && !g_lmb) {  // remesh once the slider is let go
                s_recolor = false;
                W->markAllDirty();
            }
        }
    }
}

// Esc menu of the editor
void editorMenuUI(float cx, float cy) {
    uiRect(0, 0, (float)g_w, (float)g_h, 0, 0, 0, 0.55f);
    drawTextBig(cx - 5 * g_bigW, cy - 270, "MAP EDITOR", 1, 1, 1);
    float y = cy - 215, x = cx - 160, w = 320, h = 40, st = 48;
    char b[96];
    if (uiButton("Continue editing", x, y, w, h)) {
        g_state = GS_EDITOR;
        setCapture(true);
    }
    // the editor works on the current world slot
    auto ensureSlot = [&]() {
        if (g_curSlot >= 0) return true;
        int i = worldCreate("Edited world", 0, 2, 1);
        if (i < 0) { status("All 10 world slots are used - delete one in the Worlds menu"); return false; }
        for (int s = 0; s < NWSIZES; s++)
            if (WORLD_SIZES[s][0] == WX && WORLD_SIZES[s][1] == WZ) g_slots[i].size = s;
        g_curSlot = i;
        return true;
    };
    snprintf(b, sizeof(b), "World: %s", g_curSlot >= 0 ? g_slots[g_curSlot].name.c_str() : "(not saved yet)");
    drawText(x, y + st + 26, b, 0.8f, 0.9f, 1.f);
    if (uiButton("Save world", x, y + st * 2, w, h) && ensureSlot()) {
        bool ok = saveMap(worldMapPath(g_curSlot).c_str());
        worldsScan();
        status(ok ? "World saved" : "Could not save the world");
    }
    if (uiButton("Undo all: reload the saved world", x, y + st * 3, w, h)) {
        if (g_curSlot >= 0 && loadMap(worldMapPath(g_curSlot).c_str())) {
            editorEnter(false);
            status("World reloaded");
        } else {
            status("Nothing saved yet");
        }
    }
    if (uiButton("Import .vox model", x, y + st * 4, w, h)) {
        importNextVox();
        g_state = GS_EDITOR;
        setCapture(true);
    }
    int nsx = std::min(WX, MAP_SIZES[s_newSize][0]), nsz = std::min(WZ, MAP_SIZES[s_newSize][1]);
    snprintf(b, sizeof(b), "New empty map  %dx%d m", nsx / 10, nsz / 10);
    if (uiButton(b, x, y + st * 5, w - 46, h)) editorEnter(true);
    if (uiButton(">", x + w - 40, y + st * 5, 40, h)) s_newSize = (s_newSize + 1) % NMAPSIZES;
    if (uiButton("New random world (new seed)", x, y + st * 6, w, h)) {
        structReset();
        W->generateRandom((uint32_t)GetTickCount() | 1);
        editorEnter(false);
    }
    if (uiButton("Save and play this world", x, y + st * 7, w, h) && ensureSlot()) {
        if (saveMap(worldMapPath(g_curSlot).c_str())) {
            g_modMapPath[0] = 0;
            worldsScan();
            resetGame();
            g_state = GS_PLAY;
            setCapture(true);
        } else {
            status("Could not save the world");
        }
    }
    if (uiButton("Exit to main menu", x, y + st * 8, w, h)) {
        g_state = GS_MENU;
        g_menuPage = 0;
        resetGame();
    }
    if (s_statusT > 0) drawText(cx - uiTextW(s_status) * 0.5f, y + st * 9 + 20, s_status, 0.6f, 1.f, 0.6f);
}
