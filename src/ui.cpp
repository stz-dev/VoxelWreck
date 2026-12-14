// HUD, main menu, pause menu with settings, and the inventory screen.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "game.h"
#include "enemy.h"
#include <shellapi.h>

bool s_click = false;   // LMB pressed this frame (cursor mode)
static int s_dragSlider = -1;  // slider being dragged
static int s_sliderId = 0;
static bool s_prevL = false;
static int s_invHover = -1;

void uiRect(float x, float y, float w, float h, float r, float g, float b, float a) {
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}
// pixel-style frame: 2 px solid border
void uiFrame(float x, float y, float w, float h, float r, float g, float b, float a) {
    uiRect(x, y, w, 2, r, g, b, a);
    uiRect(x, y + h - 2, w, 2, r, g, b, a);
    uiRect(x, y + 2, 2, h - 4, r, g, b, a);
    uiRect(x + w - 2, y + 2, 2, h - 4, r, g, b, a);
}
// Menu logo: every pixel of the 5x7 glyphs is a little shaded voxel cube (orange -> red), and the
// last letters crumble: a few cubes fall off and drop away, looping.
const uint8_t* fontGlyph(char c);
static void voxelCube2D(float x, float y, float s, float r, float g, float b, float a) {
    float d = s * 0.28f;  // depth offset of the side faces
    glBegin(GL_QUADS);
    glColor4f(r * 0.55f, g * 0.55f, b * 0.55f, a);  // right side
    glVertex2f(x + s, y); glVertex2f(x + s + d, y - d); glVertex2f(x + s + d, y + s - d); glVertex2f(x + s, y + s);
    glColor4f(r * 1.15f, g * 1.15f, b * 1.15f, a);  // top
    glVertex2f(x, y); glVertex2f(x + d, y - d); glVertex2f(x + s + d, y - d); glVertex2f(x + s, y);
    glColor4f(r, g, b, a);  // front
    glVertex2f(x, y); glVertex2f(x + s, y); glVertex2f(x + s, y + s); glVertex2f(x, y + s);
    glEnd();
}
void drawLogo(float x, float y, float S) {
    const char* t = "VOXELWRECK";
    int n = (int)strlen(t);
    float adv = S * 6.f;
    float time = GetTickCount() / 1000.f;
    // drop shadow
    for (int i = 0; i < n; i++) {
        const uint8_t* g5 = fontGlyph(t[i]);
        for (int c = 0; c < 5; c++)
            for (int r = 0; r < 7; r++)
                if (g5[c] >> r & 1) uiRect(x + i * adv + c * S + S * 0.5f, y + r * S + S * 0.6f, S, S, 0, 0, 0, 0.45f);
    }
    for (int i = 0; i < n; i++) {
        const uint8_t* g5 = fontGlyph(t[i]);
        for (int c = 0; c < 5; c++)
            for (int r = 0; r < 7; r++) {
                if (!(g5[c] >> r & 1)) continue;
                float k = (float)r / 6.f;  // gradient top -> bottom
                float cr = 1.f, cg = 0.72f - 0.42f * k, cb = 0.18f - 0.1f * k;
                float px = x + i * adv + c * S, py = y + r * S;
                // crumbling: some cubes of the last two letters fall and respawn
                if (i >= n - 2) {
                    uint32_t h = (uint32_t)(i * 131 + c * 31 + r * 7) * 2654435761u;
                    if ((h >> 28) < 4) {
                        float ph = std::fmod(time * 0.45f + (h >> 8 & 255) / 255.f, 1.f);
                        float fall = ph < 0.55f ? 0.f : (ph - 0.55f) / 0.45f;
                        py += fall * fall * S * 22.f;
                        px += fall * S * (((h >> 4) & 1) ? 2.f : -1.f);
                        voxelCube2D(px, py, S * 0.9f, cr, cg, cb, 1.f - fall);
                        continue;
                    }
                }
                voxelCube2D(px, py, S * 0.92f, cr, cg, cb, 1.f);
            }
    }
}
bool uiHover(float x, float y, float w, float h) { return g_mx >= x && g_mx < x + w && g_my >= y && g_my < y + h; }
float uiTextW(const char* s) { return strlen(s) * g_fontW; }
static void textC(float cx, float y, const char* s, float r, float g, float b) { drawText(cx - uiTextW(s) * 0.5f, y, s, r, g, b); }

bool uiButton(const char* label, float x, float y, float w, float h, bool active) {
    bool hv = uiHover(x, y, w, h);
    if (active) uiRect(x, y, w, h, 0.95f, 0.62f, 0.15f, 0.9f);
    else uiRect(x, y, w, h, hv ? 0.25f : 0.08f, hv ? 0.25f : 0.08f, hv ? 0.28f : 0.1f, 0.85f);
    // retro bevel: light top/left, dark bottom/right
    uiRect(x, y, w, 2, 1, 1, 1, hv ? 0.35f : 0.18f);
    uiRect(x, y, 2, h, 1, 1, 1, hv ? 0.35f : 0.18f);
    uiRect(x, y + h - 3, w, 3, 0, 0, 0, 0.45f);
    uiRect(x + w - 3, y, 3, h, 0, 0, 0, 0.45f);
    if (hv) uiFrame(x - 2, y - 2, w + 4, h + 4, 1.f, 0.75f, 0.3f, 0.8f);
    textC(x + w * 0.5f, y + h * 0.5f + 7, label, 1, 1, 1);
    return hv && s_click;
}

static void slider(const char* label, float* v, float mn, float mx, float x, float y, float w, const char* valueText) {
    int id = s_sliderId++;
    drawText(x, y + 18, label, 0.9f, 0.9f, 0.95f);
    float bx = x + 260, bw = w - 260 - 110, by = y + 8, bh = 10;
    uiRect(bx, by, bw, bh, 0.1f, 0.1f, 0.12f, 0.9f);
    float t = (*v - mn) / (mx - mn);
    uiRect(bx, by, bw * t, bh, 0.95f, 0.62f, 0.15f, 0.9f);
    uiRect(bx + bw * t - 5, by - 5, 10, bh + 10, 1, 1, 1, 0.95f);
    if (s_click && uiHover(bx - 8, by - 10, bw + 16, bh + 20)) s_dragSlider = id;
    if (s_dragSlider == id) {
        if (!g_lmb) s_dragSlider = -1;
        else *v = mn + std::min(1.f, std::max(0.f, (g_mx - bx) / bw)) * (mx - mn);
    }
    drawText(bx + bw + 16, y + 18, valueText, 1, 0.85f, 0.5f);
}

