// Player movement, swimming, driving, tools, projectiles, level objects and weather.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "game.h"
#include "audio.h"
#include "enemy.h"

Player P;
Settings S;
Env E;
int g_state = GS_MENU;
int g_menuPage = 0;
std::vector<Proj> g_projs;
std::vector<Charge> g_charges;
float g_cooldown = 0, g_flash = 0, g_toolKick = 0, g_fps = 0, g_msgT = 0, g_timeScale = 1.f;
V3 g_flashPos;
bool g_showHelp = true;
char g_msg[160] = "";
int g_grabId = 0, g_handId = 0, g_groundBodyId = 0;
bool g_beamOn = false;
V3 g_beamEnd;
bool g_plankStarted = false;
V3 g_plankA;
int g_plankMat = 0;
int g_ropeStage = 0;
V3 g_ropeA;
int g_ropeBody = 0;
int g_spawnKind = 0;
const char* PLANK_NAMES[3] = {"Wooden plank", "Steel beam", "Concrete beam"};
static const uint8_t PLANK_MATS[3] = {M_WOOD, M_METAL, M_CONCRETE};
const char* SPAWN_NAMES[5] = {"Wooden crate", "Steel barrel", "Concrete block", "Explosive barrel", "Rubber ball"};

int g_hotbar[10] = {T_HAMMER, T_RIFLE, T_SHOTGUN, T_ROCKET, T_BOMB, T_C4, T_TORCH, T_FLAME, T_GRAB, T_PLANK};
int g_slot = 0;
int curTool() { return g_hotbar[g_slot]; }
float g_toolFuel = 1.f;
float g_throwCharge = -1.f;
// bullets fly as projectiles: gravity, air drag; damage and push fall with the remaining energy
static void fireBullet(V3 from, V3 dir, float speed, float dmg, int power, float imp, int pierce, int kind) {
    Proj pr;
    pr.p = from;
    pr.v = dir * speed + P.v;
    pr.v0 = speed;
    pr.fuse = 3.f;
    pr.type = 7;
    pr.rad = 0.15f;
    pr.dmg = dmg;
    pr.power = power;
    pr.imp = imp;
    pr.pierce = pierce;
    pr.kind = kind;
    g_projs.push_back(pr);
}
// the gas station pumps (refuel vehicles and the fuel tools)
bool nearFuelPump(V3 p) {
    for (auto& f : W->fuelPumps)
        if (std::fabs(p.x - f.x) < 40.f && std::fabs(p.z - f.z) < 22.f && p.y < f.y + 30.f) return true;
    return false;
}
int g_levelGen = 0;

const char* CATEGORY_NAMES[NCATEGORIES] = {"WEAPONS", "EXPLOSIVES", "TOOLS", "PHYSICS", "BUILDING", "CIRCUITS"};
float g_canLiters = 20.f, g_bucketLiters = 10.f;
const ToolInfo TOOLS[T_COUNT] = {
    {"Sledgehammer", "Smashes soft materials up close (wood, glass, plaster, brick)", 2,
     {"..####..", "..####..", "..####..", "...##...", "...##...", "...##...", "...##...", "...##..."}},
    {"Rifle", "Precise shots, chips even concrete", 0,
     {"........", "........", "#######.", "########", "..##....", "..#.....", "........", "........"}},
    {"Shotgun", "Wide spread of pellets", 0,
     {"........", "########", "########", "########", "...##...", "...#....", "........", "........"}},
    {"Rocket launcher", "Explodes on impact", 0,
     {"........", "......#.", "########", "########", "......#.", "..##....", "..#.....", "........"}},
    {"Pipe bomb", "Thrown, bounces, explodes after 2.5 s (breaks metal)", 1,
     {"....##..", "...#....", "..####..", ".######.", ".######.", ".######.", "..####..", "........"}},
    {"C4", "LMB - stick a charge (walls or objects), RMB - detonate all", 1,
     {"........", "#######.", "#.#.#.##", "#######.", "#.#.#.#.", "#######.", "........", "........"}},
    {"Blowtorch", "Hold LMB: slowly cuts ANY material up close and sets wood on fire", 2,
     {"......##", ".....#.#", "....##..", "...##...", "..##....", ".##.....", "##......", "#......."}},
    {"Laser cutter", "Hold LMB: long-range thin cut through anything", 2,
     {"........", "........", "#####...", "######.#", "#####...", ".##.....", "........", "........"}},
    {"Flamethrower", "Hold LMB: sets wood, leaves and furniture on fire", 2,
     {".....#.#", "#####.#.", "######.#", "#####.#.", ".##.....", ".#......", "........", "........"}},
    {"Extinguisher", "Hold LMB: puts out fires", 2,
     {"...##...", "..####..", "..#..#..", "..####..", "..####..", "..####..", "..####..", "..####.."}},
    {"Grab gun", "Hold LMB to carry loose objects (up to 900 kg), RMB - throw, wheel - distance", 3,
     {"#......#", "##....##", ".##..##.", "..####..", "...##...", "...##...", "...##...", "...##..."}},
    {"Impulse cannon", "Shockwave that shoves objects and debris", 3,
     {"..#..#..", ".#..#..#", "#..#..#.", "#..#..#.", "#..#..#.", ".#..#..#", "..#..#..", "........"}},
    {"Beam builder", "LMB start, LMB end: builds a plank / beam. RMB - change material / cancel", 4,
     {"........", "........", "########", "#.#.#.##", "########", "........", "........", "........"}},
    {"Rope", "LMB on two points to tie them (one must be loose). RMB on object - cut its ropes", 4,
     {"##......", "#.#.....", "...#....", "....#...", ".....#..", "......#.", ".......#", "......##"}},
    {"Spawner", "LMB - place an object, RMB - choose: crate, barrel, block, explosive barrel, ball", 4,
     {"########", "#.####.#", "##.##.##", "###..###", "###..###", "##.##.##", "#.####.#", "########"}},
    {"Submachine gun", "Hold LMB: very fast, inaccurate bullets", 0,
     {"........", ".######.", "########", "..#.##..", "..#.#...", "....#...", "........", "........"}},
    {"Sniper rifle", "Powerful shot that pierces through several walls", 0,
     {"...##...", "........", "########", "########", "...#....", "..#.....", "........", "........"}},
    {"Grenade launcher", "Lobbed grenades that explode on impact", 1,
     {"........", ".#####..", "########", "########", ".#####..", "..#.....", "..#.....", "........"}},
    {"Railgun", "Charged beam: drills a tunnel through everything that is not hard-armoured", 0,
     {"........", "#######.", "#.#.#.##", "########", "#.#.#.##", "#######.", "..#.....", "........"}},
    {"Molotov", "Thrown bottle: sets a large area on fire", 1,
     {"...#....", "...##...", "...##...", "..####..", ".######.", ".######.", ".######.", "..####.."}},
    {"Air strike", "LMB marks a target: a few seconds later bombs rain from the sky", 1,
     {"...##...", "..####..", "...##...", "#..##..#", "########", "...##...", "..#..#..", ".#....#."}},
    {"Circuit eraser", "Hold LMB: removes wires, levers, buttons and lamps", 5,
     {"#.......", "#..##...", "####.#..", "...#..#.", "...#..##", "...#....", "..###...", "..#.#..."}},
    {"Mod tool", "Tools added by Lua mods: RMB - choose, LMB - use", 4,
     {"..####..", ".#....#.", "#..##..#", "#.#..#.#", "#.#..#.#", "#..##..#", ".#....#.", "..####.."}},
    {"Fuel can", "Hold LMB: pour petrol (on the ground or into a vehicle). RMB: fill up at a pump / scoop a puddle", 2,
     {"..###...", ".#...#..", "########", "#.#....#", "#..#...#", "#...#..#", "#....#.#", "########"}},
    {"Water bucket", "Hold LMB: pour water (puts out fire). RMB: fill it in a lake or a puddle", 2,
     {"........", "########", "#......#", ".#....#.", ".######.", ".######.", "..####..", "........"}},
    {"Wire", "Hold LMB: draw a wire over blocks. RMB: remove. Powered wire glows", 5,
     {"........", "##......", "..#.....", "...###..", "......#.", ".......#", "........", "........"}},
    {"Lever", "LMB: place a lever (stays on / off). E: switch it. RMB: remove", 5,
     {"......#.", ".....#..", "....#...", "...#....", "..####..", ".######.", ".######.", "........"}},
    {"Button", "LMB: place a button (powers for 1 s). E: press it. RMB: remove", 5,
     {"........", "........", "..####..", ".######.", ".######.", "########", "########", "........"}},
    {"Lamp", "LMB: place a lamp - it lights up when powered. RMB: remove", 5,
     {"..####..", ".######.", ".######.", ".######.", "..####..", "...##...", "..####..", "........"}},
};

static V3 g_grabLocal, g_handLocal;
static float g_grabDist = 0, g_handDist = 0;
static const float HAND_MAX_MASS = 80.f;
const float PLAYER_MASS = 80.f;
const float PUSH_MAX_MASS = 600.f;

struct Barrel {
    int id, count;
    V3 last;
    float fuse;
};
static std::vector<Barrel> g_barrels;

// Mouse wheel: move a held object closer / further, otherwise scroll the hotbar.
void adjustHoldDistance(int wheel) {
    if (g_grabId) g_grabDist = std::max(8.f, std::min(90.f, g_grabDist - wheel * 5.f));
    else if (g_handId) g_handDist = std::max(8.f, std::min(22.f, g_handDist - wheel * 2.f));
    else if (P.vehicle < 0) g_slot = ((g_slot + wheel) % 10 + 10) % 10;
}

void message(const char* s) {
    snprintf(g_msg, sizeof(g_msg), "%s", s);
    g_msgT = 2.5f;
}

V3 camForward() { return V3(std::sin(P.yaw) * std::cos(P.pitch), std::sin(P.pitch), -std::cos(P.yaw) * std::cos(P.pitch)); }
V3 eyePos() { return P.p + V3(0, PEYE, 0); }

static std::vector<int> g_doorIds;  // door bodies (they creak when they swing)
// ---------------------------------------------------------------- environment / weather
Bolt g_bolt;
static float topSolidY(int x, int z) {
    for (int y = WY - 1; y > 0; y--)
        if (W->get(x, y, z)) return (float)y + 1.f;
    return 0.f;
}
// a bolt hits the highest of a few random spots around the player: blast, fire, thunder
static void lightningStrike() {
    V3 best(0, -1, 0);
    for (int k = 0; k < 10; k++) {
        float a = frnd() * 6.2832f, r = 40.f + frnd() * 220.f;
        int x = (int)(P.p.x + std::cos(a) * r), z = (int)(P.p.z + std::sin(a) * r);
        if (!World::inside(x, 1, z)) continue;
        float y = topSolidY(x, z);
        if (y > best.y) best = V3(x + 0.5f, y, z + 0.5f);
    }
    if (best.y < 0) return;
    g_bolt.a = best + V3(frnd2() * 40.f, 260.f, frnd2() * 40.f);
    g_bolt.b = best;
    g_bolt.t = 0.35f;
    g_bolt.seed = (uint32_t)(frnd() * 1e9f);
    destroySphere(best - V3(0, 1.f, 0), 2.6f, 4, 40, 30.f);
    igniteSphere(best - V3(0, 1.f, 0), 3.5f, 0.6f);
    for (int k = 0; k < 14; k++)
        spawnEffect(best + V3(frnd2() * 2, frnd() * 2, frnd2() * 2), V3(frnd2() * 40, 20 + frnd() * 40, frnd2() * 40), 0.25f, 0.5f, 200, 220, 255, 3);
    g_flash = std::max(g_flash, 1.f);
    g_flashPos = best + V3(0, 6, 0);
    float d = length(best - P.p);
    playAt(SND_EXPLODE, best, 1.2f, 1.4f);
    play2D(SND_THUNDER, std::min(1.f, 1.3f - d / 400.f), 0.9f + frnd() * 0.2f);
    if (d < 60.f) g_shake = std::max(g_shake, 0.6f * (1.f - d / 60.f));
}
// strong wind tears loose roof tiles, glass, leaves and planks off exposed surfaces and pushes
// light objects around; hurricanes also wake sleeping objects so the wind can move them
static void weatherDamage(float dt, int w) {
    float ws = length(E.wind);
    if (ws < 120.f) return;
    float k = (ws - 120.f) / 300.f;  // 0 at a strong storm .. 1 in a hurricane
    static float wakeT = 0;
    wakeT -= dt;
    if (wakeT <= 0) {
        wakeT = 0.5f;
        for (auto& bp : g_bodies)
            if (bp->asleep && !bp->dead && bp->mass < 1500.f + 9000.f * k && length(bp->pos - P.p) < 220.f) wakeBody(*bp);
    }
    V3 wd = E.wind / ws;
    int tries = (int)(dt * 120.f * k) + (frnd() < dt * 120.f * k - (int)(dt * 120.f * k) ? 1 : 0);
    for (int t = 0; t < tries; t++) {
        float a = frnd() * 6.2832f, r = frnd() * 180.f;
        int x = (int)(P.p.x + std::cos(a) * r), z = (int)(P.p.z + std::sin(a) * r);
        if (!World::inside(x, 1, z)) continue;
        int y = (int)topSolidY(x, z) - 1;
        if (y <= GROUND) continue;
        // step against the wind until an exposed face is found
        int ux = (int)std::round(-wd.x), uz = (int)std::round(-wd.z);
        uint8_t m = W->get(x, y, z);
        if (W->get(x + ux, y, z + uz) && W->get(x, y + 1, z)) continue;
        uint8_t bm = baseMat(m);
        bool weak = bm == M_LEAVES || bm == M_ROOF || bm == M_GLASS || bm == M_FABRIC || bm == M_PLASTIC || bm == M_CHAR || (bm == M_WOOD && frnd() < 0.3f);
        if (!weak) continue;
        float rr = frnd() < 0.08f ? 2.4f : 1.2f;
        destroySphere(V3(x + 0.5f, y + 0.5f, z + 0.5f), rr, 2, 10, 6.f);
    }
    // the player leans into the wind
    if (P.vehicle < 0 && !P.fly) P.v += E.wind * (0.00045f * ws * dt) * (P.ground ? 0.5f : 1.f);
}

