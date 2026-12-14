// Drivable voxel vehicles: a rigid body with raycast suspension and tyre friction.
// Cars / trucks / tank use wheels; the plane adds aerodynamics, the helicopter rotor lift,
// the boat thrust in water.
#pragma once
#include "physics.h"

enum {
    VT_CAR = 0, VT_VAN = 1, VT_PICKUP = 2, VT_PLANE = 3, VT_SPORTS = 4, VT_TRUCK = 5, VT_BUS = 6,
    VT_TANK = 7, VT_HELI = 8, VT_BOAT = 9, VT_COUNT
};
extern const char* VEHICLE_NAMES[VT_COUNT];
// fuel tank size in litres (Vehicle::fuel is the fill level 0..1)
inline float tankLiters(int type) {
    static const float L[VT_COUNT] = {50, 70, 80, 180, 60, 300, 250, 600, 200, 90};
    return type >= 0 && type < VT_COUNT ? L[type] : 50.f;
}

const int MAX_WHEELS = 6;
struct Vehicle {
    int bodyId = 0;
    int type = 0;
    int nWheels = 4;
    int steerMask = 3;            // bit i set: wheel i steers
    V3 wheelLocal[MAX_WHEELS];    // suspension mount points (grid coords)
    V3 wheelPos[MAX_WHEELS];      // wheel centres (world), for rendering
    float wheelR = 2.2f, restLen = 3.0f;
    float k = 0, c = 0;  // spring / damper per wheel
    float steer = 0, throttle = 0, brake = 1;
    bool handbrake = false, driven = false;
    float spin[MAX_WHEELS] = {0, 0, 0, 0, 0, 0};
    bool grounded[MAX_WHEELS] = {false, false, false, false, false, false};
    float speed = 0;  // forward speed, voxels/s
    bool dead = false;
    float topSpeed = 230.f, power = 1.f, grip = 1.f;
    bool hideWheels = false;
    // plane / helicopter
    float engine = 0;                          // throttle lever 0..1 (heli: rotor spin-up)
    float pitchIn = 0, rollIn = 0, yawIn = 0;  // stick / rudder -1..1
    float collective = 0;                      // heli: -1 descend .. 1 climb
    float propSpin = 0;
    V3 propLocal;  // propeller / rotor hub (grid coords)
    bool stalled = false;
    V3 aimDir;           // plane / heli: where the camera looks (mouse aim when no stick keys are held)
    bool aimOn = false;
    // tank
    V3 gunLocal;   // muzzle (grid coords)
    float gunCooldown = 0;
    std::vector<VoxRec> turret;  // turret + gun voxels (relative to the pivot), drawn apart: they turn to where the driver looks
    V3 turretPivot;              // grid coords of the turret ring centre
    float turretYaw = 0, gunPitch = 0;
    // damage / fuel
    float health = 100.f, fuel = 1.f;
    float leakAcc = 0.f;  // leaked fuel not yet placed as liquid (parts)
    float burnT = 0;     // >0: burning, explodes when it reaches 0
    V3 spawnOrigin;      // body gridOrigin when the local points above were measured
};
// the local points stay valid after the body loses voxels (its grid may have been re-cut)
inline V3 vehLocal(const Vehicle& v, const Body& b, V3 p) { return p - (b.gridOrigin - v.spawnOrigin); }
extern std::vector<Vehicle> g_vehicles;

int spawnVehicle(V3 pos, float yaw, int type);
void vehicleSubstep(float h);  // installed as the physics substep hook
Quat vehicleWheelQuat(const Vehicle& v, int i);
// tank turret: a point given relative to the turret pivot (barrel points are also raised by the gun) -> world
V3 turretWorld(const Vehicle& v, const Body& b, V3 rel, bool barrel);
const float GUN_TRUNNION_Y = 2.f, GUN_TRUNNION_Z = 7.f;  // gun pivot relative to the turret pivot
// voxels of a vehicle type in its local frame (x right, y up, z forward), for the editor
void vehiclePreviewVoxels(int type, std::vector<VoxRec>& out, int& W, int& L);
void vehiclesReset();
