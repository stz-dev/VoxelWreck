#include "vehicle.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <unordered_map>

std::vector<Vehicle> g_vehicles;
static const float GRAVV = 98.f;

const char* VEHICLE_NAMES[VT_COUNT] = {"Car", "Van", "Pickup", "Plane", "Sports car", "Truck", "Bus", "Tank", "Helicopter", "Boat"};

namespace {
struct Builder {
    std::vector<VoxRec> v;
    std::unordered_map<long long, size_t> at;  // later voxels overwrite earlier ones at the same cell
    static long long key(int x, int y, int z) { return ((long long)(x + 512) << 40) | ((long long)(y + 512) << 20) | (long long)(z + 512); }
    void put(int x, int y, int z, uint8_t m, int pal = 0, int bright = -1) {
        uint8_t s = makeShade(pal, bright >= 0 ? bright : 30 + (int)(hash3(x, y, z) % 5));
        auto it = at.find(key(x, y, z));
        if (it != at.end()) { v[it->second] = VoxRec{x, y, z, m, s}; return; }
        at[key(x, y, z)] = v.size();
        v.push_back(VoxRec{x, y, z, m, s});
    }
    void erase(int x, int y, int z) {
        auto it = at.find(key(x, y, z));
        if (it != at.end()) v[it->second].m = 0;
    }
    void box(int x0, int y0, int z0, int x1, int y1, int z1, uint8_t m, int pal = 0, int bright = -1) {
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                for (int x = x0; x < x1; x++) put(x, y, z, m, pal, bright);
    }
    // hollow box (walls 1 voxel thick)
    void shell(int x0, int y0, int z0, int x1, int y1, int z1, uint8_t m, int pal, bool top, bool bottom) {
        for (int y = y0; y < y1; y++)
            for (int z = z0; z < z1; z++)
                for (int x = x0; x < x1; x++) {
                    bool edge = x == x0 || x == x1 - 1 || z == z0 || z == z1 - 1 || (top && y == y1 - 1) || (bottom && y == y0);
                    if (edge) put(x, y, z, m, pal);
                }
    }
    // wheel arch: clears the body around a wheel at (z, axle height y) on both sides
    void arch(int W, int z, int y, int r) {
        for (int yy = 0; yy <= y + r; yy++)
            for (int zz = z - r - 1; zz <= z + r + 1; zz++) {
                float d = std::sqrt((float)((zz - z) * (zz - z) + (yy - y) * (yy - y)));
                if (d > r + 0.8f && yy > y) continue;
                for (int x : {0, 1, W - 2, W - 1}) erase(x, yy, zz);
            }
    }
    std::vector<VoxRec> done() {
        std::vector<VoxRec> out;
        for (auto& r : v)
            if (r.m) out.push_back(r);
        return out;
    }
};

// Light single-engine plane, ~6 m long, 7 m wingspan. Local frame: x right, y up, z forward.
void buildPlane(Builder& B, int& W, int& L) {
    W = 7;
    L = 56;
    const uint8_t skin = M_PLASTER;  // light skin (composite), metal frame
    for (int z = 0; z < L; z++) {
        int inset = z < 18 ? (18 - z) / 6 : 0;  // tail cone
        int y0 = 3 + (z < 18 ? (18 - z) / 4 : 0), y1 = 11;
        for (int y = y0; y < y1; y++)
            for (int x = inset; x < W - inset; x++) {
                bool edge = x == inset || x == W - inset - 1 || y == y0 || y == y1 - 1 || z == 0 || z == L - 1;
                if (edge) B.put(x, y, z, (y == 7 && z > 8) ? M_PAINT : skin, (y == 7 && z > 8) ? 1 : (z % 9 < 1 ? 1 : 0));
            }
    }
    B.box(1, 3, 6, W - 1, 4, L - 2, M_METAL, 0);
    B.box(1, 4, L, W - 1, 10, L + 4, M_PAINT, 0);
    B.box(2, 5, L + 4, W - 2, 9, L + 6, M_METAL, 0);
    B.box(3, 6, L + 6, 4, 8, L + 8, M_METAL, 0);
    for (int z = 45; z < 54; z += 3) B.put(0, 8, z, M_METAL, 1), B.put(W - 1, 8, z, M_METAL, 1);  // exhaust stubs
    B.box(1, 11, 34, W - 1, 14, 44, M_GLASS);
    B.box(1, 11, 33, W - 1, 13, 34, skin, 0);
    B.box(2, 4, 36, 5, 7, 39, M_FABRIC, 2);
    for (int x = -32; x < W + 32; x++) {
        if (x >= 0 && x < W) continue;
        int tip = (x < -28 || x >= W + 28) ? 1 : 0;
        int c0 = 26 + (std::abs(x - 3) > 24 ? 2 : 0), c1 = 38;
        for (int z = c0; z < c1; z++)
            for (int y = 5; y < 7; y++) B.put(x, y, z, tip ? M_PAINT : skin, tip ? 0 : 0, 31 + (int)(hash3(x, y, z) % 3));
    }
    B.box(-32, 5, 38, -31, 6, 39, M_LAMP);
    B.box(W + 31, 5, 38, W + 32, 6, 39, M_LAMP);
    B.box(-11, 8, 0, W + 11, 9, 7, skin, 0);
    B.box(3, 11, 0, 4, 22, 8, M_PAINT, 0);
    B.box(-5, 2, 24, -4, 5, 25, M_METAL);
    B.box(W + 4, 2, 24, W + 5, 5, 25, M_METAL);
    B.box(3, 1, 50, 4, 3, 51, M_METAL);
}

// Road vehicles share one detailed body: rounded corners, wheel arches, grille, head and tail
// lights, bumpers, mirrors, door seams, number plates and an interior.
struct CarSpec {
    int W, L;
    int floorY;      // chassis plate height
    int beltY;       // top of the lower body
    int roofY;       // roof height (cabin top)
    int hoodLen, trunkLen;
    int cab0, cab1;  // cabin z range (glass area)
    int paint;       // paint colour variant
    bool boxBody;    // van / bus: tall box all the way back
    bool bed;        // pickup bed
};
void buildRoadBody(Builder& B, const CarSpec& s) {
    int W = s.W, L = s.L, p = s.paint;
    B.box(1, s.floorY, 1, W - 1, s.floorY + 1, L - 1, M_METAL, 1);  // heavy chassis plate (low centre of mass)
    // lower body with rounded corners and a slightly sloped hood / boot
    for (int z = 0; z < L; z++)
        for (int y = s.floorY + 1; y <= s.beltY; y++)
            for (int x = 0; x < W; x++) {
                bool cornerX = x == 0 || x == W - 1, cornerZ = z == 0 || z == L - 1;
                if (cornerX && cornerZ) continue;
                if ((cornerX || cornerZ) && y == s.beltY && (z < 2 || z > L - 3)) continue;  // chamfered top edge
                bool edge = x == 0 || x == W - 1 || z == 0 || z == L - 1 || y == s.beltY;
                if (z > L - s.hoodLen && y == s.beltY && z > L - 3) continue;  // hood slopes to the bumper
                if (edge) B.put(x, y, z, M_PAINT, p, 32 + (int)(hash3(x, y, z) % 3));
            }
    // door seams (darker lines) and handles
    for (int y = s.floorY + 2; y < s.beltY; y++)
        for (int x : {0, W - 1}) {
            B.put(x, y, s.cab0 + 1, M_PAINT, p, 22);
            B.put(x, y, (s.cab0 + s.cab1) / 2, M_PAINT, p, 22);
        }
    for (int x : {0, W - 1}) {
        B.put(x, s.beltY - 1, s.cab0 + 4, M_METAL, 2);
        B.put(x, s.beltY - 1, (s.cab0 + s.cab1) / 2 + 3, M_METAL, 2);
    }
    // grille, headlights, indicators, bumpers, plates
    for (int x = 3; x < W - 3; x++)
        for (int y = s.floorY + 2; y <= s.floorY + 3; y++) B.put(x, y, L - 1, M_METAL, (x + y) & 1 ? 1 : 0, 20);
    B.box(1, s.floorY + 3, L - 1, 3, s.floorY + 5, L, M_LAMP);
    B.box(W - 3, s.floorY + 3, L - 1, W - 1, s.floorY + 5, L, M_LAMP);
    B.put(0, s.floorY + 3, L - 2, M_PLASTIC, 3);
    B.put(W - 1, s.floorY + 3, L - 2, M_PLASTIC, 3);
    B.box(1, s.floorY + 3, 0, 3, s.floorY + 5, 1, M_PLASTIC, 1, 40);  // red tail lights
    B.box(W - 3, s.floorY + 3, 0, W - 1, s.floorY + 5, 1, M_PLASTIC, 1, 40);
    B.box(0, s.floorY + 1, L, W, s.floorY + 3, L + 1, M_RUBBER);
    B.box(0, s.floorY + 1, -1, W, s.floorY + 3, 0, M_RUBBER);
    B.box(W / 2 - 2, s.floorY + 3, -1, W / 2 + 2, s.floorY + 4, 0, M_PLASTIC, 0, 40);
    B.box(W / 2 - 2, s.floorY + 3, L, W / 2 + 2, s.floorY + 4, L + 1, M_PLASTIC, 0, 40);
    B.put(2, s.floorY + 1, -1, M_METAL, 2);  // exhaust
    // cabin
    int top = s.roofY;
    if (s.boxBody) {
        int c1 = L - s.hoodLen;
        B.shell(0, s.beltY + 1, 1, W, top, c1, M_PAINT, p, true, false);
        for (int z = 3; z < c1 - 3; z++)  // window band
            for (int y = s.beltY + 2; y < top - 2; y++)
                if ((z % 8) != 0) { B.put(0, y, z, M_GLASS); B.put(W - 1, y, z, M_GLASS); }
        B.box(1, s.beltY + 1, c1 - 1, W - 1, top - 1, c1, M_GLASS);  // windscreen
        B.box(1, s.beltY + 3, 1, W - 1, top - 2, 2, M_GLASS);       // rear window
        B.box(1, top - 1, c1 - 1, W - 1, top, c1, M_PAINT, p);
    } else {
        int c0 = s.cab0, c1 = s.cab1;
        for (int y = s.beltY + 1; y < top; y++) {
            int k = y - s.beltY - 1;
            int f = c1 - k / 2, r = c0 + k / 3;  // raked windscreen and rear window
            for (int z = r; z < f; z++) {
                bool pillar = z == r || z == f - 1 || z == (c0 + c1) / 2;
                for (int x : {0, W - 1}) B.put(x, y, z, pillar ? M_PAINT : M_GLASS, p);
            }
            for (int x = 1; x < W - 1; x++) {
                B.put(x, y, f - 1, (x == 1 || x == W - 2) ? M_PAINT : M_GLASS, p);
                B.put(x, y, r, (x == 1 || x == W - 2) ? M_PAINT : M_GLASS, p);
            }
        }
        int k = top - s.beltY - 1;
        B.box(1, top, c0 + k / 3, W - 1, top + 1, c1 - k / 2, M_PAINT, p);  // roof
        if (s.bed) {
            B.box(1, s.floorY + 1, 1, W - 1, s.floorY + 2, c0, M_WOOD);
            for (int z = 1; z < c0; z++) { B.put(0, s.beltY + 1, z, M_PAINT, p); B.put(W - 1, s.beltY + 1, z, M_PAINT, p); }
            B.box(1, s.beltY + 1, 0, W - 1, s.beltY + 2, 1, M_PAINT, p);
        }
        // mirrors
        B.put(-1, s.beltY + 1, c1 - 2, M_PAINT, p);
        B.put(W, s.beltY + 1, c1 - 2, M_PAINT, p);
    }
    // interior: seats, dashboard, steering wheel
    int sz = s.boxBody ? L - s.hoodLen - 6 : s.cab1 - 7;
    B.box(2, s.floorY + 1, sz, 5, s.floorY + 4, sz + 2, M_FABRIC, 2);
    B.box(W - 5, s.floorY + 1, sz, W - 2, s.floorY + 4, sz + 2, M_FABRIC, 2);
    B.box(2, s.floorY + 4, sz - 1, 5, s.floorY + 6, sz, M_FABRIC, 2);
    B.box(W - 5, s.floorY + 4, sz - 1, W - 2, s.floorY + 6, sz, M_FABRIC, 2);
    int dz = s.boxBody ? L - s.hoodLen - 2 : s.cab1 - 2;
    B.box(1, s.beltY - 1, dz, W - 1, s.beltY, dz + 1, M_PLASTIC, 0, 14);
    B.put(3, s.beltY, dz - 1, M_RUBBER);
}

void buildTank(Builder& B, int& W, int& L, Builder& T) {  // T: the turning turret and gun
    W = 19; L = 38;
    // tracks with road wheels
    for (int side : {0, W - 4})
        for (int z = 0; z < L; z++)
            for (int y = 1; y < 7; y++)
                for (int x = side; x < side + 4; x++) {
                    bool rim = y == 1 || y == 6 || z == 0 || z == L - 1;
                    bool front = (z < 2 && y < 3) || (z > L - 3 && y < 3);
                    if (front) continue;
                    B.put(x, y, z, rim ? M_RUBBER : ((z % 6 == 3 && y >= 2 && y <= 5) ? M_METAL : M_RUBBER), rim ? 0 : 1);
                }
    // hull (armour)
    B.shell(4, 3, 1, W - 4, 9, L - 1, M_HEAVYMETAL, 0, true, true);
    for (int x = 1; x < W - 1; x++) B.put(x, 7, L - 2, M_HEAVYMETAL, 1), B.put(x, 7, 1, M_HEAVYMETAL, 1);
    B.box(0, 7, 2, W, 8, L - 2, M_HEAVYMETAL, 1);  // fenders
    // turret
    for (int y = 9; y < 14; y++)
        for (int z = 12; z < 28; z++)
            for (int x = 5; x < W - 5; x++) {
                if ((x == 5 || x == W - 6) && (z == 12 || z == 27)) continue;
                bool edge = x == 5 || x == W - 6 || z == 12 || z == 27 || y == 9 || y == 13;
                if (edge) T.put(x, y, z, M_HEAVYMETAL, y == 13 ? 1 : 0);
            }
    T.box(W / 2 - 2, 14, 15, W / 2 + 2, 15, 19, M_HEAVYMETAL, 1);  // hatch
    // barrel
    T.box(W / 2 - 1, 10, 28, W / 2 + 1, 12, 50, M_METAL, 1);
    T.box(W / 2 - 2, 9, 48, W / 2 + 2, 13, 51, M_METAL, 1);  // muzzle brake
    B.box(6, 9, 14, W - 6, 10, 26, M_HEAVYMETAL, 1);  // turret ring on the hull
    B.box(1, 5, L - 1, 3, 6, L, M_LAMP);
    B.box(W - 3, 5, L - 1, W - 1, 6, L, M_LAMP);
}

void buildHeli(Builder& B, int& W, int& L) {
    W = 11; L = 44;
    int p = 1;
    // cabin with a glass bubble nose
    for (int z = 18; z < 40; z++)
        for (int y = 3; y < 14; y++)
            for (int x = 0; x < W; x++) {
                int round = (z > 34 ? z - 34 : 0) + (y > 11 ? y - 11 : 0) + (y < 4 ? 1 : 0);
                int inset = round / 2;
                if (x < inset || x >= W - inset) continue;
                bool edge = x == inset || x == W - inset - 1 || y == 3 || y == 13 || z == 18 || z == 39 - (y > 11 ? 1 : 0);
                if (!edge) continue;
                bool glass = z > 30 && y > 5;
                B.put(x, y, z, glass ? M_GLASS : M_PAINT, p);
            }
    for (int x = 1; x < W - 1; x++) B.put(x, 6, 26, M_PAINT, 0);  // stripe
    // tail boom and fins
    B.box(W / 2 - 1, 8, 0, W / 2 + 2, 11, 18, M_PAINT, p);
    B.box(W / 2, 11, 0, W / 2 + 1, 18, 4, M_PAINT, 0);
    B.box(W / 2 - 4, 9, 3, W / 2 + 5, 10, 6, M_PAINT, 0);
    B.box(W / 2 + 1, 12, 1, W / 2 + 2, 15, 3, M_METAL, 1);  // tail rotor hub
    // engine housing and mast
    B.box(2, 14, 20, W - 2, 16, 30, M_METAL, 1);
    B.box(W / 2, 16, 24, W / 2 + 1, 18, 25, M_METAL, 0);
    // skids
    for (int x : {-1, W}) {
        B.box(x, 0, 16, x + 1, 1, 38, M_METAL, 0);
        B.put(x, 1, 37, M_METAL, 0);
        B.box(x, 1, 21, x + 1, 3, 22, M_METAL, 0);
        B.box(x, 1, 33, x + 1, 3, 34, M_METAL, 0);
    }
    // seats
    B.box(2, 4, 28, 5, 7, 30, M_FABRIC, 1);
    B.box(W - 5, 4, 28, W - 2, 7, 30, M_FABRIC, 1);
    B.put(W / 2, 3, 39, M_LAMP);
}

void buildBoat(Builder& B, int& W, int& L) {
    W = 15; L = 38;
    // V-shaped wooden hull with a pointed bow
    for (int z = 0; z < L; z++)
        for (int y = 0; y < 7; y++) {
            int half = 1 + y * 7 / 6;
            if (z > L - 12) half = std::max(0, half - (z - (L - 12)) * half / 12);
            int x0 = W / 2 - half, x1 = W / 2 + half;
            for (int x = x0; x <= x1; x++) {
                bool edge = x == x0 || x == x1 || y == 0 || z == 0 || z == L - 1;
                if (edge || y == 1) B.put(x, y, z, M_WOOD, (y == 6) ? 2 : 0);
            }
            if (y == 5 || y == 6) { B.put(x0, y, z, M_PAINT, 2); B.put(x1, y, z, M_PAINT, 2); }  // white trim
        }
    B.box(2, 5, 6, W - 2, 6, L - 14, M_PLASTIC, 0);  // deck
    // windscreen and console
    B.box(3, 6, L - 16, W - 3, 9, L - 15, M_GLASS);
    B.box(5, 6, L - 19, W - 5, 8, L - 17, M_PLASTIC, 2);
    B.box(4, 6, 8, W - 4, 8, 11, M_FABRIC, 1);  // bench
    // outboard motor
    B.box(W / 2 - 2, 4, -4, W / 2 + 2, 10, 0, M_PAINT, 3);
    B.box(W / 2 - 1, 0, -3, W / 2 + 1, 4, -1, M_METAL, 1);
    B.put(W / 2, 6, L - 1, M_LAMP);
}
}  // namespace