void updateEnvironment(float dt) {
    if (S.timeFlows) S.timeOfDay = std::fmod(S.timeOfDay + dt * 24.f / 600.f, 24.f);  // a day lasts 10 minutes
    static const float CLOUDS[WE_COUNT] = {0.3f, 0.75f, 0.92f, 1.f, 0.6f, 1.f};
    static const float SUNMUL[WE_COUNT] = {1.f, 0.55f, 0.32f, 0.22f, 0.45f, 0.14f};
    static const float RAIN[WE_COUNT] = {0.f, 0.f, 0.65f, 1.f, 0.f, 1.25f};
    static const float WIND[WE_COUNT] = {15.f, 40.f, 60.f, 150.f, 5.f, 420.f};  // voxels/s (420 = 42 m/s)
    int w = S.weather;
    E.clouds += (CLOUDS[w] - E.clouds) * std::min(1.f, dt * 0.8f);
    E.rain += (RAIN[w] - E.rain) * std::min(1.f, dt * 0.8f);
    float sunMul = SUNMUL[w];
    float a = (S.timeOfDay - 6.f) / 12.f * 3.14159265f;
    V3 sun = normalize(V3(-std::cos(a), std::sin(a) * 0.95f, 0.38f));
    auto sstep = [](float e0, float e1, float x) {
        float t = std::min(1.f, std::max(0.f, (x - e0) / (e1 - e0)));
        return t * t * (3 - 2 * t);
    };
    float day = sstep(-0.12f, 0.15f, sun.y);
    E.night = 1.f - day;
    if (sun.y > -0.02f) {
        E.sunDir = V3(sun.x, std::max(sun.y, 0.06f), sun.z);
        E.sunDir = normalize(E.sunDir);
        float warm = sstep(0.f, 0.35f, sun.y);
        V3 c = V3(1.f, 0.55f, 0.3f) * (1.f - warm) + V3(1.f, 0.92f, 0.8f) * warm;
        E.sunCol = c * (3.f * sstep(-0.02f, 0.1f, sun.y) * sunMul);
    } else {
        V3 moon = normalize(V3(std::cos(a), -std::sin(a) * 0.9f, -0.3f));
        E.sunDir = normalize(V3(moon.x, std::max(moon.y, 0.08f), moon.z));
        E.sunCol = V3(0.35f, 0.45f, 0.75f) * (0.32f * sstep(0.02f, 0.2f, -sun.y) * (0.4f + 0.6f * sunMul));
    }
    float overcast = E.clouds;
    V3 dayAmb = V3(0.34f, 0.44f, 0.62f) * (1.f - overcast * 0.35f) + V3(0.4f, 0.4f, 0.42f) * (overcast * 0.35f);
    V3 nightAmb(0.022f, 0.03f, 0.06f);
    E.skyAmb = dayAmb * day + nightAmb * (1.f - day);
    E.fogDens = 0.0012f + S.fog * 0.006f + (w == WE_FOG ? 0.018f : 0.f) + E.rain * 0.0035f;
    // wind: slowly turning direction, gusts
    {
        static float dirA = 0.7f, gustT = 0, gust = 0;
        static float strength = 0;
        static double tt = 0;
        tt += dt;
        dirA += dt * (0.02f + 0.05f * std::sin((float)tt * 0.13f));
        gustT -= dt;
        if (gustT <= 0) {
            gust = 0.6f + frnd() * 0.8f;
            gustT = 1.5f + frnd() * 4.f;
        }
        float target = WIND[w] * (0.75f + 0.25f * gust);
        strength += (target - strength) * std::min(1.f, dt * 0.6f);
        E.wind = V3(std::cos(dirA), 0, std::sin(dirA)) * strength;
        g_wind = g_state == GS_PLAY ? E.wind : V3(0, 0, 0);
    }
    // lightning
    static float nextBolt = 5.f;
    E.lightning = std::max(0.f, E.lightning - dt * 5.f);
    g_bolt.t -= dt;
    if (w == WE_STORM || w == WE_HURRICANE) {
        nextBolt -= dt;
        if (nextBolt <= 0) {
            E.lightning = 1.f;
            nextBolt = w == WE_HURRICANE ? 2.f + frnd() * 5.f : 4.f + frnd() * 9.f;
            if (g_state == GS_PLAY && frnd() < 0.6f) lightningStrike();
            else play2D(SND_THUNDER, 0.7f + frnd() * 0.3f, 0.8f + frnd() * 0.4f);
        }
    }
    if (g_state == GS_PLAY) weatherDamage(dt, w);
}

// ---------------------------------------------------------------- explosions
static int g_toolSnd = -1;
static float g_toolSndT = 0;

// Per-frame sound state: listener, footsteps, loops (fire, vehicle, rain, wind, held tools).
void audioFrame(float dt) {
    audioSetMaster(S.volume);
    audioSetListener(g_cam.eye, g_cam.fwd);
    bool playing = g_state == GS_PLAY;
    g_toolSndT -= dt;
    setLoop(LC_TOOL, g_toolSnd, playing && g_toolSndT > 0 ? 0.45f : 0.f, g_toolSnd == SND_L_TORCH && curTool() == T_EXTING ? 0.6f : 1.f);
    // footsteps and landing
    static float stepAcc = 0, prevVy = 0;
    static bool prevGround = true;
    if (playing && P.vehicle < 0 && !P.fly) {
        float hs = length(V3(P.v.x, 0, P.v.z));
        if (P.ground && hs > 4.f) {
            stepAcc += hs * dt;
            if (stepAcc > 14.f) {
                stepAcc = 0;
                uint8_t gm = W->get((int)std::floor(P.p.x), (int)std::floor(P.p.y - 0.5f), (int)std::floor(P.p.z));
                int sc = soundClass(gm);
                if (sc == 2) play2D(SND_METAL, 0.05f, 1.8f + frnd() * 0.3f);
                else if (sc == 1) play2D(SND_WOOD, 0.12f, 1.3f + frnd() * 0.3f);
                play2D(SND_STEP, 0.25f, 0.8f + frnd() * 0.4f);
            }
        }
        if (P.ground && !prevGround && prevVy < -25.f) play2D(SND_LAND, std::min(0.8f, -prevVy / 120.f), 0.9f);
    }
    prevGround = P.ground;
    prevVy = P.v.y;
    // vehicle engine
    float vv = 0, vp = 1;
    int vid = SND_L_ENGINE;
    if (playing && P.vehicle >= 0) {
        Vehicle& v = g_vehicles[P.vehicle];
        if (v.type == VT_PLANE) {
            Body* b = findBody(v.bodyId);
            float spd = b ? length(b->v) : 0.f;
            vid = SND_L_PLANE;
            vv = 0.15f + 0.4f * v.engine;
            vp = 0.6f + v.engine * 0.5f + spd / 600.f;
        } else if (v.type == VT_HELI) {
            vid = SND_L_ROTOR;
            vv = 0.1f + 0.45f * v.engine;
            vp = 0.35f + v.engine * 0.25f + v.collective * 0.05f;
        } else if (v.type == VT_TANK || v.type == VT_TRUCK || v.type == VT_BUS) {
            vv = 0.45f;
            vp = 0.45f + std::min(0.9f, std::fabs(v.speed) / 150.f);
        } else {
            vv = 0.35f;
            vp = 0.7f + std::min(1.2f, std::fabs(v.speed) / 110.f);
        }
    }
    setLoop(LC_VEHICLE, vid, vv, vp);
    // swinging doors creak
    if (playing) {
        static float doorT = 0;
        doorT -= dt;
        if (doorT <= 0)
            for (int id : g_doorIds)
                if (Body* db = findBody(id))
                    if (!db->asleep && std::fabs(db->w.y) > 2.f && length(db->pos - g_cam.eye) < 120.f) {
                        playAt(SND_DOOR, db->pos, 0.5f, 0.9f + frnd() * 0.2f);
                        doorT = 1.2f;
                        break;
                    }
    }
    // fire nearby
    static V3 fpos[32];
    static float fstr[32];
    int nf = playing ? fireLights(fpos, fstr, 32) : 0;
    if (playing) nf += liquidLights(fpos + nf, fstr + nf, 32 - nf);
    float fv = 0;
    for (int i = 0; i < nf; i++) {
        float d = length(fpos[i] - g_cam.eye);
        fv += fstr[i] / (1.f + d * d / 900.f);
    }
    setLoop(LC_FIRE, SND_L_FIRE, std::min(0.8f, fv * 0.15f));
    // weather
    setLoop(LC_RAIN, SND_L_RAIN, playing ? E.rain * 0.35f : 0.f);
    float alt = std::max(0.f, g_cam.eye.y - GROUND) / 200.f;
    {
        float ws = length(E.wind);
        setLoop(LC_WIND, SND_L_WIND, playing ? std::min(0.9f, 0.06f + alt * 0.2f + ws / 500.f) : 0.f, 0.8f + std::min(0.6f, ws / 700.f));
    }
}

