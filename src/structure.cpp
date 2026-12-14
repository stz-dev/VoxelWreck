// Structural integrity: every voxel carries the weight of what rests on it.
// Load paths are found with a weighted BFS from the ground (vertical support is cheap,
// horizontal / hanging transfer is expensive), then weight is pushed from the farthest
// voxels toward the ground along those paths. A voxel whose load exceeds its material
// strength gives way; the part above then detaches and falls as a rigid body.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_map>
#include "enemy.h"
#include "physics.h"
#include "audio.h"

namespace {

struct Pending {
    int x0, y0, z0, x1, y1, z1;
    float timer;
};
std::vector<Pending> s_queue;
// world index -> local index of the current graph (open addressing; a dense per-voxel
// array would cost 128 MB on the big map)
struct LocalMap {
    std::vector<int> keys, vals, used;
    uint32_t mask = 0;
    void init() {
        if (!keys.empty()) return;
        keys.assign(1 << 20, -1);
        vals.assign(1 << 20, -1);
        mask = (1u << 20) - 1;
    }
    int get(int k) const {
        uint32_t h = ((uint32_t)k * 2654435761u) & mask;
        while (keys[h] != -1) {
            if (keys[h] == k) return vals[h];
            h = (h + 1) & mask;
        }
        return -1;
    }
    void set(int k, int v) {
        uint32_t h = ((uint32_t)k * 2654435761u) & mask;
        while (keys[h] != -1 && keys[h] != k) h = (h + 1) & mask;
        if (keys[h] == -1) used.push_back((int)h);
        keys[h] = k;
        vals[h] = v;
    }
    void clear() {
        for (int h : used) keys[h] = -1;
        used.clear();
    }
};
LocalMap s_local;
std::vector<uint8_t> s_done;      // calibration only: bit per voxel, component already analysed
std::unordered_map<int, uint16_t> s_capBoost;  // capacity floor (in 4 kg units) from the initial design
std::vector<int> s_list;          // world indices of the current graph
std::vector<int> s_dist, s_order;
std::vector<float> s_load, s_ratio;
bool s_calibrating = false;

const int MAX_VOXELS = 1500000;  // big towers must be analysed too, or one pillar holds them up
const float H_FACTOR = 4.f;     // horizontal (shear / bending) transfer is weaker than compression
const float HANG_FACTOR = 2.f;  // hanging (tension)
const int NB[6][3] = {{0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}};

inline int matCost(uint8_t m) { return m == M_GLASS ? 8 : (m == M_LEAVES || m == M_FABRIC) ? 2 : 1; }
// cost for load to travel from voxel v to neighbour p (direction k: v -> p), i.e. p supports v
inline int stepCost(int k, uint8_t mv) {
    int base = (k == 0) ? 2 : (k == 5 ? 6 : 5);  // down = support, up = hanging, sideways = shear
    return base * matCost(mv);
}
inline float stepFactor(int k) { return k == 0 ? 1.f : (k == 5 ? HANG_FACTOR : H_FACTOR); }

float capacity(int wi, uint8_t m) {
    uint32_t h = hash3(wi, 77, wi >> 9);
    float c = g_mats[m].strength * (0.8f + 0.4f * ((h % 1000) / 1000.f));
    if (!s_capBoost.empty()) {
        auto it = s_capBoost.find(wi);
        if (it != s_capBoost.end()) c = std::max(c, it->second * 4.f);
    }
    return c;
}

void ensureArrays() { s_local.init(); }
inline bool doneBit(int wi) { return !s_done.empty() && (s_done[wi >> 3] >> (wi & 7) & 1); }
inline bool marked(int wi) { return s_local.get(wi) >= 0 || doneBit(wi); }

// Collects all non-terrain voxels connected to the seeds in the box. Returns false if too big.
bool gather(int x0, int y0, int z0, int x1, int y1, int z1) {
    s_list.clear();
    for (int y = std::max(1, y0); y <= std::min(WY - 1, y1); y++)
        for (int z = std::max(0, z0); z <= std::min(WZ - 1, z1); z++)
            for (int x = std::max(0, x0); x <= std::min(WX - 1, x1); x++) {
                int si = World::idx(x, y, z);
                uint8_t m = W->mat[si];
                if (!m || isTerrain(m) || isAttach(m) || marked(si)) continue;
                size_t head = s_list.size();
                s_local.set(si, (int)s_list.size());
                s_list.push_back(si);
                while (head < s_list.size()) {
                    int v = s_list[head++];
                    int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
                    for (int k = 0; k < 6; k++) {
                        int nx = vx + NB[k][0], ny = vy + NB[k][1], nz = vz + NB[k][2];
                        if (!World::inside(nx, ny, nz)) continue;
                        int ni = World::idx(nx, ny, nz);
                        uint8_t nm = W->mat[ni];
                        if (!nm || isTerrain(nm) || isAttach(nm) || marked(ni) || !bonds(W->mat[v], nm)) continue;
                        s_local.set(ni, (int)s_list.size());
                        s_list.push_back(ni);
                    }
                    if ((int)s_list.size() > MAX_VOXELS) return false;
                }
            }
    return true;
}

void clearMarks() {
    s_local.clear();
    s_list.clear();
}

// Weighted BFS (Dial's algorithm) from voxels touching the terrain, then load accumulation.
void analyze() {
    const int N = (int)s_list.size();
    const int INF = 1 << 30;
    s_dist.assign(N, INF);
    s_load.assign(N, 0.f);
    s_ratio.assign(N, 0.f);
    s_order.clear();
    const int NBK = 64;
    std::vector<std::vector<int>> bucket(NBK);
    int pending = 0;
    for (int i = 0; i < N; i++) {
        int v = s_list[i];
        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
        bool anchored = vy <= 1;
        for (int k = 0; k < 6 && !anchored; k++) {
            int nx = vx + NB[k][0], ny = vy + NB[k][1], nz = vz + NB[k][2];
            if (!World::inside(nx, ny, nz)) { anchored = ny < 0; continue; }
            if (isTerrain(W->mat[World::idx(nx, ny, nz)])) anchored = true;
        }
        if (anchored) {
            s_dist[i] = 0;
            bucket[0].push_back(i);
            pending++;
        }
    }
    for (int d = 0; pending > 0; d++) {
        auto& B = bucket[d % NBK];
        for (size_t bi = 0; bi < B.size(); bi++) {
            int i = B[bi];
            pending--;
            if (s_dist[i] != d) continue;  // stale entry
            s_order.push_back(i);
            int v = s_list[i];
            int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
            for (int k = 0; k < 6; k++) {
                // neighbour n is supported by i when i lies in direction k from n
                int nx = vx - NB[k][0], ny = vy - NB[k][1], nz = vz - NB[k][2];
                if (!World::inside(nx, ny, nz)) continue;
                int j = s_local.get(World::idx(nx, ny, nz));
                if (j < 0 || !bonds(W->mat[v], W->mat[s_list[j]])) continue;
                int nd = d + stepCost(k, W->mat[s_list[j]]);
                if (nd < s_dist[j]) {
                    s_dist[j] = nd;
                    bucket[nd % NBK].push_back(j);
                    pending++;
                }
            }
        }
        B.clear();
    }
    for (int i = 0; i < N; i++) s_load[i] = g_mats[W->mat[s_list[i]]].density;
    // farthest first: hand the load to the supporting neighbours on shortest paths
    for (int oi = (int)s_order.size() - 1; oi >= 0; oi--) {
        int i = s_order[oi];
        int v = s_list[i];
        uint8_t m = W->mat[v];
        float L = s_load[i];
        if (s_dist[i] == 0) {
            s_ratio[i] = L / capacity(v, m);
            continue;
        }
        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
        int sup[6], nsup = 0;
        float fac = 0;
        for (int k = 0; k < 6; k++) {
            int nx = vx + NB[k][0], ny = vy + NB[k][1], nz = vz + NB[k][2];
            if (!World::inside(nx, ny, nz)) continue;
            int j = s_local.get(World::idx(nx, ny, nz));
            if (j < 0 || !bonds(m, W->mat[s_list[j]]) || s_dist[j] + stepCost(k, m) != s_dist[i]) continue;
            sup[nsup++] = j;
            fac += stepFactor(k);
        }
        if (!nsup) continue;
        float share = L / nsup;
        for (int s = 0; s < nsup; s++) s_load[sup[s]] += share;
        s_ratio[i] = L * (fac / nsup) / capacity(v, m);
    }
}

// ---- background analysis: the heavy gather + load propagation runs on a worker thread
// (it only reads the voxel grid); the main thread applies the result. Results computed on a
// slightly stale grid are harmless: voxels that are already gone are skipped.
struct Result {
    std::vector<int> brk;   // world indices to break
    std::vector<int> bend;  // overloaded metal that yields (sags) instead of snapping
    int gx0 = 0, gy0 = 0, gz0 = 0, gx1 = 0, gy1 = 0, gz1 = 0;
};
std::mutex s_m;
std::condition_variable s_cv, s_idleCv;
bool s_started = false, s_busy = false, s_hasJob = false, s_hasRes = false;
Pending s_job;
Result s_res;

void collectBreaks(Result& r) {
    r.brk.clear();
    r.bend.clear();
    // The overloaded voxels nearest the ground (shortest load path) are the failing cross-section:
    // all of them give way together, so what they carried detaches and falls as one piece
    // (breaking only around the single worst voxel let buildings stand on thin stumps for minutes;
    // breaking the worst everywhere shredded them into debris).
    static std::vector<std::pair<float, int>> cand;
    cand.clear();
    int minD = 1 << 30;
    for (int i : s_order)
        if (s_ratio[i] > 1.f) {
            cand.push_back({s_ratio[i], i});
            minD = std::min(minD, s_dist[i]);
        }
    if (cand.empty()) return;
    // the failing layer: overloaded voxels within a few steps of the lowest one, worst first
    auto low = std::remove_if(cand.begin(), cand.end(), [&](const std::pair<float, int>& c) { return s_dist[c.second] > minD + 10; });
    cand.erase(low, cand.end());
    size_t K = std::min<size_t>(cand.size(), 1500);
    std::partial_sort(cand.begin(), cand.begin() + K, cand.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first > b.first; });
    for (size_t k = 0; k < K; k++) {
        int i = cand[k].second;
        int v = s_list[i];
        uint8_t m = W->mat[v];
        if ((m == M_METAL || m == M_HEAVYMETAL) && s_ratio[i] < 3.f) {
            // steel is ductile: it bends and work-hardens a little before it tears, but only up to
            // about three times its rated strength (it used to harden forever and never fail)
            float need = s_ratio[i] * capacity(v, m) * 1.35f;
            auto it = s_capBoost.find(v);
            if (need < g_mats[m].strength * 3.f) {
                uint16_t nv = (uint16_t)std::min(65535.f, need / 4.f);
                if (it == s_capBoost.end() || it->second < nv) s_capBoost[v] = nv;
                if (r.bend.size() < 64) r.bend.push_back(v);
                continue;
            }
        }
        r.brk.push_back(v);
    }
}

