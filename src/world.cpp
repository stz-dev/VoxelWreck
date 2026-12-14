#include "world.h"
#include "vehicle.h"
#include <algorithm>
#include <cmath>
#define P4C(r, g, b) r, g, b

#define P4(a, b, c, d) {{a}, {b}, {c}, {d}}
MaterialInfo g_mats[M_COUNT] = {
    // name, palette, var, hardness, density, friction, restitution, breakSpeed, strength(kg), flammable, burnTime
    {"Air", P4(P4C(0, 0, 0), P4C(0, 0, 0), P4C(0, 0, 0), P4C(0, 0, 0)), 0.f, 0, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f},
    {"Bedrock", P4(P4C(55, 55, 60), P4C(48, 48, 52), P4C(62, 60, 64), P4C(52, 54, 58)), 0.10f, 99, 3.0f, 0.9f, 0.05f, 1e9f, 1e9f, 0.f, 0.f},
    {"Dirt", P4(P4C(110, 80, 55), P4C(95, 70, 48), P4C(122, 92, 62), P4C(100, 86, 64)), 0.15f, 2, 1.5f, 0.9f, 0.02f, 260.f, 400.f, 0.f, 0.f},
    {"Grass", P4(P4C(88, 132, 62), P4C(74, 118, 50), P4C(104, 144, 68), P4C(132, 140, 66)), 0.12f, 2, 1.4f, 0.9f, 0.02f, 260.f, 400.f, 0.f, 0.f},
    {"Concrete", P4(P4C(165, 162, 154), P4C(146, 144, 138), P4C(178, 174, 166), P4C(138, 142, 128)), 0.07f, 4, 2.4f, 0.8f, 0.10f, 190.f, 3200.f, 0.f, 0.f},
    {"Brick", P4(P4C(158, 72, 55), P4C(138, 58, 44), P4C(172, 90, 66), P4C(196, 190, 178)), 0.15f, 3, 1.9f, 0.8f, 0.10f, 140.f, 1500.f, 0.f, 0.f},
    {"Wood", P4(P4C(152, 110, 68), P4C(134, 94, 56), P4C(168, 126, 82), P4C(118, 82, 48)), 0.14f, 2, 0.6f, 0.6f, 0.25f, 160.f, 700.f, 0.55f, 10.f},
    {"Glass", P4(P4C(175, 215, 235), P4C(168, 210, 232), P4C(182, 220, 238), P4C(170, 212, 228)), 0.03f, 1, 2.5f, 0.3f, 0.15f, 28.f, 150.f, 0.f, 0.f},
    {"Metal", P4(P4C(92, 104, 120), P4C(80, 90, 104), P4C(110, 118, 130), P4C(128, 80, 52)), 0.08f, 5, 7.8f, 0.4f, 0.20f, 1e9f, 20000.f, 0.f, 0.f},
    {"Leaves", P4(P4C(62, 112, 46), P4C(50, 98, 38), P4C(76, 126, 52), P4C(98, 122, 42)), 0.18f, 1, 0.1f, 0.9f, 0.05f, 40.f, 90.f, 1.0f, 1.6f},
    {"Roof tiles", P4(P4C(126, 48, 40), P4C(108, 40, 34), P4C(142, 60, 46), P4C(94, 40, 36)), 0.14f, 2, 1.8f, 0.7f, 0.10f, 100.f, 400.f, 0.05f, 6.f},
    {"Plaster", P4(P4C(218, 208, 188), P4C(204, 194, 176), P4C(228, 220, 204), P4C(186, 178, 162)), 0.05f, 2, 1.2f, 0.7f, 0.05f, 85.f, 500.f, 0.f, 0.f},
    {"Asphalt", P4(P4C(58, 58, 63), P4C(50, 50, 55), P4C(68, 68, 72), P4C(74, 70, 64)), 0.12f, 4, 2.2f, 0.9f, 0.05f, 320.f, 3000.f, 0.f, 0.f},
    {"Sand", P4(P4C(204, 184, 134), P4C(188, 168, 120), P4C(214, 196, 146), P4C(176, 160, 122)), 0.10f, 1, 1.6f, 0.9f, 0.02f, 200.f, 300.f, 0.f, 0.f},
    {"Charcoal", P4(P4C(42, 36, 32), P4C(30, 26, 24), P4C(54, 46, 40), P4C(70, 44, 30)), 0.20f, 1, 0.3f, 0.7f, 0.05f, 60.f, 160.f, 0.f, 0.f},
    {"Lamp", P4(P4C(255, 236, 190), P4C(255, 236, 190), P4C(255, 236, 190), P4C(255, 236, 190)), 0.0f, 1, 2.0f, 0.4f, 0.10f, 30.f, 300.f, 0.f, 0.f},
    {"Rubber", P4(P4C(32, 32, 34), P4C(26, 26, 28), P4C(40, 40, 42), P4C(36, 34, 34)), 0.10f, 3, 1.2f, 1.1f, 0.45f, 1e9f, 2000.f, 0.25f, 12.f},
    {"Fabric", P4(P4C(150, 58, 58), P4C(64, 82, 150), P4C(120, 118, 108), P4C(86, 128, 80)), 0.10f, 1, 0.3f, 0.9f, 0.05f, 1e9f, 120.f, 0.9f, 5.f},
    {"Hard metal", P4(P4C(62, 70, 84), P4C(54, 62, 76), P4C(74, 82, 96), P4C(90, 70, 50)), 0.06f, 99, 7.8f, 0.4f, 0.15f, 1e9f, 1e7f, 0.f, 0.f},
    {"Hard masonry", P4(P4C(120, 118, 112), P4C(108, 106, 100), P4C(132, 130, 122), P4C(96, 98, 90)), 0.08f, 99, 2.6f, 0.8f, 0.08f, 1e9f, 1e7f, 0.f, 0.f},
    {"Rock", P4(P4C(112, 108, 100), P4C(96, 92, 86), P4C(128, 124, 114), P4C(86, 90, 78)), 0.16f, 4, 2.7f, 0.85f, 0.08f, 220.f, 5000.f, 0.f, 0.f},
    {"Ice", P4(P4C(200, 228, 245), P4C(186, 218, 240), P4C(214, 236, 250), P4C(170, 206, 232)), 0.05f, 2, 0.9f, 0.05f, 0.10f, 60.f, 400.f, 0.f, 0.f},
    {"Plastic", P4(P4C(220, 220, 214), P4C(200, 60, 50), P4C(60, 120, 200), P4C(240, 200, 60)), 0.04f, 2, 1.0f, 0.5f, 0.35f, 1e9f, 350.f, 0.35f, 6.f},
    {"Heavy metal", P4(P4C(70, 74, 78), P4C(60, 64, 68), P4C(82, 86, 90), P4C(110, 76, 52)), 0.07f, 6, 9.0f, 0.4f, 0.15f, 1e9f, 60000.f, 0.f, 0.f},
    {"Car paint", P4(P4C(168, 28, 30), P4C(36, 72, 168), P4C(222, 222, 218), P4C(232, 176, 36)), 0.04f, 4, 6.0f, 0.5f, 0.2f, 1e9f, 20000.f, 0.f, 0.f},
    {"Custom 1"}, {"Custom 2"}, {"Custom 3"}, {"Custom 4"}, {"Custom 5"}, {"Custom 6"},
    {"Wire", P4(P4C(170, 62, 40), P4C(150, 52, 34), P4C(186, 78, 50), P4C(132, 46, 30)), 0.05f, 1, 0.4f, 0.6f, 0.1f, 40.f, 60.f, 0.05f, 2.f},
};

CustomMat g_custom[NCUSTOM];
static const char* CUSTOM_NAMES[NCUSTOM] = {"Custom 1", "Custom 2", "Custom 3", "Custom 4", "Custom 5", "Custom 6"};
static bool s_customInit = [] {
    const uint8_t cols[NCUSTOM][3] = {{200, 120, 60}, {70, 150, 90}, {80, 110, 200}, {210, 200, 80}, {160, 80, 170}, {60, 60, 64}};
    const uint8_t bases[NCUSTOM] = {M_CONCRETE, M_WOOD, M_METAL, M_PLASTIC, M_BRICK, M_ROCK};
    for (int i = 0; i < NCUSTOM; i++) {
        for (int k = 0; k < 3; k++) g_custom[i].rgb[k] = cols[i][k];
        g_custom[i].base = bases[i];
    }
    applyCustomMats();
    return true;
}();

void applyCustomMats() {
    for (int i = 0; i < NCUSTOM; i++) {
        CustomMat& c = g_custom[i];
        if (c.base == 0 || c.base >= M_CUSTOM0) c.base = M_CONCRETE;
        c.strengthMul = std::max(0.1f, std::min(10.f, c.strengthMul));
        c.densityMul = std::max(0.1f, std::min(10.f, c.densityMul));
        MaterialInfo mi = g_mats[c.base];
        mi.name = CUSTOM_NAMES[i];
        static const float V[4] = {1.f, 0.9f, 1.08f, 0.95f};
        for (int p = 0; p < 4; p++)
            for (int k = 0; k < 3; k++) mi.pal[p][k] = (uint8_t)std::min(255.f, c.rgb[k] * V[p]);
        mi.var = std::min(mi.var, 0.08f);
        mi.density *= c.densityMul;
        if (mi.strength < 1e8f) mi.strength *= c.strengthMul;
        if (mi.breakSpeed < 1e8f) mi.breakSpeed *= std::sqrt(c.strengthMul);
        if (mi.hardness < 99) mi.hardness = std::max(1, std::min(6, mi.hardness + (c.strengthMul >= 3.f ? 1 : c.strengthMul <= 0.4f ? -1 : 0)));
        if (c.flammable) {
            mi.flammable = std::max(mi.flammable, 0.5f);
            mi.burnTime = std::max(mi.burnTime, 8.f);
        }
        g_mats[M_CUSTOM0 + i] = mi;
    }
}