static void choice(const char* label, int* v, const char* const* opts, int n, float x, float y, float w) {
    drawText(x, y + 18, label, 0.9f, 0.9f, 0.95f);
    float bx = x + 260, bw = w - 260;
    float ow = bw / n;
    for (int i = 0; i < n; i++)
        if (uiButton(opts[i], bx + i * ow + 2, y, ow - 4, 28, *v == i)) *v = i;
}

static void toggle(const char* label, bool* v, float x, float y, float w) {
    drawText(x, y + 18, label, 0.9f, 0.9f, 0.95f);
    if (uiButton(*v ? "ON" : "OFF", x + w - 90, y, 90, 28, *v)) *v = !*v;
}

static void drawIcon(int tool, float x, float y, float px, float r, float g, float b, float a) {
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    for (int row = 0; row < 8; row++)
        for (int col = 0; col < 8; col++)
            if (TOOLS[tool].icon[row][col] == '#') {
                float qx = x + col * px, qy = y + row * px;
                glVertex2f(qx, qy); glVertex2f(qx + px, qy); glVertex2f(qx + px, qy + px); glVertex2f(qx, qy + px);
            }
    glEnd();
}

static const float CAT_COL[NCATEGORIES][3] = {{0.95f, 0.45f, 0.35f}, {1.f, 0.7f, 0.25f}, {0.45f, 0.8f, 1.f},
                                              {0.6f, 0.9f, 0.5f},   {0.85f, 0.7f, 1.f}, {1.f, 0.85f, 0.35f}};

static void modsPage(float cx, float top);
// ---------------------------------------------------------------- settings page
static void settingsPage(float cx, float top) {
    float w = 560, x = cx - 590.f, y = top;
    uiRect(x - 30, y - 60, 1240, 560, 0.f, 0.f, 0.f, 0.55f);
    {
        // graphics column
        float gx = cx + 40.f, gy = top + 20, gw = 520;
        char eb[32];
        drawText(gx, gy - 6, "GRAPHICS", 1.f, 0.75f, 0.3f);
        gy += 10;
        toggle("Global illumination (bounce light)", &S.gi, gx, gy, gw);
        gy += 36;
        toggle("Volumetric light and fog", &S.volumetric, gx, gy, gw);
        gy += 36;
        toggle("Reflections (SSR)", &S.ssr, gx, gy, gw);
        gy += 36;
        toggle("Ambient occlusion (SSAO)", &S.ssao, gx, gy, gw);
        gy += 36;
        toggle("Bloom", &S.bloom, gx, gy, gw);
        gy += 36;
        toggle("Temporal anti-aliasing (TAA)", &S.taa, gx, gy, gw);
        gy += 36;
        toggle("FXAA (when TAA is off)", &S.aa, gx, gy, gw);
        gy += 36;
        toggle("Dynamic quality (keeps FPS)", &S.dynQuality, gx, gy, gw);
        gy += 36;
        toggle("Motion blur", &S.motionBlur, gx, gy, gw);
        gy += 36;
        toggle("Camera shake and head bob", &S.camShake, gx, gy, gw);
        gy += 36;
        snprintf(eb, sizeof(eb), "%.2f", S.exposure);
        slider("Brightness", &S.exposure, 0.5f, 2.f, gx, gy, gw, eb);
        gy += 50;
        drawText(gx, gy, "GI / volumetrics / SSR / SSAO need Medium or High quality.", 0.7f, 0.7f, 0.75f);
    }
    drawTextBig(cx - 4.5f * g_bigW, y - 14, "SETTINGS", 1, 1, 1);
    y += 20;
    static const char* weathers[WE_COUNT] = {"Clear", "Cloudy", "Rain", "Storm", "Fog", "Hurricane"};
    choice("Weather", &S.weather, weathers, WE_COUNT, x, y, w);
    y += 46;
    char buf[64];
    int hh = (int)S.timeOfDay, mm = (int)((S.timeOfDay - hh) * 60.f);
    snprintf(buf, sizeof(buf), "%02d:%02d", hh, mm);
    slider("Time of day", &S.timeOfDay, 0.f, 23.99f, x, y, w, buf);
    y += 42;
    toggle("Time passes (10 min day)", &S.timeFlows, x, y, w);
    y += 42;
    snprintf(buf, sizeof(buf), "%.0f%%", S.fog * 100.f);
    slider("Fog / haze", &S.fog, 0.f, 1.f, x, y, w, buf);
    y += 42;
    static const char* quals[3] = {"Low", "Medium", "High"};
    choice("Lighting quality", &S.quality, quals, 3, x, y, w);
    y += 46;
    snprintf(buf, sizeof(buf), "%.0f", S.fov);
    slider("Field of view", &S.fov, 50.f, 100.f, x, y, w, buf);
    y += 42;
    snprintf(buf, sizeof(buf), "%.2f", S.sens);
    slider("Mouse sensitivity", &S.sens, 0.2f, 3.f, x, y, w, buf);
    y += 42;
    snprintf(buf, sizeof(buf), "%.0f%%", S.volume * 100.f);
    slider("Volume", &S.volume, 0.f, 1.f, x, y, w, buf);
    y += 42;
    toggle("Player can be hurt (enemies, fire)", &S.playerDamage, x, y, w);
    y += 42;
    toggle("Debug mode (F3)", &S.showFps, x, y, w);
    y += 42;
    drawText(x, y + 18, "Display", 0.9f, 0.9f, 0.95f);
    if (uiButton(g_fullscreen ? "Windowed (F11)" : "Fullscreen (F11)", x + 260, y, 220, 28)) toggleFullscreen();
    y += 56;
    if (uiButton("Back", cx - 100, y, 200, 36)) g_menuPage = 0;
    drawText(x, y + 70, "Quality: Low - fast, sun shadows only; Medium/High - soft shadows, lamp & fire", 0.7f, 0.7f, 0.75f);
    drawText(x, y + 92, "shadows, bounce light and all screen effects (High costs more GPU).", 0.7f, 0.7f, 0.75f);
}