void explode(V3 c, float R, int power, float strength) {
    R *= tune("explosion.scale", 1.f);
    scriptsOnExplosion(c, R);
    if (R > 3.f) playAt(SND_DEBRIS, c, std::min(1.f, 0.3f + R / 15.f), 0.9f + frnd() * 0.2f);
    playAt(SND_EXPLODE, c, std::min(1.8f, 0.5f + R / 7.f), std::max(0.6f, std::min(1.25f, 1.3f - R * 0.025f)) * (0.93f + frnd() * 0.14f));
    destroySphere(c, R, power, 350, R * 4.f);
    enemiesExplosion(c, R);
    // the blast sets fire to what is around the crater (the crater itself is gone)
    igniteSphere(c, R * 1.4f, 0.32f);
    for (auto& v : g_vehicles) {
        if (v.dead) continue;
        Body* vb = findBody(v.bodyId);
        if (!vb) continue;
        float dv = length(vb->pos - c);
        if (dv < R * 2.f) vb->impactDamage += (1.f - dv / (R * 2.f)) * R * 9.f;
    }
    for (int i = 0; i < 40; i++) {
        V3 d = randDir();
        float sp = (0.3f + frnd()) * R * 4.f;
        uint8_t g = (uint8_t)(110 + frnd() * 120);
        spawnEffect(c + d * frnd() * R * 0.4f, d * sp, 0.3f + frnd() * 0.5f, 2.f + frnd() * R * 0.35f, 255, g, (uint8_t)(g / 5), 2);
    }
    for (int i = 0; i < 45; i++) {
        V3 d = randDir();
        uint8_t gcol = (uint8_t)(70 + frnd() * 60);
        spawnEffect(c + d * frnd() * R * 0.8f, d * (frnd() * R * 1.6f) + V3(0, 4 + frnd() * 8, 0), 3.f + frnd() * 4.f, 2.5f + frnd() * R * 0.35f,
                    gcol, (uint8_t)(gcol - 4), (uint8_t)(gcol - 10), 1);
    }
    for (int i = 0; i < 30; i++) {
        V3 d = randDir();
        spawnEffect(c, d * (40.f + frnd() * R * 8.f) + V3(0, 15, 0), 0.4f + frnd() * 0.8f, 0.3f, 255, (uint8_t)(150 + frnd() * 90), 60, 3);
    }
    float wl = W->waterAt(c.x, c.z);
    if (wl > 0 && c.y < wl + R)  // water column
        for (int i = 0; i < 60; i++)
            spawnEffect(V3(c.x, wl, c.z) + randDir() * R * 0.5f, V3(frnd2() * 20, 30 + frnd() * 60, frnd2() * 20), 1.f + frnd(), 0.5f, 210, 230, 245, 4);
    g_flash = 1.f;
    g_flashPos = c;
    V3 d = P.p + V3(0, PH * 0.5f, 0) - c;
    float dl = length(d);
    if (dl < R * 3.f && P.vehicle < 0) {
        float k = 1.f - dl / (R * 3.f);
        P.v += normalize(d) * (k * 110.f) + V3(0, k * 30.f, 0);
        g_shake = std::max(g_shake, k * 1.5f);
    }
    g_shake = std::max(g_shake, 0.35f);
    applyExplosionImpulse(c, R, strength);
    for (auto& pr : g_projs)
        if (!pr.dead && pr.type == 1 && length(pr.p - c) < R * 1.2f) pr.fuse = std::min(pr.fuse, 0.08f);
    for (auto& ch : g_charges)
        if (!ch.dead && length(ch.p - c) < R * 1.2f && (!ch.armed || ch.fuse > 0.1f)) {
            ch.armed = true;
            ch.fuse = 0.1f;
        }
    for (auto& b : g_barrels)
        if (b.fuse > 0.25f && length(b.last - c) < R * 2.f) b.fuse = 0.15f + frnd() * 0.15f;
}

// ---------------------------------------------------------------- spawning
static void spawnProp(int kind, V3 center) {
    std::vector<VoxRec> v;
    auto add = [&](int x, int y, int z, uint8_t m, int pal) { v.push_back(VoxRec{x, y, z, m, makeShade(pal, 28 + (int)(hash3(x, y, z) % 8))}); };
    int S0 = 0;
    switch (kind) {
        case 0:  // crate: planks with a hollow inside
            S0 = 8;
            for (int y = 0; y < S0; y++)
                for (int z = 0; z < S0; z++)
                    for (int x = 0; x < S0; x++) {
                        int edges = (x == 0 || x == S0 - 1) + (y == 0 || y == S0 - 1) + (z == 0 || z == S0 - 1);
                        if (edges >= 1) add(x, y, z, M_WOOD, edges >= 2 ? 3 : (x + y) % 3);
                    }
            break;
        case 1:
        case 3: {  // barrels
            S0 = 7;
            for (int y = 0; y < 10; y++)
                for (int z = 0; z < S0; z++)
                    for (int x = 0; x < S0; x++) {
                        float dx = x - 3.f, dz = z - 3.f, r = std::sqrt(dx * dx + dz * dz);
                        if (r > 3.6f) continue;
                        if (r < 2.4f && y > 0 && y < 9) continue;
                        if (kind == 3) add(x, y, z, M_METAL, (y == 3 || y == 6) ? 2 : 3);
                        else add(x, y, z, M_METAL, (y == 3 || y == 6) ? 1 : 0);
                    }
            break;
        }
        case 2:
            S0 = 6;
            for (int y = 0; y < S0; y++)
                for (int z = 0; z < S0; z++)
                    for (int x = 0; x < S0; x++) add(x, y, z, M_CONCRETE, 0);
            break;
        default:
            S0 = 8;
            for (int y = 0; y < S0; y++)
                for (int z = 0; z < S0; z++)
                    for (int x = 0; x < S0; x++) {
                        float dx = x - 3.5f, dy = y - 3.5f, dz = z - 3.5f, r = std::sqrt(dx * dx + dy * dy + dz * dz);
                        if (r <= 4.f && r > 2.2f) add(x, y, z, M_RUBBER, (x + y + z) % 2);
                    }
            break;
    }
    Body* b = spawnBody(v, center - V3(S0 * 0.5f, S0 * 0.5f, S0 * 0.5f), Quat());
    if (b && kind == 3) g_barrels.push_back(Barrel{b->id, b->count, b->pos, 99.f});
}

static void spawnLevelObjects() {
    // hinged doors
    g_doorIds.clear();
    for (auto& d : W->doors) {
        std::vector<VoxRec> v;
        for (int y = 0; y < 19; y++)
            for (int x = 0; x < 8; x++) v.push_back(VoxRec{x, y, 0, M_WOOD, makeShade((x / 3) % 3, 28 + (int)(hash3(x, y, 5) % 8))});
        v.push_back(VoxRec{6, 9, -1, M_METAL, SHADE_DEF});  // knob
        V3 origin((float)d.x + 1, (float)d.y + 1, (float)d.z);
        Body* b = spawnBody(v, origin, Quat());
        if (!b) continue;
        g_doorIds.push_back(b->id);
        for (float hy : {3.5f, 16.5f}) {
            V3 p((float)d.x + 1.05f, (float)d.y + 1 + hy, (float)d.z + 0.5f);
            addJoint(J_BALL, b->id, p, 0, p, 3e6f);
        }
    }
    // ceiling lamps on cords
    for (V3 h : W->hangLamps) {
        std::vector<VoxRec> v;
        for (int z = 0; z < 3; z++)
            for (int x = 0; x < 3; x++) v.push_back(VoxRec{x, 1, z, M_METAL, makeShade(1, 32)});
        v.push_back(VoxRec{1, 0, 1, M_LAMP, SHADE_DEF});
        V3 origin = h + V3(-1.5f, -10.f, -1.5f);
        Body* b = spawnBody(v, origin, Quat());
        if (b) addJoint(J_ROPE, b->id, origin + V3(1.5f, 1.9f, 1.5f), 0, h + V3(0, 0.1f, 0), 2e5f, 8.f);
    }
    for (auto& c : W->cars) spawnVehicle(c.p, c.yaw, c.type);
}

bool g_testRandom = false;  // tests: --wsize builds a random world instead of the city
void resetGame() {
    { extern void memLog(const char*); memLog("reset start"); }
    physReset();
    vehiclesReset();
    g_projs.clear();
    g_charges.clear();
    g_barrels.clear();
    g_grabId = g_handId = g_groundBodyId = 0;
    g_plankStarted = false;
    g_ropeStage = 0;
    if (g_modMapPath[0]) {  // a mod's map
        if (!loadMap(g_modMapPath)) message("Mod map could not be loaded");
    } else if (g_curSlot >= 0) {  // the current world: its saved state, or generated the first time
        std::string mp = worldMapPath(g_curSlot);
        char magic[4] = {};
        if (FILE* f = fopen(mp.c_str(), "rb")) {
            if (fread(magic, 4, 1, f) != 1) magic[0] = 0;
            fclose(f);
        }
        if (!loadMap(mp.c_str())) worldGenerate(g_curSlot);
        else if (!memcmp(magic, "VXM1", 4)) {  // an imported map in the old format: store it compressed
            saveMap(mp.c_str());
            worldsScan();
        }
    } else if (g_testRandom || WX < 1536 || WZ < 1024) {  // the classic city needs the large size
        W->generateRandom(4242);
    } else {
        W->generate(1337);
    }
    g_levelGen++;
    physReset();
    { extern void memLog(const char*); memLog("generated"); }
    {
        CreateDirectoryA("worlds", nullptr);
        std::string cal = g_curSlot >= 0 && !g_modMapPath[0] ? worldMapPath(g_curSlot) : std::string("worlds\\other.vxm");
        cal.replace(cal.size() - 4, 4, ".cal");
        structCalibrate(cal.c_str());  // cached: a restart does not redo the analysis of the whole level
    }
    { extern void memLog(const char*); memLog("calibrated"); }
    spawnLevelObjects();
    { extern void memLog(const char*); memLog("spawned"); }
    P = Player();
    P.p = W->playerSpawn;
    P.pitch = 0.05f;
    powerReset();
    enemiesReset();
    scriptsOnReset();
}

// ---------------------------------------------------------------- player physics
static bool boxHits(V3 mn, V3 mx, Body** hitBody = nullptr) {
    if (hitBody) *hitBody = nullptr;
    int x0 = (int)std::floor(mn.x), x1 = (int)std::floor(mx.x - 1e-4f);
    int y0 = (int)std::floor(mn.y), y1 = (int)std::floor(mx.y - 1e-4f);
    int z0 = (int)std::floor(mn.z), z1 = (int)std::floor(mx.z - 1e-4f);
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++)
                if (W->get(x, y, z)) return true;
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead || b.aabbMin.x > mx.x || b.aabbMax.x < mn.x || b.aabbMin.y > mx.y || b.aabbMax.y < mn.y || b.aabbMin.z > mx.z ||
            b.aabbMax.z < mn.z)
            continue;
        for (int y = y0; y <= y1; y++)
            for (int z = z0; z <= z1; z++)
                for (int x = x0; x <= x1; x++) {
                    V3 g = b.toGrid(V3(x + .5f, y + .5f, z + .5f));
                    if (b.get((int)std::floor(g.x), (int)std::floor(g.y), (int)std::floor(g.z))) {
                        if (hitBody) *hitBody = &b;
                        return true;
                    }
                }
    }
    return false;
}
static bool playerHits(V3 p, Body** hitBody = nullptr) {
    return boxHits(V3(p.x - PHW, p.y, p.z - PHW), V3(p.x + PHW, p.y + PH, p.z + PHW), hitBody);
}
bool cellBlockedByPlayer(int x, int y, int z) {
    if (P.vehicle >= 0) return false;
    return x + 1 > P.p.x - PHW && x < P.p.x + PHW && y + 1 > P.p.y && y < P.p.y + PH && z + 1 > P.p.z - PHW && z < P.p.z + PHW;
}

// Walking into a light loose object shoves it (momentum exchange with the player's 80 kg).
static void pushBody(Body& b, int axis, float sign) {
    V3 dir(0, 0, 0);
    dir[axis] = sign;
    V3 c = P.p + V3(0, PH * 0.3f, 0) + dir * PHW;
    V3 cp(std::fmin(std::fmax(c.x, b.aabbMin.x), b.aabbMax.x), std::fmin(std::fmax(c.y, b.aabbMin.y), b.aabbMax.y),
          std::fmin(std::fmax(c.z, b.aabbMin.z), b.aabbMax.z));
    float rel = P.v[axis] * sign - dot(b.velAt(cp), dir);
    if (rel <= 0) return;
    float mEff = PLAYER_MASS * b.mass / (PLAYER_MASS + b.mass);
    wakeBody(b);
    applyImpulseAt(b, dir * (rel * mEff * 1.15f), cp);
}

static bool moveAxis(int axis, float amt, bool allowStep) {
    int steps = std::max(1, (int)std::ceil(std::fabs(amt) / 0.4f));
    float s = amt / steps;
    for (int i = 0; i < steps; i++) {
        V3 np = P.p;
        np[axis] += s;
        Body* hb = nullptr;
        if (!playerHits(np, &hb)) {
            P.p = np;
            continue;
        }
        if (hb && axis != 1 && hb->mass <= PUSH_MAX_MASS) {
            pushBody(*hb, axis, s > 0 ? 1.f : -1.f);
            return true;
        }
        if (allowStep) {
            bool ok = false;
            for (int h = 1; h <= 5; h++) {
                V3 up = P.p; up.y += h;
                V3 sp = np; sp.y += h;
                if (!playerHits(up) && !playerHits(sp)) {
                    P.p = sp;
                    ok = true;
                    break;
                }
            }
            if (ok) continue;
        }
        return true;
    }
    return false;
}

