// Enemies defined by mods and the player's health. See enemy.h and mods\README.txt.
// Movement: an axis-aligned box that walks over the voxel world (steps up small ledges,
// jumps over walls, swims, optionally flies or breaks through walls when stuck).
#include "enemy.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "audio.h"
#include "game.h"
#include "physics.h"
#include "vehicle.h"

const char* ENEMY_KIND_NAMES[EK_COUNT] = {"chaser", "shooter", "bomber", "repairer"};
const char* ENEMY_WHERE_NAMES[WH_COUNT] = {"none", "near_player", "anywhere", "roof", "street", "spawn", "damage"};

std::vector<EnemyType> g_enemyTypes;
std::vector<Enemy> g_enemies;
bool g_repairLogOn = false;
bool g_enemyAutoSpawn = true;
long long g_enemyRepaired = 0;
float g_hurtFlash = 0;
const char* g_deathCause = "";
void explode(V3 c, float R, int power, float strength);
void message(const char* s);

namespace {
const int MAX_ENEMIES = 64;
int s_nextId = 1;
float s_time = 0;
long long s_destroyed0 = 0;
bool s_updating = false;
std::vector<Enemy> s_pending;  // spawned while the list is being updated
float s_fireT = 0;
std::string s_cause;

// ---- the repair log: a ring of recently broken voxels
struct RepRec {
    int32_t wi;
    uint8_t m, s;
};
const size_t LOG_CAP = 1u << 18;  // 2 MB
std::vector<RepRec> s_log;
size_t s_logHead = 0, s_logN = 0;
std::vector<std::vector<int>> s_cands;  // per enemy slot: voxels to rebuild (repairers)

float hwOf(const EnemyType& t) { return 1.9f * t.size; }
float hOf(const EnemyType& t) { return 14.f * t.size; }

bool solidCell(int x, int y, int z) {
    if (y < 0) return true;
    if (x < 0 || z < 0 || x >= WX || z >= WZ) return true;
    if (y >= WY) return false;
    return W->get(x, y, z) != 0;
}
bool boxFree(V3 p, float hw, float h) {
    int x0 = (int)std::floor(p.x - hw), x1 = (int)std::floor(p.x + hw - 0.001f);
    int z0 = (int)std::floor(p.z - hw), z1 = (int)std::floor(p.z + hw - 0.001f);
    int y0 = (int)std::floor(p.y), y1 = (int)std::floor(p.y + h - 0.001f);
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++)
                if (solidCell(x, y, z)) return false;
    return true;
}
int topY(int x, int z, uint8_t* mat = nullptr) {
    if (x < 0 || z < 0 || x >= WX || z >= WZ) return -1;
    for (int y = WY - 1; y >= 0; y--) {
        uint8_t m = W->get(x, y, z);
        if (m) {
            if (mat) *mat = m;
            return y + 1;
        }
    }
    return 0;
}
bool heatNear(V3 p, float hw, float h) {
    int x0 = (int)std::floor(p.x - hw - 1), x1 = (int)std::floor(p.x + hw + 1);
    int z0 = (int)std::floor(p.z - hw - 1), z1 = (int)std::floor(p.z + hw + 1);
    int y0 = std::max(0, (int)std::floor(p.y - 1)), y1 = std::min(WY - 1, (int)std::floor(p.y + h));
    for (int y = y0; y <= y1; y += 2)
        for (int z = std::max(0, z0); z <= std::min(WZ - 1, z1); z++)
            for (int x = std::max(0, x0); x <= std::min(WX - 1, x1); x++)
                if (W->heat.get(World::idx(x, y, z))) return true;
    return false;
}
V3 recPos(const RepRec& r) { return V3((float)(r.wi % WX) + .5f, (float)(r.wi / (WX * WZ)) + .5f, (float)((r.wi / WX) % WZ) + .5f); }
bool needsRepair(const RepRec& r) {
    if (!r.m) return false;
    uint8_t cur = W->mat[r.wi];
    return cur == 0 || (cur == M_CHAR && r.m != M_CHAR);
}
// the player as a target: feet position (the vehicle when driving)
bool targetPos(V3& t) {
    if (P.deadT > 0) return false;
    t = P.p;
    if (P.vehicle >= 0 && P.vehicle < (int)g_vehicles.size()) {
        Body* b = findBody(g_vehicles[P.vehicle].bodyId);
        if (b) t = b->pos - V3(0, 4, 0);
    }
    return true;
}

void killEnemy(Enemy& e, bool quiet) {
    if (e.dead) return;
    e.dead = true;
    const EnemyType& T = g_enemyTypes[e.type];
    float h = hOf(T);
    V3 c = e.p + V3(0, h * 0.5f, 0);
    if (!quiet) {
        for (int i = 0; i < 26; i++)
            spawnEffect(c + randDir() * h * 0.3f, randDir() * (8.f + frnd() * 14.f) + V3(0, 6, 0), 0.6f + frnd() * 0.6f, 1.f * T.size + frnd(),
                        T.col[0], T.col[1], T.col[2], 1);
        playAt(SND_THUNK, c, 0.8f, 0.7f + frnd() * 0.2f);
    }
    scriptsOnEnemyDeath(e.id, T.name.c_str(), e.p);
    if (T.explodeOnDeath > 0) explode(c, T.explodeOnDeath, 4, 1.f);
}