const int FACE_N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
const int FACE_U[6][3] = {{0, 1, 0}, {0, 0, 1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {0, 1, 0}};
const int FACE_V[6][3] = {{0, 0, 1}, {0, 1, 0}, {1, 0, 0}, {0, 0, 1}, {0, 1, 0}, {1, 0, 0}};

uint32_t hash3(int x, int y, int z) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

void voxelColor(uint8_t m, uint8_t s, uint8_t out[3]) {
    const MaterialInfo& mi = g_mats[m];
    const uint8_t* c = mi.pal[s >> 6];
    float f = 1.f + ((int)(s & 63) - 32) / 32.f * mi.var;
    for (int i = 0; i < 3; i++) out[i] = (uint8_t)std::min(255.f, std::max(0.f, c[i] * f));
}

// Procedural "texture" for each material: palette index + brightness per voxel.
uint8_t shadeFor(uint8_t m, int x, int y, int z) {
    uint32_t h = hash3(x, y, z);
    int jit = (int)(h % 24) - 12;
    switch (m) {
        case M_BRICK: {
            int row = y / 3;
            int off = (row & 1) * 3;
            int hh = x + z + off;
            if (y % 3 == 0 || hh % 6 == 0) return makeShade(3, 32 + jit / 3);  // mortar
            uint32_t bh = hash3(hh / 6, row, 7);
            return makeShade((int)(bh % 3), 18 + (int)(bh % 28) + jit / 4);
        }
        case M_WOOD: {
            int plank = (x + z) / 4;
            uint32_t ph = hash3(plank, y / 10, 3);
            int grain = (int)(std::sin((y + (int)(ph % 7)) * 1.7f) * 6.f);
            return makeShade((int)(ph % 3), 26 + (int)(ph % 14) + grain + jit / 4);
        }
        case M_ROOF: {
            int tile = ((x / 4) + (y & 1) * 2);
            uint32_t th = hash3(tile, y, 11);
            return makeShade((int)(th % 3), 20 + (int)(th % 30));
        }
        case M_CONCRETE: {
            uint32_t big = hash3(x / 7, y / 5, z / 7);
            int pal = (big % 6 == 0) ? 1 : (big % 11 == 0) ? 2 : 0;
            if (y < GROUND + 3 && h % 3 == 0) pal = 3;  // damp / moss at the base
            return makeShade(pal, 32 + jit / 2);
        }
        case M_GRASS: {
            uint32_t patch = hash3(x / 5, 0, z / 5);
            int pal = (patch % 4 == 0) ? 1 : 0;
            if (h % 13 == 0) pal = 3;
            if (h % 29 == 0) pal = 2;
            return makeShade(pal, 32 + jit);
        }
        case M_DIRT:
        case M_SAND:
            return makeShade((int)(h % 7 == 0 ? 3 : h % 3), 32 + jit);
        case M_METAL: {
            int pal = ((x / 6 + z / 6 + y / 8) & 1);
            if (hash3(x / 3, y / 3, z / 3) % 14 == 0) pal = 3;  // rust
            return makeShade(pal, 32 + jit / 3);
        }
        case M_LEAVES:
            return makeShade((int)(h % 4), 32 + jit);
        case M_FABRIC:
        case M_PLASTIC:
            return makeShade(0, 32 + jit / 3);
        case M_ROCK:
        case M_HARDMASONRY: {
            uint32_t big = hash3(x / 5, y / 4, z / 5);
            return makeShade((int)(big % 3), 32 + jit);
        }
        case M_HARDMETAL:
        case M_HEAVYMETAL:
            return makeShade(((x / 8 + z / 8 + y / 10) & 1), 32 + jit / 4);
        default:
            return makeShade(0, 32 + jit / 2);
    }
}
int WX = 1536, WZ = 1024;
int NCX = 1536 / CS, NCZ = 1024 / CS, NCHUNK = NCX * NCY * NCZ;
void setWorldDims(int wx, int wz) {
    WX = std::max(256, std::min(2048, wx / 64 * 64));
    WZ = std::max(256, std::min(2048, wz / 64 * 64));
    NCX = WX / CS;
    NCZ = WZ / CS;
    NCHUNK = NCX * NCY * NCZ;
}
int World::HeatGrid::chunkOf(int wi) {
    int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
    return ((y / CS) * NCZ + z / CS) * NCX + x / CS;
}
int World::HeatGrid::local(int wi) {
    int x = wi % WX, z = (wi / WX) % WZ, y = wi / (WX * WZ);
    return ((z % CS) * CS + (y % CS)) * CS + (x % CS);  // same layout as the GPU upload buffer
}
World::World() {
    mat.assign((size_t)WX * WY * WZ, 0);
    shade.assign((size_t)WX * WY * WZ, SHADE_DEF);
    heat.blocks.resize(NCHUNK);
    waterH.assign(WX * WZ, 0);
    texDirty.assign(NCHUNK, 1);
    dirty.assign(NCHUNK, 1);
    CBX = WX / CB;
    CBZ = WZ / CB;
    coarse.assign(CBX * CBY * CBZ, 1);
    coarseDirty.assign(NCHUNK, 1);
}

void World::markDirtyBox(int x0, int y0, int z0, int x1, int y1, int z1) {
    if (changedBoxes.size() < 512) changedBoxes.push_back({x0, y0, z0, x1, y1, z1});
    else {  // too many: merge into the last box
        auto& c = changedBoxes.back();
        c = {std::min(c[0], x0), std::min(c[1], y0), std::min(c[2], z0), std::max(c[3], x1), std::max(c[4], y1), std::max(c[5], z1)};
    }
    int cx0 = std::max(0, x0 / CS), cy0 = std::max(0, y0 / CS), cz0 = std::max(0, z0 / CS);
    int cx1 = std::min(NCX - 1, std::max(0, x1) / CS), cy1 = std::min(NCY - 1, std::max(0, y1) / CS), cz1 = std::min(NCZ - 1, std::max(0, z1) / CS);
    for (int cy = cy0; cy <= cy1; cy++)
        for (int cz = cz0; cz <= cz1; cz++)
            for (int cx = cx0; cx <= cx1; cx++) {
                int ci = (cy * NCZ + cz) * NCX + cx;
                dirty[ci] = 1;
                coarseDirty[ci] = 1;
                texDirty[ci] = 1;
                // conservatively mark coarse blocks as occupied until recomputed
            }
    int bx0 = std::max(0, x0 / CB), by0 = std::max(0, y0 / CB), bz0 = std::max(0, z0 / CB);
    int bx1 = std::min(CBX - 1, std::max(0, x1) / CB), by1 = std::min(CBY - 1, std::max(0, y1) / CB), bz1 = std::min(CBZ - 1, std::max(0, z1) / CB);
    for (int y = by0; y <= by1; y++)
        for (int z = bz0; z <= bz1; z++)
            for (int x = bx0; x <= bx1; x++) coarse[(y * CBZ + z) * CBX + x] = 1;
}

void World::markAllDirty() {
    std::fill(dirty.begin(), dirty.end(), 1);
    std::fill(coarseDirty.begin(), coarseDirty.end(), 1);
    std::fill(texDirty.begin(), texDirty.end(), 1);
}

void World::updateCoarse() {
    for (int ci = 0; ci < NCHUNK; ci++) {
        if (!coarseDirty[ci]) continue;
        coarseDirty[ci] = 0;
        int cx = ci % NCX, cz = (ci / NCX) % NCZ, cy = ci / (NCX * NCZ);
        for (int by = cy * CS / CB; by < (cy + 1) * CS / CB; by++)
            for (int bz = cz * CS / CB; bz < (cz + 1) * CS / CB; bz++)
                for (int bx = cx * CS / CB; bx < (cx + 1) * CS / CB; bx++) {
                    uint8_t any = 0;
                    for (int y = by * CB; y < by * CB + CB && !any; y++)
                        for (int z = bz * CB; z < bz * CB + CB && !any; z++) {
                            const uint8_t* row = &mat[idx(bx * CB, y, z)];
                            for (int x = 0; x < CB; x++)
                                if (row[x]) { any = 1; break; }
                        }
                    coarse[(by * CBZ + bz) * CBX + bx] = any;
                }
    }
}

bool World::coarseEmpty(const V3& mn, const V3& mx) const {
    int x0 = (int)std::floor(mn.x), y0 = (int)std::floor(mn.y), z0 = (int)std::floor(mn.z);
    int x1 = (int)std::floor(mx.x), y1 = (int)std::floor(mx.y), z1 = (int)std::floor(mx.z);
    if (x0 < 0 || z0 < 0 || y0 < 0 || x1 >= WX || z1 >= WZ) return false;  // walls / floor
    if (y0 >= WY) return true;
    y1 = std::min(y1, WY - 1);
    for (int y = y0 / CB; y <= y1 / CB; y++)
        for (int z = z0 / CB; z <= z1 / CB; z++)
            for (int x = x0 / CB; x <= x1 / CB; x++)
                if (coarse[(y * CBZ + z) * CBX + x]) return false;
    return true;
}

void World::meshChunk(int ci, std::vector<Vtx>& out) const {
    int cx = ci % NCX, cz = (ci / NCX) % NCZ, cy = ci / (NCX * NCZ);
    auto g = [this](int x, int y, int z) -> uint16_t {
        if (inside(x, y, z)) {
            int i = idx(x, y, z);
            uint8_t m = mat[i];
            return m ? (uint16_t)(m | (shade[i] << 8)) : 0;
        }
        return y >= WY ? 0 : (uint16_t)M_BEDROCK;
    };
    meshRegion(cx * CS, cy * CS, cz * CS, cx * CS + CS, cy * CS + CS, cz * CS + CS, g, out);
}

void World::meshChunkLod(int ci, int s, std::vector<Vtx>& out) const {
    int cx = ci % NCX, cz = (ci / NCX) % NCZ, cy = ci / (NCX * NCZ);
    const int n = CS / s, N = n + 2;  // one border cell on every side for culling and AO
    const int ox = cx * CS - s, oy = cy * CS - s, oz = cz * CS - s;
    static std::vector<uint16_t> cell;
    static std::vector<uint32_t> ccol;
    cell.assign(N * N * N, 0);
    ccol.assign(N * N * N, 0);
    const int full = s * s * s;
    for (int j = 0; j < N; j++)
        for (int k = 0; k < N; k++)
            for (int i = 0; i < N; i++) {
                int cnt[M_COUNT] = {0}, tot = 0, r = 0, g = 0, b = 0;
                bool border = i == 0 || j == 0 || k == 0 || i == N - 1 || j == N - 1 || k == N - 1;
                for (int y = oy + j * s; y < oy + j * s + s; y++)
                    for (int z = oz + k * s; z < oz + k * s + s; z++)
                        for (int x = ox + i * s; x < ox + i * s + s; x++) {
                            uint8_t m, sh = SHADE_DEF;
                            if (inside(x, y, z)) {
                                int vi = idx(x, y, z);
                                m = mat[vi];
                                sh = shade[vi];
                            } else
                                m = y >= WY ? 0 : (uint8_t)M_BEDROCK;
                            if (!m) continue;
                            cnt[m]++;
                            tot++;
                            if (!border) {
                                uint8_t c[3];
                                voxelColor(m, sh, c);
                                r += c[0]; g += c[1]; b += c[2];
                            }
                        }
                if (tot * 4 < full) continue;  // mostly air: dropped (a 1-voxel wall still fills a quarter)
                int best = 1;
                for (int m = 2; m < M_COUNT; m++)
                    if (cnt[m] > cnt[best]) best = m;
                int ci2 = (j * N + k) * N + i;
                cell[ci2] = (uint16_t)best;
                if (tot && !border) ccol[ci2] = (uint32_t)(r / tot) | (uint32_t)(g / tot) << 8 | (uint32_t)(b / tot) << 16;
            }
    size_t start = out.size();
    auto get = [&](int i, int j, int k) -> uint16_t { return cell[(j * N + k) * N + i]; };
    auto col = [&](int i, int j, int k, uint16_t, uint8_t* c) {
        uint32_t v = ccol[(j * N + k) * N + i];
        c[0] = (uint8_t)v; c[1] = (uint8_t)(v >> 8); c[2] = (uint8_t)(v >> 16);
    };
    meshRegionC(1, 1, 1, N - 1, N - 1, N - 1, get, col, out);
    for (size_t q = start; q < out.size(); q++) {
        out[q].x = ox + out[q].x * s;
        out[q].y = oy + out[q].y * s;
        out[q].z = oz + out[q].z * s;
    }
}

bool World::raycast(V3 o, V3 d, float maxT, int hit[3], int nrm[3], float& tOut) const {
    int p[3] = {(int)std::floor(o.x), (int)std::floor(o.y), (int)std::floor(o.z)};
    int step[3];
    float tMax[3], tDelta[3];
    for (int a = 0; a < 3; a++) {
        if (d[a] > 0) {
            step[a] = 1;
            tDelta[a] = 1.f / d[a];
            tMax[a] = (p[a] + 1 - o[a]) * tDelta[a];
        } else if (d[a] < 0) {
            step[a] = -1;
            tDelta[a] = -1.f / d[a];
            tMax[a] = (o[a] - p[a]) * tDelta[a];
        } else {
            step[a] = 0;
            tDelta[a] = 1e30f;
            tMax[a] = 1e30f;
        }
    }
    float t = 0;
    int lastAxis = 1;
    for (int it = 0; it < 4000; it++) {
        if (inside(p[0], p[1], p[2]) && mat[idx(p[0], p[1], p[2])]) {
            hit[0] = p[0]; hit[1] = p[1]; hit[2] = p[2];
            nrm[0] = nrm[1] = nrm[2] = 0;
            nrm[lastAxis] = -step[lastAxis];
            tOut = t;
            return true;
        }
        int a = 0;
        if (tMax[1] < tMax[a]) a = 1;
        if (tMax[2] < tMax[a]) a = 2;
        t = tMax[a];
        if (t > maxT) return false;
        p[a] += step[a];
        tMax[a] += tDelta[a];
        lastAxis = a;
        if (p[1] < 0 || p[1] >= WY + 64 || p[0] < -1 || p[0] > WX || p[2] < -1 || p[2] > WZ) return false;
    }
    return false;
}

void World::findFloating(int x0, int y0, int z0, int x1, int y1, int z1, std::vector<std::vector<int>>& comps, int maxVisit) {
    x0 = std::max(0, x0); y0 = std::max(0, y0); z0 = std::max(0, z0);
    x1 = std::min(WX - 1, x1); y1 = std::min(WY - 1, y1); z1 = std::min(WZ - 1, z1);
    stamp.reset();
    const uint32_t base = 1;
    std::vector<char> grounded;
    std::vector<int> compOf;  // id - base -> index in comps (floating components only)
    std::vector<int> stack, list;
    // push order: down is pushed last so it is explored first (fast ground search)
    static const int NB[6][3] = {{0, 1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}};
    // pass 1: structural voxels, connected only where the materials bond
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                int si = idx(x, y, z);
                if (!mat[si] || isAttach(mat[si]) || stamp.get(si) >= base) continue;
                uint32_t id = base + (uint32_t)grounded.size();
                grounded.push_back(0);
                compOf.push_back(-1);
                stack.clear();
                list.clear();
                stack.push_back(si);
                stamp.set(si, id);
                bool gr = false;
                while (!stack.empty()) {
                    int v = stack.back();
                    stack.pop_back();
                    list.push_back(v);
                    int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
                    if (vy == 0 || mat[v] == M_BEDROCK || (int)list.size() > maxVisit) {
                        gr = true;
                        break;
                    }
                    uint8_t mv = mat[v];
                    for (int k = 0; k < 6; k++) {
                        int nx = vx + NB[k][0], ny = vy + NB[k][1], nz = vz + NB[k][2];
                        if (!inside(nx, ny, nz)) continue;
                        int ni = idx(nx, ny, nz);
                        uint8_t nm = mat[ni];
                        if (!nm || !bonds(mv, nm)) continue;
                        uint32_t s = stamp.get(ni);
                        if (s == id) continue;
                        if (s >= base) {
                            if (grounded[s - base]) {
                                gr = true;
                                break;
                            }
                            continue;
                        }
                        stamp.set(ni, id);
                        stack.push_back(ni);
                    }
                    if (gr) break;
                }
                grounded.back() = gr ? 1 : 0;
                if (!gr) {
                    compOf.back() = (int)comps.size();
                    comps.push_back(list);
                }
            }
    // pass 2: attachments (glass panes, lamps, leaves...) stay while they touch anything solid
    // that stays; otherwise they fall together with what they hang on (or on their own)
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                int si = idx(x, y, z);
                if (!mat[si] || !isAttach(mat[si]) || stamp.get(si) >= base) continue;
                uint32_t id = base + (uint32_t)grounded.size();
                grounded.push_back(1);
                compOf.push_back(-1);
                stack.clear();
                list.clear();
                stack.push_back(si);
                stamp.set(si, id);
                bool gr = false;
                int hangOn = -1;
                while (!stack.empty() && !gr) {
                    int v = stack.back();
                    stack.pop_back();
                    list.push_back(v);
                    int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
                    if (vy == 0 || (int)list.size() > maxVisit) { gr = true; break; }
                    for (int k = 0; k < 6; k++) {
                        int nx = vx + NB[k][0], ny = vy + NB[k][1], nz = vz + NB[k][2];
                        if (!inside(nx, ny, nz)) continue;
                        int ni = idx(nx, ny, nz);
                        uint8_t nm = mat[ni];
                        if (!nm) continue;
                        uint32_t s = stamp.get(ni);
                        if (!isAttach(nm)) {
                            if (s < base || grounded[s - base]) { gr = true; break; }  // untouched or grounded solid
                            if (hangOn < 0) hangOn = compOf[s - base];
                            continue;
                        }
                        if (s == id) continue;
                        if (s >= base) {
                            if (grounded[s - base]) { gr = true; break; }
                            continue;
                        }
                        stamp.set(ni, id);
                        stack.push_back(ni);
                    }
                }
                grounded.back() = gr ? 1 : 0;
                if (gr) continue;
                if (hangOn >= 0) {
                    comps[hangOn].insert(comps[hangOn].end(), list.begin(), list.end());
                    compOf.back() = hangOn;
                } else {
                    compOf.back() = (int)comps.size();
                    comps.push_back(list);
                }
            }
}