FILE* s_dbg = getenv("VW_STRUCTLOG") ? fopen("struct_jobs.txt", "w") : nullptr;
void computeBox(const Pending& p, Result& r) {
    r.brk.clear();
    r.bend.clear();
    ensureArrays();
    bool ok = gather(p.x0, p.y0, p.z0, p.x1, p.y1, p.z1);
    if (s_dbg) fprintf(s_dbg, "job box %d %d %d - %d %d %d gather %s N=%d\n", p.x0, p.y0, p.z0, p.x1, p.y1, p.z1, ok ? "ok" : "TOO BIG", (int)s_list.size());
    if (!ok || s_list.empty()) {
        clearMarks();
        return;
    }
    analyze();
    r.gx0 = WX; r.gy0 = WY; r.gz0 = WZ; r.gx1 = r.gy1 = r.gz1 = 0;
    for (int v : s_list) {
        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
        r.gx0 = std::min(r.gx0, vx); r.gy0 = std::min(r.gy0, vy); r.gz0 = std::min(r.gz0, vz);
        r.gx1 = std::max(r.gx1, vx); r.gy1 = std::max(r.gy1, vy); r.gz1 = std::max(r.gz1, vz);
    }
    collectBreaks(r);
    if (s_dbg) { fprintf(s_dbg, "   brk %d bend %d\n", (int)r.brk.size(), (int)r.bend.size()); fflush(s_dbg); }
    clearMarks();
}

