// Rigid-body voxel physics: mass/inertia from materials, sphere-sampled contacts,
// sequential-impulse solver with friction & restitution, sleeping, impact fracture,
// splitting of damaged bodies, and real voxel debris that settles into the world.
#include "enemy.h"
#include "physics.h"
#include "audio.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <windows.h>

float g_prof[8] = {0};
double profNow() {
    static LARGE_INTEGER f = {};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

// ---- tiny persistent worker pool: parallelFor(n, fn(index, threadSlot))
namespace {
struct Pool {
    std::vector<std::thread> th;
    std::mutex m;
    std::condition_variable cv, doneCv;
    std::function<void(int, int)> job;
    std::atomic<int> next{0};
    int n = 0, gen = 0, running = 0;
    bool quit = false;
    int slots() const { return (int)th.size() + 1; }
    void work(int slot) {
        for (;;) {
            int i = next.fetch_add(1);
            if (i >= n) break;
            job(i, slot);
        }
    }
    void start() {
        unsigned hc = std::thread::hardware_concurrency();
        int k = (int)std::min(7u, hc > 1 ? hc - 1 : 0u);
        for (int t = 0; t < k; t++)
            th.emplace_back([this, t] {
                int seen = 0;
                for (;;) {
                    {
                        std::unique_lock<std::mutex> lk(m);
                        cv.wait(lk, [&] { return quit || gen != seen; });
                        if (quit) return;
                        seen = gen;
                    }
                    work(t + 1);
                    std::lock_guard<std::mutex> lk(m);
                    if (--running == 0) doneCv.notify_one();
                }
            });
    }
    void run(int count, const std::function<void(int, int)>& fn) {
        if (count <= 0) return;
        if (th.empty() || count < 4) {
            for (int i = 0; i < count; i++) fn(i, 0);
            return;
        }
        {
            std::lock_guard<std::mutex> lk(m);
            job = fn;
            n = count;
            next = 0;
            running = (int)th.size();
            gen++;
        }
        cv.notify_all();
        work(0);
        std::unique_lock<std::mutex> lk(m);
        doneCv.wait(lk, [&] { return running == 0; });
    }
    ~Pool() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        for (auto& t : th) t.join();
    }
};
Pool& pool() {
    static Pool p;
    static bool init = false;
    if (!init) { init = true; p.start(); }
    return p;
}
}  // namespace

World* W = nullptr;
std::vector<std::unique_ptr<Body>> g_bodies;
std::vector<Debris> g_debris;
V3 g_wind(0, 0, 0);
std::vector<Effect> g_effects;
std::vector<unsigned> g_glGarbage;
long long g_destroyed = 0;
float g_shake = 0;
bool (*g_cellBlocked)(int, int, int) = nullptr;
void (*g_substepHook)(float) = nullptr;
std::vector<Joint> g_joints;

static const float GRAV = 98.f;  // 1 voxel = 10 cm
static const size_t MAX_DEBRIS = 6000, MAX_EFFECTS = 5000;
static const size_t MAX_BODIES = 260;
static const int MAX_PTS = 2500;
static const int MAX_CONTACTS_PER_BODY = 128;
static int s_nextId = 1;

static uint32_t s_rand = 12345;
float frnd() {
    s_rand ^= s_rand << 13;
    s_rand ^= s_rand >> 17;
    s_rand ^= s_rand << 5;
    return (s_rand & 0xFFFFFF) / 16777216.f;
}
float frnd2() { return frnd() * 2.f - 1.f; }
V3 randDir() {
    for (;;) {
        V3 v(frnd2(), frnd2(), frnd2());
        float l = length(v);
        if (l > 0.05f && l <= 1.f) return v / l;
    }
}

static inline bool worldSolid(int x, int y, int z) { return W->get(x, y, z) != 0; }

// ---------------------------------------------------------------- body setup
void Body::updateDerived() {
    R = qToM3(q);
    invIw = R * invIlocal * m3Transpose(R);
    V3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
    for (int i = 0; i < 8; i++) {
        V3 c((i & 1) ? (float)sx : 0.f, (i & 2) ? (float)sy : 0.f, (i & 4) ? (float)sz : 0.f);
        V3 w2 = toWorld(c);
        for (int a = 0; a < 3; a++) {
            mn[a] = std::min(mn[a], w2[a]);
            mx[a] = std::max(mx[a], w2[a]);
        }
    }
    aabbMin = mn;
    aabbMax = mx;
}

static void computeBody(Body& b) {
    double M = 0, cx = 0, cy = 0, cz = 0;
    int count = 0;
    b.lampCount = 0;
    b.hasGlass = false;
    V3 lampSum;
    for (int y = 0; y < b.sy; y++)
        for (int z = 0; z < b.sz; z++)
            for (int x = 0; x < b.sx; x++) {
                uint8_t m = b.mat[b.li(x, y, z)];
                if (!m) continue;
                double d = g_mats[m].density;
                if (m == M_GLASS) b.hasGlass = true;
                if (m == M_LAMP) {
                    b.lampCount++;
                    lampSum += V3(x + .5f, y + .5f, z + .5f);
                }
                M += d;
                cx += d * (x + .5);
                cy += d * (y + .5);
                cz += d * (z + .5);
                count++;
            }
    b.count = count;
    if (!count) {
        b.dead = true;
        return;
    }
    if (b.lampCount) b.lampLocal = lampSum / (float)b.lampCount;
    b.mass = (float)M;
    b.invMass = (float)(1.0 / M);
    b.com = V3((float)(cx / M), (float)(cy / M), (float)(cz / M));
    double I[6] = {0, 0, 0, 0, 0, 0};  // xx yy zz xy xz yz
    std::vector<CPt> lvl[4];
    for (int y = 0; y < b.sy; y++)
        for (int z = 0; z < b.sz; z++)
            for (int x = 0; x < b.sx; x++) {
                uint8_t m = b.mat[b.li(x, y, z)];
                if (!m) continue;
                double d = g_mats[m].density;
                double rx = x + .5 - b.com.x, ry = y + .5 - b.com.y, rz = z + .5 - b.com.z;
                I[0] += d * (ry * ry + rz * rz) + d / 6;
                I[1] += d * (rx * rx + rz * rz) + d / 6;
                I[2] += d * (rx * rx + ry * ry) + d / 6;
                I[3] -= d * rx * ry;
                I[4] -= d * rx * rz;
                I[5] -= d * ry * rz;
                int exposure = !b.get(x + 1, y, z) + !b.get(x - 1, y, z) + !b.get(x, y + 1, z) + !b.get(x, y - 1, z) + !b.get(x, y, z + 1) +
                               !b.get(x, y, z - 1);
                if (exposure) lvl[std::min(exposure, 3)].push_back(CPt{V3(x + .5f, y + .5f, z + .5f), m});
            }
    M3 Il{{(float)I[0], (float)I[3], (float)I[4], (float)I[3], (float)I[1], (float)I[5], (float)I[4], (float)I[5], (float)I[2]}};
    b.invIlocal = m3Inverse(Il);
    b.pts.clear();
    // corners first, then edges, then faces (subsampled) to bound the cost for big bodies
    for (int l = 3; l >= 1; l--) {
        int budget = MAX_PTS - (int)b.pts.size();
        if (budget <= 0) break;
        auto& L = lvl[l];
        if ((int)L.size() <= budget) {
            b.pts.insert(b.pts.end(), L.begin(), L.end());
        } else {
            float stride = L.size() / (float)budget;
            for (float f = 0; f < L.size(); f += stride) b.pts.push_back(L[(size_t)f]);
        }
    }
    b.updateDerived();
}

struct Frame {
    V3 pos;
    Quat q;
    M3 R;
    V3 com, v, w;
    V3 origin;  // grid origin of the source body (see Body::gridOrigin)
};

static Body* createBody(const std::vector<VoxRec>& vox, const Frame& f, int keepId) {
    int x0 = 1 << 30, y0 = 1 << 30, z0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30), z1 = -(1 << 30);
    for (auto& r : vox) {
        x0 = std::min(x0, r.x); y0 = std::min(y0, r.y); z0 = std::min(z0, r.z);
        x1 = std::max(x1, r.x); y1 = std::max(y1, r.y); z1 = std::max(z1, r.z);
    }
    auto b = std::make_unique<Body>();
    b->id = keepId ? keepId : s_nextId++;
    b->sx = x1 - x0 + 1; b->sy = y1 - y0 + 1; b->sz = z1 - z0 + 1;
    size_t n = (size_t)b->sx * b->sy * b->sz;
    b->mat.assign(n, 0);
    b->shade.assign(n, SHADE_DEF);
    for (auto& r : vox) {
        int i = b->li(r.x - x0, r.y - y0, r.z - z0);
        b->mat[i] = r.m;
        b->shade[i] = r.s;
    }
    b->q = f.q;
    b->R = f.R;
    b->gridOrigin = f.origin + V3((float)x0, (float)y0, (float)z0);
    computeBody(*b);
    if (b->dead) return nullptr;
    V3 comSrc = V3((float)x0, (float)y0, (float)z0) + b->com;
    b->pos = f.pos + f.R * (comSrc - f.com);
    b->v = f.v + cross(f.w, b->pos - f.pos);
    b->w = f.w;
    b->updateDerived();
    Body* raw = b.get();
    g_bodies.push_back(std::move(b));
    return raw;
}

static void killBody(Body& b) {
    if (b.dead && !b.vao) return;
    b.dead = true;
    if (b.vao) {
        g_glGarbage.push_back(b.vao);
        g_glGarbage.push_back(b.vbo);
        b.vao = b.vbo = 0;
    }
}

Body* findBody(int id) {
    for (auto& b : g_bodies)
        if (b->id == id && !b->dead) return b.get();
    return nullptr;
}