// ---- spawning
bool findSpot(const EnemyType& T, V3& out) {
    float hw = hwOf(T), h = hOf(T);
    V3 tp;
    bool hasT = targetPos(tp);
    if (!hasT) tp = P.p;
    for (int tries = 0; tries < 14; tries++) {
        float x, z;
        if (T.where == WH_ANYWHERE) {
            x = 20 + frnd() * (WX - 40);
            z = 20 + frnd() * (WZ - 40);
        } else {
            V3 c = tp;
            float r0 = T.minDist, r1 = std::max(T.minDist + 1, T.maxDist);
            if (T.where == WH_SPAWN) { c = W->playerSpawn; r0 = 0; }
            if (T.where == WH_DAMAGE) {
                if (!s_logN) return false;
                size_t k = (s_logHead + LOG_CAP - 1 - (size_t)(frnd() * std::min<size_t>(s_logN, 3000))) & (LOG_CAP - 1);
                if (!s_log[k].m) continue;
                c = recPos(s_log[k]);
                r0 = 6;
                r1 = 30;
            }
            float a = frnd() * 6.2832f, d = r0 + frnd() * (r1 - r0);
            x = c.x + std::cos(a) * d;
            z = c.z + std::sin(a) * d;
        }
        if (x < 4 || z < 4 || x > WX - 4 || z > WZ - 4) continue;
        uint8_t m = 0;
        int y = topY((int)x, (int)z, &m);
        if (y <= 0 || y >= WY - (int)h - 2) continue;
        if (T.where == WH_ROOF && (isTerrain(m) || y < 30)) continue;
        if (T.where == WH_STREET && m != M_ASPHALT) continue;
        if (T.onMat && m != T.onMat) continue;
        V3 p((float)x, (float)y, (float)z);
        if (T.flying) p.y += 14.f;
        float wl = W->waterAt(p.x, p.z);
        if (!T.flying && wl > 0 && p.y < wl) continue;
        V3 dp = p - tp;
        if (T.where != WH_SPAWN && T.where != WH_DAMAGE && length(V3(dp.x, 0, dp.z)) < T.minDist * 0.8f) continue;
        if (!boxFree(p, hw, h)) continue;
        out = p;
        return true;
    }
    return false;
}

void spawnRules(float dt) {
    if (!g_enemyAutoSpawn) return;
    for (int ti = 0; ti < (int)g_enemyTypes.size(); ti++) {
        EnemyType& T = g_enemyTypes[ti];
        if (T.where == WH_NONE) continue;
        T.timer -= dt;
        if (T.timer > 0) continue;
        T.timer = std::max(0.5f, T.interval) * (0.8f + frnd() * 0.4f);
        if (frnd() > T.chance) continue;
        if (T.night >= 0 && (E.night > 0.5f) != (T.night == 1)) continue;
        if (T.rain >= 0 && (E.rain > 0.2f) != (T.rain == 1)) continue;
        if (g_destroyed - s_destroyed0 < T.afterDestroyed) continue;
        if (s_time < T.afterTime) continue;
        int alive = 0;
        for (auto& e : g_enemies)
            if (!e.dead && e.type == ti) alive++;
        if (alive >= T.maxAlive) continue;
        V3 p;
        if (!findSpot(T, p)) continue;
        int n = std::min(T.group, T.maxAlive - alive);
        for (int i = 0; i < n; i++) {
            V3 q = p + (i ? V3(frnd2() * 8.f, 0, frnd2() * 8.f) : V3(0, 0, 0));
            if (i && !boxFree(q, hwOf(T), hOf(T))) q = p + V3(0, hOf(T) + 1.f, 0);
            enemySpawn(ti, q);
        }
    }
}

// ---- movement
bool moveAxis(Enemy& e, int axis, float amt, float hw, float h, int maxStep) {
    if (amt == 0) return false;
    V3 np = e.p;
    (&np.x)[axis] += amt;
    if (boxFree(np, hw, h)) {
        e.p = np;
        return false;
    }
    if (e.ground || g_enemyTypes[e.type].flying)
        for (int s = 1; s <= maxStep; s++) {
            V3 up = np + V3(0, (float)s, 0);
            if (boxFree(up, hw, h)) {
                e.p = up;
                return false;
            }
        }
    (&e.v.x)[axis] = 0;
    return true;
}

