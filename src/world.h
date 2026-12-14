// Voxel world: storage, materials, generation, meshing, raycasting, structural checks
#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include <memory>
#include "vmath.h"

enum : uint8_t {
    M_AIR = 0,
    M_BEDROCK,
    M_DIRT,
    M_GRASS,
    M_CONCRETE,
    M_BRICK,
    M_WOOD,
    M_GLASS,
    M_METAL,
    M_LEAVES,
    M_ROOF,
    M_PLASTER,
    M_ASPHALT,
    M_SAND,
    M_CHAR,    // burnt wood
    M_LAMP,    // emits light
    M_RUBBER,
    M_FABRIC,  // furniture, very flammable
    // Teardown-style tiers: "hard" materials ignore every tool, heavy metal needs a real explosion
    M_HARDMETAL,    // unbreakable steel (load-bearing frames, safes)
    M_HARDMASONRY,  // unbreakable foundations / bunkers
    M_ROCK,
    M_ICE,
    M_PLASTIC,
    M_HEAVYMETAL,   // only bombs, C4 and barrels break it
    M_PAINT,        // glossy painted car body steel (red, blue, white, yellow)
    M_CUSTOM0,      // 6 user materials from the editor: own colour, properties copied from a base
    M_CUSTOM5 = M_CUSTOM0 + 5,
    M_WIRE,         // power wire (circuits): carries the signal of levers / buttons, carries no load
    M_COUNT
};

struct MaterialInfo {
    const char* name;
    uint8_t pal[4][3];  // color palette: each voxel picks one entry (shade >> 6)
    float var;          // brightness variation per voxel
    int hardness;       // tool power needed to break
    float density;      // kg per voxel (voxel = 10x10x10 cm)
    float friction;     // Coulomb friction coefficient
    float restitution;  // bounciness
    float breakSpeed;   // impact speed (voxels/s) that shatters it
    float strength;     // load (kg) one voxel can carry before it gives way
    float flammable;    // 0 = never burns, 1 = catches fire instantly
    float burnTime;     // seconds a voxel burns
};
// shade byte = palette index (2 bits) << 6 | brightness (6 bits, 32 = neutral)
const uint8_t SHADE_DEF = 32;
inline uint8_t makeShade(int pal, int bright) { return (uint8_t)((pal & 3) << 6 | (bright < 0 ? 0 : bright > 63 ? 63 : bright)); }
inline bool isTerrain(uint8_t m) { return m == M_BEDROCK || m == M_DIRT || m == M_GRASS || m == M_ASPHALT || m == M_SAND; }
// ---- which materials stick together
// Attachments (glass, plastic, fabric, rubber, lamps, leaves) hang on whatever they touch but
// carry nothing. Structural groups bond within themselves; metal and wood also bond to masonry
// (rebar, beams in walls); everything bonds to the terrain.
// user materials (editor): colour + a base material whose behaviour they copy, scaled
const int NCUSTOM = 6;
struct CustomMat {
    uint8_t rgb[3] = {200, 120, 60};
    uint8_t base = 4;          // M_CONCRETE
    float strengthMul = 1.f;   // load it carries / how hard it is to break
    float densityMul = 1.f;
    uint8_t flammable = 0;     // 0 = like the base, 1 = burns
    uint8_t pad[3] = {0, 0, 0};
};
extern CustomMat g_custom[NCUSTOM];
void applyCustomMats();  // rebuilds g_mats[M_CUSTOM0..] from g_custom
inline uint8_t baseMat(uint8_t m) { return m >= M_CUSTOM0 && m <= M_CUSTOM5 ? g_custom[m - M_CUSTOM0].base : m; }
enum { BG_TERRAIN, BG_MASONRY, BG_METAL, BG_WOOD, BG_ATTACH };
inline int bondGroup(uint8_t m) {
    m = baseMat(m);
    if (isTerrain(m)) return BG_TERRAIN;
    switch (m) {
        case M_METAL: case M_HARDMETAL: case M_HEAVYMETAL: case M_PAINT: return BG_METAL;
        case M_WOOD: case M_CHAR: return BG_WOOD;
        case M_GLASS: case M_PLASTIC: case M_FABRIC: case M_RUBBER: case M_LAMP: case M_LEAVES: case M_WIRE: return BG_ATTACH;
        default: return BG_MASONRY;  // concrete, brick, plaster, roof, rock, ice, hard masonry
    }
}
inline bool isAttach(uint8_t m) { return bondGroup(m) == BG_ATTACH; }
// structural bond between two neighbouring structural (non-attachment) voxels
inline bool bonds(uint8_t a, uint8_t b) {
    int ga = bondGroup(a), gb = bondGroup(b);
    if (ga == BG_ATTACH || gb == BG_ATTACH) return false;
    if (ga == gb || ga == BG_TERRAIN || gb == BG_TERRAIN) return true;
    return ga == BG_MASONRY || gb == BG_MASONRY;  // metal-masonry, wood-masonry (not wood-metal)
}
extern MaterialInfo g_mats[M_COUNT];
// Tool power tiers (compared with MaterialInfo::hardness): 1-2 soft, 3-4 medium, 5 hard, 6 heavy, 99 unbreakable
inline const char* tierName(int hardness) {
    return hardness >= 99 ? "unbreakable" : hardness >= 6 ? "heavy (explosives only)" : hardness >= 5 ? "hard (torch, laser, explosives)"
         : hardness >= 3 ? "medium (guns, explosives)" : "soft (anything)";
}
// what an impact on this material sounds like: 0 masonry, 1 wood, 2 metal, 3 glass, 4 soft
inline int soundClass(uint8_t m) {
    switch (baseMat(m)) {
        case 7: case 21: return 3;            // glass, ice
        case 8: case 18: case 23: case 24: case M_WIRE: return 2;   // metals
        case 6: case 14: case 10: return 1;   // wood, charcoal, roof tiles
        case 9: case 17: case 2: case 3: case 13: case 16: case 22: return 4;
        default: return 0;
    }
}