void wakeBody(Body& start) {
    std::vector<Body*> stack{&start};
    int guard = 0;
    while (!stack.empty() && guard++ < 400) {
        Body* b = stack.back();
        stack.pop_back();
        bool wasAsleep = b->asleep;
        b->asleep = false;
        b->sleepTimer = 0;
        b->sleepAge = 0;
        if (!wasAsleep && b != &start) continue;
        // wake whatever rests on top of this body
        for (auto& o : g_bodies) {
            if (o.get() == b || o->dead || !o->asleep) continue;
            if (o->aabbMin.x > b->aabbMax.x + 1 || o->aabbMax.x < b->aabbMin.x - 1) continue;
            if (o->aabbMin.z > b->aabbMax.z + 1 || o->aabbMax.z < b->aabbMin.z - 1) continue;
            if (o->aabbMin.y > b->aabbMax.y + 1 || o->aabbMax.y < b->aabbMin.y) continue;
            // only what really lies on top (its bottom above our middle), not a whole rubble pile
            if (o->aabbMin.y < (b->aabbMin.y + b->aabbMax.y) * 0.5f - 1.f) continue;
            stack.push_back(o.get());
        }
    }
}

static void wakeRegion(V3 mn, V3 mx) {
    for (auto& b : g_bodies) {
        if (b->dead || !b->asleep) continue;
        if (b->aabbMin.x > mx.x || b->aabbMax.x < mn.x || b->aabbMin.y > mx.y || b->aabbMax.y < mn.y || b->aabbMin.z > mx.z ||
            b->aabbMax.z < mn.z)
            continue;
        wakeBody(*b);
    }
}

void applyImpulseAt(Body& b, V3 J, V3 wp) {
    b.v += J * b.invMass;
    b.w += b.invIw * cross(wp - b.pos, J);
}

// ---------------------------------------------------------------- effects & debris
void spawnEffect(V3 p, V3 v, float life, float size, uint8_t r, uint8_t g, uint8_t b, uint8_t type) {
    if (g_effects.size() >= MAX_EFFECTS) return;
    Effect e;
    e.p = p; e.v = v; e.life = e.maxLife = life; e.size = size;
    e.r = r; e.g = g; e.b = b; e.type = type;
    g_effects.push_back(e);
}

void spawnDebris(V3 p, V3 v, uint8_t m, uint8_t s) {
    if (g_debris.size() >= MAX_DEBRIS) return;
    Debris d;
    d.p = p;
    d.v = v;
    d.spin = randDir() * (4.f + frnd() * 14.f);
    d.q = qNormalize(Quat{frnd2(), frnd2(), frnd2(), frnd2()});
    d.m = m;
    d.s = s;
    d.restT = 0;
    d.life = 0;
    g_debris.push_back(d);
}

static void dustPuff(V3 p, float size) {
    uint8_t gcol = (uint8_t)(140 + frnd() * 50);
    spawnEffect(p, V3(frnd2() * 4, 2 + frnd() * 4, frnd2() * 4), 1.2f + frnd() * 1.5f, size, gcol, (uint8_t)(gcol - 8), (uint8_t)(gcol - 20), 1);
}
void spawnDust(V3 p, float size) { dustPuff(p, size); }

static void splash(V3 p, float strength) {
    int n = 4 + (int)std::min(40.f, strength * 0.4f);
    for (int i = 0; i < n; i++)
        spawnEffect(p + V3(frnd2() * 2, 0.3f, frnd2() * 2), V3(frnd2() * 10, 10 + frnd() * strength * 0.5f, frnd2() * 10), 0.6f + frnd() * 0.6f,
                    0.35f + frnd() * 0.3f, 210, 230, 245, 4);
    for (int i = 0; i < n / 4; i++) spawnEffect(p + V3(frnd2() * 3, 0.5f, frnd2() * 3), V3(frnd2() * 2, 2, frnd2() * 2), 1.2f, 2.5f, 235, 240, 245, 1);
}

// ---------------------------------------------------------------- world -> bodies
static void detachFloating(int x0, int y0, int z0, int x1, int y1, int z1) {
    std::vector<std::vector<int>> comps;
    W->findFloating(x0, y0, z0, x1, y1, z1, comps, 3000000);
    Frame f;
    f.pos = V3(0, 0, 0);
    f.R = m3Identity();
    f.com = V3(0, 0, 0);
    for (auto& c : comps) {
        int bx0 = WX, by0 = WY, bz0 = WZ, bx1 = 0, by1 = 0, bz1 = 0;
        std::vector<VoxRec> vox;
        vox.reserve(c.size());
        for (int v : c) {
            int x = v % WX, z = (v / WX) % WZ, y = v / (WX * WZ);
            bx0 = std::min(bx0, x); by0 = std::min(by0, y); bz0 = std::min(bz0, z);
            bx1 = std::max(bx1, x); by1 = std::max(by1, y); bz1 = std::max(bz1, z);
            if (c.size() < 4) spawnDebris(V3(x + .5f, y + .5f, z + .5f), V3(frnd2(), 0, frnd2()), W->mat[v], W->shade[v]);
            else vox.push_back(VoxRec{x, y, z, W->mat[v], W->shade[v]});
            repairLog(v, W->mat[v], W->shade[v]);
            W->mat[v] = 0;
        }
        W->markDirtyBox(bx0 - 1, by0 - 1, bz0 - 1, bx1 + 1, by1 + 1, bz1 + 1);
        if (!vox.empty()) createBody(vox, f, 0);
    }
}

void detachRegion(int x0, int y0, int z0, int x1, int y1, int z1) { detachFloating(x0, y0, z0, x1, y1, z1); }

// Splits a damaged body into connected pieces (or turns tiny ones into debris).
static void rebuildBody(Body& b) {
    b.damaged = false;
    std::vector<int> label(b.mat.size(), -1);
    std::vector<std::vector<VoxRec>> comps;
    std::vector<int> stack;
    // vehicles hold together as built; everything else splits where materials do not bond,
    // and attachments (glass, lamps...) go with the piece they touch
    const bool any = b.noFracture;
    for (int pass = 0; pass < 2; pass++)
        for (int y = 0; y < b.sy; y++)
            for (int z = 0; z < b.sz; z++)
                for (int x = 0; x < b.sx; x++) {
                    int si = b.li(x, y, z);
                    if (!b.mat[si] || label[si] >= 0) continue;
                    bool att = !any && isAttach(b.mat[si]);
                    if (att != (pass == 1)) continue;
                    int id = (int)comps.size();
                    comps.emplace_back();
                    stack.clear();
                    stack.push_back(si);
                    label[si] = id;
                    int joinTo = -1;
                    std::vector<VoxRec> comp;
                    while (!stack.empty()) {
                        int v = stack.back();
                        stack.pop_back();
                        int vx = v % b.sx, vz = (v / b.sx) % b.sz, vy = v / (b.sx * b.sz);
                        comp.push_back(VoxRec{vx, vy, vz, b.mat[v], b.shade[v]});
                        for (int f = 0; f < 6; f++) {
                            int nx = vx + FACE_N[f][0], ny = vy + FACE_N[f][1], nz = vz + FACE_N[f][2];
                            uint8_t nm = b.get(nx, ny, nz);
                            if (!nm) continue;
                            int ni = b.li(nx, ny, nz);
                            if (att) {
                                if (!isAttach(nm)) {  // touches a structural piece: hang on it
                                    if (joinTo < 0 && label[ni] >= 0) joinTo = label[ni];
                                    continue;
                                }
                            } else if (!any && (isAttach(nm) || !bonds(b.mat[v], nm))) {
                                continue;
                            }
                            if (label[ni] >= 0) continue;
                            label[ni] = id;
                            stack.push_back(ni);
                        }
                    }
                    if (joinTo >= 0) {
                        for (auto& r : comp) label[b.li(r.x, r.y, r.z)] = joinTo;
                        comps[joinTo].insert(comps[joinTo].end(), comp.begin(), comp.end());
                        comps.pop_back();
                    } else {
                        comps.back() = std::move(comp);
                    }
                }
    std::sort(comps.begin(), comps.end(), [](const std::vector<VoxRec>& a, const std::vector<VoxRec>& c) { return a.size() > c.size(); });
    Frame f{b.pos, b.q, b.R, b.com, b.v, b.w, b.gridOrigin};
    int keepId = b.id;
    int gen = b.fractureGen;
    float kick = b.splitKick;
    V3 parentPos = b.pos;
    bool noFr = b.noFracture;
    killBody(b);
    for (size_t i = 0; i < comps.size(); i++) {
        auto& comp = comps[i];
        if (comp.size() < 4) {
            for (auto& r : comp) {
                V3 wp = f.pos + f.R * (V3(r.x + .5f, r.y + .5f, r.z + .5f) - f.com);
                spawnDebris(wp, f.v + cross(f.w, wp - f.pos), r.m, r.s);
            }
            continue;
        }
        if (Body* nb = createBody(comp, f, i == 0 ? keepId : 0)) {
            nb->fractureGen = gen;
            if (kick > 0 && comps.size() > 1) {
                V3 d = nb->pos - parentPos;
                d.y = std::max(d.y, 0.f) * 0.3f;
                float l = length(d);
                if (l > 0.01f) nb->v += d / l * kick;
                nb->w += V3(frnd2(), frnd2() * 0.3f, frnd2()) * (kick * 0.08f);
                nb->asleep = false;
            }
            nb->noFracture = noFr;
        }
    }
}

static void rebuildDamaged() {
    size_t n = g_bodies.size();
    for (size_t i = 0; i < n; i++)
        if (!g_bodies[i]->dead && g_bodies[i]->damaged) rebuildBody(*g_bodies[i]);
}

// Bakes a body back into the static world grid (used to keep the body count bounded).
static void mergeBody(Body& b) {
    int x0 = (int)std::floor(b.aabbMin.x), y0 = (int)std::floor(b.aabbMin.y), z0 = (int)std::floor(b.aabbMin.z);
    int x1 = (int)std::floor(b.aabbMax.x), y1 = (int)std::floor(b.aabbMax.y), z1 = (int)std::floor(b.aabbMax.z);
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (!World::inside(x, y, z) || W->mat[World::idx(x, y, z)]) continue;
                V3 g = b.toGrid(V3(x + .5f, y + .5f, z + .5f));
                int gx = (int)std::floor(g.x), gy = (int)std::floor(g.y), gz = (int)std::floor(g.z);
                uint8_t m = b.get(gx, gy, gz);
                if (!m) continue;
                if (g_cellBlocked && g_cellBlocked(x, y, z)) continue;
                W->setRaw(x, y, z, m, b.shade[b.li(gx, gy, gz)]);
            }
    W->markDirtyBox(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
    killBody(b);
}

