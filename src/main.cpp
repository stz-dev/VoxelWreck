// VoxelWreck - a small destruction sandbox with its own engine.
// Win32 + OpenGL 3.3, no external libraries. This file: window, input, main loop, self-test.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "enemy.h"
#include "game.h"
#include "audio.h"
#include <unordered_map>
static float g_cpuMax[3] = {0, 0, 0};  // worst frame times (ms) between demo log lines

HWND g_hwnd;
char g_typed[64];
int g_typedN = 0;
static HDC g_hdc;
int g_w = 1600, g_h = 900;
bool g_running = true;
bool g_keys[256], g_keysPrev[256];
bool g_lmb = false, g_rmb = false, g_lmbPrev = false, g_rmbPrev = false;
bool g_captured = false;
float g_mdx = 0, g_mdy = 0;
int g_mx = 0, g_my = 0;
int g_wheel = 0;
bool g_fullscreen = false;
bool cellBlockedByPlayer(int x, int y, int z);

bool pressed(int vk) { return g_keys[vk] && !g_keysPrev[vk]; }

void setCapture(bool c) {
    if (c == g_captured) return;
    g_captured = c;
    if (c) {
        RECT r;
        GetClientRect(g_hwnd, &r);
        POINT a = {r.left, r.top}, b = {r.right, r.bottom};
        ClientToScreen(g_hwnd, &a);
        ClientToScreen(g_hwnd, &b);
        RECT clip = {a.x, a.y, b.x, b.y};
        ClipCursor(&clip);
        ShowCursor(FALSE);
    } else {
        ClipCursor(nullptr);
        ShowCursor(TRUE);
    }
    g_lmbPrev = g_lmb;  // the click that captured/released must not fire a tool
}

void toggleFullscreen() {
    static WINDOWPLACEMENT prev = {sizeof(WINDOWPLACEMENT)};
    DWORD style = GetWindowLongA(g_hwnd, GWL_STYLE);
    if (!g_fullscreen) {
        MONITORINFO mi = {sizeof(mi)};
        if (GetWindowPlacement(g_hwnd, &prev) && GetMonitorInfoA(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongA(g_hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(g_hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_fullscreen = true;
        }
    } else {
        SetWindowLongA(g_hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g_hwnd, &prev);
        SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = false;
    }
}

static void escapePressed() {
    switch (g_state) {
        case GS_PLAY:
            g_state = GS_PAUSE;
            g_menuPage = 0;
            setCapture(false);
            break;
        case GS_PAUSE:
            if (g_menuPage) g_menuPage = 0;
            else {
                g_state = GS_PLAY;
                setCapture(true);
            }
            break;
        case GS_INVENTORY:
            g_state = GS_PLAY;
            setCapture(true);
            break;
        case GS_MENU:
            g_menuPage = 0;
            break;
        case GS_EDITOR:
            g_state = GS_EDITOR_MENU;
            setCapture(false);
            break;
        case GS_EDITOR_MENU:
            g_state = GS_EDITOR;
            setCapture(true);
            break;
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
            g_running = false;
            return 0;
        case WM_SIZE:
            g_w = LOWORD(lp);
            g_h = HIWORD(lp);
            if (g_captured) {
                setCapture(false);
                setCapture(true);
            }
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wp < 256) {
                if (!g_keys[wp]) {
                    if (wp == VK_ESCAPE) escapePressed();
                    if (wp == VK_F3) S.showFps = !S.showFps;  // debug overlay
                    if (wp == VK_TAB || wp == 'I') {
                        if (g_state == GS_PLAY) {
                            g_state = GS_INVENTORY;
                            setCapture(false);
                        } else if (g_state == GS_INVENTORY) {
                            g_state = GS_PLAY;
                            setCapture(true);
                        }
                    }
                }
                g_keys[wp] = true;
            }
            return 0;
        case WM_CHAR:
            if (wp >= 32 && wp < 127 && g_typedN < 63) {
                g_typed[g_typedN++] = (char)wp;
                g_typed[g_typedN] = 0;
            } else if (wp == 8 && g_typedN < 63) {  // backspace travels as \b
                g_typed[g_typedN++] = 8;
                g_typed[g_typedN] = 0;
            }
            return 0;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wp < 256) g_keys[wp] = false;
            return 0;
        case WM_MOUSEMOVE:
            g_mx = (short)LOWORD(lp);
            g_my = (short)HIWORD(lp);
            return 0;
        case WM_LBUTTONDOWN:
            g_lmb = true;
            if ((g_state == GS_PLAY || (g_state == GS_EDITOR && !editorPanelOpen())) && !g_captured) {
                setCapture(true);
                g_lmbPrev = true;
            }
            return 0;
        case WM_LBUTTONUP:
            g_lmb = false;
            return 0;
        case WM_RBUTTONDOWN:
            g_rmb = true;
            return 0;
        case WM_RBUTTONUP:
            g_rmb = false;
            return 0;
        case WM_MOUSEWHEEL:
            g_wheel += GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1;
            return 0;
        case WM_KILLFOCUS:
            memset(g_keys, 0, sizeof(g_keys));
            g_lmb = g_rmb = false;
            setCapture(false);
            if (g_state == GS_PLAY) {
                g_state = GS_PAUSE;
                g_menuPage = 0;
            }
            return 0;
        case WM_INPUT: {
            RAWINPUT ri;
            UINT size = sizeof(ri);
            if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
                ri.header.dwType == RIM_TYPEMOUSE && g_captured) {
                g_mdx += (float)ri.data.mouse.lLastX;
                g_mdy += (float)ri.data.mouse.lLastY;
            }
            break;
        }
    }
    return DefWindowProcA(h, msg, wp, lp);
}

