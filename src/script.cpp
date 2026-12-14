// Lua scripting for mods: each enabled mod with a main.lua gets its own sandboxed Lua state.
// The sandbox has only the safe standard libraries (no io, os, require, load of files or bytecode),
// a memory cap and an instruction budget per call, so a broken or hostile script cannot touch the
// computer, eat all memory or freeze the game. Errors are shown in game and written to mods\log.txt.
//
// Callbacks a script may define:   onInit()  onTick(dt)  onExplosion(x, y, z, radius)  onReset()
// API: see the "game" table registered below and mods\README.txt.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include "audio.h"
#include "enemy.h"
#include "game.h"
#include "lua.hpp"

void setTuneValue(const char* key, float v);
void modLog(const char* s);
int igniteSphere(V3 c, float r, float chance);

namespace {
struct ModState {
    lua_State* L = nullptr;
    std::string name;
    size_t mem = 0;
    long long steps = 0;
    int errors = 0;
};
struct ScriptTool {
    std::string name, help;
    int ref = LUA_NOREF;
    ModState* owner = nullptr;
};
std::vector<ModState*> s_states;
std::vector<ScriptTool> s_tools;
int s_toolSel = 0;
int s_errors = 0;
int s_depth = 0;  // explode() inside onExplosion() may recurse: cap it
float s_time = 0;
const size_t MEM_CAP = 64u << 20;
const long long STEP_CAP = 20000000;  // VM instructions per callback (~0.1-0.3 s)

ModState* stateOf(lua_State* L) {
    void* ud;
    lua_getallocf(L, &ud);
    return (ModState*)ud;
}
void* alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    ModState* st = (ModState*)ud;
    if (!ptr) osize = 0;
    if (nsize == 0) {
        st->mem -= osize;
        free(ptr);
        return nullptr;
    }
    if (st->mem - osize + nsize > MEM_CAP) return nullptr;  // out of memory error inside Lua
    void* np = realloc(ptr, nsize);
    if (np) st->mem = st->mem - osize + nsize;
    return np;
}
void hook(lua_State* L, lua_Debug*) {
    ModState* st = stateOf(L);
    st->steps += 10000;
    if (st->steps > STEP_CAP) luaL_error(L, "script ran too long (endless loop?)");
}
void report(ModState* st, const char* what) {
    const char* err = lua_tostring(st->L, -1);
    char buf[400];
    snprintf(buf, sizeof(buf), "Mod %s: %s: %s", st->name.c_str(), what, err ? err : "error");
    modLog(buf);
    if (st->errors < 3) message(buf);
    st->errors++;
    s_errors++;
    lua_pop(st->L, 1);
}
// calls global function `fn` with n numbers already pushed after it
bool call(ModState* st, const char* fn, int nargs) {
    lua_State* L = st->L;
    st->steps = 0;
    if (lua_pcall(L, nargs, 0, 0) != LUA_OK) {
        report(st, fn);
        return false;
    }
    return true;
}
bool getGlobalFn(ModState* st, const char* fn) {
    if (st->errors > 20) return false;  // a mod that keeps failing is left alone
    lua_getglobal(st->L, fn);
    if (lua_isfunction(st->L, -1)) return true;
    lua_pop(st->L, 1);
    return false;
}

float num(lua_State* L, int i) { return (float)luaL_checknumber(L, i); }
float optnum(lua_State* L, int i, float d) { return (float)luaL_optnumber(L, i, d); }
V3 vec(lua_State* L, int i) { return V3(num(L, i), num(L, i + 1), num(L, i + 2)); }