// Local frame: x = right, y = up, z = forward.
namespace {
// builds the voxels of a vehicle type (shared by spawning and the editor preview)
void buildShape(int type, int paint, Builder& B, int& W, int& L, Vehicle& veh, std::vector<float>& wheelZ, float& mountY, float& wheelX) {
    switch (type) {
        case VT_PLANE: buildPlane(B, W, L); break;
        case VT_TANK: {
            Builder T;
            buildTank(B, W, L, T);
            // turret voxels relative to the ring centre (x = W/2, y = 9, z = 20 in builder coords)
            veh.turret.clear();
            for (auto& r : T.done()) {
                VoxRec q = r;
                q.x = r.x - W / 2; q.y = r.y - 9; q.z = r.z - 20;
                veh.turret.push_back(q);
            }
            wheelZ = {7.f, (float)L - 7};
            wheelX = 2.f;
            veh.hideWheels = true;
            veh.topSpeed = 110.f; veh.power = 1.6f; veh.grip = 1.5f;
            veh.gunLocal = V3(W * 0.5f, 11.f, 52.f);
            veh.turretPivot = V3(W / 2 + 0.f, 9.f, 20.f);
            break;
        }
        case VT_HELI:
            buildHeli(B, W, L);
            wheelZ = {19.f, 36.f};
            mountY = 1.5f;
            wheelX = -0.5f;
            veh.hideWheels = true;
            veh.wheelR = 0.6f;
            veh.restLen = 1.2f;
            veh.propLocal = V3(W * 0.5f, 18.5f, 24.5f);
            break;
        case VT_BOAT:
            buildBoat(B, W, L);
            veh.hideWheels = true;
            veh.nWheels = 0;
            veh.propLocal = V3(W * 0.5f, 1.f, -3.f);
            break;
        default: {
            CarSpec s{13, 26, 2, 6, 10, 7, 4, 7, 18, paint, false, false};
            if (type == VT_VAN) s = CarSpec{13, 28, 2, 6, 14, 6, 2, 2, 22, paint, true, false};
            if (type == VT_PICKUP) s = CarSpec{13, 30, 2, 6, 10, 7, 2, 12, 22, paint, false, true};
            if (type == VT_SPORTS) s = CarSpec{14, 26, 1, 5, 8, 8, 3, 7, 17, 0, false, false};
            if (type == VT_TRUCK) s = CarSpec{15, 46, 4, 9, 19, 9, 1, 34, 44, paint == 3 ? 1 : paint, false, false};
            if (type == VT_BUS) s = CarSpec{15, 58, 3, 6, 18, 3, 1, 3, 55, 3, true, false};
            W = s.W; L = s.L;
            buildRoadBody(B, s);
            if (type == VT_TRUCK) {  // cab over engine + cargo box
                for (int z = 1; z < 33; z++)
                    for (int y = s.floorY + 1; y < 22; y++)
                        for (int x = 0; x < W; x++)
                            if (x == 0 || x == W - 1 || y == 21 || z == 1 || z == 32 || y == s.floorY + 1)
                                B.put(x, y, z, M_METAL, (z % 4 == 0) ? 1 : 0, 34 + (int)(hash3(x, y, z) % 4));
                for (int x = 1; x < W - 1; x++) B.box(x, s.roofY + 1, 34, x + 1, s.roofY + 2, 44, M_PAINT, s.paint);
            }
            if (type == VT_SPORTS) {  // rear wing and side skirts
                B.box(0, s.beltY + 2, 0, W, s.beltY + 3, 3, M_PAINT, 0);
                B.box(2, s.beltY + 1, 1, 3, s.beltY + 2, 2, M_METAL, 1);
                B.box(W - 3, s.beltY + 1, 1, W - 2, s.beltY + 2, 2, M_METAL, 1);
                for (int z = 6; z < L - 6; z++) { B.put(-1, 2, z, M_RUBBER); B.put(W, 2, z, M_RUBBER); }
            }
            if (type == VT_TRUCK || type == VT_BUS) {
                wheelZ = {7.f, 15.f, (float)L - 8};
                veh.wheelR = 2.9f;
                veh.restLen = 3.4f;
                mountY = (float)s.floorY + 1.f;
                veh.topSpeed = type == VT_BUS ? 170.f : 180.f;
                veh.power = 1.1f;
            } else {
                wheelZ = {5.f, (float)L - 5};
                if (type == VT_SPORTS) { veh.topSpeed = 340.f; veh.power = 1.7f; veh.grip = 1.25f; mountY = 2.f; veh.restLen = 2.6f; }
            }
            int r = (int)std::ceil(veh.wheelR * 0.75f) + 1;
            for (float wz : wheelZ) B.arch(W, (int)wz, (int)mountY - 1, r);
            break;
        }
    }

}
}  // namespace