// ---------------------------------------------------------------- destruction
// A hit glass pane does not get a neat hole: the whole connected pane bursts into shards.
static void shatterGlass(int sx, int sy, int sz) {
    static std::vector<int> st, list;
    st.clear();
    list.clear();
    if (!World::inside(sx, sy, sz)) return;
    int s0 = World::idx(sx, sy, sz);
    if (W->mat[s0] != M_GLASS) return;
    st.push_back(s0);
    repairLog(s0, M_GLASS, W->shade[s0]);
    W->mat[s0] = 0;
    list.push_back(s0);
    while (!st.empty() && list.size() < 900) {
        int v = st.back();
        st.pop_back();
        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
        for (int f = 0; f < 6; f++) {
            int nx = vx + FACE_N[f][0], ny = vy + FACE_N[f][1], nz = vz + FACE_N[f][2];
            if (!World::inside(nx, ny, nz) || std::abs(nx - sx) > 24 || std::abs(ny - sy) > 24 || std::abs(nz - sz) > 24) continue;
            int ni = World::idx(nx, ny, nz);
            if (W->mat[ni] != M_GLASS) continue;
            repairLog(ni, M_GLASS, W->shade[ni]);
            W->mat[ni] = 0;
            list.push_back(ni);
            st.push_back(ni);
        }
    }
    int x0 = sx, x1 = sx, y0 = sy, y1 = sy, z0 = sz, z1 = sz;
    float prob = std::min(1.f, 160.f / list.size());
    for (int v : list) {
        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
        x0 = std::min(x0, vx); x1 = std::max(x1, vx); y0 = std::min(y0, vy); y1 = std::max(y1, vy); z0 = std::min(z0, vz); z1 = std::max(z1, vz);
        if (frnd() < prob) spawnDebris(V3(vx + .5f, vy + .5f, vz + .5f), randDir() * 7.f + V3(0, 2, 0), M_GLASS, W->shade[v]);
    }
    g_destroyed += (long long)list.size();
    W->markDirtyBox(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
    playAt(SND_GLASS, V3(sx + .5f, sy + .5f, sz + .5f), std::min(1.4f, 0.4f + list.size() / 120.f), 0.85f + frnd() * 0.3f);
}

int destroySphere(V3 c, float r, int power, int debrisBudget, float debrisSpeed) {
    struct Rem {
        V3 p, v;
        uint8_t m, s;
    };
    static std::vector<Rem> rem;
    rem.clear();
    int x0 = (int)std::floor(c.x - r - 1), x1 = (int)std::ceil(c.x + r + 1);
    int y0 = (int)std::floor(c.y - r - 1), y1 = (int)std::ceil(c.y + r + 1);
    int z0 = (int)std::floor(c.z - r - 1), z1 = (int)std::ceil(c.z + r + 1);
    int removedWorld = 0;
    int glassAt[3] = {-1, 0, 0};
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (!World::inside(x, y, z)) continue;
                int i = World::idx(x, y, z);
                uint8_t m = W->mat[i];
                if (!m) continue;
                int hard = g_mats[m].hardness;
                if (hard > power) continue;
                V3 d(x + .5f - c.x, y + .5f - c.y, z + .5f - c.z);
                float jitter = ((hash3(x, y, z) % 1000) / 1000.f - 0.5f) * std::min(2.f, r * 0.35f);
                float rr = r + jitter - (hard == power ? r * 0.25f : 0.f);
                if (dot(d, d) > rr * rr) continue;
                rem.push_back(Rem{V3(x + .5f, y + .5f, z + .5f), V3(0, 0, 0), m, W->shade[i]});
                repairLog(i, m, W->shade[i]);
                W->mat[i] = 0;
                removedWorld++;
                if (m == M_GLASS && glassAt[0] < 0) { glassAt[0] = x; glassAt[1] = y; glassAt[2] = z; }
            }
    // bodies
    size_t nb = g_bodies.size();
    for (size_t bi = 0; bi < nb; bi++) {
        Body& b = *g_bodies[bi];
        if (b.dead) continue;
        if (c.x + r < b.aabbMin.x || c.x - r > b.aabbMax.x || c.y + r < b.aabbMin.y || c.y - r > b.aabbMax.y || c.z + r < b.aabbMin.z ||
            c.z - r > b.aabbMax.z)
            continue;
        V3 cg = b.toGrid(c);
        int gx0 = std::max(0, (int)std::floor(cg.x - r)), gx1 = std::min(b.sx - 1, (int)std::floor(cg.x + r));
        int gy0 = std::max(0, (int)std::floor(cg.y - r)), gy1 = std::min(b.sy - 1, (int)std::floor(cg.y + r));
        int gz0 = std::max(0, (int)std::floor(cg.z - r)), gz1 = std::min(b.sz - 1, (int)std::floor(cg.z + r));
        bool hitAny = false;
        for (int y = gy0; y <= gy1; y++)
            for (int z = gz0; z <= gz1; z++)
                for (int x = gx0; x <= gx1; x++) {
                    int i = b.li(x, y, z);
                    uint8_t m = b.mat[i];
                    if (!m || g_mats[m].hardness > power) continue;
                    V3 d(x + .5f - cg.x, y + .5f - cg.y, z + .5f - cg.z);
                    if (dot(d, d) > r * r) continue;
                    V3 wp = b.toWorld(V3(x + .5f, y + .5f, z + .5f));
                    rem.push_back(Rem{wp, b.velAt(wp), m, b.shade[i]});
                    b.mat[i] = 0;
                    hitAny = true;
                }
        if (hitAny) {
            b.damaged = true;
            wakeBody(b);
        }
    }
    if (rem.empty()) return 0;
    float prob = std::min(1.f, debrisBudget / (float)rem.size());
    for (auto& q : rem) {
        if (frnd() < prob) {
            V3 out = normalize(q.p - c);
            spawnDebris(q.p, q.v + out * (debrisSpeed * (0.5f + frnd())) + randDir() * (debrisSpeed * 0.3f) + V3(0, debrisSpeed * 0.3f, 0), q.m, q.s);
        } else if (frnd() < 0.04f) {
            dustPuff(q.p, 1.2f + frnd() * 1.5f);
        }
    }
    if (glassAt[0] >= 0)  // burst the rest of the pane from a neighbour of the hit
        for (int f = 0; f < 6; f++) shatterGlass(glassAt[0] + FACE_N[f][0], glassAt[1] + FACE_N[f][1], glassAt[2] + FACE_N[f][2]);
    if (removedWorld) {
        W->markDirtyBox(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
        detachFloating(x0, y0, z0, x1, y1, z1);
        structQueue(x0, y0, z0, x1, y1, z1);
        wakeRegion(V3((float)x0 - 3, (float)y0 - 3, (float)z0 - 3), V3((float)x1 + 3, (float)y1 + 3, (float)z1 + 3));
    }
    rebuildDamaged();
    g_destroyed += (long long)rem.size();
    return (int)rem.size();
}

// Impact fracture of world voxels (fragile ones) under a heavy falling body.
static void crushWorld(V3 p, float r, float speed) {
    int x0 = (int)std::floor(p.x - r), x1 = (int)std::floor(p.x + r);
    int y0 = (int)std::floor(p.y - r), y1 = (int)std::floor(p.y + r);
    int z0 = (int)std::floor(p.z - r), z1 = (int)std::floor(p.z + r);
    int n = 0;
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (!World::inside(x, y, z)) continue;
                int i = World::idx(x, y, z);
                uint8_t m = W->mat[i];
                if (!m || g_mats[m].breakSpeed >= speed) continue;
                V3 d(x + .5f - p.x, y + .5f - p.y, z + .5f - p.z);
                if (dot(d, d) > r * r) continue;
                if (m == M_GLASS) { shatterGlass(x, y, z); n++; continue; }
                spawnDebris(V3(x + .5f, y + .5f, z + .5f), randDir() * 6.f + V3(0, 5, 0), m, W->shade[i]);
                repairLog(i, m, W->shade[i]);
                W->mat[i] = 0;
                n++;
            }
    if (n) {
        W->markDirtyBox(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
        detachFloating(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
        structQueue(x0, y0, z0, x1, y1, z1, 0.2f);
        g_destroyed += n;
    }
}

void crushAt(V3 p, float r, float speed) { crushWorld(p, r, speed); }

// Crumple zone of a vehicle: panels around the impact point come off (armour does not)
static void dentBody(Body& b, V3 p, float r) {
    V3 cg = b.toGrid(p);
    int n = 0;
    for (int y = (int)std::floor(cg.y - r); y <= (int)std::floor(cg.y + r); y++)
        for (int z = (int)std::floor(cg.z - r); z <= (int)std::floor(cg.z + r); z++)
            for (int x = (int)std::floor(cg.x - r); x <= (int)std::floor(cg.x + r); x++) {
                uint8_t m = b.get(x, y, z);
                if (!m || m == M_HEAVYMETAL || m == M_HARDMETAL) continue;
                V3 d(x + .5f - cg.x, y + .5f - cg.y, z + .5f - cg.z);
                float jit = (hash3(x, y, z) % 100) / 100.f;
                if (dot(d, d) > (r - jit) * (r - jit)) continue;
                int i = b.li(x, y, z);
                V3 wp = b.toWorld(V3(x + .5f, y + .5f, z + .5f));
                spawnDebris(wp, b.velAt(wp) * 0.5f + randDir() * 6.f + V3(0, 5, 0), m, b.shade[i]);
                b.mat[i] = 0;
                n++;
            }
    if (n) {
        b.damaged = true;
        g_destroyed += n;
    }
}

// Fracture of a body where it hit something hard.
// speed = effective impact severity compared against each material's breakSpeed
static void fractureBody(Body& b, V3 p, float speed, float r) {
    V3 cg = b.toGrid(p);
    float rm = r + 2.5f;  // glass shatters further
    int n = 0;
    for (int y = (int)std::floor(cg.y - rm); y <= (int)std::floor(cg.y + rm); y++)
        for (int z = (int)std::floor(cg.z - rm); z <= (int)std::floor(cg.z + rm); z++)
            for (int x = (int)std::floor(cg.x - rm); x <= (int)std::floor(cg.x + rm); x++) {
                uint8_t m = b.get(x, y, z);
                if (!m) continue;
                float rr = (m == M_GLASS) ? r + 2.5f : r;
                V3 d(x + .5f - cg.x, y + .5f - cg.y, z + .5f - cg.z);
                if (dot(d, d) > rr * rr || g_mats[m].breakSpeed >= speed) continue;
                int i = b.li(x, y, z);
                V3 wp = b.toWorld(V3(x + .5f, y + .5f, z + .5f));
                spawnDebris(wp, b.velAt(wp) * 0.4f + randDir() * (speed * 0.12f) + V3(0, 6, 0), m, b.shade[i]);
                b.mat[i] = 0;
                n++;
            }
    if (n) {
        b.damaged = true;
        g_destroyed += n;
        dustPuff(p, 1.5f + std::min(3.f, n * 0.1f));
    }
}

// Structural fracture of a big body on a hard impact: the body is split into Voronoi
// cells (denser near the impact point) and the voxels on the cell borders crumble into
// debris, so a falling building breaks into chunks instead of landing in one piece.
static bool structuralFracture(Body& b, V3 hitW, float speed) {
    if (b.count < 600 || b.fractureGen >= 2 || b.age < 0.12f || b.jointCount || b.noFracture) return false;
    if (g_bodies.size() > 140) return false;  // keep the simulation affordable
    int metal = 0;
    static std::vector<int> solid;
    solid.clear();
    for (int i = 0; i < (int)b.mat.size(); i++)
        if (b.mat[i]) {
            solid.push_back(i);
            if (b.mat[i] == M_METAL || b.mat[i] == M_RUBBER) metal++;
        }
    if (solid.size() < 150 || metal * 2 > (int)solid.size()) return false;
    // big structures break from smaller drops (their own momentum loads the joints)
    float vmin = std::max(9.f, 22.f * std::sqrt(500.f / std::max(500.f, (float)solid.size())));
    if (solid.size() < 500) vmin = 22.f + (500.f - solid.size()) * 0.06f;
    vmin *= 1.f + 0.6f * b.fractureGen;  // chunks of a collapse are harder to split again
    if (speed < vmin) return false;
    int nSeeds = (int)std::min({14.f, solid.size() / 450.f, std::max(2.f, solid.size() / 2500.f * speed / 18.f + 2.f)});
    V3 hg = b.toGrid(hitW);
    float nearR = std::max(6.f, 0.3f * std::cbrt((float)b.sx * b.sy * b.sz));
    struct Seed { float x, y, z; };
    std::vector<Seed> seeds;
    int tries = 0;
    while ((int)seeds.size() < nSeeds && tries++ < 4000) {
        int v = solid[rand() % solid.size()];
        float x = v % b.sx + .5f, z = (v / b.sx) % b.sz + .5f, y = v / (b.sx * b.sz) + .5f;
        bool wantNear = seeds.size() * 2 < (size_t)nSeeds;
        if (wantNear && (x - hg.x) * (x - hg.x) + (y - hg.y) * (y - hg.y) + (z - hg.z) * (z - hg.z) > nearR * nearR) continue;
        seeds.push_back({x, y, z});
    }
    if (seeds.size() < 2) return false;
    static std::vector<uint8_t> cell;
    cell.assign(b.mat.size(), 0);
    for (int v : solid) {
        int x = v % b.sx, z = (v / b.sx) % b.sz, y = v / (b.sx * b.sz);
        float jitter = 1.f + ((hash3(x * 3 + b.id, y, z) % 1000) / 1000.f - 0.5f) * 0.35f;
        float best = 1e30f;
        int bi = 0;
        for (int s = 0; s < (int)seeds.size(); s++) {
            float dx = x + .5f - seeds[s].x, dy = (y + .5f - seeds[s].y) * 1.3f, dz = z + .5f - seeds[s].z;
            float d = (dx * dx + dy * dy + dz * dz) * (s & 1 ? jitter : 2.f - jitter);
            if (d < best) { best = d; bi = s; }
        }
        cell[v] = (uint8_t)bi;
    }
    // A Voronoi cell cutting through a hollow building contains several disconnected
    // bits (a piece of slab, a stub of column...). Every connected bit of a cell becomes
    // its own body, so bits that are too small are handed to the neighbouring cell:
    // the collapse produces a few dozen solid chunks instead of hundreds of slivers.
    {
        const int minPiece = std::max(250, (int)solid.size() / 30);
        static std::vector<int> comp, compSize, stack;
        for (int pass = 0; pass < 3; pass++) {
            comp.assign(b.mat.size(), -1);
            compSize.clear();
            for (int v0 : solid) {
                if (comp[v0] >= 0) continue;
                int id = (int)compSize.size();
                compSize.push_back(0);
                stack.clear();
                stack.push_back(v0);
                comp[v0] = id;
                while (!stack.empty()) {
                    int v = stack.back();
                    stack.pop_back();
                    compSize[id]++;
                    int x = v % b.sx, z = (v / b.sx) % b.sz, y = v / (b.sx * b.sz);
                    for (int f = 0; f < 6; f++) {
                        int nx = x + FACE_N[f][0], ny = y + FACE_N[f][1], nz = z + FACE_N[f][2];
                        if (!b.get(nx, ny, nz)) continue;
                        int ni = b.li(nx, ny, nz);
                        if (comp[ni] >= 0 || cell[ni] != cell[v]) continue;
                        comp[ni] = id;
                        stack.push_back(ni);
                    }
                }
            }
            // for each small component: the cell of its biggest neighbouring component
            std::vector<int> target(compSize.size(), -1), targetSize(compSize.size(), 0);
            bool changed = false;
            for (int v : solid) {
                int c = comp[v];
                if (compSize[c] >= minPiece) continue;
                int x = v % b.sx, z = (v / b.sx) % b.sz, y = v / (b.sx * b.sz);
                for (int f = 0; f < 6; f++) {
                    int nx = x + FACE_N[f][0], ny = y + FACE_N[f][1], nz = z + FACE_N[f][2];
                    if (!b.get(nx, ny, nz)) continue;
                    int nc = comp[b.li(nx, ny, nz)];
                    if (nc != c && compSize[nc] > targetSize[c]) {
                        targetSize[c] = compSize[nc];
                        target[c] = cell[b.li(nx, ny, nz)];
                    }
                }
            }
            for (int v : solid) {
                int t = target[comp[v]];
                if (t >= 0 && t != cell[v]) {
                    cell[v] = (uint8_t)t;
                    changed = true;
                }
            }
            if (!changed) break;
        }
    }
    static std::vector<int> crack;
    crack.clear();
    for (int v : solid) {
        int x = v % b.sx, z = (v / b.sx) % b.sz, y = v / (b.sx * b.sz);
        for (int f = 0; f < 6; f++) {
            int nx = x + FACE_N[f][0], ny = y + FACE_N[f][1], nz = z + FACE_N[f][2];
            if (!b.get(nx, ny, nz)) continue;
            if (cell[b.li(nx, ny, nz)] != cell[v]) { crack.push_back(v); break; }
        }
    }
    if (crack.empty()) return false;
    float keep = std::min(1.f, 130.f / crack.size());
    for (int v : crack) {
        int x = v % b.sx, z = (v / b.sx) % b.sz, y = v / (b.sx * b.sz);
        if (frnd() < keep) {
            V3 wp = b.toWorld(V3(x + .5f, y + .5f, z + .5f));
            spawnDebris(wp, b.velAt(wp) * 0.5f + randDir() * 5.f + V3(0, 3, 0), b.mat[v], b.shade[v]);
        }
        b.mat[v] = 0;
    }
    g_destroyed += (long long)crack.size();
    b.damaged = true;
    b.fractureGen++;
    b.splitKick = std::min(7.f, 2.f + speed * 0.15f);
    int puffs = 2 + (int)std::min(8.f, crack.size() / 150.f);
    for (int i = 0; i < puffs; i++) {
        int v = crack[rand() % crack.size()];
        V3 wp = b.toWorld(V3(v % b.sx + .5f, v / (b.sx * b.sz) + .5f, (v / b.sx) % b.sz + .5f));
        dustPuff(wp, 2.5f + std::min(3.f, b.mass / 4000.f));
    }
    g_shake = std::max(g_shake, std::min(0.8f, b.mass / 20000.f));
    return true;
}

void applyExplosionImpulse(V3 c, float R, float strength) {
    float reach = R * 3.f;
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead) continue;
        V3 cl(std::fmin(std::fmax(c.x, b.aabbMin.x), b.aabbMax.x), std::fmin(std::fmax(c.y, b.aabbMin.y), b.aabbMax.y),
              std::fmin(std::fmax(c.z, b.aabbMin.z), b.aabbMax.z));
        if (length(cl - c) > reach) continue;
        // nearest surface sample
        V3 best = b.pos;
        float bd = 1e18f;
        size_t step = std::max<size_t>(1, b.pts.size() / 400);
        for (size_t i = 0; i < b.pts.size(); i += step) {
            V3 wp = b.toWorld(b.pts[i].p);
            float d2 = dot(wp - c, wp - c);
            if (d2 < bd) { bd = d2; best = wp; }
        }
        float dist = std::sqrt(bd);
        if (dist > reach) continue;
        float k = 1.f - dist / reach;
        V3 dir = normalize(best - c + V3(0, 0.3f * dist + 1.f, 0));
        V3 J = dir * (strength * k);
        float dv = length(J) * b.invMass;
        if (dv > 160.f) J *= 160.f / dv;
        wakeBody(b);
        applyImpulseAt(b, J, best);
    }
    for (auto& d : g_debris) {
        V3 dd = d.p - c;
        float l = length(dd);
        if (l < R * 2.5f) {
            d.v += normalize(dd) * (R * 6.f * (1.f - l / (R * 2.5f)));
            d.restT = 0;
        }
    }
}