// ---- the game API
int l_message(lua_State* L) {
    message(luaL_checkstring(L, 1));
    return 0;
}
int l_log(lua_State* L) {
    std::string s = "[" + stateOf(L)->name + "] ";
    int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        s += luaL_tolstring(L, i, nullptr);
        lua_pop(L, 1);
        if (i < n) s += " ";
    }
    modLog(s.c_str());
    return 0;
}
int l_explode(lua_State* L) {
    V3 p = vec(L, 1);
    float r = std::max(0.5f, std::min(40.f, optnum(L, 4, 8.f)));
    int power = (int)std::max(1.f, std::min(6.f, optnum(L, 5, 6.f)));
    if (s_depth < 3) explode(p, r, power, 700.f * r + 2000.f);
    return 0;
}
int l_ignite(lua_State* L) {
    lua_pushinteger(L, igniteSphere(vec(L, 1), std::min(30.f, optnum(L, 4, 4.f)), 0.8f));
    return 1;
}
int l_extinguish(lua_State* L) {
    lua_pushinteger(L, extinguishSphere(vec(L, 1), std::min(40.f, optnum(L, 4, 6.f))));
    return 1;
}
int l_getVoxel(lua_State* L) {
    lua_pushinteger(L, W->get((int)std::floor(num(L, 1)), (int)std::floor(num(L, 2)), (int)std::floor(num(L, 3))));
    return 1;
}
void setBox(int x0, int y0, int z0, int x1, int y1, int z1, int m) {
    if (m < 0 || m >= M_COUNT) return;
    x0 = std::max(0, x0); y0 = std::max(1, y0); z0 = std::max(0, z0);  // never through the bedrock floor
    x1 = std::min(WX - 1, x1); y1 = std::min(WY - 1, y1); z1 = std::min(WZ - 1, z1);
    if (x1 < x0 || y1 < y0 || z1 < z0) return;
    for (int y = y0; y <= y1; y++)
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                if (m && g_cellBlocked && g_cellBlocked(x, y, z)) continue;
                W->setRaw(x, y, z, (uint8_t)m, makeShade((int)(hash3(x, y, z) % 4), 28 + (int)(hash3(x, z, y) % 8)));
            }
    W->markDirtyBox(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
    if (m == 0) detachRegion(x0 - 2, y0 - 2, z0 - 2, x1 + 2, y1 + 2, z1 + 2);
    structQueue(x0, y0, z0, x1, y1, z1, 0.4f);
    powerDirty();
}
int l_setVoxel(lua_State* L) {
    int x = (int)std::floor(num(L, 1)), y = (int)std::floor(num(L, 2)), z = (int)std::floor(num(L, 3));
    setBox(x, y, z, x, y, z, (int)luaL_checkinteger(L, 4));
    return 0;
}
int l_fillBox(lua_State* L) {
    int x0 = (int)num(L, 1), y0 = (int)num(L, 2), z0 = (int)num(L, 3), x1 = (int)num(L, 4), y1 = (int)num(L, 5), z1 = (int)num(L, 6);
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    if (z0 > z1) std::swap(z0, z1);
    if ((long long)(x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > 4000000) return luaL_error(L, "fillBox: box too big (max 4 million voxels)");
    setBox(x0, y0, z0, x1, y1, z1, (int)luaL_checkinteger(L, 7));
    return 0;
}
int l_playerPos(lua_State* L) {
    lua_pushnumber(L, P.p.x); lua_pushnumber(L, P.p.y); lua_pushnumber(L, P.p.z);
    return 3;
}
int l_setPlayerPos(lua_State* L) {
    P.p = vec(L, 1);
    P.v = V3(0, 0, 0);
    return 0;
}
int l_look(lua_State* L) {
    V3 e = eyePos(), d = camForward();
    lua_pushnumber(L, e.x); lua_pushnumber(L, e.y); lua_pushnumber(L, e.z);
    lua_pushnumber(L, d.x); lua_pushnumber(L, d.y); lua_pushnumber(L, d.z);
    return 6;
}
int l_raycast(lua_State* L) {
    V3 o = vec(L, 1), d = vec(L, 4);
    float maxT = std::min(2000.f, optnum(L, 7, 200.f));
    if (length(d) < 1e-6f) return 0;
    RayHit h;
    if (!raycastAll(o, normalize(d), maxT, h)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushboolean(L, 1);
    lua_pushnumber(L, h.pos.x); lua_pushnumber(L, h.pos.y); lua_pushnumber(L, h.pos.z);
    lua_pushinteger(L, h.mat);
    lua_pushinteger(L, h.bodyId);
    return 6;
}
int l_spawnModel(lua_State* L) {
    const VoxModel* m = findModel(luaL_checkstring(L, 1));
    Body* b = m ? spawnModel(*m, vec(L, 2)) : nullptr;
    lua_pushinteger(L, b ? b->id : 0);
    return 1;
}
int l_push(lua_State* L) {
    Body* b = findBody((int)luaL_checkinteger(L, 1));
    if (b) {
        V3 dv = vec(L, 2);
        float l = length(dv);
        if (l > 2000.f) dv = dv * (2000.f / l);
        b->v += dv;
        wakeBody(*b);
    }
    return 0;
}
int l_setTune(lua_State* L) {
    setTuneValue(luaL_checkstring(L, 1), num(L, 2));
    return 0;
}
int l_getTune(lua_State* L) {
    lua_pushnumber(L, tune(luaL_checkstring(L, 1), optnum(L, 2, 0.f)));
    return 1;
}
int l_time(lua_State* L) {
    lua_pushnumber(L, s_time);
    return 1;
}
int l_setWeather(lua_State* L) {
    S.weather = std::max(0, std::min(WE_COUNT - 1, (int)luaL_checkinteger(L, 1)));
    return 0;
}
int l_setTimeOfDay(lua_State* L) {
    S.timeOfDay = std::fmod(std::max(0.f, num(L, 1)), 24.f);
    return 0;
}
int l_powered(lua_State* L) {
    lua_pushboolean(L, poweredNear(vec(L, 1), (int)optnum(L, 4, 1.f)));
    return 1;
}
int l_sound(lua_State* L) {
    const char* nm = luaL_checkstring(L, 1);
    for (int s = 0; s < SND_COUNT; s++)
        if (!strcmp(nm, soundName(s))) {
            if (lua_gettop(L) >= 4) playAt(s, vec(L, 2), optnum(L, 5, 1.f), optnum(L, 6, 1.f));
            else play2D(s, optnum(L, 2, 1.f), optnum(L, 3, 1.f));
        }
    return 0;
}
int l_effect(lua_State* L) {  // kind: "smoke", "fire", "spark"
    std::string k = luaL_checkstring(L, 1);
    V3 p = vec(L, 2);
    float sz = optnum(L, 5, 1.f);
    if (k == "smoke") spawnEffect(p, V3(frnd2(), 2.f, frnd2()), 2.f, 1.5f * sz, 160, 160, 160, 1);
    else if (k == "fire") spawnEffect(p, V3(frnd2(), 3.f, frnd2()), 0.5f, 0.8f * sz, 255, 160, 60, 2);
    else spawnEffect(p, randDir() * 12.f, 0.4f, 0.25f * sz, 255, 220, 140, 3);
    return 0;
}
int l_registerTool(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const char* help = luaL_optstring(L, 2, "");
    luaL_checktype(L, 3, LUA_TFUNCTION);
    if (s_tools.size() >= 64) return luaL_error(L, "too many tools");
    lua_pushvalue(L, 3);
    ScriptTool t;
    t.name = name;
    t.help = help;
    t.ref = luaL_ref(L, LUA_REGISTRYINDEX);
    t.owner = stateOf(L);
    s_tools.push_back(t);
    return 0;
}
int l_material(lua_State* L) {  // material id by name ("brick"), nil if unknown
    std::string n = luaL_checkstring(L, 1);
    for (auto& c : n) c = (char)tolower((unsigned char)c);
    for (int m = 0; m < M_COUNT; m++) {
        std::string mn = g_mats[m].name ? g_mats[m].name : "";
        for (auto& c : mn) c = (char)tolower((unsigned char)c);
        if (mn == n) {
            lua_pushinteger(L, m);
            return 1;
        }
    }
    return 0;
}
// ---- enemies
float fieldNum(lua_State* L, int t, const char* k, float def) {
    lua_getfield(L, t, k);
    float v = lua_isnumber(L, -1) ? (float)lua_tonumber(L, -1) : def;
    lua_pop(L, 1);
    return v;
}
int fieldTri(lua_State* L, int t, const char* k) {  // true 1, false 0, missing -1
    lua_getfield(L, t, k);
    int v = lua_isnil(L, -1) ? -1 : lua_toboolean(L, -1) ? 1 : 0;
    lua_pop(L, 1);
    return v;
}
std::string fieldStr(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    return v;
}
int matByName(std::string n) {
    for (auto& c : n) c = c == '_' ? ' ' : (char)tolower((unsigned char)c);
    for (int m = 1; m < M_COUNT; m++) {
        std::string mn = g_mats[m].name ? g_mats[m].name : "";
        for (auto& c : mn) c = (char)tolower((unsigned char)c);
        if (mn == n) return m;
    }
    return 0;
}
int typeByName(const char* n) {
    for (size_t i = 0; i < g_enemyTypes.size(); i++)
        if (g_enemyTypes[i].name == n) return (int)i;
    return -1;
}
// game.defineEnemy("Name", {kind = "chaser", hp = 60, speed = 28, ... spawn = {where = "near_player", ...}})
int l_defineEnemy(lua_State* L) {
    EnemyType t;
    t.name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    std::string kind = fieldStr(L, 2, "kind");
    if (!kind.empty()) {
        t.kind = -1;
        for (int k = 0; k < EK_COUNT; k++)
            if (kind == ENEMY_KIND_NAMES[k]) t.kind = k;
        if (t.kind < 0) return luaL_error(L, "defineEnemy: unknown kind '%s' (chaser, shooter, bomber, repairer)", kind.c_str());
    }
    if (t.kind == EK_SHOOTER) { t.range = 90; t.damage = 6; t.attackRate = 0.8f; t.col[0] = 60; t.col[1] = 70; t.col[2] = 110; }
    if (t.kind == EK_BOMBER) { t.hp = 30; t.speed = 34; t.range = 3; t.col[0] = 170; t.col[1] = 150; t.col[2] = 40; }
    if (t.kind == EK_REPAIRER) { t.hp = 80; t.speed = 22; t.damage = 0; t.col[0] = 220; t.col[1] = 170; t.col[2] = 40; }
    auto clampf = [](float v, float a, float b) { return std::max(a, std::min(b, v)); };
    t.hp = clampf(fieldNum(L, 2, "hp", t.hp), 1, 100000);
    t.speed = clampf(fieldNum(L, 2, "speed", t.speed), 0, 200);
    t.damage = clampf(fieldNum(L, 2, "damage", t.damage), 0, 1000);
    t.range = clampf(fieldNum(L, 2, "range", t.range), 0.5f, 400);
    t.attackRate = clampf(fieldNum(L, 2, "attackRate", t.attackRate), 0.05f, 60);
    t.sight = clampf(fieldNum(L, 2, "sight", t.sight), 0, 2000);
    t.size = clampf(fieldNum(L, 2, "size", t.size), 0.4f, 4.f);
    t.accuracy = clampf(fieldNum(L, 2, "accuracy", t.accuracy), 0, 1);
    t.explodeOnDeath = clampf(fieldNum(L, 2, "explodeOnDeath", 0), 0, 30);
    t.repairRadius = clampf(fieldNum(L, 2, "repairRadius", t.repairRadius), 5, 200);
    t.repairRate = clampf(fieldNum(L, 2, "repairRate", t.repairRate), 0.2f, 200);
    t.flying = fieldTri(L, 2, "flying") == 1;
    t.breakWalls = fieldTri(L, 2, "breakWalls") == 1;
    t.fireproof = fieldTri(L, 2, "fireproof") == 1;
    lua_getfield(L, 2, "color");
    if (lua_istable(L, -1))
        for (int i = 0; i < 3; i++) {
            lua_rawgeti(L, -1, i + 1);
            t.col[i] = (uint8_t)clampf((float)lua_tonumber(L, -1), 0, 255);
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
    lua_getfield(L, 2, "spawn");
    if (lua_istable(L, -1)) {
        int s = lua_gettop(L);
        std::string where = fieldStr(L, s, "where");
        t.where = WH_NEAR_PLAYER;
        if (!where.empty()) {
            t.where = -1;
            for (int k = 0; k < WH_COUNT; k++)
                if (where == ENEMY_WHERE_NAMES[k]) t.where = k;
            if (t.where < 0) return luaL_error(L, "defineEnemy: unknown spawn.where '%s'", where.c_str());
        }
        t.minDist = clampf(fieldNum(L, s, "minDist", t.minDist), 0, 3000);
        t.maxDist = clampf(fieldNum(L, s, "maxDist", t.maxDist), t.minDist, 3000);
        t.maxAlive = (int)clampf(fieldNum(L, s, "max", (float)t.maxAlive), 0, 64);
        t.group = (int)clampf(fieldNum(L, s, "group", (float)t.group), 1, 16);
        t.interval = clampf(fieldNum(L, s, "interval", t.interval), 0.5f, 3600);
        t.chance = clampf(fieldNum(L, s, "chance", t.chance), 0, 1);
        t.night = fieldTri(L, s, "night");
        t.rain = fieldTri(L, s, "rain");
        t.afterDestroyed = (long long)clampf(fieldNum(L, s, "afterDestroyed", 0), 0, 1e9f);
        t.afterTime = clampf(fieldNum(L, s, "afterTime", 0), 0, 1e6f);
        std::string om = fieldStr(L, s, "onMaterial");
        if (!om.empty() && !(t.onMat = matByName(om))) return luaL_error(L, "defineEnemy: unknown material '%s'", om.c_str());
    }
    lua_pop(L, 1);
    t.timer = std::max(2.f, t.interval * 0.5f);
    lua_pushboolean(L, enemyDefine(t) >= 0);
    return 1;
}
int l_spawnEnemy(lua_State* L) {
    int ti = typeByName(luaL_checkstring(L, 1));
    if (ti < 0) return luaL_error(L, "spawnEnemy: no enemy type '%s' (define it first)", lua_tostring(L, 1));
    int id = enemySpawn(ti, vec(L, 2));
    if (id < 0) return 0;
    lua_pushinteger(L, id);
    return 1;
}
void pushEnemy(lua_State* L, const Enemy& e) {
    lua_createtable(L, 0, 8);
    lua_pushinteger(L, e.id); lua_setfield(L, -2, "id");
    lua_pushstring(L, g_enemyTypes[e.type].name.c_str()); lua_setfield(L, -2, "type");
    lua_pushnumber(L, e.p.x); lua_setfield(L, -2, "x");
    lua_pushnumber(L, e.p.y); lua_setfield(L, -2, "y");
    lua_pushnumber(L, e.p.z); lua_setfield(L, -2, "z");
    lua_pushnumber(L, e.hp); lua_setfield(L, -2, "hp");
    lua_pushboolean(L, e.seen); lua_setfield(L, -2, "seesPlayer");
}
int l_enemies(lua_State* L) {  // all living enemies (optionally of one type)
    const char* only = luaL_optstring(L, 1, nullptr);
    lua_newtable(L);
    int n = 0;
    for (auto& e : g_enemies)
        if (!e.dead && (!only || g_enemyTypes[e.type].name == only)) {
            pushEnemy(L, e);
            lua_rawseti(L, -2, ++n);
        }
    return 1;
}
int l_enemy(lua_State* L) {
    Enemy* e = enemyById((int)luaL_checkinteger(L, 1));
    if (!e) return 0;
    pushEnemy(L, *e);
    return 1;
}
int l_damageEnemy(lua_State* L) {
    enemyDamage((int)luaL_checkinteger(L, 1), num(L, 2), V3(0, 0, 0));
    return 0;
}
int l_removeEnemy(lua_State* L) {
    if (Enemy* e = enemyById((int)luaL_checkinteger(L, 1))) e->dead = true;
    return 0;
}
int l_setEnemyGoal(lua_State* L) {  // walk there (chasers, shooters, bombers)
    if (Enemy* e = enemyById((int)luaL_checkinteger(L, 1))) {
        e->lastSeen = vec(L, 2);
        e->hasGoal = true;
    }
    return 0;
}
int l_setEnemyHome(lua_State* L) {  // where it wanders, and the area a repairer looks after
    if (Enemy* e = enemyById((int)luaL_checkinteger(L, 1))) e->home = vec(L, 2);
    return 0;
}
int l_playerHealth(lua_State* L) {
    lua_pushnumber(L, P.hp);
    lua_pushnumber(L, PLAYER_MAX_HP);
    lua_pushboolean(L, P.deadT > 0);
    return 3;
}
int l_setPlayerHealth(lua_State* L) {
    if (P.deadT <= 0) P.hp = std::max(1.f, std::min(PLAYER_MAX_HP, num(L, 1)));
    return 0;
}
int l_hurtPlayer(lua_State* L) {
    playerHurt(num(L, 1), luaL_optstring(L, 2, stateOf(L)->name.c_str()), P.p);
    return 0;
}
int l_print(lua_State* L) { return l_log(L); }

const luaL_Reg API[] = {
    {"message", l_message}, {"log", l_log}, {"explode", l_explode}, {"ignite", l_ignite}, {"extinguish", l_extinguish},
    {"getVoxel", l_getVoxel}, {"setVoxel", l_setVoxel}, {"fillBox", l_fillBox}, {"playerPos", l_playerPos},
    {"setPlayerPos", l_setPlayerPos}, {"look", l_look}, {"raycast", l_raycast}, {"spawnModel", l_spawnModel},
    {"push", l_push}, {"setTune", l_setTune}, {"getTune", l_getTune}, {"time", l_time}, {"setWeather", l_setWeather},
    {"setTimeOfDay", l_setTimeOfDay}, {"powered", l_powered}, {"sound", l_sound}, {"effect", l_effect},
    {"registerTool", l_registerTool}, {"material", l_material},
    {"defineEnemy", l_defineEnemy}, {"spawnEnemy", l_spawnEnemy}, {"enemies", l_enemies}, {"enemy", l_enemy},
    {"damageEnemy", l_damageEnemy}, {"removeEnemy", l_removeEnemy}, {"setEnemyGoal", l_setEnemyGoal}, {"setEnemyHome", l_setEnemyHome},
    {"playerHealth", l_playerHealth}, {"setPlayerHealth", l_setPlayerHealth}, {"hurtPlayer", l_hurtPlayer}, {nullptr, nullptr}};

ModState* startOne(const ModInfo& mi) {
    ModState* st = new ModState();
    st->name = mi.dir;
    lua_State* L = lua_newstate(alloc, st);
    if (!L) {
        delete st;
        return nullptr;
    }
    st->L = L;
    // safe libraries only
    const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
                             {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}, {LUA_COLIBNAME, luaopen_coroutine}};
    for (auto& l : libs) {
        luaL_requiref(L, l.name, l.func, 1);
        lua_pop(L, 1);
    }
    for (const char* bad : {"dofile", "loadfile", "load", "require", "collectgarbage"}) {
        lua_pushnil(L);
        lua_setglobal(L, bad);
    }
    lua_pushcfunction(L, l_print);
    lua_setglobal(L, "print");
    luaL_newlib(L, API);
    lua_setglobal(L, "game");
    // material ids: mat.brick, mat.wire, ...
    lua_newtable(L);
    for (int m = 0; m < M_COUNT; m++) {
        if (!g_mats[m].name) continue;
        std::string n = g_mats[m].name;
        for (auto& c : n) c = c == ' ' ? '_' : (char)tolower((unsigned char)c);
        lua_pushinteger(L, m);
        lua_setfield(L, -2, n.c_str());
    }
    lua_setglobal(L, "mat");
    lua_sethook(L, hook, LUA_MASKCOUNT, 10000);
    // read the file ourselves and compile it as text only (no precompiled bytecode)
    std::string path = "mods\\" + mi.dir + "\\main.lua";
    FILE* f = fopen(path.c_str(), "rb");
    std::string src;
    if (f) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && src.size() < (4u << 20)) src.append(buf, n);
        fclose(f);
    }
    st->steps = 0;
    std::string chunk = "@" + path;
    if (luaL_loadbufferx(L, src.data(), src.size(), chunk.c_str(), "t") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) {
        report(st, "load");
        st->errors = 100;  // never call into a script that did not load
    }
    return st;
}
}  // namespace