void shoot(Enemy& e, const EnemyType& T, V3 tgt) {
    float h = hOf(T), hw = hwOf(T);
    V3 fwd(std::sin(e.yaw), 0, std::cos(e.yaw));
    V3 from = e.p + V3(0, h * 0.62f, 0) + fwd * (hw + 1.f);
    V3 to = tgt + V3(0, PH * 0.6f, 0);
    float d = length(to - from);
    if (d < 1) return;
    float hitChance = T.accuracy * std::max(0.15f, 1.f - d / (T.range * 1.6f));
    bool hit = frnd() < hitChance;
    V3 aim = hit ? to : to + randDir() * (3.f + d * 0.04f);
    V3 dir = normalize(aim - from);
    RayHit rh;
    float len = length(aim - from) + (hit ? 0.f : 40.f);
    bool blocked = raycastAll(from, dir, hit ? d - 2.f : len, rh);
    V3 end = blocked ? rh.pos : from + dir * len;
    if (blocked) {
        destroySphere(rh.pos + dir * 0.3f, 0.9f, 2, 4, 6.f);
        for (int i = 0; i < 4; i++) spawnEffect(rh.pos - dir * 0.3f, randDir() * 12.f, 0.25f, 0.25f, 255, 210, 140, 3);
    } else if (hit) {
        playerHurt(T.damage, T.name.c_str(), e.p);
    }
    float L = length(end - from);
    for (float t = 0; t < L; t += std::max(3.f, L / 25.f)) spawnEffect(from + dir * t, dir * 6.f, 0.08f, 0.35f, 255, 200, 120, 3);
    spawnEffect(from, fwd * 4.f, 0.08f, 1.2f, 255, 190, 90, 2);
    playAt(SND_SHOT, from, 0.55f, 1.25f + frnd() * 0.1f);
}

// repairers: look through a slice of the log every frame for voxels around their home
void repairScan(Enemy& e, int slot, const EnemyType& T) {
    auto& c = s_cands[slot];
    if (!s_logN) return;
    size_t n = std::min<size_t>(s_logN, 4096);
    float r2 = T.repairRadius * T.repairRadius;
    for (size_t k = 0; k < n; k++) {
        size_t i = (size_t)(e.scan++) % s_logN;
        const RepRec& r = s_log[i];
        if (!needsRepair(r)) continue;
        V3 q = recPos(r) - e.home;
        if (q.x * q.x + q.z * q.z > r2 || std::fabs(q.y) > T.repairRadius * 1.5f) continue;
        if (c.size() < 600 && std::find(c.begin(), c.end(), (int)i) == c.end()) c.push_back((int)i);
    }
    if ((size_t)e.scan >= s_logN) e.scan = 0;
}
}  // namespace

// ---------------------------------------------------------------- public
int enemyDefine(const EnemyType& t) {
    for (size_t i = 0; i < g_enemyTypes.size(); i++)
        if (g_enemyTypes[i].name == t.name) {
            g_enemyTypes[i] = t;
            if (t.kind == EK_REPAIRER || t.where == WH_DAMAGE) g_repairLogOn = true;
            return (int)i;
        }
    if (g_enemyTypes.size() >= 64) return -1;
    g_enemyTypes.push_back(t);
    if (t.kind == EK_REPAIRER || t.where == WH_DAMAGE) g_repairLogOn = true;
    return (int)g_enemyTypes.size() - 1;
}

int enemySpawn(int type, V3 p) {
    if (type < 0 || type >= (int)g_enemyTypes.size()) return -1;
    int alive = (int)s_pending.size();
    for (auto& e : g_enemies) alive += !e.dead;
    if (alive >= MAX_ENEMIES) return -1;
    const EnemyType& T = g_enemyTypes[type];
    p.x = std::max(4.f, std::min((float)WX - 4, p.x));
    p.z = std::max(4.f, std::min((float)WZ - 4, p.z));
    for (int i = 0; i < 40 && !boxFree(p, hwOf(T), hOf(T)); i++) p.y += 1.f;  // out of the floor
    Enemy e;
    e.id = s_nextId++;
    e.type = type;
    e.p = e.home = e.goal = e.lastSeen = p;
    e.hp = T.hp;
    e.yaw = frnd() * 6.28f;
    e.thinkT = frnd() * 0.3f;
    e.attackT = 1.f;
    if (s_updating) s_pending.push_back(e);
    else g_enemies.push_back(e);
    // a little puff where it appears
    for (int i = 0; i < 10; i++) spawnEffect(p + V3(frnd2() * 3, frnd() * hOf(T), frnd2() * 3), V3(frnd2() * 3, 4, frnd2() * 3), 1.2f, 1.5f, 120, 120, 125, 1);
    return e.id;
}

Enemy* enemyById(int id) {
    for (auto& e : g_enemies)
        if (e.id == id && !e.dead) return &e;
    for (auto& e : s_pending)
        if (e.id == id && !e.dead) return &e;
    return nullptr;
}

void enemyDamage(int id, float dmg, V3 push) {
    Enemy* e = enemyById(id);
    if (!e || dmg <= 0) return;
    e->hp -= dmg;
    e->hurt = 1.f;
    e->v += push;
    // shot at: it knows where the player is now
    V3 t;
    if (targetPos(t)) {
        e->lastSeen = t;
        e->hasGoal = true;
    }
    if (e->hp <= 0) killEnemy(*e, false);
}