uint32_t hash3(int x, int y, int z);
void voxelColor(uint8_t m, uint8_t shade, uint8_t out[3]);

#pragma pack(push, 1)
struct Vtx {
    float x, y, z;
    uint8_t r, g, b, a;  // a = ambient occlusion
    int8_t nx, ny, nz, pad;
};
#pragma pack(pop)
static_assert(sizeof(Vtx) == 20, "Vtx must be 20 bytes");

extern const int FACE_N[6][3];
extern const int FACE_U[6][3];
extern const int FACE_V[6][3];

// Generic voxel mesher with per-vertex ambient occlusion.
// get(x,y,z) returns (material | shade << 8), material 0 = empty.
// colorOf(x, y, z, value, rgb[3]) gives a voxel's colour.
template <class G, class C>
void meshRegionC(int x0, int y0, int z0, int x1, int y1, int z1, const G& get, const C& colorOf, std::vector<Vtx>& out) {
    static const int CA[4] = {0, 1, 1, 0};
    static const int CB[4] = {0, 0, 1, 1};
    for (int y = y0; y < y1; y++)
        for (int z = z0; z < z1; z++)
            for (int x = x0; x < x1; x++) {
                uint16_t v = get(x, y, z);
                uint8_t m = (uint8_t)(v & 255);
                if (!m) continue;
                uint8_t col[3];
                colorOf(x, y, z, v, col);
                for (int f = 0; f < 6; f++) {
                    const int* n = FACE_N[f];
                    const int* u = FACE_U[f];
                    const int* w = FACE_V[f];
                    int ax = x + n[0], ay = y + n[1], az = z + n[2];
                    uint8_t nm = (uint8_t)(get(ax, ay, az) & 255);
                    if (nm && !(nm == M_GLASS && m != M_GLASS)) continue;  // faces behind glass stay visible
                    int bx = x + (n[0] > 0), by = y + (n[1] > 0), bz = z + (n[2] > 0);
                    int ao[4];
                    Vtx q[4];
                    for (int k = 0; k < 4; k++) {
                        int a = CA[k], b = CB[k];
                        int su = a ? 1 : -1, sv = b ? 1 : -1;
                        bool s1 = (get(ax + u[0] * su, ay + u[1] * su, az + u[2] * su) & 255) != 0;
                        bool s2 = (get(ax + w[0] * sv, ay + w[1] * sv, az + w[2] * sv) & 255) != 0;
                        bool c = (get(ax + u[0] * su + w[0] * sv, ay + u[1] * su + w[1] * sv, az + u[2] * su + w[2] * sv) & 255) != 0;
                        ao[k] = (s1 && s2) ? 0 : 3 - (int)s1 - (int)s2 - (int)c;
                        Vtx& t = q[k];
                        t.x = (float)(bx + u[0] * a + w[0] * b);
                        t.y = (float)(by + u[1] * a + w[1] * b);
                        t.z = (float)(bz + u[2] * a + w[2] * b);
                        t.r = col[0]; t.g = col[1]; t.b = col[2];
                        t.a = (uint8_t)(ao[k] * 85);
                        t.nx = (int8_t)(n[0] * 127); t.ny = (int8_t)(n[1] * 127); t.nz = (int8_t)(n[2] * 127);
                        t.pad = (int8_t)m;  // material id for the shader
                    }
                    if (ao[0] + ao[2] > ao[1] + ao[3]) {
                        out.push_back(q[0]); out.push_back(q[1]); out.push_back(q[2]);
                        out.push_back(q[0]); out.push_back(q[2]); out.push_back(q[3]);
                    } else {
                        out.push_back(q[1]); out.push_back(q[2]); out.push_back(q[3]);
                        out.push_back(q[1]); out.push_back(q[3]); out.push_back(q[0]);
                    }
                }
            }
}