void scriptsStart() {
    scriptsStop();
    for (auto& mi : g_mods)
        if (mi.enabled && mi.script)
            if (ModState* st = startOne(mi)) s_states.push_back(st);
    for (auto* st : s_states)
        if (getGlobalFn(st, "onInit")) call(st, "onInit", 0);
}

void scriptsStop() {
    for (auto* st : s_states) {
        lua_close(st->L);
        delete st;
    }
    s_states.clear();
    s_tools.clear();
    enemyTypesClear();
    s_toolSel = 0;
}

void scriptsTick(float dt) {
    s_time += dt;
    for (auto* st : s_states)
        if (getGlobalFn(st, "onTick")) {
            lua_pushnumber(st->L, dt);
            call(st, "onTick", 1);
        }
}

void scriptsOnExplosion(V3 c, float r) {
    if (s_depth >= 3) return;
    s_depth++;
    for (auto* st : s_states)
        if (getGlobalFn(st, "onExplosion")) {
            lua_pushnumber(st->L, c.x); lua_pushnumber(st->L, c.y); lua_pushnumber(st->L, c.z); lua_pushnumber(st->L, r);
            call(st, "onExplosion", 4);
        }
    s_depth--;
}

void scriptsOnEnemyDeath(int id, const char* type, V3 p) {
    if (s_depth >= 3) return;
    s_depth++;
    for (auto* st : s_states)
        if (getGlobalFn(st, "onEnemyDeath")) {
            lua_pushinteger(st->L, id); lua_pushstring(st->L, type);
            lua_pushnumber(st->L, p.x); lua_pushnumber(st->L, p.y); lua_pushnumber(st->L, p.z);
            call(st, "onEnemyDeath", 5);
        }
    s_depth--;
}
void scriptsOnPlayerDeath(const char* cause) {
    for (auto* st : s_states)
        if (getGlobalFn(st, "onPlayerDeath")) {
            lua_pushstring(st->L, cause);
            call(st, "onPlayerDeath", 1);
        }
}