// ---------------------------------------------------------------- generation

float World::frand() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng & 0xFFFFFF) / 16777216.f;
}

void World::put(int x, int y, int z, uint8_t m) {
    if (!inside(x, y, z)) return;
    setRaw(x, y, z, m, shadeFor(m, x, y, z));
}

void World::fill(int x0, int y0, int z0, int x1, int y1, int z1, uint8_t m) {
    for (int y = y0; y < y1; y++)
        for (int z = z0; z < z1; z++)
            for (int x = x0; x < x1; x++) put(x, y, z, m);
}

void World::line(V3 a, V3 b, int thick, uint8_t m) {
    float len = length(b - a);
    int steps = (int)(len * 2) + 1;
    for (int i = 0; i <= steps; i++) {
        V3 p = a + (b - a) * (i / (float)steps);
        int px = (int)std::floor(p.x), py = (int)std::floor(p.y), pz = (int)std::floor(p.z);
        fill(px, py, pz, px + thick, py + thick, pz + thick, m);
    }
}

void World::house(int x0, int z0, int w, int d, int floors, uint8_t wallM, uint8_t floorM, uint8_t roofM) {
    const int FH = 28, T = 2;
    const int g = GROUND;
    for (int f = 0; f < floors; f++) {
        int y = g + f * FH;
        // the front door goes in the window column closest to the middle; the interior wall
        // must not run into that doorway (it used to stand right in the middle of every door)
        int doorWx = -1000;
        for (int wx = x0 + 7; wx + 9 <= x0 + w - 5; wx += 16)
            if (std::abs((wx + 4) - (x0 + w / 2)) < 9) doorWx = wx;
        int ix = x0 + w / 2;
        if (ix + 2 > doorWx - 2 && ix < doorWx + 12) {
            ix = doorWx + 13;
            if (ix + 2 > x0 + w - T - 8) ix = doorWx - 4;
        }
        bool partition = ix >= x0 + T + 8 && ix + 2 <= x0 + w - T - 8;
        fill(x0, y, z0, x0 + w, y + T, z0 + d, f == 0 ? M_CONCRETE : floorM);
        fill(x0, y + T, z0, x0 + w, y + FH, z0 + T, wallM);
        fill(x0, y + T, z0 + d - T, x0 + w, y + FH, z0 + d, wallM);
        fill(x0, y + T, z0, x0 + T, y + FH, z0 + d, wallM);
        fill(x0 + w - T, y + T, z0, x0 + w, y + FH, z0 + d, wallM);
        // windows / door on walls facing z
        for (int wx = x0 + 7; wx + 9 <= x0 + w - 5; wx += 16) {
            bool door = (f == 0 && std::abs((wx + 4) - (x0 + w / 2)) < 9);
            for (int side = 0; side < 2; side++) {
                int zw = side == 0 ? z0 : z0 + d - T;
                if (door && side == 0) {
                    fill(wx, y + T, zw, wx + 10, y + T + 21, zw + T, M_AIR);
                    doors.push_back(DoorDef{wx, y + T, zw, 10, 21});
                    // porch light above the door
                    fill(wx + 4, y + T + 23, zw - 1, wx + 6, y + T + 24, zw, M_LAMP);
                    lamps.push_back(LampDef{wx + 5, y + T + 22, zw - 2, 1.f, 0.78f, 0.5f, 34.f});
                } else {
                    fill(wx, y + T + 9, zw, wx + 9, y + T + 21, zw + T, M_AIR);
                    fill(wx, y + T + 9, zw + (side == 0 ? 1 : 0), wx + 9, y + T + 21, zw + (side == 0 ? 2 : 1), M_GLASS);
                }
            }
        }
        // windows on walls facing x
        for (int wz = z0 + 7; wz + 9 <= z0 + d - 5; wz += 16) {
            for (int side = 0; side < 2; side++) {
                int xw = side == 0 ? x0 : x0 + w - T;
                fill(xw, y + T + 9, wz, xw + T, y + T + 21, wz + 9, M_AIR);
                fill(xw + (side == 0 ? 1 : 0), y + T + 9, wz, xw + (side == 0 ? 2 : 1), y + T + 21, wz + 9, M_GLASS);
            }
        }
        // interior wall with a doorway
        if (partition) {
            fill(ix, y + T, z0 + T, ix + 2, y + FH, z0 + d - T, M_PLASTER);
            fill(ix, y + T, z0 + d / 2 - 6, ix + 2, y + T + 22, z0 + d / 2 + 6, M_AIR);
        } else {
            ix = x0 + w / 2;
        }
        // ceiling lamps hanging on cords (spawned as physics objects) and a sofa
        hangLamps.push_back(V3(x0 + w / 4.f, (float)(y + FH), z0 + d / 2.f));
        hangLamps.push_back(V3(x0 + 3 * w / 4.f, (float)(y + FH), z0 + d / 2.f));
        sofa(ix + 6, y + T, z0 + d - T - 7);
        // a table
        int tx = x0 + 8, tz = z0 + 10;
        fill(tx, y + T + 7, tz, tx + 14, y + T + 8, tz + 8, M_WOOD);
        fill(tx, y + T, tz, tx + 1, y + T + 7, tz + 1, M_WOOD);
        fill(tx + 13, y + T, tz, tx + 14, y + T + 7, tz + 1, M_WOOD);
        fill(tx, y + T, tz + 7, tx + 1, y + T + 7, tz + 8, M_WOOD);
        fill(tx + 13, y + T, tz + 7, tx + 14, y + T + 7, tz + 8, M_WOOD);
    }
    int top = g + floors * FH;
    fill(x0, top, z0, x0 + w, top + T, z0 + d, floorM);
    // gable roof (shell)
    int ry = top + T;
    for (int i = 0;; i++) {
        int za = z0 - 3 + i, zb = z0 + d + 3 - i;
        if (za >= zb) break;
        int yy = ry + i;
        fill(x0 - 3, yy, za, x0 + w + 3, yy + 1, std::min(za + 3, zb), roofM);
        fill(x0 - 3, yy, std::max(zb - 3, za), x0 + w + 3, yy + 1, zb, roofM);
        if (za + 3 < zb - 3) {
            fill(x0, yy, za + 3, x0 + T, yy + 1, zb - 3, wallM);
            fill(x0 + w - T, yy, za + 3, x0 + w, yy + 1, zb - 3, wallM);
        }
    }
}

void World::tower(int x0, int z0, int size, int floors) {
    const int FH = 20, g = GROUND;
    int cols[3] = {x0, x0 + size / 2 - 2, x0 + size - 4};
    int colsZ[3] = {z0, z0 + size / 2 - 2, z0 + size - 4};
    int topY = g + floors * FH + 3;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            fill(cols[i], g, colsZ[j], cols[i] + 4, topY, colsZ[j] + 4, M_CONCRETE);
            // steel rebar core: survives rockets, needs a torch, laser or a pipe bomb
            fill(cols[i] + 1, g, colsZ[j] + 1, cols[i] + 3, topY, colsZ[j] + 3, M_METAL);
        }
    // a light on every floor
    for (int f = 0; f < floors; f++)
    {
        fill(x0 + size / 2, g + (f + 1) * FH - 1, z0 + size / 2, x0 + size / 2 + 2, g + (f + 1) * FH, z0 + size / 2 + 2, M_LAMP);
        lamps.push_back(LampDef{x0 + size / 2 + 1, g + (f + 1) * FH - 3, z0 + size / 2 + 1, 0.9f, 0.95f, 1.f, 48.f});
    }
    fill(x0 - 2, g, z0 - 2, x0 + size + 2, g + 2, z0 + size + 2, M_CONCRETE);
    for (int f = 1; f <= floors; f++) {
        int y = g + f * FH;
        fill(x0 - 2, y, z0 - 2, x0 + size + 2, y + 3, z0 + size + 2, M_CONCRETE);
    }
    // facades
    for (int f = 0; f < floors; f++) {
        int y = g + (f == 0 ? 2 : f * FH + 3);
        int y1 = g + (f + 1) * FH;
        if (f % 2 == 1) {
            // glass curtain wall
            fill(x0 - 1, y, z0 - 1, x0 + size + 1, y1, z0, M_GLASS);
            fill(x0 - 1, y, z0 + size, x0 + size + 1, y1, z0 + size + 1, M_GLASS);
            fill(x0 - 1, y, z0, x0, y1, z0 + size, M_GLASS);
            fill(x0 + size, y, z0, x0 + size + 1, y1, z0 + size, M_GLASS);
        } else if (f == 2) {
            // brick infill on one side
            fill(x0, y, z0 + size - 2, x0 + size, y1, z0 + size, M_BRICK);
        }
    }
    // roof parapet
    int ry = g + floors * FH + 3;
    fill(x0 - 2, ry, z0 - 2, x0 + size + 2, ry + 4, z0, M_CONCRETE);
    fill(x0 - 2, ry, z0 + size, x0 + size + 2, ry + 4, z0 + size + 2, M_CONCRETE);
    fill(x0 - 2, ry, z0, x0, ry + 4, z0 + size, M_CONCRETE);
    fill(x0 + size, ry, z0, x0 + size + 2, ry + 4, z0 + size, M_CONCRETE);
    // a metal antenna
    fill(x0 + size / 2, ry, z0 + size / 2, x0 + size / 2 + 1, ry + 8, z0 + size / 2 + 1, M_METAL);
}