void pushCone(V3 o, V3 dir, float range, float cosAngle, float strength) {
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead) continue;
        V3 d = b.pos - o;
        float l = length(d);
        if (l > range || l < 0.01f || dot(d / l, dir) < cosAngle) continue;
        V3 J = (dir + V3(0, 0.25f, 0)) * (strength * (1.f - l / range));
        float dv = length(J) * b.invMass;
        if (dv > 120.f) J *= 120.f / dv;
        wakeBody(b);
        V3 hitP = b.pos + V3(frnd2(), frnd2(), frnd2()) * 2.f;
        applyImpulseAt(b, J, hitP);
    }
    for (auto& d : g_debris) {
        V3 dd = d.p - o;
        float l = length(dd);
        if (l > range || l < 0.01f || dot(dd / l, dir) < cosAngle) continue;
        d.v += dir * (90.f * (1.f - l / range)) + V3(0, 15, 0);
        d.restT = 0;
    }
}

// ---------------------------------------------------------------- queries
// 2D column grid (32x32 voxels) of body indices, rebuilt every physStep: debris and point
// queries only look at bodies in their column instead of scanning every body.
static const int BG = 32, BGX = (WX + BG - 1) / BG, BGZ = (WZ + BG - 1) / BG;
static std::vector<std::vector<int>> s_bgrid(BGX * BGZ);
static std::vector<int> s_bgOutside;  // bodies outside the map footprint
static bool s_bgValid = false;
static void buildBodyGrid() {
    for (auto& c : s_bgrid) c.clear();
    s_bgOutside.clear();
    for (size_t i = 0; i < g_bodies.size(); i++) {
        Body& b = *g_bodies[i];
        if (b.dead) continue;
        int x0 = (int)std::floor(b.aabbMin.x) / BG, x1 = (int)std::floor(b.aabbMax.x) / BG;
        int z0 = (int)std::floor(b.aabbMin.z) / BG, z1 = (int)std::floor(b.aabbMax.z) / BG;
        if (b.aabbMin.x < 0 || b.aabbMin.z < 0 || x1 >= BGX || z1 >= BGZ) { s_bgOutside.push_back((int)i); continue; }
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) s_bgrid[z * BGX + x].push_back((int)i);
    }
    s_bgValid = true;
}
static bool bodyCheck(Body& b, const V3& wp, Body** who) {
    if (b.dead) return false;
    if (wp.x < b.aabbMin.x || wp.x > b.aabbMax.x || wp.y < b.aabbMin.y || wp.y > b.aabbMax.y || wp.z < b.aabbMin.z || wp.z > b.aabbMax.z)
        return false;
    V3 g = b.toGrid(wp);
    if (b.get((int)std::floor(g.x), (int)std::floor(g.y), (int)std::floor(g.z))) {
        if (who) *who = &b;
        return true;
    }
    return false;
}
bool bodySolidAt(const V3& wp, Body** who) {
    if (s_bgValid) {
        int cx = (int)std::floor(wp.x) / BG, cz = (int)std::floor(wp.z) / BG;
        if (wp.x >= 0 && wp.z >= 0 && cx < BGX && cz < BGZ)
            for (int i : s_bgrid[cz * BGX + cx])
                if (i < (int)g_bodies.size() && bodyCheck(*g_bodies[i], wp, who)) return true;
        for (int i : s_bgOutside)
            if (i < (int)g_bodies.size() && bodyCheck(*g_bodies[i], wp, who)) return true;
        return false;
    }
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead) continue;
        if (wp.x < b.aabbMin.x || wp.x > b.aabbMax.x || wp.y < b.aabbMin.y || wp.y > b.aabbMax.y || wp.z < b.aabbMin.z || wp.z > b.aabbMax.z)
            continue;
        V3 g = b.toGrid(wp);
        if (b.get((int)std::floor(g.x), (int)std::floor(g.y), (int)std::floor(g.z))) {
            if (who) *who = &b;
            return true;
        }
    }
    return false;
}