int spawnVehicle(V3 pos, float yaw, int type) {
    Builder B;
    int W = 13, L = 26;
    int paint = (int)(hash3((int)pos.x, (int)pos.z, type) % 4);
    std::vector<float> wheelZ;
    float mountY = 2.5f, wheelX = 0.f;
    Vehicle veh;
    veh.type = type;
    buildShape(type, paint, B, W, L, veh, wheelZ, mountY, wheelX);

    Quat q{std::cos(yaw * 0.5f), 0, std::sin(yaw * 0.5f), 0};
    M3 R = qToM3(q);
    V3 origin = pos - R * V3(W * 0.5f, 0.f, L * 0.5f);
    Body* b = spawnBody(B.done(), origin, q);
    if (!b) return -1;
    b->noFracture = true;
    if (type == VT_BOAT) b->buoyancy = 2.6f * b->mass / std::max(1, b->count);  // hollow hull: floats ~40% deep
    veh.bodyId = b->id;
    veh.spawnOrigin = b->gridOrigin;
    V3 shift = b->toGrid(origin);  // where the builder's (0,0,0) ended up
    veh.propLocal = shift + veh.propLocal;
    veh.gunLocal = shift + veh.gunLocal;
    veh.turretPivot = shift + veh.turretPivot;
    if (type == VT_PLANE) {
        veh.nWheels = 3;
        veh.steerMask = 1;  // nose wheel
        veh.wheelR = 1.8f;
        veh.restLen = 2.5f;
        veh.wheelLocal[0] = shift + V3(3.5f, 1.5f, 50.5f);
        veh.wheelLocal[1] = shift + V3(-4.5f, 2.f, 24.5f);
        veh.wheelLocal[2] = shift + V3(W + 4.5f, 2.f, 24.5f);
        veh.propLocal = shift + V3(3.5f, 7.f, L + 8.5f);
        veh.k = b->mass * GRAVV / (3.f * 1.0f);
        veh.c = 2.f * std::sqrt(veh.k * b->mass / 3.f) * 0.7f;
    } else if (type != VT_BOAT) {
        int n = 0;
        for (size_t i = 0; i < wheelZ.size(); i++) {
            float wz = wheelZ[wheelZ.size() - 1 - i];  // front axle first (steering wheels 0 and 1)
            veh.wheelLocal[n++] = shift + V3(wheelX, mountY, wz);
            veh.wheelLocal[n++] = shift + V3((float)W - wheelX, mountY, wz);
        }
        veh.nWheels = n;
        veh.steerMask = 3;
        // springs: ~1.2 voxels of static compression
        veh.k = b->mass * GRAVV / (n * 1.2f);
        veh.c = 2.f * std::sqrt(veh.k * b->mass / n) * 0.55f;
    }
    for (int i = 0; i < veh.nWheels; i++) veh.wheelPos[i] = b->toWorld(veh.wheelLocal[i]) - V3(0, veh.restLen, 0);
    g_vehicles.push_back(veh);
    return (int)g_vehicles.size() - 1;
}