void World::waterTower(int x0, int z0) {
    const int g = GROUND, H = 40, S = 18;
    int lx[2] = {x0, x0 + S}, lz[2] = {z0, z0 + S};
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) fill(lx[i], g, lz[j], lx[i] + 3, g + H, lz[j] + 3, M_WOOD);
    // braces
    for (int h = 12; h < H; h += 14) {
        fill(x0, g + h, z0, x0 + S + 3, g + h + 2, z0 + 2, M_WOOD);
        fill(x0, g + h, z0 + S + 1, x0 + S + 3, g + h + 2, z0 + S + 3, M_WOOD);
        fill(x0, g + h, z0, x0 + 2, g + h + 2, z0 + S + 3, M_WOOD);
        fill(x0 + S + 1, g + h, z0, x0 + S + 3, g + h + 2, z0 + S + 3, M_WOOD);
    }
    line(V3(x0 + 1, g + 12, z0), V3(x0 + S + 1, g + 26, z0), 2, M_WOOD);
    line(V3(x0 + 1, g + 12, z0 + S + 1), V3(x0 + S + 1, g + 26, z0 + S + 1), 2, M_WOOD);
    // platform
    fill(x0 - 2, g + H, z0 - 2, x0 + S + 5, g + H + 2, z0 + S + 5, M_WOOD);
    // tank
    float cx = x0 + S / 2.f + 1.5f, cz = z0 + S / 2.f + 1.5f;
    int ty0 = g + H + 2, ty1 = ty0 + 18;
    for (int y = ty0; y < ty1; y++)
        for (int z = z0 - 2; z < z0 + S + 5; z++)
            for (int x = x0 - 2; x < x0 + S + 5; x++) {
                float r = std::sqrt((x + .5f - cx) * (x + .5f - cx) + (z + .5f - cz) * (z + .5f - cz));
                if (r <= 11.f && r >= 9.f) put(x, y, z, ((y - ty0) % 6 == 0) ? M_METAL : M_WOOD);
            }
    for (int i = 0; i < 12; i++) {
        float R = 12.f - i;
        int y = ty1 + i;
        for (int z = z0 - 4; z < z0 + S + 7; z++)
            for (int x = x0 - 4; x < x0 + S + 7; x++) {
                float r = std::sqrt((x + .5f - cx) * (x + .5f - cx) + (z + .5f - cz) * (z + .5f - cz));
                if (r <= R && r >= R - 2.5f) put(x, y, z, M_ROOF);
            }
    }
}

void World::tree(int x, int z, int g) {
    int h = 22 + (int)(frand() * 14);
    fill(x - 1, g, z - 1, x + 2, g + h, z + 2, M_WOOD);
    float R = 7.f + frand() * 4.f;
    int cy = g + h;
    for (int y = (int)(cy - R); y <= (int)(cy + R); y++)
        for (int zz = (int)(z - R); zz <= (int)(z + R); zz++)
            for (int xx = (int)(x - R); xx <= (int)(x + R); xx++) {
                float dx = xx + .5f - (x + .5f), dy = (y + .5f - cy) * 1.2f, dz = zz + .5f - (z + .5f);
                float r = std::sqrt(dx * dx + dy * dy + dz * dz);
                float jitter = (hash3(xx, y, zz) % 100) / 100.f * 1.5f;
                if (r < R - jitter && get(xx, y, zz) == M_AIR) put(xx, y, zz, M_LEAVES);
            }
}

void World::container(int x0, int z0, int lx, int lz, bool openEnd) {
    int g = GROUND, H = 26;
    fill(x0, g, z0, x0 + lx, g + H, z0 + lz, M_METAL);
    fill(x0 + 1, g + 1, z0 + 1, x0 + lx - 1, g + H - 1, z0 + lz - 1, M_AIR);
    if (openEnd) fill(x0 + 1, g + 1, z0, x0 + lx - 1, g + H - 1, z0 + 1, M_AIR);
}

void World::sofa(int x, int y, int z) {
    fill(x, y, z, x + 14, y + 4, z + 6, M_FABRIC);
    fill(x, y + 4, z + 4, x + 14, y + 9, z + 6, M_FABRIC);
    fill(x, y + 4, z, x + 2, y + 6, z + 6, M_FABRIC);
    fill(x + 12, y + 4, z, x + 14, y + 6, z + 6, M_FABRIC);
}

void World::streetLamp(int x, int z, int dx, int dz) {
    const int H = 44;
    fill(x, GROUND, z, x + 2, GROUND + H, z + 2, M_METAL);
    for (int i = 0; i < 8; i++) fill(x + dx * i, GROUND + H, z + dz * i, x + dx * i + 2, GROUND + H + 1, z + dz * i + 2, M_METAL);
    int lx = x + dx * 7, lz = z + dz * 7;
    fill(lx, GROUND + H - 1, lz, lx + 2, GROUND + H, lz + 2, M_LAMP);
    lamps.push_back(LampDef{lx + 1, GROUND + H - 3, lz + 1, 1.f, 0.82f, 0.55f, 70.f});
}

// A lake dug into the terrain with a sandy shore; water is a static volume (per-column level).
void World::lake(int x0, int z0, int x1, int z1) {
    float cx = (x0 + x1) * 0.5f, cz = (z0 + z1) * 0.5f, rx = (x1 - x0) * 0.5f, rz = (z1 - z0) * 0.5f;
    for (int z = z0 - 4; z < z1 + 4; z++)
        for (int x = x0 - 4; x < x1 + 4; x++) {
            if (!inside(x, 0, z)) continue;
            float dx = (x - cx) / rx, dz = (z - cz) / rz;
            float wob = 0.08f * std::sin(x * 0.21f) + 0.07f * std::cos(z * 0.17f + x * 0.05f);
            float e = std::sqrt(dx * dx + dz * dz) + wob;  // < 1 inside
            if (e < 1.f) {
                int depth = std::min(WATER_Y - 2, (int)(2 + (1.f - e) * 16.f));
                int bottom = WATER_Y - depth;
                for (int y = bottom; y < GROUND; y++) put(x, y, z, M_AIR);
                put(x, bottom - 1, z, M_SAND);
                if (bottom - 2 > 0) put(x, bottom - 2, z, M_SAND);
                waterH[z * WX + x] = (uint8_t)WATER_Y;
            } else if (e < 1.12f) {
                put(x, GROUND - 1, z, M_SAND);
            }
        }
}
void World::road(int x0, int z0, int x1, int z1, bool alongX) {
    fill(x0, GROUND - 1, z0, x1, GROUND, z1, M_ASPHALT);
    if (alongX) {
        int zm = (z0 + z1) / 2 - 1;
        for (int x = x0; x < x1; x += 12) fill(x, GROUND - 1, zm, std::min(x1, x + 6), GROUND, zm + 2, M_PLASTER);
    } else {
        int xm = (x0 + x1) / 2 - 1;
        for (int z = z0; z < z1; z += 12) fill(xm, GROUND - 1, z, xm + 2, GROUND, std::min(z1, z + 6), M_PLASTER);
    }
}

// Aircraft hangar: steel frame and sheet walls, open towards +z, lamps under the roof.
void World::hangar(int x0, int z0, int w, int d) {
    const int H = 46;
    fill(x0, GROUND - 1, z0, x0 + w, GROUND, z0 + d, M_CONCRETE);
    fill(x0, GROUND, z0, x0 + w, GROUND + H, z0 + 2, M_METAL);            // back wall
    fill(x0, GROUND, z0, x0 + 2, GROUND + H, z0 + d, M_METAL);            // side walls
    fill(x0 + w - 2, GROUND, z0, x0 + w, GROUND + H, z0 + d, M_METAL);
    for (int z = z0; z < z0 + d; z += 12) fill(x0, GROUND + H, z, x0 + w, GROUND + H + 2, z + 2, M_METAL);  // roof trusses
    fill(x0, GROUND + H + 2, z0, x0 + w, GROUND + H + 3, z0 + d, M_ROOF);
    fill(x0 + 2, GROUND + H - 8, z0 + d - 2, x0 + w - 2, GROUND + H, z0 + d, M_METAL);  // door lintel
    for (int x = x0 + 14; x < x0 + w - 10; x += 26) {
        fill(x, GROUND + H - 1, z0 + d / 2, x + 2, GROUND + H, z0 + d / 2 + 2, M_LAMP);
        lamps.push_back(LampDef{x + 1, GROUND + H - 4, z0 + d / 2 + 1, 0.85f, 0.95f, 1.f, 75.f});
    }
}

// Empty map for the editor: bedrock, dirt and grass.
void World::cylinder(int cx, int cz, float r, int y0, int y1, uint8_t m, bool hollow) {
    for (int y = y0; y < y1; y++)
        for (int z = (int)(cz - r - 1); z <= (int)(cz + r + 1); z++)
            for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
                float d = std::sqrt((float)((x - cx) * (x - cx) + (z - cz) * (z - cz)));
                if (d < r && (!hollow || d > r - 1.5f || y == y0 || y == y1 - 1)) put(x, y, z, m);
            }
}

void World::factory(int ox, int oz) {
    const int G = GROUND;
    auto X = [&](int x) { return ox + x - 796; };
    auto Z = [&](int z) { return oz + z - 222; };
    house(X(796), Z(222), 84, 58, 2, M_BRICK, M_CONCRETE, M_METAL);
    cylinder(X(905), Z(246), 8.f, G, G + 135, M_BRICK, true);
    for (int y = G + 20; y < G + 135; y += 24) cylinder(X(905), Z(246), 8.6f, y, y + 2, M_CONCRETE, false);
    cylinder(X(936), Z(234), 9.f, G, G + 40, M_METAL, true);
    cylinder(X(936), Z(266), 9.f, G, G + 40, M_METAL, true);
    fill(X(880), G + 30, Z(232), X(928), G + 33, Z(235), M_METAL);  // pipe bridge
    fill(X(880), G + 24, Z(262), X(928), G + 27, Z(265), M_METAL);
    for (int x = 884; x < 928; x += 14) fill(X(x), G, Z(232), X(x) + 2, G + 30, Z(235), M_METAL);
    for (int k = 0; k < 4; k++) container(X(800) + k * 20, Z(282), 14, 6, false);
    lamps.push_back(LampDef{X(838), G + 50, Z(251), 1.f, 0.8f, 0.55f, 60.f});
}

void World::farm(int ox, int oz) {
    const int G = GROUND;
    house(ox, oz, 52, 38, 1, M_WOOD, M_WOOD, M_ROOF);
    cylinder(ox + 70, oz + 18, 9.f, G, G + 72, M_METAL, true);
    cylinder(ox + 70, oz + 18, 9.5f, G + 72, G + 76, M_ROOF, false);
    cylinder(ox + 92, oz + 18, 7.f, G, G + 54, M_CONCRETE, true);
}

void World::gasStation(int ox, int oz) {
    const int G = GROUND;
    auto X = [&](int x) { return ox + x - 786; };
    auto Z = [&](int z) { return oz + z - 524; };
    fill(X(786), G - 1, Z(524), X(876), G, Z(560), M_CONCRETE);
    for (int x : {796, 822, 848})
        for (int z : {530, 548}) fill(X(x), G, Z(z), X(x) + 3, G + 26, Z(z) + 3, M_METAL);
    fill(X(790), G + 26, Z(526), X(856), G + 29, Z(554), M_METAL);
    fill(X(790), G + 25, Z(526), X(856), G + 26, Z(527), M_LAMP);
    for (int x : {806, 832})
        for (int z : {535, 545}) {
            fill(X(x), G, Z(z), X(x) + 4, G + 12, Z(z) + 3, M_PLASTIC);
            fill(X(x), G + 8, Z(z), X(x) + 4, G + 10, Z(z) + 3, M_GLASS);
        }
    house(X(858), Z(528), 26, 26, 1, M_PLASTER, M_CONCRETE, M_METAL);
    lamps.push_back(LampDef{X(822), G + 24, Z(540), 1.f, 0.95f, 0.85f, 55.f});
    fuelPumps.push_back(V3((float)X(822), (float)G, (float)Z(542)));
}

void World::crane(int cx, int cz) {
    const int G = GROUND;
    for (int y = G; y < G + 96; y++)
        for (int k = 0; k < 4; k++) {
            int lx = cx + (k & 1) * 8, lz = cz + (k >> 1) * 8;
            put(lx, y, lz, M_METAL);
            if (y % 12 == 0) { fill(cx, y, lz, cx + 9, y + 1, lz + 1, M_METAL); fill(lx, y, cz, lx + 1, y + 1, cz + 9, M_METAL); }
        }
    fill(cx - 22, G + 96, cz + 2, cx + 78, G + 100, cz + 7, M_METAL);   // jib
    fill(cx - 22, G + 86, cz + 1, cx - 10, G + 96, cz + 8, M_CONCRETE); // counterweight
    fill(cx + 2, G + 100, cz + 2, cx + 7, G + 108, cz + 7, M_PLASTIC);  // cab
    fill(cx + 60, G + 60, cz + 4, cx + 61, G + 96, cz + 5, M_METAL);    // cable
    fill(cx + 52, G + 50, cz + 1, cx + 70, G + 60, cz + 9, M_METAL);    // hanging container
}