// ---------------------------------------------------------------- inventory
static void inventory(float cx, float cy) {
    uiRect(0, 0, (float)g_w, (float)g_h, 0.02f, 0.03f, 0.05f, 0.72f);
    drawTextBig(cx - 4.5f * g_bigW, 90, "INVENTORY", 1, 1, 1);
    char buf[160];
    snprintf(buf, sizeof(buf), "Click a tool to take it.   Tab / I / Esc - close");
    textC(cx, 124, buf, 0.8f, 0.8f, 0.85f);
    float gap = 12;
    float colW = std::min(240.f, ((float)g_w - 60.f - gap * (NCATEGORIES - 1)) / NCATEGORIES), cardH = 64;
    float x0 = cx - (colW * NCATEGORIES + gap * (NCATEGORIES - 1)) * 0.5f, y0 = 170;
    s_invHover = -1;
    for (int c = 0; c < NCATEGORIES; c++) {
        float x = x0 + c * (colW + gap);
        uiRect(x, y0, colW, 30, CAT_COL[c][0] * 0.35f, CAT_COL[c][1] * 0.35f, CAT_COL[c][2] * 0.35f, 0.9f);
        textC(x + colW * 0.5f, y0 + 21, CATEGORY_NAMES[c], CAT_COL[c][0], CAT_COL[c][1], CAT_COL[c][2]);
        float y = y0 + 40;
        for (int t = 0; t < T_COUNT; t++) {
            if (TOOLS[t].category != c) continue;
            bool hv = uiHover(x, y, colW, cardH);
            uiRect(x, y, colW, cardH, hv ? 0.22f : 0.09f, hv ? 0.22f : 0.09f, hv ? 0.25f : 0.11f, 0.92f);
            uiRect(x, y, 4, cardH, CAT_COL[c][0], CAT_COL[c][1], CAT_COL[c][2], 1.f);
            if (t == curTool()) uiFrame(x, y, colW, cardH, 0.95f, 0.62f, 0.15f, 1.f);
            drawIcon(t, x + 14, y + 12, 5, CAT_COL[c][0], CAT_COL[c][1], CAT_COL[c][2], 1.f);
            drawText(x + 66, y + 28, TOOLS[t].name, 1, 1, 1);
            int slotN = -1;  // hotbar key it is on
            for (int s = 0; s < 10; s++)
                if (g_hotbar[s] == t) slotN = s;
            if (slotN >= 0) {
                char kb[8];
                snprintf(kb, sizeof(kb), "[%d]", (slotN + 1) % 10);
                drawText(x + colW - 36, y + 18, kb, 0.6f, 0.65f, 0.7f, 0.9f);
            }
            if (hv) {
                s_invHover = t;
                if (s_click) {
                    for (int s = 0; s < 10; s++)
                        if (g_hotbar[s] == t && s != g_slot) g_hotbar[s] = g_hotbar[g_slot];  // swap if already placed
                    g_hotbar[g_slot] = t;
                    g_state = GS_PLAY;
                    setCapture(true);
                }
            }
            y += cardH + 8;
        }
    }
    if (s_invHover >= 0) {
        uiRect(cx - 480, g_h - 200.f, 960, 40, 0, 0, 0, 0.6f);
        textC(cx, g_h - 174.f, TOOLS[s_invHover].help, 1, 0.9f, 0.6f);
    }
}

// ---------------------------------------------------------------- the one tool slot (bottom-left)
static void toolSlot() {
    int t = curTool();
    int c = TOOLS[t].category;
    float x = 18, y = g_h - 96.f, w = 84, h = 78;
    uiRect(x, y, w, h, 0.f, 0.f, 0.f, 0.5f);
    uiFrame(x, y, w, h, CAT_COL[c][0], CAT_COL[c][1], CAT_COL[c][2], 0.9f);
    drawIcon(t, x + w * 0.5f - 20, y + 10, 5, CAT_COL[c][0], CAT_COL[c][1], CAT_COL[c][2], 1.f);
    drawText(x + w + 12, y + h - 30, TOOLS[t].name, 1, 1, 1, 0.95f);
    char st[96] = "";
    if (t == T_PLANK) snprintf(st, sizeof(st), "%s", PLANK_NAMES[g_plankMat]);
    if (t == T_SPAWN) snprintf(st, sizeof(st), "%s", g_spawnKind < 5 ? SPAWN_NAMES[g_spawnKind] : g_spawnKind - 5 < (int)g_models.size() ? g_models[g_spawnKind - 5].name.c_str() : "");
    if (t == T_JERRYCAN) snprintf(st, sizeof(st), "Petrol %.1f / 20 L", g_canLiters);
    if (t == T_BUCKET) snprintf(st, sizeof(st), "Water %.1f / 10 L", g_bucketLiters);
    if (t == T_WIRE || t == T_LEVER || t == T_BUTTON || t == T_LAMP) snprintf(st, sizeof(st), "LMB place, RMB remove, E use");
    if (t == T_MODTOOL) snprintf(st, sizeof(st), "%s", scriptToolName());
    if (t == T_FLAME || t == T_TORCH) snprintf(st, sizeof(st), "Fuel %3.0f%%", g_toolFuel * 100.f);
    if (st[0]) drawText(x + w + 12, y + h - 8, st, 0.6f, 1.f, 0.7f, 0.9f);
    drawText(x + 6, y - 8, "[Tab]", 0.8f, 0.8f, 0.85f, 0.6f);
    if (g_throwCharge >= 0.f) {  // throw wind-up
        float bx = g_w * 0.5f - 60.f, by = g_h * 0.5f + 40.f;
        uiRect(bx, by, 120, 8, 0, 0, 0, 0.55f);
        uiRect(bx, by, 120 * g_throwCharge, 8, 1.f, 0.4f + 0.5f * (1.f - g_throwCharge), 0.15f, 0.95f);
    }
}

[[maybe_unused]] static void hotbar(float cx, bool interactive) {
    float bw = 112, bh = 64, sp = 6;
    float bx = cx - (bw * 10 + sp * 9) * 0.5f, by = g_h - 84.f;
    for (int i = 0; i < 10; i++) {
        float x = bx + i * (bw + sp);
        int t = g_hotbar[i];
        int c = TOOLS[t].category;
        bool sel = i == g_slot;
        bool hv = interactive && uiHover(x, by, bw, bh);
        uiRect(x, by, bw, bh, sel ? 0.30f : 0.f, sel ? 0.22f : 0.f, sel ? 0.08f : 0.f, sel ? 0.85f : (hv ? 0.6f : 0.45f));
        if (sel) uiFrame(x, by, bw, bh, 0.95f, 0.62f, 0.15f, 1.f);
        drawIcon(t, x + bw * 0.5f - 16, by + 8, 4, CAT_COL[c][0], CAT_COL[c][1], CAT_COL[c][2], sel ? 1.f : 0.75f);
        char num[4];
        snprintf(num, sizeof(num), "%d", (i + 1) % 10);
        drawText(x + 6, by + 18, num, 1, 1, 1, 0.8f);
        const char* nm = TOOLS[t].name;
        char shortName[16];
        snprintf(shortName, sizeof(shortName), "%.11s", nm);
        drawText(x + bw * 0.5f - uiTextW(shortName) * 0.5f, by + 58, shortName, 1, 1, 1, sel ? 1.f : 0.7f);
        if (hv && s_click) g_slot = i;
    }
}