void vehiclePreviewVoxels(int type, std::vector<VoxRec>& out, int& W, int& L) {
    Builder B;
    W = 13; L = 26;
    std::vector<float> wheelZ;
    float mountY = 2.5f, wheelX = 0.f;
    Vehicle veh;
    buildShape(type, 0, B, W, L, veh, wheelZ, mountY, wheelX);
    out = B.done();
    for (auto r : veh.turret) {  // the preview shows the turret in place
        r.x += W / 2; r.y += 9; r.z += 20;
        out.push_back(r);
    }
    // wheels as dark blocks so the preview reads as a vehicle
    if (type != VT_BOAT && type != VT_HELI && type != VT_TANK && type != VT_PLANE)
        for (float wz : wheelZ)
            for (int side = 0; side < 2; side++)
                for (int dy = -2; dy <= 1; dy++)
                    for (int dz = -2; dz <= 2; dz++) out.push_back(VoxRec{side ? W - 1 : 0, (int)mountY - 2 + dy, (int)wz + dz, M_RUBBER, SHADE_DEF});
}

V3 turretWorld(const Vehicle& v, const Body& b, V3 rel, bool barrel) {
    if (barrel) {  // raise the gun around its trunnion (+x rotation = nose down)
        V3 d = rel - V3(0, GUN_TRUNNION_Y, GUN_TRUNNION_Z);
        float c = std::cos(-v.gunPitch), s = std::sin(-v.gunPitch);
        rel = V3(0, GUN_TRUNNION_Y, GUN_TRUNNION_Z) + V3(d.x, d.y * c - d.z * s, d.y * s + d.z * c);
    }
    float c = std::cos(v.turretYaw), s = std::sin(v.turretYaw);
    V3 r(rel.x * c + rel.z * s, rel.y, -rel.x * s + rel.z * c);
    return b.toWorld(vehLocal(v, b, v.turretPivot + r));
}