void World::lighthouse(int cx, int cz, bool rockBase) {
    const int G = GROUND;
    cylinder(cx, cz, 7.f, G, G + 80, M_PLASTER, true);
    for (int y = G + 10; y < G + 80; y += 20) cylinder(cx, cz, 7.2f, y, y + 6, M_PAINT, false);
    cylinder(cx, cz, 5.f, G + 80, G + 88, M_GLASS, false);
    fill(cx - 2, G + 83, cz - 2, cx + 2, G + 86, cz + 2, M_LAMP);
    lamps.push_back(LampDef{cx, G + 84, cz, 1.f, 0.9f, 0.6f, 90.f});
    if (rockBase)
        for (int y = 1; y < G; y++) cylinder(cx, cz, 12.f, y, y + 1, M_ROCK, false);
    cylinder(cx, cz, 12.f, G - 1, G, M_ROCK, false);
}

void World::clearFlat(int sx, int sz) {
    sizeX = std::max(64, std::min(WX, sx));
    sizeZ = std::max(64, std::min(WZ, sz));
    std::fill(mat.begin(), mat.end(), 0);
    std::fill(shade.begin(), shade.end(), SHADE_DEF);
    heat.clear();
    std::fill(waterH.begin(), waterH.end(), 0);
    devices.clear();
    lamps.clear();
    hangLamps.clear();
    doors.clear();
    cars.clear();
    fuelPumps.clear();
    fill(0, 0, 0, WX, 1, WZ, M_BEDROCK);
    fill(0, 1, 0, sizeX, GROUND - 1, sizeZ, M_DIRT);
    fill(0, GROUND - 1, 0, sizeX, GROUND, sizeZ, M_GRASS);
    playerSpawn = V3(sizeX * 0.5f, (float)GROUND, sizeZ * 0.5f);
    markAllDirty();
}

// Rebuilds the light list from the lamp voxels (keeps the colour of a known light nearby).
void World::rebuildLamps() {
    std::vector<LampDef> old = lamps;
    lamps.clear();
    std::vector<uint8_t> seen;
    std::vector<int> stack;
    for (int y = 0; y < WY; y++)
        for (int z = 0; z < WZ; z++)
            for (int x = 0; x < WX; x++) {
                int si = idx(x, y, z);
                if (mat[si] != M_LAMP) continue;
                bool known = false;
                for (auto& l : lamps)
                    if (std::abs(l.x - x) <= 3 && std::abs(l.z - z) <= 3 && std::abs(l.y - y) <= 5) known = true;
                if (known) continue;
                LampDef d{x, y - 2, z, 1.f, 0.85f, 0.6f, 65.f};
                for (auto& o : old)
                    if (std::abs(o.x - x) <= 3 && std::abs(o.z - z) <= 3 && std::abs(o.y - y) <= 5) d = o;
                lamps.push_back(d);
            }
}