// ---------------------------------------------------------------- scripted self-test (--demo)
static bool g_demo = false;
static float g_demoT = 0;
static int g_demoStage = 0;
static FILE* g_demoLog = nullptr;
// writes the back buffer to a 24-bit BMP (demo mode: works even when the desktop cannot be captured)
static void saveShot(const char* path) {
    int w = g_w & ~3, h = g_h;
    if (w <= 0 || h <= 0) return;
    std::vector<uint8_t> px((size_t)w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, w, h, 0x80E0 /* GL_BGR */, GL_UNSIGNED_BYTE, px.data());
    FILE* f = fopen(path, "wb");
    if (!f) return;
    uint32_t dataSize = (uint32_t)px.size(), fileSize = 54 + dataSize;
    uint8_t hd[54] = {'B', 'M'};
    memcpy(hd + 2, &fileSize, 4);
    uint32_t off = 54, hsz = 40;
    memcpy(hd + 10, &off, 4);
    memcpy(hd + 14, &hsz, 4);
    memcpy(hd + 18, &w, 4);
    memcpy(hd + 22, &h, 4);
    hd[26] = 1;
    hd[28] = 24;
    memcpy(hd + 34, &dataSize, 4);
    fwrite(hd, 1, 54, f);
    fwrite(px.data(), 1, px.size(), f);
    fclose(f);
}
static void demoLook(V3 from, V3 at) {
    P.p = from;
    P.v = V3();
    V3 d = normalize(at - (from + V3(0, PEYE, 0)));
    P.yaw = std::atan2(d.x, -d.z);
    P.pitch = std::asin(d.y);
}
// --vtest N: drive the first vehicle of type N with W held, log its motion (quick vehicle check)
static int g_vtest = -1;
static void vtestUpdate(float dt) {
    g_demoT += dt;
    static int vi = -1;
    if (vi < 0 && g_demoT > 0.5f) {
        for (int i = 0; i < (int)g_vehicles.size() && vi < 0; i++)
            if (g_vehicles[i].type == g_vtest) vi = i;
        if (vi < 0) { g_running = false; return; }
        P.fly = false;
        P.vehicle = vi;
        g_vehicles[vi].driven = true;
        if (Body* b = findBody(g_vehicles[vi].bodyId)) {
            V3 f = b->R * V3(0, 0, 1);
            P.yaw = std::atan2(f.x, -f.z);
            P.pitch = -0.25f;
            wakeBody(*b);
        }
    }
    bool heli = g_vtest == VT_HELI;
    if (g_vtest == VT_PLANE) {  // full throttle, rotate at speed, climb, a banked turn, level off
        g_keys[VK_SHIFT] = g_demoT > 1.f && g_demoT < 3.f;
        Vehicle* pv = vi >= 0 ? &g_vehicles[vi] : nullptr;
        static bool rotated = false;
        static float rotT = 0;
        if (pv && !rotated && pv->speed > 95.f) { rotated = true; rotT = g_demoT; }
        g_keys['S'] = rotated && g_demoT < rotT + 1.0f;
        g_keys['A'] = false;
        g_keys['W'] = false;
        // then mouse aim: look slightly up, later turn the view 90 degrees to the left and back to level
        if (rotated) P.pitch = 0.08f;
        if (rotated && g_demoT > rotT + 6.f && g_demoT < rotT + 8.f) P.yaw -= dt * 0.785f;
    } else {
        g_keys['W'] = g_demoT > (heli ? 4.f : 1.f) && g_demoT < 9.f;
        g_keys['A'] = g_demoT > 6.f && g_demoT < 7.5f;
    }
    if (heli) g_keys[VK_SHIFT] = g_demoT > 1.f && g_demoT < 5.f;
    g_lmb = g_vtest == VT_TANK && ((g_demoT > 3.f && g_demoT < 3.3f) || (g_demoT > 8.f && g_demoT < 8.3f));
    if (g_vtest == VT_TANK && g_demoT > 4.f && g_demoT < 7.f) P.yaw += dt * 0.7f;  // look around: the turret follows
    static float acc = 0;
    acc += dt;
    if (vi >= 0 && acc > 0.5f && g_demoLog) {
        acc = 0;
        Vehicle& v = g_vehicles[vi];
        Body* b = findBody(v.bodyId);
        int ng = 0;
        for (int i = 0; i < v.nWheels; i++) ng += v.grounded[i];
        if (b)
            fprintf(g_demoLog, "t=%.1f pos=(%.0f %.1f %.0f) v=%.1f spd=%.1f mass=%.0f sub=%.2f ground=%d/%d asleep=%d up=%.2f eng=%.2f projs=%d veh=%d hp=%.0f fuel=%.3f burn=%.1f\n", g_demoT, b->pos.x,
                    b->pos.y, b->pos.z, length(b->v), v.speed, b->mass, b->submerged, ng, v.nWheels, (int)b->asleep, (b->R * V3(0, 1, 0)).y, v.engine,
                    (int)g_projs.size(), P.vehicle, v.health, v.fuel, v.burnT);
        if (b) {
            V3 f = b->R * V3(0, 0, 1), u = b->R * V3(0, 1, 0), r = b->R * V3(1, 0, 0);
            float hd = std::atan2(f.x, f.z) * 57.3f, vd = length(V3(b->v.x, 0, b->v.z)) > 2.f ? std::atan2(b->v.x, b->v.z) * 57.3f : 0.f;
            fprintf(g_demoLog, "      heading %.1f  moving %.1f  slip %.1f  roll %.1f  pitch %.1f  yawrate %.2f  turret %.1f gun %.1f\n", hd, vd, vd ? vd - hd : 0.f,
                    std::asin(std::max(-1.f, std::min(1.f, r.y))) * 57.3f, std::asin(std::max(-1.f, std::min(1.f, f.y))) * 57.3f, b->w.y,
                    v.turretYaw * 57.3f, v.gunPitch * 57.3f);
            (void)u;
        }
        else
            fprintf(g_demoLog, "t=%.1f body gone\n", g_demoT);
        fflush(g_demoLog);
    }
    if (g_demoT > (g_vtest == VT_PLANE || g_vtest == VT_HELI ? 22.f : 10.f)) g_running = false;
}
static bool g_fireDemo = false, g_genShot = false, g_liqDemo = false, g_enemyDemo = false;
static void demoUpdate(float dt) {
    g_demoT += dt;
    const float G = (float)GROUND;
    if (g_enemyDemo) {  // --enemytest: one enemy of each kind, a repairer next to a blown-up wall
        static V3 wallHit, wallDir;
        static int idMender = -1, tCh = 0, tSh = 1, tBo = 2, tMe = 3;
        g_showHelp = false;
        S.playerDamage = true;
        V3 c = W->playerSpawn;
        if (g_demoStage == 0) {
            EnemyType ch; ch.name = "Chaser"; ch.kind = EK_CHASER; ch.damage = 8; ch.speed = 12;
            EnemyType sh; sh.name = "Gunner"; sh.kind = EK_SHOOTER; sh.range = 90; sh.damage = 4; sh.attackRate = 0.8f; sh.col[0] = 60; sh.col[1] = 70; sh.col[2] = 110;
            EnemyType bo; bo.name = "Bomber"; bo.kind = EK_BOMBER; bo.hp = 30; bo.speed = 30; bo.range = 3; bo.col[0] = 170; bo.col[1] = 150; bo.col[2] = 40;
            EnemyType me; me.name = "Mender"; me.kind = EK_REPAIRER; me.hp = 80; me.speed = 22; me.damage = 0; me.repairRate = 25; me.col[0] = 220; me.col[1] = 170; me.col[2] = 40;
            tCh = enemyDefine(ch); tSh = enemyDefine(sh); tBo = enemyDefine(bo); tMe = enemyDefine(me);
            enemiesReset();
            // the nearest building wall around the spawn
            float best = 1e9f;
            for (int a = 0; a < 16; a++) {
                V3 d(std::cos(a * 0.3927f), 0, std::sin(a * 0.3927f));
                RayHit h;
                if (raycastAll(c + V3(0, 8, 0), d, 120.f, h) && h.t < best && !h.bodyId && !isTerrain(h.mat)) { best = h.t; wallHit = h.pos; wallDir = d; }
            }
            P.p = c;
            fprintf(g_demoLog, "spawn %.0f %.0f %.0f wall at %.0f %.0f %.0f (%.0f away)\n", c.x, c.y, c.z, wallHit.x, wallHit.y, wallHit.z, best);
            g_demoStage = 1;
        }
        if (g_demoStage == 1 && g_demoT > 1.f) {
            V3 side(-wallDir.z, 0, wallDir.x);
            enemySpawn(tCh, c - wallDir * 60.f + side * 10.f);
            enemySpawn(tCh, c - wallDir * 70.f - side * 10.f);
            enemySpawn(tSh, c - wallDir * 80.f);
            enemySpawn(tBo, c + side * 90.f);
            explode(wallHit + wallDir * 2.f, 6.f, 4, 3000.f);
            g_demoStage = 2;
        }
        if (idMender < 0 && g_demoT > 1.8f) idMender = enemySpawn(tMe, wallHit - wallDir * 8.f + V3(0, -6, 0));
        // look at the wall and the mender (the player stands; enemies come to him)
        V3 lookAt = g_demoT < 5.f ? c - wallDir * 30.f : g_demoT < 9.f ? wallHit - V3(0, 4, 0) : c - wallDir * 40.f;
        V3 d = normalize(lookAt - (P.p + V3(0, PEYE, 0)));
        P.yaw = std::atan2(d.x, -d.z);
        P.pitch = std::asin(d.y);
        if (g_demoStage == 2 && g_demoT > 10.f) {  // shoot the first chaser with a rifle round, blow up the gunner
            for (auto& e : g_enemies)
                if (!e.dead && e.type == tCh) { enemyDamage(e.id, 40.f, V3(0, 0, 0)); break; }
            for (auto& e : g_enemies)
                if (!e.dead && e.type == tSh) { explode(e.p + V3(0, 2, 0), 5.f, 3, 2000.f); break; }
            g_demoStage = 3;
        }
        static float acc = 0;
        acc += dt;
        if (acc > 0.5f) {
            acc = 0;
            fprintf(g_demoLog, "t=%.1f hp=%.0f dead=%d P=%.0f,%.0f,%.0f repaired=%lld enemies=%d", g_demoT, P.hp, P.deadT > 0, P.p.x, P.p.y, P.p.z, g_enemyRepaired, (int)g_enemies.size());
            for (auto& e : g_enemies)
                fprintf(g_demoLog, " | %s %.0f,%.0f,%.0f hp%.0f%s%s", g_enemyTypes[e.type].name.c_str(), e.p.x, e.p.y, e.p.z, e.hp, e.seen ? " sees" : "", e.working ? " WORK" : "");
            fprintf(g_demoLog, "\n");
            fflush(g_demoLog);
        }
        (void)idMender;
        if (g_demoT > 16.f) g_running = false;
        return;
    }
    if (g_liqDemo) {  // --liquidtest: pour petrol on the street and water onto a roof, light the petrol
        P.fly = true;
        g_showHelp = false;
        V3 c = W->playerSpawn;
        demoLook(c + V3(-30, 28, -30), c + V3(0, 0, 0));
        if (g_demoT > 0.5f && g_demoT < 3.5f)
            for (int k = 0; k < 6; k++) liquidAdd((int)c.x, GROUND + 6, (int)c.z, LQ_FUEL, 8);
        if (g_demoT > 0.5f && g_demoT < 3.0f)
            for (int k = 0; k < 4; k++) liquidAdd((int)c.x + 14, GROUND + 30, (int)c.z - 10, LQ_WATER, 8);
        if (g_demoT > 6.0f && g_demoStage == 0) {
            igniteLiquid(c, 3.f);
            g_demoStage = 1;
        }
        static float acc = 0;
        acc += dt;
        if (acc > 0.5f) {
            acc = 0;
            fprintf(g_demoLog, "t=%.1f liquid cells %d fires %d\n", g_demoT, liquidCount(), fireCount());
            fflush(g_demoLog);
        }
        if (g_demoT > 15.f) g_running = false;
        return;
    }
    if (g_genShot) {  // --genshot (with --wsize N): views of the generated world from above (shots at 4 / 7.5 / 14 s)
        P.fly = true;
        g_showHelp = false;
        V3 c(WX * 0.5f, G, WZ * 0.5f);
        if (g_demoT < 6.f) demoLook(V3(WX * 0.1f, G + WX * 0.22f, WZ * 0.1f), c);
        else if (g_demoT < 10.f) demoLook(V3(WX * 0.9f, G + WX * 0.18f, WZ * 0.85f), c);
        else demoLook(W->playerSpawn + V3(0, 40, 60), W->playerSpawn);
        if (g_demoT > 15.f) g_running = false;
        return;
    }
    if (g_fireDemo) {  // --firedemo: a whole district on fire, keep it burning, log frame times
        static float acc = 10.f;
        acc += dt;
        if (g_demoStage == 0) {
            g_showHelp = false;
            P.fly = true;
            demoLook(V3(200, G + 40, 160), V3(320, G + 10, 330));
            g_demoStage = 1;
        }
        if (acc > 1.f) {
            acc = 0;
            int n = 0;
            for (int k = 0; k < 40 && fireCount() < 6800; k++)
                n += igniteSphere(V3(150.f + frnd() * 400.f, G + frnd() * 30.f, 150.f + frnd() * 400.f), 14.f, 1.f);
            fprintf(g_demoLog, "--- ignited %d (fires %d)\n", n, fireCount());
        }
        if (g_demoT > 36.f && g_demoStage == 1) {  // restart with the city burning: how long does it take?
            DWORD t0 = GetTickCount();
            int fires = fireCount();
            resetGame();
            fprintf(g_demoLog, "--- resetGame with %d fires: %lu ms\n", fires, GetTickCount() - t0);
            g_demoStage = 2;
        }
        if (g_demoT > 40.f) g_running = false;
        goto demoLog;
    }
    if (g_demoStage == 0) {
        g_showHelp = false;
        P.fly = true;
        demoLook(V3(178, G + 4, 100), V3(212, G + 30, 40));
        g_demoStage = 1;
    }
    if (g_demoStage == 1 && g_demoT > 1.0f) {  // water tower: cut all four legs, shove it onto the house
        for (int y = 3; y <= 9; y += 3)
            for (float lx : {206.5f, 224.5f})
                for (float lz : {31.5f, 49.5f}) destroySphere(V3(lx, G + y, lz), 3.f, 9, 200, 6.f);
        g_demoStage = 2;
    }
    if (g_demoStage == 2 && g_demoT > 1.3f) {
        applyExplosionImpulse(V3(236.f, G + 57.f, 41.f), 12.f, 500000.f);
        g_demoStage = 3;
    }
    if (g_demoStage == 3 && g_demoT > 5.0f) {  // concrete tower: remove 8 of 9 ground-floor columns
        demoLook(V3(96, G + 10, 200), V3(146, G + 40, 144));
        int cols[3] = {124, 144, 164};
        int n = 0;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) {
                if (i == 2 && j == 2) continue;
                for (int y = 4; y <= 10; y += 3) destroySphere(V3(cols[i] + 2.f, G + y, cols[j] - 0.f), 3.6f, 9, 30, 4.f);
                n++;
            }
        fprintf(g_demoLog, "--- removed %d tower columns\n", n);
        g_demoStage = 4;
    }
    if (g_demoStage == 4 && g_demoT > 12.0f) {  // set the brick house on fire
        demoLook(V3(40, G, 100), V3(45, G + 10, 66));
        int lit = igniteSphere(V3(57, G + 5, 57), 5.f, 1.f) + igniteSphere(V3(30, G + 31, 30), 4.f, 1.f);
        lit += igniteSphere(V3(68, G + 14, 70), 4.f, 1.f);
        fprintf(g_demoLog, "--- ignited %d voxels\n", lit);
        g_demoStage = 5;
    }
    if (g_demoStage == 5 && g_demoT > 15.0f) {  // drive the first car
        P.fly = false;
        P.vehicle = 0;
        P.yaw = 1.5708f;
        P.pitch = -0.25f;
        g_keys['W'] = true;
        g_demoStage = 6;
    }
    if (g_demoStage == 6 && g_demoT > 18.5f) {
        g_keys['W'] = false;
        g_keys[VK_SPACE] = true;
        g_demoStage = 7;
    }
    if (g_demoStage == 7 && g_demoT > 20.0f) {  // night + rain
        g_keys[VK_SPACE] = false;
        g_keys['E'] = true;
        S.timeOfDay = 22.5f;
        S.weather = WE_RAIN;
        g_demoStage = 8;
    }
    if (g_demoStage == 8 && g_demoT > 20.2f) {
        g_keys['E'] = false;
        P.fly = true;
        demoLook(V3(70, G + 25, 120), V3(40, G + 15, 45));
        g_demoStage = 9;
    }
    static int planeIdx = -1;
    if (g_demoStage == 9 && g_demoT > 27.f) {  // daytime again: take off with the plane on the runway
        S.timeOfDay = 13.f;
        S.weather = WE_CLEAR;
        for (int i = 0; i < (int)g_vehicles.size() && planeIdx < 0; i++)
            if (g_vehicles[i].type == VT_PLANE) planeIdx = i;
        if (planeIdx >= 0) {
            P.fly = false;
            P.vehicle = planeIdx;
            g_vehicles[planeIdx].driven = true;
            if (Body* pb = findBody(g_vehicles[planeIdx].bodyId)) {
                V3 f = pb->R * V3(0, 0, 1);
                P.yaw = std::atan2(f.x, -f.z);
                P.pitch = -0.2f;
                wakeBody(*pb);
            }
            g_keys[VK_SHIFT] = true;
        }
        g_demoStage = 10;
    }
    if (g_demoStage == 10 && g_demoT > 29.f) {
        g_keys[VK_SHIFT] = false;
        g_demoStage = 11;
    }
    if (g_demoStage == 11 && g_demoT > 28.6f) {  // rotate
        g_keys['S'] = true;
        g_demoStage = 12;
    }
    if (g_demoStage == 12 && g_demoT > 30.3f) {
        g_keys['S'] = false;
        g_demoStage = 13;
    }
    if (g_demoStage == 13 && g_demoT > 46.f) g_running = false;

