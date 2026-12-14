// World slots: up to 10 saved worlds (worlds\world_N.ini + worlds\world_N.vxm), each with its own size
// (small .. huge) and generator (random / classic city / imported map). A world of another size than the
// one running needs other memory and GPU volumes: the game restarts itself straight into it.
// Also keeps the settings between runs (settings.ini).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include "game.h"
#include <commdlg.h>

const int WORLD_SIZES[NWSIZES][2] = {{512, 512}, {1024, 768}, {1536, 1024}, {2048, 1536}};
const char* WORLD_SIZE_NAMES[NWSIZES] = {"Small", "Medium", "Large", "Huge"};
const char* WORLD_TYPE_NAMES[3] = {"Random", "Classic city", "Imported"};
WorldSlot g_slots[MAX_WORLDS];
int g_curSlot = -1;

static std::string slotBase(int i) {
    char b[64];
    snprintf(b, sizeof(b), "worlds\\world_%d", i + 1);
    return b;
}
std::string worldMapPath(int i) { return slotBase(i) + ".vxm"; }
static std::string worldIniPath(int i) { return slotBase(i) + ".ini"; }
static std::string worldCalPath(int i) { return slotBase(i) + ".cal"; }

static void writeIni(int i) {
    CreateDirectoryA("worlds", nullptr);
    FILE* f = fopen(worldIniPath(i).c_str(), "w");
    if (!f) return;
    const WorldSlot& w = g_slots[i];
    fprintf(f, "name=%s\nsize=%d\ntype=%d\nseed=%u\ncreated=%s\n", w.name.c_str(), w.size, w.type, w.seed, w.created.c_str());
    fclose(f);
}