void workerLoop() {
    Result local;
    for (;;) {
        Pending job;
        {
            std::unique_lock<std::mutex> lk(s_m);
            s_cv.wait(lk, [] { return s_hasJob; });
            job = s_job;
            s_hasJob = false;
        }
        computeBox(job, local);
        std::lock_guard<std::mutex> lk(s_m);
        std::swap(s_res, local);
        s_hasRes = true;
        s_busy = false;
        s_idleCv.notify_all();
    }
}

void waitIdle() {
    std::unique_lock<std::mutex> lk(s_m);
    s_idleCv.wait(lk, [] { return !s_busy; });
}

// Visible sag: the horizontal metal run through the voxel droops (its underside bulges down
// in a smooth arc), staying connected. Returns true if anything moved.
bool sagAt(int v) {
    int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
    uint8_t m = W->mat[v];
    if (m != M_METAL && m != M_HEAVYMETAL) return false;
    int best = -1, a0 = 0, a1 = 0;
    for (int ax = 0; ax < 2; ax++) {  // 0: along x, 1: along z
        int lo = 0, hi = 0;
        auto at = [&](int k) { return ax == 0 ? W->get(vx + k, vy, vz) : W->get(vx, vy, vz + k); };
        while (lo > -40 && (at(lo - 1) == M_METAL || at(lo - 1) == M_HEAVYMETAL)) lo--;
        while (hi < 40 && (at(hi + 1) == M_METAL || at(hi + 1) == M_HEAVYMETAL)) hi++;
        if (hi - lo > a1 - a0) { a0 = lo; a1 = hi; best = ax; }
    }
    int len = a1 - a0;
    if (best < 0 || len < 4) return false;
    bool moved = false;
    int bx0 = vx, bx1 = vx, bz0 = vz, bz1 = vz;
    for (int k = a0; k <= a1; k++) {
        int x = best == 0 ? vx + k : vx, z = best == 0 ? vz : vz + k;
        float t = (k - a0) / (float)len;
        int sag = (int)std::lround(std::sin(t * 3.14159f) * std::min(2.f, len / 10.f));
        // bottom of the metal at this column
        int yb = vy;
        while (yb > 1 && (W->get(x, yb - 1, z) == M_METAL || W->get(x, yb - 1, z) == M_HEAVYMETAL)) yb--;
        if (yb < vy - 3) continue;  // already drooped as far as it goes
        for (int d = 1; d <= sag; d++) {
            if (W->get(x, yb - d, z)) break;
            W->put(x, yb - d, z, m);
            moved = true;
        }
        bx0 = std::min(bx0, x); bx1 = std::max(bx1, x); bz0 = std::min(bz0, z); bz1 = std::max(bz1, z);
    }
    if (moved) W->markDirtyBox(bx0 - 1, vy - 4, bz0 - 1, bx1 + 1, vy + 1, bz1 + 1);
    return moved;
}

}  // namespace
int g_structJobs = 0, g_structBroken = 0, g_structBent = 0;
namespace {
void applyResult(const Result& r) {
    g_structJobs++;
    g_structBent += (int)r.bend.size();
    int bent = 0;
    for (int v : r.bend)
        if (bent < 6 && sagAt(v)) bent++;
    if (bent) playAt(SND_CREAK, V3((float)(r.bend[0] % WX), (float)(r.bend[0] / (WX * WZ)), (float)((r.bend[0] / WX) % WZ)), 0.7f, 0.45f);
    int n = 0;
    int bx0 = 1 << 30, by0 = 1 << 30, bz0 = 1 << 30, bx1 = -(1 << 30), by1 = -(1 << 30), bz1 = -(1 << 30);
    for (int v : r.brk) {
        uint8_t m = W->mat[v];
        if (!m) continue;
        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
        V3 pp(vx + .5f, vy + .5f, vz + .5f);
        if (frnd() < 0.5f) spawnDebris(pp, randDir() * 4.f, m, W->shade[v]);
        else if (frnd() < 0.15f) spawnDust(pp, 2.f + frnd() * 2.f);
        repairLog(v, m, W->shade[v]);
        W->mat[v] = 0;
        W->heat.set(v, 0);
        bx0 = std::min(bx0, vx); by0 = std::min(by0, vy); bz0 = std::min(bz0, vz);
        bx1 = std::max(bx1, vx); by1 = std::max(by1, vy); bz1 = std::max(bz1, vz);
        n++;
    }
    if (!n) return;
    g_structBroken += n;
    g_destroyed += n;
    g_shake = std::max(g_shake, std::min(0.5f, n * 0.004f));
    playAt(SND_CRASH, V3((bx0 + bx1) * 0.5f, (by0 + by1) * 0.5f, (bz0 + bz1) * 0.5f), std::min(1.5f, 0.3f + n / 150.f), 0.6f + frnd() * 0.2f);
    if (n > 30) playAt(SND_DEBRIS, V3((bx0 + bx1) * 0.5f, (float)by0, (bz0 + bz1) * 0.5f), std::min(1.2f, 0.3f + n / 200.f), 0.8f + frnd() * 0.3f);
    if (n > 60) playAt(SND_CREAK, V3((bx0 + bx1) * 0.5f, (by1 + by0) * 0.5f, (bz0 + bz1) * 0.5f), std::min(1.f, 0.3f + n / 400.f), 0.7f + frnd() * 0.3f);
    W->markDirtyBox(bx0 - 1, by0 - 1, bz0 - 1, bx1 + 1, by1 + 1, bz1 + 1);
    detachRegion(r.gx0 - 1, r.gy0 - 1, r.gz0 - 1, r.gx1 + 1, r.gy1 + 1, r.gz1 + 1);
    // the rest may now be overloaded too: check again shortly (progressive collapse)
    structQueue(r.gx0, r.gy0, r.gz0, r.gx1, r.gy1, r.gz1, 0.08f);
}

}  // namespace