// ---------------------------------------------------------------- HUD
static void hud(float cx, float cy) {
    V3 eye = g_cam.eye, fwd = g_cam.fwd;
    // vignette
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(0, 0, 0, 0);
    glVertex2f(cx, cy);
    glColor4f(0, 0, 0, 0.42f);
    for (int i = 0; i <= 32; i++) {
        float a = i / 32.f * 6.28318f;
        glVertex2f(cx + std::cos(a) * g_w * 0.75f, cy + std::sin(a) * g_h * 0.85f);
    }
    glEnd();
    float wl = W->waterAt(eye.x, eye.z);
    if (wl > 0 && eye.y < wl) uiRect(0, 0, (float)g_w, (float)g_h, 0.05f, 0.25f, 0.3f, 0.55f);
    if (g_timeScale < 1.f) uiRect(0, 0, (float)g_w, (float)g_h, 0.2f, 0.35f, 0.6f, 0.12f);
    if (E.lightning > 0.5f) uiRect(0, 0, (float)g_w, (float)g_h, 0.9f, 0.9f, 1.f, (E.lightning - 0.5f) * 0.3f);
    // ---- health: red flash when hurt, the bar, the enemies' bars, the death screen
    if (g_hurtFlash > 0) uiRect(0, 0, (float)g_w, (float)g_h, 0.8f, 0.05f, 0.02f, g_hurtFlash * 0.32f);
    if (S.playerDamage && P.deadT <= 0 && P.hp < 35.f) {
        float pulse = 0.5f + 0.5f * std::sin(GetTickCount() / 160.f);
        uiRect(0, 0, (float)g_w, (float)g_h, 0.6f, 0.f, 0.f, (1.f - P.hp / 35.f) * (0.1f + 0.08f * pulse));
    }
    {
        V3 right = normalize(cross(fwd, V3(0, 1, 0))), up = cross(right, fwd);
        float tanY = std::tan(S.fov * 3.14159f / 360.f), aspect = (float)g_w / std::max(1, g_h);
        for (auto& e : g_enemies) {
            if (e.dead) continue;
            const EnemyType& T = g_enemyTypes[e.type];
            V3 top = e.p + V3(0, 14.f * T.size + 3.f, 0) - eye;
            float z = dot(top, fwd);
            if (z < 2.f || z > 160.f) continue;
            if (e.hp >= T.hp && z > 60.f) continue;
            float sx = cx + dot(top, right) / (z * tanY * aspect) * g_w * 0.5f;
            float sy = cy - dot(top, up) / (z * tanY) * g_h * 0.5f;
            float bw = std::max(26.f, 1400.f / z), k = std::max(0.f, e.hp / T.hp);
            uiRect(sx - bw * 0.5f - 1, sy - 1, bw + 2, 7, 0, 0, 0, 0.6f);
            uiRect(sx - bw * 0.5f, sy, bw * k, 5, T.kind == EK_REPAIRER ? 0.95f : 0.9f, T.kind == EK_REPAIRER ? 0.7f : 0.15f, 0.1f, 0.9f);
            if (z < 70.f) drawText(sx - uiTextW(T.name.c_str()) * 0.5f, sy - 6, T.name.c_str(), 1, 1, 1, 0.75f);
        }
    }
    if (S.playerDamage) {
        float hx = 24, hy = g_h - 44.f, hw = 230;
        float k = std::max(0.f, P.hp / PLAYER_MAX_HP);
        uiRect(hx - 2, hy - 2, hw + 4, 18, 0, 0, 0, 0.55f);
        uiRect(hx, hy, hw * k, 14, k > 0.35f ? 0.25f : 0.9f, k > 0.35f ? 0.8f : 0.2f, 0.25f, 0.9f);
        char hb[32];
        snprintf(hb, sizeof(hb), "%.0f", P.hp);
        drawText(hx + hw + 10, hy + 13, hb, 1, 1, 1, 0.9f);
    }
    if (P.deadT > 0) {
        uiRect(0, 0, (float)g_w, (float)g_h, 0.25f, 0.f, 0.f, 0.55f);
        const char* t = "YOU DIED";
        drawTextBig(cx - g_bigW * strlen(t) * 0.5f, cy - 30, t, 1.f, 0.3f, 0.25f);
        char b[160];
        snprintf(b, sizeof(b), "%s  -  respawn in %.0f", g_deathCause, std::ceil(P.deadT));
        drawText(cx - uiTextW(b) * 0.5f, cy + 20, b, 1, 0.85f, 0.85f);
        return;
    }

    RayHit aim;
    bool aimHit = P.vehicle < 0 && raycastAll(eye, fwd, 800.f, aim);
    int tool = curTool();
    if (P.vehicle < 0) {
        bool inRange = aimHit && (tool == T_HAMMER ? aim.t < 30.f : tool == T_TORCH ? aim.t < 13.f : tool == T_FLAME ? aim.t < 30.f : true);
        float gap = 4 + g_toolKick * 6;
        glLineWidth(2.f);
        glBegin(GL_LINES);
        glColor4f(1, inRange ? 1.f : 0.6f, inRange ? 1.f : 0.6f, inRange ? 0.95f : 0.5f);
        glVertex2f(cx - gap - 8, cy); glVertex2f(cx - gap, cy);
        glVertex2f(cx + gap, cy); glVertex2f(cx + gap + 8, cy);
        glVertex2f(cx, cy - gap - 8); glVertex2f(cx, cy - gap);
        glVertex2f(cx, cy + gap); glVertex2f(cx, cy + gap + 8);
        glEnd();
        toolSlot();
        if (S.showFps) {
            const char* help = TOOLS[tool].help;
            drawText(cx - uiTextW(help) * 0.5f, g_h - 20.f, help, 1, 0.9f, 0.6f, 0.9f);
        }
    } else {
        Vehicle& v = g_vehicles[P.vehicle];
        char sp[96];
        if (v.type == VT_PLANE || v.type == VT_HELI) {
            Body* b = findBody(v.bodyId);
            float spd = b ? length(b->v) : 0.f, alt = b ? (b->pos.y - GROUND) / 10.f : 0.f;
            snprintf(sp, sizeof(sp), "%3.0f km/h", spd * 0.36f);
            drawTextBig(g_w - 260.f, g_h - 100.f, sp, 1, 1, 1);
            snprintf(sp, sizeof(sp), "ALT %4.0f m   THR %3.0f%%", std::max(0.f, alt), v.engine * 100.f);
            drawText(g_w - 300.f, g_h - 58.f, sp, 0.9f, 0.95f, 1.f);
            // throttle bar
            uiRect(g_w - 30.f, g_h - 180.f, 12, 140, 0, 0, 0, 0.5f);
            uiRect(g_w - 30.f, g_h - 40.f - 140.f * v.engine, 12, 140.f * v.engine, 0.95f, 0.62f, 0.15f, 0.9f);
            if (v.stalled && std::fmod(GetTickCount() / 1000.f, 0.6f) < 0.35f) textC(cx, cy - 120, "STALL", 1.f, 0.25f, 0.2f);
            // always shown: flying is new to most players
            const char* hint = v.type == VT_HELI ? "Mouse - turn,  Shift/Space up,  Ctrl down,  W/S/A/D tilt,  E exit"
                                                 : "Mouse - fly where you look,  Shift/Ctrl throttle,  W/S/A/D stick,  Space brakes,  E exit";
            drawText(g_w - 20.f - uiTextW(hint), g_h - 24.f, hint, 0.85f, 0.85f, 0.9f, 0.8f);
        } else {
            snprintf(sp, sizeof(sp), "%3.0f km/h", std::fabs(v.speed) * 0.36f);
            drawTextBig(g_w - 260.f, g_h - 60.f, sp, 1, 1, 1);
            if (S.showFps) drawText(g_w - 420.f, g_h - 24.f, v.type == VT_TANK ? "W/S gas, A/D steer, LMB fire, E exit" : "W/S gas, A/D steer, Space handbrake, E exit", 0.85f, 0.85f, 0.9f);
        }
        // fuel and damage gauges
        float gx = g_w - 300.f, gy = g_h - 215.f;
        drawText(gx, gy, "FUEL", 0.85f, 0.85f, 0.9f);
        uiRect(gx + 56, gy - 12, 150, 12, 0, 0, 0, 0.5f);
        uiRect(gx + 56, gy - 12, 150 * v.fuel, 12, v.fuel < 0.15f ? 1.f : 0.95f, v.fuel < 0.15f ? 0.3f : 0.75f, 0.2f, 0.9f);
        char fl[32];
        snprintf(fl, sizeof(fl), "%.0f L", v.fuel * tankLiters(v.type));
        drawText(gx + 214, gy, fl, 0.85f, 0.85f, 0.9f);
        if (v.health < 40.f && v.fuel > 0 && v.type != VT_BOAT) drawText(gx + 214, gy + 20, "LEAKING", 1.f, 0.55f, 0.2f);
        float hp = std::max(0.f, v.health) / 100.f;
        drawText(gx, gy + 20, "BODY", 0.85f, 0.85f, 0.9f);
        uiRect(gx + 56, gy + 8, 150, 12, 0, 0, 0, 0.5f);
        uiRect(gx + 56, gy + 8, 150 * hp, 12, 1.f - hp, 0.3f + 0.6f * hp, 0.25f, 0.9f);
        if (v.burnT > 0 && std::fmod(GetTickCount() / 1000.f, 0.5f) < 0.3f) textC(cx, cy - 140, "FIRE! GET OUT [E]", 1.f, 0.35f, 0.15f);
        else if (v.fuel <= 0) textC(cx, cy - 140, "OUT OF FUEL", 1.f, 0.6f, 0.2f);
        if (nearFuelPump(P.p) && v.fuel < 1.f) textC(cx, cy + 120, "Refueling...", 0.6f, 1.f, 0.6f);
    }

    if (S.showFps) {
        int awake = 0;
        for (auto& b : g_bodies)
            if (!b->asleep) awake++;
        char buf[256];
        snprintf(buf, sizeof(buf), "FPS %.0f   destroyed %lld   bodies %d (%d moving)   debris %d   fire %d%s%s", g_fps, g_destroyed, (int)g_bodies.size(),
                 awake, (int)g_debris.size(), fireCount(), P.fly ? "   [FLY]" : "", g_timeScale < 1.f ? "   [SLOW-MO]" : "");
        uiRect(8, 8, 1180, 104, 0, 0, 0, 0.45f);
        drawText(14, 26, buf, 1, 1, 0.85f);
        extern const char* renderStats();
        drawText(14, 48, renderStats(), 0.75f, 0.9f, 1.f);
        snprintf(buf, sizeof(buf), "phys max ms: substeps %.1f  breaks %.1f  merge %.1f  debris %.1f  structure %.1f  fire %.1f", g_prof[0], g_prof[1],
                 g_prof[2], g_prof[3], g_prof[4], g_prof[5]);
        drawText(14, 70, buf, 0.75f, 1.f, 0.8f);
        static float profT = 0;
        if ((profT += 1.f / std::max(10.f, g_fps)) > 1.f) { profT = 0; for (float& f : g_prof) f = 0; }
        snprintf(buf, sizeof(buf), "pos %.0f %.0f %.0f   [DEBUG - F3 to hide, H - help]", P.p.x, P.p.y, P.p.z);
        drawText(14, 92, buf, 0.8f, 0.8f, 0.8f);
        char clock[32];
        int hh = (int)S.timeOfDay, mm = (int)((S.timeOfDay - hh) * 60.f);
        snprintf(clock, sizeof(clock), "%02d:%02d", hh, mm);
        drawText(g_w - 70.f, 26, clock, 1, 1, 1, 0.85f);
    }

    // minimal interaction prompt (always): what E does on the thing you look at
    if (!S.showFps && aimHit && aim.bodyId && aim.t < 30.f) {
        if (Body* b = findBody(aim.bodyId)) {
            bool car = false;
            for (auto& v : g_vehicles)
                if (v.bodyId == b->id && !v.dead) car = true;
            const char* hint = car ? "[E] drive" : b->mass <= 80.f ? "[E] pick up" : nullptr;
            if (hint) drawText(cx - uiTextW(hint) * 0.5f, cy + 40, hint, 1, 1, 1, 0.85f);
        }
    }
    if (S.showFps && aimHit && aim.mat) {
        const MaterialInfo& mi = g_mats[aim.mat];
        char ab[256];
        int o = snprintf(ab, sizeof(ab), "%s: %s, %.1f kg/voxel, holds %.0f kg%s", mi.name, tierName(mi.hardness), mi.density, mi.strength,
                         mi.flammable > 0 ? ", flammable" : "");
        (void)o;
        drawText(cx + 24, cy + 36, ab, 0.9f, 0.95f, 1.f);
        if (aim.bodyId) {
            if (Body* b = findBody(aim.bodyId)) {
                bool car = false;
                for (auto& v : g_vehicles)
                    if (v.bodyId == b->id && !v.dead) car = true;
                const char* hint = car ? "  [E] drive" : b->mass <= 80.f ? "  [E] pick up" : b->mass <= 600.f ? "  (walk into it to push)" : "";
                snprintf(ab, sizeof(ab), "%s: %.0f kg, %d voxels%s%s", car ? "Vehicle" : "Loose object", b->mass, b->count,
                         b->asleep ? " (resting)" : "", aim.t < 30.f ? hint : "");
                drawText(cx + 24, cy + 58, ab, 0.6f, 1.f, 0.6f);
            }
        }
    }
    if (S.showFps && g_showHelp) {
        const char* help[] = {
            "WASD move, Shift run, Space jump/swim up, E pick up / drive, F fly",
            "LMB use tool, RMB alternative, Tab / I - inventory, wheel / 1-0 - quick switch",
            "Walk into loose objects to push them. T slow motion, H hide help",
            "Esc - pause & settings (weather, time of day, fog, quality)",
        };
        for (int i = 0; i < 4; i++) drawText(14, 56.f + i * 22, help[i], 1, 1, 1, 0.9f);
    }
    if (g_msgT > 0) drawText(cx - uiTextW(g_msg) * 0.5f, cy - 60, g_msg, 1, 0.6f, 0.45f, std::min(1.f, g_msgT));
}