void worldsScan() {
    for (int i = 0; i < MAX_WORLDS; i++) {
        WorldSlot w;
        FILE* f = fopen(worldIniPath(i).c_str(), "r");
        if (f) {
            char line[512];
            w.used = true;
            while (fgets(line, sizeof(line), f)) {
                char* eq = strchr(line, '=');
                if (!eq) continue;
                *eq = 0;
                char* v = eq + 1;
                v[strcspn(v, "\r\n")] = 0;
                if (!strcmp(line, "name")) w.name = v;
                else if (!strcmp(line, "size")) w.size = std::max(0, std::min(NWSIZES - 1, atoi(v)));
                else if (!strcmp(line, "type")) w.type = std::max(0, std::min(2, atoi(v)));
                else if (!strcmp(line, "seed")) w.seed = (uint32_t)strtoul(v, nullptr, 10);
                else if (!strcmp(line, "created")) w.created = v;
            }
            fclose(f);
            if (w.name.empty()) w.name = "World " + std::to_string(i + 1);
            WIN32_FILE_ATTRIBUTE_DATA fa;
            if (GetFileAttributesExA(worldMapPath(i).c_str(), GetFileExInfoStandard, &fa))
                w.bytes = ((long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        }
        g_slots[i] = w;
    }
}

int worldFreeSlot() {
    for (int i = 0; i < MAX_WORLDS; i++)
        if (!g_slots[i].used) return i;
    return -1;
}

static std::string nowText() {
    time_t t = time(nullptr);
    char b[32];
    strftime(b, sizeof(b), "%Y-%m-%d %H:%M", localtime(&t));
    return b;
}

bool worldDimsMatch(int i) { return WORLD_SIZES[g_slots[i].size][0] == WX && WORLD_SIZES[g_slots[i].size][1] == WZ; }

// ---- restart into another world (other size)
void relaunchInto(int slot) {
    settingsSave();
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    char cmd[MAX_PATH + 64];
    snprintf(cmd, sizeof(cmd), "\"%s\" --world %d", exe, slot + 1);
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    char cwd[MAX_PATH];
    GetCurrentDirectoryA(MAX_PATH, cwd);
    if (CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, cwd, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        fflush(nullptr);
        TerminateProcess(GetCurrentProcess(), 0);
    }
    message("Could not restart the game");
}

static void rememberLast(int slot) {
    CreateDirectoryA("worlds", nullptr);
    if (FILE* f = fopen("worlds\\last.txt", "w")) {
        fprintf(f, "%d\n", slot + 1);
        fclose(f);
    }
}
int worldLast() {
    int v = 0;
    if (FILE* f = fopen("worlds\\last.txt", "r")) {
        if (fscanf(f, "%d", &v) != 1) v = 0;
        fclose(f);
    }
    return v - 1;
}

// builds the world of a slot that has no map file yet (new world) and saves it
void worldGenerate(int i) {
    const WorldSlot& w = g_slots[i];
    if (w.type == 1 && WX >= 1536 && WZ >= 1024) W->generate(1337);
    else W->generateRandom(w.seed);
    saveMap(worldMapPath(i).c_str());
}

// makes slot i the current world; false if the game has to restart for it (other size)
bool worldOpen(int i) {
    if (i < 0 || i >= MAX_WORLDS || !g_slots[i].used) return false;
    if (!worldDimsMatch(i)) {
        relaunchInto(i);
        return false;
    }
    g_curSlot = i;
    g_modMapPath[0] = 0;
    rememberLast(i);
    return true;
}

int worldCreate(const char* name, int size, int type, uint32_t seed) {
    int i = worldFreeSlot();
    if (i < 0) return -1;
    WorldSlot& w = g_slots[i];
    w = WorldSlot();
    w.used = true;
    w.name = name && name[0] ? name : "World " + std::to_string(i + 1);
    w.size = type == 1 ? 2 : size;  // the classic city is made for the large size
    w.type = type;
    w.seed = seed ? seed : (uint32_t)(GetTickCount() * 2654435761u) | 1;
    w.created = nowText();
    DeleteFileA(worldMapPath(i).c_str());
    DeleteFileA(worldCalPath(i).c_str());
    writeIni(i);
    return i;
}

void worldRename(int i, const char* name) {
    if (i < 0 || !g_slots[i].used || !name || !name[0]) return;
    g_slots[i].name = name;
    writeIni(i);
}

bool worldDelete(int i) {
    if (i < 0 || !g_slots[i].used) return false;
    DeleteFileA(worldMapPath(i).c_str());
    DeleteFileA(worldIniPath(i).c_str());
    DeleteFileA(worldCalPath(i).c_str());
    g_slots[i] = WorldSlot();
    if (g_curSlot == i) g_curSlot = -1;
    return true;
}

int worldDuplicate(int i) {
    int j = worldFreeSlot();
    if (i < 0 || j < 0 || !g_slots[i].used) return -1;
    g_slots[j] = g_slots[i];
    g_slots[j].name = g_slots[i].name + " (copy)";
    g_slots[j].created = nowText();
    CopyFileA(worldMapPath(i).c_str(), worldMapPath(j).c_str(), FALSE);
    CopyFileA(worldCalPath(i).c_str(), worldCalPath(j).c_str(), FALSE);
    writeIni(j);
    worldsScan();
    return j;
}

// smallest world size a map of wx x wz voxels fits into
static int sizeFor(int wx, int wz) {
    for (int s = 0; s < NWSIZES; s++)
        if (wx <= WORLD_SIZES[s][0] && wz <= WORLD_SIZES[s][1]) return s;
    return -1;
}

// copies a map file (any of our formats, any size up to huge) into a free slot
int worldImportFile(const char* path) {
    int wx = 0, wz = 0;
    if (!mapDims(path, wx, wz)) return -2;
    int s = sizeFor(wx, wz);
    if (s < 0) return -3;
    int i = worldFreeSlot();
    if (i < 0) return -1;
    CreateDirectoryA("worlds", nullptr);
    if (!CopyFileA(path, worldMapPath(i).c_str(), FALSE)) return -2;
    DeleteFileA(worldCalPath(i).c_str());
    WorldSlot& w = g_slots[i];
    w = WorldSlot();
    w.used = true;
    const char* base = strrchr(path, '\\');
    base = base ? base + 1 : path;
    w.name = base;
    size_t dot = w.name.rfind('.');
    if (dot != std::string::npos) w.name.resize(dot);
    w.size = s;
    w.type = 2;
    w.created = nowText();
    writeIni(i);
    worldsScan();
    return i;
}

int worldImportDialog() {
    char file[MAX_PATH] = "";
    OPENFILENAMEA ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = "VoxelWreck maps (*.vxm)\0*.vxm\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = "Import a world";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    setCapture(false);
    if (!GetOpenFileNameA(&ofn)) return -4;
    return worldImportFile(file);
}

// first start: maps saved by older versions become worlds, and there is always at least one world
void worldsInit() {
    worldsScan();
    bool any = false;
    for (auto& w : g_slots) any |= w.used;
    if (any) return;
    const char* old[5] = {"maps\\custom.vxm", "maps\\custom2.vxm", "maps\\custom3.vxm", "maps\\custom4.vxm", "maps\\custom5.vxm"};
    for (const char* p : old)
        if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) worldImportFile(p);
    worldsScan();
    int i = worldCreate("World 1", 1, 0, 0);
    if (i >= 0) rememberLast(i);
    worldsScan();
}

// ---------------------------------------------------------------- settings.ini
void settingsSave() {
    FILE* f = fopen("settings.ini", "w");
    if (!f) return;
    fprintf(f, "weather=%d\ntime=%g\ntimeFlows=%d\nfog=%g\nsens=%g\nvolume=%g\nfov=%g\nquality=%d\ngi=%d\nvolumetric=%d\nssr=%d\nssao=%d\nbloom=%d\naa=%d\n"
               "taa=%d\ndynQuality=%d\nmotionBlur=%d\ncamShake=%d\nexposure=%g\nplayerDamage=%d\n",
            S.weather, S.timeOfDay, S.timeFlows, S.fog, S.sens, S.volume, S.fov, S.quality, S.gi, S.volumetric, S.ssr, S.ssao, S.bloom, S.aa, S.taa,
            S.dynQuality, S.motionBlur, S.camShake, S.exposure, (int)S.playerDamage);
    fclose(f);
}
void settingsLoad() {
    FILE* f = fopen("settings.ini", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        float v = (float)atof(eq + 1);
        int b = atoi(eq + 1);
        std::string k = line;
        if (k == "weather") S.weather = std::max(0, std::min(WE_COUNT - 1, b));
        else if (k == "time") S.timeOfDay = v;
        else if (k == "timeFlows") S.timeFlows = b != 0;
        else if (k == "fog") S.fog = v;
        else if (k == "sens") S.sens = v;
        else if (k == "volume") S.volume = v;
        else if (k == "fov") S.fov = v;
        else if (k == "quality") S.quality = std::max(0, std::min(2, b));
        else if (k == "gi") S.gi = b != 0;
        else if (k == "volumetric") S.volumetric = b != 0;
        else if (k == "ssr") S.ssr = b != 0;
        else if (k == "ssao") S.ssao = b != 0;
        else if (k == "bloom") S.bloom = b != 0;
        else if (k == "aa") S.aa = b != 0;
        else if (k == "taa") S.taa = b != 0;
        else if (k == "dynQuality") S.dynQuality = b != 0;
        else if (k == "motionBlur") S.motionBlur = b != 0;
        else if (k == "camShake") S.camShake = b != 0;
        else if (k == "playerDamage") S.playerDamage = b != 0;
        else if (k == "exposure") S.exposure = v;
    }
    fclose(f);
}