template <class G>
void meshRegion(int x0, int y0, int z0, int x1, int y1, int z1, const G& get, std::vector<Vtx>& out) {
    meshRegionC(x0, y0, z0, x1, y1, z1, get,
                [](int, int, int, uint16_t v, uint8_t* c) { voxelColor((uint8_t)(v & 255), (uint8_t)(v >> 8), c); }, out);
}

// Sphere (center c, radius r, grid coordinates: voxel (i,j,k) spans [i,i+1)) against a voxel grid.
// Returns the deepest contact: normal pointing out of the solid, and penetration depth.
template <class S>
bool sphereVsGrid(const V3& c, float r, const S& solid, V3& nOut, float& depthOut) {
    int x0 = (int)std::floor(c.x - r), x1 = (int)std::floor(c.x + r);
    int y0 = (int)std::floor(c.y - r), y1 = (int)std::floor(c.y + r);
    int z0 = (int)std::floor(c.z - r), z1 = (int)std::floor(c.z + r);
    float best = 0;
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (!solid(x, y, z)) continue;
                V3 q(std::fmin(std::fmax(c.x, (float)x), (float)x + 1), std::fmin(std::fmax(c.y, (float)y), (float)y + 1),
                     std::fmin(std::fmax(c.z, (float)z), (float)z + 1));
                V3 d = c - q;
                float d2 = dot(d, d);
                if (d2 >= r * r) continue;
                V3 n;
                float depth;
                if (d2 > 1e-8f) {
                    float dist = std::sqrt(d2);
                    n = d / dist;
                    depth = r - dist;
                } else {
                    float bestF = 1e9f;
                    n = V3(0, 1, 0);
                    for (int f = 0; f < 6; f++) {
                        if (solid(x + FACE_N[f][0], y + FACE_N[f][1], z + FACE_N[f][2])) continue;
                        float fd;
                        switch (f) {
                            case 0: fd = x + 1 - c.x; break;
                            case 1: fd = c.x - x; break;
                            case 2: fd = y + 1 - c.y; break;
                            case 3: fd = c.y - y; break;
                            case 4: fd = z + 1 - c.z; break;
                            default: fd = c.z - z; break;
                        }
                        if (fd < bestF) {
                            bestF = fd;
                            n = V3((float)FACE_N[f][0], (float)FACE_N[f][1], (float)FACE_N[f][2]);
                        }
                    }
                    depth = r + (bestF < 1e9f ? bestF : 0.5f);
                }
                if (depth > best) {
                    best = depth;
                    nOut = n;
                }
            }
    if (best > 0) {
        depthOut = best;
        return true;
    }
    return false;
}

// World size in voxels. The height is fixed; the ground size is chosen per world (small .. huge) and is
// set once at start-up, before the world and the GPU volumes are created (another size = restart).
extern int WX, WZ;
const int WY = 160;
const int CS = 32;
const int NCY = WY / CS;
extern int NCX, NCZ, NCHUNK;
void setWorldDims(int wx, int wz);
uint8_t shadeFor(uint8_t m, int x, int y, int z);  // procedural colour variation of a material at a cell
const int GROUND = 12;  // first free y above the ground
const int WATER_Y = GROUND - 1;  // lake surface height