bool enemyRayHit(V3 o, V3 d, float maxT, float& tOut, int& idOut) {
    float best = maxT;
    int bid = -1;
    for (auto& e : g_enemies) {
        if (e.dead) continue;
        const EnemyType& T = g_enemyTypes[e.type];
        float hw = hwOf(T) + 0.3f, h = hOf(T);
        V3 mn = e.p - V3(hw, 0, hw), mx = e.p + V3(hw, h, hw);
        float t0 = 0, t1 = best;
        bool ok = true;
        for (int a = 0; a < 3 && ok; a++) {
            float oa = (&o.x)[a], da = (&d.x)[a], lo = (&mn.x)[a], hi = (&mx.x)[a];
            if (std::fabs(da) < 1e-6f) {
                if (oa < lo || oa > hi) ok = false;
                continue;
            }
            float ta = (lo - oa) / da, tb = (hi - oa) / da;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1) ok = false;
        }
        if (ok && t0 < best) {
            best = t0;
            bid = e.id;
        }
    }
    if (bid < 0) return false;
    tOut = best;
    idOut = bid;
    return true;
}

int enemyRayDamage(V3 o, V3 d, float maxT, float dmg, bool all) {
    int n = 0;
    float t;
    int id;
    std::vector<int> done;
    while (enemyRayHit(o, d, maxT, t, id)) {
        Enemy* e = enemyById(id);
        if (!e) break;
        V3 hp = o + d * t;
        for (int i = 0; i < 5; i++) spawnEffect(hp, randDir() * 10.f - d * 4.f, 0.3f, 0.5f, 150, 20, 20, 3);
        enemyDamage(id, dmg, d * (dmg * 0.4f));
        n++;
        if (!all) break;
        o = hp + d * (hwOf(g_enemyTypes[e->type]) * 2.f + 1.f);  // continue behind it
        maxT -= t;
        if (std::find(done.begin(), done.end(), id) != done.end() || n > 16) break;
        done.push_back(id);
    }
    return n;
}

void enemiesExplosion(V3 c, float R) {
    for (size_t i = 0; i < g_enemies.size(); i++) {
        Enemy& e = g_enemies[i];
        if (e.dead) continue;
        const EnemyType& T = g_enemyTypes[e.type];
        V3 d = e.p + V3(0, hOf(T) * 0.5f, 0) - c;
        float dl = length(d);
        float reach = R * 2.5f + hwOf(T);
        if (dl >= reach) continue;
        float k = 1.f - dl / reach;
        V3 push = (dl > 0.01f ? d / dl : V3(0, 1, 0)) * (k * 90.f) + V3(0, k * 40.f, 0);
        enemyDamage(e.id, k * R * 26.f, push);
        if (!T.fireproof && k > 0.4f) e.burnT = std::max(e.burnT, 2.f);
    }
    // the player
    V3 d = P.p + V3(0, PH * 0.5f, 0) - c;
    float dl = length(d), reach = R * 2.2f;
    if (dl < reach) {
        float k = 1.f - dl / reach;
        playerHurt(k * R * 9.f * (P.vehicle >= 0 ? 0.4f : 1.f), "Explosion", c);
    }
}

void enemyTypesClear() {
    g_enemyTypes.clear();
    g_enemies.clear();
    s_pending.clear();
    g_repairLogOn = false;
}

void enemiesReset() {
    g_enemies.clear();
    s_pending.clear();
    s_cands.clear();
    s_time = 0;
    s_destroyed0 = g_destroyed;
    s_logHead = s_logN = 0;
    for (auto& t : g_enemyTypes) t.timer = std::max(2.f, t.interval * 0.5f);
}

void repairLogAdd(int wi, uint8_t m, uint8_t s) {
    if (!m) return;
    if (s_log.empty()) s_log.resize(LOG_CAP);
    s_log[s_logHead] = RepRec{wi, m, s};
    s_logHead = (s_logHead + 1) & (LOG_CAP - 1);
    if (s_logN < LOG_CAP) s_logN++;
}