void structQueue(int x0, int y0, int z0, int x1, int y1, int z1, float delay) {
    x0 -= 2; y0 -= 2; z0 -= 2; x1 += 2; y1 += 2; z1 += 2;
    for (auto& p : s_queue)
        if (!(x0 > p.x1 || x1 < p.x0 || y0 > p.y1 || y1 < p.y0 || z0 > p.z1 || z1 < p.z0)) {
            p.x0 = std::min(p.x0, x0); p.y0 = std::min(p.y0, y0); p.z0 = std::min(p.z0, z0);
            p.x1 = std::max(p.x1, x1); p.y1 = std::max(p.y1, y1); p.z1 = std::max(p.z1, z1);
            p.timer = std::min(p.timer, delay);
            return;
        }
    s_queue.push_back(Pending{x0, y0, z0, x1, y1, z1, delay});
}

void structUpdate(float dt) {
    if (!s_started) {
        s_started = true;
        std::thread(workerLoop).detach();
    }
    // apply a finished analysis
    Result done;
    bool have = false, idle;
    {
        std::lock_guard<std::mutex> lk(s_m);
        if (s_hasRes) { std::swap(done, s_res); s_hasRes = false; have = true; }
        idle = !s_busy;
    }
    if (have) applyResult(done);  // may queue new work
    bool handed = !idle;
    for (size_t i = 0; i < s_queue.size();) {
        s_queue[i].timer -= dt;
        if (s_queue[i].timer <= 0 && !handed) {
            std::lock_guard<std::mutex> lk(s_m);
            s_job = s_queue[i];
            s_hasJob = true;
            s_busy = true;
            s_cv.notify_one();
            handed = true;
            s_queue.erase(s_queue.begin() + i);
            continue;
        }
        i++;
    }
}