struct LampDef { int x, y, z; float r, g, b, radius; };
struct DoorDef { int x, y, z, w, h; };  // opening in a wall facing z
struct Spot { V3 p; float yaw; int type; };
// circuit devices (levers, buttons, powered lamps) sit in an empty cell, mounted on the block at +s
enum DeviceType { DEV_LEVER, DEV_BUTTON, DEV_LAMP, DEV_COUNT };
struct DeviceDef {
    int16_t x = 0, y = 0, z = 0;
    uint8_t type = 0, on = 0, powered = 0;
    int8_t sx = 0, sy = -1, sz = 0;
    float timer = 0;  // button: seconds it stays pressed
};
static_assert(sizeof(DeviceDef) == 16, "DeviceDef is saved raw");

struct World {
    std::vector<uint8_t> mat, shade, dirty;
    std::vector<uint8_t> texDirty;  // chunk needs re-upload to the GPU voxel texture
    // fire intensity per voxel (0 = not burning), stored only for chunks that ever burned:
    // a dense array cost 1 byte for each of the ~250 million voxels
    struct HeatGrid {
        std::vector<std::unique_ptr<uint8_t[]>> blocks;  // per chunk, CS^3, allocated on first fire
        static int chunkOf(int wi);
        static int local(int wi);
        uint8_t get(int wi) const {
            const auto& b = blocks[chunkOf(wi)];
            return b ? b[local(wi)] : 0;
        }
        void set(int wi, uint8_t v) {
            auto& b = blocks[chunkOf(wi)];
            if (!b) {
                if (!v) return;
                b.reset(new uint8_t[CS * CS * CS]());
            }
            b[local(wi)] = v;
        }
        const uint8_t* chunk(int ci) const { return blocks[ci].get(); }
        void clear() {
            for (auto& b : blocks) b.reset();
        }
    } heat;
    std::vector<uint8_t> waterH;    // per column (x,z): water fills air cells with y < waterH
    // level description produced by generate()
    std::vector<LampDef> lamps;
    std::vector<V3> hangLamps;
    std::vector<DoorDef> doors;
    std::vector<Spot> cars;
    bool isWater(int x, int y, int z) const {
        return inside(x, y, z) && y < waterH[z * WX + x] && !mat[idx(x, y, z)];
    }
    float waterAt(float x, float z) const {
        int ix = (int)x, iz = (int)z;
        if ((unsigned)ix >= (unsigned)WX || (unsigned)iz >= (unsigned)WZ) return -1.f;
        return waterH[iz * WX + ix] ? (float)waterH[iz * WX + ix] : -1.f;
    }
    // coarse occupancy (4x4x4 blocks) for fast collision rejection
    static const int CB = 4, CBY = WY / CB;
    int CBX = 0, CBZ = 0;
    std::vector<uint8_t> coarse, coarseDirty;
    void updateCoarse();
    bool coarseEmpty(const V3& mn, const V3& mx) const;
    // visit marks for findFloating: a small hash table of the voxels one call touched
    // (a dense 16 bit array over the whole world cost ~500 MB and a full clear every few calls)
    struct StampMap {
        std::vector<int> keys;
        std::vector<uint32_t> vals;
        std::vector<int> used;
        uint32_t mask = 0;
        void reset() {
            if (keys.empty() || used.size() * 4 > keys.size()) grow(std::max<size_t>(1 << 16, used.size() * 4));
            for (int h : used) keys[h] = -1;
            used.clear();
        }
        void grow(size_t n) {
            size_t sz = 1;
            while (sz < n) sz <<= 1;
            std::vector<int> ok = keys;
            std::vector<uint32_t> ov = vals;
            std::vector<int> ou = used;
            keys.assign(sz, -1);
            vals.assign(sz, 0);
            used.clear();
            mask = (uint32_t)sz - 1;
            for (int h : ou) set(ok[h], ov[h]);
        }
        uint32_t get(int k) const {
            uint32_t h = ((uint32_t)k * 2654435761u) & mask;
            while (keys[h] != -1) {
                if (keys[h] == k) return vals[h];
                h = (h + 1) & mask;
            }
            return 0;
        }
        void set(int k, uint32_t v) {
            if ((used.size() + 1) * 2 > keys.size()) grow(keys.size() * 2);
            uint32_t h = ((uint32_t)k * 2654435761u) & mask;
            while (keys[h] != -1 && keys[h] != k) h = (h + 1) & mask;
            if (keys[h] == -1) {
                used.push_back((int)h);
                keys[h] = k;
            }
            vals[h] = v;
        }
    } stamp;
    V3 playerSpawn = V3(96.f, 12.f, 238.f);
    int sizeX = WX, sizeZ = WZ;  // playable area of the map (editor can make smaller maps)
    std::vector<V3> fuelPumps;  // refuelling points (gas stations)
    std::vector<DeviceDef> devices;  // circuit parts

