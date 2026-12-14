// Shared game state between gameplay, rendering, UI and the main loop.
#pragma once
#include "gl_min.h"
#include "physics.h"
#include "vehicle.h"
#include "world.h"
#include <string>
#include <vector>

// ---------------------------------------------------------------- input / window
extern HWND g_hwnd;
extern int g_w, g_h;
extern bool g_keys[256], g_keysPrev[256];
extern bool g_lmb, g_rmb, g_lmbPrev, g_rmbPrev;
extern bool g_captured;
extern float g_mdx, g_mdy;
extern int g_mx, g_my;  // cursor position (client coords) for menus
extern int g_wheel;
extern bool g_fullscreen;
extern bool g_running;
bool pressed(int vk);
void setCapture(bool c);
void toggleFullscreen();

// ---------------------------------------------------------------- state
enum GameState { GS_MENU, GS_PLAY, GS_PAUSE, GS_INVENTORY, GS_EDITOR, GS_EDITOR_MENU };
extern int g_state;
extern int g_menuPage;  // 0 main / pause list, 1 settings
bool saveMap(const char* path);
bool loadMap(const char* path);
bool mapFileExists(const char* path);
bool mapDims(const char* path, int& wx, int& wz);

// ---------------------------------------------------------------- world slots (worlds.cpp)
const int MAX_WORLDS = 10, NWSIZES = 4;
extern const int WORLD_SIZES[NWSIZES][2];
extern const char* WORLD_SIZE_NAMES[NWSIZES];
extern const char* WORLD_TYPE_NAMES[3];
struct WorldSlot {
    bool used = false;
    std::string name;
    int size = 1;       // index in WORLD_SIZES
    int type = 0;       // 0 random, 1 classic city, 2 imported
    uint32_t seed = 1;
    std::string created;
    long long bytes = 0;  // map file size (0 = not generated yet)
};
extern WorldSlot g_slots[MAX_WORLDS];
extern int g_curSlot;  // world being played / edited (-1 = built-in city, tests)
void worldsInit();
void worldsScan();
int worldLast();
int worldFreeSlot();
bool worldDimsMatch(int i);
bool worldOpen(int i);  // false: needs a restart (other size) - already started
void worldGenerate(int i);
int worldCreate(const char* name, int size, int type, uint32_t seed);
void worldRename(int i, const char* name);
bool worldDelete(int i);
int worldDuplicate(int i);
int worldImportDialog();  // slot, or -1 full, -2 not a map, -3 too big, -4 cancelled
std::string worldMapPath(int i);
void relaunchInto(int slot);
void settingsSave();
void settingsLoad();
// typed characters (WM_CHAR) for text fields
extern char g_typed[64];
extern int g_typedN;

enum Weather { WE_CLEAR, WE_CLOUDY, WE_RAIN, WE_STORM, WE_FOG, WE_HURRICANE, WE_COUNT };
struct Settings {
    int weather = WE_CLEAR;
    float timeOfDay = 15.f;  // hours
    bool timeFlows = false;
    float fog = 0.25f;       // 0..1
    float sens = 1.f;
    float volume = 0.8f;
    float fov = 72.f;
    int quality = 1;         // 0 low, 1 medium, 2 high
    bool gi = true;          // bounce light
    bool volumetric = true;  // light shafts / fog in-scattering
    bool ssr = true;         // screen-space reflections
    bool ssao = true;
    bool bloom = true;
    bool aa = true;          // FXAA (used when TAA is off)
    bool taa = true;         // temporal anti-aliasing
    bool dynQuality = true;  // lower reflection / fog resolution and far detail when the frame rate drops
    bool motionBlur = true;  // camera motion blur
    bool camShake = true;    // head bob, landing dip, explosion / vehicle / wind shake
    float exposure = 1.f;
    bool showFps = false;  // debug mode (F3): fps, stats, block info, help
    bool playerDamage = true;  // the player can be hurt and die (off: sandbox god mode)
};
extern Settings S;