Quat vehicleWheelQuat(const Vehicle& v, int i) {
    Body* b = findBody(v.bodyId);
    Quat base = b ? b->q : Quat();
    float st = ((v.steerMask >> i) & 1) ? v.steer : 0.f;
    Quat qs{std::cos(st * 0.5f), 0, std::sin(st * 0.5f), 0};
    Quat qr{std::cos(v.spin[i] * 0.5f), std::sin(v.spin[i] * 0.5f), 0, 0};
    return qMul(base, qMul(qs, qr));
}

static float effMass(Body& b, V3 r, V3 n) {
    V3 rn = cross(r, n);
    float k = b.invMass + dot(rn, b.invIw * rn);
    return k > 0 ? 1.f / k : 0.f;
}

// Arcade-but-physical flight model: lift ~ V^2 * CL(alpha) with stall, induced + parasitic
// drag, propeller thrust, weathervane stability and control surfaces whose authority
// grows with airspeed. Forces are scaled by mass so any voxel plane flies the same way.
static void planeAero(Vehicle& veh, Body& b, float h, bool onGround) {
    V3 right = b.R * V3(1, 0, 0), up = b.R * V3(0, 1, 0), fwd = b.R * V3(0, 0, 1);
    V3 vl = mulT(b.R, b.v);
    float V = length(b.v);
    const float K = b.mass * 0.0200f;  // 0.5 * rho * S, tuned: short take-off, lifts off at ~80-100 voxels/s
    // propeller thrust (falls off with speed)
    float thrust = b.mass * 100.f * veh.engine * std::max(0.1f, 1.f - V / 320.f);
    b.v += fwd * (thrust * b.invMass * h);
    veh.propSpin += (6.f + 60.f * veh.engine) * h;
    float alpha = 0, beta = 0;
    if (V > 15.f && vl.z > 1.f) {
        alpha = std::atan2(-vl.y, vl.z);
        beta = std::atan2(vl.x, vl.z);
        float CL = 0.45f + 4.6f * alpha;
        float aa = std::fabs(alpha);
        veh.stalled = aa > 0.3f;
        if (veh.stalled) CL *= std::max(0.15f, 1.f - (aa - 0.3f) * 3.5f);
        V3 vdir = b.v / V;
        V3 liftDir = normalize(cross(vdir, right));
        float L = std::min(K * V * V * CL, b.mass * GRAVV * 4.f);
        L = std::max(L, -b.mass * GRAVV * 2.f);
        float D = K * V * V * (0.09f + 0.06f * CL * CL + (veh.stalled ? 0.25f : 0.f));
        V3 F = liftDir * L - vdir * D;
        // side slip: the fuselage acts like a keel
        F -= right * (K * V * vl.x * 1.2f);
        V3 dv = F * (b.invMass * h);
        float l = length(dv);
        if (l > 40.f * h * 10.f) dv *= (40.f * h * 10.f) / l;  // no explosive forces at insane speeds
        b.v += dv;
    } else {
        veh.stalled = false;
    }
    // rotation: blend body rates towards the commanded + stability rates
    float eff = std::min(1.f, V / 150.f);
    V3 wl = mulT(b.R, b.w);
    // auto-trim: the stability term aims for the angle of attack whose lift carries the weight,
    // so hands-off the plane flies straight instead of looping
    float alphaTrim = 0;
    if (V > 30.f) alphaTrim = std::max(-0.15f, std::min(0.25f, (GRAVV / (0.0200f * V * V) - 0.45f) / 4.6f));
    float tx = -veh.pitchIn * 0.85f * eff + (alpha - alphaTrim) * 2.8f * eff;  // +x rotation = nose down
    float ty = veh.yawIn * 0.6f * eff + beta * 2.5f * eff;
    float tz = -veh.rollIn * 1.4f * eff;  // ~80 deg/s roll at speed
    bool stick = std::fabs(veh.pitchIn) > 0.1f || std::fabs(veh.rollIn) > 0.1f || std::fabs(veh.yawIn) > 0.1f;
    // the invisible world walls: within about two turning radii the plane turns back to the centre by itself
    const float M = std::max(110.f, V * 2.4f);
    V3 toC = V3(WX * 0.5f, 0, WZ * 0.5f) - V3(b.pos.x, 0, b.pos.z);
    float edgeOut = onGround ? 0.f : std::max(std::max(M - b.pos.x, b.pos.x - (WX - M)), std::max(M - b.pos.z, b.pos.z - (WZ - M)));
    V3 aim = veh.aimDir;
    if (edgeOut > 0 && dot(V3(fwd.x, 0, fwd.z), toC) < length(toC) * 0.7f) aim = normalize(normalize(toC) + V3(0, 0.2f, 0));
    if (veh.aimOn && !stick && (!onGround || V > 70.f)) {
        // mouse aim: bank towards where the camera looks and pull the nose onto it (in the plane's own frame)
        V3 lt = mulT(b.R, aim);
        float pitchErr = std::atan2(lt.y, std::max(0.05f, lt.z));
        float yawErr = std::atan2(lt.x, lt.z);                          // > 0: target to the left (+x)
        float roll = std::asin(std::max(-1.f, std::min(1.f, right.y)));  // > 0: banked right
        float wantRoll = onGround ? 0.f : -std::max(-1.1f, std::min(1.1f, yawErr * 2.2f));
        if (std::fabs(yawErr) < 0.05f) wantRoll *= std::fabs(yawErr) / 0.05f;
        tz = (wantRoll - roll) * 2.5f * eff;
        tx = -std::max(-0.9f, std::min(0.9f, pitchErr * 2.5f)) * eff + (alpha - alphaTrim) * 1.2f * eff;
        if (onGround) tx = std::min(tx, 0.f);                            // on the runway only lift the nose
        ty = std::max(-0.5f, std::min(0.5f, yawErr * 1.2f)) * eff + beta * 2.5f * eff;
    } else {
        if (!onGround && std::fabs(veh.pitchIn) < 0.1f) tx += fwd.y * 1.1f * eff;   // back to the horizon
        if (!onGround && std::fabs(veh.rollIn) < 0.1f) tz -= right.y * 1.6f * eff;  // and wings level (+tz raises the +x = left wing)
    }
    // keep the aircraft over the map: soft ceiling and an automatic turn back at the edges
    if (!onGround) {
        const float CEIL = WY + 140.f;
        if (b.pos.y > CEIL && fwd.y > -0.2f) tx += std::min(1.f, (b.pos.y - CEIL) * 0.02f) * 0.6f;
        if (edgeOut > 0 && (stick || !veh.aimOn)) {  // keyboard flying: bank back towards the centre
            float side = cross(fwd, normalize(toC)).y;  // > 0: centre is to the left (+x is left in this frame)
            float k = std::min(1.f, edgeOut * 0.03f) * std::max(0.f, std::min(1.f, 0.15f - dot(fwd, normalize(toC))));  // only while heading outwards
            float sg = side > 0 ? 1.f : -1.f;
            if (std::fabs(side) < 0.05f && dot(fwd, toC) < 0) sg = 1.f;  // flying straight out: pick a side
            tz -= sg * 1.6f * k;  // bank towards the centre
            ty += sg * 1.6f * k;
        }
    }
    float rate = std::min(1.f, h * 5.f * std::max(eff, 0.05f));
    if (!onGround || eff > 0.6f) {
        wl.x += (tx - wl.x) * rate;
        wl.z += (tz - wl.z) * rate;
        wl.y += (ty - wl.y) * rate;
    } else if (veh.pitchIn > 0 && eff > 0.25f) {
        wl.x += (tx - wl.x) * std::min(1.f, h * 10.f);  // rotate for take-off
    }
    // banking turns the nose (coordinated turn)
    if (!onGround) wl.y -= right.y * 0.9f * eff * rate;
    b.w = b.R * wl;
    (void)up;
}