void World::generate(uint32_t seed) {
    rng = seed ? seed : 1;
    sizeX = WX;
    sizeZ = WZ;
    fuelPumps.clear();
    devices.clear();
    std::fill(mat.begin(), mat.end(), 0);
    heat.clear();
    std::fill(waterH.begin(), waterH.end(), 0);
    lamps.clear();
    hangLamps.clear();
    doors.clear();
    cars.clear();
    playerSpawn = V3(96.f, (float)GROUND, 238.f);
    const int OWX = 960, OWZ = 704;  // the original city layout; the rest of the map is the expansion
    // ground
    fill(0, 0, 0, WX, 1, WZ, M_BEDROCK);
    fill(0, 1, 0, WX, GROUND - 1, WZ, M_DIRT);
    fill(0, GROUND - 1, 0, WX, GROUND, WZ, M_GRASS);
    // road grid
    road(0, 90, WX, 102, true);
    road(90, 0, 102, WZ, false);
    road(0, 290, WX, 302, true);
    road(290, 0, 302, WZ, false);
    road(766, 0, 778, WZ, false);

    // ---- old town (north-west)
    house(14, 16, 62, 50, 2, M_BRICK, M_WOOD, M_ROOF);
    house(128, 22, 54, 42, 1, M_PLASTER, M_WOOD, M_ROOF);
    tower(124, 122, 44, 6);
    waterTower(205, 30);
    waterTower(30, 175);
    container(196, 125, 24, 58, true);
    container(225, 128, 24, 58, false);
    fill(10, GROUND, 110, 80, GROUND + 18, 113, M_BRICK);
    int crateBase[3][2] = {{40, 135}, {58, 140}, {70, 128}};
    for (auto& cb : crateBase) {
        int h = 0;
        for (int lvl = 0; lvl < 3; lvl++) {
            for (int k = 0; k < 3 - lvl; k++) {
                int bx = cb[0] + k * 10 + lvl * 5;
                fill(bx, GROUND + h, cb[1], bx + 9, GROUND + h + 9, cb[1] + 9, M_WOOD);
            }
            h += 9;
        }
    }
    lake(126, 198, 250, 252);
    for (int px = 150; px <= 186; px += 9)
        for (int pz : {214, 222}) fill(px, 2, pz, px + 2, GROUND + 3, pz + 2, M_WOOD);
    fill(148, GROUND + 3, 212, 190, GROUND + 5, 226, M_WOOD);
    for (int i = 0; i < 6; i++) fill(108 + i * 14, GROUND, 106, 118 + i * 14, GROUND + 9, 110, M_CONCRETE);

    // ---- downtown (north-east)
    tower(318, 18, 40, 6);
    house(378, 14, 60, 48, 4, M_PLASTER, M_CONCRETE, M_ROOF);
    tower(458, 22, 38, 5);
    tower(322, 128, 44, 7);
    house(392, 118, 56, 44, 2, M_BRICK, M_WOOD, M_ROOF);
    // parking lot with a low wall
    fill(398, GROUND - 1, 196, 500, GROUND, 282, M_ASPHALT);
    for (int x = 404; x < 496; x += 16) fill(x, GROUND - 1, 236, x + 1, GROUND, 252, M_PLASTER);
    fill(396, GROUND, 194, 502, GROUND + 4, 196, M_CONCRETE);
    container(318, 200, 24, 58, true);
    container(346, 206, 24, 58, false);

    // ---- suburb (south-west)
    const uint8_t walls[4] = {M_BRICK, M_PLASTER, M_WOOD, M_BRICK};
    int hk = 0;
    for (int z : {316, 404})
        for (int x : {14, 84, 154, 224}) {
            if (z == 404 && x == 224) continue;  // playground
            house(x, z, 50, 40, 1 + (hk % 3 == 1 ? 1 : 0), walls[hk % 4], M_WOOD, M_ROOF);
            hk++;
        }
    for (int i = 0; i < 5; i++) fill(228 + i * 10, GROUND, 470, 230 + i * 10, GROUND + 14, 472, M_METAL);  // swings frame
    fill(226, GROUND + 14, 470, 272, GROUND + 15, 472, M_METAL);
    waterTower(40, 470);

    // ---- airfield (south-east)
    const int RW1 = OWX - 8;  // runway runs ~390 voxels (39 m) east-west
    fill(306, GROUND - 1, 455, RW1, GROUND, 491, M_ASPHALT);
    for (int x = 312; x < RW1 - 4; x += 16) fill(x, GROUND - 1, 472, x + 8, GROUND, 474, M_PLASTER);
    fill(306, GROUND - 1, 455, RW1, GROUND, 456, M_PLASTER);
    fill(306, GROUND - 1, 490, RW1, GROUND, 491, M_PLASTER);
    for (int z = 459; z < 488; z += 5) fill(RW1 - 14, GROUND - 1, z, RW1 - 4, GROUND, z + 2, M_PLASTER);  // threshold stripes
    fill(372, GROUND - 1, 392, 392, GROUND, 455, M_ASPHALT);  // taxiway
    hangar(330, 318, 86, 74);
    tower(450, 330, 22, 2);  // control tower
    for (int x = 312; x < RW1 - 2; x += 32)
        for (int z : {452, 493}) {
            fill(x, GROUND, z, x + 1, GROUND + 2, z + 1, M_METAL);
            put(x, GROUND + 2, z, M_LAMP);
        }

    // ---- high-rise district (south strip) and east business blocks
    road(0, 510, WX, 522, true);
    {
        const int xs[] = {14, 106, 170, 232, 318, 390, 462, 536, 610, 684};
        const int fl[] = {6, 4, 7, 5, 7, 6, 5, 7, 4, 6};
        const int sz[] = {48, 44, 50, 40, 52, 46, 44, 50, 46, 50};
        for (int i = 0; i < 10; i++) {
            int x = xs[i];
            if (x + sz[i] + 4 > WX) continue;
            if (i % 3 == 1) house(x, 548, sz[i] + 6, 52, 1 + fl[i] / 2, i % 2 ? M_BRICK : M_PLASTER, M_CONCRETE, M_ROOF);
            else tower(x, 544 + (i % 2) * 8, sz[i], fl[i]);
        }
    }
    tower(712, 20, 42, 6);
    tower(712, 120, 42, 7);
    house(706, 210, 54, 50, 3, M_BRICK, M_CONCRETE, M_ROOF);
    tower(712, 310, 40, 5);
    road(700, 0, 704, 450, false);

    // ================================================================ new regions
    {
        const int G = GROUND;
        // carve water: bottom at depth below the surface
        auto water = [&](int x, int z, int depth) {
            if (!inside(x, 0, z)) return;
            int bottom = std::max(2, WATER_Y - depth);
            for (int y = bottom; y < WY && y < G + 2; y++) put(x, y, z, M_AIR);
            put(x, bottom - 1, z, M_SAND);
            waterH[z * WX + x] = (uint8_t)WATER_Y;
        };

        // ---- mountains with rock faces and snow caps (north-east); the road cuts a pass through
        {
            const int X0 = 784, X1 = OWX - 4, Z0 = 6, Z1 = 214;
            struct Peak { float x, z, r, h; };
            Peak pk[] = {{842, 46, 62, 82}, {912, 150, 58, 100}, {872, 186, 40, 62}, {930, 40, 46, 64}, {806, 170, 36, 48}};
            int nx = X1 - X0, nz = Z1 - Z0;
            std::vector<int> hm(nx * nz, 0);
            for (int z = Z0; z < Z1; z++)
                for (int x = X0; x < X1; x++) {
                    float h = 0;
                    for (auto& p : pk) {
                        float d = std::sqrt((x - p.x) * (x - p.x) + (z - p.z) * (z - p.z)) / p.r;
                        h = std::max(h, p.h * std::max(0.f, 1.f - d * d * (3.f - 2.f * std::min(1.f, d))));
                    }
                    h += 4.f * std::sin(x * 0.13f) * std::cos(z * 0.11f) + (hash3(x, 7, z) % 3);
                    float edge = std::min(std::min(x - X0, X1 - 1 - x), std::min(z - Z0, Z1 - 1 - z)) / 22.f;
                    float cut = (std::fabs(z - 96.f) - 13.f) / 18.f;  // road pass
                    h *= std::max(0.f, std::min(1.f, std::min(edge, cut)));
                    hm[(z - Z0) * nx + (x - X0)] = std::max(0, (int)h);
                }
            for (int z = Z0; z < Z1; z++)
                for (int x = X0; x < X1; x++) {
                    int h = hm[(z - Z0) * nx + (x - X0)];
                    if (h <= 0) continue;
                    int slope = 0;
                    if (x > X0 && x < X1 - 1 && z > Z0 && z < Z1 - 1)
                        slope = std::max(std::abs(hm[(z - Z0) * nx + x - X0 + 1] - hm[(z - Z0) * nx + x - X0 - 1]),
                                         std::abs(hm[(z - Z0 + 1) * nx + x - X0] - hm[(z - Z0 - 1) * nx + x - X0]));
                    for (int y = G; y < G + h && y < WY - 2; y++) {
                        int depth = G + h - 1 - y;
                        uint8_t m = depth > 3 ? M_ROCK : M_DIRT;
                        if (depth == 0) m = h > 74 ? M_ICE : (slope > 5 || h > 58) ? M_ROCK : M_GRASS;
                        put(x, y, z, m);
                    }
                }
            // mountain lake in a saddle
            for (int z = 108; z < 126; z++)
                for (int x = 820; x < 852; x++) {
                    float e = std::hypot((x - 836) / 16.f, (z - 117) / 9.f);
                    if (e < 1.f) water(x, z, 3 + (int)((1.f - e) * 5));
                }
        }

        // ---- factory: brick hall, chimney, storage tanks, pipes
        factory(796, 222);

        // ---- farm: barn, silo, fenced fields with crops, hay bales
        {
            farm(806, 318);
            for (int z = 368; z < 446; z++)
                for (int x = 800; x < 952; x++) {
                    bool fence = x == 800 || x == 951 || z == 368 || z == 445;
                    if (fence) {
                        if (x % 8 == 0 || z % 8 == 0) fill(x, G, z, x + 1, G + 8, z + 1, M_WOOD);
                        put(x, G + 6, z, M_WOOD);
                        continue;
                    }
                    if (x < 880) {  // ploughed rows with crops
                        put(x, G - 1, z, (z % 6 < 3) ? M_DIRT : M_GRASS);
                        if (z % 6 == 4 && (hash3(x, 1, z) % 5) != 0) fill(x, G, z, x + 1, G + 3 + (int)(hash3(x, 2, z) % 3), z + 1, M_LEAVES);
                    }
                }
            for (int k = 0; k < 9; k++) {
                int hx = 892 + (k % 3) * 16, hz = 380 + (k / 3) * 18;
                cylinder(hx, hz, 4.f, G, G + 7, M_FABRIC, false);
            }
            fill(868, G, 300, 870, G + 10, 318, M_WOOD);
        }

        // ---- gas station by the southern road
        {
            gasStation(786, 524);
            // helipad
            fill(888, G - 1, 524, 920, G, 556, M_CONCRETE);
            fill(898, G - 1, 532, 900, G, 548, M_PLASTER);
            fill(908, G - 1, 532, 910, G, 548, M_PLASTER);
            fill(900, G - 1, 539, 908, G, 541, M_PLASTER);
        }

        // ---- river along the south edge with bridges, forest on the banks
        auto riverZ = [](int x) { return 676.f + 9.f * std::sin(x * 0.017f) + 4.f * std::sin(x * 0.05f + 1.f); };
        for (int x = 0; x < 840; x++) {
            float cz = riverZ(x);
            bool bridge = (x >= 88 && x < 104) || (x >= 288 && x < 304) || (x >= 764 && x < 780);
            for (int z = (int)cz - 16; z <= (int)cz + 16; z++) {
                float d = std::fabs(z - cz);
                if (d < 12.f) {
                    water(x, z, 3 + (int)((12.f - d) * 0.6f));
                    if (bridge) {
                        fill(x, G - 2, z, x + 1, G, z + 1, M_CONCRETE);
                        if (x % 8 == 0 || x % 8 == 7) fill(x, 1, z, x + 1, G - 2, z + 1, (z % 8 < 2) ? M_CONCRETE : M_AIR);
                    }
                } else if (d < 15.f && !bridge) {
                    put(x, G - 1, z, M_SAND);
                }
            }
            if (bridge)
                for (int z : {(int)cz - 13, (int)cz + 13}) {
                    fill(x, G - 1, z, x + 1, G, z + 1, M_CONCRETE);
                    fill(x, G, z, x + 1, G + 4, z + 1, M_METAL);
                }
        }
        for (int i = 0; i < 260; i++) {
            int x = 8 + (int)(frand() * 760);
            float cz = riverZ(x);
            int z = (int)(frand() < 0.5f ? cz - 20 - frand() * 6 : cz + 18 + frand() * 8);
            if (z < 646 || z > OWZ - 6) continue;
            if ((x > 80 && x < 112) || (x > 280 && x < 312) || (x > 756 && x < 788)) continue;
            if (get(x, G, z) != M_AIR || get(x, G - 1, z) != M_GRASS) continue;
            tree(x, z);
        }

        // ---- sea port: quay, piers, cranes, containers, lighthouse
        // port bay, opening into the ocean along the south-east
        for (int z = 566; z < WZ; z++)
            for (int x = 830; x < WX; x++) {
                if (x >= 1000 && z < 800) continue;
                float e = (x - 830) / 30.f;
                water(x, z, std::min(9, 3 + (int)(e * 6)));
            }
        for (int x = 780; x < 830; x++)  // river mouth through the quay
            for (int z = (int)riverZ(x) - 11; z < (int)riverZ(x) + 11; z++) water(x, z, 7);
        fill(784, G - 1, 566, 830, G, 640, M_CONCRETE);
        fill(828, G - 3, 566, 830, G, 640, M_HARDMASONRY);  // quay wall
        for (int p = 0; p < 3; p++) {  // wooden piers
            int z0 = 580 + p * 34;
            fill(830, G - 1, z0, 900, G, z0 + 8, M_WOOD);
            for (int x = 834; x < 900; x += 10)
                for (int z : {z0, z0 + 7}) fill(x, 2, z, x + 1, G - 1, z + 1, M_WOOD);
            for (int x = 836; x < 900; x += 12) fill(x, G, z0, x + 1, G + 3, z0 + 1, M_METAL);
        }
        for (int c = 0; c < 2; c++) crane(792, 584 + c * 40);  // gantry cranes
        for (int k = 0; k < 6; k++) container(806 + (k % 2) * 0, 610 + (k / 2) * 9 + 0, 18, 7, false);
        fill(806, G + 26, 610, 824, G + 52, 617, M_METAL);
        for (int z = 780; z < 800; z++)  // beach in front of the east city
            for (int x = 1000; x < WX; x++) put(x, GROUND - 1, z, M_SAND);
        lighthouse(WX - 24, WZ - 24, true);
    }

    // ================================================================ expansion: desert, army base, east city, south village
    {
        const int G = GROUND;
        auto clearCol = [&](int x0, int z0, int x1, int z1) { fill(x0, G, z0, x1, WY, z1, M_AIR); };
        // ---- desert with mesas, a quarry and a dirt airstrip (x 990..1270, z 0..380)
        for (int z = 0; z < 384; z++)
            for (int x = 984; x < 1276; x++) {
                if ((z >= 90 && z < 102) || (z >= 290 && z < 302)) continue;  // roads
                put(x, G - 1, z, (hash3(x, 3, z) % 9) ? M_SAND : M_DIRT);
                put(x, G - 2, z, M_SAND);
            }
        struct Mesa { int x, z; float r; int h; };
        const Mesa mesas[] = {{1020, 40, 22, 34}, {1220, 50, 30, 46}, {1040, 180, 18, 24}, {1240, 230, 26, 40}, {1180, 140, 14, 20}};
        for (auto& m : mesas)
            for (int y = 0; y < m.h; y++) {
                float r = m.r * (1.f - 0.25f * y / m.h) + (hash3(m.x, y, m.z) % 3) * 0.5f;
                cylinder(m.x, m.z, r, G + y, G + y + 1, (y % 7 == 3) ? M_SAND : M_ROCK, false);
            }
        // quarry: stepped pit with rock walls
        for (int z = 150; z < 270; z++)
            for (int x = 1080; x < 1180; x++) {
                float e = std::hypot((x - 1130) / 50.f, (z - 210) / 58.f);
                if (e >= 1.f) continue;
                int depth = std::min(G - 2, 1 + (int)((1.f - e) * 3.f) * 3);
                for (int y = G - depth; y < G; y++) put(x, y, z, M_AIR);
                put(x, G - depth - 1, z, M_ROCK);
                if (e > 0.9f) fill(x, G, z, x + 1, G + 2, z + 1, M_ROCK);
            }
        for (int k = 0; k < 6; k++) fill(1100 + k * 12, 3, 205, 1108 + k * 12, 6, 213, M_ROCK);  // loose boulders
        fill(1180, G, 150, 1196, G + 18, 162, M_METAL);   // crusher
        fill(1176, G + 18, 152, 1200, G + 20, 160, M_METAL);
        line(V3(1196, G + 16, 156), V3(1236, G + 2, 156), 2, M_RUBBER);  // conveyor
        // dirt airstrip with a small hangar
        fill(996, G - 1, 322, 1270, G, 346, M_DIRT);
        for (int x = 1000; x < 1266; x += 20) fill(x, G - 1, 333, x + 8, G, 335, M_SAND);
        hangar(1010, 352, 60, 30);

        // ---- army base (x 1290..1525, z 10..380): fence, bunkers, barracks, watchtowers, helipad
        fill(1290, G - 1, 10, 1526, G, 380, M_CONCRETE);
        for (int x = 1290; x < 1526; x++)
            for (int z : {10, 379}) {
                if (z == 379 && x > 1390 && x < 1420) continue;  // gate
                if (x % 6 == 0) fill(x, G, z, x + 1, G + 12, z + 1, M_METAL);
                fill(x, G + 11, z, x + 1, G + 12, z + 1, M_METAL);
            }
        for (int z = 10; z < 380; z++)
            for (int x : {1290, 1525}) {
                if (z >= 90 && z < 102) continue;  // road gaps
                if (z >= 290 && z < 302) continue;
                if (z % 6 == 0) fill(x, G, z, x + 1, G + 12, z + 1, M_METAL);
                fill(x, G + 11, z, x + 1, G + 12, z + 1, M_METAL);
            }
        auto bunker = [&](int x0, int z0, int w, int d) {
            fill(x0, G, z0, x0 + w, G + 16, z0 + d, M_CONCRETE);
            fill(x0 + 3, G, z0 + 3, x0 + w - 3, G + 13, z0 + d - 3, M_AIR);
            fill(x0 + w / 2 - 6, G, z0 + d - 3, x0 + w / 2 + 6, G + 11, z0 + d, M_AIR);  // door
            fill(x0 + 3, G + 9, z0, x0 + w - 3, G + 11, z0 + 3, M_AIR);                  // slit
            fill(x0 - 2, G + 16, z0 - 2, x0 + w + 2, G + 19, z0 + d + 2, M_SAND);          // sand cover
            lamps.push_back(LampDef{x0 + w / 2, G + 11, z0 + d / 2, 1.f, 0.85f, 0.6f, 30.f});
        };
        bunker(1310, 30, 44, 34);
        bunker(1370, 30, 44, 34);
        bunker(1310, 140, 40, 30);
        house(1440, 24, 70, 50, 2, M_CONCRETE, M_CONCRETE, M_METAL);  // barracks
        house(1440, 120, 70, 40, 1, M_BRICK, M_CONCRETE, M_METAL);
        hangar(1316, 200, 86, 74);
        for (int k = 0; k < 4; k++) container(1430 + k * 22, 200, 14, 6, false);
        auto watchtower = [&](int x, int z) {
            for (int dx : {0, 9})
                for (int dz : {0, 9}) fill(x + dx, G, z + dz, x + dx + 1, G + 34, z + dz + 1, M_WOOD);
            fill(x - 1, G + 34, z - 1, x + 11, G + 35, z + 11, M_WOOD);
            for (int k = 0; k < 12; k++) {
                fill(x - 1 + k, G + 35, z - 1, x + k, G + 39, z, M_WOOD);
                fill(x - 1 + k, G + 35, z + 10, x + k, G + 39, z + 11, M_WOOD);
            }
            fill(x - 1, G + 35, z - 1, x, G + 39, z + 11, M_WOOD);
            fill(x + 10, G + 35, z - 1, x + 11, G + 39, z + 11, M_WOOD);
            fill(x - 2, G + 44, z - 2, x + 12, G + 45, z + 12, M_METAL);
            for (int dx : {-1, 10})
                for (int dz : {-1, 10}) fill(x + dx, G + 39, z + dz, x + dx + 1, G + 44, z + dz + 1, M_WOOD);
            put(x + 5, G + 43, z + 5, M_LAMP);
        };
        watchtower(1294, 14);
        watchtower(1512, 14);
        watchtower(1294, 364);
        watchtower(1512, 364);
        fill(1440, G - 1, 300, 1480, G, 340, M_ASPHALT);  // helipad
        fill(1450, G - 1, 308, 1452, G, 332, M_PLASTER);
        fill(1468, G - 1, 308, 1470, G, 332, M_PLASTER);
        fill(1452, G - 1, 319, 1468, G, 321, M_PLASTER);
        for (int k = 0; k < 5; k++) fill(1330 + k * 18, G, 330, 1342 + k * 18, G + 5, 334, M_SAND);  // sandbag rows

        // ---- east city (x 990..1530, z 400..780)
        road(1100, 302, 1112, 792, false);
        road(1300, 380, 1312, 792, false);
        road(984, 650, WX, 662, true);
        road(984, 400, WX, 412, true);
        const int bx[4] = {990, 1112, 1312, WX - 6};
        const int bz[4] = {412, 510, 662, 780};
        int bi = 0;
        for (int iz = 0; iz < 3; iz++)
            for (int ix = 0; ix < 3; ix++, bi++) {
                int x0 = bx[ix] + 6, x1 = (ix < 2 ? bx[ix + 1] - (ix == 0 ? 0 : 0) : bx[3]) - (ix < 2 ? 18 : 0);
                if (ix == 0) x1 = 1094;
                if (ix == 1) x1 = 1294;
                int z0 = bz[iz] + (iz == 1 ? 18 : 6), z1 = bz[iz + 1] - (iz == 0 ? 6 : 12);
                if (iz == 1) z1 = 644;
                if (bi == 4) {  // park with a pond
                    lake(x0 + 50, z0 + 30, x1 - 50, z1 - 30);
                    for (int t = 0; t < 26; t++) {
                        int tx = x0 + 6 + (int)(frand() * (x1 - x0 - 12)), tz = z0 + 6 + (int)(frand() * (z1 - z0 - 12));
                        if (get(tx, G - 1, tz) == M_GRASS && get(tx, G, tz) == M_AIR) tree(tx, tz);
                    }
                    continue;
                }
                int x = x0;
                while (x < x1 - 36) {
                    int w = 36 + (int)(frand() * 20);
                    if (x + w > x1) break;
                    int d = std::min(z1 - z0 - 4, 40 + (int)(frand() * 20));
                    int zz = z0 + (int)(frand() * std::max(1, z1 - z0 - d));
                    if (frand() < 0.55f) tower(x, zz, std::min(w, d), 4 + (int)(frand() * 4));
                    else house(x, zz, w, d, 1 + (int)(frand() * 4), frand() < 0.5f ? M_BRICK : M_PLASTER, M_CONCRETE, M_ROOF);
                    x += w + 8 + (int)(frand() * 10);
                }
            }
        for (int x = 1000; x < WX - 10; x += 46) {
            if ((x < 1094 || x > 1118) && (x < 1294 || x > 1318)) {
                streetLamp(x, 646, 0, -1);
                streetLamp(x, 416, 0, 1);
            }
        }

        // ---- south: village by a lake, forest, campsite (x 0..830, z 704..1024)
        road(0, 860, 830, 872, true);
        lake(440, 726, 720, 846);
        for (int px = 560; px <= 596; px += 9)  // pier
            for (int pz : {832, 840}) fill(px, 2, pz, px + 2, G + 3, pz + 2, M_WOOD);
        fill(556, G + 3, 830, 600, G + 5, 844, M_WOOD);
        const uint8_t vw[4] = {M_WOOD, M_BRICK, M_PLASTER, M_WOOD};
        int vk = 0;
        for (int x = 14; x < 400; x += 72)
            for (int z : {790, 892}) {
                if (x > 70 && x < 110) continue;
                if (x > 270 && x < 310) continue;
                house(x + (int)(frand() * 6), z, 50, 40, 1 + (vk % 3 == 0), vw[vk % 4], M_WOOD, M_ROOF);
                vk++;
            }
        waterTower(220, 950);
        // church with a bell tower
        house(320, 940, 40, 60, 2, M_PLASTER, M_WOOD, M_ROOF);
        fill(330, G, 930, 344, G + 70, 944, M_PLASTER);
        fill(333, G + 54, 930, 341, G + 64, 944, M_AIR);
        fill(332, G + 70, 932, 342, G + 74, 942, M_ROOF);
        // campsite: tents and a fire pit
        for (int k = 0; k < 4; k++) {
            int tx = 640 + k * 26, tz = 900;
            for (int y = 0; y < 8; y++) fill(tx + y, G + y, tz, tx + 16 - y, G + y + 1, tz + 14, M_FABRIC);
            fill(tx + 6, G, tz, tx + 10, G + 5, tz + 14, M_AIR);
        }
        cylinder(700, 940, 3.f, G, G + 1, M_ROCK, false);
        fill(699, G + 1, 939, 701, G + 2, 941, M_WOOD);
        // forest
        for (int i = 0, n = 0; i < 2600 && n < 420; i++) {
            int x = 6 + (int)(frand() * 820), z = 710 + (int)(frand() * (WZ - 716));
            if (z > 848 && z < 884) continue;                                  // road
            if ((x > 80 && x < 112) || (x > 280 && x < 312) || (x > 756 && x < 788)) continue;
            if (x < 410 && z > 780 && z < 940 && !(x > 400)) continue;          // village
            if (x > 300 && x < 370 && z > 920) continue;
            if (x > 620 && x < 760 && z > 890 && z < 960) continue;           // camp
            if (get(x, G - 1, z) != M_GRASS || get(x, G, z) != M_AIR) continue;
            bool clear = true;
            for (int dz = -6; dz <= 6 && clear; dz += 3)
                for (int dx = -6; dx <= 6 && clear; dx += 3)
                    if (get(x + dx, G + 2, z + dz) != M_AIR) clear = false;
            if (!clear) continue;
            tree(x, z);
            n++;
        }
        (void)clearCol;
    }

    // ---- street lights
    for (int x = 20; x < WX; x += 46) {
        if (x < 84 || x > 106) streetLamp(x, 86, 0, 1);
        if ((x < 284 || x > 306) && x < 300) streetLamp(x, 304, 0, -1);
    }
    for (int z = 20; z < WZ; z += 46) {
        if ((z < 84 || z > 106) && (z < 284 || z > 306) && z < 200) streetLamp(86, z, 1, 0);
        if ((z < 84 || z > 106) && (z < 284 || z > 306) && z < 430) streetLamp(304, z, -1, 0);  // keep the runway end clear
    }

    // ---- vehicles (type 3 = plane)
    cars.push_back(Spot{V3(60.f, (float)GROUND + 1, 98.f), 1.5708f, 0});
    cars.push_back(Spot{V3(97.f, (float)GROUND + 1, 200.f), 0.f, 1});
    cars.push_back(Spot{V3(150.f, (float)GROUND + 1, 186.f), 1.5708f, 2});
    cars.push_back(Spot{V3(330.f, (float)GROUND + 1, 296.f), 1.5708f, 0});
    cars.push_back(Spot{V3(420.f, (float)GROUND + 1, 222.f), 0.f, 1});
    cars.push_back(Spot{V3(452.f, (float)GROUND + 1, 262.f), 3.1416f, 2});
    cars.push_back(Spot{V3(296.f, (float)GROUND + 1, 360.f), 0.f, 0});
    cars.push_back(Spot{V3((float)OWX - 30.f, (float)GROUND + 4, 473.f), -1.5708f, 3});  // takes off westwards, over the city
    cars.push_back(Spot{V3(372.f, (float)GROUND + 4, 350.f), 0.f, 3});
    cars.push_back(Spot{V3(520.f, (float)GROUND + 1, 96.f), 1.5708f, VT_SPORTS});
    cars.push_back(Spot{V3(120.f, (float)GROUND + 1, 296.f), 1.5708f, VT_SPORTS});
    cars.push_back(Spot{V3(230.f, (float)GROUND + 1, 516.f), 1.5708f, VT_BUS});
    cars.push_back(Spot{V3(772.f, (float)GROUND + 1, 250.f), 0.f, VT_TRUCK});
    cars.push_back(Spot{V3(650.f, (float)GROUND + 1, 96.f), -1.5708f, VT_TRUCK});
    cars.push_back(Spot{V3(772.f, (float)GROUND + 1, 400.f), 0.f, VT_TANK});
    cars.push_back(Spot{V3(904.f, (float)GROUND + 2, 540.f), 1.5708f, VT_HELI});
    cars.push_back(Spot{V3(880.f, (float)GROUND + 1, 600.f), 1.5708f, VT_BOAT});
    cars.push_back(Spot{V3(400.f, (float)GROUND + 1, 684.f), 1.5708f, VT_BOAT});
    // expansion
    cars.push_back(Spot{V3(1250.f, (float)GROUND + 4, 334.f), -1.5708f, VT_PLANE});   // desert airstrip
    cars.push_back(Spot{V3(1340.f, (float)GROUND + 1, 120.f), 0.f, VT_TANK});
    cars.push_back(Spot{V3(1400.f, (float)GROUND + 1, 120.f), 0.f, VT_TANK});
    cars.push_back(Spot{V3(1460.f, (float)GROUND + 2, 320.f), 0.f, VT_HELI});
    cars.push_back(Spot{V3(1360.f, (float)GROUND + 1, 300.f), 1.5708f, VT_TRUCK});
    cars.push_back(Spot{V3(1106.f, (float)GROUND + 1, 460.f), 0.f, VT_CAR});
    cars.push_back(Spot{V3(1306.f, (float)GROUND + 1, 560.f), 0.f, VT_SPORTS});
    cars.push_back(Spot{V3(1200.f, (float)GROUND + 1, 656.f), 1.5708f, VT_BUS});
    cars.push_back(Spot{V3(1400.f, (float)GROUND + 1, 406.f), -1.5708f, VT_VAN});
    cars.push_back(Spot{V3(1220.f, (float)GROUND + 1, 96.f), 1.5708f, VT_PICKUP});
    cars.push_back(Spot{V3(200.f, (float)GROUND + 1, 866.f), 1.5708f, VT_PICKUP});
    cars.push_back(Spot{V3(520.f, (float)GROUND + 1, 866.f), -1.5708f, VT_VAN});
    cars.push_back(Spot{V3(1200.f, (float)GROUND + 1, 900.f), 1.5708f, VT_BOAT});
    cars.push_back(Spot{V3(620.f, (float)GROUND + 1, 790.f), 0.f, VT_BOAT});

    // ---- trees, avoiding structures
    struct R { int x0, z0, x1, z1; };
    std::vector<R> avoid = {{4, 6, 86, 78},     {118, 12, 192, 74},  {114, 112, 178, 176}, {195, 20, 235, 62},  {20, 165, 62, 207},
                            {190, 118, 256, 190}, {0, 80, 108, 120},  {80, 0, 108, WZ},     {120, 192, 256, 256}, {30, 122, 90, 152},
                            {100, 100, 200, 114}, {0, 282, WX, 310},  {282, 0, 310, WZ},    {310, 8, 512, 72},    {310, 112, 512, 180},
                            {392, 186, 512, 290}, {310, 192, 380, 270}, {300, 310, OWX, 512}, {6, 308, 284, 368}, {6, 396, 220, 452},
                            {220, 460, 280, 480}, {30, 460, 70, 500}, {110, 420, 310, 512} /* take-off corridor */, {300, 420, OWX, 505}, {0, 500, OWX, OWZ}, {696, 0, OWX, 450}, {756, 0, OWX, OWZ}};
    int placed = 0;
    for (int tries = 0; tries < 4000 && placed < 170; tries++) {
        int x = 6 + (int)(frand() * (OWX - 12));
        int z = 6 + (int)(frand() * (OWZ - 12));
        bool ok = true;
        for (auto& r : avoid)
            if (x > r.x0 - 8 && x < r.x1 + 8 && z > r.z0 - 8 && z < r.z1 + 8) ok = false;
        if (z > 215 && z < 260 && x > 80 && x < 115) ok = false;  // keep spawn clear
        if (!ok) continue;
        tree(x, z);
        avoid.push_back({x - 10, z - 10, x + 10, z + 10});
        placed++;
    }
    markAllDirty();
}

