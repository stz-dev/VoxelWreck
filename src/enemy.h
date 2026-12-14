// Enemies that mods define (game.defineEnemy in Lua): chasers, shooters, bombers and repairers,
// with their own stats and spawn rules. Also the player's health.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "vmath.h"

enum EnemyKind { EK_CHASER, EK_SHOOTER, EK_BOMBER, EK_REPAIRER, EK_COUNT };
extern const char* ENEMY_KIND_NAMES[EK_COUNT];
// where a type appears by itself (WH_NONE: only when a script calls game.spawnEnemy)
enum EnemyWhere { WH_NONE, WH_NEAR_PLAYER, WH_ANYWHERE, WH_ROOF, WH_STREET, WH_SPAWN, WH_DAMAGE, WH_COUNT };
extern const char* ENEMY_WHERE_NAMES[WH_COUNT];

struct EnemyType {
    std::string name;
    int kind = EK_CHASER;
    // stats
    float hp = 60, speed = 28, damage = 10, range = 6, attackRate = 1.f, sight = 220, size = 1.f, accuracy = 0.6f;
    uint8_t col[3] = {150, 40, 40};
    bool flying = false, breakWalls = false, fireproof = false;
    float explodeOnDeath = 0;               // radius, 0 = no
    float repairRadius = 45, repairRate = 8;  // repairers: area around their home and voxels per second
    // spawning
    int where = WH_NONE;
    float minDist = 70, maxDist = 180;
    int maxAlive = 4, group = 1;
    float interval = 12, chance = 1;
    int night = -1, rain = -1;  // -1 any, 0 only without, 1 only with
    long long afterDestroyed = 0;
    float afterTime = 0;
    int onMat = 0;  // only on top of this material (0 any)
    // runtime
    float timer = 3;
};

struct Enemy {
    int id = 0, type = 0;
    V3 p, v, home, goal, lastSeen;
    float hp = 1, yaw = 0, attackT = 0, thinkT = 0, stuckT = 0, detourT = 0, walk = 0, hurt = 0, burnT = 0, workT = 0, hitT = 0, fireT = 0;
    float detourYaw = 0;
    bool seen = false, ground = false, dead = false, hasGoal = false, working = false;
    int scan = 0, bestRec = -1;
    float bestD = 1e9f;
    V3 workAt;
};

extern std::vector<EnemyType> g_enemyTypes;
extern std::vector<Enemy> g_enemies;

int enemyDefine(const EnemyType& t);  // returns the type index (a type with the same name is replaced)
int enemySpawn(int type, V3 p);       // returns the enemy id, -1 if it cannot be placed
Enemy* enemyById(int id);
void enemyDamage(int id, float dmg, V3 push);
bool enemyRayHit(V3 o, V3 d, float maxT, float& t, int& id);  // the nearest enemy on a ray
int enemyRayDamage(V3 o, V3 d, float maxT, float dmg, bool all);  // hits the nearest (or all) on the ray
void enemiesExplosion(V3 c, float R);
void enemiesUpdate(float dt);
void enemiesReset();        // level restart: all enemies gone, spawn timers restart
void enemyTypesClear();     // mods reloaded
// the voxels that broke recently, so repairers can put them back
extern bool g_repairLogOn;
extern bool g_enemyAutoSpawn;
extern long long g_enemyRepaired;  // voxels put back by repairers  // spawn rules on (off in test runs)
void repairLogAdd(int wi, uint8_t m, uint8_t s);
inline void repairLog(int wi, uint8_t m, uint8_t s) {
    if (g_repairLogOn) repairLogAdd(wi, m, s);
}
// a cube list for the renderer: position, size, rotation, colour, glowing
typedef void (*EnemyCubeFn)(V3 p, float s, const Quat& q, uint8_t r, uint8_t g, uint8_t b, bool glow);
void enemiesDraw(EnemyCubeFn fn);

// ---- the player's health
const float PLAYER_MAX_HP = 100.f;
void playerHurt(float dmg, const char* cause, V3 from);
void playerHealthUpdate(float dt);  // fire, burning fuel, regeneration, death and respawn
bool playerDead();
extern float g_hurtFlash;           // red screen flash 0..1
extern const char* g_deathCause;