// ---------------------------------------------------------------- worlds page
// a one-line text field; returns true on Enter. Only the focused field takes the typed characters.
static int s_focus = 0;
static bool textField(int id, std::string& text, float x, float y, float w, float h, size_t maxLen = 32) {
    bool hov = uiHover(x, y, w, h);
    if (s_click && hov) s_focus = id;
    bool foc = s_focus == id;
    uiRect(x, y, w, h, 0.05f, 0.05f, 0.07f, 0.95f);
    uiFrame(x, y, w, h, foc ? 1.f : 0.5f, foc ? 0.8f : 0.5f, foc ? 0.3f : 0.55f, 1.f);
    bool enter = false;
    if (foc) {
        for (int i = 0; i < g_typedN; i++) {
            char c = g_typed[i];
            if (c == 8) { if (!text.empty()) text.pop_back(); }
            else if (text.size() < maxLen && c != '=' && c != '\\' && c != '/') text.push_back(c);
        }
        if (pressed(VK_RETURN)) enter = true;
    }
    std::string shown = text + (foc && (GetTickCount() / 500) % 2 ? "_" : "");
    drawText(x + 8, y + h * 0.5f + 6, shown.c_str(), 1, 1, 1);
    return enter;
}

static void worldsPage(float cx, float top) {
    float x = cx - 600, y = top, w = 1200;
    uiRect(x - 30, y - 70, w + 60, (float)g_h - top + 40.f, 0.f, 0.f, 0.f, 0.65f);
    drawTextBig(cx - 3 * g_bigW, y - 50, "WORLDS", 1, 1, 1);
    static int renaming = -1, confirmDel = -1;
    static std::string renameText, newName = "", newSeed = "";
    static int newSize = 1, newType = 0;
    static char note[160] = "";
    static float noteT = 0;
    auto setNote = [&](const char* t) { snprintf(note, sizeof(note), "%s", t); noteT = 4.f; };
    auto play = [&](int i, bool edit) {
        if (!worldOpen(i)) return;  // (a world of another size restarts the game)
        resetGame();
        g_menuPage = 0;
        if (edit) editorEnter(false);
        else {
            g_state = GS_PLAY;
            setCapture(true);
        }
    };
    float rh = 46, ry = y;
    int used = 0;
    for (int i = 0; i < MAX_WORLDS; i++) {
        const WorldSlot& ws = g_slots[i];
        bool cur = i == g_curSlot;
        uiRect(x, ry, w, rh - 6, cur ? 0.12f : 0.08f, cur ? 0.12f : 0.08f, cur ? 0.06f : 0.1f, 0.9f);
        char b[200];
        if (!ws.used) {
            snprintf(b, sizeof(b), "%2d.  empty slot", i + 1);
            drawText(x + 12, ry + 26, b, 0.5f, 0.5f, 0.55f);
            ry += rh;
            continue;
        }
        used++;
        if (renaming == i) {
            bool done = textField(100 + i, renameText, x + 50, ry + 4, 300, rh - 14);
            if (uiButton("OK", x + 356, ry + 4, 50, rh - 14) || done) {
                worldRename(i, renameText.c_str());
                renaming = -1;
                s_focus = 0;
            }
        } else {
            snprintf(b, sizeof(b), "%2d.  %s%s", i + 1, ws.name.c_str(), cur ? "  (current)" : "");
            drawText(x + 12, ry + 26, b, 1.f, cur ? 0.85f : 1.f, cur ? 0.45f : 1.f);
        }
        const int* d = WORLD_SIZES[ws.size];
        snprintf(b, sizeof(b), "%s %dx%d m  %s  %s", WORLD_SIZE_NAMES[ws.size], d[0] / 10, d[1] / 10, WORLD_TYPE_NAMES[ws.type],
                 ws.bytes ? "" : "(not generated yet)");
        drawText(x + 420, ry + 18, b, 0.75f, 0.85f, 0.95f);
        if (ws.bytes) snprintf(b, sizeof(b), "%.1f MB  %s", ws.bytes / 1048576.0, ws.created.c_str());
        else snprintf(b, sizeof(b), "seed %u  %s", ws.seed, ws.created.c_str());
        drawText(x + 420, ry + 36, b, 0.5f, 0.6f, 0.65f);
        float bx = x + w - 6;
        auto btn = [&](const char* t, float bw, bool act = false) {
            bx -= bw + 6;
            return uiButton(t, bx, ry + 4, bw, rh - 14, act);
        };
        if (btn(confirmDel == i ? "Sure?" : "Delete", 80, confirmDel == i)) {
            if (confirmDel == i) {
                worldDelete(i);
                confirmDel = -1;
                setNote("World deleted");
            } else confirmDel = i;
        }
        if (btn("Copy", 70)) {
            int j = worldDuplicate(i);
            setNote(j >= 0 ? "World copied" : "No free slot (10 worlds at most)");
        }
        if (btn("Rename", 84)) {
            renaming = i;
            renameText = ws.name;
            s_focus = 100 + i;
        }
        if (btn("Edit", 64)) play(i, true);
        if (btn(cur && !g_modMapPath[0] ? "Continue" : "Play", 96)) {
            if (cur && !g_modMapPath[0]) {
                g_menuPage = 0;
                g_state = GS_PLAY;
                setCapture(true);
            } else play(i, false);
        }
        if (!worldDimsMatch(i)) drawText(bx - 150, ry + 26, "(restarts game)", 0.9f, 0.7f, 0.4f);
        ry += rh;
    }
    // ---- create
    float cy0 = ry + 12;
    uiRect(x, cy0, w, 120, 0.06f, 0.08f, 0.1f, 0.9f);
    drawText(x + 12, cy0 + 26, "New world", 1.f, 0.85f, 0.45f);
    drawText(x + 12, cy0 + 60, "Name", 0.8f, 0.8f, 0.85f);
    textField(1, newName, x + 70, cy0 + 40, 260, 32);
    drawText(x + 12, cy0 + 102, "Seed", 0.8f, 0.8f, 0.85f);
    textField(2, newSeed, x + 70, cy0 + 82, 140, 32, 10);
    drawText(x + 216, cy0 + 102, "(blank: random)", 0.5f, 0.5f, 0.55f);
    float sx = x + 390;
    for (int s = 0; s < NWSIZES; s++) {
        char b[48];
        snprintf(b, sizeof(b), "%s %dx%d", WORLD_SIZE_NAMES[s], WORLD_SIZES[s][0] / 10, WORLD_SIZES[s][1] / 10);
        bool dis = newType == 1 && s != 2;
        if (uiButton(b, sx + s * 156, cy0 + 40, 150, 32, newSize == s && !dis) && !dis) newSize = s;
    }
    if (uiButton("Random", sx, cy0 + 82, 140, 32, newType == 0)) newType = 0;
    if (uiButton("Classic city", sx + 146, cy0 + 82, 160, 32, newType == 1)) {
        newType = 1;
        newSize = 2;
    }
    if (uiButton("Create and play", x + w - 176, cy0 + 40, 168, 74)) {
        for (char c : newSeed)
            if (c < '0' || c > '9') { newSeed.clear(); break; }
        uint32_t seed = newSeed.empty() ? 0 : (uint32_t)strtoul(newSeed.c_str(), nullptr, 10);
        int i = worldCreate(newName.c_str(), newSize, newType, seed);
        if (i < 0) setNote("All 10 slots are used - delete a world first");
        else {
            worldsScan();
            newName.clear();
            newSeed.clear();
            play(i, false);
        }
    }
    // ---- bottom row
    float by = cy0 + 136;
    if (uiButton("Import world...", x, by, 220, 40)) {
        int r = worldImportDialog();
        setNote(r >= 0 ? "World imported" : r == -1 ? "All 10 slots are used" : r == -2 ? "Not a VoxelWreck map (.vxm)" : r == -3 ? "The map is too big" : "");
        if (r == -4) noteT = 0;
    }
    if (uiButton("Open worlds folder", x + 230, by, 220, 40)) {
        CreateDirectoryA("worlds", nullptr);
        ShellExecuteA(nullptr, "open", "worlds", nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (uiButton("Back", x + w - 200, by, 200, 40)) {
        g_menuPage = 0;
        renaming = confirmDel = -1;
        s_focus = 0;
    }
    char cnt[64];
    snprintf(cnt, sizeof(cnt), "%d / %d worlds", used, MAX_WORLDS);
    drawText(x + 470, by + 26, cnt, 0.6f, 0.6f, 0.65f);
    if (noteT > 0) {
        noteT -= 1.f / 60.f;
        drawText(x + 640, by + 26, note, 0.6f, 1.f, 0.6f);
    }
}

// ---------------------------------------------------------------- menus
static void mainMenu(float cx, float cy) {
    glBegin(GL_QUADS);
    glColor4f(0, 0, 0, 0.75f);
    glVertex2f(0, 0); glVertex2f(g_w * 0.5f, 0);
    glColor4f(0, 0, 0, 0.0f);
    glVertex2f(g_w * 0.85f, (float)g_h);
    glColor4f(0, 0, 0, 0.75f);
    glVertex2f(0, (float)g_h);
    glEnd();
    if (g_menuPage == 1) {
        settingsPage(cx, 190);
        return;
    }
    if (g_menuPage == 2) {
        modsPage(cx, 150);
        return;
    }
    if (g_menuPage == 3) {
        worldsPage(cx, 120);
        return;
    }
    float x = 120, y = cy - 140;
    drawLogo(x, y - 40.f, 7.f);
    drawText(x + 4, y + 34, "destruction sandbox on a home-made C++ voxel engine", 0.85f, 0.85f, 0.9f);
    y += 80;
    auto startPlay = [&](bool reset) {
        if (reset) resetGame();
        g_state = GS_PLAY;
        setCapture(true);
    };
    char pb[96];
    bool modMap = g_modMapPath[0] != 0;
    snprintf(pb, sizeof(pb), "Play: %.24s", g_curSlot >= 0 ? g_slots[g_curSlot].name.c_str() : "the city");
    if (uiButton(pb, x, y, 300, 46)) {
        g_modMapPath[0] = 0;
        startPlay(modMap);
    }
    if (uiButton("Worlds", x, y + 58, 300, 46)) {
        worldsScan();
        g_menuPage = 3;
    }
    if (uiButton("Map editor", x, y + 116, 300, 46)) {
        if (modMap) {
            g_modMapPath[0] = 0;
            resetGame();
        }
        editorEnter(false);
    }
    char mb[48];
    snprintf(mb, sizeof(mb), "Mods (%d)", (int)g_mods.size());
    if (uiButton(mb, x, y + 174, 300, 46)) g_menuPage = 2;
    if (uiButton("Settings", x, y + 232, 300, 46)) g_menuPage = 1;
    if (uiButton("Quit", x, y + 290, 300, 46)) g_running = false;
    drawText(x, g_h - 40.f, "Tip: everything has weight - cut the supports and buildings fall under their own load.", 0.7f, 0.7f, 0.75f);
}

// ---------------------------------------------------------------- mods page
static void modsPage(float cx, float top) {
    float x = cx - 560, y = top, w = 1120;
    uiRect(x - 30, y - 60, w + 60, (float)g_h - top - 20.f, 0.f, 0.f, 0.f, 0.6f);
    drawTextBig(cx - 2 * g_bigW, y - 40, "MODS", 1, 1, 1);
    static bool changed = false;
    if (g_mods.empty()) {
        drawText(x, y + 30, "No mods installed. A mod is a folder inside  mods/  next to the game.", 0.9f, 0.9f, 0.95f);
        drawText(x, y + 58, "See mods/README.txt and the example mod.", 0.7f, 0.7f, 0.75f);
    }
    float ry = y + 10;
    for (auto& m : g_mods) {
        if (ry > g_h - 170) break;
        uiRect(x, ry, w, 88, 0.08f, 0.08f, 0.1f, 0.9f);
        drawText(x + 14, ry + 24, m.title.c_str(), 1.f, 0.85f, 0.45f);
        drawText(x + 14, ry + 48, m.desc.empty() ? m.dir.c_str() : m.desc.c_str(), 0.8f, 0.8f, 0.85f);
        char info[160];
        if (m.enabled)
            snprintf(info, sizeof(info), "%d tune  %d materials  %d sounds  %d models  %d maps%s", m.nTunes, m.nMats, m.nSounds, m.nModels,
                     (int)m.maps.size(), m.script ? "  + Lua script" : "");
        else snprintf(info, sizeof(info), "switched off");
        drawText(x + 14, ry + 72, info, 0.55f, 0.75f, 0.6f);
        if (uiButton(m.enabled ? "ON" : "OFF", x + w - 110, ry + 10, 96, 30, m.enabled)) {
            m.enabled = !m.enabled;
            changed = true;
        }
        float bx = x + w - 110;
        for (size_t k = 0; k < m.maps.size() && k < 3 && m.enabled; k++) {
            bx -= 190;
            std::string nm = m.maps[k].substr(m.maps[k].find_last_of('\\') + 1);
            std::string label = "Play " + nm.substr(0, nm.size() > 4 ? nm.size() - 4 : nm.size());
            if (label.size() > 16) label = label.substr(0, 15) + ".";
            if (uiButton(label.c_str(), bx, ry + 10, 180, 30)) {
                snprintf(g_modMapPath, sizeof(g_modMapPath), "%s", m.maps[k].c_str());
                resetGame();
                g_state = GS_PLAY;
                setCapture(true);
                g_menuPage = 0;
                return;
            }
        }
        ry += 98;
    }
    float by = (float)g_h - 110.f;
    if (uiButton(changed ? "Apply changes *" : "Reload mods", x, by, 260, 44)) {
        modsSaveEnabled();
        modsReload();
        changed = false;
    }
    if (uiButton("Open mods folder", x + 280, by, 260, 44)) {
        CreateDirectoryA("mods", nullptr);
        ShellExecuteA(nullptr, "open", "mods", nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (uiButton("Back", x + w - 200, by, 200, 44)) g_menuPage = 0;
    if (scriptErrorCount() > 0) {
        char eb[96];
        snprintf(eb, sizeof(eb), "Script errors: %d - see mods\\log.txt", scriptErrorCount());
        drawText(x + 560, by + 28, eb, 1.f, 0.5f, 0.4f);
    }
}

static void pauseMenu(float cx, float cy) {
    uiRect(0, 0, (float)g_w, (float)g_h, 0, 0, 0, 0.55f);
    if (g_menuPage == 1) {
        settingsPage(cx, 190);
        return;
    }
    drawTextBig(cx - 3 * g_bigW, cy - 170, "PAUSED", 1, 1, 1);
    float y = cy - 110;
    if (uiButton("Resume", cx - 150, y, 300, 44)) {
        g_state = GS_PLAY;
        setCapture(true);
    }
    if (uiButton("Settings", cx - 150, y + 54, 300, 44)) g_menuPage = 1;
    if (uiButton("Restart level", cx - 150, y + 108, 300, 44)) {
        resetGame();
        g_state = GS_PLAY;
        setCapture(true);
    }
    if (g_curSlot >= 0 && !g_modMapPath[0]) {
        static float savedT = 0;
        if (uiButton("Save world (restart returns here)", cx - 150, y + 162, 300, 44)) {
            if (saveMap(worldMapPath(g_curSlot).c_str())) savedT = 2.5f;
            worldsScan();
        }
        if (savedT > 0) {
            savedT -= 1.f / 60.f;
            drawText(cx + 160, y + 190, "Saved", 0.6f, 1.f, 0.6f);
        }
        y += 54;
    }
    if (uiButton("Main menu", cx - 150, y + 162, 300, 44)) {
        g_state = GS_MENU;
        g_menuPage = 0;
    }
    if (uiButton("Quit", cx - 150, y + 216, 300, 44)) g_running = false;
}

void drawUI(float dt) {
    (void)dt;
    bool l = g_lmb;
    s_click = l && !s_prevL && !g_captured;
    s_prevL = l;
    s_sliderId = 0;

    glUseProgram(0);
    glBindVertexArray(0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, g_w, g_h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(1.f);
    float cx = g_w * 0.5f, cy = g_h * 0.5f;
    switch (g_state) {
        case GS_MENU: mainMenu(cx, cy); break;
        case GS_PLAY:
            hud(cx, cy);
            if (!g_captured) drawText(cx - 120, cy - 40, "Click to capture the mouse", 1, 0.9f, 0.4f);
            break;
        case GS_PAUSE: pauseMenu(cx, cy); break;
        case GS_EDITOR: editorDrawUI(); break;
        case GS_EDITOR_MENU: editorMenuUI(cx, cy); break;
        case GS_INVENTORY:
            inventory(cx, cy);
            break;
    }
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    g_typedN = 0;  // typed characters are offered to the text fields of this frame only
    g_typed[0] = 0;
}