    World();
    static bool inside(int x, int y, int z) { return (unsigned)x < (unsigned)WX && (unsigned)y < (unsigned)WY && (unsigned)z < (unsigned)WZ; }
    static int idx(int x, int y, int z) { return (y * WZ + z) * WX + x; }
    uint8_t get(int x, int y, int z) const {
        if (inside(x, y, z)) return mat[idx(x, y, z)];
        return y >= WY ? M_AIR : M_BEDROCK;  // invisible walls and floor
    }
    uint8_t shadeAt(int x, int y, int z) const { return inside(x, y, z) ? shade[idx(x, y, z)] : SHADE_DEF; }
    void setRaw(int x, int y, int z, uint8_t m, uint8_t s) {
        int i = idx(x, y, z);
        mat[i] = m;
        shade[i] = s;
    }
    void markDirtyBox(int x0, int y0, int z0, int x1, int y1, int z1);
    // boxes of voxels changed since the last physics step: sleeping bodies there are woken
    // (an object must never hang in the air after its support burned or collapsed)
    std::vector<std::array<int, 6>> changedBoxes;
    void markAllDirty();
    void generate(uint32_t seed);        // the classic hand-made city (needs the large size)
    void generateRandom(uint32_t seed);  // a procedural world of any size: roads, districts, hills, lakes
    void meshChunk(int ci, std::vector<Vtx>& out) const;
    // simplified mesh of a chunk: s x s x s voxel blocks merged into one cell with the averaged colour (s = 2 or 4)
    void meshChunkLod(int ci, int s, std::vector<Vtx>& out) const;
    bool raycast(V3 o, V3 d, float maxT, int hit[3], int nrm[3], float& t) const;
    // Finds groups of voxels in the region that are no longer connected to the ground.
    void findFloating(int x0, int y0, int z0, int x1, int y1, int z1, std::vector<std::vector<int>>& comps, int maxVisit);

    // prefabs (also used by the map editor)
    void clearFlat(int sx = WX, int sz = WZ);
    void rebuildLamps();
    uint32_t rng = 1;
    float frand();
    void put(int x, int y, int z, uint8_t m);
    void fill(int x0, int y0, int z0, int x1, int y1, int z1, uint8_t m);
    void line(V3 a, V3 b, int thick, uint8_t m);
    void house(int x0, int z0, int w, int d, int floors, uint8_t wallM, uint8_t floorM, uint8_t roofM);
    void tower(int x0, int z0, int size, int floors);
    void waterTower(int x0, int z0);
    void tree(int x, int z, int g = GROUND);
    void container(int x0, int z0, int lx, int lz, bool alongX);
    void lake(int x0, int z0, int x1, int z1);
    void streetLamp(int x, int z, int armDx, int armDz);
    void sofa(int x, int y, int z);
    void hangar(int x0, int z0, int w, int d);
    void road(int x0, int z0, int x1, int z1, bool alongX);
    void cylinder(int cx, int cz, float r, int y0, int y1, uint8_t m, bool hollow);
    // bigger set pieces (also editor prefabs); x0,z0 = north-west corner
    void factory(int x0, int z0);      // 150 x 70
    void farm(int x0, int z0);         // barn + silos, 100 x 40
    void gasStation(int x0, int z0);   // 100 x 36
    void crane(int cx, int cz);        // gantry crane, jib +x
    void lighthouse(int cx, int cz, bool rockBase);
};