// Measures the stress of the freshly generated level and remembers it as each voxel's
// capacity floor, so the initial design always stands; only damage makes things collapse.
static int structCalibrateNow();
static uint64_t worldHash() {
    const uint64_t* p = (const uint64_t*)W->mat.data();
    size_t n = W->mat.size() / 8;
    uint64_t h[4] = {1469598103934665603ull, 7, 13, 17};
    size_t i = 0;
    for (; i + 4 <= n; i += 4)
        for (int k = 0; k < 4; k++) h[k] = (h[k] ^ p[i + k]) * 1099511628211ull;
    for (; i < n; i++) h[0] = (h[0] ^ p[i]) * 1099511628211ull;
    return h[0] ^ (h[1] * 31) ^ (h[2] * 961) ^ (h[3] * 29791) ^ ((uint64_t)WX << 40) ^ ((uint64_t)WZ << 20);
}
int structCalibrate(const char* cachePath) {
    uint64_t hash = cachePath ? worldHash() : 0;
    if (cachePath) {
        if (FILE* f = fopen(cachePath, "rb")) {
            uint64_t h = 0, n = 0;
            bool ok = fread(&h, 8, 1, f) == 1 && h == hash && fread(&n, 8, 1, f) == 1 && n < 100000000ull;
            if (ok) {
                waitIdle();
                {
                    std::lock_guard<std::mutex> lk(s_m);
                    s_hasRes = false;
                }
                ensureArrays();
                s_queue.clear();
                s_capBoost.clear();
                s_capBoost.reserve((size_t)n);
                std::vector<std::pair<int32_t, uint16_t>> v((size_t)n);
                ok = n == 0 || fread(v.data(), sizeof(v[0]), v.size(), f) == v.size();
                for (auto& e : v) s_capBoost[e.first] = e.second;
            }
            fclose(f);
            if (ok) return (int)s_capBoost.size();
        }
    }
    int r = structCalibrateNow();
    if (cachePath)
        if (FILE* f = fopen(cachePath, "wb")) {
            std::vector<std::pair<int32_t, uint16_t>> v(s_capBoost.begin(), s_capBoost.end());
            uint64_t n = v.size();
            fwrite(&hash, 8, 1, f);
            fwrite(&n, 8, 1, f);
            if (n) fwrite(v.data(), sizeof(v[0]), v.size(), f);
            fclose(f);
        }
    return r;
}
static int structCalibrateNow() {
    waitIdle();
    {
        std::lock_guard<std::mutex> lk(s_m);
        s_hasRes = false;
    }
    ensureArrays();
    s_queue.clear();
    s_capBoost.clear();
    s_done.assign((size_t)WX * WY * WZ / 8 + 1, 0);
    s_calibrating = true;
    int boosted = 0;
    for (int z = 0; z < WZ; z += 32)
        for (int x = 0; x < WX; x += 32) {
            if (!gather(x, 0, z, x + 31, WY - 1, z + 31)) {
                clearMarks();
                continue;
            }
            analyze();
            for (size_t k = 0; k < s_list.size(); k++) {
                int wi = s_list[k];
                uint8_t m = W->mat[wi];
                // stress actually carried, in kg of capacity needed, with a 60% safety margin
                float need = s_ratio[k] * capacity(wi, m) * 2.2f;
                if (need > g_mats[m].strength * 0.8f) {
                    s_capBoost[wi] = (uint16_t)std::min(65535.f, need / 4.f);
                    boosted++;
                }
            }
            // remember analysed components until the whole level is done
            for (int wi : s_list) s_done[wi >> 3] |= (uint8_t)(1 << (wi & 7));
            clearMarks();
        }
    s_done.clear();
    s_done.shrink_to_fit();
    s_calibrating = false;
    return boosted;
}