void scriptsOnReset() {
    for (auto* st : s_states)
        if (getGlobalFn(st, "onReset")) call(st, "onReset", 0);
}

const char* scriptToolName() { return s_tools.empty() ? "no mod tools" : s_tools[s_toolSel % s_tools.size()].name.c_str(); }
int scriptErrorCount() { return s_errors; }

void scriptToolUse(bool lmbPressed, bool rmbPressed, bool lmbDown, V3 eye, V3 dir) {
    (void)lmbDown;
    if (s_tools.empty()) {
        if (lmbPressed || rmbPressed) message("No mod tools: enable a mod with a script that calls game.registerTool");
        return;
    }
    if (rmbPressed) {
        s_toolSel = (s_toolSel + 1) % (int)s_tools.size();
        char b[200];
        snprintf(b, sizeof(b), "%s - %s", s_tools[s_toolSel].name.c_str(), s_tools[s_toolSel].help.c_str());
        message(b);
    }
    if (!lmbPressed) return;
    ScriptTool& t = s_tools[s_toolSel % s_tools.size()];
    ModState* st = t.owner;
    if (st->errors > 20) return;
    RayHit h;
    bool hit = raycastAll(eye, dir, 300.f, h);
    lua_rawgeti(st->L, LUA_REGISTRYINDEX, t.ref);
    if (hit) {
        lua_pushnumber(st->L, h.pos.x); lua_pushnumber(st->L, h.pos.y); lua_pushnumber(st->L, h.pos.z);
    } else {
        V3 p = eye + dir * 300.f;
        lua_pushnumber(st->L, p.x); lua_pushnumber(st->L, p.y); lua_pushnumber(st->L, p.z);
    }
    lua_pushboolean(st->L, hit);
    call(st, t.name.c_str(), 4);
}