// derived environment for the current frame
struct Env {
    V3 sunDir;        // direction the main light comes from (sun or moon)
    V3 sunCol;        // its colour * intensity
    V3 skyAmb;        // sky ambient colour
    float night;      // 0 day .. 1 night
    float clouds;     // cloud coverage 0..1
    float rain;       // rain intensity 0..1
    float fogDens;
    float lightning;  // flash 0..1
    V3 wind;          // wind velocity (voxels/s, horizontal)
};
// a lightning bolt being drawn (sky -> strike point)
struct Bolt {
    V3 a, b;
    float t = 0;  // seconds left on screen
    uint32_t seed = 1;
};
extern Bolt g_bolt;
extern Env E;
void updateEnvironment(float dt);

// ---------------------------------------------------------------- player
struct Player {
    V3 p, v;
    float yaw = 0, pitch = 0;
    bool ground = false;
    bool fly = false;
    bool swim = false;
    int vehicle = -1;  // index into g_vehicles while driving
    float hp = 100.f;       // health (enemies, fire, burning fuel, explosions)
    float deadT = 0;        // > 0: dead, seconds until respawn
    float sinceHurt = 10.f; // health comes back a while after the last hit
};
extern Player P;
const float PHW = 2.3f, PH = 15.5f, PEYE = 14.2f;  // ~1.55 m tall, fits doors (2.1 m) and narrow corridors
const float GRAV = 98.f;

// ---------------------------------------------------------------- tools
enum Tool {
    T_HAMMER, T_RIFLE, T_SHOTGUN, T_ROCKET, T_BOMB, T_C4, T_TORCH, T_LASER, T_FLAME, T_EXTING,
    T_GRAB, T_IMPULSE, T_PLANK, T_ROPE, T_SPAWN,
    T_SMG, T_SNIPER, T_GRENADE, T_RAILGUN, T_MOLOTOV, T_AIRSTRIKE, T_CIRCUIT, T_MODTOOL,
    T_JERRYCAN, T_BUCKET, T_WIRE, T_LEVER, T_BUTTON, T_LAMP, T_COUNT
};
struct ToolInfo {
    const char* name;
    const char* help;
    int category;  // 0 weapons, 1 explosives, 2 tools, 3 physics, 4 building, 5 circuits
    const char* icon[8];
};
extern const ToolInfo TOOLS[T_COUNT];
const int NCATEGORIES = 6;
extern const char* CATEGORY_NAMES[NCATEGORIES];
extern float g_canLiters, g_bucketLiters;  // jerrycan (fuel) and bucket (water) contents
extern int g_hotbar[10];
extern int g_slot;
int curTool();
extern float g_toolFuel;
extern float g_throwCharge;  // 0..1 while a throw is being wound up (-1 = none)  // fuel of the blowtorch / flamethrower canister 0..1
bool nearFuelPump(V3 p);

struct Proj {
    V3 p, v;
    float fuse;
    int type;  // 0 rocket, 1 bomb, 2 grenade, 3 molotov, 4 tank shell, 5 air-strike bomb, 6 air-strike marker, 7 bullet
    bool dead = false;
    float rad = 0.6f;  // collision radius
    // bullets: muzzle speed, damage at full energy, tool power, push, walls it can still pierce
    float v0 = 0, dmg = 0, imp = 0;
    int power = 0, pierce = 0;
    int kind = 0;  // bullets: 0 rifle, 1 pellet, 2 smg, 3 sniper (tracer colour / sound)
};
extern std::vector<Proj> g_projs;
struct Charge {
    V3 p, g;
    int bodyId;
    float fuse;
    bool armed;
    bool dead = false;
};
extern std::vector<Charge> g_charges;

extern float g_cooldown, g_flash, g_toolKick, g_fps, g_msgT, g_timeScale;
extern V3 g_flashPos;
extern bool g_showHelp;
extern char g_msg[160];
extern int g_grabId, g_handId, g_groundBodyId;
extern bool g_beamOn;
extern V3 g_beamEnd;
// building tools
extern bool g_plankStarted;
extern V3 g_plankA;
extern int g_plankMat;  // index into PLANK_MATS
extern int g_ropeStage;
extern V3 g_ropeA;
extern int g_ropeBody;
extern int g_spawnKind;
extern const char* PLANK_NAMES[3];
extern const char* SPAWN_NAMES[5];