static bool rayBox(const V3& o, const V3& d, const V3& mn, const V3& mx, float& t0, float& t1) {
    t0 = 0;
    t1 = 1e30f;
    for (int a = 0; a < 3; a++) {
        if (std::fabs(d[a]) < 1e-9f) {
            if (o[a] < mn[a] || o[a] > mx[a]) return false;
            continue;
        }
        float inv = 1.f / d[a];
        float ta = (mn[a] - o[a]) * inv, tb = (mx[a] - o[a]) * inv;
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    return true;
}

static bool rayBody(const Body& b, V3 ow, V3 dw, float maxT, float& tHit, uint8_t& mat) {
    float t0, t1;
    if (!rayBox(ow, dw, b.aabbMin, b.aabbMax, t0, t1) || t0 > maxT) return false;
    V3 o = b.toGrid(ow), d = mulT(b.R, dw);
    if (!rayBox(o, d, V3(0, 0, 0), V3((float)b.sx, (float)b.sy, (float)b.sz), t0, t1)) return false;
    t1 = std::min(t1, maxT);
    V3 p0 = o + d * (t0 + 1e-4f);
    int p[3] = {std::min(b.sx - 1, std::max(0, (int)std::floor(p0.x))), std::min(b.sy - 1, std::max(0, (int)std::floor(p0.y))),
                std::min(b.sz - 1, std::max(0, (int)std::floor(p0.z)))};
    int step[3];
    float tMax[3], tDelta[3];
    for (int a = 0; a < 3; a++) {
        if (d[a] > 0) { step[a] = 1; tDelta[a] = 1.f / d[a]; tMax[a] = (p[a] + 1 - o[a]) / d[a]; }
        else if (d[a] < 0) { step[a] = -1; tDelta[a] = -1.f / d[a]; tMax[a] = (p[a] - o[a]) / d[a]; }
        else { step[a] = 0; tDelta[a] = 1e30f; tMax[a] = 1e30f; }
    }
    float t = t0;
    int dims[3] = {b.sx, b.sy, b.sz};
    for (int it = 0; it < 3000; it++) {
        uint8_t m = b.get(p[0], p[1], p[2]);
        if (m) {
            tHit = t;
            mat = m;
            return true;
        }
        int a = 0;
        if (tMax[1] < tMax[a]) a = 1;
        if (tMax[2] < tMax[a]) a = 2;
        t = tMax[a];
        if (t > t1) return false;
        p[a] += step[a];
        tMax[a] += tDelta[a];
        if (p[a] < 0 || p[a] >= dims[a]) return false;
    }
    return false;
}

bool raycastAll(V3 o, V3 d, float maxT, RayHit& hit, int ignoreBody) {
    int h[3], n[3];
    float t;
    bool any = false;
    hit.t = maxT;
    if (W->raycast(o, d, maxT, h, n, t)) {
        any = true;
        hit.t = t;
        hit.bodyId = 0;
        hit.mat = W->get(h[0], h[1], h[2]);
    }
    for (auto& bp : g_bodies) {
        if (bp->dead || bp->id == ignoreBody) continue;
        float tb;
        uint8_t m;
        if (rayBody(*bp, o, d, hit.t, tb, m) && tb < hit.t) {
            any = true;
            hit.t = tb;
            hit.bodyId = bp->id;
            hit.mat = m;
        }
    }
    hit.pos = o + d * hit.t;
    return any;
}

// ---------------------------------------------------------------- contacts & solver
struct Contact {
    Body* a;
    Body* b;
    bool aDyn, bDyn;
    V3 n, ra, rb, t1, t2;
    float depth, massN, massT1, massT2, jn, jt1, jt2, bias, mu;
};
static std::vector<Contact> s_contacts;
struct BreakEvt {
    int bodyId;   // the moving body that hit something
    int otherId;  // what it hit: 0 = static world
    V3 p;
    float speed;
    uint8_t mat;
};
static std::vector<BreakEvt> s_breaks;
static std::vector<Body*> s_toWake;
static unsigned s_frameCounter = 0;
static int s_substepCount = 2;  // substep counter, rotates contact point subsets
struct ThreadBuf {  // per-worker output of parallel contact generation
    std::vector<Contact> contacts;
    std::vector<BreakEvt> breaks;
    std::vector<Body*> touched, wake;
};
static std::vector<ThreadBuf> s_tb;
static std::vector<std::pair<int, int>> s_pairs;  // broadphase candidate pairs (indices into g_bodies)

static void addBreakTo(std::vector<BreakEvt>& list, int id, int otherId, V3 p, float speed, uint8_t m) {
    for (auto& e : list)
        if (e.bodyId == id) {
            if (speed > e.speed) { e.p = p; e.speed = speed; e.mat = m; e.otherId = otherId; }
            return;
        }
    list.push_back(BreakEvt{id, otherId, p, speed, m});
}

static void finishContact(Contact& c, float h, float vn, float rest) {
    c.jn = c.jt1 = c.jt2 = 0;
    c.bias = std::min(0.2f / h * std::max(c.depth - 0.04f, 0.f), 25.f);
    if (vn < -12.f) c.bias = std::max(c.bias, -rest * vn);
    V3 n = c.n;
    c.t1 = std::fabs(n.x) > 0.57f ? V3(n.y, -n.x, 0) : V3(0, n.z, -n.y);
    c.t1 = normalize(c.t1);
    c.t2 = cross(n, c.t1);
    auto km = [&](const V3& dir) {
        float k = 0;
        if (c.aDyn) { V3 rn = cross(c.ra, dir); k += c.a->invMass + dot(rn, c.a->invIw * rn); }
        if (c.bDyn) { V3 rn = cross(c.rb, dir); k += c.b->invMass + dot(rn, c.b->invIw * rn); }
        return k > 0 ? 1.f / k : 0.f;
    };
    c.massN = km(n);
    c.massT1 = km(c.t1);
    c.massT2 = km(c.t2);
}

static void limitContacts(std::vector<Contact>& out, size_t start) {
    size_t n = out.size() - start;
    if (n <= (size_t)MAX_CONTACTS_PER_BODY) return;
    float stride = n / (float)MAX_CONTACTS_PER_BODY;
    size_t w = start;
    for (float f = 0; f < n && w < start + MAX_CONTACTS_PER_BODY; f += stride) out[w++] = out[start + (size_t)f];
    out.resize(w);
}

static void genWorldContacts(Body& a, float h, ThreadBuf& tb) {
    std::vector<Contact>& s_contacts = tb.contacts;
    if ((a.aabbMax.x - a.aabbMin.x) * (a.aabbMax.y - a.aabbMin.y) * (a.aabbMax.z - a.aabbMin.z) < 64.f * 64.f * 64.f &&
        W->coarseEmpty(a.aabbMin - V3(0.6f, 0.6f, 0.6f), a.aabbMax + V3(0.6f, 0.6f, 0.6f)))
        return;
    size_t start = s_contacts.size();
    float strongest = 0;
    V3 strongP;
    uint8_t strongM = 0;
    const float r = 0.5f;
    size_t stride = a.pts.size() > 3000 ? 3 : a.pts.size() > 1500 ? 2 : 1;
    for (size_t pi = (size_t)(s_frameCounter % stride); pi < a.pts.size(); pi += stride) {
        const CPt& cp = a.pts[pi];
        V3 wp = a.toWorld(cp.p);
        if (W->coarseEmpty(wp - V3(r, r, r), wp + V3(r, r, r))) continue;
        V3 n;
        float depth;
        if (!sphereVsGrid(wp, r, worldSolid, n, depth)) continue;
        Contact c;
        c.a = &a; c.b = nullptr; c.aDyn = true; c.bDyn = false;
        c.n = n;
        V3 pt = wp - n * (r - depth * 0.5f);
        c.ra = pt - a.pos;
        c.rb = V3();
        c.depth = depth;
        c.mu = std::sqrt(g_mats[cp.m].friction * 0.8f);
        float vn = dot(a.velAt(pt), n);
        finishContact(c, h, vn, g_mats[cp.m].restitution);
        if (-vn > strongest) { strongest = -vn; strongP = pt; strongM = cp.m; }
        s_contacts.push_back(c);
    }
    limitContacts(s_contacts, start);
    if (s_contacts.size() > start) a.touching = true;  // only this worker handles body a here
    if (strongest > (a.count >= 150 ? 9.f : 25.f) && a.breakCooldown <= 0) addBreakTo(tb.breaks, a.id, 0, strongP, strongest, strongM);
}

// points of A tested against the voxel grid of B
static void genPairContacts(Body& A, Body& B, float h, ThreadBuf& tb) {
    std::vector<Contact>& s_contacts = tb.contacts;
    std::vector<Body*>& s_toWake = tb.wake;
    size_t start = s_contacts.size();
    const float r = 0.5f;
    V3 mn = B.aabbMin - V3(r, r, r), mx = B.aabbMax + V3(r, r, r);
    auto solidB = [&B](int x, int y, int z) { return B.get(x, y, z) != 0; };
    float strongest = 0;
    V3 strongP;
    uint8_t strongM = 0;
    // huge chunks: test a subset of their surface points (contacts are capped per body anyway)
    size_t stride = A.pts.size() > 3000 ? 3 : A.pts.size() > 1500 ? 2 : 1;
    size_t phase = (size_t)(s_frameCounter % stride);
    for (size_t pi = phase; pi < A.pts.size(); pi += stride) {
        const CPt& cp = A.pts[pi];
        V3 wp = A.toWorld(cp.p);
        if (wp.x < mn.x || wp.x > mx.x || wp.y < mn.y || wp.y > mx.y || wp.z < mn.z || wp.z > mx.z) continue;
        V3 g = B.toGrid(wp);
        V3 ng;
        float depth;
        if (!sphereVsGrid(g, r, solidB, ng, depth)) continue;
        Contact c;
        c.a = &A; c.b = &B; c.aDyn = !A.asleep; c.bDyn = !B.asleep;
        c.n = B.R * ng;
        V3 pt = wp - c.n * (r - depth * 0.5f);
        c.ra = pt - A.pos;
        c.rb = pt - B.pos;
        c.depth = depth;
        c.mu = std::sqrt(g_mats[cp.m].friction * 0.7f);
        float vn = dot(A.velAt(pt) - B.velAt(pt), c.n);
        if (vn < -10.f) {
            if (A.asleep) s_toWake.push_back(&A);
            if (B.asleep) s_toWake.push_back(&B);
        }
        finishContact(c, h, vn, g_mats[cp.m].restitution);
        if (-vn > strongest) { strongest = -vn; strongP = pt; strongM = cp.m; }
        s_contacts.push_back(c);
    }
    limitContacts(s_contacts, start);
    if (s_contacts.size() > start) { tb.touched.push_back(&A); tb.touched.push_back(&B); }
    if (strongest > (A.count >= 150 ? 9.f : 25.f) && !A.asleep && A.breakCooldown <= 0) addBreakTo(tb.breaks, A.id, B.id, strongP, strongest, strongM);
}

// ---------------------------------------------------------------- joints
struct JRow {
    Body* a;
    Body* b;
    bool aDyn, bDyn;
    V3 ra, rb, n;
    float mass, bias, acc;
    bool unilateral;  // rope: can only pull
    Joint* j;
};
static std::vector<JRow> s_jrows;

static bool anchorAlive(Body* b, V3 g) {
    return b->get((int)std::floor(g.x), (int)std::floor(g.y), (int)std::floor(g.z)) != 0;
}

int addJoint(int type, int bodyA, V3 worldA, int bodyB, V3 worldB, float breakForce, float ropeLen) {
    if (!bodyA) {
        std::swap(bodyA, bodyB);
        std::swap(worldA, worldB);
    }
    Body* A = findBody(bodyA);
    if (!A || bodyA == bodyB) return -1;
    Joint j;
    j.type = type;
    j.a = bodyA;
    j.b = bodyB;
    j.la = A->toGrid(worldA);
    j.breakForce = breakForce;
    j.len = ropeLen > 0 ? ropeLen : length(worldB - worldA);
    if (bodyB) {
        Body* B = findBody(bodyB);
        if (!B) return -1;
        j.lb = B->toGrid(worldB);
    } else {
        j.lb = worldB;
        int x = (int)std::floor(worldB.x), y = (int)std::floor(worldB.y), z = (int)std::floor(worldB.z);
        // the nearest solid world voxel holds the anchor
        float best = 1e9f;
        for (int dy = -2; dy <= 2; dy++)
            for (int dz = -2; dz <= 2; dz++)
                for (int dx = -2; dx <= 2; dx++) {
                    if (!W->get(x + dx, y + dy, z + dz)) continue;
                    float d2 = (float)(dx * dx + dy * dy + dz * dz);
                    if (d2 < best) { best = d2; j.wx = x + dx; j.wy = y + dy; j.wz = z + dz; }
                }
    }
    g_joints.push_back(j);
    wakeBody(*A);
    return (int)g_joints.size() - 1;
}

static void prepJoints(float h) {
    s_jrows.clear();
    for (auto& j : g_joints) {
        if (j.dead) continue;
        Body* A = findBody(j.a);
        Body* B = j.b ? findBody(j.b) : nullptr;
        if (!A || !anchorAlive(A, j.la) || (j.b && (!B || !anchorAlive(B, j.lb))) || (!j.b && j.wx >= 0 && !W->get(j.wx, j.wy, j.wz))) {
            j.dead = true;
            continue;
        }
        A->touching = true;
        if (B) B->touching = true;
        if (A->asleep && (!B || B->asleep)) continue;
        if (A->asleep) s_toWake.push_back(A);
        if (B && B->asleep) s_toWake.push_back(B);
        V3 pa = A->toWorld(j.la), pb = B ? B->toWorld(j.lb) : j.lb;
        V3 d = pb - pa;
        JRow r;
        r.a = A; r.b = B; r.aDyn = !A->asleep; r.bDyn = B && !B->asleep;
        r.ra = pa - A->pos;
        r.rb = B ? pb - B->pos : V3();
        r.acc = 0;
        r.j = &j;
        auto finish = [&](V3 n, float err) {
            r.n = n;
            float k = 0;
            if (r.aDyn) { V3 rn = cross(r.ra, n); k += A->invMass + dot(rn, A->invIw * rn); }
            if (r.bDyn) { V3 rn = cross(r.rb, n); k += B->invMass + dot(rn, B->invIw * rn); }
            if (k <= 0) return;
            r.mass = 1.f / k;
            r.bias = std::max(-60.f, std::min(60.f, 0.3f / h * err));
            s_jrows.push_back(r);
        };
        if (j.type == J_BALL) {
            r.unilateral = false;
            finish(V3(1, 0, 0), d.x);
            finish(V3(0, 1, 0), d.y);
            finish(V3(0, 0, 1), d.z);
        } else {
            float L = length(d);
            if (L < j.len - 0.05f || L < 1e-4f) continue;  // slack rope
            r.unilateral = true;
            finish(d / L, L - j.len);
        }
    }
}

static void solveJoints() {
    for (auto& r : s_jrows) {
        V3 va = r.aDyn ? r.a->v + cross(r.a->w, r.ra) : V3();
        V3 vb = r.bDyn ? r.b->v + cross(r.b->w, r.rb) : V3();
        float cd = dot(va - vb, r.n);
        float dl = r.mass * (r.bias - cd);
        float acc = r.acc + dl;
        if (r.unilateral) acc = std::max(acc, 0.f);
        dl = acc - r.acc;
        r.acc = acc;
        V3 P = r.n * dl;
        if (r.aDyn) { r.a->v += P * r.a->invMass; r.a->w += r.a->invIw * cross(r.ra, P); }
        if (r.bDyn) { r.b->v -= P * r.b->invMass; r.b->w -= r.b->invIw * cross(r.rb, P); }
    }
}

static void checkJointBreak(float h) {
    for (auto& r : s_jrows)
        if (r.j->breakForce > 0 && std::fabs(r.acc) / h > r.j->breakForce) r.j->dead = true;
}

// ---------------------------------------------------------------- water
static void applyWater(Body& b, float h) {
    b.submerged = 0;
    if (b.aabbMin.y >= WATER_Y) {
        b.wet = false;
        return;
    }
    size_t step = std::max<size_t>(1, b.pts.size() / 96);
    int tot = 0, sub = 0;
    V3 cs;
    for (size_t i = 0; i < b.pts.size(); i += step) {
        V3 wp = b.toWorld(b.pts[i].p);
        tot++;
        float wl = W->waterAt(wp.x, wp.z);
        if (wl > 0 && wp.y < wl) {
            sub++;
            cs += wp;
        }
    }
    if (!sub) {
        b.wet = false;
        return;
    }
    float f = sub / (float)tot;
    b.submerged = f;
    cs = cs / (float)sub;
    V3 F(0, f * b.count * b.buoyancy * GRAV, 0);  // water weighs 1 kg per voxel
    b.v += F * (b.invMass * h);
    b.w += b.invIw * cross(cs - b.pos, F) * h;
    b.v *= 1.f / (1.f + f * 1.6f * h);
    b.w *= 1.f / (1.f + f * 2.0f * h);
    b.touching = true;
    if (!b.wet && b.v.y < -20.f) splash(V3(b.pos.x, (float)WATER_Y, b.pos.z), -b.v.y * std::min(3.f, std::sqrt(b.mass / 50.f)));
    b.wet = true;
}

static void solveContacts(int iters) {
    for (int it = 0; it < iters; it++) {
        solveJoints();
        for (auto& c : s_contacts) {
            V3 va = c.aDyn ? c.a->v + cross(c.a->w, c.ra) : V3();
            V3 vb = c.bDyn ? c.b->v + cross(c.b->w, c.rb) : V3();
            V3 vr = va - vb;
            // normal
            float vn = dot(vr, c.n);
            float dj = c.massN * (-vn + c.bias);
            float jn = std::max(c.jn + dj, 0.f);
            dj = jn - c.jn;
            c.jn = jn;
            V3 P = c.n * dj;
            // friction
            float maxF = c.mu * c.jn;
            float vt1 = dot(vr, c.t1), vt2 = dot(vr, c.t2);
            float j1 = std::max(-maxF, std::min(maxF, c.jt1 - vt1 * c.massT1));
            float j2 = std::max(-maxF, std::min(maxF, c.jt2 - vt2 * c.massT2));
            P += c.t1 * (j1 - c.jt1) + c.t2 * (j2 - c.jt2);
            c.jt1 = j1;
            c.jt2 = j2;
            if (c.aDyn) {
                c.a->v += P * c.a->invMass;
                c.a->w += c.a->invIw * cross(c.ra, P);
            }
            if (c.bDyn) {
                c.b->v -= P * c.b->invMass;
                c.b->w -= c.b->invIw * cross(c.rb, P);
            }
        }
    }
}

static void substep(float h) {
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead || b.asleep) continue;
        b.v.y -= GRAV * h;
        if (g_wind.x != 0 || g_wind.z != 0) {
            // drag force of the wind: q * A * Cd, q = 0.5 rho v^2 (v in m/s), A from the voxel count (m^2)
            V3 rel = g_wind - V3(b.v.x, 0, b.v.z);
            float vr = length(rel) * 0.1f;
            float area = 0.01f * std::pow((float)std::max(1, b.count), 0.6667f);
            float F = 0.5f * 1.2f * vr * vr * area * 1.1f;            // newtons
            float acc = std::min(60.f, F * b.invMass * 10.f);       // voxels/s^2
            if (vr > 0.01f) b.v += rel * (acc / (vr * 10.f)) * h;
        }
        b.v *= 1.f / (1.f + 0.05f * h);
        b.w *= 1.f / (1.f + 0.6f * h);
        float vl = length(b.v);
        if (vl > 280.f) b.v *= 280.f / vl;
        float wl = length(b.w);
        if (wl > 25.f) b.w *= 25.f / wl;
        b.breakCooldown -= h;
        b.touching = false;
        applyWater(b, h);
    }
    if (g_substepHook) g_substepHook(h);
    s_contacts.clear();
    prepJoints(h);
    // narrow phase in parallel: one task per awake body (world) and per broadphase pair
    Pool& P = pool();
    s_tb.resize(P.slots());
    for (auto& t : s_tb) { t.contacts.clear(); t.breaks.clear(); t.touched.clear(); t.wake.clear(); }
    static std::vector<Body*> awake;
    awake.clear();
    for (auto& bp : g_bodies)
        if (!bp->dead && !bp->asleep) awake.push_back(bp.get());
    P.run((int)awake.size(), [h](int i, int slot) { genWorldContacts(*awake[i], h, s_tb[slot]); });
    P.run((int)s_pairs.size(), [h](int k, int slot) {
        Body& A = *g_bodies[s_pairs[k].first];
        Body& B = *g_bodies[s_pairs[k].second];
        if (A.dead || B.dead || (A.asleep && B.asleep)) return;
        if (A.aabbMin.x > B.aabbMax.x + 1 || A.aabbMax.x < B.aabbMin.x - 1 || A.aabbMin.y > B.aabbMax.y + 1 ||
            A.aabbMax.y < B.aabbMin.y - 1 || A.aabbMin.z > B.aabbMax.z + 1 || A.aabbMax.z < B.aabbMin.z - 1)
            return;
        genPairContacts(A, B, h, s_tb[slot]);
        genPairContacts(B, A, h, s_tb[slot]);
    });
    for (auto& t : s_tb) {
        s_contacts.insert(s_contacts.end(), t.contacts.begin(), t.contacts.end());
        for (auto& e : t.breaks) addBreakTo(s_breaks, e.bodyId, e.otherId, e.p, e.speed, e.mat);
        for (Body* b : t.touched) b->touching = true;
        s_toWake.insert(s_toWake.end(), t.wake.begin(), t.wake.end());
    }
    // more substeps -> fewer iterations each (small steps converge better than many iterations)
    solveContacts(std::max(3, 16 / std::max(1, s_substepCount)));
    checkJointBreak(h);
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead || b.asleep) continue;
        if (b.touching) {
            // rolling resistance: objects on the ground stop rolling instead of rolling forever
            b.w *= 1.f / (1.f + 2.5f * h);
            if (dot(b.v, b.v) < 4.f) b.v *= 1.f / (1.f + 1.5f * h);
        }
        b.pos += b.v * h;
        b.q = qIntegrate(b.q, b.w, h);
        b.updateDerived();
        // only bodies that rest on something may fall asleep (never at the apex of a throw)
        if (b.touching && dot(b.v, b.v) < 12.f && dot(b.w, b.w) < 0.15f) b.sleepTimer += h;
        else b.sleepTimer = 0;
        if (b.sleepTimer > 0.45f) {
            b.asleep = true;
            b.v = b.w = V3();
        }
        if (b.pos.y < -50.f) killBody(b);
    }
    for (Body* b : s_toWake) wakeBody(*b);
    s_toWake.clear();
}