// ---------------------------------------------------------------- random worlds
namespace {
uint32_t ghash(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 374761393u + b * 668265263u + c * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
// smooth value noise in [0,1]
float vnoise(uint32_t seed, float x, float z) {
    int xi = (int)std::floor(x), zi = (int)std::floor(z);
    float fx = x - xi, fz = z - zi;
    auto h = [&](int a, int b) { return (ghash((uint32_t)a, (uint32_t)b, seed) & 0xFFFF) / 65535.f; };
    float u = fx * fx * (3 - 2 * fx), v = fz * fz * (3 - 2 * fz);
    float a = h(xi, zi) + (h(xi + 1, zi) - h(xi, zi)) * u;
    float b = h(xi, zi + 1) + (h(xi + 1, zi + 1) - h(xi, zi + 1)) * u;
    return a + (b - a) * v;
}
float fbm(uint32_t seed, float x, float z) {
    return vnoise(seed, x, z) * 0.55f + vnoise(seed + 7, x * 2.1f, z * 2.1f) * 0.3f + vnoise(seed + 13, x * 4.3f, z * 4.3f) * 0.15f;
}
struct Rc { int x0, z0, x1, z1; };
}  // namespace

void World::generateRandom(uint32_t seed) {
    clearFlat(WX, WZ);
    rng = seed ? seed : 1;
    const int G = GROUND;
    std::vector<Rc> used;
    auto overlaps = [&](int x0, int z0, int x1, int z1, int margin) {
        if (x0 < 6 || z0 < 6 || x1 > WX - 6 || z1 > WZ - 6) return true;
        for (auto& r : used)
            if (x0 < r.x1 + margin && x1 > r.x0 - margin && z0 < r.z1 + margin && z1 > r.z0 - margin) return true;
        return false;
    };
    auto rnd = [&](int a, int b) { return a + (int)(frand() * (b - a + 1)); };

    // ---- road grid: spacing and offsets vary per world
    const int RW = 12;
    std::vector<int> rx, rz;
    int spacing = rnd(150, 200);
    for (int x = rnd(60, 110); x < WX - 60; x += spacing + rnd(-25, 35)) rx.push_back(x);
    for (int z = rnd(60, 110); z < WZ - 60; z += spacing + rnd(-25, 35)) rz.push_back(z);
    for (int x : rx) { road(x, 0, x + RW, WZ, false); used.push_back({x - 3, 0, x + RW + 3, WZ}); }
    for (int z : rz) { road(0, z, WX, z + RW, true); used.push_back({0, z - 3, WX, z + RW + 3}); }

    // ---- blocks between the roads, each with a district type
    enum { D_DOWNTOWN, D_HOMES, D_INDUSTRY, D_FARM, D_NATURE, D_PARK };
    struct Block { int x0, z0, x1, z1, type; };
    std::vector<Block> blocks;
    std::vector<int> bx = {0}, bz = {0};
    for (int x : rx) { bx.push_back(x); bx.push_back(x + RW); }
    for (int z : rz) { bz.push_back(z); bz.push_back(z + RW); }
    bx.push_back(WX);
    bz.push_back(WZ);
    float cxw = WX * 0.5f, czw = WZ * 0.5f, maxd = std::sqrt(cxw * cxw + czw * czw);
    for (size_t i = 0; i + 1 < bx.size(); i += 2)
        for (size_t j = 0; j + 1 < bz.size(); j += 2) {
            Block b{bx[i] + 6, bz[j] + 6, bx[i + 1] - 6, bz[j + 1] - 6, D_NATURE};
            if (b.x1 - b.x0 < 40 || b.z1 - b.z0 < 40) continue;
            float mx = (b.x0 + b.x1) * 0.5f, mz = (b.z0 + b.z1) * 0.5f;
            float d = std::sqrt((mx - cxw) * (mx - cxw) + (mz - czw) * (mz - czw)) / maxd;  // 0 centre .. 1 corner
            float n = vnoise(seed + 101, mx / 260.f, mz / 260.f);
            float r = frand();
            if (d < 0.22f) b.type = r < 0.75f ? D_DOWNTOWN : D_PARK;
            else if (d < 0.55f) b.type = n < 0.3f ? D_INDUSTRY : r < 0.15f ? D_PARK : D_HOMES;
            else b.type = n < 0.45f ? D_FARM : n < 0.62f && r < 0.5f ? D_INDUSTRY : D_NATURE;
            if (WX <= 512) {  // a small world still gets a bit of everything
                static const int mix[6] = {D_DOWNTOWN, D_HOMES, D_INDUSTRY, D_PARK, D_HOMES, D_NATURE};
                b.type = mix[(i / 2 + j / 2 * 3 + (seed & 3)) % 6];
            }
            blocks.push_back(b);
        }

    // ---- the airstrip on a long open block (worlds of 1024+ only)
    // ---- the airstrip: along the south edge, past the last street (worlds of 1024+ only)
    if (WX >= 1024) {
        int z0 = WZ - 50, x0 = 60, x1 = WX - 60;
        fill(x0, G - 1, z0, x1, G, z0 + 26, M_ASPHALT);
        for (int x = x0 + 20; x < x1 - 20; x += 24) fill(x, G - 1, z0 + 12, x + 10, G, z0 + 14, M_PLASTER);
        used.push_back({x0 - 20, z0 - 40, x1 + 20, WZ});  // nothing tall next to it
        cars.push_back(Spot{V3((float)x1 - 40.f, (float)G + 4, (float)z0 + 13.f), -1.5708f, VT_PLANE});
        hangar(x1 - 30 - 86, z0 - 112, 86, 70);
        used.push_back({x1 - 120, z0 - 116, x1 - 26, z0 - 38});
    }

    // ---- buildings: a few random placement tries per block
    static const uint8_t WALLS[4] = {M_BRICK, M_PLASTER, M_CONCRETE, M_BRICK};
    for (auto& b : blocks) {
        int W0 = b.x1 - b.x0, D0 = b.z1 - b.z0;
        auto tryPlace = [&](int w, int d, int tries, auto&& build) {
            if (w > W0 || d > D0) return false;
            for (int t = 0; t < tries; t++) {
                int x = rnd(b.x0, b.x1 - w), z = rnd(b.z0, b.z1 - d);
                if (overlaps(x, z, x + w, z + d, 6)) continue;
                used.push_back({x, z, x + w, z + d});
                build(x, z);
                return true;
            }
            return false;
        };
        int area = W0 * D0;
        switch (b.type) {
            case D_DOWNTOWN:
                for (int k = 0; k < area / 2600; k++) {
                    if (frand() < 0.55f) {
                        int sz = rnd(36, 46);
                        tryPlace(sz, sz, 8, [&](int x, int z) { tower(x, z, sz, rnd(3, 7)); });
                    } else {
                        int w = rnd(44, 62), d = rnd(36, 48);
                        tryPlace(w, d, 8, [&](int x, int z) { house(x, z, w, d, rnd(2, 4), WALLS[rnd(0, 3)], M_CONCRETE, M_ROOF); });
                    }
                }
                break;
            case D_HOMES:
                for (int k = 0; k < area / 2400; k++) {
                    int w = rnd(34, 56), d = rnd(28, 42);
                    tryPlace(w, d, 8, [&](int x, int z) { house(x, z, w, d, rnd(1, 2), WALLS[rnd(0, 3)], M_WOOD, M_ROOF); });
                }
                if (frand() < 0.35f) tryPlace(22, 22, 6, [&](int x, int z) { waterTower(x, z); });
                break;
            case D_INDUSTRY:
                if (!tryPlace(122, 74, 6, [&](int x, int z) { factory(x, z); }))
                    tryPlace(90, 74, 6, [&](int x, int z) { hangar(x, z, 86, 70); });
                for (int k = 0; k < area / 5000; k++) {
                    bool ax = frand() < 0.5f;
                    int lx = ax ? 58 : 24, lz = ax ? 24 : 58;
                    tryPlace(lx, lz, 6, [&](int x, int z) { container(x, z, lx, lz, frand() < 0.5f); });
                }
                if (frand() < 0.5f) tryPlace(14, 14, 6, [&](int x, int z) { crane(x, z); });
                if (frand() < 0.4f) tryPlace(90, 38, 6, [&](int x, int z) { gasStation(x, z); });
                break;
            case D_FARM:
                tryPlace(100, 42, 8, [&](int x, int z) { farm(x, z); });
                if (frand() < 0.3f) tryPlace(90, 38, 6, [&](int x, int z) { gasStation(x, z); });
                break;
            case D_PARK:
            case D_NATURE: {
                if (frand() < (b.type == D_PARK ? 0.7f : 0.45f) && W0 > 90 && D0 > 80) {  // a lake
                    int lw = std::min(W0 - 20, rnd(70, 160)), ld = std::min(D0 - 20, rnd(60, 120));
                    tryPlace(lw, ld, 6, [&](int x, int z) {
                        lake(x, z, x + lw, z + ld);
                        if (lw > 60 && ld > 50) cars.push_back(Spot{V3(x + lw * 0.5f, (float)G + 1, z + ld * 0.5f), frand() * 6.28f, VT_BOAT});
                        if (frand() < 0.3f) lighthouse(x + lw - 6, z + 6, true);
                    });
                }
                break;
            }
        }
    }

    // ---- hills in the nature / farm blocks (kept flat near roads and buildings)
    for (auto& b : blocks) {
        if (b.type != D_NATURE && b.type != D_FARM) continue;
        float amp = b.type == D_NATURE ? 26.f : 10.f;
        for (int z = b.z0; z < b.z1; z++)
            for (int x = b.x0; x < b.x1; x++) {
                if (waterH[z * WX + x]) continue;
                int edge = std::min(std::min(x - b.x0, b.x1 - 1 - x), std::min(z - b.z0, b.z1 - 1 - z));
                float fade = std::min(1.f, edge / 24.f);
                bool nearUsed = false;
                for (size_t k = 0; k < used.size() && !nearUsed; k++) {
                    const Rc& r = used[k];
                    if (r.x1 - r.x0 >= WX - 1 || r.z1 - r.z0 >= WZ - 1) continue;  // roads: handled by the edge fade
                    if (x > r.x0 - 14 && x < r.x1 + 14 && z > r.z0 - 14 && z < r.z1 + 14) nearUsed = true;
                }
                if (nearUsed) continue;
                float hgt = (fbm(seed + 31, x / 90.f, z / 90.f) - 0.35f) * amp * 1.6f * fade;
                int h = (int)hgt;
                if (h <= 0) continue;
                h = std::min(h, 60);
                fill(x, G - 1, z, x + 1, G + h - 1, z + 1, M_DIRT);
                put(x, G + h - 1, z, M_GRASS);
                if (h > 18 && vnoise(seed + 55, x / 9.f, z / 9.f) > 0.72f) fill(x, G + h - 3, z, x + 1, G + h + 1, z + 1, M_ROCK);
            }
    }
    // ---- trees on free ground, following the terrain
    auto groundAt = [&](int x, int z) {
        int y = G - 1;
        while (y < WY - 40 && (get(x, y + 1, z) == M_DIRT || get(x, y + 1, z) == M_GRASS || get(x, y + 1, z) == M_ROCK)) y++;
        return y;
    };
    for (auto& b : blocks) {
        int want = b.type == D_NATURE ? 60 : b.type == D_PARK ? 40 : b.type == D_HOMES ? 10 : b.type == D_FARM ? 8 : 2;
        want = want * (b.x1 - b.x0) * (b.z1 - b.z0) / 25000;
        for (int t = 0, placed = 0; t < want * 6 && placed < want; t++) {
            int x = rnd(b.x0 + 4, b.x1 - 4), z = rnd(b.z0 + 4, b.z1 - 4);
            if (overlaps(x - 9, z - 9, x + 9, z + 9, 0)) continue;
            int gy = groundAt(x, z);
            if (get(x, gy, z) != M_GRASS || waterH[z * WX + x]) continue;
            tree(x, z, gy + 1);
            used.push_back({x - 9, z - 9, x + 9, z + 9});
            placed++;
        }
    }
    // ---- street lamps along the roads
    for (int x : rx)
        for (int z = 20; z < WZ - 20; z += 64) {
            if (!overlaps(x - 5, z, x - 2, z + 2, 0)) streetLamp(x - 4, z, 1, 0);
        }
    for (int z : rz)
        for (int x = 52; x < WX - 20; x += 64) {
            if (!overlaps(x, z + RW + 2, x + 2, z + RW + 5, 0)) streetLamp(x, z + RW + 2, 0, -1);
        }
    // ---- vehicles parked along the roads, a tank and a helicopter
    static const int CARS[7] = {VT_CAR, VT_SPORTS, VT_VAN, VT_PICKUP, VT_CAR, VT_BUS, VT_TRUCK};
    int nCars = std::max(4, WX * WZ / 60000);
    for (int k = 0; k < nCars; k++) {
        if (frand() < 0.5f && !rx.empty()) {
            int x = rx[rnd(0, (int)rx.size() - 1)];
            float z = (float)rnd(30, WZ - 30);
            cars.push_back(Spot{V3(x + (frand() < 0.5f ? 3.5f : 8.5f), (float)G + 1, z), frand() < 0.5f ? 0.f : 3.1416f, CARS[rnd(0, 6)]});
        } else if (!rz.empty()) {
            int z = rz[rnd(0, (int)rz.size() - 1)];
            float x = (float)rnd(30, WX - 30);
            cars.push_back(Spot{V3(x, (float)G + 1, z + (frand() < 0.5f ? 3.5f : 8.5f)), frand() < 0.5f ? 1.5708f : -1.5708f, CARS[rnd(0, 6)]});
        }
    }
    for (auto& b : blocks)
        if (b.type == D_INDUSTRY) {
            for (int t = 0; t < 30; t++) {
                int x = rnd(b.x0, b.x1 - 20), z = rnd(b.z0, b.z1 - 20);
                if (overlaps(x, z, x + 20, z + 20, 2)) continue;
                cars.push_back(Spot{V3(x + 10.f, (float)G + 1, z + 10.f), 0.f, VT_TANK});
                used.push_back({x, z, x + 20, z + 20});
                break;
            }
            break;
        }
    for (int t = 0; t < 60; t++) {  // helipad
        auto& b = blocks[rnd(0, (int)blocks.size() - 1)];
        if (b.type == D_NATURE) continue;
        int x = rnd(b.x0, std::max(b.x0, b.x1 - 30)), z = rnd(b.z0, std::max(b.z0, b.z1 - 30));
        if (overlaps(x, z, x + 30, z + 30, 2)) continue;
        fill(x, G - 1, z, x + 30, G, z + 30, M_CONCRETE);
        fill(x + 8, G - 1, z + 13, x + 22, G, z + 17, M_PAINT);
        cars.push_back(Spot{V3(x + 15.f, (float)G + 2, z + 15.f), 0.f, VT_HELI});
        used.push_back({x, z, x + 30, z + 30});
        break;
    }
    // ---- player start: on the road crossing nearest the middle
    float best = 1e9f;
    for (int x : rx)
        for (int z : rz) {
            float d = std::fabs(x - cxw) + std::fabs(z - czw);
            if (d < best) {
                best = d;
                playerSpawn = V3(x + 6.f, (float)G, z + RW + 10.f);
            }
        }
    if (rx.empty() || rz.empty()) playerSpawn = V3(cxw, (float)G + 2, czw);
    markAllDirty();
}