void enemiesUpdate(float dt) {
    s_time += dt;
    if (g_enemyTypes.empty()) return;
    spawnRules(dt);
    V3 tgt;
    bool hasT = targetPos(tgt);
    s_updating = true;
    if (s_cands.size() < g_enemies.size()) s_cands.resize(g_enemies.size());
    for (size_t ei = 0; ei < g_enemies.size(); ei++) {
        Enemy& e = g_enemies[ei];
        if (e.dead) continue;
        const EnemyType& T = g_enemyTypes[e.type];
        float hw = hwOf(T), h = hOf(T);
        e.hurt = std::max(0.f, e.hurt - dt * 4.f);
        e.attackT -= dt;
        e.hitT -= dt;
        // ---- senses (a few times per second)
        e.thinkT -= dt;
        if (e.thinkT <= 0) {
            e.thinkT = 0.25f + frnd() * 0.1f;
            e.seen = false;
            if (hasT) {
                V3 eye = e.p + V3(0, h * 0.85f, 0), te = tgt + V3(0, PEYE, 0);
                float d = length(te - eye);
                if (d < T.sight) {
                    RayHit rh;
                    bool blocked = d > 2.f && raycastAll(eye, (te - eye) / d, d - 3.f, rh);
                    if (!blocked || d < 30.f) {  // close by it hears the player through walls
                        e.seen = !blocked;
                        e.lastSeen = tgt;
                        e.hasGoal = true;
                    }
                }
            }
            if (!T.fireproof && (heatNear(e.p, hw, h) || liquidBurningNear(e.p + V3(0, 2, 0), hw + 2.f))) e.burnT = 3.f;
            float wl = W->waterAt(e.p.x, e.p.z);
            if (wl > 0 && e.p.y < wl) e.burnT = 0;
        }
        if (e.burnT > 0) {
            e.burnT -= dt;
            e.hp -= 9.f * dt;
            e.hurt = std::max(e.hurt, 0.3f);
            if (frnd() < dt * 30.f)
                spawnEffect(e.p + V3(frnd2() * hw, frnd() * h, frnd2() * hw), V3(frnd2(), 6, frnd2()), 0.5f, 1.2f * T.size, 255, 140, 40, 2);
            if (e.hp <= 0) {
                killEnemy(e, false);
                continue;
            }
        }
        // ---- decide where to go
        V3 want = e.p;
        bool move = false;
        float spd = T.speed;
        float faceYaw = e.yaw;
        bool faceTarget = false;
        V3 toT = hasT ? tgt - e.p : V3(0, 0, 0);
        float dT = length(V3(toT.x, 0, toT.z));
        if (T.kind == EK_REPAIRER) {
            if (s_cands.size() <= ei) s_cands.resize(ei + 1);
            auto& c = s_cands[ei];
            repairScan(e, (int)ei, T);
            // the next voxel: the lowest near by first, so walls grow from the ground up
            int best = -1;
            float bk = 1e9f;
            for (size_t k = 0; k < c.size(); k++) {
                const RepRec& r = s_log[c[k]];
                if (!needsRepair(r)) {
                    c[k] = c.back();
                    c.pop_back();
                    k--;
                    continue;
                }
                V3 q = recPos(r);
                float key = q.y * 2.f + length(V3(q.x - e.p.x, 0, q.z - e.p.z));
                if (key < bk) {
                    bk = key;
                    best = c[k];
                }
            }
            e.working = false;
            if (hasT && e.seen && dT < 18.f && T.damage <= 0) {  // shy: keeps away from the player
                want = e.p - toT;
                move = true;
                spd *= 1.25f;
            } else if (best >= 0) {
                V3 q = recPos(s_log[best]);
                float dq = length(q - (e.p + V3(0, h * 0.6f, 0)));
                if (dq > 15.f) {
                    want = q;
                    move = true;
                } else {
                    e.working = true;
                    e.workAt = q;
                    faceYaw = std::atan2(q.x - e.p.x, q.z - e.p.z);
                    e.workT += dt * T.repairRate;
                    int guard = 0;
                    auto insideEnemy = [&](int x, int y, int z, bool& self) {
                        for (auto& o : g_enemies) {
                            if (o.dead) continue;
                            const EnemyType& OT = g_enemyTypes[o.type];
                            float ow = hwOf(OT) + 0.5f;
                            if (x + 1 > o.p.x - ow && x < o.p.x + ow && z + 1 > o.p.z - ow && z < o.p.z + ow && y + 1 > o.p.y && y < o.p.y + hOf(OT)) {
                                self = &o == &e;
                                return true;
                            }
                        }
                        return false;
                    };
                    while (e.workT >= 1.f && guard++ < 8) {
                        e.workT -= 1.f;
                        // the lowest voxel in reach that nobody stands in
                        int pick = -1;
                        float pk = 1e9f;
                        V3 blockedAt;
                        bool selfBlocked = false;
                        for (int ci : c) {
                            const RepRec& r = s_log[ci];
                            if (!needsRepair(r)) continue;
                            V3 rq = recPos(r);
                            if (length(rq - (e.p + V3(0, h * 0.6f, 0))) > 16.f) continue;
                            bool self = false;
                            if (insideEnemy(r.wi % WX, r.wi / (WX * WZ), (r.wi / WX) % WZ, self)) {
                                if (self) { selfBlocked = true; blockedAt = rq; }
                                continue;
                            }
                            float key = rq.y * 2.f + length(rq - q) * 0.5f;
                            if (key < pk) { pk = key; pick = ci; }
                        }
                        if (pick < 0) {
                            if (selfBlocked) {  // it stands where the wall was: step back
                                V3 away = e.p - blockedAt;
                                away.y = 0;
                                float al = length(away);
                                e.detourYaw = al > 0.1f ? std::atan2(away.x, away.z) : e.yaw + 3.14f;
                                e.detourT = 0.5f;
                                e.working = false;
                            }
                            break;
                        }
                        RepRec& r = s_log[pick];
                        int x = r.wi % WX, z = (r.wi / WX) % WZ, y = r.wi / (WX * WZ);
                        if (g_cellBlocked && g_cellBlocked(x, y, z)) { r.m = 0; continue; }
                        W->setRaw(x, y, z, r.m, r.s);
                        W->heat.set(r.wi, 0);
                        W->markDirtyBox(x - 1, y - 1, z - 1, x + 1, y + 1, z + 1);
                        structQueue(x, y, z, x, y, z, 0.6f);
                        if (r.m == M_WIRE) powerDirty();
                        V3 rp = recPos(r);
                        V3 hand = e.p + V3(0, h * 0.6f, 0) + V3(std::sin(e.yaw), 0, std::cos(e.yaw)) * (hw + 1.f);
                        for (int i = 0; i < 3; i++) spawnEffect(rp, randDir() * 6.f, 0.25f, 0.3f, 120, 230, 255, 3);
                        V3 bd = rp - hand;
                        for (int i = 0; i < 4; i++) spawnEffect(hand + bd * frnd(), V3(0, 0, 0), 0.12f, 0.3f, 120, 230, 255, 3);
                        if (frnd() < 0.3f) playAt(SND_CLICK, rp, 0.35f, 1.4f + frnd() * 0.3f);
                        r.m = 0;
                        g_enemyRepaired++;
                    }
                }
            } else if (length(V3(e.home.x - e.p.x, 0, e.home.z - e.p.z)) > 10.f) {
                want = e.home;
                move = true;
            }
            // and it puts out fires in its area
            e.fireT -= dt;
            if (e.fireT <= 0) {
                e.fireT = 1.f;
                extinguishSphere(e.p + V3(0, h * 0.5f, 0), 14.f);
            }
            if (!e.working) e.workT = 0;
        } else if (e.hasGoal) {
            V3 g = e.seen ? tgt : e.lastSeen;
            if (T.kind == EK_SHOOTER && e.seen) {
                faceTarget = true;
                if (dT > T.range * 0.85f) { want = g; move = true; }
                else if (dT < T.range * 0.4f) { want = e.p - toT; move = true; spd *= 0.7f; }
                if (e.attackT <= 0 && dT < T.range * 1.2f) {
                    e.attackT = T.attackRate * (0.8f + frnd() * 0.4f);
                    shoot(e, T, tgt);
                }
            } else {
                want = g;
                move = true;
                if (!e.seen && length(V3(g.x - e.p.x, 0, g.z - e.p.z)) < 5.f) e.hasGoal = false;  // lost the trail
            }
        } else {
            // wander around home
            e.workT -= dt;
            if (e.workT <= 0) {
                e.workT = 3.f + frnd() * 4.f;
                float a = frnd() * 6.2832f, d = frnd() * 40.f;
                e.goal = e.home + V3(std::cos(a) * d, 0, std::sin(a) * d);
            }
            if (length(V3(e.goal.x - e.p.x, 0, e.goal.z - e.p.z)) > 4.f) {
                want = e.goal;
                move = true;
                spd *= 0.4f;
            }
        }
        // ---- attacks at close range
        if (hasT && (T.kind == EK_CHASER || T.kind == EK_BOMBER || (T.kind == EK_REPAIRER && T.damage > 0))) {
            bool vOverlap = tgt.y < e.p.y + h && tgt.y + PH > e.p.y;
            if (dT < T.range + hw + PHW && vOverlap) {
                if (T.kind == EK_BOMBER) {
                    float R = T.explodeOnDeath > 0 ? T.explodeOnDeath : 6.f * T.size;
                    EnemyType copy = T;  // explode as a bomb, not again on death
                    e.dead = true;
                    scriptsOnEnemyDeath(e.id, copy.name.c_str(), e.p);
                    explode(e.p + V3(0, h * 0.5f, 0), R, 4, 1.f);
                    continue;
                }
                if (e.attackT <= 0) {
                    e.attackT = T.attackRate;
                    e.walk += 1.2f;
                    playerHurt(T.damage, T.name.c_str(), e.p);
                    playAt(SND_HAMMER, tgt + V3(0, PH * 0.5f, 0), 0.5f, 0.7f);
                }
            }
        }
        // ---- move
        V3 dir(0, 0, 0);
        if (move) {
            V3 d = want - e.p;
            d.y = 0;
            float l = length(d);
            if (l > 0.5f) dir = d / l;
        }
        if (e.detourT > 0) {
            e.detourT -= dt;
            if (move || T.kind == EK_REPAIRER) dir = V3(std::sin(e.detourYaw), 0, std::cos(e.detourYaw));
        }
        if (faceTarget && hasT) faceYaw = std::atan2(toT.x, toT.z);
        else if (dir.x != 0 || dir.z != 0) faceYaw = std::atan2(dir.x, dir.z);
        float dy = std::remainder(faceYaw - e.yaw, 6.2832f);
        e.yaw += dy * std::min(1.f, dt * 8.f);
        float wl = W->waterAt(e.p.x, e.p.z);
        bool inWater = !T.flying && wl > 0 && e.p.y < wl - h * 0.3f;
        if (inWater) spd *= 0.5f;
        float acc = std::min(1.f, dt * (e.ground || T.flying ? 8.f : 1.5f));
        e.v.x += (dir.x * spd - e.v.x) * acc;
        e.v.z += (dir.z * spd - e.v.z) * acc;
        if (T.flying) {
            float gy = (move ? want.y : e.p.y) + (T.kind == EK_CHASER || T.kind == EK_BOMBER ? 2.f : 12.f * T.size);
            if (hasT && e.hasGoal && T.kind != EK_REPAIRER) gy = tgt.y + (T.kind == EK_SHOOTER ? 16.f : 2.f);
            float wantVy = std::max(-spd, std::min(spd, (gy - e.p.y) * 2.f));
            e.v.y += (wantVy - e.v.y) * std::min(1.f, dt * 3.f);
        } else {
            e.v.y -= GRAV * dt;
            if (inWater) {
                e.v.y += GRAV * 1.3f * dt;
                e.v.y *= 1.f / (1.f + dt * 2.f);
            }
        }
        int maxStep = std::max(2, (int)(3 * T.size));
        bool bx = moveAxis(e, 0, e.v.x * dt, hw, h, maxStep);
        bool bz = moveAxis(e, 2, e.v.z * dt, hw, h, maxStep);
        {
            V3 np = e.p + V3(0, e.v.y * dt, 0);
            if (boxFree(np, hw, h)) {
                e.p = np;
                e.ground = false;
            } else {
                if (e.v.y < 0) e.ground = true;
                e.v.y = 0;
            }
            if (!e.ground && e.v.y <= 0 && !boxFree(e.p - V3(0, 0.1f, 0), hw, h)) e.ground = true;
        }
        bool blocked = move && (bx || bz);
        if (blocked && (e.ground || inWater) && !T.flying) e.v.y = 46.f * std::sqrt(T.size);  // jump (or climb out of the water)
        if (blocked) e.stuckT += dt;
        else e.stuckT = std::max(0.f, e.stuckT - dt * 0.5f);
        if (e.stuckT > 1.6f) {
            e.stuckT = 0.6f;
            if (T.breakWalls) {
                V3 f(std::sin(e.yaw), 0, std::cos(e.yaw));
                destroySphere(e.p + f * (hw + 2.f) + V3(0, h * 0.45f, 0), 3.6f * T.size + 1.f, 3, 20, 6.f);
                playAt(SND_HAMMER, e.p, 0.7f, 0.6f);
            } else {
                e.detourYaw = e.yaw + (frnd() < 0.5f ? 1.6f : -1.6f);
                e.detourT = 1.2f + frnd();
            }
        }
        float hs = length(V3(e.v.x, 0, e.v.z));
        e.walk += hs * dt * 0.3f / T.size;
        if (!boxFree(e.p, hw, h)) e.p.y += 1.f;  // something was built or fell onto it
        e.p.x = std::max(hw + 1, std::min((float)WX - hw - 1, e.p.x));
        e.p.z = std::max(hw + 1, std::min((float)WZ - hw - 1, e.p.z));
        if (e.p.y < -5.f) {
            killEnemy(e, true);
            continue;
        }
        // run over by a vehicle
        if (e.hitT <= 0)
            for (auto& vh : g_vehicles) {
                if (vh.dead) continue;
                Body* b = findBody(vh.bodyId);
                if (!b) continue;
                float sp = length(b->v);
                if (sp < 22.f) continue;
                if (e.p.x + hw < b->aabbMin.x || e.p.x - hw > b->aabbMax.x || e.p.z + hw < b->aabbMin.z || e.p.z - hw > b->aabbMax.z ||
                    e.p.y + h < b->aabbMin.y || e.p.y > b->aabbMax.y)
                    continue;
                e.hitT = 0.5f;
                enemyDamage(e.id, sp * 0.9f, b->v * 0.6f + V3(0, 20, 0));
                break;
            }
    }
    s_updating = false;
    // drop the dead, add the new
    size_t w = 0;
    for (size_t i = 0; i < g_enemies.size(); i++)
        if (!g_enemies[i].dead) {
            if (w != i && i < s_cands.size()) {
                if (w >= s_cands.size()) s_cands.resize(w + 1);
                s_cands[w].swap(s_cands[i]);
                s_cands[i].clear();
            }
            g_enemies[w++] = g_enemies[i];
        } else if (i < s_cands.size()) {
            s_cands[i].clear();
        }
    g_enemies.resize(w);
    for (auto& e : s_pending) g_enemies.push_back(e);
    s_pending.clear();
}