// ---------------------------------------------------------------- debris & effects
static void settleDebris(Debris& d) {
    int x = (int)std::floor(d.p.x), y = (int)std::floor(d.p.y), z = (int)std::floor(d.p.z);
    for (int k = 0; k < 2; k++, y++) {
        if (!World::inside(x, y, z) || W->mat[World::idx(x, y, z)]) continue;
        if (!W->get(x, y - 1, z)) return;  // resting on a body or in a gap: vanish
        if (g_cellBlocked && g_cellBlocked(x, y, z)) return;
        if (bodySolidAt(V3(x + .5f, y + .5f, z + .5f))) return;
        W->setRaw(x, y, z, d.m, d.s);
        W->markDirtyBox(x - 1, y - 1, z - 1, x + 1, y + 1, z + 1);
        return;
    }
}

static void updateDebris(float dt) {
    const float r = 0.45f;
    for (auto& d : g_debris) {
        d.life += dt;
        float sp = length(d.v);
        int steps = std::max(1, (int)std::ceil(sp * dt / 0.4f));
        float h = dt / steps;
        bool grounded = false;
        const MaterialInfo& mi = g_mats[d.m];
        float wl = W->waterAt(d.p.x, d.p.z);
        bool inWater = wl > 0 && d.p.y < wl;
        for (int s = 0; s < steps; s++) {
            d.v.y -= GRAV * h;
            d.v += (g_wind - d.v) * std::min(1.f, 0.35f / std::max(0.2f, mi.density)) * h;
            if (inWater) {  // buoyancy (light materials float) and drag
                d.v.y += GRAV * h * std::min(3.f, 1.f / std::max(0.05f, mi.density)) * std::min(1.f, (wl - d.p.y) * 2.f);
                d.v *= 1.f / (1.f + 4.f * h);
                d.spin *= 1.f / (1.f + 3.f * h);
            }
            V3 prev = d.p;
            d.p += d.v * h;
            V3 n;
            float depth;
            if (!W->coarseEmpty(d.p - V3(r, r, r), d.p + V3(r, r, r)) && sphereVsGrid(d.p, r, worldSolid, n, depth)) {
                d.p += n * depth;
                float vn = dot(d.v, n);
                if (vn < 0) {
                    V3 vt = d.v - n * vn;
                    float vtl = length(vt);
                    float e = vn < -15.f ? mi.restitution : 0.f;
                    float fr = mi.friction * (1.f + e) * (-vn);
                    if (vtl > 1e-4f) vt *= std::max(0.f, 1.f - fr / vtl);
                    d.v = vt - n * (vn * e);
                    d.spin *= 0.7f;
                }
                if (n.y > 0.6f) grounded = true;
            }
            Body* hb = nullptr;
            if (!g_bodies.empty() && bodySolidAt(d.p, &hb)) {
                d.p = prev;
                V3 bv = hb->velAt(d.p);
                d.v = bv - (d.v - bv) * 0.3f;
                if (hb->asleep) grounded = true;
            }
        }
        d.q = qIntegrate(d.q, d.spin, dt);
        if (grounded && dot(d.v, d.v) < 9.f) {
            d.restT += dt;
            d.spin *= 0.5f;
        } else {
            d.restT = 0;
        }
        if (inWater && !d.restT && d.v.y < -30.f && d.p.y > wl - 1.5f && frnd() < 0.04f) playAt(SND_SPLASH, d.p, 0.35f, 0.8f + frnd() * 0.5f);
        if (inWater && !d.restT && d.v.y < -30.f && d.p.y > wl - 1.5f && frnd() < 0.3f)
            spawnEffect(V3(d.p.x, wl, d.p.z), V3(frnd2() * 4, 8 + frnd() * 6, frnd2() * 4), 0.5f, 0.3f, 210, 230, 245, 4);
        if (inWater && mi.density < 1.f) {
            d.restT = 0;
            if (d.life > 10.f) d.life = -1;  // floating chips drift away
        } else if (d.restT > 0.25f || d.life > 12.f) {
            settleDebris(d);
            d.life = -1;
        }
        if (d.p.y < -10) d.life = -1;
    }
    g_debris.erase(std::remove_if(g_debris.begin(), g_debris.end(), [](const Debris& d) { return d.life < 0; }), g_debris.end());
}