void structReset() {
    waitIdle();
    s_queue.clear();
    std::lock_guard<std::mutex> lk(s_m);
    s_hasRes = false;
}

// test helper: analyses a box right now and describes the result
void structDebug(int x0, int y0, int z0, int x1, int y1, int z1, char* out, int n) {
    waitIdle();
    ensureArrays();
    bool ok = gather(x0, y0, z0, x1, y1, z1);
    int N = (int)s_list.size();
    if (!ok || s_list.empty()) {
        snprintf(out, n, "gather %s N=%d", ok ? "empty" : "TOO BIG", N);
        clearMarks();
        return;
    }
    analyze();
    int worst = -1, over = 0, unreached = 0;
    float wr = 0;
    for (int i = 0; i < N; i++) {
        if (s_dist[i] >= (1 << 30)) unreached++;
        if (s_ratio[i] > 1.f) over++;
        if (s_ratio[i] > wr) { wr = s_ratio[i]; worst = i; }
    }
    int v = worst >= 0 ? s_list[worst] : 0;
    snprintf(out, n, "N=%d order=%d unreached=%d over=%d worst ratio %.2f mat %d at %d %d %d boost %d", N, (int)s_order.size(), unreached, over, wr,
             worst >= 0 ? W->mat[v] : -1, v % WX, v / (WX * WZ), (v / WX) % WZ, (int)s_capBoost.count(v));
    clearMarks();
}