// Helicopter: rotor lift along the body's up axis. Arcade-friendly: the collective sets a climb rate
// (released = hold the altitude), W/S/A/D tilt the rotor disc to a target angle (released = level),
// the nose follows the camera (or the arrow keys).
static void heliPhysics(Vehicle& veh, Body& b, float h, bool onGround) {
    float target = (veh.driven && veh.fuel > 0 && veh.health > 0) ? 1.f : 0.f;
    veh.engine += (target - veh.engine) * std::min(1.f, h * 1.4f);  // rotor spin-up (~2 s)
    veh.propSpin += veh.engine * 45.f * h;
    V3 up = b.R * V3(0, 1, 0), fwd = b.R * V3(0, 0, 1), left = b.R * V3(1, 0, 0);
    float e2 = veh.engine * veh.engine;
    // vertical: aim for a climb rate, the rotor delivers up to 2.2 g
    float wantVy = veh.collective * 70.f;
    if (onGround && veh.collective <= 0) wantVy = -10.f;  // stay on the ground
    float need = GRAVV + (wantVy - b.v.y) * 2.5f;
    float lift = b.mass * std::max(0.f, std::min(GRAVV * 2.2f, need / std::max(0.5f, up.y))) * e2;
    if (b.pos.y > WY + 120.f) lift *= std::max(0.f, 1.f - (b.pos.y - WY - 120.f) * 0.05f);  // ceiling
    b.v += up * (lift * b.invMass * h);
    // air drag
    b.v.x *= 1.f / (1.f + 0.18f * h);
    b.v.z *= 1.f / (1.f + 0.18f * h);
    b.v.y *= 1.f / (1.f + 0.4f * h * veh.engine);
    if (veh.engine < 0.3f || (onGround && veh.collective <= 0 && std::fabs(veh.pitchIn) < 0.1f)) return;
    V3 wl = mulT(b.R, b.w);
    float pitch = std::asin(std::max(-1.f, std::min(1.f, fwd.y)));  // > 0: nose up
    float roll = std::asin(std::max(-1.f, std::min(1.f, left.y)));  // > 0: banked right (+tz raises the +x = left side)
    const float TILT = 0.38f;                                         // ~22 degrees: full stick
    float tx = (pitch - veh.pitchIn * TILT) * 3.f;                     // +x rotation = nose down; pitchIn = S - W
    float tz = (-veh.rollIn * TILT - roll) * 3.f;                      // rollIn = A - D
    float ty = veh.yawIn * 1.3f;
    if (veh.aimOn && std::fabs(veh.yawIn) < 0.1f) {  // mouse aim: the nose turns to where the camera looks (horizontal angle)
        float hf = std::atan2(fwd.x, fwd.z), ha = std::atan2(veh.aimDir.x, veh.aimDir.z);
        float yawErr = std::remainder(ha - hf, 6.2831853f);  // > 0: turn towards +x (left)
        ty = std::fabs(yawErr) > 0.02f ? std::max(-1.3f, std::min(1.3f, yawErr * 2.5f)) : 0.f;
    }
    tx = std::max(-1.5f, std::min(1.5f, tx));
    tz = std::max(-1.5f, std::min(1.5f, tz));
    // the rates are set directly: blending them let the body's own (gyroscopic) motion take over and flip it
    wl.x = tx;
    wl.z = tz;
    wl.y += (ty - wl.y) * std::min(1.f, h * 8.f);
    b.w = b.R * wl;
}