static void updateEffects(float dt) {
    for (auto& e : g_effects) {
        e.life -= dt;
        if (e.type == 1) {
            e.v *= (1.f - std::min(1.f, 1.8f * dt));
            e.v.y += 5.f * dt;
            e.size += dt * 0.9f;
        } else if (e.type == 2) {
            e.v *= (1.f - std::min(1.f, 4.f * dt));
            e.v.y += 10.f * dt;
        } else if (e.type == 4) {
            e.v.y -= GRAV * dt;
        } else if (e.type == 3) {
            e.v.y -= GRAV * 0.5f * dt;
        }
        if (e.type == 1 || e.type == 2 || e.type == 5) e.p += g_wind * (0.7f * dt);
        e.p += e.v * dt;
    }
    g_effects.erase(std::remove_if(g_effects.begin(), g_effects.end(), [](const Effect& e) { return e.life <= 0; }), g_effects.end());
}

// ---------------------------------------------------------------- main step
Body* spawnBody(const std::vector<VoxRec>& vox, V3 origin, Quat q) {
    if (vox.empty()) return nullptr;
    Frame f;
    f.q = qNormalize(q);
    f.R = qToM3(f.q);
    f.pos = origin;
    f.com = V3(0, 0, 0);
    return createBody(vox, f, 0);
}