// ---------------------------------------------------------------- drawing: a blocky figure
void enemiesDraw(EnemyCubeFn fn) {
    for (auto& e : g_enemies) {
        if (e.dead) continue;
        const EnemyType& T = g_enemyTypes[e.type];
        float c = 2.f * T.size;
        Quat qy{std::cos(e.yaw * 0.5f), 0, std::sin(e.yaw * 0.5f), 0};
        M3 Ry = qToM3(qy);
        float fl = e.hurt;
        auto col = [&](float k, uint8_t out[3]) {
            for (int i = 0; i < 3; i++) out[i] = (uint8_t)std::min(255.f, T.col[i] * k * (1 - fl) + 255.f * fl);
        };
        uint8_t body[3], dark[3], light[3];
        col(1.f, body);
        col(0.55f, dark);
        col(1.25f, light);
        float sw = std::sin(e.walk) * 0.7f * std::min(1.f, length(V3(e.v.x, 0, e.v.z)) / 8.f);
        auto limb = [&](float x, float hipY, float swing, int n, uint8_t* cc) {
            Quat qs{std::cos(swing * 0.5f), std::sin(swing * 0.5f), 0, 0};
            Quat q = qMul(qy, qs);
            M3 Rs = qToM3(qs);
            for (int k = 0; k < n; k++) {
                V3 off = Rs * V3(0, -(k + 0.5f) * c, 0);
                fn(e.p + Ry * (V3(x, hipY, 0) + off), c, q, cc[0], cc[1], cc[2], false);
            }
        };
        // legs
        limb(-0.5f * c, 3.f * c, sw, 3, dark);
        limb(0.5f * c, 3.f * c, -sw, 3, dark);
        // torso
        for (int y = 0; y < 3; y++)
            for (int x = 0; x < 2; x++) fn(e.p + Ry * V3((x - 0.5f) * c, (3.5f + y) * c, 0), c, qy, body[0], body[1], body[2], false);
        // arms: forward while shooting or working
        bool aim = (T.kind == EK_SHOOTER && e.seen) || e.working;
        float armSw = aim ? -1.45f : -sw * 0.8f;
        if (T.kind == EK_CHASER && e.attackT > T.attackRate - 0.25f) armSw = -1.9f;
        limb(-1.5f * c, 6.f * c, armSw, 3, body);
        limb(1.5f * c, 6.f * c, aim ? armSw : -armSw, 3, body);
        // head and glowing eyes
        V3 head = e.p + Ry * V3(0, 6.7f * c, 0);
        fn(head, c * 1.2f, qy, light[0], light[1], light[2], false);
        uint8_t er = 255, eg = 40, eb = 30;
        if (T.kind == EK_SHOOTER) { er = 255; eg = 150; eb = 30; }
        if (T.kind == EK_REPAIRER) { er = 80; eg = 220; eb = 255; }
        bool blink = T.kind == EK_BOMBER && std::fmod(e.walk * 0.5f, 1.f) < 0.5f;
        if (!blink)
            for (int s = -1; s <= 1; s += 2) fn(head + Ry * V3(s * 0.28f * c, 0.1f * c, 0.6f * c), c * 0.3f, qy, er, eg, eb, true);
        if (T.kind == EK_BOMBER)  // the charge on its back
            fn(e.p + Ry * V3(0, 4.8f * c, -0.9f * c), c * 1.1f, qy, 200, blink ? 60 : 200, 40, blink);
        if (T.kind == EK_SHOOTER)  // the gun
            fn(e.p + Ry * V3(1.5f * c, 6.f * c - 0.3f * c, 2.6f * c), c * 0.5f, qy, 40, 40, 44, false);
    }
}