void message(const char* s);
V3 camForward();
V3 eyePos();
void resetGame();
void updatePlayer(float dt);
void useTool(float dt);
void updateProjectiles(float dt);
void updateGameplay(float dt);
void explode(V3 c, float R, int power, float strength);

// ---------------------------------------------------------------- circuits (power.cpp)
// Wire voxels (M_WIRE) carry power from levers and buttons; lamps light up and C4 goes off when powered.
enum CircuitMode { CM_WIRE, CM_LEVER, CM_BUTTON, CM_LAMP, CM_REMOVE, CM_COUNT };
extern int g_circuitMode;
extern const char* CIRCUIT_NAMES[CM_COUNT];
extern std::vector<uint32_t> g_poweredCells;  // world indices of powered wire voxels (for drawing)
void powerReset();
void powerUpdate(float dt);
void powerDirty();                      // wires changed: recompute soon
bool poweredNear(V3 p, int reach);      // a powered wire or an active switch within reach cells
int devicePick(V3 eye, V3 dir, float maxT);
void deviceUse(int i);                  // E on a lever / button
bool devicePlace(int type, V3 eye, V3 dir);
bool circuitRemove(V3 eye, V3 dir);
void wirePaint(V3 eye, V3 dir, bool held);
V3 deviceCenter(const DeviceDef& d);

// ---------------------------------------------------------------- mods (mods.cpp, script.cpp)
// Value a mod can override with [tune] in mod.ini or game.setTune() in Lua; def = built-in value.
float tune(const char* key, float def);
extern char g_modMapPath[260];  // map of a mod being played ("" = normal maps)
void modsInit();
void modsReload();  // revert everything to defaults and apply the enabled mods again
struct ModInfo {
    std::string dir, title, desc;
    bool enabled = true, script = false;
    int nModels = 0, nSounds = 0, nTunes = 0, nMats = 0;
    std::vector<std::string> maps;
};
extern std::vector<ModInfo> g_mods;
void modsSaveEnabled();
struct VoxModel {
    std::string name;
    int sx = 0, sy = 0, sz = 0;
    std::vector<VoxRec> vox;
};
extern std::vector<VoxModel> g_models;  // MagicaVoxel models from mods (spawner + editor prefabs)
const VoxModel* findModel(const char* name);
Body* spawnModel(const VoxModel& m, V3 center);
// Lua
void scriptsStart();
void scriptsStop();
void scriptsTick(float dt);
void scriptsOnExplosion(V3 c, float r);
void scriptsOnReset();
void scriptsOnEnemyDeath(int id, const char* type, V3 p);
void scriptsOnPlayerDeath(const char* cause);
void scriptToolUse(bool lmbPressed, bool rmbPressed, bool lmbDown, V3 eye, V3 dir);
const char* scriptToolName();
int scriptErrorCount();

// ---------------------------------------------------------------- rendering / UI
struct Camera {
    V3 eye, fwd;
};
extern Camera g_cam;
extern GLuint g_fontBase, g_fontBig;
extern float g_fontW, g_bigW;
void initRender();
void rebuildDirtyChunks(int budget);
void render();
void drawText(float x, float y, const char* s, float r, float g, float b, float a = 1.f);
void drawTextBig(float x, float y, const char* s, float r, float g, float b, float a = 1.f);
void drawUI(float dt);  // HUD, menus, inventory
// immediate-mode UI helpers (pixel coordinates, valid inside drawUI)
void uiRect(float x, float y, float w, float h, float r, float g, float b, float a);
void uiFrame(float x, float y, float w, float h, float r, float g, float b, float a);
bool uiButton(const char* label, float x, float y, float w, float h, bool active = false);
bool uiHover(float x, float y, float w, float h);
float uiTextW(const char* s);
extern bool s_click;  // LMB went down this frame (cursor mode)

// ---------------------------------------------------------------- map editor
void editorEnter(bool fresh);
void editorUpdate(float dt);
bool editorPanelOpen();  // Tab panel open: the mouse stays free for clicking
void editorDrawWorld(const float* viewProj);  // brush preview (legacy GL, world space)
void editorDrawUI();
void editorMenuUI(float cx, float cy);
extern V3 g_edCam;
extern float g_edYaw, g_edPitch;