void physStep(float dt) {
    if (!W->changedBoxes.empty()) {
        for (auto& c : W->changedBoxes) {
                if ((c[3] - c[0]) > WX / 2 && (c[5] - c[2]) > WZ / 2) continue;  // whole-map rebuilds (load / generate)
                wakeRegion(V3((float)c[0] - 1, (float)c[1] - 1, (float)c[2] - 1), V3((float)c[3] + 2, (float)c[4] + 2, (float)c[5] + 2));
            }
        W->changedBoxes.clear();
    }
    W->updateCoarse();
    for (auto& bp : g_bodies) bp->jointCount = 0;
    for (auto& j : g_joints) {
        if (j.dead) continue;
        if (Body* a = findBody(j.a)) a->jointCount++;
        if (Body* b = j.b ? findBody(j.b) : nullptr) b->jointCount++;
    }
    float maxV = 0;
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead || b.asleep) continue;
        float ext = 0.5f * length(b.aabbMax - b.aabbMin);
        maxV = std::max(maxV, length(b.v) + length(b.w) * ext);
    }
    int n = std::max(2, std::min(8, (int)std::ceil(maxV * dt / 0.4f)));
    float h = dt / n;
    s_substepCount = n;
    double t0 = profNow();
    // broadphase once per frame: sort-and-sweep along x with AABBs grown by this frame's motion
    {
        size_t nb = g_bodies.size();
        static std::vector<int> order;
        static std::vector<float> lo, hi;
        order.clear();
        lo.assign(nb, 0);
        hi.assign(nb, 0);
        for (size_t i = 0; i < nb; i++) {
            Body& b = *g_bodies[i];
            if (b.dead) continue;
            float m = b.asleep ? 1.f : 1.f + (length(b.v) + length(b.w) * 0.5f * length(b.aabbMax - b.aabbMin)) * dt;
            lo[i] = b.aabbMin.x - m;
            hi[i] = b.aabbMax.x + m;
            order.push_back((int)i);
        }
        std::sort(order.begin(), order.end(), [](int a, int b) { return lo[a] < lo[b]; });
        s_pairs.clear();
        for (size_t a = 0; a < order.size(); a++) {
            int i = order[a];
            Body& A = *g_bodies[i];
            float ma = hi[i] - A.aabbMax.x;
            for (size_t c = a + 1; c < order.size() && lo[order[c]] <= hi[i]; c++) {
                int j = order[c];
                Body& B = *g_bodies[j];
                if (A.asleep && B.asleep) continue;
                float m = ma + hi[j] - B.aabbMax.x;
                if (A.aabbMin.y > B.aabbMax.y + m || A.aabbMax.y < B.aabbMin.y - m || A.aabbMin.z > B.aabbMax.z + m ||
                    A.aabbMax.z < B.aabbMin.z - m)
                    continue;
                s_pairs.push_back({std::min(i, j), std::max(i, j)});
            }
        }
    }
    s_breaks.clear();
    for (int i = 0; i < n; i++) {
        s_frameCounter++;
        substep(h);
    }
    double t1 = profNow();
    g_prof[0] = std::max(g_prof[0], (float)(t1 - t0));

    // impact damage: the moving body cracks where it hit, and damages what it hit
    // proportionally to its kinetic energy (heavy + fast = big crater)
    int structuralFracturesThisStep = 0;
    for (auto& e : s_breaks) {
        Body* b = findBody(e.bodyId);
        if (!b) continue;
        b->breakCooldown = 0.2f;
        float mass = b->mass;
        // big bodies (collapsed buildings, walls) split into chunks along cracks
        if (structuralFracturesThisStep < 2 && structuralFracture(*b, e.p, e.speed)) {
            structuralFracturesThisStep++;
            b->age = -0.3f;  // the remaining chunk must not crack again on the very next bounce
        }
        if (e.speed <= 25.f) continue;  // the slow-impact threshold only applies to structural fracture
        // self damage: brittle materials (glass) shatter, strong ones survive
        if (e.speed > g_mats[e.mat].breakSpeed) fractureBody(*b, e.p, e.speed, std::min(3.f, 0.9f + (e.speed - 20.f) / 70.f));
        // damage dealt to the target: grows with the hitter's mass and speed (kinetic energy)
        float severity = e.speed * std::min(6.f, std::max(0.3f, std::sqrt(mass / 40.f)));
        float energy = 0.5f * mass * e.speed * e.speed;
        float radiusCap = 4.f + 5.f * std::min(1.f, mass / 15000.f);  // a tank or a falling wall crushes more than a car
        float radius = std::min(radiusCap, std::max(1.f, 0.8f + std::cbrt(energy) / 60.f));
        // vehicles crumple: dents (lost panels) and accumulated damage (they burn and blow up)
        if (b->noFracture && e.speed > 35.f) {
            b->impactDamage += e.speed - 35.f;
            if (e.speed > 60.f) dentBody(*b, e.p, std::min(3.5f, 0.8f + (e.speed - 60.f) / 50.f));
        }
        if (severity > 25.f) {
            if (e.otherId == 0) {
                crushWorld(e.p, radius, severity);
            } else if (Body* o = findBody(e.otherId)) {
                // the lighter the target relative to the hitter, the harder it gets smashed
                float sev2 = severity * std::min(2.f, std::max(0.5f, std::sqrt(mass / std::max(1.f, o->mass))));
                fractureBody(*o, e.p, sev2, radius);
                wakeBody(*o);
            }
        }
        if (e.speed > 18.f) {
            float vol = std::min(1.3f, 0.12f + std::sqrt(mass / 900.f) * e.speed / 70.f);
            playImpact(e.mat, e.p, vol,
                   std::max(0.55f, std::min(1.3f, 1.25f - mass / 8000.f)) * (0.9f + frnd() * 0.2f));
        }
        if (e.speed > 35.f) {
            int puffs = 1 + (int)std::min(6.f, mass / 600.f);
            for (int i = 0; i < puffs; i++) dustPuff(e.p + randDir() * radius, 1.5f + std::min(4.f, mass / 700.f));
            g_shake = std::max(g_shake, std::min(0.6f, mass / 6000.f * e.speed / 60.f));
        }
    }
    rebuildDamaged();

    double t2 = profNow();
    g_prof[1] = std::max(g_prof[1], (float)(t2 - t1));
    // keep the number of bodies bounded: bake small resting rubble into the world,
    // but only when it rests on the static world (never leave floating static voxels)
    auto restsOnWorld = [](const Body& b) {
        for (auto& cp : b.pts) {
            V3 wp = b.toWorld(cp.p);
            if (W->get((int)std::floor(wp.x), (int)std::floor(wp.y - 1.f), (int)std::floor(wp.z))) return true;
        }
        return false;
    };
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        b.age += dt;
        if (b.dead || !b.asleep) continue;
        b.sleepAge += dt;
        if (b.count <= 30 && b.sleepAge > 6.f && !b.jointCount && !b.lampCount && restsOnWorld(b)) mergeBody(b);
    }
    if (g_bodies.size() > MAX_BODIES) {
        std::vector<Body*> sleepers;
        for (auto& bp : g_bodies)
            if (!bp->dead && bp->asleep) sleepers.push_back(bp.get());
        std::sort(sleepers.begin(), sleepers.end(), [](Body* a, Body* b) { return a->count < b->count; });
        size_t over = g_bodies.size() - MAX_BODIES;
        for (size_t i = 0; i < sleepers.size() && over > 0; i++)
            if (!sleepers[i]->jointCount && restsOnWorld(*sleepers[i])) {
                mergeBody(*sleepers[i]);
                over--;
            }
    }
    g_bodies.erase(std::remove_if(g_bodies.begin(), g_bodies.end(), [](const std::unique_ptr<Body>& b) { return b->dead; }), g_bodies.end());
    g_joints.erase(std::remove_if(g_joints.begin(), g_joints.end(), [](const Joint& j) { return j.dead; }), g_joints.end());

    double t3 = profNow();
    g_prof[2] = std::max(g_prof[2], (float)(t3 - t2));
    buildBodyGrid();
    updateDebris(dt);
    s_bgValid = false;
    updateEffects(dt);
    g_prof[3] = std::max(g_prof[3], (float)(profNow() - t3));
}

void physReset() {
    for (auto& b : g_bodies) killBody(*b);
    g_bodies.clear();
    g_debris.clear();
    g_effects.clear();
    g_joints.clear();
    fireReset();
    liquidReset();
    structReset();
    g_destroyed = 0;
    W->updateCoarse();
}