demoLog:
    static float logAcc = 0;
    logAcc += dt;
    if (g_demoLog && logAcc > 0.5f) {
        logAcc = 0;
        int awake = 0, nan = 0;
        Body* big = nullptr;
        for (auto& b : g_bodies) {
            if (!b->asleep) awake++;
            if (!(b->pos.x == b->pos.x) || !(b->q.w == b->q.w)) nan++;
            if (!big || b->mass > big->mass) big = b.get();
        }
        fprintf(g_demoLog, "t=%.1f fps=%.0f bodies=%d awake=%d debris=%d fire=%d joints=%d destroyed=%lld nan=%d", g_demoT, g_fps,
                (int)g_bodies.size(), awake, (int)g_debris.size(), fireCount(), (int)g_joints.size(), g_destroyed, nan);
        fprintf(g_demoLog, " cpuMax upd=%.0f mesh=%.0f rend=%.0f", g_cpuMax[0], g_cpuMax[1], g_cpuMax[2]);
        g_cpuMax[0] = g_cpuMax[1] = g_cpuMax[2] = 0;
        fprintf(g_demoLog, " phys sub=%.0f brk=%.0f mrg=%.0f deb=%.0f str=%.0f fire=%.0f", g_prof[0], g_prof[1], g_prof[2], g_prof[3], g_prof[4], g_prof[5]);
        for (float& f : g_prof) f = 0;
        extern float g_fireProf[3];
        fprintf(g_demoLog, " fireFlush=%.0f fireLoop=%.0f", g_fireProf[0], g_fireProf[1]);
        g_fireProf[0] = g_fireProf[1] = 0;
        if (big) fprintf(g_demoLog, " biggest=%.0fkg@(%.0f %.0f %.0f)%s", big->mass, big->pos.x, big->pos.y, big->pos.z, big->asleep ? "z" : "");
        if (!g_vehicles.empty()) {
            if (Body* cb = findBody(g_vehicles[0].bodyId))
                fprintf(g_demoLog, " car0=(%.0f %.1f %.0f) v=%.0f up=%.2f", cb->pos.x, cb->pos.y, cb->pos.z, g_vehicles[0].speed, (cb->R * V3(0, 1, 0)).y);
        }
        if (planeIdx >= 0)
            if (Body* pb = findBody(g_vehicles[planeIdx].bodyId))
                fprintf(g_demoLog, " plane=(%.0f %.1f %.0f) spd=%.0f thr=%.2f up=%.2f fwdY=%.2f", pb->pos.x, pb->pos.y, pb->pos.z, length(pb->v),
                        g_vehicles[planeIdx].engine, (pb->R * V3(0, 1, 0)).y, (pb->R * V3(0, 0, 1)).y);
        extern const char* renderStats();
        fprintf(g_demoLog, "\n    gpu: %s", renderStats());
        fprintf(g_demoLog, "\n");
        fflush(g_demoLog);
    }
}