static int nearestVehicle(float maxDist) {
    int best = -1;
    float bd = maxDist;
    for (size_t i = 0; i < g_vehicles.size(); i++) {
        if (g_vehicles[i].dead) continue;
        Body* b = findBody(g_vehicles[i].bodyId);
        if (!b) continue;
        float d = length(b->pos - (P.p + V3(0, PH * 0.5f, 0)));
        if (d < bd) { bd = d; best = (int)i; }
    }
    return best;
}

static bool s_eConsumed = false;  // E already used this frame (getting out must not re-enter)

static void exitVehicle() {
    s_eConsumed = true;
    Vehicle& v = g_vehicles[P.vehicle];
    v.driven = false;
    v.engine = 0;
    v.pitchIn = v.rollIn = v.yawIn = 0;
    v.aimOn = false;
    v.throttle = 0;
    v.brake = 1;
    v.handbrake = true;
    Body* b = findBody(v.bodyId);
    P.vehicle = -1;
    P.v = V3();
    if (!b) return;
    V3 right = b->R * V3(1, 0, 0);
    float base = v.type == VT_PLANE ? 6.f : (v.type == VT_TRUCK || v.type == VT_BUS || v.type == VT_TANK) ? 15.f : 10.f;
    if (v.type == VT_PLANE) right = b->R * V3(0, 0, 1);  // step out in front of / behind the wing
    for (int k = 0; k < 16; k++) {
        V3 side = (k % 2 ? right : right * -1.f) * (base + (k / 2) * 3.f);
        V3 p = V3(b->pos.x, b->aabbMin.y, b->pos.z) + side;
        p.y = std::max(p.y, (float)GROUND);
        for (int up = 0; up < 20; up++, p.y += 1.f)
            if (!playerHits(p)) {
                P.p = p;
                return;
            }
    }
    P.p = V3(b->pos.x, b->aabbMax.y + 1.f, b->pos.z);
}

void updatePlayer(float dt) {
    float sens = 0.0022f * S.sens;
    P.yaw += g_mdx * sens;
    P.pitch -= g_mdy * sens;
    P.pitch = std::max(-1.55f, std::min(1.55f, P.pitch));
    g_mdx = g_mdy = 0;
    if (P.deadT > 0) {  // dead: no control until the respawn
        if (P.vehicle >= 0) exitVehicle();
        P.v = V3(0, 0, 0);
        return;
    }

    // ---- driving
    if (P.vehicle >= 0) {
        Vehicle& v = g_vehicles[P.vehicle];
        Body* b = v.dead ? nullptr : findBody(v.bodyId);
        if (!b) {
            P.vehicle = -1;
            return;
        }
        if (v.type == VT_PLANE) {
            auto k = [](int vk) { return g_keys[vk] ? 1.f : 0.f; };
            float lever = std::max(k(VK_SHIFT), k(VK_UP)) - std::max(k(VK_CONTROL), k(VK_DOWN));
            v.engine = std::max(0.f, std::min(1.f, v.engine + lever * dt * 0.7f));
            if (v.fuel <= 0 || v.health <= 0) v.engine = std::max(0.f, v.engine - dt * 0.6f);
            bool onGround = v.grounded[0] || v.grounded[1] || v.grounded[2];
            v.pitchIn = k('S') - k('W');
            v.rollIn = k('A') - k('D');
            v.yawIn = (k(VK_LEFT) - k(VK_RIGHT)) + (onGround ? v.rollIn : 0.f);
            v.yawIn = std::max(-1.f, std::min(1.f, v.yawIn));
            v.steer += (v.yawIn * 0.45f / (1.f + std::fabs(v.speed) / 60.f) - v.steer) * std::min(1.f, dt * 6.f);
            v.handbrake = g_keys[VK_SPACE];
            v.aimDir = camForward();
            v.aimOn = true;
            v.driven = true;
            wakeBody(*b);
            P.p = b->pos - V3(0, 4, 0);
            P.v = b->v;
            if (pressed('E')) exitVehicle();
            return;
        }
        if (v.type == VT_HELI) {
            auto k = [](int vk) { return g_keys[vk] ? 1.f : 0.f; };
            v.collective = std::max(k(VK_SHIFT), k(VK_SPACE)) - k(VK_CONTROL);
            v.pitchIn = k('S') - k('W');
            v.rollIn = k('A') - k('D');
            v.yawIn = k(VK_LEFT) - k(VK_RIGHT);
            v.yawIn = std::max(-1.f, std::min(1.f, v.yawIn));
            v.throttle = 0;
            v.brake = 1;
            v.aimDir = camForward();
            v.aimOn = true;
            v.driven = true;
            wakeBody(*b);
            P.p = b->pos - V3(0, 4, 0);
            P.v = b->v;
            if (pressed('E')) exitVehicle();
            return;
        }
        if (v.type == VT_TANK) {  // the turret turns to where the camera looks; LMB fires along the gun
            v.gunCooldown -= dt;
            V3 lf = mulT(b->R, g_cam.fwd);
            float wantYaw = std::atan2(lf.x, lf.z);
            float wantPitch = std::max(-0.12f, std::min(0.4f, std::atan2(lf.y + 0.04f, std::sqrt(lf.x * lf.x + lf.z * lf.z))));
            float dy = std::remainder(wantYaw - v.turretYaw, 6.2831853f);
            float step = 1.7f * dt;  // traverse speed (rad/s)
            v.turretYaw = std::remainder(v.turretYaw + std::max(-step, std::min(step, dy)), 6.2831853f);
            v.gunPitch += std::max(-0.9f * dt, std::min(0.9f * dt, wantPitch - v.gunPitch));
            if (g_lmb && v.gunCooldown <= 0 && g_captured) {
                v.gunCooldown = 1.4f;
                V3 breech = turretWorld(v, *b, V3(0.f, GUN_TRUNNION_Y, GUN_TRUNNION_Z), true);
                V3 muzzle = turretWorld(v, *b, V3(0.f, GUN_TRUNNION_Y, 31.f), true);
                V3 aim = normalize(muzzle - breech);
                Proj pr;
                pr.p = muzzle + aim * 2.f;
                pr.v = aim * 320.f + b->v;
                pr.fuse = 4.f;
                pr.type = 4;
                g_projs.push_back(pr);
                applyImpulseAt(*b, aim * (-b->mass * 6.f), muzzle);
                g_shake = std::max(g_shake, 0.35f);
                g_flash = std::max(g_flash, 0.6f);
                g_flashPos = muzzle;
                playAt(SND_SHOTGUN, muzzle, 1.4f, 0.55f);
                for (int i = 0; i < 12; i++) spawnEffect(muzzle + aim * 2.f, (aim * 20.f + randDir() * 8.f), 1.2f + frnd(), 1.5f + frnd(), 170, 170, 165, 1);
            }
        }
        float thr = (g_keys['W'] ? 1.f : 0.f) - (g_keys['S'] ? 1.f : 0.f);
        if (v.health <= 0 || v.fuel <= 0) thr = 0;  // wrecked or out of fuel
        float st = (g_keys['A'] ? 1.f : 0.f) - (g_keys['D'] ? 1.f : 0.f);
        float maxSteer = 0.55f / (1.f + std::fabs(v.speed) / 160.f);
        v.throttle = thr * (g_keys[VK_SHIFT] ? 1.f : 0.8f);
        v.steer += (st * maxSteer - v.steer) * std::min(1.f, dt * 6.f);
        v.handbrake = g_keys[VK_SPACE];
        v.brake = 0;
        v.driven = true;
        if (std::fabs(thr) > 0 || std::fabs(v.steer) > 0.01f) wakeBody(*b);
        P.p = b->pos - V3(0, 4, 0);
        P.v = b->v;
        if (pressed('E')) exitVehicle();
        return;
    }

    V3 fwd(std::sin(P.yaw), 0, -std::cos(P.yaw));
    V3 right(std::cos(P.yaw), 0, std::sin(P.yaw));
    V3 wish(0, 0, 0);
    if (g_keys['W']) wish += fwd;
    if (g_keys['S']) wish -= fwd;
    if (g_keys['D']) wish += right;
    if (g_keys['A']) wish -= right;
    wish = normalize(wish);
    float speed = g_keys[VK_SHIFT] ? tune("player.run", 80.f) : tune("player.walk", 45.f);

    if (pressed('F')) P.fly = !P.fly;
    if (P.fly) {
        V3 f = camForward();
        V3 w(0, 0, 0);
        if (g_keys['W']) w += f;
        if (g_keys['S']) w -= f;
        if (g_keys['D']) w += right;
        if (g_keys['A']) w -= right;
        if (g_keys[VK_SPACE]) w += V3(0, 1, 0);
        if (g_keys[VK_CONTROL]) w -= V3(0, 1, 0);
        P.v = normalize(w) * (speed * 2.f);
        P.p += P.v * dt;
        P.p.x = std::max(PHW, std::min(W->sizeX - PHW, P.p.x));
        P.p.z = std::max(PHW, std::min(W->sizeZ - PHW, P.p.z));
        P.p.y = std::max(1.f, std::min(WY + 40.f, P.p.y));
        return;
    }
    Body* stuckIn = nullptr;
    if (playerHits(P.p, &stuckIn)) {
        if (stuckIn) {  // a moving object ran into the player: get shoved out of its way
            V3 away = P.p - stuckIn->pos;
            away.y = 0;
            away = normalize(away);
            if (length(away) < 0.5f) away = V3(1, 0, 0);
            P.p += away * 0.6f + V3(0, 0.3f, 0);
            P.v += stuckIn->v * 0.6f;
        } else {  // stuck inside settled debris: climb out
            P.p.y += 1.f;
            P.v.y = std::max(P.v.y, 0.f);
        }
        return;
    }
    if (g_groundBodyId) {  // ride on moving objects
        if (Body* gb = findBody(g_groundBodyId)) {
            V3 bv = gb->velAt(P.p);
            moveAxis(0, bv.x * dt, false);
            moveAxis(2, bv.z * dt, false);
        }
    }
    float wl = W->waterAt(P.p.x, P.p.z);
    P.swim = wl > 0 && P.p.y + 7.f < wl;
    if (P.swim) {
        float k = std::min(1.f, 3.f * dt);
        V3 f3 = camForward();
        V3 w3(0, 0, 0);
        if (g_keys['W']) w3 += f3;
        if (g_keys['S']) w3 -= f3;
        if (g_keys['D']) w3 += right;
        if (g_keys['A']) w3 -= right;
        w3 = normalize(w3) * 28.f;
        if (g_keys[VK_SPACE]) w3.y = 26.f;
        P.v += (w3 - P.v) * k;
        P.v.y -= GRAV * 0.08f * dt;
    } else {
        float accel = P.ground ? 10.f : 2.f;
        float k = std::min(1.f, accel * dt);
        P.v.x += (wish.x * speed - P.v.x) * k;
        P.v.z += (wish.z * speed - P.v.z) * k;
        P.v.y -= GRAV * dt;
        if (P.v.y < -300) P.v.y = -300;
        if (g_keys[VK_SPACE] && P.ground) P.v.y = tune("player.jump", 46.f);
    }
    bool wasAbove = wl > 0 && P.p.y > wl - 1.f;
    if (moveAxis(0, P.v.x * dt, P.ground || P.swim)) P.v.x = 0;
    if (moveAxis(2, P.v.z * dt, P.ground || P.swim)) P.v.z = 0;
    if (moveAxis(1, P.v.y * dt, false)) {
        if (P.v.y < -90) g_shake = std::max(g_shake, 0.3f);
        // landing: the player's weight hits whatever is below, harder the faster the fall
        float vy = -P.v.y;
        if (vy > 55.f) {
            V3 feet = P.p - V3(0, 0.6f, 0);
            float sev = vy * std::sqrt(PLAYER_MASS / 40.f);
            crushAt(feet, std::min(2.5f, 0.6f + vy / 90.f), sev);
            Body* hb = nullptr;
            if (bodySolidAt(feet, &hb) && hb) {
                wakeBody(*hb);
                applyImpulseAt(*hb, V3(0, -PLAYER_MASS * vy, 0), feet);
            }
            g_shake = std::max(g_shake, std::min(0.5f, vy / 300.f));
        }
        P.v.y = 0;
    }
    if (wasAbove && P.p.y < wl - 1.f && P.v.y < -20.f)
        for (int i = 0; i < 25; i++)
            spawnEffect(V3(P.p.x + frnd2() * 3, wl, P.p.z + frnd2() * 3), V3(frnd2() * 10, 15 + frnd() * 25, frnd2() * 10), 0.8f, 0.4f, 210, 230, 245, 4);
    Body* gb = nullptr;
    P.ground = playerHits(P.p - V3(0, 0.05f, 0), &gb);
    int newGround = gb ? gb->id : 0;
    if (gb) {
        if (newGround != g_groundBodyId && gb->mass < 400.f) wakeBody(*gb);
        if (!gb->asleep) applyImpulseAt(*gb, V3(0, -PLAYER_MASS * GRAV * dt, 0), P.p);
    }
    g_groundBodyId = newGround;
}