// Boat: propeller thrust and rudder only work while the stern is in the water.
static void boatPhysics(Vehicle& veh, Body& b, float h) {
    veh.propSpin += std::fabs(veh.throttle) * 40.f * h;
    if (b.submerged < 0.02f) return;
    V3 fwd = b.R * V3(0, 0, 1);
    V3 fl = normalize(V3(fwd.x, 0, fwd.z));
    V3 side(fl.z, 0, -fl.x);
    float vf = dot(b.v, fl);
    float lim = std::max(0.f, 1.f - std::fabs(vf) / 190.f);
    b.v += fl * (veh.throttle * 70.f * lim * h);
    b.v -= side * (dot(b.v, side) * std::min(1.f, 2.5f * h));  // keel: little side slip
    V3 wl = mulT(b.R, b.w);
    float ty = veh.steer * 1.6f * std::min(1.f, std::fabs(vf) / 40.f + 0.25f) * (vf < -2.f ? -1.f : 1.f);
    wl.y += (ty - wl.y) * std::min(1.f, h * 4.f);
    // hull stability: the wide flat hull keeps it level (a light lean into turns, bow a bit up at speed);
    // without this it heeled 10-25 degrees and drove visibly skewed
    V3 r = b.R * V3(1, 0, 0);
    float roll = std::asin(std::max(-1.f, std::min(1.f, r.y)));
    float pitch = std::asin(std::max(-1.f, std::min(1.f, fwd.y)));
    float sp = std::min(1.f, std::fabs(vf) / 80.f);
    float targetRoll = -veh.steer * 0.1f * sp, targetPitch = 0.05f * sp;
    float k = std::min(1.f, h * 8.f) * std::min(1.f, b.submerged * 4.f);
    wl.z += (-(roll - targetRoll) * 5.f - wl.z) * k;
    wl.x += ((pitch - targetPitch) * 5.f - wl.x) * k;
    b.w = b.R * wl;
    b.v.y *= 1.f / (1.f + 2.5f * h * std::min(1.f, b.submerged * 3.f));  // heave damping: no bouncing on the water
    if (std::fabs(veh.throttle) > 0.1f && frnd() < 0.3f) {
        V3 stern = b.toWorld(vehLocal(veh, b, veh.propLocal));
        spawnEffect(V3(stern.x, (float)WATER_Y, stern.z), V3(frnd2() * 6, 6 + frnd() * 6, frnd2() * 6) - fl * 10.f, 0.6f, 0.35f, 220, 235, 245, 4);
    }
}

