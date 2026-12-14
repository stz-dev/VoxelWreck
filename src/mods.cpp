// Data mods. Every folder in mods/ is a mod:
//   mod.ini        title, description, [tune] values, [material <name>] overrides
//   sounds/*.wav   replace built-in sounds by name (explode.wav, shot.wav, ...)
//   models/*.vox   MagicaVoxel models: spawnable objects (Spawner) and editor prefabs
//   maps/*.vxm     maps saved with the editor, playable from the Mods menu
//   main.lua       script (see script.cpp)
// mods/enabled.txt lists the mods that are switched off ("-name" lines); new mods start enabled.
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include "audio.h"
#include "game.h"

std::vector<ModInfo> g_mods;
std::vector<VoxModel> g_models;
char g_modMapPath[260] = "";

namespace {
std::unordered_map<std::string, float> s_tune;
MaterialInfo s_defMats[M_COUNT];
bool s_defSaved = false;
FILE* s_log = nullptr;

void logf(const char* fmt, ...) {
    if (!s_log) {
        CreateDirectoryA("mods", nullptr);
        s_log = fopen("mods\\log.txt", "w");
        if (!s_log) return;
    }
    va_list ap;
    va_start(ap, fmt);
    vfprintf(s_log, fmt, ap);
    va_end(ap);
    fputc('\n', s_log);
    fflush(s_log);
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 64 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    out.resize((size_t)n);
    bool ok = fread(out.data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}
std::vector<std::string> listDir(const std::string& dir, const char* pattern, bool dirs) {
    std::vector<std::string> r;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return r;
    do {
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (fd.cFileName[0] == '.' || isDir != dirs) continue;
        r.push_back(fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(r.begin(), r.end());
    return r;
}
std::string stem(const std::string& f) {
    size_t d = f.find_last_of('.');
    return lower(d == std::string::npos ? f : f.substr(0, d));
}

// ---- WAV (PCM 8/16/24/32 bit, float 32, any rate / channels) -> mono 44.1 kHz floats
bool loadWav(const std::string& path, std::vector<float>& out) {
    std::vector<uint8_t> d;
    if (!readFile(path, d) || d.size() < 44 || memcmp(d.data(), "RIFF", 4) || memcmp(d.data() + 8, "WAVE", 4)) return false;
    int fmt = 0, ch = 0, rate = 0, bits = 0;
    const uint8_t* data = nullptr;
    uint32_t dataLen = 0;
    size_t p = 12;
    while (p + 8 <= d.size()) {
        uint32_t len;
        memcpy(&len, d.data() + p + 4, 4);
        const uint8_t* c = d.data() + p + 8;
        if (p + 8 + len > d.size()) len = (uint32_t)(d.size() - p - 8);
        if (!memcmp(d.data() + p, "fmt ", 4) && len >= 16) {
            fmt = c[0] | c[1] << 8;
            ch = c[2] | c[3] << 8;
            memcpy(&rate, c + 4, 4);
            bits = c[14] | c[15] << 8;
            if (fmt == 0xFFFE && len >= 26) fmt = c[24] | c[25] << 8;  // extensible: real format in the sub-format GUID
        } else if (!memcmp(d.data() + p, "data", 4)) {
            data = c;
            dataLen = len;
        }
        p += 8 + len + (len & 1);
    }
    if (!data || ch < 1 || ch > 8 || rate < 4000 || rate > 192000 || (fmt != 1 && fmt != 3)) return false;
    int bps = bits / 8;
    if (bps < 1 || bps > 4) return false;
    size_t frames = dataLen / (size_t)(bps * ch);
    if (frames > (size_t)rate * 30) frames = (size_t)rate * 30;  // 30 s max
    std::vector<float> mono(frames);
    for (size_t i = 0; i < frames; i++) {
        float acc = 0;
        for (int c = 0; c < ch; c++) {
            const uint8_t* s = data + (i * ch + c) * bps;
            float v = 0;
            if (fmt == 3 && bps == 4) memcpy(&v, s, 4);
            else if (bps == 1) v = (s[0] - 128) / 128.f;
            else if (bps == 2) v = (int16_t)(s[0] | s[1] << 8) / 32768.f;
            else if (bps == 3) v = (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24) / 2147483648.f;
            else { int32_t x; memcpy(&x, s, 4); v = x / 2147483648.f; }
            acc += std::isfinite(v) ? v : 0.f;
        }
        mono[i] = acc / ch;
    }
    double step = rate / 44100.0;
    size_t n = (size_t)(frames / step);
    out.resize(std::max<size_t>(1, n));
    for (size_t i = 0; i < n; i++) {
        double sp = i * step;
        size_t a = (size_t)sp;
        float f = (float)(sp - a);
        float x0 = mono[std::min(a, frames - 1)], x1 = mono[std::min(a + 1, frames - 1)];
        out[i] = (x0 + (x1 - x0) * f) * 0.9f;
    }
    return n > 0;
}

// ---- MagicaVoxel .vox: first model (SIZE + XYZI) and the palette (RGBA). Colours become the
// nearest game material by colour, so the pieces behave (break, burn, weigh) like that material.
uint8_t nearestMat(const uint8_t rgb[3], uint8_t& shadeOut) {
    static const uint8_t CAND[] = {M_CONCRETE, M_BRICK, M_WOOD, M_GLASS, M_METAL, M_LEAVES, M_ROOF, M_PLASTER, M_ASPHALT, M_SAND,
                                   M_LAMP, M_RUBBER, M_FABRIC, M_ROCK, M_ICE, M_PLASTIC, M_PAINT, M_GRASS, M_DIRT, M_CHAR};
    int best = M_CONCRETE, bestPal = 0, bestD = 1 << 30;
    for (uint8_t m : CAND)
        for (int p = 0; p < 4; p++) {
            const uint8_t* c = g_mats[m].pal[p];
            int dr = c[0] - rgb[0], dg = c[1] - rgb[1], db = c[2] - rgb[2];
            int dd = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (dd < bestD) { bestD = dd; best = m; bestPal = p; }
        }
    // brightness correction toward the exact colour (6 bit, 32 = neutral)
    const uint8_t* c = g_mats[best].pal[bestPal];
    float want = rgb[0] + rgb[1] + rgb[2] + 1.f, have = c[0] + c[1] + c[2] + 1.f;
    int br = (int)std::lround(32.f * want / have);
    shadeOut = makeShade(bestPal, std::max(8, std::min(63, br)));
    return (uint8_t)best;
}
bool loadVox(const std::string& path, VoxModel& m) {
    std::vector<uint8_t> d;
    if (!readFile(path, d) || d.size() < 20 || memcmp(d.data(), "VOX ", 4)) return false;
    // default palette (MagicaVoxel's built-in one is long; a grey ramp is enough as a fallback)
    uint8_t pal[256][4];
    for (int i = 0; i < 256; i++) pal[i][0] = pal[i][1] = pal[i][2] = (uint8_t)(255 - i), pal[i][3] = 255;
    int sx = 0, sy = 0, sz = 0;
    const uint8_t* xyzi = nullptr;
    uint32_t nv = 0;
    size_t p = 8;
    auto u32 = [&](size_t o) { uint32_t v; memcpy(&v, d.data() + o, 4); return v; };
    while (p + 12 <= d.size()) {
        uint32_t len = u32(p + 4), childLen = u32(p + 8);
        const char* id = (const char*)d.data() + p;
        size_t c = p + 12;
        if (c + len > d.size()) break;
        if (!memcmp(id, "MAIN", 4)) {
            p = c + len;  // children follow
            continue;
        }
        if (!memcmp(id, "SIZE", 4) && !xyzi && len >= 12) {
            sx = (int)u32(c); sy = (int)u32(c + 4); sz = (int)u32(c + 8);
        } else if (!memcmp(id, "XYZI", 4) && !xyzi && len >= 4) {
            nv = u32(c);
            if ((size_t)nv * 4 + 4 > len) nv = (len - 4) / 4;
            xyzi = d.data() + c + 4;
        } else if (!memcmp(id, "RGBA", 4) && len >= 1024) {
            for (int i = 0; i < 255; i++) memcpy(pal[i + 1], d.data() + c + i * 4, 4);
        }
        p = c + len + childLen;
    }
    if (!xyzi || sx <= 0 || sy <= 0 || sz <= 0 || sx > 256 || sy > 256 || sz > 256) return false;
    // MagicaVoxel is z-up: game x = vox x, game y = vox z, game z = vox y
    m.sx = sx; m.sy = sz; m.sz = sy;
    m.vox.clear();
    m.vox.reserve(nv);
    for (uint32_t i = 0; i < nv; i++) {
        const uint8_t* v = xyzi + i * 4;
        if (v[3] == 0) continue;
        uint8_t sh;
        uint8_t mt = nearestMat(pal[v[3]], sh);
        m.vox.push_back(VoxRec{v[0], v[2], v[1], mt, sh});
    }
    return !m.vox.empty();
}

// ---- mod.ini
float parseF(const std::string& v, float def) {
    char* e;
    float f = strtof(v.c_str(), &e);
    return (e == v.c_str() || !std::isfinite(f)) ? def : f;
}
void applyIni(ModInfo& mi, const std::string& path, bool apply) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    char line[512];
    std::string section;
    int matIdx = -1;
    while (fgets(line, sizeof(line), f)) {
        std::string l = trim(line);
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') {
            section = lower(trim(l.substr(1, l.find(']') == std::string::npos ? std::string::npos : l.find(']') - 1)));
            matIdx = -1;
            if (apply && section.compare(0, 9, "material ") == 0) {
                std::string nm = trim(section.substr(9));
                for (int m = 1; m < M_COUNT; m++)
                    if (g_mats[m].name && lower(g_mats[m].name) == nm) matIdx = m;
                if (matIdx < 0) logf("[%s] unknown material '%s'", mi.dir.c_str(), nm.c_str());
                else mi.nMats++;
            }
            continue;
        }
        size_t eq = l.find('=');
        if (eq == std::string::npos) continue;
        std::string k = lower(trim(l.substr(0, eq))), v = trim(l.substr(eq + 1));
        if (section.empty()) {
            if (k == "title") mi.title = v;
            else if (k == "description") mi.desc = v;
        } else if (!apply) {
            continue;
        } else if (section == "tune") {
            s_tune[k] = parseF(v, 0.f);
            mi.nTunes++;
        } else if (matIdx > 0) {
            MaterialInfo& m = g_mats[matIdx];
            if (k == "color") {
                int r = 0, g = 0, b = 0;
                if (sscanf(v.c_str(), "%d %d %d", &r, &g, &b) == 3) {
                    static const float V[4] = {1.f, 0.9f, 1.08f, 0.95f};
                    for (int p = 0; p < 4; p++) {
                        m.pal[p][0] = (uint8_t)std::min(255.f, std::max(0.f, r * V[p]));
                        m.pal[p][1] = (uint8_t)std::min(255.f, std::max(0.f, g * V[p]));
                        m.pal[p][2] = (uint8_t)std::min(255.f, std::max(0.f, b * V[p]));
                    }
                }
            } else if (k == "strength") m.strength = std::max(1.f, parseF(v, m.strength));
            else if (k == "density") m.density = std::max(0.05f, parseF(v, m.density));
            else if (k == "hardness") m.hardness = std::max(0, std::min(99, (int)parseF(v, (float)m.hardness)));
            else if (k == "flammable") m.flammable = std::max(0.f, std::min(1.f, parseF(v, m.flammable)));
            else if (k == "burntime") m.burnTime = std::max(0.f, parseF(v, m.burnTime));
            else if (k == "friction") m.friction = std::max(0.f, parseF(v, m.friction));
            else if (k == "bounce") m.restitution = std::max(0.f, std::min(1.f, parseF(v, m.restitution)));
            else if (k == "breakspeed") m.breakSpeed = std::max(1.f, parseF(v, m.breakSpeed));
        }
    }
    fclose(f);
}

void loadEnabled() {
    FILE* f = fopen("mods\\enabled.txt", "r");
    if (!f) return;
    char line[300];
    while (fgets(line, sizeof(line), f)) {
        std::string l = trim(line);
        if (l.size() < 2 || l[0] != '-') continue;
        for (auto& m : g_mods)
            if (lower(m.dir) == lower(l.substr(1))) m.enabled = false;
    }
    fclose(f);
}

void applyMods() {
    g_models.clear();
    for (auto& mi : g_mods) {
        std::string dir = "mods\\" + mi.dir;
        mi.nModels = mi.nSounds = mi.nTunes = mi.nMats = 0;
        mi.maps.clear();
        mi.title = mi.dir;
        mi.desc.clear();
        applyIni(mi, dir + "\\mod.ini", mi.enabled);  // a disabled mod only shows its title / description
        if (!mi.enabled) continue;
        for (auto& w : listDir(dir + "\\sounds", "*.wav", false)) {
            std::string nm = stem(w);
            int id = -1;
            for (int s = 0; s < SND_COUNT; s++)
                if (nm == soundName(s)) id = s;
            std::vector<float> smp;
            if (id < 0) logf("[%s] sounds\\%s: no built-in sound has this name", mi.dir.c_str(), w.c_str());
            else if (!loadWav(dir + "\\sounds\\" + w, smp)) logf("[%s] sounds\\%s: unsupported WAV", mi.dir.c_str(), w.c_str());
            else {
                audioSetSound(id, smp);
                mi.nSounds++;
            }
        }
        for (auto& v : listDir(dir + "\\models", "*.vox", false)) {
            VoxModel m;
            if (loadVox(dir + "\\models\\" + v, m)) {
                m.name = stem(v);
                g_models.push_back(std::move(m));
                mi.nModels++;
            } else logf("[%s] models\\%s: not a readable MagicaVoxel file (max 256^3)", mi.dir.c_str(), v.c_str());
        }
        for (auto& mp : listDir(dir + "\\maps", "*.vxm", false)) mi.maps.push_back(dir + "\\maps\\" + mp);
        mi.script = GetFileAttributesA((dir + "\\main.lua").c_str()) != INVALID_FILE_ATTRIBUTES;
        logf("[%s] loaded: %d tune values, %d materials, %d sounds, %d models, %d maps%s", mi.dir.c_str(), mi.nTunes, mi.nMats, mi.nSounds,
             mi.nModels, (int)mi.maps.size(), mi.script ? ", script" : "");
    }
}
}  // namespace

float tune(const char* key, float def) {
    if (s_tune.empty()) return def;
    auto it = s_tune.find(key);
    return it == s_tune.end() ? def : it->second;
}
void setTuneValue(const char* key, float v) { s_tune[lower(key)] = v; }
void modLog(const char* s) { logf("%s", s); }

const VoxModel* findModel(const char* name) {
    std::string n = lower(name);
    for (auto& m : g_models)
        if (m.name == n) return &m;
    return nullptr;
}

Body* spawnModel(const VoxModel& m, V3 center) {
    return spawnBody(m.vox, center - V3(m.sx * 0.5f, m.sy * 0.5f, m.sz * 0.5f), Quat());
}

void modsSaveEnabled() {
    CreateDirectoryA("mods", nullptr);
    FILE* f = fopen("mods\\enabled.txt", "w");
    if (!f) return;
    fprintf(f, "# mods switched off in the game menu (one per line, with a leading '-')\n");
    for (auto& m : g_mods)
        if (!m.enabled) fprintf(f, "-%s\n", m.dir.c_str());
    fclose(f);
}

void modsInit() {
    if (!s_defSaved) {
        for (int i = 0; i < M_COUNT; i++) s_defMats[i] = g_mats[i];
        s_defSaved = true;
    }
    g_mods.clear();
    for (auto& d : listDir("mods", "*", true)) {
        ModInfo mi;
        mi.dir = d;
        g_mods.push_back(mi);
    }
    loadEnabled();
    applyMods();
    scriptsStart();
}

void modsReload() {
    scriptsStop();
    s_tune.clear();
    for (int i = 0; i < M_COUNT; i++) g_mats[i] = s_defMats[i];
    applyCustomMats();
    audioResetSounds();
    applyMods();
    applyCustomMats();
    W->markAllDirty();  // material colours may have changed
    scriptsStart();
}