// ---------------------------------------------------------------- the player's health
bool playerDead() { return P.deadT > 0; }

void playerHurt(float dmg, const char* cause, V3 from) {
    if (!S.playerDamage || P.deadT > 0 || dmg <= 0) return;
    P.hp -= dmg;
    P.sinceHurt = 0;
    g_hurtFlash = std::min(1.f, g_hurtFlash + dmg / 35.f + 0.15f);
    play2D(SND_THUNK, std::min(1.f, 0.3f + dmg / 40.f), 0.6f + frnd() * 0.1f);
    if (P.vehicle < 0) {
        V3 d = P.p - from;
        d.y = 0;
        float l = length(d);
        if (l > 0.1f) P.v += d / l * std::min(60.f, dmg * 3.f) + V3(0, std::min(20.f, dmg), 0);
    }
    if (P.hp <= 0) {
        P.hp = 0;
        P.deadT = 4.f;
        s_cause = cause ? cause : "";
        g_deathCause = s_cause.c_str();
        char b[160];
        snprintf(b, sizeof(b), "You died (%s)", g_deathCause);
        message(b);
        scriptsOnPlayerDeath(g_deathCause);
    }
}

void playerHealthUpdate(float dt) {
    g_hurtFlash = std::max(0.f, g_hurtFlash - dt * 1.5f);
    if (!S.playerDamage) {
        P.hp = PLAYER_MAX_HP;
        P.deadT = 0;
        return;
    }
    if (P.deadT > 0) {
        P.deadT -= dt;
        if (P.deadT <= 0) {  // respawn at the level's spawn point
            P.deadT = 0;
            P.p = W->playerSpawn;
            P.v = V3(0, 0, 0);
            P.hp = PLAYER_MAX_HP;
            P.sinceHurt = 10.f;
            message("Respawned");
        }
        return;
    }
    P.sinceHurt += dt;
    if (P.sinceHurt > 5.f) P.hp = std::min(PLAYER_MAX_HP, P.hp + 7.f * dt);
    s_fireT -= dt;
    if (s_fireT <= 0 && P.vehicle < 0) {
        s_fireT = 0.2f;
        if (heatNear(P.p, PHW * 0.5f, PH * 0.8f) || liquidBurningNear(P.p + V3(0, 1, 0), 3.f)) playerHurt(2.6f, "Fire", P.p + V3(0, 0, 0.01f));
    }
}