void vehicleSubstep(float h) {
    for (auto& veh : g_vehicles) {
        if (veh.dead) continue;
        Body* b = findBody(veh.bodyId);
        if (!b) {
            veh.dead = true;
            continue;
        }
        bool plane = veh.type == VT_PLANE;
        bool flying = plane || veh.type == VT_HELI;
        if (b->asleep) {
            if ((flying && veh.engine > 0.01f) || (veh.driven && (veh.type == VT_HELI || veh.type == VT_BOAT))) wakeBody(*b);
            else continue;
        }
        V3 up = b->R * V3(0, 1, 0);
        V3 fwdB = b->R * V3(0, 0, 1);
        V3 down = up * -1.f;
        veh.speed = dot(b->v, fwdB);
        int nGround = 0;
        float maxLen = veh.restLen + veh.wheelR;
        for (int i = 0; i < veh.nWheels; i++) {
            V3 A = b->toWorld(vehLocal(veh, *b, veh.wheelLocal[i]));
            RayHit hit;
            veh.grounded[i] = false;
            float t = maxLen;
            if (up.y > 0.3f && raycastAll(A, down, maxLen, hit, b->id)) {
                t = hit.t;
                veh.grounded[i] = true;
                nGround++;
                float comp = maxLen - t;
                V3 P = A + down * t;
                V3 vA = b->velAt(A);
                float fs = std::max(0.f, veh.k * comp - veh.c * dot(vA, up));
                fs = std::min(fs, b->mass * GRAVV * 3.f);
                applyImpulseAt(*b, up * (fs * h), A);
                // tyre frame
                float st = ((veh.steerMask >> i) & 1) ? veh.steer : 0.f;
                V3 fwd = fwdB * std::cos(st) + cross(up, fwdB) * std::sin(st);
                V3 side = normalize(cross(up, fwd));
                V3 vP = b->velAt(P);
                Body* other = hit.bodyId ? findBody(hit.bodyId) : nullptr;
                if (other) vP = vP - other->velAt(P);
                float maxF = 1.15f * veh.grip * fs * h;  // rubber on asphalt
                bool rear = !plane && i >= 2 && veh.type != VT_HELI;
                // lateral grip
                float grip = (rear && veh.handbrake) ? 0.35f : 1.f;
                float vl = dot(vP, side);
                float jl = -vl * effMass(*b, P - b->pos, side) * 0.5f;
                jl = std::max(-maxF * grip, std::min(maxF * grip, jl));
                // longitudinal: engine (all-wheel drive), brakes, rolling resistance
                float vf = dot(vP, fwd);
                float jf = 0;
                if (plane) {
                    float br = veh.handbrake ? 0.25f : 0.0003f;  // free-rolling wheels, Space = brakes
                    jf = -vf * effMass(*b, P - b->pos, fwd) * br;
                } else if (veh.type == VT_HELI) {
                    jf = -vf * effMass(*b, P - b->pos, fwd) * 0.5f;  // skids
                } else if (std::fabs(veh.throttle) > 0.01f) {
                    float topSpeed = veh.topSpeed;
                    float sameDir = veh.throttle * vf;
                    if (sameDir < 0 && std::fabs(vf) > 4.f) {
                        jf = -vf * effMass(*b, P - b->pos, fwd) * 0.25f;  // pressing the other way brakes first
                    } else {
                        float lim = std::max(0.f, 1.f - std::fabs(vf) / topSpeed);
                        jf = veh.throttle * b->mass * 75.f * veh.power / veh.nWheels * lim * h;
                    }
                } else {
                    float br = veh.brake > 0 ? 1.f : 0.03f;
                    jf = -vf * effMass(*b, P - b->pos, fwd) * 0.25f * br;
                }
                if (veh.handbrake && rear) jf = -vf * effMass(*b, P - b->pos, fwd) * 0.3f;
                jf = std::max(-maxF, std::min(maxF, jf));
                V3 J = side * jl + fwd * jf;
                applyImpulseAt(*b, J, P);
                if (other && !other->asleep) applyImpulseAt(*other, (J + up * (fs * h)) * -1.f, P);
                else if (other && fs * h * other->invMass > 0.5f) wakeBody(*other);
                veh.spin[i] += vf / veh.wheelR * h;
            } else {
                veh.spin[i] += (plane ? 0.f : veh.throttle * 12.f) * h;
            }
            veh.wheelPos[i] = A + down * (t - veh.wheelR);
        }
        if (nGround) b->touching = true;
        // keep the driven vehicle awake; parked ones brake and may sleep
        if (veh.driven || (flying && veh.engine > 0.01f)) b->sleepTimer = 0;
        if (veh.type == VT_HELI) {
            heliPhysics(veh, *b, h, nGround > 0);
        } else if (veh.type == VT_BOAT) {
            boatPhysics(veh, *b, h);
        } else if (plane) {
            planeAero(veh, *b, h, nGround > 0);
        } else if (nGround >= 2) {
            // a little anti-roll so it does not tip over in every corner
            V3 roll = cross(up, V3(0, 1, 0));
            b->w += roll * (3.5f * h);
        }
    }
}

void vehiclesReset() { g_vehicles.clear(); }