// ---------------------------------------------------------------- tools
static bool isBarrel(int id) {
    for (auto& b : g_barrels)
        if (b.id == id) return true;
    return false;
}

static void hitBody(const RayHit& h, V3 dir, float impulse) {
    if (!h.bodyId) return;
    if (Body* b = findBody(h.bodyId)) {
        wakeBody(*b);
        V3 J = dir * impulse;
        float dv = impulse * b->invMass;
        if (dv > 80.f) J *= 80.f / dv;
        applyImpulseAt(*b, J, h.pos);
        b->impactDamage += impulse * 0.02f;  // vehicles: bullets wear them down too
        if (isBarrel(b->id))
            for (auto& br : g_barrels)
                if (br.id == b->id && br.fuse > 0.3f) br.fuse = 0.25f;
    }
}

static void sparks(V3 p, V3 dir, int n, float speed) {
    for (int i = 0; i < n; i++)
        spawnEffect(p, (randDir() - dir * 0.8f) * speed, 0.15f + frnd() * 0.3f, 0.25f, 255, (uint8_t)(170 + frnd() * 80), 90, 3);
}

// Material-specific hit feedback (Teardown-style): metal sparks, masonry dust, chips of the material's colour.
static void hitFx(const RayHit& h, V3 dir, int n, float speed) {
    int c = soundClass(h.mat);
    V3 p = h.pos - dir * 0.5f;
    if (c == 2 || g_mats[h.mat].hardness >= 99) {
        sparks(p, dir, n, speed);
        return;
    }
    if (c == 0) spawnDust(p - dir * 0.3f, 0.8f + n * 0.12f);
    uint8_t col[3];
    voxelColor(h.mat, SHADE_DEF, col);
    for (int i = 0; i < n; i++)
        spawnEffect(p, (randDir() - dir * 0.9f) * speed * 0.6f, 0.3f + frnd() * 0.4f, c == 3 ? 0.18f : 0.3f, col[0], col[1], col[2], 3);
}

// Drives a held object's grab point toward the target like a damped spring.
static void holdBody(Body& b, V3 local, V3 target, float dt, float maxSpeed) {
    wakeBody(b);
    V3 gp = b.toWorld(local);
    V3 want = (target - gp) * 12.f;
    float wl = length(want);
    if (wl > maxSpeed) want *= maxSpeed / wl;
    b.v += (want - b.v) * std::min(1.f, 12.f * dt);
    b.v.y += GRAV * dt;  // cancel gravity while held
    b.w *= std::max(0.f, 1.f - 5.f * dt);
}