#include <psapi.h>
static FILE* g_memLog = nullptr;
void memLog(const char* tag) {
    if (!g_memLog) return;
    PROCESS_MEMORY_COUNTERS_EX pc = {};
    pc.cb = sizeof(pc);
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pc, sizeof(pc));
    static DWORD last = GetTickCount();
    DWORD now = GetTickCount();
    fprintf(g_memLog, "%-24s private %6.0f MB  ws %6.0f MB  +%lu ms\n", tag, pc.PrivateUsage / 1048576.0, pc.WorkingSetSize / 1048576.0, now - last);
    last = now;
    fflush(g_memLog);
}
int WINAPI WinMain(HINSTANCE hi, HINSTANCE, LPSTR cmdLine, int) {
    if (cmdLine && strstr(cmdLine, "--memlog")) g_memLog = fopen("mem_log.txt", "w");
    memLog("start");
    bool menuShot = cmdLine && strstr(cmdLine, "--menu");
    if (cmdLine && strstr(cmdLine, "--vtest ")) {
        g_vtest = atoi(strstr(cmdLine, "--vtest ") + 8);
        g_demo = true;
        g_demoLog = fopen("vtest_log.txt", "w");
    } else if (cmdLine && strstr(cmdLine, "--firedemo")) {
        g_demo = true;
        g_fireDemo = true;
        g_demoLog = fopen("firedemo_log.txt", "w");
    } else if (cmdLine && strstr(cmdLine, "--enemytest")) {
        g_demo = true;
        g_enemyDemo = true;
        g_demoLog = fopen("enemy_log.txt", "w");
    } else if (cmdLine && strstr(cmdLine, "--liquidtest")) {
        g_demo = true;
        g_liqDemo = true;
        g_demoLog = fopen("liquid_log.txt", "w");
    } else if (cmdLine && strstr(cmdLine, "--genshot")) {
        g_demo = true;
        g_genShot = true;
    } else if (cmdLine && strstr(cmdLine, "--demo")) {
        g_demo = true;
        g_demoLog = fopen("demo_log.txt", "w");
    }
    // ---- which world: its size decides the memory and GPU volumes, so it is chosen before anything is created
    bool testRun = g_demo || (cmdLine && (strstr(cmdLine, "--structtest") || strstr(cmdLine, "--maptest") || strstr(cmdLine, "--circuittest") || strstr(cmdLine, "--savetest")));
    int startSlot = -1;
    if (testRun) {  // tests: nobody dies, mods' enemies do not appear by themselves
        S.playerDamage = false;
        g_enemyAutoSpawn = false;
    }
    if (!testRun) {
        settingsLoad();
        worldsInit();
        startSlot = worldLast();
        if (const char* w = cmdLine ? strstr(cmdLine, "--world ") : nullptr) startSlot = atoi(w + 8) - 1;
        if (startSlot < 0 || startSlot >= MAX_WORLDS || !g_slots[startSlot].used) {
            startSlot = -1;
            for (int i = 0; i < MAX_WORLDS && startSlot < 0; i++)
                if (g_slots[i].used) startSlot = i;
        }
        if (startSlot >= 0) setWorldDims(WORLD_SIZES[g_slots[startSlot].size][0], WORLD_SIZES[g_slots[startSlot].size][1]);
    } else if (const char* w = cmdLine ? strstr(cmdLine, "--wsize ") : nullptr) {  // tests: --wsize 0..3 + a random world
        int s = std::max(0, std::min(NWSIZES - 1, atoi(w + 8)));
        extern bool g_testRandom;
        g_testRandom = true;
        setWorldDims(WORLD_SIZES[s][0], WORLD_SIZES[s][1]);
    }
    SetProcessDPIAware();
    WNDCLASSA wc = {};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(1));
    wc.lpszClassName = "VoxelWreckWnd";
    RegisterClassA(&wc);
    RECT r = {0, 0, g_w, g_h};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = CreateWindowA("VoxelWreckWnd", "VoxelWreck", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                           r.bottom - r.top, nullptr, nullptr, hi, nullptr);
    g_hdc = GetDC(g_hwnd);

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    int pf = ChoosePixelFormat(g_hdc, &pfd);
    SetPixelFormat(g_hdc, pf, &pfd);
    HGLRC rc = wglCreateContext(g_hdc);
    wglMakeCurrent(g_hdc, rc);

    const char* ver = (const char*)glGetString(GL_VERSION);
    int major = ver ? ver[0] - '0' : 0;
    int minor = (ver && ver[1] == '.') ? ver[2] - '0' : 0;
    if (major < 3 || (major == 3 && minor < 3)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "OpenGL 3.3 is required, found: %s", ver ? ver : "none");
        MessageBoxA(nullptr, msg, "VoxelWreck", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (const char* missing = glLoadFunctions()) {
        MessageBoxA(nullptr, missing, "Missing OpenGL function", MB_OK | MB_ICONERROR);
        return 1;
    }
    typedef BOOL(WINAPI * PFNSWAP)(int);
    if (PFNSWAP swap = (PFNSWAP)glGetProc("wglSwapIntervalEXT")) swap(1);

    HFONT font = CreateFontA(-16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             FF_DONTCARE | DEFAULT_PITCH, "Consolas");
    SelectObject(g_hdc, font);
    SIZE sz;
    if (GetTextExtentPoint32A(g_hdc, "MMMMMMMMMM", 10, &sz)) g_fontW = sz.cx / 10.f;
    g_fontBase = glGenLists(96);
    if (!wglUseFontBitmapsA(g_hdc, 32, 96, g_fontBase)) wglUseFontBitmapsA(g_hdc, 32, 96, g_fontBase);
    HFONT big = CreateFontA(-46, 0, 0, 0, FW_HEAVY, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                            FF_DONTCARE | DEFAULT_PITCH, "Consolas");
    SelectObject(g_hdc, big);
    if (GetTextExtentPoint32A(g_hdc, "MMMMMMMMMM", 10, &sz)) g_bigW = sz.cx / 10.f;
    g_fontBig = glGenLists(96);
    if (!wglUseFontBitmapsA(g_hdc, 32, 96, g_fontBig)) wglUseFontBitmapsA(g_hdc, 32, 96, g_fontBig);
    SelectObject(g_hdc, font);
    g_fontW = 11.f;  // the UI uses the built-in pixel font (render.cpp), not the GDI glyphs
    g_bigW = 28.f;

    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.hwndTarget = g_hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    memLog("gl context");
    initRender();
    memLog("initRender");
    audioInit();
    memLog("audio");
    W = new World();
    memLog("world alloc");
    g_cellBlocked = cellBlockedByPlayer;
    g_substepHook = vehicleSubstep;
    modsInit();  // after the world and the sound exist: mods change materials, sounds, values
    memLog("mods");
    if (startSlot >= 0) worldOpen(startSlot);
    resetGame();
    memLog("resetGame");
    rebuildDirtyChunks(NCHUNK);
    memLog("meshes");
    if (g_demo) {
        g_state = GS_PLAY;
        S.quality = 1;
    }
    float menuShotT = 0;
    if (menuShot && strstr(cmdLine, "--menu worlds")) {
        worldsScan();
        g_menuPage = 3;
    }
    if (cmdLine && strstr(cmdLine, "--maptest")) {  // load the saved custom map, report, quit
        const char* mp = "maps\\custom.vxm";
        bool ok = loadMap(mp);
        if (FILE* f = fopen("maptest_log.txt", "w")) {
            fprintf(f, "load %s: %s size %d x %d cars %d lamps %d\n", mp, ok ? "OK" : "FAILED", W->sizeX, W->sizeZ, (int)W->cars.size(), (int)W->lamps.size());
            fclose(f);
        }
        fflush(nullptr);
        TerminateProcess(GetCurrentProcess(), 0);
    }

    if (cmdLine && strstr(cmdLine, "--savetest")) {  // save, reload and compare the world; report size and time
        FILE* f = fopen("save_log.txt", "w");
        std::vector<uint8_t> m0 = W->mat, s0 = W->shade;
        DWORD t0 = GetTickCount();
        bool ok = saveMap("worlds\\_savetest.vxm");
        DWORD t1 = GetTickCount();
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        GetFileAttributesExA("worlds\\_savetest.vxm", GetFileExInfoStandard, &fa);
        bool ok2 = loadMap("worlds\\_savetest.vxm");
        DWORD t2 = GetTickCount();
        fprintf(f, "save %d (%lu ms) %.2f MB, load %d (%lu ms), mat same %d shade same %d\n", ok, t1 - t0, fa.nFileSizeLow / 1048576.0, ok2, t2 - t1,
                (int)(m0 == W->mat), (int)(s0 == W->shade));
        size_t dAir = 0, dSolid = 0;
        for (size_t i = 0; i < s0.size(); i++)
            if (s0[i] != W->shade[i]) (m0[i] ? dSolid : dAir)++;
        fprintf(f, "shade differences: air %zu solid %zu\n", dAir, dSolid);
        fclose(f);
        DeleteFileA("worlds\\_savetest.vxm");
        fflush(nullptr);
        TerminateProcess(GetCurrentProcess(), 0);
    }
    if (cmdLine && strstr(cmdLine, "--structtest")) {  // cut every support of the tallest buildings, report what falls
        FILE* f = fopen("struct_log.txt", "w");
        struct Cand { int x, z, h; };
        std::vector<Cand> cands;
        for (int z = 8; z < WZ - 8; z += 6)
            for (int x = 8; x < WX - 8; x += 6) {
                int h = 0;
                for (int y = GROUND + 1; y < WY; y++) {
                    uint8_t m = W->get(x, y, z);
                    if (m && !isTerrain(m) && !isAttach(m)) h = y;
                }
                if (h > GROUND + 30) cands.push_back({x, z, h});
            }
        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.h > b.h; });
        int tested = 0;
        std::vector<Cand> used;
        for (auto& c : cands) {
            bool close = false;
            for (auto& u : used) close |= std::abs(u.x - c.x) < 160 && std::abs(u.z - c.z) < 160;
            if (close) continue;
            used.push_back(c);
            if (++tested > 6) break;
            // cut a 3-voxel band through everything (walls, columns) in a 70x70 area 2 voxels above the ground
            int x0 = c.x - 70, x1 = c.x + 70, z0 = c.z - 70, z1 = c.z + 70, y0 = GROUND + 2, y1 = GROUND + 4;
            int cut = 0;
            for (int y = y0; y <= y1; y++)
                for (int z = z0; z <= z1; z++)
                    for (int x = x0; x <= x1; x++)
                        if (World::inside(x, y, z) && W->get(x, y, z) && !isTerrain(W->get(x, y, z)) && !(((x - x0) % 24 < 2) && ((z - z0) % 24 < 2))) { W->setRaw(x, y, z, 0, SHADE_DEF); cut++; }
            size_t nb0 = g_bodies.size();
            detachRegion(x0 - 1, y0 - 1, z0 - 1, x1 + 1, y1 + 1, z1 + 1);
            structQueue(x0, y0, z0, x1, y1, z1, 0.f);
            for (int it = 0; it < 300; it++) { structUpdate(0.05f); Sleep(10); }
            {
                extern void structDebug(int, int, int, int, int, int, char*, int);
                char db[256];
                structDebug(x0 - 2, y0 - 2, z0 - 2, x1 + 2, y1 + 2, z1 + 2, db, sizeof(db));
                extern int g_structJobs, g_structBroken, g_structBent;
                fprintf(f, "   after: %s | jobs %d broken %d bent %d\n", db, g_structJobs, g_structBroken, g_structBent);
            }
            long long fell = 0;
            for (size_t k = nb0; k < g_bodies.size(); k++) fell += (long long)g_bodies[k]->mass;
            int left = 0;  // voxels still standing above the cut
            for (int y = y1 + 1; y < WY; y++)
                for (int z = z0; z <= z1; z++)
                    for (int x = x0; x <= x1; x++) {
                        uint8_t m = W->get(x, y, z);
                        if (m && !isTerrain(m)) left++;
                    }
            {  // where does the top still touch the ground?
                int sx = c.x, sz = c.z, sy = c.h;
                std::unordered_map<int, int> par;
                std::vector<int> q;
                int s0 = World::idx(sx, sy, sz);
                par[s0] = -1;
                q.push_back(s0);
                int found = -1;
                for (size_t h = 0; h < q.size() && found < 0 && q.size() < 3000000; h++) {
                    int v = q[h];
                    int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
                    if (vy == 0 || W->mat[v] == M_BEDROCK) { found = v; break; }
                    static const int NB[6][3] = {{0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}, {0, 1, 0}};
                    for (auto& d : NB) {
                        int nx = vx + d[0], ny = vy + d[1], nz = vz + d[2];
                        if (!World::inside(nx, ny, nz)) continue;
                        int ni = World::idx(nx, ny, nz);
                        if (!W->mat[ni] || !bonds(W->mat[v], W->mat[ni]) || par.count(ni)) continue;
                        par[ni] = v;
                        q.push_back(ni);
                    }
                }
                if (found >= 0) {
                    int last = -1;
                    for (int v = found; v >= 0; v = par[v]) {
                        int vx = v % WX, vz = (v / WX) % WZ, vy = v / (WX * WZ);
                        if (vy >= y0 - 2 && vy <= y1 + 2 && (last < 0 || last != vy)) fprintf(f, "   path %d %d %d mat %d\n", vx, vy, vz, W->mat[v]);
                        last = vy;
                    }
                } else fprintf(f, "   no ground path (visited %d)\n", (int)q.size());
            }
            fprintf(f, "building at %d %d height %d: cut %d voxels, new bodies %d (mass %lld), voxels still standing above %d\n", c.x, c.z, c.h, cut,
                    (int)(g_bodies.size() - nb0), fell, left);
        }
        fclose(f);
        fflush(nullptr);
        TerminateProcess(GetCurrentProcess(), 0);
    }
    if (cmdLine && strstr(cmdLine, "--circuittest")) {  // lever -> wire -> lamp + C4, and a Lua mod tool; report, quit
        FILE* f = fopen("circuit_log.txt", "w");
        int gx = (int)W->playerSpawn.x + 30, gz = (int)W->playerSpawn.z;
        int gy = WY - 1;
        while (gy > 1 && !W->get(gx, gy - 1, gz)) gy--;
        for (int x = gx - 2; x <= gx + 30; x++)  // clear a strip and floor it
            for (int z = gz - 4; z <= gz + 4; z++) {
                for (int y = gy; y < gy + 12; y++) W->setRaw(x, y, z, 0, SHADE_DEF);
                W->setRaw(x, gy - 1, z, M_CONCRETE, SHADE_DEF);
            }
        W->markDirtyBox(gx - 3, gy - 2, gz - 5, gx + 31, gy + 13, gz + 5);
        DeviceDef lever; lever.x = (int16_t)gx; lever.y = (int16_t)gy; lever.z = (int16_t)gz; lever.type = DEV_LEVER;
        DeviceDef lamp = lever; lamp.x = (int16_t)(gx + 22); lamp.type = DEV_LAMP;
        W->devices.push_back(lever);
        W->devices.push_back(lamp);
        for (int x = gx + 2; x <= gx + 20; x++) W->setRaw(x, gy, gz, M_WIRE, SHADE_DEF);
        Charge ch; ch.p = V3(gx + 20.5f, gy + 0.5f, gz + 2.5f); ch.bodyId = 0; ch.fuse = 0; ch.armed = false;
        g_charges.push_back(ch);
        for (int i = 0; i < 5; i++) powerUpdate(0.05f);
        fprintf(f, "before: powered %d lamp %d charges %d\n", (int)g_poweredCells.size(), W->devices[1].on, (int)g_charges.size());
        deviceUse(0);  // lever on
        long long d0 = g_destroyed;
        for (int i = 0; i < 3; i++) powerUpdate(0.05f);
        fprintf(f, "lever on (before the blast): powered %d lamp %d c4 armed %d\n", (int)g_poweredCells.size(), W->devices[1].on,
                g_charges.empty() ? -1 : (int)g_charges[0].armed);
        for (int i = 0; i < 40; i++) { powerUpdate(0.05f); updateProjectiles(0.05f); }
        fprintf(f, "lever on: powered %d lamp %d charges left %d destroyed %lld\n", (int)g_poweredCells.size(), W->devices.size() > 1 ? W->devices[1].on : -1,
                (int)g_charges.size(), g_destroyed - d0);
        fprintf(f, "mods %d models %d tool '%s' errors %d tune rifle.damage %.2f\n", (int)g_mods.size(), (int)g_models.size(), scriptToolName(),
                scriptErrorCount(), tune("rifle.damage", 1.6f));
        // the example mod's Meteor tool, aimed straight down 40 voxels further on
        V3 eye((float)gx + 10, (float)gy + 30, (float)gz + 30);
        d0 = g_destroyed;
        scriptToolUse(true, false, true, eye, V3(0, -1, 0));
        for (int i = 0; i < 60; i++) scriptsTick(0.05f);
        fprintf(f, "meteor: destroyed %lld errors %d\n", g_destroyed - d0, scriptErrorCount());
        if (const VoxModel* m = findModel("robot")) {
            Body* b = spawnModel(*m, V3((float)gx, (float)gy + 20, (float)gz + 10));
            fprintf(f, "robot model: %d voxels, body %s mass %.0f\n", (int)m->vox.size(), b ? "OK" : "FAILED", b ? b->mass : 0.f);
        }
        fclose(f);
        fflush(nullptr);
        TerminateProcess(GetCurrentProcess(), 0);
    }

    LARGE_INTEGER freq, last, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    float fpsAcc = 0;
    int fpsFrames = 0;

    while (g_running) {
        MSG m;
        while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) g_running = false;
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        QueryPerformanceCounter(&now);
        float dt = (float)(now.QuadPart - last.QuadPart) / (float)freq.QuadPart;
        last = now;
        fpsAcc += dt;
        fpsFrames++;
        if (fpsAcc > 0.5f) {
            g_fps = fpsFrames / fpsAcc;
            fpsAcc = 0;
            fpsFrames = 0;
        }
        dt = std::min(dt, 1.f / 30.f);

        LARGE_INTEGER pt0, pt1, pt2, pt3;
        QueryPerformanceCounter(&pt0);
        updateEnvironment(g_state == GS_PAUSE || g_state == GS_INVENTORY ? 0.f : dt);
        if (g_state == GS_PLAY) {
            for (int i = 0; i < 10; i++)
                if (pressed(i == 9 ? '0' : '1' + i)) g_slot = i;
            if (g_wheel) {
                extern void adjustHoldDistance(int);
                adjustHoldDistance(g_wheel);
            }
            if (pressed('T')) g_timeScale = g_timeScale < 1.f ? 1.f : 0.25f;
            if (pressed('H')) g_showHelp = !g_showHelp;
            if (g_demo) {
                if (g_vtest >= 0) vtestUpdate(dt);
                else demoUpdate(dt);
            }
            updatePlayer(dt);
            useTool(dt);
            updateGameplay(dt);
        } else if (g_state == GS_INVENTORY) {
            for (int i = 0; i < 10; i++)
                if (pressed(i == 9 ? '0' : '1' + i)) g_slot = i;
        } else if (g_state == GS_MENU) {
            updateGameplay(dt);
        } else if (g_state == GS_EDITOR) {
            editorUpdate(dt);
        }
        g_wheel = 0;
        {
            extern void audioFrame(float);
            audioFrame(dt);
        }
        if (pressed(VK_F11)) toggleFullscreen();
        g_shake = std::max(0.f, g_shake - dt * 2.5f);
        g_flash = std::max(0.f, g_flash - dt * 4.f);
        g_toolKick = std::max(0.f, g_toolKick - dt * 5.f);
        g_msgT -= dt;

        QueryPerformanceCounter(&pt1);
        rebuildDirtyChunks(24);
        QueryPerformanceCounter(&pt2);
        render();
        drawUI(dt);
        QueryPerformanceCounter(&pt3);
        {
            auto ms = [&](LARGE_INTEGER a, LARGE_INTEGER b) { return (float)(b.QuadPart - a.QuadPart) * 1000.f / (float)freq.QuadPart; };
            g_cpuMax[0] = std::max(g_cpuMax[0], ms(pt0, pt1));
            g_cpuMax[1] = std::max(g_cpuMax[1], ms(pt1, pt2));
            g_cpuMax[2] = std::max(g_cpuMax[2], ms(pt2, pt3));
        }
        if (g_demo) {
            static const float shotT[] = {4.f, 7.5f, 14.f, 17.f, 25.f, 29.5f, 33.f, 38.f, 44.f};
            static int nextShot = 0;
            if (nextShot < (int)(sizeof(shotT) / sizeof(shotT[0])) && g_demoT >= shotT[nextShot]) {
                char nm[64];
                snprintf(nm, sizeof(nm), "demo_shot_%d.bmp", nextShot);
                saveShot(nm);
                nextShot++;
            }
        }
        if (menuShot) {  // --menu: screenshot of the main menu, then quit
            menuShotT += dt;
            if (menuShotT > 3.f) {
                saveShot("menu_shot.bmp");
                g_running = false;
            }
        }
        memcpy(g_keysPrev, g_keys, sizeof(g_keys));
        g_lmbPrev = g_lmb;
        g_rmbPrev = g_rmb;
        SwapBuffers(g_hdc);
        static int fr = 0;
        if (++fr == 120) memLog("frame 120");
    }
    setCapture(false);
    if (!testRun) settingsSave();
    if (g_demoLog) fclose(g_demoLog);
    fflush(nullptr);
    // the structure, physics-pool and audio threads are detached and still running: end the process
    // here instead of letting static destructors free memory under them (crashed on exit)
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
