// Rigid-body voxel physics, real voxel debris and visual effects
#pragma once
#include <memory>
#include <vector>
#include "world.h"

struct CPt {  // collision sample point: voxel center in grid coords
    V3 p;
    uint8_t m;
};

struct Body {
    int id = 0;
    int sx = 0, sy = 0, sz = 0;
    std::vector<uint8_t> mat, shade;
    std::vector<CPt> pts;
    V3 com;  // center of mass, grid coords
    V3 pos;  // center of mass, world coords
    Quat q;
    V3 v, w;
    float mass = 1, invMass = 1;
    M3 invIlocal, R, invIw;
    V3 aabbMin, aabbMax;
    int count = 0;
    bool asleep = false;
    float sleepTimer = 0, sleepAge = 0, age = 0, breakCooldown = 0;
    bool dead = false, damaged = false;
    bool noFracture = false;  // vehicles: no structural splitting on impacts
    int fractureGen = 0;      // how many times this piece has already been split by impacts
    float splitKick = 0;      // set by structural fracture: pieces fly apart this fast when split
    bool touching = false;  // had contacts during the last substep
    bool wet = false;       // was in water last substep (for splashes)
    int jointCount = 0;     // attached by hinges / ropes (never baked into the world)
    bool hasGlass = false;  // drawn again in the transparent glass pass
    int lampCount = 0;      // voxels of lamp material: the body is a light source
    V3 lampLocal;           // their average position (grid coords)
    float submerged = 0;    // fraction under water
    V3 gridOrigin;          // where this grid's (0,0,0) was in the grid of the body it was split from
    float impactDamage = 0; // accumulated impact severity (vehicles read and reset it)
    float buoyancy = 1.f;   // kg of water displaced per submerged voxel (hollow hulls: more)
    // GPU data, owned by the renderer
    unsigned vao = 0, vbo = 0;
    int nverts = 0;
    bool meshDirty = true;

    int li(int x, int y, int z) const { return (y * sz + z) * sx + x; }
    uint8_t get(int x, int y, int z) const {
        if ((unsigned)x >= (unsigned)sx || (unsigned)y >= (unsigned)sy || (unsigned)z >= (unsigned)sz) return 0;
        return mat[li(x, y, z)];
    }
    V3 toGrid(const V3& wp) const { return mulT(R, wp - pos) + com; }
    V3 toWorld(const V3& g) const { return pos + R * (g - com); }
    V3 velAt(const V3& wp) const { return v + cross(w, wp - pos); }
    void updateDerived();
};

struct Debris {  // a single real voxel flying around; becomes part of the world when it comes to rest
    V3 p, v, spin;
    Quat q;
    uint8_t m, s;
    float restT, life;
};

struct Effect {  // purely visual: smoke, fire, sparks, water
    V3 p, v;
    float life, maxLife, size;
    uint8_t r, g, b, type;  // 1 smoke, 2 fire, 3 spark, 4 water drop, 5 rain splash
};

struct VoxRec {
    int x, y, z;
    uint8_t m, s;
};

// Constraints between a body and the world or another body.
enum JointType { J_BALL = 0, J_ROPE = 1 };
struct Joint {
    int type = J_BALL;
    int a = 0, b = 0;    // body ids, b = 0 means the static world
    V3 la, lb;           // anchor in a's grid coords; in b's grid coords (or world point)
    float len = 0;       // rope: maximum length
    float breakForce = 0;
    int wx = -1, wy = 0, wz = 0;  // world voxel holding the anchor (joint breaks when it is destroyed)
    bool dead = false;
};
extern std::vector<Joint> g_joints;

extern World* W;
extern std::vector<std::unique_ptr<Body>> g_bodies;
extern std::vector<Debris> g_debris;
extern std::vector<Effect> g_effects;
extern std::vector<unsigned> g_glGarbage;  // vao/vbo pairs to delete
extern long long g_destroyed;
extern bool (*g_cellBlocked)(int x, int y, int z);  // e.g. occupied by the player
extern float g_shake;
extern void (*g_substepHook)(float h);  // called every physics substep (vehicles)

float frnd();
float frnd2();
V3 randDir();

void physReset();
void spawnDust(V3 p, float size);
// Creates a body from voxels given in a local grid; world = origin + R(q) * grid.
Body* spawnBody(const std::vector<VoxRec>& vox, V3 origin, Quat q);
int addJoint(int type, int bodyA, V3 worldA, int bodyB, V3 worldB, float breakForce, float ropeLen = 0);
// structure.cpp
void structQueue(int x0, int y0, int z0, int x1, int y1, int z1, float delay = 0.35f);
void structUpdate(float dt);
int structCalibrate(const char* cachePath = nullptr);  // the result is cached in cachePath (keyed by a hash of the world)
void structReset();
// fire.cpp
int igniteSphere(V3 c, float r, float chance);
int extinguishSphere(V3 c, float r);
void fireUpdate(float dt, float rain);
int fireLights(V3* out, float* strength, int maxN);
int fireCount();
void fireReset();
// liquid.cpp: poured water and fuel (1..8 parts per voxel cell), Minecraft-like flow
enum { LQ_WATER = 1, LQ_FUEL = 2 };
int liquidAdd(int x, int y, int z, int type, int amount, bool burning = false);  // returns the parts placed
int liquidAt(int x, int y, int z, int* type = nullptr);                          // parts 0..8
int liquidTake(V3 p, float r, int type, int maxAmount);                           // scoops parts up
void igniteLiquid(V3 p, float r);
bool liquidBurningNear(V3 p, float r);
void liquidUpdate(float dt);
void liquidReset();
int liquidCount();
bool liquidTakeChanged();
void liquidMesh(std::vector<float>& v);
int liquidLights(V3* out, float* strength, int maxN);
void physStep(float dt);
extern float g_prof[8];  // worst section times (ms): 0 substeps 1 breaks 2 merge 3 debris 4 structure 5 fire
double profNow();
void spawnEffect(V3 p, V3 v, float life, float size, uint8_t r, uint8_t g, uint8_t b, uint8_t type);
void spawnDebris(V3 p, V3 v, uint8_t m, uint8_t s);
// Removes voxels (world and bodies) within radius r whose hardness <= power.
// impact of a falling / ramming object on the static world (breaks what cannot take the speed)
void crushAt(V3 p, float r, float speed);
int destroySphere(V3 c, float r, int power, int debrisBudget, float debrisSpeed = 8.f);
extern V3 g_wind;  // wind velocity, voxels/s; pushes bodies, debris and smoke
void applyExplosionImpulse(V3 c, float R, float strength);
// Turns any voxels in the region that are not connected to the ground into loose bodies.
void detachRegion(int x0, int y0, int z0, int x1, int y1, int z1);
void pushCone(V3 o, V3 dir, float range, float cosAngle, float strength);
void applyImpulseAt(Body& b, V3 J, V3 wp);
void wakeBody(Body& b);
Body* findBody(int id);
bool bodySolidAt(const V3& wp, Body** who = nullptr);
struct RayHit {
    float t;
    V3 pos;
    int bodyId;  // 0 = world
    uint8_t mat;
};
bool raycastAll(V3 o, V3 d, float maxT, RayHit& hit, int ignoreBody = 0);