static void buildBeam(V3 a, V3 b, uint8_t mat) {
    V3 d = b - a;
    float len = length(d);
    if (len < 1.5f) return;
    if (len > 80.f) {
        message("Too long (max 8 m)");
        return;
    }
    V3 dn = d / len;
    V3 w = std::fabs(dn.y) > 0.9f ? V3(1, 0, 0) : normalize(cross(dn, V3(0, 1, 0)));
    int x0 = WX, y0 = WY, z0 = WZ, x1 = 0, y1 = 0, z1 = 0, n = 0;
    int thick = mat == M_CONCRETE ? 2 : 1;
    V3 up = normalize(cross(w, dn));
    for (float t = 0; t <= len; t += 0.4f)
        for (int o = -1; o <= 1; o++)
            for (int th = 0; th < thick; th++) {
                V3 p = a + dn * t + w * (float)o + up * (float)th;
                int x = (int)std::floor(p.x), y = (int)std::floor(p.y), z = (int)std::floor(p.z);
                if (!World::inside(x, y, z) || W->get(x, y, z) || cellBlockedByPlayer(x, y, z)) continue;
                W->setRaw(x, y, z, mat, makeShade(mat == M_WOOD ? (int)(t / 6) % 3 : 0, 30 + (int)(hash3(x, y, z) % 6)));
                x0 = std::min(x0, x); y0 = std::min(y0, y); z0 = std::min(z0, z);
                x1 = std::max(x1, x); y1 = std::max(y1, y); z1 = std::max(z1, z);
                n++;
            }
    if (!n) return;
    W->markDirtyBox(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
    detachRegion(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);  // not attached to anything: it falls
    structQueue(x0, y0, z0, x1, y1, z1, 0.4f);                       // too heavy for its supports: it breaks
}

// Vehicle damage: impacts, bullets and blasts wear it down; badly damaged it smokes, then the
// fuel catches fire and after a few seconds the tank explodes (bigger with more fuel left).
static void updateVehicles(float dt) {
    for (size_t i = 0; i < g_vehicles.size(); i++) {
        Vehicle& v = g_vehicles[i];
        if (v.dead) continue;
        Body* b = findBody(v.bodyId);
        if (!b) continue;
        float armor = v.type == VT_TANK ? 5.f : (v.type == VT_TRUCK || v.type == VT_BUS) ? 1.6f : 1.f;
        if (b->impactDamage > 0) {
            if (P.vehicle == (int)i) g_shake = std::max(g_shake, std::min(0.9f, b->impactDamage * 0.02f));
            if (v.health > 0) v.health -= b->impactDamage * 0.9f / armor;
            b->impactDamage = 0;
        }
        // fuel: used by the engine, refilled at the pumps
        bool engineOn = std::fabs(v.throttle) > 0.05f || ((v.type == VT_PLANE || v.type == VT_HELI) && v.engine > 0.05f);
        if (engineOn) v.fuel = std::max(0.f, v.fuel - dt * (v.type == VT_PLANE || v.type == VT_HELI ? 0.0025f : 0.0016f));
        if (nearFuelPump(b->pos) && v.health > 0) v.fuel = std::min(1.f, v.fuel + dt * 0.25f);
        V3 eng = b->toWorld(b->com + V3(0, 2.f, 0)) + b->R * V3(0, 0, 6.f);
        // a damaged tank leaks real fuel onto the ground (it can be set on fire)
        if (v.health < 40.f && v.fuel > 0.f && v.type != VT_BOAT) {
            float tank = tankLiters(v.type);
            float leakL = dt * (v.health < 15.f ? 0.6f : 0.25f);  // litres per second
            v.fuel = std::max(0.f, v.fuel - leakL / tank);
            v.leakAcc += leakL * 10.f;  // 1 part of liquid = 0.1 L
            V3 lp = b->toWorld(b->com) + V3(frnd2() * 2.f, -1.f, frnd2() * 2.f);
            while (v.leakAcc >= 1.f) {
                v.leakAcc -= 1.f;
                int gy = (int)lp.y;
                while (gy > 0 && !W->mat[World::idx((int)lp.x, gy - 1, (int)lp.z)] && gy > (int)lp.y - 12) gy--;
                if (World::inside((int)lp.x, gy, (int)lp.z)) liquidAdd((int)lp.x, gy, (int)lp.z, LQ_FUEL, 1);
            }
            if (frnd() < dt * 6.f) spawnEffect(lp, V3(0, -4, 0), 0.4f, 0.25f, 150, 110, 30, 4);
        }
        // burning fuel around it sets the vehicle on fire
        if (v.health > 0 && liquidBurningNear(b->toWorld(b->com), 4.f)) v.health -= dt * 12.f;
        if (v.health < 45.f && v.health > -50.f && frnd() < dt * (v.health < 20.f ? 30.f : 10.f)) {
            uint8_t g = (uint8_t)(v.health < 20.f ? 40 : 110);
            spawnEffect(eng + V3(frnd2(), 1, frnd2()), V3(frnd2() * 2, 7 + frnd() * 5, frnd2() * 2), 2.f + frnd() * 2.f, 1.5f + frnd() * 1.5f, g, g, (uint8_t)(g + 4), 1);
        }
        if (v.health <= 0 && v.burnT == 0) {
            if (v.fuel > 0.02f) {
                v.burnT = 3.f + frnd() * 2.5f;
                playAt(SND_WHOOSH, eng, 0.9f, 0.8f);
            } else {
                v.burnT = -1;  // dry tank: just a wreck
            }
        }
        if (v.burnT > 0) {
            for (int k = 0; k < 3; k++)
                spawnEffect(eng + V3(frnd2() * 2.5f, frnd() * 2.f, frnd2() * 2.5f), V3(frnd2() * 2, 6 + frnd() * 7, frnd2() * 2), 0.4f + frnd() * 0.4f,
                            1.5f + frnd() * 1.5f, 255, (uint8_t)(110 + frnd() * 110), 30, 2);
            if (frnd() < dt * 4.f) igniteSphere(eng, 4.f, 0.15f);
            if (frnd() < dt * 2.f) igniteLiquid(eng, 14.f);  // the leaked fuel catches too
            g_flash = std::max(g_flash, 0.25f);
            g_flashPos = eng;
            v.burnT -= dt;
            if (v.burnT <= 0) {
                v.burnT = -1;
                float R = (6.f + 7.f * v.fuel) * (v.type == VT_TRUCK || v.type == VT_BUS || v.type == VT_TANK ? 1.35f : 1.f);
                // the rest of the tank splashes around, burning
                int parts = std::min(400, (int)(v.fuel * tankLiters(v.type) * 4.f));
                for (int k = 0; k < parts / 8; k++) {
                    float a = frnd() * 6.2832f, rr = frnd() * R * 1.2f;
                    int sx = (int)(eng.x + std::cos(a) * rr), sz = (int)(eng.z + std::sin(a) * rr), sy = (int)eng.y + 2;
                    while (sy > 1 && World::inside(sx, sy - 1, sz) && !W->mat[World::idx(sx, sy - 1, sz)]) sy--;
                    if (World::inside(sx, sy, sz)) liquidAdd(sx, sy, sz, LQ_FUEL, 8, true);
                }
                v.fuel = 0;
                v.health = -100;
                if (P.vehicle == (int)i) exitVehicle();
                explode(eng, R, 5, 6000.f + R * 600.f);
                igniteSphere(eng, R * 1.6f, 0.45f);
                // burning wreck: lift it a little
                if (Body* wb = findBody(v.bodyId)) {
                    wakeBody(*wb);
                    wb->v += V3(frnd2() * 8.f, 25.f + frnd() * 15.f, frnd2() * 8.f);
                    wb->w += V3(frnd2(), frnd2(), frnd2()) * 1.5f;
                }
            }
        }
    }
}

void useTool(float dt) {
    g_cooldown -= dt;
    updateVehicles(dt);
    // fuel tools: slow trickle back when idle, fast at the pumps
    if (nearFuelPump(P.p)) g_toolFuel = std::min(1.f, g_toolFuel + dt * 0.5f);
    else if (curTool() != T_FLAME && curTool() != T_TORCH) g_toolFuel = std::min(1.f, g_toolFuel + dt * 0.01f);
    g_beamOn = false;
    if (P.vehicle >= 0 || P.deadT > 0) return;
    bool eUsed = s_eConsumed;
    s_eConsumed = false;
    bool lmbDown = g_lmb && g_captured;
    bool lmbPressed = lmbDown && !g_lmbPrev;
    bool rmbPressed = g_rmb && !g_rmbPrev && g_captured;
    V3 eye = eyePos();
    V3 dir = camForward();
    RayHit h;
    int tool = curTool();

    // E: pick up a light object, or get into a car
    if (pressed('E') && g_captured && !eUsed) {
        if (g_handId) {
            g_handId = 0;
        } else {
            bool done = false;
            int di = devicePick(eye, dir, 30.f);
            if (di >= 0) {
                RayHit hh;
                if (!raycastAll(eye, dir, 30.f, hh) || hh.t + 1.5f >= length(deviceCenter(W->devices[di]) - eye)) {
                    deviceUse(di);
                    done = true;
                }
            }
            if (!done && raycastAll(eye, dir, 30.f, h) && h.bodyId) {
                Body* tb = findBody(h.bodyId);
                bool isCar = false;
                for (auto& v : g_vehicles)
                    if (tb && v.bodyId == tb->id && !v.dead) isCar = true;
                if (tb && !isCar && tb->mass <= HAND_MAX_MASS && tb->id != g_groundBodyId) {
                    g_handId = tb->id;
                    g_handLocal = tb->toGrid(h.pos);
                    g_handDist = std::min(18.f, std::max(9.f, h.t));
                    done = true;
                } else if (tb && !isCar) {
                    char buf[128];
                    snprintf(buf, sizeof(buf), "Too heavy to lift by hand: %.0f kg (max %.0f kg) - push it or use the Grab gun", tb->mass, HAND_MAX_MASS);
                    message(buf);
                    done = true;
                }
            }
            if (!done) {
                int vi = nearestVehicle(30.f);
                if (vi >= 0) {
                    P.vehicle = vi;
                    g_grabId = 0;
                    if (g_vehicles[vi].type == VT_PLANE)
                        message("Plane: Shift/Ctrl - throttle, S/W - pitch, A/D - roll, arrows - rudder, Space - brakes, E - out");
                    else
                        message("Driving: W/S - gas/reverse, A/D - steer, Space - handbrake, E - get out");
                }
            }
        }
    }
    if (g_handId) {
        Body* b = findBody(g_handId);
        if (!b || b->id == g_groundBodyId) {
            g_handId = 0;
        } else {
            holdBody(*b, g_handLocal, eye + dir * g_handDist, dt, 90.f);
            if (lmbPressed) {
                float sp = std::min(120.f, 4000.f / std::max(5.f, b->mass));
                b->v += dir * sp;
                g_handId = 0;
                g_cooldown = 0.3f;
                g_toolKick = 0.6f;
            }
            return;
        }
    }

    if (tool != T_GRAB) g_grabId = 0;
    if (tool != T_PLANK) g_plankStarted = false;
    if (tool != T_ROPE) g_ropeStage = 0;
    if (tool == T_GRAB) {
        Body* b = g_grabId ? findBody(g_grabId) : nullptr;
        if (!lmbDown) g_grabId = 0, b = nullptr;
        if (lmbPressed && !b) {
            if (raycastAll(eye, dir, 60.f, h) && h.bodyId) {
                Body* tb = findBody(h.bodyId);
                if (tb && tb->mass <= 900.f) {
                    g_grabId = tb->id;
                    g_grabLocal = tb->toGrid(h.pos);
                    g_grabDist = std::max(8.f, h.t);
                    b = tb;
                } else if (tb) {
                    char buf[96];
                    snprintf(buf, sizeof(buf), "Too heavy: %.0f kg (max 900 kg)", tb->mass);
                    message(buf);
                }
            } else {
                message("Nothing loose to grab - break something off first");
            }
        }
        if (b && b->id == g_groundBodyId) {
            g_grabId = 0;
            b = nullptr;
            message("Can't lift what you're standing on");
        }
        if (b) {
            holdBody(*b, g_grabLocal, eye + dir * g_grabDist, dt, 160.f);
            g_beamOn = true;
            g_beamEnd = b->toWorld(g_grabLocal);
            if (rmbPressed) {
                float sp = std::min(220.f, 18000.f / std::max(20.f, b->mass));
                b->v += dir * sp;
                b->w += randDir() * 2.f;
                g_grabId = 0;
                g_toolKick = 1.f;
            }
        }
        return;
    }
    if (tool == T_PLANK) {
        if (rmbPressed) {
            if (g_plankStarted) g_plankStarted = false;
            else {
                g_plankMat = (g_plankMat + 1) % 3;
                message(PLANK_NAMES[g_plankMat]);
            }
        }
        if (lmbPressed) {
            bool hit = raycastAll(eye, dir, 70.f, h);
            V3 p = hit ? h.pos - dir * 0.5f : eye + dir * 25.f;
            if (!g_plankStarted) {
                if (hit) {
                    g_plankA = p;
                    g_plankStarted = true;
                } else {
                    message("Start the beam on a surface");
                }
            } else {
                buildBeam(g_plankA, p, PLANK_MATS[g_plankMat]);
                g_plankStarted = false;
                g_toolKick = 0.5f;
            }
        }
        return;
    }
    if (tool == T_ROPE) {
        if (rmbPressed) {
            if (g_ropeStage) g_ropeStage = 0;
            else if (raycastAll(eye, dir, 60.f, h) && h.bodyId) {
                int n = 0;
                for (auto& j : g_joints)
                    if (j.type == J_ROPE && (j.a == h.bodyId || j.b == h.bodyId)) j.dead = true, n++;
                if (n) message("Rope cut");
            }
        }
        if (lmbPressed && raycastAll(eye, dir, 70.f, h)) {
            V3 p = h.pos + dir * 0.3f;  // inside the voxel that was hit
            Body* hb = h.bodyId ? findBody(h.bodyId) : nullptr;
            if (g_ropeStage == 0) {
                g_ropeBody = hb ? hb->id : 0;
                g_ropeA = hb ? hb->toGrid(p) : p;
                g_ropeStage = 1;
            } else {
                Body* ab = g_ropeBody ? findBody(g_ropeBody) : nullptr;
                V3 a = ab ? ab->toWorld(g_ropeA) : g_ropeA;
                int bid = hb ? hb->id : 0;
                if ((g_ropeBody && !ab) || (!ab && !bid)) message("A rope needs at least one loose object");
                else if (ab && ab->id == bid) message("Pick a different object");
                else {
                    addJoint(J_ROPE, ab ? ab->id : 0, a, bid, p, 2.5e5f, length(p - a));
                    g_toolKick = 0.4f;
                }
                g_ropeStage = 0;
            }
        }
        return;
    }
    if (tool == T_SPAWN) {
        int nKinds = 5 + (int)g_models.size();  // built-in props, then the models of the mods
        if (g_spawnKind >= nKinds) g_spawnKind = 0;
        if (rmbPressed) {
            g_spawnKind = (g_spawnKind + 1) % nKinds;
            if (g_spawnKind < 5) message(SPAWN_NAMES[g_spawnKind]);
            else {
                char b[160];
                snprintf(b, sizeof(b), "Mod model: %s", g_models[g_spawnKind - 5].name.c_str());
                message(b);
            }
        }
        if (lmbPressed && g_cooldown <= 0) {
            g_cooldown = 0.25f;
            if (g_spawnKind < 5) {
                V3 c = raycastAll(eye, dir, 45.f, h) ? h.pos - dir * 6.f + V3(0, 4.f, 0) : eye + dir * 20.f;
                spawnProp(g_spawnKind, c);
            } else {
                const VoxModel& m = g_models[g_spawnKind - 5];
                float half = std::max(m.sx, std::max(m.sy, m.sz)) * 0.5f;
                V3 c = raycastAll(eye, dir, 60.f, h) ? h.pos - dir * (half + 2.f) + V3(0, m.sy * 0.5f + 1.f, 0) : eye + dir * (half + 20.f);
                spawnModel(m, c);
            }
            g_toolKick = 0.5f;
        }
        return;
    }
    if (tool == T_CIRCUIT || tool == T_WIRE || tool == T_LEVER || tool == T_BUTTON || tool == T_LAMP) {
        bool rmbDown = g_rmb && g_captured;
        if (tool == T_CIRCUIT) {
            if (lmbDown && g_cooldown <= 0 && circuitRemove(eye, dir)) g_cooldown = 0.06f;
        } else if (rmbDown) {  // every circuit tool removes with RMB
            if (g_cooldown <= 0 && circuitRemove(eye, dir)) g_cooldown = 0.08f;
        } else if (tool == T_WIRE) {
            wirePaint(eye, dir, lmbDown);
        } else if (lmbPressed && g_cooldown <= 0) {
            g_cooldown = 0.2f;
            int type = tool == T_LEVER ? DEV_LEVER : tool == T_BUTTON ? DEV_BUTTON : DEV_LAMP;
            if (devicePlace(type, eye, dir)) g_toolKick = 0.4f;
            else message("Aim at a free spot on a solid block");
        }
        return;
    }
    if (tool == T_JERRYCAN || tool == T_BUCKET) {
        bool fuel = tool == T_JERRYCAN;
        float& liters = fuel ? g_canLiters : g_bucketLiters;
        const float CAP = fuel ? 20.f : 10.f;
        int type = fuel ? LQ_FUEL : LQ_WATER;
        if (rmbPressed) {  // refill
            bool ok = false;
            if (fuel && nearFuelPump(P.p)) ok = true;
            if (!fuel) {
                for (float t = 2.f; t < 60.f && !ok; t += 1.f) {
                    V3 q = eye + dir * t;
                    if (W->isWater((int)q.x, (int)q.y, (int)q.z)) ok = true;
                    else if (W->get((int)q.x, (int)q.y, (int)q.z)) break;
                }
            }
            if (ok) liters = CAP;
            else {
                V3 at = raycastAll(eye, dir, 60.f, h) ? h.pos : eye + dir * 30.f;
                int got = liquidTake(at, 3.f, type, (int)((CAP - liters) * 10.f));
                liters = std::min(CAP, liters + got * 0.1f);
                ok = got > 0;
            }
            message(ok ? (fuel ? "Fuel can filled" : "Bucket filled") : fuel ? "Fill it at a gas station pump or from a puddle" : "Aim at water to fill the bucket");
        }
        if (lmbDown && g_cooldown <= 0) {
            if (liters < 0.1f) {
                if (lmbPressed) message(fuel ? "The fuel can is empty - RMB at a pump" : "The bucket is empty - RMB at water");
                return;
            }
            g_cooldown = 0.06f;
            V3 right = normalize(cross(dir, V3(0, 1, 0)));
            V3 spout = eye + dir * 3.f + right * 1.2f - V3(0, 1.6f, 0);
            for (int i = 0; i < 2; i++)
                spawnEffect(spout, (dir + randDir() * 0.08f) * 14.f + V3(0, -4, 0), 0.5f, 0.35f, fuel ? 170 : 150, fuel ? 130 : 190, fuel ? 40 : 230, 4);
            bool hit = raycastAll(eye, dir, 70.f, h);
            // into a vehicle's tank
            if (fuel && hit && h.bodyId) {
                for (auto& v : g_vehicles)
                    if (v.bodyId == h.bodyId && !v.dead) {
                        float tank = tankLiters(v.type);
                        float pour = std::min(liters, 0.25f);
                        if (v.fuel < 1.f) {
                            v.fuel = std::min(1.f, v.fuel + pour / tank);
                            liters -= pour;
                        }
                        if (lmbPressed) {
                            char b[96];
                            snprintf(b, sizeof(b), "%s: %.0f / %.0f L", VEHICLE_NAMES[v.type], v.fuel * tank, tank);
                            message(b);
                        }
                        return;
                    }
            }
            V3 at = hit ? h.pos - dir * 0.7f : eye + dir * 20.f;
            int x = (int)std::floor(at.x), y = (int)std::floor(at.y), z = (int)std::floor(at.z);
            while (y > 0 && World::inside(x, y - 1, z) && !W->mat[World::idx(x, y - 1, z)] && !W->isWater(x, y - 1, z)) y--;  // it falls to the floor
            if (World::inside(x, y, z) && !W->mat[World::idx(x, y, z)]) {
                int n = liquidAdd(x, y, z, type, 2);
                liters = std::max(0.f, liters - n * 0.1f - (n ? 0.f : 0.2f));
            }
            if (!fuel) extinguishSphere(at, 2.5f);
        }
        return;
    }
    if (tool == T_MODTOOL) {
        scriptToolUse(lmbPressed, rmbPressed, lmbDown, eye, dir);
        return;
    }

    if (tool == T_C4 && rmbPressed) {
        int i = 0;
        for (auto& ch : g_charges)
            if (!ch.armed) {
                ch.armed = true;
                ch.fuse = 0.05f + 0.07f * i++;
            }
    }
    // throwables: hold LMB to wind up, release to throw (harder the longer it was held, capped)
    if (tool == T_BOMB || tool == T_MOLOTOV) {
        if (lmbDown && g_cooldown <= 0) {
            g_throwCharge = std::min(1.f, std::max(0.f, g_throwCharge) + dt / 1.1f);
        } else if (!lmbDown && g_throwCharge >= 0.f) {
            float k = g_throwCharge;
            g_throwCharge = -1.f;
            g_cooldown = 0.45f;
            g_toolKick = 0.6f + 0.4f * k;
            Proj pr;
            pr.p = eye + dir * 3.f;
            float sp = 22.f + tune("throw.max", 110.f) * k;
            pr.v = dir * sp + V3(0, 8.f + 10.f * k, 0) + V3(P.v.x, 0, P.v.z) * 0.6f;
            pr.type = tool == T_BOMB ? 1 : 3;
            pr.fuse = tool == T_BOMB ? 2.5f : 8.f;
            pr.rad = tool == T_BOMB ? 1.f : 0.8f;
            g_projs.push_back(pr);
            play2D(SND_THROW, 0.4f + 0.5f * k, 1.2f - 0.3f * k);
        }
        return;
    }
    g_throwCharge = -1.f;
    if (!lmbDown || g_cooldown > 0) return;

    switch (tool) {
        case T_HAMMER: {
            g_cooldown = 0.28f;
            g_toolKick = 1.f;
            float et;
            int eid;
            bool wh = raycastAll(eye, dir, 30.f, h);
            if (enemyRayHit(eye, dir, 30.f, et, eid) && (!wh || et < h.t)) {
                enemyDamage(eid, 35.f, dir * 40.f + V3(0, 10, 0));
                playAt(SND_HAMMER, eye + dir * et, 0.9f, 0.7f);
                for (int i = 0; i < 6; i++) spawnEffect(eye + dir * et, randDir() * 10.f, 0.3f, 0.5f, 150, 20, 20, 3);
                break;
            }
        }
            if (raycastAll(eye, dir, 30.f, h)) {
                playImpact(h.mat, h.pos, 0.9f, 0.85f + frnd() * 0.3f);
                hitFx(h, dir, 5, 14.f);
                destroySphere(h.pos + dir * 0.6f, 2.8f, 3, 300, 6.f);
                hitBody(h, dir, 900.f);
                g_shake = std::max(g_shake, 0.12f);
            }
            break;
        case T_RIFLE:
            g_cooldown = 0.16f;
            g_toolKick = 0.6f;
            g_shake = std::max(g_shake, 0.08f);
            g_flash = std::max(g_flash, 0.25f);
            g_flashPos = eye + dir * 4.f;
            play2D(SND_SHOT, 0.8f, 0.95f + frnd() * 0.1f);
            fireBullet(eye + dir * 1.5f, dir, tune("rifle.speed", 1500.f), tune("rifle.damage", 1.6f), 4, 500.f, 1, 0);
            break;
        case T_SHOTGUN: {
            g_cooldown = 0.75f;
            g_toolKick = 1.f;
            g_shake = std::max(g_shake, 0.2f);
            g_flash = std::max(g_flash, 0.4f);
            g_flashPos = eye + dir * 4.f;
            play2D(SND_SHOTGUN, 1.f, 0.95f + frnd() * 0.1f);
            V3 right = normalize(cross(dir, V3(0, 1, 0)));
            V3 up = cross(right, dir);
            for (int i = 0; i < 10; i++) {
                V3 d = normalize(dir + right * (frnd2() * 0.07f) + up * (frnd2() * 0.07f));
                fireBullet(eye + d * 1.5f, d, tune("shotgun.speed", 900.f) * (0.9f + frnd() * 0.2f), tune("shotgun.damage", 1.15f), 3, 300.f, 0, 1);
            }
            break;
        }
        case T_ROCKET: {
            g_cooldown = 0.75f;
            g_toolKick = 1.f;
            Proj pr;
            pr.p = eye + dir * 4.f + V3(0, -1.f, 0);
            pr.v = dir * 210.f;
            pr.fuse = 5.f;
            pr.type = 0;
            g_projs.push_back(pr);
            play2D(SND_ROCKET, 0.8f);
            g_shake = std::max(g_shake, 0.15f);
            break;
        }
        case T_C4:
            if (!lmbPressed) break;
            g_cooldown = 0.2f;
            if ((int)g_charges.size() >= 12) {
                message("Max 12 charges - RMB to detonate");
                break;
            }
            if (raycastAll(eye, dir, 40.f, h)) {
                Charge ch;
                ch.p = h.pos - dir * 0.6f;
                ch.bodyId = h.bodyId;
                ch.fuse = 0;
                ch.armed = false;
                if (Body* b = h.bodyId ? findBody(h.bodyId) : nullptr) ch.g = b->toGrid(ch.p);
                g_charges.push_back(ch);
                playAt(SND_CLICK, ch.p, 0.6f);
                g_toolKick = 0.5f;
            }
            break;
        case T_TORCH:
            if (g_toolFuel <= 0.f) { if (lmbPressed) message("Out of gas - refill at the gas station pumps"); break; }
            g_toolFuel = std::max(0.f, g_toolFuel - 0.05f * 0.03f);
            g_cooldown = 0.05f;
            g_toolSnd = SND_L_TORCH; g_toolSndT = 0.12f;
            enemyRayDamage(eye, dir, 13.f, 2.5f, false);
            if (raycastAll(eye, dir, 13.f, h)) {
                destroySphere(h.pos + dir * 0.4f, 1.3f, 5, 2, 3.f);
                igniteSphere(h.pos + dir * 0.5f, 1.2f, 0.04f);
                sparks(h.pos - dir * 0.3f, dir, 4, 14.f);
                spawnEffect(h.pos - dir * 0.4f, randDir() * 2.f, 0.08f, 0.7f, 120, 170, 255, 2);
            }
            break;
        case T_LASER:
            g_cooldown = 0.03f;
            g_toolSnd = SND_L_LASER; g_toolSndT = 0.12f;
            if (raycastAll(eye, dir, 500.f, h)) {
                destroySphere(h.pos + dir * 0.3f, 0.85f, 5, 2, 4.f);
                sparks(h.pos - dir * 0.3f, dir, 2, 18.f);
                g_beamEnd = h.pos;
            } else {
                g_beamEnd = eye + dir * 500.f;
            }
            enemyRayDamage(eye, dir, length(g_beamEnd - eye), 1.5f, false);
            g_beamOn = true;
            break;
        case T_FLAME: {
            if (g_toolFuel <= 0.f) { if (lmbPressed) message("Out of fuel - refill at the gas station pumps"); break; }
            g_toolFuel = std::max(0.f, g_toolFuel - 0.04f * 0.07f);
            g_cooldown = 0.04f;
            g_toolSnd = SND_L_FLAME; g_toolSndT = 0.12f;
            V3 right = normalize(cross(dir, V3(0, 1, 0)));
            V3 nozzle = eye + dir * 3.f + right * 1.2f - V3(0, 1.2f, 0);
            for (int i = 0; i < 4; i++) {
                V3 d = normalize(dir + randDir() * 0.08f);
                spawnEffect(nozzle, d * (55.f + frnd() * 25.f) + P.v * 0.5f, 0.3f + frnd() * 0.25f, 0.9f + frnd() * 0.8f, 255,
                            (uint8_t)(110 + frnd() * 110), 30, 2);
            }
            for (int i = 0; i < 2; i++) {
                V3 d = normalize(dir + randDir() * 0.07f);
                if (raycastAll(eye, d, 30.f, h)) igniteSphere(h.pos + d * 0.5f, 1.8f, 0.35f);
                float et;
                int eid;
                if (enemyRayHit(eye, d, 30.f, et, eid))
                    if (Enemy* en = enemyById(eid))
                        if (!g_enemyTypes[en->type].fireproof) en->burnT = 4.f;
            }
            break;
        }
        case T_EXTING: {
            g_cooldown = 0.05f;
            g_toolSnd = SND_L_TORCH; g_toolSndT = 0.12f;
            V3 right = normalize(cross(dir, V3(0, 1, 0)));
            V3 nozzle = eye + dir * 3.f + right * 1.2f - V3(0, 1.2f, 0);
            for (int i = 0; i < 4; i++) {
                V3 d = normalize(dir + randDir() * 0.12f);
                spawnEffect(nozzle, d * (40.f + frnd() * 20.f), 0.8f + frnd() * 0.6f, 1.f + frnd(), 235, 238, 242, 1);
            }
            bool any = false;
            for (int i = 0; i < 3; i++) {
                V3 d = normalize(dir + randDir() * 0.1f);
                if (raycastAll(eye, d, 32.f, h)) {
                    extinguishSphere(h.pos, 5.f);
                    any = true;
                }
            }
            if (!any) extinguishSphere(eye + dir * 15.f, 6.f);
            break;
        }
        case T_SMG: {
            g_cooldown = 0.07f;
            g_toolKick = 0.35f;
            g_shake = std::max(g_shake, 0.04f);
            g_flash = std::max(g_flash, 0.15f);
            g_flashPos = eye + dir * 4.f;
            play2D(SND_SMG, 0.6f, 0.95f + frnd() * 0.1f);
            V3 right = normalize(cross(dir, V3(0, 1, 0)));
            V3 up = cross(right, dir);
            V3 d = normalize(dir + right * (frnd2() * 0.03f) + up * (frnd2() * 0.03f));
            fireBullet(eye + d * 1.5f, d, tune("smg.speed", 1100.f), tune("smg.damage", 1.1f), 3, 160.f, 0, 2);
            break;
        }
        case T_SNIPER: {
            if (!lmbPressed) break;
            g_cooldown = 1.1f;
            g_toolKick = 1.f;
            g_shake = std::max(g_shake, 0.18f);
            g_flash = std::max(g_flash, 0.35f);
            g_flashPos = eye + dir * 4.f;
            play2D(SND_SNIPER, 1.1f, 0.95f + frnd() * 0.08f);
            fireBullet(eye + dir * 1.5f, dir, tune("sniper.speed", 2600.f), tune("sniper.damage", 1.5f), 4, 900.f, (int)tune("sniper.pierce", 5.f), 3);
            break;
        }
        case T_GRENADE: {
            g_cooldown = 0.75f;
            g_toolKick = 0.9f;
            Proj pr;
            pr.p = eye + dir * 4.f + V3(0, -0.8f, 0);
            pr.v = dir * 140.f + V3(0, 12.f, 0) + P.v * 0.5f;
            pr.fuse = 6.f;
            pr.type = 2;
            g_projs.push_back(pr);
            play2D(SND_THUNK, 0.9f, 0.95f + frnd() * 0.1f);
            break;
        }
        case T_RAILGUN: {
            if (!lmbPressed) break;
            g_cooldown = 1.6f;
            g_toolKick = 1.f;
            g_shake = std::max(g_shake, 0.3f);
            g_flash = std::max(g_flash, 0.6f);
            g_flashPos = eye + dir * 4.f;
            play2D(SND_ZAP, 1.f, 1.f);
            play2D(SND_SHOT, 0.7f, 0.45f);
            V3 p = eye + dir * 3.f;
            for (float t = 3.f; t < 450.f; t += 1.6f) {
                p = eye + dir * t;
                uint8_t m = W->get((int)std::floor(p.x), (int)std::floor(p.y), (int)std::floor(p.z));
                if (m && g_mats[m].hardness > 5) { sparks(p - dir, dir, 12, 30.f); break; }
                if (p.y < 0 || p.y > WY + 40) break;
                if (m || bodySolidAt(p)) destroySphere(p, 1.9f, 5, 2, 12.f);
                if ((int)t % 5 == 0) spawnEffect(p, randDir() * 1.5f, 0.35f, 0.45f, 120, 200, 255, 3);
            }
            pushCone(eye, dir, 300.f, std::cos(0.05f), 20000.f);
            enemyRayDamage(eye, dir, 450.f, 220.f, true);
            break;
        }
        case T_AIRSTRIKE: {
            if (!lmbPressed) break;
            if (!raycastAll(eye, dir, 900.f, h)) break;
            g_cooldown = 4.f;
            Proj pr;
            pr.p = h.pos;
            pr.v = V3();
            pr.fuse = 2.5f;
            pr.type = 6;
            g_projs.push_back(pr);
            play2D(SND_CLICK, 0.8f, 0.8f);
            message("Air strike incoming!");
            break;
        }
        case T_IMPULSE:
            g_cooldown = 0.9f;
            g_toolKick = 1.f;
            g_shake = std::max(g_shake, 0.25f);
            pushCone(eye, dir, 90.f, std::cos(0.35f), 45000.f);
            play2D(SND_ROCKET, 0.7f, 1.6f);
            for (int i = 0; i < 30; i++) {
                V3 d = normalize(dir + randDir() * 0.25f);
                spawnEffect(eye + dir * 5.f, d * (60.f + frnd() * 60.f), 0.3f + frnd() * 0.3f, 0.6f, 160, 220, 255, 2);
            }
            break;
    }
}

// solid at the projectile's surface (centre and six points on its radius)
static bool projSolid(V3 p, float r, Body** hb = nullptr) {
    static const V3 OFF[7] = {V3(0, 0, 0), V3(1, 0, 0), V3(-1, 0, 0), V3(0, 1, 0), V3(0, -1, 0), V3(0, 0, 1), V3(0, 0, -1)};
    for (int k = 0; k < 7; k++) {
        V3 q = p + OFF[k] * r;
        if (W->get((int)std::floor(q.x), (int)std::floor(q.y), (int)std::floor(q.z)) || bodySolidAt(q, hb)) return true;
    }
    return false;
}

static void bulletUpdate(Proj& pr, float dt) {
    pr.v.y -= GRAV * dt;
    pr.v *= std::exp(-0.45f * dt);  // air drag: slows down and drops more with range
    V3 step = pr.v * dt;
    float L = length(step);
    if (L < 1e-4f) { pr.dead = true; return; }
    V3 d = step / L;
    RayHit h;
    float travelled = 0;
    for (int guard = 0; guard < 6 && !pr.dead; guard++) {
        bool wh = raycastAll(pr.p, d, L - travelled, h);
        {
            float et;
            int eid;
            if (enemyRayHit(pr.p, d, wh ? h.t : L - travelled, et, eid)) {  // an enemy in the way
                static const float BD[4] = {40.f, 16.f, 22.f, 110.f};       // rifle, shotgun pellet, smg, sniper
                float e = std::min(1.f, length(pr.v) / pr.v0);
                V3 hp = pr.p + d * et;
                enemyDamage(eid, BD[std::max(0, std::min(3, pr.kind))] * e * e, d * 6.f);
                for (int i = 0; i < 5; i++) spawnEffect(hp, randDir() * 10.f - d * 4.f, 0.3f, 0.5f, 150, 20, 20, 3);
                pr.dead = true;
                break;
            }
        }
        if (!wh) {
            pr.p += d * (L - travelled);
            break;
        }
        float e = std::min(1.f, length(pr.v) / pr.v0);
        float e2 = e * e;  // kinetic energy fraction
        int hard = g_mats[h.mat].hardness;
        int power = e2 > 0.45f ? pr.power : pr.power - 1;
        playImpact(h.mat, h.pos, 0.18f + 0.25f * e2, 1.1f + frnd() * 0.3f);
        if (hard > power) {
            sparks(h.pos - d * 0.3f, d * -1.f, 5, 20.f);
            if (frnd() < 0.6f) playAt(SND_RICOCHET, h.pos, 0.35f + 0.4f * e2, 0.85f + frnd() * 0.3f);
            pr.dead = true;
            break;
        }
        destroySphere(h.pos + d * 0.3f, pr.dmg * (0.45f + 0.55f * e2), power, pr.kind == 1 ? 10 : 30, 12.f * e);
        hitBody(h, d, pr.imp * e2);
        hitFx(h, d, pr.kind == 1 ? 2 : 5, 22.f * e);
        if (pr.pierce > 0 && hard <= 4) {  // goes through, losing energy
            pr.pierce--;
            pr.v *= hard <= 2 ? 0.8f : 0.6f;
            travelled += h.t + 2.f;
            pr.p = h.pos + d * 2.f;
            if (travelled >= L) break;
        } else {
            pr.dead = true;
        }
    }
    if (pr.fuse <= 0 || length(pr.v) < pr.v0 * 0.2f || pr.p.y < 0) pr.dead = true;
}

void updateProjectiles(float dt) {
    for (size_t i = 0; i < g_projs.size(); i++) {
        Proj& pr = g_projs[i];
        if (pr.dead) continue;
        pr.fuse -= dt;
        if (pr.type == 7) {
            bulletUpdate(pr, dt);
            continue;
        }
        if (pr.type == 6) {  // air-strike marker: smoke, then bombs from the sky
            if (frnd() < 0.6f) spawnEffect(pr.p + V3(0, 1, 0), V3(frnd2() * 2, 12 + frnd() * 6, frnd2() * 2), 1.5f, 1.2f, 255, 60, 50, 1);
            if (pr.fuse <= 0) {
                pr.dead = true;
                for (int k = 0; k < 6; k++) {
                    Proj bomb;
                    bomb.p = pr.p + V3(frnd2() * 28.f, WY + 60.f - pr.p.y + k * 18.f, frnd2() * 28.f);
                    bomb.v = V3(frnd2() * 6.f, -170.f, frnd2() * 6.f);
                    bomb.fuse = 8.f;
                    bomb.type = 5;
                    g_projs.push_back(bomb);
                }
                playAt(SND_ROCKET, pr.p + V3(0, 60, 0), 1.2f, 0.45f);
            }
            continue;
        }
        if (pr.type == 2 || pr.type == 3) {  // grenade / molotov: ballistic, bursts on impact
            pr.v.y -= GRAV * dt;
            V3 mv = pr.v * dt;
            int steps = std::max(1, (int)std::ceil(length(mv) / 0.7f));
            bool hit = false;
            for (int s = 0; s < steps && !hit; s++) {
                V3 np = pr.p + mv / (float)steps;
                if (projSolid(np, pr.rad)) hit = true;
                else pr.p = np;
            }
            if (pr.type == 3 && frnd() < 0.7f) spawnEffect(pr.p + V3(0, 0.8f, 0), V3(frnd2(), 3, frnd2()), 0.12f, 0.45f, 255, 150, 40, 2);
            if (hit || pr.fuse <= 0) {
                pr.dead = true;
                if (pr.type == 2) {
                    explode(pr.p, tune("grenade.radius", 6.5f), 5, 5000.f);
                } else {
                    igniteSphere(pr.p, tune("molotov.radius", 7.5f), 0.7f);
                    playAt(SND_GLASS, pr.p, 0.9f, 0.9f);
                    for (int i = 0; i < 50; i++)
                        spawnEffect(pr.p + randDir() * 2.f, V3(frnd2() * 18, 5 + frnd() * 14, frnd2() * 18), 0.6f + frnd() * 0.6f, 1.2f + frnd(), 255,
                                    (uint8_t)(90 + frnd() * 120), 30, 2);
                }
            }
            continue;
        }
        if (pr.type == 0 || pr.type == 4 || pr.type == 5) {
            if (pr.type == 5) pr.v.y -= GRAV * 0.5f * dt;
            V3 mv = pr.v * dt;
            int steps = std::max(1, (int)std::ceil(length(mv) / 0.7f));
            bool boom = false;
            for (int s = 0; s < steps && !boom; s++) {
                pr.p += mv / (float)steps;
                if (projSolid(pr.p, pr.rad)) boom = true;
            }
            V3 d = normalize(pr.v);
            spawnEffect(pr.p - d * 2.f, randDir() * 3.f, 0.8f + frnd() * 0.6f, 0.9f + frnd() * 0.6f, 200, 200, 200, 1);
            spawnEffect(pr.p - d * 1.5f, randDir() * 4.f, 0.08f, 0.8f, 255, 180, 60, 2);
            if (boom || pr.fuse <= 0) {
                pr.dead = true;
                if (pr.type == 0) explode(pr.p - d * 0.5f, tune("rocket.radius", 8.5f), 5, 6000.f);
                else if (pr.type == 4) explode(pr.p - d * 0.5f, tune("tank.radius", 10.f), 6, 9000.f);
                else explode(pr.p - d * 0.5f, tune("airstrike.radius", 12.f), 6, 10000.f);
            }
        } else {
            pr.v.y -= GRAV * dt;
            float wl = W->waterAt(pr.p.x, pr.p.z);
            if (wl > 0 && pr.p.y < wl) pr.v *= 1.f / (1.f + 3.f * dt);
            for (int a = 0; a < 3; a++) {
                V3 np = pr.p;
                np[a] += pr.v[a] * dt;
                Body* hb = nullptr;
                V3 lead = np;
                lead[a] += (pr.v[a] > 0 ? 1.f : -1.f) * pr.rad;
                if (W->get((int)std::floor(lead.x), (int)std::floor(lead.y), (int)std::floor(lead.z)) || bodySolidAt(lead, &hb)) {
                    pr.v[a] *= -0.35f;
                    for (int b2 = 0; b2 < 3; b2++)
                        if (b2 != a) pr.v[b2] *= 0.75f;
                    if (hb) pr.v += hb->velAt(np) * 0.5f;
                } else {
                    pr.p = np;
                }
            }
            if (frnd() < 0.5f) spawnEffect(pr.p + V3(0, 1.2f, 0), V3(frnd2(), 3, frnd2()) * 2.f, 0.15f, 0.35f, 255, 200, 80, 2);
            if (pr.fuse <= 0) {
                pr.dead = true;
                explode(pr.p, tune("bomb.radius", 14.f), 6, 11000.f);
            }
        }
    }
    g_projs.erase(std::remove_if(g_projs.begin(), g_projs.end(), [](const Proj& p) { return p.dead; }), g_projs.end());

    for (size_t i = 0; i < g_charges.size(); i++) {
        Charge& ch = g_charges[i];
        if (ch.dead) continue;
        if (ch.bodyId) {
            if (Body* b = findBody(ch.bodyId)) ch.p = b->toWorld(ch.g);
            else ch.bodyId = 0;
        }
        if (ch.armed) {
            ch.fuse -= dt;
            if (ch.fuse <= 0) {
                ch.dead = true;
                explode(ch.p, tune("c4.radius", 9.f), 6, 8000.f);
            }
        }
    }
    g_charges.erase(std::remove_if(g_charges.begin(), g_charges.end(), [](const Charge& c) { return c.dead; }), g_charges.end());

    // explosive barrels: go off when damaged, hit hard or burning nearby
    for (size_t i = 0; i < g_barrels.size(); i++) {
        Barrel& br = g_barrels[i];
        Body* b = findBody(br.id);
        if (b) {
            float impact = length(b->v);
            if (b->count < br.count * 0.92f || impact > 140.f) br.fuse = std::min(br.fuse, 0.05f);
            br.last = b->pos;
        } else {
            br.fuse = std::min(br.fuse, 0.f);
        }
        br.fuse -= dt;
        if (br.fuse <= 0) {
            V3 p = br.last;
            if (b) {
                destroySphere(b->pos, 6.f, 9, 80, 10.f);  // the barrel itself is gone
            }
            g_barrels.erase(g_barrels.begin() + i);
            explode(p, tune("barrel.radius", 11.f), 6, 9000.f);
            igniteSphere(p, 9.f, 0.5f);
            i--;
        }
    }
}

// Everything that advances with (scaled) game time.
void updateGameplay(float dt) {
    float pdt = dt * g_timeScale;
    updateProjectiles(pdt);
    physStep(pdt);
    powerUpdate(pdt);
    scriptsTick(pdt);
    enemiesUpdate(pdt);
    playerHealthUpdate(dt);
    double pt0 = profNow();
    structUpdate(pdt);
    double pt1 = profNow();
    fireUpdate(pdt, E.rain);
    liquidUpdate(pdt);
    g_prof[4] = std::max(g_prof[4], (float)(pt1 - pt0));
    g_prof[5] = std::max(g_prof[5], (float)(profNow() - pt1));
}
