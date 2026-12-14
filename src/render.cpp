// Renderer.
// Frame: sun/moon shadow map (static world cached, dynamic objects on top)
//   -> bounce-light volume update (voxel cone traced GI)
//   -> G-buffer pass (HDR colour + normal/reflectivity + depth): sky, voxels, bodies, water
//   -> SSAO -> composite with screen-space reflections
//   -> soft particles (smoke / fire), rain, lines
//   -> volumetric fog with sun shafts and lamp halos
//   -> view model -> bloom -> tone mapping + colour grading -> FXAA -> UI
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include "game.h"
#include "enemy.h"

GLuint g_fontBase = 0, g_fontBig = 0;
float g_fontW = 11.f, g_bigW = 28.f;  // pixel font advance (5x7 glyphs at 2x / 5x)
Camera g_cam;
extern int g_levelGen;

// ---------------------------------------------------------------- GPU meshes
struct Mesh {
    GLuint vao = 0, vbo = 0;
    int n = 0;
    int faceFirst[6] = {0}, faceCount[6] = {0};  // chunk meshes: vertices grouped by face direction
    bool grouped = false;
    // chunk meshes live in the shared arena (see below): page, byte offset, size, first vertex
    int page = -1;
    uint32_t aOff = 0, aSize = 0;
    int baseV = 0;
};
static void setupVtxAttribs() {
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vtx), (void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_BYTE, GL_TRUE, sizeof(Vtx), (void*)16);
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 1, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(Vtx), (void*)19);  // material id
}
long long g_vboBytes = 0;
// Compact GPU vertex of the voxel meshes: 12 bytes instead of 20, and each face is 4 vertices +
// 6 indices instead of 6 vertices (the meshers still emit triangle lists; they are folded here).
// One buffer holds the indices first, then the vertices.
#pragma pack(push, 1)
struct CVtx {
    int16_t x, y, z;
    uint8_t r, g, b, a;
    uint8_t face, mat;
};
#pragma pack(pop)
static_assert(sizeof(CVtx) == 12, "CVtx must be 12 bytes");
static uint8_t faceOf(const Vtx& v) {
    if (v.nx > 64) return 0;
    if (v.nx < -64) return 1;
    if (v.ny > 64) return 2;
    if (v.ny < -64) return 3;
    return v.nz > 0 ? 4 : 5;
}
static void setupCompactAttribs(size_t base) {
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_SHORT, GL_FALSE, sizeof(CVtx), (void*)base);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(CVtx), (void*)(base + 6));
    glDisableVertexAttribArray(2);
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 1, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(CVtx), (void*)(base + 10));  // face 0..5
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 1, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(CVtx), (void*)(base + 11));  // material id
}
static std::unordered_map<GLuint, size_t> g_vboSizes;
static void meshForget(GLuint vbo) {
    auto it = g_vboSizes.find(vbo);
    if (it == g_vboSizes.end()) return;
    g_vboBytes -= (long long)it->second;
    g_vboSizes.erase(it);
}
static void meshUpload(GLuint& vao, GLuint& vbo, int& n, const std::vector<Vtx>& v, GLenum usage) {
    static std::vector<CVtx> cv;
    static std::vector<uint32_t> ix;
    static std::vector<uint8_t> blob;
    auto& sizes = g_vboSizes;
    cv.clear();
    ix.clear();
    auto cvt = [](const Vtx& t) {
        CVtx c;
        c.x = (int16_t)std::lround(t.x); c.y = (int16_t)std::lround(t.y); c.z = (int16_t)std::lround(t.z);
        c.r = t.r; c.g = t.g; c.b = t.b; c.a = t.a;
        c.face = faceOf(t);
        c.mat = (uint8_t)t.pad;
        return c;
    };
    auto same = [](const Vtx& a, const Vtx& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    size_t i = 0;
    while (i + 3 <= v.size()) {
        uint32_t b = (uint32_t)cv.size();
        if (i + 6 <= v.size() && same(v[i], v[i + 3]) && same(v[i + 2], v[i + 4])) {  // quad (a b c)(a c d)
            cv.push_back(cvt(v[i])); cv.push_back(cvt(v[i + 1])); cv.push_back(cvt(v[i + 2])); cv.push_back(cvt(v[i + 5]));
            uint32_t q[6] = {b, b + 1, b + 2, b, b + 2, b + 3};
            ix.insert(ix.end(), q, q + 6);
            i += 6;
        } else {
            for (int k = 0; k < 3; k++) {
                cv.push_back(cvt(v[i + k]));
                ix.push_back(b + k);
            }
            i += 3;
        }
    }
    if (!vao) {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
    }
    size_t ib = ix.size() * 4, vb = cv.size() * sizeof(CVtx);
    blob.resize(ib + vb);
    if (ib) memcpy(blob.data(), ix.data(), ib);
    if (vb) memcpy(blob.data() + ib, cv.data(), vb);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)blob.size(), blob.empty() ? nullptr : blob.data(), usage);
    setupCompactAttribs(ib);
    size_t& old = sizes[vbo];
    g_vboBytes += (long long)blob.size() - (long long)old;
    old = blob.size();
    n = (int)ix.size();
}
static void meshDraw(GLuint vao, int n) {
    if (!n) return;
    glBindVertexArray(vao);
    glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_INT, (void*)0);
}
// ---- the chunk mesh arena: all world chunk meshes (and their LODs) share a few big buffers
// ("pages"), so a whole pass is drawn with one glMultiDrawElementsBaseVertex per page instead of
// thousands of VAO binds and draw calls (the CPU cost that made wide views and shadow refreshes stutter).
// Each mesh is one block: its indices, padding to 12 bytes, its vertices.
struct ArenaPage {
    GLuint buf = 0, vao = 0;
    std::map<uint32_t, uint32_t> freeL;  // offset -> size
    uint32_t used = 0;
};
static std::vector<ArenaPage> g_pages;
static const uint32_t PAGE_BYTES = 32u << 20, AR_ALIGN = 48;  // 48 = 4 vertices of 12 bytes: one quad
// every mesh is a list of quads (4 vertices each), so all of them share one index buffer:
// quad q -> 4q, 4q+1, 4q+2, 4q, 4q+2, 4q+3 (a third less memory than an index list per mesh)
static GLuint g_quadIbo = 0;
static uint32_t g_quadIboQuads = 0;
static void quadIndicesFor(uint32_t quads) {
    if (quads <= g_quadIboQuads) return;
    uint32_t n = std::max<uint32_t>(quads, 1u << 17);
    n = std::max(n, g_quadIboQuads * 2);
    std::vector<uint32_t> ix((size_t)n * 6);
    for (uint32_t q = 0; q < n; q++) {
        uint32_t b = q * 4;
        uint32_t* o = &ix[(size_t)q * 6];
        o[0] = b; o[1] = b + 1; o[2] = b + 2; o[3] = b; o[4] = b + 2; o[5] = b + 3;
    }
    if (!g_quadIbo) glGenBuffers(1, &g_quadIbo);
    glBindVertexArray(0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_quadIbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr_t)(ix.size() * 4), ix.data(), GL_STATIC_DRAW);
    g_quadIboQuads = n;
}
static int pageNew() {
    ArenaPage p;
    quadIndicesFor(1);
    glGenBuffers(1, &p.buf);
    glGenVertexArrays(1, &p.vao);
    glBindVertexArray(p.vao);
    glBindBuffer(GL_ARRAY_BUFFER, p.buf);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)PAGE_BYTES, nullptr, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_quadIbo);
    setupCompactAttribs(0);
    p.freeL[0] = PAGE_BYTES;
    g_pages.push_back(p);
    return (int)g_pages.size() - 1;
}
static bool pageAlloc(ArenaPage& p, uint32_t sz, uint32_t& off) {
    for (auto it = p.freeL.begin(); it != p.freeL.end(); ++it)
        if (it->second >= sz) {
            off = it->first;
            uint32_t rest = it->second - sz;
            p.freeL.erase(it);
            if (rest) p.freeL[off + sz] = rest;
            p.used += sz;
            return true;
        }
    return false;
}
static void arenaFree(Mesh& m) {
    if (m.page < 0 || !m.aSize) { m.page = -1; return; }
    ArenaPage& p = g_pages[m.page];
    auto it = p.freeL.emplace(m.aOff, m.aSize).first;
    auto nx = std::next(it);
    if (nx != p.freeL.end() && it->first + it->second == nx->first) {
        it->second += nx->second;
        p.freeL.erase(nx);
    }
    if (it != p.freeL.begin()) {
        auto pv = std::prev(it);
        if (pv->first + pv->second == it->first) {
            pv->second += it->second;
            p.freeL.erase(it);
        }
    }
    p.used -= m.aSize;
    g_vboBytes -= m.aSize;
    m.page = -1;
    m.aSize = 0;
    m.n = 0;
}
// v: triangle lists sorted by face direction (grp: how many of its vertices are in each of the 6 groups)
static void arenaUpload(Mesh& m, const std::vector<Vtx>& v, const int* grp) {
    static std::vector<CVtx> cv;
    cv.clear();
    auto cvt = [](const Vtx& t) {
        CVtx c;
        c.x = (int16_t)std::lround(t.x); c.y = (int16_t)std::lround(t.y); c.z = (int16_t)std::lround(t.z);
        c.r = t.r; c.g = t.g; c.b = t.b; c.a = t.a;
        c.face = faceOf(t);
        c.mat = (uint8_t)t.pad;
        return c;
    };
    auto same = [](const Vtx& a, const Vtx& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    int quadsIn[6] = {0};
    size_t i = 0;
    int g = 0, gEnd = grp ? grp[0] : (int)v.size();
    while (i + 3 <= v.size()) {
        while (grp && g < 5 && (int)i >= gEnd) gEnd += grp[++g];
        if (i + 6 <= v.size() && same(v[i], v[i + 3]) && same(v[i + 2], v[i + 4])) {  // quad (a b c)(a c d)
            cv.push_back(cvt(v[i])); cv.push_back(cvt(v[i + 1])); cv.push_back(cvt(v[i + 2])); cv.push_back(cvt(v[i + 5]));
            i += 6;
        } else {  // a lone triangle: a quad with its last corner on the third one (second half degenerate)
            cv.push_back(cvt(v[i])); cv.push_back(cvt(v[i + 1])); cv.push_back(cvt(v[i + 2])); cv.push_back(cvt(v[i + 2]));
            i += 3;
        }
        quadsIn[g]++;
    }
    arenaFree(m);
    m.vao = 0;
    for (int f = 0, a = 0; f < 6; f++) {  // face groups in index units (6 per quad)
        m.faceFirst[f] = a;
        m.faceCount[f] = quadsIn[f] * 6;
        a += quadsIn[f] * 6;
    }
    if (cv.empty()) return;
    uint32_t quads = (uint32_t)cv.size() / 4;
    quadIndicesFor(quads);
    uint32_t sz = (uint32_t)cv.size() * 12;  // a multiple of AR_ALIGN
    int pg = -1;
    uint32_t off = 0;
    for (int k = 0; k < (int)g_pages.size() && pg < 0; k++)
        if (pageAlloc(g_pages[k], sz, off)) pg = k;
    if (pg < 0) {
        if (sz > PAGE_BYTES) return;  // cannot happen for a 32^3 chunk
        pg = pageNew();
        pageAlloc(g_pages[pg], sz, off);
    }
    // through a fresh staging buffer and a GPU-side copy: writing straight into a page the GPU is
    // still drawing from would make the driver wait for it
    static GLuint staging = 0;
    if (!staging) glGenBuffers(1, &staging);
    glBindBuffer(GL_COPY_READ_BUFFER, staging);
    glBufferData(GL_COPY_READ_BUFFER, (GLsizeiptr_t)sz, cv.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_COPY_WRITE_BUFFER, g_pages[pg].buf);
    glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr_t)off, (GLsizeiptr_t)sz);
    m.page = pg;
    m.aOff = off;
    m.aSize = sz;
    m.baseV = (int)(off / 12);
    m.n = (int)quads * 6;
    g_vboBytes += sz;
}
// collects arena draws of one pass and issues them with one call per page
struct MultiDraw {
    struct Lists {
        std::vector<GLsizei> cnt;
        std::vector<const void*> off;
        std::vector<GLint> bv;
    };
    std::vector<Lists> pages;
    void add(const Mesh& m, int first, int n) {
        if (m.page < 0 || n <= 0) return;
        if ((int)pages.size() <= m.page) pages.resize(m.page + 1);
        Lists& l = pages[m.page];
        l.cnt.push_back(n);
        l.off.push_back((const void*)(size_t)((uint32_t)first * 4));
        l.bv.push_back(m.baseV);
    }
    void addAll(const Mesh& m) { add(m, 0, m.n); }
    // only the face groups that can face the camera (box = the chunk's bounds)
    void addVisible(const Mesh& m, V3 eye, float x0, float y0, float z0, float x1, float y1, float z1) {
        if (!m.n) return;
        if (!m.grouped) { addAll(m); return; }
        bool vis[6] = {eye.x > x0 - 1, eye.x < x1 + 1, eye.y > y0 - 1, eye.y < y1 + 1, eye.z > z0 - 1, eye.z < z1 + 1};
        int f = 0;
        while (f < 6) {  // neighbouring visible groups are one range
            if (!vis[f] || !m.faceCount[f]) { f++; continue; }
            int first = m.faceFirst[f], n = 0;
            while (f < 6 && vis[f]) n += m.faceCount[f++];
            add(m, first, n);
        }
    }
    void flush() {
        for (size_t p = 0; p < pages.size(); p++) {
            Lists& l = pages[p];
            if (l.cnt.empty()) continue;
            glBindVertexArray(g_pages[p].vao);
            glMultiDrawElementsBaseVertex(GL_TRIANGLES, l.cnt.data(), GL_UNSIGNED_INT, l.off.data(), (GLsizei)l.cnt.size(), l.bv.data());
            l.cnt.clear();
            l.off.clear();
            l.bv.clear();
        }
    }
};
static MultiDraw g_md;
// sorts the vertices of a voxel mesh into 6 groups by face normal (+x -x +y -y +z -z) so that whole
// groups facing away from the camera can be skipped (back faces are never visible)
static int faceDir(const Vtx& v) {
    if (v.nx > 64) return 0;
    if (v.nx < -64) return 1;
    if (v.ny > 64) return 2;
    if (v.ny < -64) return 3;
    return v.nz > 0 ? 4 : 5;
}
static void meshUploadGrouped(Mesh& m, const std::vector<Vtx>& v, GLenum usage) {
    static std::vector<Vtx> tmp;
    int cnt[6] = {0};
    for (auto& x : v) cnt[faceDir(x)]++;
    int off[6];
    for (int f = 0, a = 0; f < 6; f++) {
        off[f] = a;
        a += cnt[f];
    }
    tmp.resize(v.size());
    for (auto& x : v) tmp[off[faceDir(x)]++] = x;
    (void)usage;
    arenaUpload(m, tmp, cnt);
    m.grouped = true;
}
static std::vector<Mesh> g_chunks;  // sized in initRender (the world size is set at start-up)
// ---- level of detail and occlusion state per chunk
struct ChunkLod {
    Mesh lod[3];          // s = 2, 4 and 8 simplified meshes
    bool lodOk[3] = {false, false, false};
    int level = 0;        // 0 full, 1 half, 2 quarter, 3 eighth resolution
    GLuint query = 0;
    bool queryPending = false;
    bool occluded = false;
    int lastSeenFrame = -10;  // last frame the chunk was inside the view frustum
};
static std::vector<ChunkLod> g_lod;
static std::vector<char> g_chunkGlass;
static std::vector<int> g_glassOrder;  // chunk mesh contains glass faces (drawn again in the glass pass)
static int g_frameNo = 0;
static int g_statDrawn = 0, g_statOccluded = 0, g_statLod = 0;
static GLuint g_boxProg = 0;
static GLuint g_lastQuery = 0;  // the last occlusion query issued: queries finish in order
// mesh to draw for a chunk at its current detail level (falls back to a finer one while building)
static const Mesh& chunkMesh(int i) {
    const ChunkLod& L = g_lod[i];
    for (int l = L.level; l > 0; l--)
        if (L.lodOk[l - 1]) return L.lod[l - 1];
    return g_chunks[i];
}
static bool g_worldShadowDirty = true;

struct Inst {
    float x, y, z, s;
    float qx, qy, qz, qw;
    uint8_t r, g, b, e;
};
static GLuint g_cubeVao = 0, g_cubeVbo = 0, g_instVbo = 0;
static std::vector<Inst> g_inst, g_smokeInst, g_fireInst, g_vmInst;

// ---------------------------------------------------------------- shader sources
// COMMON_GLSL is put in front of every shader (with the world size defines after #version)
static const char* COMMON_GLSL = R"(#version 330 core
const vec3 VOXN = vec3(WXF, WYF, WZF);
uniform vec3 uSkySun; uniform float uNight; uniform float uClouds; uniform float uLightning;
uniform vec2 uCloudOff;  // wind-driven drift of the cloud layer (voxels)
uniform float uDetail;   // 1 = full quality; lower = the distance-based quality falls off sooner (dynamic quality)
// linear-light sky radiance in direction d
vec3 skyColor(vec3 d){
  float t = d.y;
  vec3 zen = mix(vec3(0.30,0.50,0.80), vec3(0.008,0.012,0.035), uNight);
  vec3 hor = mix(vec3(0.76,0.83,0.90), vec3(0.035,0.045,0.08), uNight);
  float sunset = clamp(1.0 - abs(uSkySun.y) * 3.5, 0.0, 1.0);
  float toward = max(dot(normalize(d.xz + 1e-4), normalize(uSkySun.xz + 1e-4)), 0.0);
  hor = mix(hor, vec3(0.98,0.52,0.30), sunset * (0.25 + 0.55 * toward) * (1.0 - uClouds * 0.6));
  vec3 gray = mix(vec3(0.60,0.62,0.66), vec3(0.025,0.03,0.045), uNight);
  zen = mix(zen, gray * 0.85, uClouds * 0.85);
  hor = mix(hor, gray, uClouds * 0.85);
  vec3 c = t > 0.0 ? mix(hor, zen, pow(clamp(t, 0.0, 1.0), 0.55)) : mix(hor, hor * 0.55, clamp(-t * 6.0, 0.0, 1.0));
  float sd = max(dot(d, uSkySun), 0.0);
  c += vec3(1.0,0.8,0.55) * (pow(sd, 6.0) * 0.25 + pow(sd, 48.0) * 0.4) * clamp(uSkySun.y * 5.0 + 0.5, 0.0, 1.0) * (1.0 - uClouds * 0.75);
  c += vec3(0.75,0.8,1.0) * uLightning * 0.9;
  return pow(c, vec3(2.2));
}
float hash12(vec2 p){ vec3 p3 = fract(vec3(p.xyx) * 0.1031); p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }
float hash13(vec3 p3){ p3 = fract(p3 * 0.1031); p3 += dot(p3, p3.zyx + 31.32); return fract((p3.x + p3.y) * p3.z); }
vec3 hash33(vec3 p3){ p3 = fract(p3 * vec3(0.1031, 0.1030, 0.0973)); p3 += dot(p3, p3.yxz + 33.33); return fract((p3.xxy + p3.yxx) * p3.zyx); }
float ign(vec2 p){ return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
float noise2(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(hash12(i), hash12(i+vec2(1,0)), f.x), mix(hash12(i+vec2(0,1)), hash12(i+vec2(1,1)), f.x), f.y); }
// cloud layer: a world-space plane CLOUD_H voxels up, so the sky and the cloud shadows on the ground agree
const float CLOUD_H = 1200.0;
float cloudDensity(vec2 wxz, int oct){
  vec2 p = (wxz + uCloudOff) / 520.0;
  float s = 0.0, a = 0.5;
  for(int i = 0; i < oct; i++){ s += a * noise2(p); p = p * 2.03 + vec2(1.7, 9.2); a *= 0.5; }
  return smoothstep(0.62 - uClouds * 0.42, 0.86 - uClouds * 0.22, s);
}
// sun light let through by the clouds above a point
float cloudShadow(vec3 wp, vec3 sun){
  if(sun.y < 0.05) return 1.0;
  vec2 q = wp.xz + sun.xz / sun.y * (CLOUD_H - wp.y);
  return 1.0 - cloudDensity(q, 3) * 0.72;
}
float vnoise(vec3 p){ vec3 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(mix(hash13(i), hash13(i+vec3(1,0,0)), f.x), mix(hash13(i+vec3(0,1,0)), hash13(i+vec3(1,1,0)), f.x), f.y),
             mix(mix(hash13(i+vec3(0,0,1)), hash13(i+vec3(1,0,1)), f.x), mix(hash13(i+vec3(0,1,1)), hash13(i+vec3(1,1,1)), f.x), f.y), f.z); }
)";

#define COMMON_OUT \
    "out vec3 vCol; out vec3 vN; out float vAO; out vec3 vWP; out vec4 vLS; out float vEmis; out vec3 vLocal; out vec3 vLN; flat out float vMat;\n"

static const char* VS_SRC = R"(
layout(location=0) in vec3 aPos;
layout(location=1) in vec4 aCol;
layout(location=7) in float aFace;
layout(location=6) in float aMat;
uniform mat4 uVP; uniform mat4 uModel; uniform mat4 uLightVP;
)" COMMON_OUT R"(
const vec3 FACEN[6] = vec3[6](vec3(1,0,0), vec3(-1,0,0), vec3(0,1,0), vec3(0,-1,0), vec3(0,0,1), vec3(0,0,-1));
void main(){
  vec3 aNrm = FACEN[clamp(int(aFace + 0.5), 0, 5)];
  vec4 wp = uModel * vec4(aPos,1.0);
  vec3 n = mat3(uModel) * aNrm;
  vWP = wp.xyz; vCol = aCol.rgb; vAO = aCol.a; vN = n; vEmis = 0.0;
  vLocal = aPos; vLN = aNrm; vMat = aMat;
  vLS = uLightVP * vec4(wp.xyz + n*0.15, 1.0);
  gl_Position = uVP * wp;
})";

static const char* VS_INST_SRC = R"(
layout(location=0) in vec3 aPos;
layout(location=2) in vec3 aNrm;
layout(location=3) in vec4 iPosSize;
layout(location=4) in vec4 iQuat;
layout(location=5) in vec4 iCol;
uniform mat4 uVP; uniform mat4 uLightVP;
)" COMMON_OUT R"(
vec3 qrot(vec4 q, vec3 v){ return v + 2.0*cross(q.xyz, cross(q.xyz, v) + q.w*v); }
void main(){
  vec3 wp = iPosSize.xyz + qrot(iQuat, aPos * iPosSize.w);
  vec3 n = qrot(iQuat, aNrm);
  vWP = wp; vCol = iCol.rgb; vAO = 1.0; vN = n; vEmis = iCol.a;
  vLocal = aPos + 0.5; vLN = aNrm; vMat = 0.0;
  vLS = uLightVP * vec4(wp + n*0.15, 1.0);
  gl_Position = uVP * vec4(wp,1.0);
})";

static const char* FS_SRC = R"(
in vec3 vCol; in vec3 vN; in float vAO; in vec3 vWP; in vec4 vLS; in float vEmis; in vec3 vLocal; in vec3 vLN; flat in float vMat;
uniform vec3 uSun; uniform vec3 uSunCol; uniform vec3 uSkyAmb; uniform vec3 uCam;
uniform sampler2DShadow uShadow; uniform sampler2D uShadowRaw; uniform sampler3D uVox; uniform sampler3D uRad; uniform sampler3D uHeat;
uniform sampler2DShadow uShadowN; uniform sampler2D uShadowNRaw; uniform mat4 uLightVPN; uniform float uShadowSoftN;
uniform float uWet; uniform float uTime; uniform float uGI; uniform float uShadowSoft;
uniform int uQuality; uniform int uNL; uniform int uNShadow; uniform int uMode; uniform int uGlass;
uniform vec4 uLPos[24]; uniform vec4 uLCol[24]; uniform vec4 uLDir[24];
layout(location=0) out vec4 oCol;
layout(location=1) out vec4 oNrm;
float solidAt(vec3 p){
  ivec3 c = ivec3(floor(p));
  if(c.x < 0 || c.z < 0 || c.x >= int(VOXN.x) || c.z >= int(VOXN.z) || c.y >= int(VOXN.y)) return 0.0;
  if(c.y < 0) return 1.0;
  return texelFetch(uVox, c, 0).r;
}
const vec2 POIS[12] = vec2[](vec2(-0.326,-0.406), vec2(-0.840,-0.074), vec2(-0.696,0.457), vec2(-0.203,0.621), vec2(0.962,-0.195),
  vec2(0.473,-0.480), vec2(0.519,0.767), vec2(0.185,-0.893), vec2(0.507,0.064), vec2(0.896,0.412), vec2(-0.322,-0.933), vec2(-0.792,-0.598));
// Percentage-closer soft shadows (the penumbra grows with the distance to the occluder) from two maps:
// a sharp near cascade around the camera and the whole-world map. Far away fewer taps are taken and the
// blocker search is skipped, so distant shadows cost less and are softer.
float pcss(sampler2DShadow sm, sampler2D raw, vec3 p, float soft, float maxPen, float bias, bool search, int nt, mat2 rot){
  vec2 ts = 1.0/vec2(textureSize(sm,0));
  float pen = 1.6;
  if(search){
    float blk = 0.0, nb = 0.0;
    for(int i=0;i<6;i++){
      float d = texture(raw, p.xy + rot * POIS[i*2] * ts * maxPen).r;
      if(d < p.z - bias * 1.3){ blk += d; nb += 1.0; }
    }
    if(nb == 0.0) return 1.0;
    blk /= nb;
    pen = clamp((p.z - blk) * soft, 1.2, maxPen);
  }
  float s = 0.0;
  for(int i=0;i<nt;i++) s += texture(sm, vec3(p.xy + rot * POIS[i] * ts * pen, p.z - bias));
  return s / float(nt);
}
float shadowSun(vec3 gn, float dist){
  float a = ign(gl_FragCoord.xy) * 6.2831;
  mat2 rot = mat2(cos(a), sin(a), -sin(a), cos(a));
  float near = -1.0, wN = 0.0;
  if(uMode != 2 || dist < 200.0){
    vec3 pn = (uLightVPN * vec4(vWP + gn * 0.06, 1.0)).xyz * 0.5 + 0.5;
    vec2 e2 = min(pn.xy, 1.0 - pn.xy);
    float edge = min(e2.x, e2.y);
    if(edge > 0.0 && pn.z < 1.0){
      int nt = dist < 30.0 * uDetail ? (uQuality == 2 ? 12 : 8) : 6;
      near = pcss(uShadowN, uShadowNRaw, pn, uShadowSoftN, 20.0, 0.00012, uQuality > 0 && dist < 70.0 * uDetail, nt, rot);
      wN = clamp(edge / 0.07, 0.0, 1.0);
      if(wN >= 1.0) return near;
    }
  }
  vec3 p = vLS.xyz / vLS.w * 0.5 + 0.5;
  float far = 1.0;
  if(!(p.x<0.0||p.x>1.0||p.y<0.0||p.y>1.0||p.z>1.0)){
    int nt = dist < 90.0 * uDetail ? (uQuality == 2 ? 12 : 8) : dist < 220.0 * uDetail ? 4 : 2;
    far = pcss(uShadow, uShadowRaw, p, uShadowSoft, 9.0, 0.0003, uQuality > 0 && dist < 120.0 * uDetail, nt, rot);
  }
  return near >= 0.0 ? mix(far, near, wN) : far;
}
// cone-traced visibility of the sky through the voxel opacity mip chain
float skyVis(vec3 p, vec3 n, float dist){
  if(uQuality == 0) return 1.0;
  vec3 t1 = normalize(abs(n.y) < 0.9 ? cross(n, vec3(0,1,0)) : cross(n, vec3(1,0,0)));
  vec3 t2 = cross(n, t1);
  vec3 up = vec3(0.0, 0.35, 0.0);
  vec3 dirs[5] = vec3[](n, normalize(n + t1*0.9 + up), normalize(n - t1*0.9 + up), normalize(n + t2*0.9 + up), normalize(n - t2*0.9 + up));
  int nc = dist > 160.0 * uDetail ? 1 : dist > 70.0 * uDetail ? min(3, uQuality == 2 ? 5 : 3) : (uQuality == 2 ? 5 : 3);
  float vis = 0.0;
  for(int c = 0; c < nc; c++){
    float o = 0.0, d = 1.6;
    for(int s = 0; s < 5; s++){
      vec3 q = p + dirs[c] * d;
      float dens = (q.y < 0.0) ? 1.0 : textureLod(uVox, q / VOXN, max(log2(d * 0.6), 0.0)).r;
      o += (1.0 - o) * dens * 0.9;
      d *= 2.0;
    }
    vis += 1.0 - o;
  }
  return vis / float(nc);
}
// one bounce of light: cones through the radiance volume (4 voxels per texel)
vec3 bounce(vec3 p, vec3 n, float dist){
  vec3 t1 = normalize(abs(n.y) < 0.9 ? cross(n, vec3(0,1,0)) : cross(n, vec3(1,0,0)));
  vec3 t2 = cross(n, t1);
  vec3 dirs[4] = vec3[](n, normalize(n + t1), normalize(n - 0.5*t1 + 0.87*t2), normalize(n - 0.5*t1 - 0.87*t2));
  vec3 acc = vec3(0.0);
  int nc = uQuality == 2 ? 4 : 3, ns = uQuality == 2 ? 6 : 5;
  if(dist > 140.0 * uDetail){ nc = 1; ns = 4; }
  else if(dist > 60.0 * uDetail){ nc = 2; ns = 5; }
  if(nc == 3 || nc == 2) dirs[1] = normalize(n + t1 * 0.6 + t2 * 0.6);
  float wsum = 0.0;
  for(int c = 0; c < nc; c++){
    float occ = 0.0, d = 2.5;
    vec3 col = vec3(0.0);
    for(int s = 0; s < ns; s++){
      vec3 q = p + dirs[c] * d;
      vec4 r = textureLod(uRad, q / VOXN, max(log2(d * 1.1 / 4.0), 0.0));
      col += (1.0 - occ) * r.rgb;
      occ += (1.0 - occ) * r.a;
      d *= 1.8;
    }
    float wc = c == 0 ? 1.4 : 0.87;
    acc += col * wc; wsum += wc;
  }
  return acc / wsum * (nc == 4 ? 1.0 : 1.01);
}
// ray march toward a point light through the voxel grid
float lightVis(vec3 p, vec3 L, float dist, float camDist){
  float far = clamp(camDist / (100.0 * uDetail), 0.0, 1.0);
  float st = (uQuality == 2 ? 0.8 : 1.4) * (1.0 + far * 1.2);
  int n = int(min(dist - 1.5, (uQuality == 2 ? 64.0 : 40.0) * (1.0 - far * 0.5)) / st);
  for(int i = 1; i <= n; i++) if(solidAt(p + L * (float(i) * st)) > 0.5) return 0.0;
  return 1.0;
}
// sub-voxel surface detail: a per-material brightness pattern and micro normal tilt
void detail(int mat, vec3 cell, vec2 uv, float fade, inout float b, inout vec2 tilt){
  vec2 st = floor(uv * 8.0);
  float n1 = hash13(vec3(st, 0.0) + cell * 7.31);
  vec3 r3 = hash33(vec3(st, 1.0) + cell * 3.17) - 0.5;
  float amp = 0.0, tl = 0.0;
  if(mat == 4){ amp = 0.12; tl = 0.18; if(n1 > 0.94) b *= 1.0 - 0.22 * fade; }                     // concrete pits
  else if(mat == 5){ amp = 0.14; tl = 0.25; }                                                      // brick
  else if(mat == 6 || mat == 14){ float g = sin((uv.y * 6.0 + hash13(cell) * 9.0 + sin(uv.x * 3.0 + cell.x) * 0.6) * 6.2831);
    b *= 1.0 + (0.07 * g) * fade; amp = 0.05; tl = 0.08; }                                         // wood grain
  else if(mat == 8 || mat == 18 || mat == 23){ float l = hash13(vec3(floor(uv.y * 16.0), cell.y, cell.x + cell.z));
    b *= 1.0 + (l - 0.5) * 0.10 * fade; tl = 0.04; }                                               // brushed metal
  else if(mat == 3){ amp = 0.30; tl = 0.35; }                                                      // grass
  else if(mat == 2 || mat == 13){ amp = 0.22; tl = 0.3; }                                          // dirt, sand
  else if(mat == 12){ amp = 0.16; tl = 0.15; if(n1 > 0.96) b *= 1.0 + 0.3 * fade; }                // asphalt
  else if(mat == 11){ amp = 0.06; tl = 0.08; }                                                     // plaster
  else if(mat == 10){ amp = 0.10; tl = 0.15; b *= 1.0 - 0.18 * step(0.82, fract(uv.y * 2.0)) * fade; }  // roof tiles
  else if(mat == 9){ amp = 0.28; tl = 0.4; }
  else if(mat == 19 || mat == 20){ amp = 0.16; tl = 0.3; }                                          // hard masonry, rock                                                       // leaves
  b *= 1.0 + (n1 - 0.5) * amp * fade;
  tilt += r3.xy * tl * fade;
}
void main(){
  vec3 gn = normalize(vN);
  vec3 n = gn;
  int mat = int(vMat + 0.5);
  if(uMode != 2 && ((mat == 7) != (uGlass == 1))) discard;  // glass is drawn in its own blended pass
  vec3 base = pow(vCol, vec3(2.2));
  vec3 toCam = uCam - vWP;
  float dist = length(toCam);
  vec3 V = toCam / max(dist, 0.001);
  vec3 f = fract(vLocal); vec3 e3 = min(f, 1.0 - f); vec3 an = abs(vLN);
  float e = 1.0;
  if(an.x < 0.5) e = min(e, e3.x);
  if(an.y < 0.5) e = min(e, e3.y);
  if(an.z < 0.5) e = min(e, e3.z);
  float edge = mix(mix(0.80, 1.0, smoothstep(0.0, 0.1, e)), 1.0, clamp(dist/160.0, 0.0, 1.0));
  if(mat > 0 && uMode != 2){
    vec2 uv = an.x > 0.5 ? f.zy : (an.y > 0.5 ? f.xz : f.xy);
    vec3 cell = floor(vLocal - vLN * 0.5);
    float fw = length(fwidth(uv * 8.0));
    float fade = clamp(1.5 - fw, 0.0, 1.0) * clamp(1.0 - dist / 220.0, 0.0, 1.0);
    float b = 1.0; vec2 tilt = vec2(0.0);
    if(fade > 0.01) detail(mat, cell, uv, fade, b, tilt);
    base *= b;
    vec3 tA = normalize(cross(gn, abs(gn.y) < 0.9 ? vec3(0,1,0) : vec3(1,0,0)));
    vec3 tB = cross(gn, tA);
    n = normalize(gn + tA * tilt.x + tB * tilt.y);
  }
  float heat = 0.0;
  if(uMode == 0) heat = textureLod(uHeat, (vWP - gn * 0.5) / VOXN, 0.0).r;
  float sv = uMode == 2 ? 1.0 : skyVis(vWP + gn * 0.6, gn, dist);
  float wet = uWet * smoothstep(0.2, 0.8, gn.y) * smoothstep(0.4, 0.8, sv);
  base *= mix(1.0, 0.55, wet) * (1.0 - heat * 0.55);
  float ao = mix(0.25, 1.0, vAO);
  float diff = max(dot(n, uSun), 0.0);
  float sh = dot(gn, uSun) > 0.0 ? shadowSun(gn, dist) * cloudShadow(vWP, uSun) : 0.0;
  vec3 amb = uSkyAmb * (0.65 + 0.35 * n.y) * sv * ao * 1.5;
  amb += uSkyAmb * 0.3 * clamp(0.5 - n.y * 0.5, 0.0, 1.0) * ao * mix(0.4, 1.0, sv);
  amb += vec3(0.006, 0.006, 0.008) * ao;
  vec3 light = amb + uSunCol * diff * sh * mix(0.6, 1.0, ao);
  if(uGI > 0.0 && uMode != 2) light += bounce(vWP + gn * 1.2, gn, dist) * uGI * mix(0.5, 1.0, ao);
  vec3 spec = vec3(0.0);
  float shin = 12.0, ks = 0.03, refl = 0.0;
  if(mat == 7) { shin = 160.0; ks = 1.2; refl = 0.49; base *= 0.22; }  // dark tinted glass: mostly what it reflects
  else if(mat == 8 || mat == 18 || mat == 23) { shin = 48.0; ks = 0.5; refl = 0.6; }
  else if(mat == 21) { shin = 120.0; ks = 0.8; refl = 0.35; }   // ice
  else if(mat == 24) { shin = 90.0; ks = 0.9; refl = 0.3; }     // glossy car paint
  else if(mat == 22) { shin = 60.0; ks = 0.3; refl = 0.08; }    // plastic
  else if(mat == 4 || mat == 12) { shin = 20.0; ks = 0.05; }
  ks = mix(ks, 0.6, wet); shin = mix(shin, 80.0, wet);
  refl = max(refl, wet * 0.32);
  vec3 H = normalize(uSun + V);
  spec += uSunCol * ks * pow(max(dot(n, H), 0.0), shin) * sh;
  for(int i = 0; i < uNL; i++){
    vec3 d = uLPos[i].xyz - vWP; float dl = length(d); float R = uLPos[i].w;
    if(dl > R) continue;
    vec3 L = d / dl; float nd = dot(n, L);
    if(nd <= 0.0) continue;
    float att = (1.0 - dl / R); att = att * att / (1.0 + dl * dl * 0.003);
    if(uLDir[i].w > -1.0) att *= smoothstep(uLDir[i].w, uLDir[i].w + 0.1, dot(-L, uLDir[i].xyz));
    if(att < 0.002) continue;
    float vis = (i < uNShadow && uMode != 2 && dist < 100.0 * uDetail) ? lightVis(vWP + gn * 0.55, L, dl, dist) : 1.0;
    light += uLCol[i].rgb * nd * att * vis;
    spec += uLCol[i].rgb * ks * pow(max(dot(n, normalize(L + V)), 0.0), shin) * att * vis;
  }
  vec3 c = base * light * edge + spec;
  if(mat == 15) c = base * 9.0;
  c = mix(c, base * 6.0, vEmis);
  c += vec3(1.0, 0.32, 0.06) * heat * heat * 6.0 * (0.75 + 0.25 * sin(uTime * 13.0 + vWP.x * 1.7 + vWP.y));
  oCol = vec4(c, mat == 7 ? 0.32 : 1.0);
  oNrm = vec4(n * 0.5 + 0.5, refl);
})";

// bounding box of a chunk for occlusion queries: 14-vertex cube strip built from gl_VertexID
static const char* BOX_VS = R"(
uniform mat4 uVP; uniform vec3 uMin; uniform vec3 uMax;
void main(){
  int b = 1 << gl_VertexID;
  vec3 c = vec3((0x287a & b) != 0 ? 1.0 : 0.0, (0x02af & b) != 0 ? 1.0 : 0.0, (0x31e3 & b) != 0 ? 1.0 : 0.0);
  gl_Position = uVP * vec4(mix(uMin, uMax, c), 1.0);
})";
static const char* BOX_FS = R"(
layout(location=0) out vec4 o;
void main(){ o = vec4(0.0); }
)";

static const char* FULL_VS = R"(
out vec2 vUV; out vec2 vNdc;
void main(){
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
  vNdc = p; vUV = p * 0.5 + 0.5;
  gl_Position = vec4(p, 0.0, 1.0);
})";

static const char* SKY_FS = R"(
in vec2 vNdc; layout(location=0) out vec4 o; layout(location=1) out vec4 oN;
uniform vec3 uFwd; uniform vec3 uRight; uniform vec3 uUp; uniform vec2 uTan; uniform float uTime; uniform vec3 uCam;
float noise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(hash12(i), hash12(i+vec2(1,0)), f.x), mix(hash12(i+vec2(0,1)), hash12(i+vec2(1,1)), f.x), f.y); }
float fbm(vec2 p){ float s = 0.0, a = 0.5; for(int i=0;i<5;i++){ s += a*noise(p); p *= 2.03; a *= 0.5; } return s; }
void main(){
  vec3 d = normalize(uFwd + uRight*vNdc.x*uTan.x + uUp*vNdc.y*uTan.y);
  vec3 c = skyColor(d);
  float sd = max(dot(d, uSkySun), 0.0);
  c += vec3(1.0,0.95,0.85) * smoothstep(0.9993, 0.9997, sd) * 30.0 * (1.0 - uClouds * 0.8) * (1.0 - uNight);
  if(uNight > 0.05 && d.y > 0.0){
    vec3 sp = floor(d * 300.0);
    float st = hash13(sp + 0.5);
    c += vec3(0.9, 0.92, 1.0) * step(0.9975, st) * uNight * (1.0 - uClouds) * (0.6 + 0.4 * sin(uTime * 3.0 + st * 50.0)) * 0.6;
    float md = max(dot(d, -uSkySun), 0.0);
    c += vec3(0.85, 0.88, 0.95) * smoothstep(0.9990, 0.9994, md) * uNight * (1.0 - uClouds * 0.9) * 2.0;
    c += vec3(0.02, 0.025, 0.04) * pow(md, 30.0) * uNight * (1.0 - uClouds);
  }
  if(d.y > 0.01){
    // where the view ray meets the cloud layer
    vec2 hit = uCam.xz + d.xz / d.y * (CLOUD_H - uCam.y);
    float cl = cloudDensity(hit, 5);
    if(cl > 0.0){
      // self shadowing: density a little way toward the sun darkens the cloud, thin edges glow
      vec2 toSun = normalize(uSkySun.xz + 1e-4) * 90.0;
      float cs = cloudDensity(hit + toSun, 3);
      float shade = clamp(1.0 - (cs - cl * 0.5) * 1.1, 0.25, 1.0);
      float sunUp = clamp(uSkySun.y * 4.0 + 0.3, 0.0, 1.0);
      float sunset = clamp(1.0 - abs(uSkySun.y) * 3.5, 0.0, 1.0);
      vec3 sunTint = mix(vec3(1.0, 0.97, 0.92), vec3(1.0, 0.62, 0.38), sunset);
      vec3 lit = mix(vec3(0.55, 0.58, 0.66), sunTint * 1.05, shade * sunUp);
      lit += sunTint * pow(sd, 10.0) * (1.0 - cl) * 1.4 * sunUp;               // silver lining
      vec3 storm = vec3(0.30, 0.32, 0.36) * (0.7 + 0.3 * shade);
      vec3 cc = mix(lit, storm, clamp(uClouds * 0.8 + cs * 0.15, 0.0, 1.0)) * mix(1.0, 0.035, uNight);
      cc += vec3(0.8, 0.85, 1.0) * uLightning * (0.6 + 0.4 * cs);
      float fade = smoothstep(0.02, 0.22, d.y);
      c = mix(c, pow(cc, vec3(2.2)), cl * fade * 0.95);
    }
  }
  o = vec4(c, 1.0);
  oN = vec4(0.5, 0.5, 0.5, 0.0);
})";

static const char* WATER_VS = R"(
layout(location=0) in vec3 aPos; layout(location=1) in float aKind; layout(location=2) in vec3 aN;
uniform mat4 uVP; uniform mat4 uLightVP;
out vec3 vWP; out vec4 vLS; out float vKind; out vec3 vN;
void main(){ vWP = aPos; vKind = aKind; vN = aN; vLS = uLightVP * vec4(aPos, 1.0); gl_Position = uVP * vec4(aPos, 1.0); })";

static const char* WATER_FS = R"(
in vec3 vWP; in vec4 vLS; in float vKind; in vec3 vN; layout(location=0) out vec4 o; layout(location=1) out vec4 oN;
uniform vec3 uCam; uniform vec3 uSun; uniform vec3 uSunCol; uniform vec3 uSkyAmb; uniform float uTime; uniform float uWet;
uniform sampler2DShadow uShadow; uniform sampler3D uVox; uniform vec3 uWind;
uniform vec4 uLPos[24]; uniform vec4 uLCol[24]; uniform int uNL;
// sum of directional waves spread around the wind direction; returns the slope, h = height (-1..1-ish)
vec2 waveSlope(vec2 p, float t, float wk, vec2 wd, out float h){
  vec2 g = vec2(0.0); h = 0.0;
  float a = 1.0, k = 0.16, ang = atan(wd.y, wd.x);
  for(int i = 0; i < 6; i++){
    float an = ang + (float(i) - 2.5) * 0.5 + float(i * i) * 0.13;
    vec2 d = vec2(cos(an), sin(an));
    float ph = dot(d, p) * k + t * sqrt(k * 9.8) * 1.6 + float(i) * 1.7;
    h += sin(ph) * a;
    g += d * cos(ph) * a * k;
    a *= 0.6; k *= 1.8;
  }
  h /= 2.3;
  return g * 0.55 * wk;
}
void main(){
  vec2 p = vWP.xz;
  float t = uTime;
  float ws = length(uWind.xz);
  float wk = clamp(0.5 + ws / 120.0, 0.5, 3.0);
  vec2 wd = ws > 1.0 ? uWind.xz / ws : vec2(0.8, 0.6);
  float h;
  vec2 g = waveSlope(p, t, wk, wd, h);
  g += vec2(sin(p.x*3.1 + t*9.0), cos(p.y*2.9 - t*8.0)) * 0.03 * uWet;    // rain ripples
  float dist = length(uCam - vWP);
  g *= mix(1.0, 0.35, clamp(dist / 300.0, 0.0, 1.0));                  // calmer far away: less sparkle noise
  bool oil = vKind > 0.5 && vKind < 2.5;
  if(vKind > 0.5) g *= 0.25;                                             // poured liquid: thin, calm film
  vec3 n = abs(vN.y) < 0.5 ? normalize(vN + vec3(g.x, 0.0, g.y) * 0.5) : normalize(vec3(-g.x, 1.0, -g.y));
  vec3 V = normalize(uCam - vWP);
  if(dot(V, n) < 0.0 && abs(vN.y) > 0.5) n = -n;
  // water depth below this point, from the voxel opacity volume (shore = shallow)
  float depth = 14.0;
  for(int i = 1; i <= 7; i++){
    float y = float(i) * float(i) * 0.3;
    if(textureLod(uVox, (vWP - vec3(0.0, y + 0.3, 0.0)) / VOXN, 0.0).r > 0.5){ depth = y; break; }
  }
  float shallow = 1.0 - clamp(depth / 9.0, 0.0, 1.0);
  vec3 ls = vLS.xyz / vLS.w * 0.5 + 0.5;
  float sh = 1.0;
  if(ls.x > 0.0 && ls.x < 1.0 && ls.y > 0.0 && ls.y < 1.0) sh = texture(uShadow, vec3(ls.xy, ls.z - 0.0005));
  sh *= cloudShadow(vWP, uSun);
  vec3 deepCol = vec3(0.012, 0.06, 0.085), shallowCol = vec3(0.06, 0.20, 0.18);
  if(oil){ deepCol = vec3(0.16, 0.10, 0.02); shallowCol = vec3(0.30, 0.22, 0.05); }   // fuel: amber
  vec3 wc = mix(deepCol, shallowCol, shallow);
  if(oil){  // oily rainbow sheen
    float th = noise2(p * 0.9 + t * 0.05) * 6.0 + dot(n, V) * 4.0;
    wc += (0.5 + 0.5 * cos(th + vec3(0.0, 2.1, 4.2))) * 0.08;
  }
  vec3 c = wc * (uSkyAmb * 2.0 + uSunCol * 0.3 * sh);
  // light passing through the wave crests toward the viewer
  float sss = pow(max(dot(V, -uSun), 0.0), 3.0) * clamp(h * 0.5 + 0.5, 0.0, 1.0);
  c += vec3(0.05, 0.22, 0.18) * uSunCol * sss * 0.35 * sh;
  c += uSunCol * pow(max(dot(reflect(-uSun, n), V), 0.0), 260.0) * sh * 3.5;
  // foam: along the shore and on wave crests when the wind is strong
  float fn = noise2(p * 0.7 + vec2(t * 0.4, -t * 0.3)) * 0.6 + noise2(p * 2.1 - t * 0.6) * 0.4;
  float foam = smoothstep(0.55, 0.0, depth / 2.2) * smoothstep(0.35, 0.7, fn + 0.25 * sin(t * 1.5 + depth * 3.0));
  foam = max(foam, smoothstep(0.55, 0.85, h) * smoothstep(1.2, 2.6, wk) * smoothstep(0.4, 0.75, fn));
  c = mix(c, (uSkyAmb * 2.4 + uSunCol * sh * 0.8) * 0.85, foam * 0.85);
  for(int i = 0; i < uNL; i++){
    vec3 d = uLPos[i].xyz - vWP; float dl = length(d);
    if(dl > uLPos[i].w * 1.5) continue;
    vec3 L = d / dl;
    c += uLCol[i].rgb * pow(max(dot(reflect(-L, n), V), 0.0), 60.0) * (1.0 - dl / (uLPos[i].w * 1.5)) * 0.8;
  }
  if(vKind > 0.5) foam = 0.0;
  if(vKind > 1.5 && vKind < 2.5) c += vec3(0.5, 0.2, 0.04) * (0.5 + 0.5 * noise2(p * 2.0 + t * 3.0));  // burning fuel glows
  float alpha = mix(mix(0.9, 0.55, shallow), 0.97, foam);
  float refl = mix(0.49, 0.1, foam);
  if(vKind > 0.5){ alpha = oil ? 0.78 : 0.6; refl = oil ? 0.2 : 0.12; }           // poured puddles: thin, show the ground
  o = vec4(c, alpha);
  oN = vec4(n * 0.5 + 0.5, refl);
})";

// ---- post processing
static const char* POST_HEAD = R"(
in vec2 vUV; in vec2 vNdc;
uniform sampler2D uColor; uniform sampler2D uNormal; uniform sampler2D uDepth;
uniform vec3 uCam; uniform vec3 uFwd; uniform vec3 uRight; uniform vec3 uUp; uniform vec2 uTan; uniform vec2 uNF;
uniform vec2 uTexel;
float linDepth(float d){ float z = d * 2.0 - 1.0; return 2.0 * uNF.x * uNF.y / (uNF.y + uNF.x - z * (uNF.y - uNF.x)); }
vec3 viewRay(vec2 ndc){ return uFwd + uRight * ndc.x * uTan.x + uUp * ndc.y * uTan.y; }  // unit length along the view axis
vec3 worldPos(vec2 uv, out float vd){ vd = linDepth(texture(uDepth, uv).r); return uCam + viewRay(uv * 2.0 - 1.0) * vd; }
)";

static const char* SSAO_FS = R"(
out vec4 o;
void main(){
  float d = texture(uDepth, vUV).r;
  if(d >= 1.0){ o = vec4(1.0); return; }
  float vd; vec3 P = worldPos(vUV, vd);
  if(vd > 260.0 * uDetail){ o = vec4(1.0); return; }
  vec3 n = normalize(texture(uNormal, vUV).xyz * 2.0 - 1.0);
  float a0 = ign(gl_FragCoord.xy) * 6.2831;
  vec3 t1 = normalize(abs(n.y) < 0.9 ? cross(n, vec3(0,1,0)) : cross(n, vec3(1,0,0)));
  vec3 t2 = cross(n, t1);
  float occ = 0.0;
  int N = vd < 70.0 * uDetail ? 10 : 6;
  float R = 2.2;
  for(int i = 0; i < N; i++){
    float fi = (float(i) + 0.5) / float(N);
    float ang = a0 + fi * 6.2831 * 2.618;
    float r = sqrt(fi) * R;
    float h = sqrt(1.0 - fi) * R * 0.9 + 0.2;
    vec3 S = P + (t1 * cos(ang) + t2 * sin(ang)) * r + n * h;
    vec3 rel = S - uCam;
    float sz = dot(rel, uFwd);
    if(sz < 0.1) continue;
    vec2 ndc = vec2(dot(rel, uRight) / (sz * uTan.x), dot(rel, uUp) / (sz * uTan.y));
    vec2 suv = ndc * 0.5 + 0.5;
    if(any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
    float sd = linDepth(texture(uDepth, suv).r);
    float diff = sz - sd;
    if(diff > 0.05) occ += smoothstep(R * 2.0, 0.0, diff);
  }
  o = vec4(vec3(1.0 - occ / float(N)), 1.0);
})";

static const char* BLUR_AO_FS = R"(
out vec4 o; uniform sampler2D uAO;
void main(){
  float c = linDepth(texture(uDepth, vUV).r);
  float s = 0.0, w = 0.0;
  for(int y = -2; y <= 2; y++) for(int x = -2; x <= 2; x++){
    vec2 uv = vUV + vec2(x, y) * uTexel;
    float d = linDepth(texture(uDepth, uv).r);
    float k = 1.0 / (1.0 + abs(d - c) * 4.0);
    s += texture(uAO, uv).r * k; w += k;
  }
  o = vec4(vec3(s / w), 1.0);
})";

static const char* SSR_FS = R"(
out vec4 o; uniform mat4 uVP;
void main(){
  o = vec4(0.0);
  float d = texture(uDepth, vUV).r;
  if(d >= 1.0) return;
  vec4 nr = texture(uNormal, vUV);
  if(nr.a <= 0.04) return;
  float vd; vec3 P = worldPos(vUV, vd);
  if(vd > 380.0 * uDetail) return;
  vec3 n = normalize(nr.xyz * 2.0 - 1.0);
  vec3 V = normalize(P - uCam);
  vec3 R = reflect(V, n);
  int steps = vd < 60.0 * uDetail ? 40 : vd < 160.0 * uDetail ? 26 : 14;
  int refine = vd < 60.0 * uDetail ? 5 : 2;
  float t = 0.6, stepL = (0.8 + vd * 0.012) * (40.0 / float(steps));
  float grow = 1.11;
  vec3 org = P + n * 0.08;
  for(int i = 0; i < steps; i++){
    t += stepL; stepL *= grow;
    vec4 cl = uVP * vec4(org + R * t, 1.0);
    if(cl.w <= 0.05) break;
    vec2 uv = cl.xy / cl.w * 0.5 + 0.5;
    if(uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) break;
    float sd = linDepth(texture(uDepth, uv).r);
    if(cl.w > sd + 0.03 && cl.w < sd + stepL * 1.5 + 0.8){
      float lo = t - stepL, hi = t;
      for(int k = 0; k < refine; k++){
        float mid = (lo + hi) * 0.5;
        vec4 c2 = uVP * vec4(org + R * mid, 1.0);
        vec2 u2 = c2.xy / c2.w * 0.5 + 0.5;
        if(c2.w > linDepth(texture(uDepth, u2).r) + 0.03) hi = mid; else lo = mid;
      }
      vec4 c3 = uVP * vec4(org + R * hi, 1.0);
      vec2 hu = c3.xy / c3.w * 0.5 + 0.5;
      vec2 edgeF = smoothstep(vec2(0.0), vec2(0.08), hu) * smoothstep(vec2(1.0), vec2(0.92), hu);
      float fade = edgeF.x * edgeF.y * (1.0 - float(i) / float(steps));
      o = vec4(texture(uColor, hu).rgb, fade);
      return;
    }
  }
})";

static const char* COMP_FS = R"(
out vec4 o; uniform sampler2D uAO; uniform sampler3D uVox; uniform int uSSR; uniform int uUseAO;
uniform mat4 uVP; uniform sampler2D uSSRTex;
// low resolution reflections back to full resolution: weight the 4 nearest texels by depth similarity
vec4 ssrSample(float d){
  vec2 hs = vec2(textureSize(uSSRTex, 0));
  vec2 base = floor(vUV * hs - 0.5);
  float wsum = 0.0; vec4 acc = vec4(0.0);
  for(int i = 0; i < 4; i++){
    vec2 tc = (base + vec2(i & 1, i >> 1) + 0.5) / hs;
    float fd = linDepth(texture(uDepth, tc).r);
    float w = 1.0 / (abs(fd - d) / max(d, 1.0) * 40.0 + 0.02);
    vec4 s = texture(uSSRTex, tc);
    acc += vec4(s.rgb * s.a, s.a) * w; wsum += w;
  }
  acc /= wsum;
  return vec4(acc.a > 0.001 ? acc.rgb / acc.a : vec3(0.0), acc.a);
}
float skyOpen(vec3 p, vec3 dir){
  float occ = 0.0, d = 2.0;
  for(int i = 0; i < 6; i++){
    vec3 q = p + dir * d;
    if(q.y < 0.0){ occ = 1.0; break; }
    occ += (1.0 - occ) * textureLod(uVox, q / VOXN, max(log2(d * 0.5), 0.0)).r;
    d *= 2.0;
  }
  return 1.0 - occ;
}
void main(){
  vec4 col = texture(uColor, vUV);
  float d = texture(uDepth, vUV).r;
  if(d >= 1.0){ o = col; return; }
  vec4 nr = texture(uNormal, vUV);
  float ao = uUseAO > 0 ? texture(uAO, vUV).r : 1.0;
  vec3 c = col.rgb * mix(1.0, ao, 0.9);
  float a = nr.a;
  if(a > 0.04){
    float vd; vec3 P = worldPos(vUV, vd);
    vec3 n = normalize(nr.xyz * 2.0 - 1.0);
    vec3 V = normalize(P - uCam);
    float ndv = max(dot(n, -V), 0.0);
    float sch = pow(1.0 - ndv, 5.0);
    // a < 0.5: dielectric, strength 2a; a >= 0.5: metal, base reflectance 2(a - 0.5)
    float fres = a < 0.5 ? a * 2.0 * (0.04 + 0.96 * sch) : mix((a - 0.5) * 2.0, 1.0, sch * 0.5);
    vec3 R = reflect(V, n);
    vec3 refl = vec3(0.0);
    bool hit = false;
    float so = skyOpen(P + n * 1.0, R);
    vec3 env = mix(vec3(0.015) * (0.3 + col.rgb), skyColor(R), so);
    if(uSSR > 0){
      vec4 s = ssrSample(vd);
      if(s.a > 0.001){ refl = mix(env, s.rgb, s.a); hit = true; }
    }
    if(!hit) refl = env;
    c = c * (1.0 - fres) + refl * fres;
  }
  o = vec4(c, 1.0);
})";

static const char* FOG_FS = R"(
out vec4 o;
uniform sampler2DShadow uShadow; uniform mat4 uLightVP;
uniform vec3 uSun; uniform vec3 uSunCol; uniform vec3 uSkyAmb; uniform float uFog; uniform int uVol; uniform float uTime;
uniform vec4 uLPos[24]; uniform vec4 uLCol[24]; uniform int uNL;
float density(float y){ return uFog * exp(-max(y - 12.0, 0.0) * 0.012); }
float sunVis(vec3 p){
  vec4 l = uLightVP * vec4(p, 1.0);
  vec3 s = l.xyz / l.w * 0.5 + 0.5;
  if(s.x < 0.0 || s.x > 1.0 || s.y < 0.0 || s.y > 1.0) return 1.0;
  return texture(uShadow, vec3(s.xy, s.z - 0.001));
}
void main(){
  float d = texture(uDepth, vUV).r;
  vec3 ray = viewRay(vNdc);
  vec3 dir = normalize(ray);
  float dist = d >= 1.0 ? 900.0 : linDepth(d) * length(ray);
  vec3 fogAmb = skyColor(normalize(vec3(dir.x, 0.08, dir.z))) * 0.9 + uSkyAmb * 0.2;
  float mu = dot(dir, uSun);
  float g = 0.45;
  float phase = min((1.0 - g*g) / (4.0 * 3.14159 * pow(1.0 + g*g - 2.0*g*mu, 1.5)) * 1.3, 1.2);
  vec3 inscat = vec3(0.0);
  float T = 1.0;
  if(uVol > 0){
    float maxD = min(dist, 420.0);
    const int N = 20;
    float jitter = ign(gl_FragCoord.xy + fract(uTime * 7.0) * 61.0);
    float stepL = maxD / float(N);
    for(int i = 0; i < N; i++){
      float t = (float(i) + jitter) * stepL;
      vec3 p = uCam + dir * t;
      float den = density(p.y);
      vec3 L = fogAmb + uSunCol * sunVis(p) * phase;
      for(int k = 0; k < min(uNL, 8); k++){
        vec3 dl = uLPos[k].xyz - p; float l2 = dot(dl, dl);
        float R = uLPos[k].w;
        if(l2 > R * R * 1.4) continue;
        L += uLCol[k].rgb * (0.9 / (1.0 + l2 * 0.06)) * max(1.0 - sqrt(l2) / (R * 1.2), 0.0);
      }
      float tr = exp(-den * stepL);
      inscat += T * (1.0 - tr) * L;
      T *= tr;
    }
    if(dist > maxD){
      float den = density(uCam.y + dir.y * (maxD + dist) * 0.5);
      float tr = exp(-den * (dist - maxD));
      inscat += T * (1.0 - tr) * (fogAmb + uSunCol * phase * 0.5);
      T *= tr;
    }
  } else {
    float den = density(uCam.y + dir.y * min(dist, 400.0) * 0.5);
    T = exp(-den * dist);
    inscat = (1.0 - T) * (fogAmb + uSunCol * phase * 0.4);
  }
  if(d >= 1.0){ T = mix(T, 1.0, 0.65); inscat *= 0.35; }  // the sky already contains its own haze
  o = vec4(inscat, T);
})";

// full resolution: apply the half resolution fog (depth-aware pick among the 4 nearest fog texels)
static const char* FOGAPPLY_FS = R"(
out vec4 o; uniform sampler2D uFogTex; uniform sampler2D uFogDepth;
void main(){
  vec3 col = texture(uColor, vUV).rgb;
  float d = linDepth(texture(uDepth, vUV).r);
  vec2 hs = vec2(textureSize(uFogTex, 0));
  vec2 base = floor(vUV * hs - 0.5);
  vec4 best = texture(uFogTex, vUV);
  float bestErr = 1e9;
  float wsum = 0.0; vec4 acc = vec4(0.0);
  for(int i = 0; i < 4; i++){
    vec2 tc = (base + vec2(i & 1, i >> 1) + 0.5) / hs;
    float fd = linDepth(texture(uFogDepth, tc).r);
    float err = abs(fd - d) / max(d, 1.0);
    float w = 1.0 / (err * 40.0 + 0.02);
    acc += texture(uFogTex, tc) * w; wsum += w;
  }
  vec4 f = acc / wsum;
  o = vec4(col * f.a + f.rgb, 1.0);
})";

// camera motion blur: reproject each pixel with last frame's view-projection, smear along the motion
static const char* MBLUR_FS = R"(
out vec4 o; uniform sampler2D uSrc; uniform mat4 uPrevVP; uniform float uStrength;
void main(){
  float vd; vec3 wp;
  if(texture(uDepth, vUV).r >= 1.0) wp = uCam + viewRay(vUV * 2.0 - 1.0) * 3000.0;
  else wp = worldPos(vUV, vd);
  vec4 pp = uPrevVP * vec4(wp, 1.0);
  vec3 col = texture(uSrc, vUV).rgb;
  if(pp.w <= 0.0){ o = vec4(col, 1.0); return; }
  vec2 prevUV = pp.xy / pp.w * 0.5 + 0.5;
  vec2 vel = (vUV - prevUV) * uStrength;
  float L = length(vel);
  if(L < 0.0015){ o = vec4(col, 1.0); return; }
  vel *= min(1.0, 0.035 / L);
  vec3 acc = col; float w = 1.0;
  for(int i = 1; i <= 6; i++){
    float t = float(i) / 6.0 - 0.5;
    acc += texture(uSrc, vUV + vel * t).rgb; w += 1.0;
  }
  o = vec4(acc / w, 1.0);
})";

static const char* BRIGHT_FS = R"(
out vec4 o; uniform sampler2D uSrc; uniform float uThresh;
void main(){
  vec2 t = uTexel;
  vec3 a = texture(uSrc, vUV + vec2(-t.x, -t.y)).rgb, b = texture(uSrc, vUV + vec2(t.x, -t.y)).rgb;
  vec3 c = texture(uSrc, vUV + vec2(-t.x, t.y)).rgb, d = texture(uSrc, vUV + vec2(t.x, t.y)).rgb;
  vec3 m = texture(uSrc, vUV).rgb;
  vec3 s = (a + b + c + d) * 0.125 + m * 0.5;
  if(uThresh > 0.0){
    float br = max(s.r, max(s.g, s.b));
    float soft = clamp(br - uThresh + 0.5, 0.0, 1.0); soft = soft * soft * 0.5;
    s *= max(soft, br - uThresh) / max(br, 1e-4);
  }
  o = vec4(min(s, vec3(60.0)), 1.0);
})";

static const char* UP_FS = R"(
out vec4 o; uniform sampler2D uSrc;
void main(){
  vec2 t = uTexel;
  vec3 s = texture(uSrc, vUV).rgb * 4.0;
  s += (texture(uSrc, vUV + vec2(t.x, 0)).rgb + texture(uSrc, vUV - vec2(t.x, 0)).rgb + texture(uSrc, vUV + vec2(0, t.y)).rgb + texture(uSrc, vUV - vec2(0, t.y)).rgb) * 2.0;
  s += texture(uSrc, vUV + t).rgb + texture(uSrc, vUV - t).rgb + texture(uSrc, vUV + vec2(t.x, -t.y)).rgb + texture(uSrc, vUV + vec2(-t.x, t.y)).rgb;
  o = vec4(s / 16.0, 1.0);
})";

static const char* TONE_FS = R"(
out vec4 o; uniform sampler2D uBloom; uniform float uExposure; uniform float uBloomK; uniform float uTime; uniform float uWarm; uniform float uWet;
vec3 aces(vec3 x){ return clamp((x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14), 0.0, 1.0); }
void main(){
  vec3 c = texture(uColor, vUV).rgb;
  c += texture(uBloom, vUV).rgb * uBloomK;
  c *= uExposure;
  // colour grading by time of day and weather: golden hours warm and punchy, night cool and
  // desaturated, overcast / rain flat and grey; always cool shadows, warm highlights
  float golden = clamp(1.0 - abs(uSkySun.y - 0.1) * 5.0, 0.0, 1.0) * (1.0 - uNight) * (1.0 - uClouds * 0.7);
  float grey = clamp(uClouds * 0.6 + uWet * 0.4, 0.0, 1.0) * (1.0 - uNight);
  vec3 tint = mix(vec3(1.0), vec3(1.09, 0.97, 0.85), golden);
  tint = mix(tint, vec3(0.86, 0.94, 1.12), uNight * 0.75);
  tint = mix(tint, vec3(0.95, 0.98, 1.02), grey * 0.6);
  c *= tint;
  float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
  float sat = 1.08 + golden * 0.12 - uNight * 0.3 - grey * 0.16;
  c = max(mix(vec3(l), c, sat), 0.0);
  c *= mix(vec3(0.96, 0.98, 1.04), vec3(1.04, 1.0, 0.95) * (1.0 + uWarm * 0.03), smoothstep(0.0, 1.2, l));
  c = aces(c);
  c = pow(c, vec3(1.0/2.2));
  c = mix(c, c * c * (3.0 - 2.0 * c), 0.18 + golden * 0.08 - grey * 0.06);
  vec2 q = vUV - 0.5;
  c *= 1.0 - dot(q, q) * 0.55;
  c += (hash12(gl_FragCoord.xy + fract(uTime) * 517.0) - 0.5) * 0.018;
  c = clamp(c, 0.0, 1.0);
  o = vec4(c, dot(c, vec3(0.299, 0.587, 0.114)));
})";

static const char* TAA_FS = R"(
out vec4 o; uniform sampler2D uHist; uniform sampler2D uVMDepth; uniform mat4 uPrevVP; uniform int uVM; uniform int uReset;
void main(){
  vec3 c = texture(uColor, vUV).rgb;
  vec3 mn = c, mx = c, m1 = c, m2 = c * c;
  for(int i = 0; i < 9; i++){
    if(i == 4) continue;
    vec3 s = texture(uColor, vUV + vec2(i % 3 - 1, i / 3 - 1) * uTexel).rgb;
    mn = min(mn, s); mx = max(mx, s); m1 += s; m2 += s * s;
  }
  m1 /= 9.0; m2 /= 9.0;
  vec3 sig = sqrt(max(m2 - m1 * m1, 0.0));
  // variance box, kept inside the min/max box: tight enough to stop ghosting, loose enough not to flicker
  vec3 lo = max(mn, m1 - sig * 1.25), hi = min(mx, m1 + sig * 1.25);
  float lum = dot(c, vec3(0.299, 0.587, 0.114));
  if(uReset == 1 || (uVM == 1 && texture(uVMDepth, vUV).r < 1.0)){ o = vec4(c, lum); return; }
  float d = texture(uDepth, vUV).r;
  float vd;
  vec3 wp = d >= 1.0 ? uCam + viewRay(vNdc) * 3000.0 : worldPos(vUV, vd);
  vec4 pp = uPrevVP * vec4(wp, 1.0);
  if(pp.w <= 0.0){ o = vec4(c, lum); return; }
  vec2 puv = pp.xy / pp.w * 0.5 + 0.5;
  if(any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))){ o = vec4(c, lum); return; }
  vec3 h = clamp(texture(uHist, puv).rgb, lo, hi);
  float speed = length((vUV - puv) / uTexel);
  float k = mix(0.09, 0.3, clamp(speed / 24.0, 0.0, 1.0));
  vec3 r = mix(h, c, k);
  o = vec4(r, dot(r, vec3(0.299, 0.587, 0.114)));
})";

static const char* FXAA_FS = R"(
out vec4 o; uniform int uAA; uniform float uSharp;
void main(){
  vec2 rcp = uTexel;
  vec4 m = texture(uColor, vUV);
  if(uAA == 0){
    vec3 c = m.rgb;
    if(uSharp > 0.0){  // light sharpening after TAA
      vec3 nb = texture(uColor, vUV + vec2(rcp.x, 0)).rgb + texture(uColor, vUV - vec2(rcp.x, 0)).rgb +
                texture(uColor, vUV + vec2(0, rcp.y)).rgb + texture(uColor, vUV - vec2(0, rcp.y)).rgb;
      c = clamp(c + (c * 4.0 - nb) * uSharp, 0.0, 1.0);
    }
    o = vec4(c, 1.0); return;
  }
  float lNW = texture(uColor, vUV + vec2(-1,-1)*rcp).a, lNE = texture(uColor, vUV + vec2(1,-1)*rcp).a;
  float lSW = texture(uColor, vUV + vec2(-1, 1)*rcp).a, lSE = texture(uColor, vUV + vec2(1, 1)*rcp).a;
  float lM = m.a;
  float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
  float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
  if(lMax - lMin < max(0.0312, lMax * 0.125)){ o = vec4(m.rgb, 1.0); return; }
  vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
  float red = max((lNW + lNE + lSW + lSE) * 0.25 * 0.125, 1.0/128.0);
  float rmin = 1.0 / (min(abs(dir.x), abs(dir.y)) + red);
  dir = clamp(dir * rmin, vec2(-8.0), vec2(8.0)) * rcp;
  vec3 a = 0.5 * (texture(uColor, vUV + dir * (1.0/3.0 - 0.5)).rgb + texture(uColor, vUV + dir * (2.0/3.0 - 0.5)).rgb);
  vec3 b = a * 0.5 + 0.25 * (texture(uColor, vUV + dir * -0.5).rgb + texture(uColor, vUV + dir * 0.5).rgb);
  float lb = dot(b, vec3(0.299, 0.587, 0.114));
  o = vec4((lb < lMin || lb > lMax) ? a : b, 1.0);
})";

// GI: radiance of every 4x4x4 cell, one z-slice of the volume per draw
static const char* RAD_FS = R"(
out vec4 o;
uniform sampler3D uAlb; uniform sampler3D uVox; uniform sampler2DShadow uShadow; uniform mat4 uLightVP;
uniform int uLayer; uniform vec3 uSun; uniform vec3 uSunCol; uniform vec3 uSkyAmb;
uniform vec4 uLPos[24]; uniform vec4 uLCol[24]; uniform int uNL;
float sunVis(vec3 p){
  vec4 l = uLightVP * vec4(p, 1.0);
  vec3 s = l.xyz / l.w * 0.5 + 0.5;
  if(s.x < 0.0 || s.x > 1.0 || s.y < 0.0 || s.y > 1.0) return 1.0;
  return texture(uShadow, vec3(s.xy, s.z - 0.002));
}
void main(){
  ivec3 c = ivec3(int(gl_FragCoord.x), int(gl_FragCoord.y), uLayer);
  vec4 alb = texelFetch(uAlb, c, 0);
  if(alb.a < 0.01){ o = vec4(0.0); return; }
  vec3 p = (vec3(c) + 0.5) * 4.0;
  vec3 a = pow(alb.rgb, vec3(2.2));
  float sv = 0.0;
  for(int i = 0; i < 4; i++){
    vec3 off = vec3(float((i & 1) * 2 - 1), 0.0, float((i >> 1) * 2 - 1)) * 1.3;
    sv += sunVis(p + off + uSun * 3.0);
  }
  sv *= 0.25;
  float up = 1.0 - textureLod(uVox, (p + vec3(0, 6, 0)) / VOXN, 2.0).r;
  vec3 L = uSunCol * max(uSun.y, 0.0) * sv * 0.7 + uSkyAmb * up * 0.6;
  for(int i = 0; i < uNL; i++){
    vec3 d = uLPos[i].xyz - p; float dl = length(d); float R = uLPos[i].w;
    if(dl > R) continue;
    float att = (1.0 - dl / R); att = att * att / (1.0 + dl * dl * 0.003);
    L += uLCol[i].rgb * att * 0.7;
  }
  o = vec4(a * L * alb.a, alb.a);
})";

static const char* BB_VS = R"(
layout(location=0) in vec3 aPos;
layout(location=3) in vec4 iPosSize;
layout(location=4) in vec4 iQuat;
layout(location=5) in vec4 iCol;
uniform mat4 uVP; uniform vec3 uRight; uniform vec3 uUp; uniform float uAdd;
uniform vec3 uCam; uniform vec3 uSunCol; uniform vec3 uSun; uniform vec3 uSkyAmb;
uniform sampler2DShadow uShadow; uniform mat4 uLightVP;
uniform vec4 uLPos[24]; uniform vec4 uLCol[24]; uniform int uNL;
out vec2 vUV; out vec4 vC; out vec3 vWP; out float vSize; out float vSeed; out vec3 vAmb; out vec3 vSunL;
void main(){
  vUV = aPos.xy;
  float r = iQuat.y;
  vec2 p = vec2(cos(r)*aPos.x - sin(r)*aPos.y, sin(r)*aPos.x + cos(r)*aPos.y);
  vec3 wp = iPosSize.xyz + (uRight*p.x + uUp*p.y) * iPosSize.w;
  vWP = wp; vC = vec4(iCol.rgb, iQuat.x); vSize = iPosSize.w; vSeed = iQuat.z;
  vAmb = vec3(0.0); vSunL = vec3(0.0);
  if(uAdd < 0.5){
    // smoke lighting once per particle (centre), not per pixel
    vec3 c = iPosSize.xyz;
    vec3 V = normalize(uCam - c);
    vec4 l = uLightVP * vec4(c, 1.0);
    vec3 s = l.xyz / l.w * 0.5 + 0.5;
    float sh = (s.x > 0.0 && s.x < 1.0 && s.y > 0.0 && s.y < 1.0) ? texture(uShadow, vec3(s.xy, s.z - 0.002)) : 1.0;
    vSunL = uSunCol * 0.35 * sh * (0.4 + 0.6 * max(dot(uSun, -V) * 0.5 + 0.5, 0.0));
    vec3 lit = uSkyAmb * 1.3;
    for(int i = 0; i < uNL; i++){
      vec3 d = uLPos[i].xyz - c; float dl = length(d); float R = uLPos[i].w;
      if(dl > R) continue;
      float att = (1.0 - dl / R); att = att * att;
      lit += uLCol[i].rgb * att * 0.8;
    }
    vAmb = lit;
  }
  gl_Position = uVP * vec4(wp, 1.0);
})";

static const char* BB_FS = R"(
in vec2 vUV; in vec4 vC; in vec3 vWP; in float vSize; in float vSeed; in vec3 vAmb; in vec3 vSunL; out vec4 o;
uniform vec3 uCam; uniform vec3 uFwd; uniform float uAdd;
uniform sampler2D uDepth; uniform vec2 uNF; uniform vec2 uScreen; uniform float uTime;
float linDepth(float d){ float z = d * 2.0 - 1.0; return 2.0 * uNF.x * uNF.y / (uNF.y + uNF.x - z * (uNF.y - uNF.x)); }
void main(){
  float r2 = dot(vUV, vUV);
  if(r2 > 1.0) discard;
  // billowing shape: noise erodes the disc (two octaves)
  vec3 np = vec3(vUV * 1.6, vSeed * 13.0 + uTime * 0.35);
  float nz = vnoise(np) * 0.65 + vnoise(np * 2.3) * 0.35;
  float shape = (1.0 - r2) * (0.55 + nz * 0.9);
  float a = smoothstep(0.25, 0.85, shape) * vC.a;
  if(a < 0.003) discard;
  // soft intersection with the scene and the camera (big puffs right in front of the camera fade:
  // they would cover the whole screen and cost a lot of fill rate)
  float sceneD = linDepth(texture(uDepth, gl_FragCoord.xy / uScreen).r);
  float myD = dot(vWP - uCam, uFwd);
  a *= clamp((sceneD - myD) / max(vSize * 0.6, 0.5), 0.0, 1.0);
  a *= clamp((myD - 0.5 - vSize * 0.5) / (2.0 + vSize), 0.0, 1.0);
  if(a < 0.003) discard;
  if(uAdd > 0.5){
    float heat = clamp(shape * 1.4, 0.0, 1.0);
    vec3 fc = mix(vec3(0.9, 0.12, 0.02), vec3(1.0, 0.55, 0.12), smoothstep(0.2, 0.6, heat));
    fc = mix(fc, vec3(1.0, 0.92, 0.7), smoothstep(0.7, 1.0, heat));
    o = vec4(fc * vC.rgb * a * 7.0, a);
    return;
  }
  float th = 1.0 - shape * 0.6;  // thick parts shadow themselves
  o = vec4(pow(vC.rgb, vec3(2.2)) * (vAmb + vSunL * th), a);
})";

static const char* SVS_SRC = R"(
layout(location=0) in vec3 aPos;
uniform mat4 uLightVP; uniform mat4 uModel;
void main(){ gl_Position = uLightVP * uModel * vec4(aPos,1.0); })";

static const char* SVS_INST_SRC = R"(
layout(location=0) in vec3 aPos;
layout(location=3) in vec4 iPosSize;
layout(location=4) in vec4 iQuat;
uniform mat4 uLightVP;
vec3 qrot(vec4 q, vec3 v){ return v + 2.0*cross(q.xyz, cross(q.xyz, v) + q.w*v); }
void main(){ gl_Position = uLightVP * vec4(iPosSize.xyz + qrot(iQuat, aPos*iPosSize.w), 1.0); })";

static const char* SFS_SRC = R"(
void main(){})";

// ---------------------------------------------------------------- programs
static std::string g_common;
static GLuint compileShader(GLenum type, const char* src) {
    std::string full = g_common + src;
    const char* p = full.c_str();
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        FILE* f = fopen("shader_error.txt", "w");
        if (f) {
            fprintf(f, "%s\n----\n%s", log, full.c_str());
            fclose(f);
        }
        MessageBoxA(nullptr, log, "Shader compile error", MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }
    return s;
}
static GLuint linkProgram3(const char* vs, const char* gs, const char* fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, compileShader(GL_VERTEX_SHADER, vs));
    glAttachShader(p, compileShader(GL_GEOMETRY_SHADER, gs));
    glAttachShader(p, compileShader(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        MessageBoxA(nullptr, log, "Shader link error", MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }
    return p;
}
static GLuint linkProgram(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    glAttachShader(p, compileShader(GL_VERTEX_SHADER, vs));
    glAttachShader(p, compileShader(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        MessageBoxA(nullptr, log, "Shader link error", MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }
    return p;
}
// cached uniform lookup (names are string literals, so the pointer is a stable key)
static GLint U(GLuint prog, const char* name) {
    static std::unordered_map<uint64_t, GLint> cache;
    uint64_t key = ((uint64_t)prog << 48) ^ (uint64_t)(uintptr_t)name;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    GLint l = glGetUniformLocation(prog, name);
    cache[key] = l;
    return l;
}

static GLuint g_prog, g_instProg, g_shadowProg, g_shadowInstProg, g_skyProg, g_bbProg, g_waterProg;
static GLuint g_fogApplyProg;
static GLuint g_ssrProg, g_taaProg;
static GLuint g_ssaoProg, g_blurAOProg, g_compProg, g_fogProg, g_brightProg, g_upProg, g_toneProg, g_fxaaProg, g_radProg;
static GLuint g_emptyVao = 0, g_bbVao = 0, g_bbQuadVbo = 0, g_bbInstVbo = 0, g_waterVao = 0, g_waterVbo = 0;
static int g_waterN = 0;
static GLuint g_liqVao = 0, g_liqVbo = 0;
static int g_liqN = 0;

const int SHADOW_RES = 4096;
static GLuint g_shadowStaticFbo, g_shadowStaticTex, g_shadowFbo, g_shadowTex, g_sampCmp, g_sampRaw;
// near cascade: a sharp map over ~22 m around the camera (static part cached, moving objects added each frame)
const int SHADOWN_RES = 2048;
const float SHADOWN_R = 112.f;  // half size in voxels
static GLuint g_shadowNStaticFbo, g_shadowNStaticTex, g_shadowNFbo, g_shadowNTex;
static bool g_nearShadowDirty = true;
static float g_shadowSoftN = 2600.f;
// dynamic quality: 0 full, 1 reduced, 2 low (driven by the frame time when S.dynQuality is on)
static int g_dynLevel = 0;
static float g_dynFt = 1.f / 60.f, g_dynHold = 0.f;
static const float DYN_DETAIL[3] = {1.f, 0.7f, 0.45f};
static float g_cloudOffX = 0, g_cloudOffZ = 0;
static V3 g_shadowSun(0, 0, 0);
static GLuint g_voxTex;
static GLuint g_heatTex;               // fire heat at half resolution (R8), filtered: a soft glow
static std::vector<uint8_t> g_heatHad;  // chunk had heat at its last upload (else zero chunks are skipped)
static int GX = 0, GZ = 0;
const int GY = WY / 4;
static GLuint g_albTex, g_radTex, g_radFbo;
static std::vector<uint8_t> g_alb;  // CPU copy of the albedo volume (RGBA8)
static int g_radLayer = 0;
static bool g_albDirty = false;
static std::vector<int> g_albChunks;  // chunks whose GI albedo changed (uploaded as small boxes)
static std::vector<uint8_t> g_albQueue;  // chunks whose GI albedo must be recomputed
const int MAXL = 24;

struct Target {
    GLuint tex = 0, fbo = 0;
    int w = 0, h = 0;
};
static GLuint g_gFbo = 0, g_gColor = 0, g_gNormal = 0, g_gDepth = 0;
static GLuint g_depthCopyFbo = 0, g_depthCopy = 0;
static Target g_aoT, g_aoBlurT, g_compT, g_fogT, g_ldrT, g_fogHalfT, g_mbT;
static Target g_fogQT, g_ssrT, g_ssrQT, g_taaT[2];
static int g_taaCur = 0;
static bool g_taaReset = true;
static GLuint g_mblurProg = 0;
static M4 g_prevVP, g_taaPrevVP;
static bool g_prevVPok = false;
static Target g_bloomT[6];
static int g_tw = 0, g_th = 0;

static GLuint makeTex2D(int w, int h, GLenum ifmt, GLenum fmt, GLenum type, bool linear) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}
static void makeTarget(Target& t, int w, int h, GLenum ifmt, GLenum fmt, GLenum type, GLuint depthTex = 0) {
    if (t.tex) glDeleteTextures(1, &t.tex);
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    t.w = w;
    t.h = h;
    t.tex = makeTex2D(w, h, ifmt, fmt, type, true);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    if (depthTex) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTex, 0);
}

static void ensureTargets() {
    int w = std::max(16, g_w), h = std::max(16, g_h);
    if (w == g_tw && h == g_th) return;
    g_tw = w;
    g_th = h;
    if (g_gFbo) {
        GLuint texs[4] = {g_gColor, g_gNormal, g_gDepth, g_depthCopy};
        glDeleteTextures(4, texs);
        glDeleteFramebuffers(1, &g_gFbo);
        glDeleteFramebuffers(1, &g_depthCopyFbo);
    }
    g_gColor = makeTex2D(w, h, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, true);
    g_gNormal = makeTex2D(w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false);
    g_gDepth = makeTex2D(w, h, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT, false);
    glGenFramebuffers(1, &g_gFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_gFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_gColor, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, g_gNormal, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_gDepth, 0);
    GLenum bufs2[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, bufs2);
    g_depthCopy = makeTex2D(w, h, GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT, false);
    glGenFramebuffers(1, &g_depthCopyFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g_depthCopyFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_depthCopy, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    makeTarget(g_aoT, w / 2, h / 2, GL_R8, GL_RED, GL_UNSIGNED_BYTE);
    makeTarget(g_aoBlurT, w / 2, h / 2, GL_R8, GL_RED, GL_UNSIGNED_BYTE);
    makeTarget(g_compT, w, h, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, g_gDepth);  // particles test against the scene depth
    makeTarget(g_fogT, w, h, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, g_gDepth);   // the view model clears + reuses it
    makeTarget(g_ldrT, w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    makeTarget(g_mbT, w, h, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    makeTarget(g_fogHalfT, w / 2, h / 2, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    makeTarget(g_fogQT, std::max(4, w / 4), std::max(4, h / 4), GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    makeTarget(g_ssrT, w / 2, h / 2, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    makeTarget(g_ssrQT, std::max(4, w / 4), std::max(4, h / 4), GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    makeTarget(g_taaT[0], w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    makeTarget(g_taaT[1], w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    g_taaReset = true;
    int bw = w / 2, bh = h / 2;
    for (int i = 0; i < 6; i++) {
        makeTarget(g_bloomT[i], std::max(2, bw), std::max(2, bh), GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
        bw /= 2;
        bh /= 2;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void setupInstAttribs() {
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void*)0);
    glVertexAttribDivisor(3, 1);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(Inst), (void*)16);
    glVertexAttribDivisor(4, 1);
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Inst), (void*)32);
    glVertexAttribDivisor(5, 1);
}

static GLuint makeShadowTarget(GLuint& tex, int res = SHADOW_RES) {
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, res, res, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    GLuint fbo;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, tex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    return fbo;
}

void initRender() {
    GX = WX / 4;
    GZ = WZ / 4;
    g_chunks.assign(NCHUNK, Mesh());
    g_lod.assign(NCHUNK, ChunkLod());
    g_chunkGlass.assign(NCHUNK, 0);
    char defs[160];
    snprintf(defs, sizeof(defs), "#define WXF %d.0\n#define WYF %d.0\n#define WZF %d.0\n", WX, WY, WZ);
    std::string c = COMMON_GLSL;
    size_t nl = c.find('\n');
    g_common = c.substr(0, nl + 1) + defs + c.substr(nl + 1);

    g_prog = linkProgram(VS_SRC, FS_SRC);
    g_instProg = linkProgram(VS_INST_SRC, FS_SRC);
    g_shadowProg = linkProgram(SVS_SRC, SFS_SRC);
    g_shadowInstProg = linkProgram(SVS_INST_SRC, SFS_SRC);
    g_skyProg = linkProgram(FULL_VS, SKY_FS);
    g_bbProg = linkProgram(BB_VS, BB_FS);
    g_waterProg = linkProgram(WATER_VS, WATER_FS);
    std::string ph = POST_HEAD;
    g_ssaoProg = linkProgram(FULL_VS, (ph + SSAO_FS).c_str());
    g_blurAOProg = linkProgram(FULL_VS, (ph + BLUR_AO_FS).c_str());
    g_compProg = linkProgram(FULL_VS, (ph + COMP_FS).c_str());
    g_fogProg = linkProgram(FULL_VS, (ph + FOG_FS).c_str());
    g_fogApplyProg = linkProgram(FULL_VS, (ph + FOGAPPLY_FS).c_str());
    g_brightProg = linkProgram(FULL_VS, (ph + BRIGHT_FS).c_str());
    g_mblurProg = linkProgram(FULL_VS, (ph + MBLUR_FS).c_str());
    g_upProg = linkProgram(FULL_VS, (ph + UP_FS).c_str());
    g_toneProg = linkProgram(FULL_VS, (ph + TONE_FS).c_str());
    g_fxaaProg = linkProgram(FULL_VS, (ph + FXAA_FS).c_str());
    g_ssrProg = linkProgram(FULL_VS, (ph + SSR_FS).c_str());
    g_taaProg = linkProgram(FULL_VS, (ph + TAA_FS).c_str());
    g_radProg = linkProgram(FULL_VS, RAD_FS);

    g_shadowStaticFbo = makeShadowTarget(g_shadowStaticTex);
    g_shadowFbo = makeShadowTarget(g_shadowTex);
    g_shadowNStaticFbo = makeShadowTarget(g_shadowNStaticTex, SHADOWN_RES);
    g_shadowNFbo = makeShadowTarget(g_shadowNTex, SHADOWN_RES);
    glGenSamplers(1, &g_sampCmp);
    glSamplerParameteri(g_sampCmp, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(g_sampCmp, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(g_sampCmp, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(g_sampCmp, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(g_sampCmp, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glSamplerParameteri(g_sampCmp, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenSamplers(1, &g_sampRaw);
    glSamplerParameteri(g_sampRaw, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(g_sampRaw, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(g_sampRaw, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(g_sampRaw, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 3D voxel texture: opacity (R8); the fire heat has its own half resolution texture
    glGenTextures(1, &g_voxTex);
    glBindTexture(GL_TEXTURE_3D, g_voxTex);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, WX, WY, WZ, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 6);
    for (int L = 1; L <= 6; L++)
        glTexImage3D(GL_TEXTURE_3D, L, GL_R8, WX >> L, WY >> L, WZ >> L, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glGenTextures(1, &g_heatTex);
    glBindTexture(GL_TEXTURE_3D, g_heatTex);
    {
        std::vector<uint8_t> zero((size_t)(WX / 2) * (WY / 2) * (WZ / 2), 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, WX / 2, WY / 2, WZ / 2, 0, GL_RED, GL_UNSIGNED_BYTE, zero.data());
    }
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 0);
    g_heatHad.assign(NCHUNK, 0);
    // GI volumes (4x4x4 voxels per cell)
    g_alb.assign((size_t)GX * GY * GZ * 4, 0);
    glGenTextures(1, &g_albTex);
    glBindTexture(GL_TEXTURE_3D, g_albTex);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, GX, GY, GZ, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 0);
    glGenTextures(1, &g_radTex);
    glBindTexture(GL_TEXTURE_3D, g_radTex);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA16F, GX, GY, GZ, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 4);
    for (int L = 1; L <= 4; L++)  // storage for the mips (filled on the GPU by mip3D)
        glTexImage3D(GL_TEXTURE_3D, L, GL_RGBA16F, std::max(1, GX >> L), std::max(1, GY >> L), std::max(1, GZ >> L), 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glGenFramebuffers(1, &g_radFbo);

    std::vector<Vtx> cube;
    static const int CA[4] = {0, 1, 1, 0}, CB[4] = {0, 0, 1, 1};
    for (int f = 0; f < 6; f++) {
        const int* n = FACE_N[f];
        const int* u = FACE_U[f];
        const int* w = FACE_V[f];
        Vtx q[4];
        for (int k = 0; k < 4; k++) {
            Vtx& t = q[k];
            t.x = (n[0] > 0) + u[0] * CA[k] + w[0] * CB[k] - 0.5f;
            t.y = (n[1] > 0) + u[1] * CA[k] + w[1] * CB[k] - 0.5f;
            t.z = (n[2] > 0) + u[2] * CA[k] + w[2] * CB[k] - 0.5f;
            t.r = t.g = t.b = t.a = 255;
            t.nx = (int8_t)(n[0] * 127); t.ny = (int8_t)(n[1] * 127); t.nz = (int8_t)(n[2] * 127); t.pad = 0;
        }
        cube.push_back(q[0]); cube.push_back(q[1]); cube.push_back(q[2]);
        cube.push_back(q[0]); cube.push_back(q[2]); cube.push_back(q[3]);
    }
    glGenVertexArrays(1, &g_cubeVao);
    glGenBuffers(1, &g_cubeVbo);
    glGenBuffers(1, &g_instVbo);
    glBindVertexArray(g_cubeVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_cubeVbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(cube.size() * sizeof(Vtx)), cube.data(), GL_STATIC_DRAW);
    setupVtxAttribs();
    glBindBuffer(GL_ARRAY_BUFFER, g_instVbo);
    setupInstAttribs();

    float quad[12] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
    glGenVertexArrays(1, &g_bbVao);
    glGenBuffers(1, &g_bbQuadVbo);
    glGenBuffers(1, &g_bbInstVbo);
    glBindVertexArray(g_bbVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_bbQuadVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void*)0);
    glBindBuffer(GL_ARRAY_BUFFER, g_bbInstVbo);
    setupInstAttribs();

    glGenVertexArrays(1, &g_waterVao);
    glGenBuffers(1, &g_waterVbo);
    glBindVertexArray(g_waterVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_waterVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (void*)0);

    glGenVertexArrays(1, &g_liqVao);  // poured liquids: position, kind, normal
    glGenBuffers(1, &g_liqVbo);
    glBindVertexArray(g_liqVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_liqVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 28, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 28, (void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 28, (void*)16);

    glGenVertexArrays(1, &g_emptyVao);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

// ---------------------------------------------------------------- world data upload
static inline uint8_t opacity(uint8_t m) {
    if (!m || m == M_GLASS || m == M_LAMP) return 0;
    if (m == M_LEAVES) return 150;
    return 255;
}
static float g_mipTimer = 0;
// Mip chains of the 3D volumes (voxel opacity, bounce light), built on the GPU: one layered draw per
// level (a geometry shader routes instance k to layer k). glGenerateMipmap on these non power of two
// volumes fell back to a software path in the driver (100-1000 ms stalls = the periodic freezes).
static const char* MIP3_VS = R"(
flat out int vInst;
void main(){
  vInst = gl_InstanceID;
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
  gl_Position = vec4(p, 0.0, 1.0);
})";
static const char* MIP3_GS = R"(
layout(triangles) in; layout(triangle_strip, max_vertices = 3) out;
flat in int vInst[]; flat out int gLayer; uniform int uZ0;
void main(){
  for(int i = 0; i < 3; i++){
    gl_Position = gl_in[i].gl_Position;
    gl_Layer = vInst[0] + uZ0; gLayer = vInst[0] + uZ0;
    EmitVertex();
  }
  EndPrimitive();
})";
static const char* MIP3_FS = R"(
layout(location=0) out vec4 o; uniform sampler3D uSrc; uniform int uLevel; uniform ivec3 uSrcMax;
flat in int gLayer;
void main(){
  ivec3 p = ivec3(ivec2(gl_FragCoord.xy) * 2, gLayer * 2);
  vec4 s = vec4(0.0);
  for(int i = 0; i < 8; i++) s += texelFetch(uSrc, min(p + ivec3(i & 1, (i >> 1) & 1, i >> 2), uSrcMax), uLevel);
  o = s * 0.125;
})";
static GLuint linkProgram3(const char* vs, const char* gs, const char* fs);
// rebuilds levels 1..levels of a 3D texture; only the box [x0,x1) x [y0,y1) x [z0,z1) of level 0 changed
static void mip3D(GLuint tex, int W0, int H0, int D0, int levels, int x0, int y0, int z0, int x1, int y1, int z1) {
    static GLuint prog = 0, fbo = 0;
    if (!prog) {
        prog = linkProgram3(MIP3_VS, MIP3_GS, MIP3_FS);
        glGenFramebuffers(1, &fbo);
    }
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glEnable(GL_SCISSOR_TEST);
    glUseProgram(prog);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glBindTexture(GL_TEXTURE_3D, tex);
    glUniform1i(U(prog, "uSrc"), 0);
    glBindVertexArray(g_emptyVao);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    for (int L = 0; L < levels; L++) {
        int sw = std::max(1, W0 >> L), sh = std::max(1, H0 >> L), sd = std::max(1, D0 >> L);
        int w = std::max(1, W0 >> (L + 1)), h = std::max(1, H0 >> (L + 1)), d = std::max(1, D0 >> (L + 1));
        int s = L + 1;
        int rx0 = x0 >> s, ry0 = y0 >> s, rz0 = z0 >> s;
        int rx1 = std::min(w, ((x1 - 1) >> s) + 1), ry1 = std::min(h, ((y1 - 1) >> s) + 1), rz1 = std::min(d, ((z1 - 1) >> s) + 1);
        if (rx1 <= rx0 || ry1 <= ry0 || rz1 <= rz0) continue;
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_BASE_LEVEL, L);  // only the source level is sampled
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, L);
        glFramebufferTexture(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, tex, L + 1);
        glViewport(0, 0, w, h);
        glScissor(rx0, ry0, rx1 - rx0, ry1 - ry0);
        glUniform1i(U(prog, "uLevel"), L);
        glUniform1i(U(prog, "uZ0"), rz0);
        glUniform3i(U(prog, "uSrcMax"), sw - 1, sh - 1, sd - 1);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 3, rz1 - rz0);
    }
    glFramebufferTexture(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, levels);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glEnable(GL_DEPTH_TEST);
    glBindVertexArray(0);
}
// changed region of the voxel volume since the last mip rebuild (voxels)
static int g_mipBox[6] = {1 << 30, 1 << 30, 1 << 30, -1, -1, -1};
static void mipBoxAdd(int cx, int cy, int cz) {
    g_mipBox[0] = std::min(g_mipBox[0], cx * CS); g_mipBox[1] = std::min(g_mipBox[1], cy * CS); g_mipBox[2] = std::min(g_mipBox[2], cz * CS);
    g_mipBox[3] = std::max(g_mipBox[3], cx * CS + CS); g_mipBox[4] = std::max(g_mipBox[4], cy * CS + CS); g_mipBox[5] = std::max(g_mipBox[5], cz * CS + CS);
}
static void voxMipGPU(bool full = false) {
    if (full) mip3D(g_voxTex, WX, WY, WZ, 6, 0, 0, 0, WX, WY, WZ);
    else if (g_mipBox[3] > 0) mip3D(g_voxTex, WX, WY, WZ, 6, g_mipBox[0], g_mipBox[1], g_mipBox[2], g_mipBox[3], g_mipBox[4], g_mipBox[5]);
    g_mipBox[0] = g_mipBox[1] = g_mipBox[2] = 1 << 30;
    g_mipBox[3] = g_mipBox[4] = g_mipBox[5] = -1;
}
static bool g_geoChanged = false;
static bool g_mipDirty = false;
static int g_waterGen = -1;

// average colour / coverage of the 4x4x4 cells of one world chunk
static void updateAlbedoChunk(int cx, int cy, int cz) {
    const int C = CS / 4;
    for (int gz = cz * C; gz < (cz + 1) * C; gz++)
        for (int gy = cy * C; gy < (cy + 1) * C; gy++)
            for (int gx = cx * C; gx < (cx + 1) * C; gx++) {
                int r = 0, g = 0, b = 0, n = 0;
                for (int z = gz * 4; z < gz * 4 + 4; z++)
                    for (int y = gy * 4; y < gy * 4 + 4; y++)
                        for (int x = gx * 4; x < gx * 4 + 4; x++) {
                            int wi = World::idx(x, y, z);
                            uint8_t m = W->mat[wi];
                            if (!m || m == M_GLASS) continue;
                            uint8_t c[3];
                            voxelColor(m, W->shade[wi], c);
                            r += c[0]; g += c[1]; b += c[2];
                            n++;
                        }
                size_t o = (((size_t)gz * GY + gy) * GX + gx) * 4;
                if (n) {
                    g_alb[o] = (uint8_t)(r / n);
                    g_alb[o + 1] = (uint8_t)(g / n);
                    g_alb[o + 2] = (uint8_t)(b / n);
                } else {
                    g_alb[o] = g_alb[o + 1] = g_alb[o + 2] = 0;
                }
                g_alb[o + 3] = (uint8_t)(n * 255 / 64);
            }
    g_albDirty = true;
    g_albChunks.push_back((cz * NCY + cy) * NCX + cx);
}

static void uploadVoxChunk(int ci) {
    static uint8_t buf[CS * CS * CS];
    static uint8_t hb[(CS / 2) * (CS / 2) * (CS / 2)];
    int cx = ci % NCX, cz = (ci / NCX) % NCZ, cy = ci / (NCX * NCZ);
    const uint8_t* ht = W->heat.chunk(ci);
    for (int z = 0; z < CS; z++)
        for (int y = 0; y < CS; y++) {
            const uint8_t* row = &W->mat[World::idx(cx * CS, cy * CS + y, cz * CS + z)];
            int o = (z * CS + y) * CS;
            for (int x = 0; x < CS; x++) buf[o + x] = opacity(row[x]);
        }
    glBindTexture(GL_TEXTURE_3D, g_voxTex);
    glTexSubImage3D(GL_TEXTURE_3D, 0, cx * CS, cy * CS, cz * CS, CS, CS, CS, GL_RED, GL_UNSIGNED_BYTE, buf);
    // heat: the hottest of each 2x2x2 block; chunks that stay cold are not uploaded again
    if (!ht && !g_heatHad[ci]) return;
    const int H = CS / 2;
    bool any = false;
    for (int z = 0; z < H; z++)
        for (int y = 0; y < H; y++)
            for (int x = 0; x < H; x++) {
                uint8_t m = 0;
                if (ht)
                    for (int k = 0; k < 8; k++) m = std::max(m, ht[((z * 2 + (k >> 2)) * CS + y * 2 + ((k >> 1) & 1)) * CS + x * 2 + (k & 1)]);
                hb[(z * H + y) * H + x] = m;
                any |= m != 0;
            }
    if (!any && !g_heatHad[ci]) return;
    g_heatHad[ci] = any;
    glBindTexture(GL_TEXTURE_3D, g_heatTex);
    glTexSubImage3D(GL_TEXTURE_3D, 0, cx * H, cy * H, cz * H, H, H, H, GL_RED, GL_UNSIGNED_BYTE, hb);
    glBindTexture(GL_TEXTURE_3D, g_voxTex);
}
static void uploadVoxTex() {
    int dirtyN = 0;
    for (int i = 0; i < NCHUNK; i++) dirtyN += W->texDirty[i];
    if (!dirtyN) return;
    glBindTexture(GL_TEXTURE_3D, g_voxTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (g_albQueue.size() != (size_t)NCHUNK) g_albQueue.assign(NCHUNK, 0);
    if (dirtyN > NCHUNK / 3) {  // a new level: everything at once (chunk by chunk, no 500 MB staging copy)
        for (int ci = 0; ci < NCHUNK; ci++)
            if (W->texDirty[ci]) {
                uploadVoxChunk(ci);
                updateAlbedoChunk(ci % NCX, ci / (NCX * NCZ), (ci / NCX) % NCZ);
            }
        std::fill(W->texDirty.begin(), W->texDirty.end(), 0);
        voxMipGPU(true);
        return;
    }
    // a few chunks per frame, round robin: a big fire keeps hundreds of chunks dirty (heat changes)
    // and must never make the frame wait for all of them
    int budget = 24;
    static int cursor = 0;
    for (int k = 0; k < NCHUNK && budget > 0; k++) {
        int ci = (cursor + k) % NCHUNK;
        if (!W->texDirty[ci]) continue;
        cursor = ci + 1;
        W->texDirty[ci] = 0;
        budget--;
        uploadVoxChunk(ci);
        g_albQueue[ci] = 1;
    }
    if (g_geoChanged) g_mipDirty = true;  // heat-only changes need no new opacity mips
    g_geoChanged = false;
}
// GI albedo follows the geometry lazily (fire heat makes chunks dirty all the time)
static void updateAlbedoQueue() {
    if (g_albQueue.size() != (size_t)NCHUNK) g_albQueue.assign(NCHUNK, 0);
    static int cursor = 0;
    int budget = 3;
    for (int k = 0; k < NCHUNK && budget > 0; k++) {
        int ci = (cursor + k) % NCHUNK;
        if (!g_albQueue[ci]) continue;
        g_albQueue[ci] = 0;
        updateAlbedoChunk(ci % NCX, ci / (NCX * NCZ), (ci / NCX) % NCZ);
        budget--;
        cursor = ci + 1;
    }
}

static void buildWaterMesh() {
    std::vector<float> v;
    for (int z = 0; z < WZ; z++) {
        int x = 0;
        while (x < WX) {
            uint8_t h = W->waterH[z * WX + x];
            if (!h) { x++; continue; }
            int x0 = x;
            while (x < WX && W->waterH[z * WX + x] == h) x++;
            float y = h - 0.12f;
            float q[6][3] = {{(float)x0, y, (float)z}, {(float)x, y, (float)z + 1}, {(float)x, y, (float)z},
                             {(float)x0, y, (float)z}, {(float)x0, y, (float)z + 1}, {(float)x, y, (float)z + 1}};
            for (auto& p : q) v.insert(v.end(), p, p + 3);
        }
    }
    glBindVertexArray(g_waterVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_waterVbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(v.size() * sizeof(float)), v.empty() ? nullptr : v.data(), GL_STATIC_DRAW);
    g_waterN = (int)v.size() / 3;
}

void rebuildDirtyChunks(int budget) {
    static std::vector<Vtx> verts;
    for (int i = 0; i < NCHUNK && budget > 0; i++) {
        if (!W->dirty[i]) continue;
        verts.clear();
        W->meshChunk(i, verts);
        meshUploadGrouped(g_chunks[i], verts, GL_DYNAMIC_DRAW);
        g_chunkGlass[i] = 0;
        for (auto& vt : verts)
            if (vt.pad == M_GLASS) { g_chunkGlass[i] = 1; break; }
        for (int l = 0; l < 3; l++) {
            g_lod[i].lodOk[l] = false;
            arenaFree(g_lod[i].lod[l]);  // rebuilt when needed
        }
        W->dirty[i] = 0;
        mipBoxAdd(i % NCX, i / (NCX * NCZ), (i / NCX) % NCZ);
        g_worldShadowDirty = true;
        g_nearShadowDirty = true;
        g_geoChanged = true;
        budget--;
    }
    uploadVoxTex();
    updateAlbedoQueue();
    if (g_waterGen != g_levelGen) {
        g_waterGen = g_levelGen;
        buildWaterMesh();
    }
    if (liquidTakeChanged()) {
        static std::vector<float> lv;
        liquidMesh(lv);
        glBindVertexArray(g_liqVao);
        glBindBuffer(GL_ARRAY_BUFFER, g_liqVbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(lv.size() * sizeof(float)), lv.empty() ? nullptr : lv.data(), GL_DYNAMIC_DRAW);
        g_liqN = (int)lv.size() / 7;
    }
}

static void updateBodyMeshes() {
    for (size_t i = 0; i + 1 < g_glGarbage.size(); i += 2) {
        GLuint vao = g_glGarbage[i], vbo = g_glGarbage[i + 1];
        glDeleteVertexArrays(1, &vao);
        meshForget(vbo);
        glDeleteBuffers(1, &vbo);
    }
    g_glGarbage.clear();
    static std::vector<Vtx> verts;
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead || !b.meshDirty) continue;
        verts.clear();
        auto g = [&b](int x, int y, int z) -> uint16_t {
            if ((unsigned)x >= (unsigned)b.sx || (unsigned)y >= (unsigned)b.sy || (unsigned)z >= (unsigned)b.sz) return 0;
            int i = b.li(x, y, z);
            return b.mat[i] ? (uint16_t)(b.mat[i] | (b.shade[i] << 8)) : 0;
        };
        meshRegion(0, 0, 0, b.sx, b.sy, b.sz, g, verts);
        GLuint vao = b.vao, vbo = b.vbo;
        meshUpload(vao, vbo, b.nverts, verts, GL_STATIC_DRAW);
        b.vao = vao;
        b.vbo = vbo;
        b.meshDirty = false;
    }
}

// ---------------------------------------------------------------- lights
struct LightC {
    V3 p, col, dir;
    float radius, cosCut, score;
};
static std::vector<LightC> g_lights;
static std::vector<int> g_lampVox;  // world index of each static lamp's voxel (-1 none)
static int g_lampGen = -1;

static void gatherLights(V3 eye) {
    g_lights.clear();
    if (g_lampGen != g_levelGen) {
        g_lampGen = g_levelGen;
        g_lampVox.assign(W->lamps.size(), -1);
        for (size_t i = 0; i < W->lamps.size(); i++) {
            const LampDef& l = W->lamps[i];
            for (int dy = -1; dy <= 4 && g_lampVox[i] < 0; dy++)
                for (int dz = -2; dz <= 2 && g_lampVox[i] < 0; dz++)
                    for (int dx = -2; dx <= 2; dx++)
                        if (W->get(l.x + dx, l.y + dy, l.z + dz) == M_LAMP) {
                            g_lampVox[i] = World::idx(l.x + dx, l.y + dy, l.z + dz);
                            break;
                        }
        }
    }
    auto add = [&](V3 p, V3 col, float radius, V3 dir = V3(), float cosCut = -2.f) {
        LightC l{p, col, dir, radius, cosCut, 0};
        float d = length(p - eye);
        if (d > radius + 300.f) return;
        l.score = (col.x + col.y + col.z) * radius / (d + 15.f);
        g_lights.push_back(l);
    };
    float lampI = 1.2f + 1.3f * E.night;
    for (size_t i = 0; i < W->lamps.size(); i++) {
        if (g_lampVox[i] < 0 || W->mat[g_lampVox[i]] != M_LAMP) continue;
        const LampDef& l = W->lamps[i];
        add(V3(l.x + .5f, l.y + .5f, l.z + .5f), V3(l.r, l.g, l.b) * lampI, l.radius);
    }
    for (auto& bp : g_bodies) {
        Body& b = *bp;
        if (b.dead || !b.lampCount) continue;
        const Vehicle* veh = nullptr;
        for (auto& v : g_vehicles)
            if (v.bodyId == b.id && !v.dead) veh = &v;
        V3 p = b.toWorld(b.lampLocal);
        if (!veh) {
            add(p - V3(0, 1.2f, 0), V3(1.f, 0.85f, 0.6f) * lampI, 46.f);
        } else if (veh->type == VT_PLANE) {
            if (E.night > 0.3f || veh->driven) add(p, V3(1.f, 0.95f, 0.9f) * 1.5f, 40.f);
        } else if (veh->driven || E.night > 0.5f) {
            V3 fwd = b.R * V3(0, 0, 1), down = b.R * V3(0, -1, 0);
            add(p + fwd * 1.5f, V3(1.f, 0.95f, 0.85f) * 5.f, 130.f, normalize(fwd + down * 0.12f), 0.86f);
        }
    }
    static V3 fp[16];
    static float fs[16];
    int nf = fireLights(fp, fs, 12);
    nf += liquidLights(fp + nf, fs + nf, 16 - nf);
    float tms = GetTickCount() * 0.001f;
    for (int i = 0; i < nf; i++) {
        // each blaze flickers on its own (two incommensurate waves + phase from its position)
        float ph = fp[i].x * 0.37f + fp[i].z * 0.21f;
        float flick = 0.8f + 0.12f * std::sin(tms * 17.f + ph) + 0.08f * std::sin(tms * 31.f + ph * 2.3f);
        V3 jitter(std::sin(tms * 7.f + ph) * 0.6f, std::sin(tms * 9.f + ph) * 0.4f, std::cos(tms * 8.f + ph) * 0.6f);
        add(fp[i] + jitter, V3(1.f, 0.45f, 0.13f) * (fs[i] * 2.6f * flick), 30.f + fs[i] * 14.f);
    }
    if (g_flash > 0.01f) add(g_flashPos, V3(1.f, 0.6f, 0.25f) * (g_flash * 9.f), 95.f);
    for (auto& d : W->devices)
        if (d.type == DEV_LAMP && d.on) add(deviceCenter(d) - V3((float)d.sx, (float)d.sy, (float)d.sz) * 1.2f, V3(1.f, 0.85f, 0.55f) * 2.2f, 40.f);
    std::sort(g_lights.begin(), g_lights.end(), [](const LightC& a, const LightC& b) { return a.score > b.score; });
    if (g_lights.size() > (size_t)MAXL) g_lights.resize(MAXL);
}

// ---------------------------------------------------------------- instances
static Inst makeInst(V3 p, float s, const Quat& q, uint8_t r, uint8_t g, uint8_t b, uint8_t e) {
    Inst in;
    in.x = p.x; in.y = p.y; in.z = p.z; in.s = s;
    in.qx = q.x; in.qy = q.y; in.qz = q.z; in.qw = q.w;
    in.r = r; in.g = g; in.b = b; in.e = e;
    return in;
}
static void pushInst(V3 p, float s, const Quat& q, uint8_t r, uint8_t g, uint8_t b, bool emissive) {
    g_inst.push_back(makeInst(p, s, q, r, g, b, emissive ? 255 : 0));
}
static Inst makeBB(V3 p, float radius, float alpha, float rot, float seed, uint8_t r, uint8_t g, uint8_t b) {
    Inst in = makeInst(p, radius, Quat(), r, g, b, 0);
    in.qx = alpha;
    in.qy = rot;
    in.qz = seed;
    return in;
}

static void enemyCube(V3 p, float s, const Quat& q, uint8_t r, uint8_t g, uint8_t b, bool glow) { pushInst(p, s, q, r, g, b, glow); }
static void buildInstances(V3 eye) {
    g_inst.clear();
    g_smokeInst.clear();
    g_fireInst.clear();
    Quat id;
    enemiesDraw(enemyCube);
    for (auto& d : g_debris) {
        uint8_t c[3];
        voxelColor(d.m, d.s, c);
        pushInst(d.p, 1.0f, d.q, c[0], c[1], c[2], d.m == M_LAMP);
    }
    for (size_t i = 0; i < g_effects.size(); i++) {
        const Effect& e = g_effects[i];
        float age = e.maxLife - e.life;
        float rot = (float)(i * 2.399) + age * 0.3f;
        float seed = (float)((i * 7919) % 1000) / 1000.f;
        if (e.type == 1) {
            float a = 0.6f * std::min(1.f, age * 5.f) * std::min(1.f, e.life / (e.maxLife * 0.6f));
            g_smokeInst.push_back(makeBB(e.p, e.size * 1.15f, a, rot, seed, e.r, e.g, e.b));
        } else if (e.type == 2) {
            float a = std::min(1.f, e.life / (e.maxLife * 0.7f));
            g_fireInst.push_back(makeBB(e.p, e.size * 0.95f, a, rot, seed, e.r, e.g, e.b));
        } else if (e.type == 4) {
            pushInst(e.p, e.size, id, e.r, e.g, e.b, false);
        } else {
            float fade = std::min(1.f, e.life / std::min(0.5f, e.maxLife * 0.5f));
            pushInst(e.p, e.size * fade, id, e.r, e.g, e.b, true);
        }
    }
    // smoke budget: drop puffs that are tiny on screen, keep at most the 1600 nearest
    {
        size_t k = 0;
        for (size_t i = 0; i < g_smokeInst.size(); i++) {
            const Inst& q = g_smokeInst[i];
            float d2 = (q.x - eye.x) * (q.x - eye.x) + (q.y - eye.y) * (q.y - eye.y) + (q.z - eye.z) * (q.z - eye.z);
            if (q.s * q.s * 2500.f < d2) continue;  // < ~1/50 of the distance: a few pixels
            g_smokeInst[k++] = q;
        }
        g_smokeInst.resize(k);
        const size_t CAP = 1600;
        if (g_smokeInst.size() > CAP) {
            std::nth_element(g_smokeInst.begin(), g_smokeInst.begin() + CAP, g_smokeInst.end(), [&eye](const Inst& a, const Inst& b) {
                float da = (a.x - eye.x) * (a.x - eye.x) + (a.y - eye.y) * (a.y - eye.y) + (a.z - eye.z) * (a.z - eye.z);
                float db = (b.x - eye.x) * (b.x - eye.x) + (b.y - eye.y) * (b.y - eye.y) + (b.z - eye.z) * (b.z - eye.z);
                return da < db;
            });
            g_smokeInst.resize(CAP);
        }
    }
    std::sort(g_smokeInst.begin(), g_smokeInst.end(), [&eye](const Inst& a, const Inst& b) {
        float da = (a.x - eye.x) * (a.x - eye.x) + (a.y - eye.y) * (a.y - eye.y) + (a.z - eye.z) * (a.z - eye.z);
        float db = (b.x - eye.x) * (b.x - eye.x) + (b.y - eye.y) * (b.y - eye.y) + (b.z - eye.z) * (b.z - eye.z);
        return da > db;
    });
    for (auto& pr : g_projs) {
        if (pr.type == 6) continue;  // air-strike marker is only smoke
        if (pr.type == 7) {  // bullet tracer: a short glowing streak along the flight path
            V3 d = normalize(pr.v);
            float len = std::min(9.f, length(pr.v) * 0.006f);
            uint8_t r = 255, g = pr.kind == 3 ? 255 : 220, bl = pr.kind == 3 ? 255 : 120;
            for (int k = 0; k < 4; k++) pushInst(pr.p - d * (len * k / 4.f), 0.22f, id, r, g, bl, true);
            continue;
        }
        if (pr.type == 0 || pr.type == 4 || pr.type == 5) {
            V3 d = normalize(pr.v);
            pushInst(pr.p, 1.4f, id, 90, 95, 100, false);
            pushInst(pr.p - d * 1.2f, 1.2f, id, 90, 95, 100, false);
            pushInst(pr.p - d * 2.2f, 0.9f, id, 255, 190, 80, true);
        } else {
            bool blink = std::fmod(pr.fuse, 0.4f) < 0.2f;
            pushInst(pr.p, 1.8f, id, 70, 70, 75, false);
            pushInst(pr.p + V3(0, 1.1f, 0), 0.7f, id, 255, blink ? 40 : 90, 30, blink);
        }
    }
    float t = GetTickCount() / 1000.f;
    // circuits: powered wires glow, then levers, buttons and lamps
    {
        size_t n = std::min<size_t>(g_poweredCells.size(), 5000);
        for (size_t k = 0; k < n; k++) {
            int i = (int)g_poweredCells[k];
            int x = i % WX, z = (i / WX) % WZ, y = i / (WX * WZ);
            pushInst(V3(x + 0.5f, y + 0.5f, z + 0.5f), 1.06f, id, 255, 70, 30, true);
        }
        for (auto& d : W->devices) {
            V3 c = deviceCenter(d), sdir((float)d.sx, (float)d.sy, (float)d.sz), out = sdir * -1.f;
            V3 tang = std::fabs(sdir.y) > 0.5f ? V3(1, 0, 0) : V3(0, 1, 0);
            if (d.type == DEV_LAMP) {
                pushInst(c + sdir * 0.3f, 1.2f, id, 70, 70, 74, false);
                if (d.on) pushInst(c - sdir * 0.15f, 1.0f, id, 255, 225, 150, true);
                else pushInst(c - sdir * 0.15f, 1.0f, id, 150, 150, 140, false);
                continue;
            }
            pushInst(c + sdir * 0.35f, 0.9f, id, 80, 80, 86, false);  // mounting plate
            pushInst(c + sdir * 0.35f + tang * 0.45f, 0.9f, id, 80, 80, 86, false);
            pushInst(c + sdir * 0.35f - tang * 0.45f, 0.9f, id, 80, 80, 86, false);
            if (d.type == DEV_LEVER) {
                V3 hd = normalize(out + tang * (d.on ? 0.9f : -0.9f));
                for (int k = 1; k <= 3; k++) pushInst(c + sdir * 0.2f + hd * (0.45f * k), 0.38f, id, 60, 60, 64, false);
                pushInst(c + sdir * 0.2f + hd * 1.6f, 0.6f, id, d.on ? 60 : 220, d.on ? 230 : 50, 50, d.on);
            } else {
                bool on = d.timer > 0;
                pushInst(c + out * (on ? 0.05f : 0.35f), 0.75f, id, 230, 40, 30, on);
            }
        }
    }
    for (auto& ch : g_charges) {
        pushInst(ch.p, 1.6f, id, 150, 40, 35, false);
        bool blink = ch.armed || std::fmod(t, 0.8f) < 0.15f;
        pushInst(ch.p + V3(0, 0.9f, 0), 0.5f, id, blink ? 255 : 60, blink ? 30 : 10, 20, blink);
    }
    // ropes as a chain of small lit blocks (casting shadows), joints as metal pins
    for (auto& j : g_joints) {
        if (j.dead) continue;
        Body* a = findBody(j.a);
        if (!a) continue;
        Body* b = j.b ? findBody(j.b) : nullptr;
        V3 pa = a->toWorld(j.la), pb = b ? b->toWorld(j.lb) : j.lb;
        if (j.type == J_ROPE) {
            float d = length(pb - pa);
            float sag = d < j.len ? std::sqrt(std::max(0.f, j.len * j.len - d * d)) * 0.5f : 0.f;
            int n = std::max(2, std::min(80, (int)(std::max(d, j.len) / 0.55f)));
            for (int k = 0; k <= n; k++) {
                float t = k / (float)n;
                V3 p = pa + (pb - pa) * t - V3(0, sag * 4.f * t * (1.f - t), 0);
                pushInst(p, 0.5f, id, 150, 112, 66, false);
            }
        } else {
            pushInst(pa, 0.6f, id, 170, 172, 178, false);
        }
    }
    // vehicle wheels (a ring of rubber blocks around a steel hub) and plane propellers
    for (auto& v : g_vehicles) {
        Body* b = v.dead ? nullptr : findBody(v.bodyId);
        if (!b) continue;
        float rr = v.wheelR * 0.74f;
        if (!v.hideWheels)
            for (int w = 0; w < v.nWheels; w++) {
                Quat q = vehicleWheelQuat(v, w);
                M3 R = qToM3(q);
                V3 c = v.wheelPos[w];
                V3 ax = R * V3(1, 0, 0);
                for (int k = 0; k < 14; k++) {  // tyre with tread
                    float a = k * 0.4488f;
                    pushInst(c + R * V3(0, std::cos(a) * rr, std::sin(a) * rr), rr * 0.6f, q, (k & 1) ? 26 : 34, (k & 1) ? 26 : 34, (k & 1) ? 28 : 36, false);
                }
                for (int k = 0; k < 6; k++) {  // alloy rim spokes
                    float a = k * 1.0472f;
                    pushInst(c + ax * (rr * 0.12f) + R * V3(0, std::cos(a) * rr * 0.45f, std::sin(a) * rr * 0.45f), rr * 0.32f, q, 175, 178, 185, false);
                }
                pushInst(c + ax * (rr * 0.15f), rr * 0.4f, q, 120, 122, 128, false);
            }
        if (!v.turret.empty()) {  // tank turret and gun, turned to where the driver looks
            Quat qy{std::cos(v.turretYaw * 0.5f), 0, std::sin(v.turretYaw * 0.5f), 0};
            Quat qt = qMul(b->q, qy);
            Quat qg = qMul(qt, Quat{std::cos(-v.gunPitch * 0.5f), std::sin(-v.gunPitch * 0.5f), 0, 0});
            for (const VoxRec& r : v.turret) {
                bool barrel = r.z >= 8;
                uint8_t c[3];
                voxelColor(r.m, r.s, c);
                pushInst(turretWorld(v, *b, V3(r.x + 0.5f, r.y + 0.5f, r.z + 0.5f), barrel), 1.0f, barrel ? qg : qt, c[0], c[1], c[2], false);
            }
        }
        if (v.type == VT_PLANE) {
            V3 hub = b->toWorld(vehLocal(v, *b, v.propLocal));
            V3 fwd = b->R * V3(0, 0, 1);
            Quat qs{std::cos(v.propSpin * 0.5f), 0, 0, std::sin(v.propSpin * 0.5f)};
            Quat q = qMul(b->q, qs);
            M3 R = qToM3(q);
            pushInst(hub, 1.4f, q, 60, 60, 65, false);
            for (int blade = 0; blade < 2; blade++)
                for (int k = 1; k <= 7; k++) {
                    float s = (blade ? -1.f : 1.f) * k * 1.0f;
                    pushInst(hub + fwd * 0.3f + R * V3(0, s, 0), v.engine > 0.3f ? 0.6f : 0.8f, q, 40, 40, 44, false);
                }
        } else if (v.type == VT_HELI) {
            // main rotor (4 blades) around the body's up axis, tail rotor on the boom
            V3 hub = b->toWorld(vehLocal(v, *b, v.propLocal));
            Quat qs{std::cos(v.propSpin * 0.5f), 0, std::sin(v.propSpin * 0.5f), 0};
            Quat q = qMul(b->q, qs);
            M3 R = qToM3(q);
            pushInst(hub, 1.5f, q, 50, 50, 55, false);
            for (int blade = 0; blade < 4; blade++) {
                V3 dir = blade == 0 ? V3(1, 0, 0) : blade == 1 ? V3(-1, 0, 0) : blade == 2 ? V3(0, 0, 1) : V3(0, 0, -1);
                for (int k = 1; k <= 20; k++) pushInst(hub + R * (dir * (k * 1.1f)), 0.75f, q, 38, 38, 42, false);
            }
            V3 tail = b->toWorld(vehLocal(v, *b, v.propLocal) + V3(0.5f, -5.f, -23.f));
            Quat qt{std::cos(v.propSpin * 1.5f), std::sin(v.propSpin * 1.5f), 0, 0};
            Quat q2 = qMul(b->q, qt);
            M3 R2 = qToM3(q2);
            for (int k = -3; k <= 3; k++) pushInst(tail + R2 * V3(0, k * 0.9f, 0), 0.6f, q2, 40, 40, 44, false);
        } else if (v.type == VT_BOAT) {
            V3 hub = b->toWorld(vehLocal(v, *b, v.propLocal));
            Quat qs{std::cos(v.propSpin * 0.5f), 0, 0, std::sin(v.propSpin * 0.5f)};
            Quat q = qMul(b->q, qs);
            M3 R = qToM3(q);
            for (int k = -2; k <= 2; k++) pushInst(hub + R * V3(0, k * 0.6f, 0), 0.5f, q, 150, 150, 155, false);
        }
    }
}

// first-person tool model built from small cubes, oriented with the camera
static void buildViewModel(V3 eye, float yaw, float pitch) {
    g_vmInst.clear();
    Quat qy{std::cos(-yaw * 0.5f), 0, std::sin(-yaw * 0.5f), 0};
    Quat qp{std::cos(pitch * 0.5f), std::sin(pitch * 0.5f), 0, 0};
    Quat q = qMul(qy, qp);
    M3 R = qToM3(q);
    float t = GetTickCount() / 1000.f;
    float bob = std::sqrt(P.v.x * P.v.x + P.v.z * P.v.z) > 5.f && P.ground ? std::sin(t * 9.f) * 0.05f : 0.f;
    V3 origin(1.35f, -1.25f + bob, -3.2f + g_toolKick * 0.45f + std::max(0.f, g_throwCharge) * 0.7f);
    const float k = 0.75f;
    auto cube = [&](float x, float y, float z, float s, uint8_t r, uint8_t g, uint8_t b, bool e = false) {
        V3 local = origin + V3(x, y, z) * k;
        g_vmInst.push_back(makeInst(eye + R * local, s * k, q, r, g, b, e ? 255 : 0));
    };
    if (g_handId) {
        cube(-0.2f, 0.f, 0.f, 0.45f, 220, 175, 140);
        return;
    }
    // fine voxel models: V fills the surface of a box given in model voxels (x right, y up,
    // -z forward), each model voxel is VS units
    const float VS = 0.075f;
    auto V = [&](int x0, int y0, int z0, int x1, int y1, int z1, uint8_t r, uint8_t g, uint8_t b, bool e = false) {
        for (int y = y0; y <= y1; y++)
            for (int z = z0; z <= z1; z++)
                for (int x = x0; x <= x1; x++) {
                    bool surf = x == x0 || x == x1 || y == y0 || y == y1 || z == z0 || z == z1;
                    if (!surf) continue;
                    uint8_t j = (uint8_t)(hash3(x * 7 + 3, y * 5 + 1, z * 3) % 10);
                    cube(x * VS, y * VS, z * VS, VS * 1.02f, (uint8_t)std::min(255, r + j), (uint8_t)std::min(255, g + j), (uint8_t)std::min(255, b + j), e);
                }
    };
    const uint8_t GM = 38, GMB = 44;  // gun metal
    bool charging = g_throwCharge >= 0.f;
    switch (curTool()) {
        case T_HAMMER:
            V(0, -12, 0, 1, 6, 1, 125, 88, 52);
            V(0, -12, 0, 1, -9, 1, 40, 40, 42);  // grip tape
            V(-1, 6, -5, 2, 9, 4, 140, 145, 155);
            V(-1, 6, -6, 2, 9, -6, 110, 112, 120);
            break;
        case T_RIFLE:
            V(0, -3, 5, 1, 1, 13, 120, 82, 48);         // stock
            V(0, -1, -6, 1, 2, 5, GM, GM, GMB);         // receiver
            V(0, -4, 1, 1, -1, 3, 60, 42, 28);          // grip
            V(0, -7, -4, 1, -2, -1, GM, GM, GMB);       // magazine
            V(0, -1, -15, 1, 1, -7, 115, 80, 46);       // handguard
            V(0, 0, -24, 0, 0, -15, 30, 30, 34);        // barrel
            V(0, 2, -4, 1, 3, 2, 30, 30, 34);           // sight rail
            V(0, 4, -3, 1, 4, -2, 30, 30, 34);
            break;
        case T_SHOTGUN:
            V(0, -3, 4, 1, 1, 13, 130, 88, 50);
            V(0, -1, -5, 1, 1, 4, GM, GM, GMB);
            V(-1, 0, -22, 0, 1, -5, 34, 34, 38);        // twin barrels
            V(1, 0, -22, 2, 1, -5, 34, 34, 38);
            V(-1, -2, -15, 2, -1, -8, 130, 88, 50);     // pump
            V(0, -4, 1, 1, -1, 2, 60, 42, 28);
            break;
        case T_SMG:
            V(0, -1, -7, 1, 2, 4, GM, GM, GMB);
            V(0, 0, -11, 0, 0, -8, 30, 30, 34);
            V(0, -8, -5, 1, -2, -3, GM, GM, GMB);       // long magazine
            V(0, -5, 1, 1, -1, 2, 50, 50, 54);          // grip
            V(0, 0, 5, 1, 0, 9, 60, 60, 64);            // wire stock
            V(0, -2, 9, 1, 0, 9, 60, 60, 64);
            V(0, 3, -2, 1, 3, 1, 30, 30, 34);
            break;
        case T_SNIPER:
            V(0, -3, 4, 1, 1, 14, 70, 85, 60);          // olive stock
            V(0, -1, -6, 1, 1, 4, GM, GM, GMB);
            V(0, 0, -34, 0, 0, -7, 30, 30, 34);         // long barrel
            V(-1, -1, -36, 1, 1, -34, 30, 30, 34);      // muzzle brake
            V(0, 3, -6, 1, 4, 3, 25, 25, 28);           // scope
            V(-1, 2, -8, 2, 5, -7, 25, 25, 28);
            V(0, 3, -9, 1, 4, -9, 120, 180, 255, true); // lens glint
            V(0, -4, -2, 1, -2, 0, GM, GM, GMB);
            V(0, -4, 1, 1, -1, 2, 50, 40, 30);
            break;
        case T_GRENADE:
            V(-1, -1, -14, 2, 2, -3, 70, 80, 55);       // fat barrel
            V(-2, -3, -3, 3, 3, 2, GM, GM, GMB);        // drum
            V(0, -5, 3, 1, -1, 4, 50, 50, 54);
            V(0, -2, 4, 1, 1, 11, 70, 80, 55);
            V(0, 0, -15, 1, 1, -15, 20, 20, 20);
            break;
        case T_RAILGUN: {
            bool hot = g_cooldown > 0.8f;
            V(-1, -2, -4, 2, 2, 6, 200, 205, 215);
            V(-1, 1, -24, -1, 2, -4, 160, 165, 175);     // rails
            V(2, 1, -24, 2, 2, -4, 160, 165, 175);
            V(-1, -2, -24, -1, -1, -4, 160, 165, 175);
            V(2, -2, -24, 2, -1, -4, 160, 165, 175);
            for (int c = -21; c <= -6; c += 5) V(-1, -2, c, 2, 2, c, 60, 170, 255, true);  // coils
            V(0, 0, -20, 1, 0, -6, 120, 220, 255, hot);  // charge core
            V(0, -5, 2, 1, -2, 3, 40, 40, 44);
            break;
        }
        case T_ROCKET:
            V(-2, -1, -18, 2, 3, 12, 70, 92, 58);       // launch tube
            V(-1, 0, -19, 1, 2, -19, 30, 30, 30);
            V(-1, 0, -21, 1, 2, -20, 200, 60, 40);      // rocket tip
            V(-2, 4, -4, -1, 5, 0, 30, 30, 34);         // sight
            V(0, -5, -2, 1, -2, 0, 50, 50, 54);
            break;
        case T_BOMB:
            V(-1, -2, -1, 1, 4, 1, 80, 82, 88);          // pipe
            V(-2, 4, -2, 2, 5, 2, 120, 122, 130);        // caps
            V(-2, -3, -2, 2, -2, 2, 120, 122, 130);
            V(0, 6, 0, 0, 8, 0, 255, 120, 40, true);     // fuse
            break;
        case T_MOLOTOV:
            V(-2, -4, -2, 2, 3, 2, 120, 160, 90);        // bottle
            V(-1, 4, -1, 1, 7, 1, 120, 160, 90);
            V(-1, 8, -1, 1, 10, 1, 200, 190, 170, charging);  // rag (lit while winding up)
            if (charging) cube(0, 11 * VS, 0, VS * 2.2f, 255, 150, 40, true);
            break;
        case T_JERRYCAN:
            V(-3, -5, -2, 3, 3, 2, 170, 30, 25);          // red can
            V(-2, 3, -1, 2, 4, 1, 60, 60, 60);            // handle
            V(2, 4, 0, 3, 6, 1, 90, 90, 90);              // spout
            break;
        case T_BUCKET:
            V(-3, -4, -3, 3, 2, 3, 120, 130, 140);        // pail
            V(-2, 1, -2, 2, 2, 2, 60, 110, 170, g_bucketLiters > 0.1f);  // water inside
            V(-3, 3, 0, 3, 3, 0, 60, 60, 60);             // handle
            break;
        case T_LEVER:
            V(-3, -3, -2, 3, -1, 2, 120, 120, 125);
            V(0, -1, 0, 0, 5, 0, 150, 100, 60);
            V(-1, 5, -1, 1, 6, 1, 200, 40, 30);
            break;
        case T_BUTTON:
            V(-3, -3, -2, 3, 0, 2, 120, 120, 125);
            V(-1, 0, -1, 1, 1, 1, 200, 40, 30);
            break;
        case T_LAMP:
            V(-2, -3, -2, 2, 0, 2, 90, 90, 95);
            V(-2, 0, -2, 2, 3, 2, 255, 220, 140, true);
            break;
        case T_WIRE:
        case T_CIRCUIT:
            V(-3, -3, -1, 3, 1, 2, 70, 74, 80);           // wire spool
            V(-1, -2, -2, 1, 0, -2, 170, 62, 40);
            V(-3, 2, 0, -2, 6, 1, 170, 62, 40, !g_poweredCells.empty());  // wire end
            V(2, 2, 0, 3, 4, 1, 230, 200, 60);
            break;
        case T_MODTOOL:
            V(-2, -4, -1, 2, 2, 2, 60, 50, 90);
            V(-1, 3, 0, 1, 7, 1, 140, 90, 220, true);     // glowing crystal
            break;
        case T_AIRSTRIKE:
            V(-2, -4, -1, 2, 3, 2, 60, 70, 55);           // radio
            V(1, 4, 0, 1, 12, 0, 30, 30, 30);             // antenna
            V(-1, 1, -2, 0, 2, -2, 255, 40, 30, std::fmod(t, 1.f) < 0.5f);
            V(-1, -2, -2, 1, -1, -2, 120, 200, 120, true);
            break;
        case T_C4:
            V(-3, -2, -2, 3, 2, 2, 150, 140, 110);
            V(-3, 3, -1, 3, 3, 1, 40, 40, 40);
            V(1, 3, -2, 2, 4, -1, 255, 40, 20, std::fmod(t, 0.8f) < 0.2f);
            V(-2, -1, -3, -2, 1, -3, 200, 40, 40);
            V(0, -1, -3, 0, 1, -3, 40, 90, 200);
            break;
        case T_TORCH:
            V(-1, -6, 0, 1, 2, 2, 190, 160, 50);          // gas bottle
            V(0, 3, -1, 0, 3, -8, 150, 150, 155);         // nozzle
            V(0, 3, -9, 0, 3, -9, 120, 180, 255, g_lmb && g_toolFuel > 0);
            break;
        case T_LASER:
            V(-1, -1, -14, 1, 1, 4, 200, 200, 210);
            V(-2, -2, -4, 2, 2, 2, 150, 150, 160);
            V(0, 0, -15, 0, 0, -15, 255, 40, 30, true);
            V(0, -5, 2, 1, -2, 3, 40, 40, 44);
            break;
        case T_FLAME:
            V(-2, -4, 2, 2, 2, 7, 170, 40, 30);           // tank
            V(0, 0, -16, 0, 0, 1, 90, 90, 95);            // wand
            V(-1, -1, -18, 1, 1, -16, 70, 70, 75);
            V(0, 0, -19, 0, 0, -19, 255, 150, 50, g_lmb && g_toolFuel > 0);
            break;
        case T_EXTING:
            V(-2, -6, -1, 2, 4, 3, 200, 30, 30);
            V(-1, 5, 0, 1, 6, 2, 50, 50, 50);
            V(0, 6, -4, 0, 6, -1, 40, 40, 40);
            break;
        case T_GRAB:
            V(-1, -1, -14, 1, 1, 2, 60, 110, 160);
            V(-2, -2, -16, 2, 2, -15, 80, 130, 180);
            V(0, 0, -17, 0, 0, -17, 90, 200, 255, g_grabId != 0);
            V(0, -5, 0, 1, -2, 1, 40, 40, 44);
            break;
        case T_IMPULSE:
            for (int i = 0; i < 4; i++) V(-3 + i / 2, -3 + i / 2, -4 * i - 4, 3 - i / 2, 3 - i / 2, -4 * i - 1, 90, 90, 110);
            V(-1, -1, -18, 1, 1, -17, 160, 220, 255, g_cooldown > 0.6f);
            break;
        case T_PLANK:
            V(-1, -1, -18, 1, 1, 0, g_plankMat == 0 ? 160 : 120, g_plankMat == 0 ? 115 : 125, g_plankMat == 0 ? 70 : 135);
            break;
        case T_ROPE:
            for (int i = 0; i < 14; i++) cube(std::cos(i * 0.45f) * 0.3f, std::sin(i * 0.45f) * 0.3f, 0, 0.12f, 150, 120, 70);
            break;
        case T_SPAWN:
            V(-3, -3, -3, 3, 3, 3, 160, 115, 70);
            V(-1, -1, -4, 1, 1, -4, 90, 200, 255, true);
            break;
    }
}

// ---------------------------------------------------------------- text
// Pixel font: classic 5x7 glyphs (one byte per column, bit 0 = top row), drawn as square
// "pixels" so the whole UI has a crisp retro look at any resolution.
static const uint8_t FONT5X7[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x5F, 0x00, 0x00},
    {0x00, 0x07, 0x00, 0x07, 0x00},
    {0x14, 0x7F, 0x14, 0x7F, 0x14},
    {0x24, 0x2A, 0x7F, 0x2A, 0x12},
    {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x56, 0x20, 0x50},
    {0x00, 0x05, 0x03, 0x00, 0x00},
    {0x00, 0x1C, 0x22, 0x41, 0x00},
    {0x00, 0x41, 0x22, 0x1C, 0x00},
    {0x14, 0x08, 0x3E, 0x08, 0x14},
    {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00},
    {0x08, 0x08, 0x08, 0x08, 0x08},
    {0x00, 0x60, 0x60, 0x00, 0x00},
    {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3E, 0x51, 0x49, 0x45, 0x3E},
    {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46},
    {0x21, 0x41, 0x45, 0x4B, 0x31},
    {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3C, 0x4A, 0x49, 0x49, 0x30},
    {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36},
    {0x06, 0x49, 0x49, 0x29, 0x1E},
    {0x00, 0x36, 0x36, 0x00, 0x00},
    {0x00, 0x56, 0x36, 0x00, 0x00},
    {0x08, 0x14, 0x22, 0x41, 0x00},
    {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08},
    {0x02, 0x01, 0x51, 0x09, 0x06},
    {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E},
    {0x7F, 0x49, 0x49, 0x49, 0x36},
    {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C},
    {0x7F, 0x49, 0x49, 0x49, 0x41},
    {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A},
    {0x7F, 0x08, 0x08, 0x08, 0x7F},
    {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01},
    {0x7F, 0x08, 0x14, 0x22, 0x41},
    {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    {0x7F, 0x04, 0x08, 0x10, 0x7F},
    {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06},
    {0x3E, 0x41, 0x51, 0x21, 0x5E},
    {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7F, 0x01, 0x01},
    {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F},
    {0x3F, 0x40, 0x38, 0x40, 0x3F},
    {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07},
    {0x61, 0x51, 0x49, 0x45, 0x43},
    {0x00, 0x7F, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20},
    {0x00, 0x41, 0x41, 0x7F, 0x00},
    {0x04, 0x02, 0x01, 0x02, 0x04},
    {0x40, 0x40, 0x40, 0x40, 0x40},
    {0x00, 0x01, 0x02, 0x04, 0x00},
    {0x20, 0x54, 0x54, 0x54, 0x78},
    {0x7F, 0x48, 0x44, 0x44, 0x38},
    {0x38, 0x44, 0x44, 0x44, 0x20},
    {0x38, 0x44, 0x44, 0x48, 0x7F},
    {0x38, 0x54, 0x54, 0x54, 0x18},
    {0x08, 0x7E, 0x09, 0x01, 0x02},
    {0x0C, 0x52, 0x52, 0x52, 0x3E},
    {0x7F, 0x08, 0x04, 0x04, 0x78},
    {0x00, 0x44, 0x7D, 0x40, 0x00},
    {0x20, 0x40, 0x44, 0x3D, 0x00},
    {0x7F, 0x10, 0x28, 0x44, 0x00},
    {0x00, 0x41, 0x7F, 0x40, 0x00},
    {0x7C, 0x04, 0x18, 0x04, 0x78},
    {0x7C, 0x08, 0x04, 0x04, 0x78},
    {0x38, 0x44, 0x44, 0x44, 0x38},
    {0x7C, 0x14, 0x14, 0x14, 0x08},
    {0x08, 0x14, 0x14, 0x18, 0x7C},
    {0x7C, 0x08, 0x04, 0x04, 0x08},
    {0x48, 0x54, 0x54, 0x54, 0x20},
    {0x04, 0x3F, 0x44, 0x40, 0x20},
    {0x3C, 0x40, 0x40, 0x20, 0x7C},
    {0x1C, 0x20, 0x40, 0x20, 0x1C},
    {0x3C, 0x40, 0x30, 0x40, 0x3C},
    {0x44, 0x28, 0x10, 0x28, 0x44},
    {0x0C, 0x50, 0x50, 0x50, 0x3C},
    {0x44, 0x64, 0x54, 0x4C, 0x44},
    {0x00, 0x08, 0x36, 0x41, 0x00},
    {0x00, 0x00, 0x7F, 0x00, 0x00},
    {0x00, 0x41, 0x36, 0x08, 0x00},
    {0x08, 0x04, 0x08, 0x10, 0x08}};
const uint8_t* fontGlyph(char c) {
    int ch = (unsigned char)c;
    if (ch < 32 || ch > 126) ch = '?';
    return FONT5X7[ch - 32];
}
static void pixelText(float x, float y, const char* s, float S, float adv, float r, float g, float b, float a) {
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    float top = std::floor(y - 7.f * S + 0.5f);
    x = std::floor(x + 0.5f);
    for (const char* c = s; *c; c++, x += adv) {
        int ch = (unsigned char)*c;
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t* g5 = FONT5X7[ch - 32];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = g5[col];
            int row = 0;
            while (row < 7) {  // merge vertical runs into one quad
                if (!(bits >> row & 1)) { row++; continue; }
                int r0 = row;
                while (row < 7 && (bits >> row & 1)) row++;
                float x0 = x + col * S, y0 = top + r0 * S, x1 = x0 + S, y1 = top + row * S;
                glVertex2f(x0, y0); glVertex2f(x1, y0); glVertex2f(x1, y1); glVertex2f(x0, y1);
            }
        }
    }
    glEnd();
}
void drawText(float x, float y, const char* s, float r, float g, float b, float a) {
    pixelText(x + 2, y + 2, s, 2.f, g_fontW, 0, 0, 0, a * 0.75f);
    pixelText(x, y, s, 2.f, g_fontW, r, g, b, a);
}
void drawTextBig(float x, float y, const char* s, float r, float g, float b, float a) {
    pixelText(x + 5, y + 5, s, 5.f, g_bigW, 0, 0, 0, a * 0.7f);
    pixelText(x, y, s, 5.f, g_bigW, r, g, b, a);
}

// ---------------------------------------------------------------- rain
struct Drop {
    V3 p;
    float floorY;
};
static std::vector<Drop> g_drops;
static float topSolid(int x, int z) {
    for (int y = WY - 1; y >= 0; y--)
        if (W->get(x, y, z)) return (float)y + 1.f;
    return 0.f;
}
static void respawnDrop(Drop& d, V3 eye, bool anyHeight) {
    d.p = V3(eye.x + frnd2() * 70.f, eye.y + (anyHeight ? frnd2() * 40.f : 30.f + frnd() * 30.f), eye.z + frnd2() * 70.f);
    int x = (int)d.p.x, z = (int)d.p.z;
    float wl = W->waterAt(d.p.x, d.p.z);
    d.floorY = std::max(World::inside(x, 0, z) ? topSolid(x, z) : 0.f, wl);
}
// legacy-pipeline lines; the caller has loaded the view-projection matrix
static void drawRain(V3 eye, float dt) {
    int want = (int)(E.rain * 5200);
    if (want <= 0) {
        g_drops.clear();
        return;
    }
    if ((int)g_drops.size() < want) {
        size_t n0 = g_drops.size();
        g_drops.resize(want);
        for (size_t i = n0; i < g_drops.size(); i++) respawnDrop(g_drops[i], eye, true);
    } else if ((int)g_drops.size() > want) {
        g_drops.resize(want);
    }
    V3 fall(12.f + E.wind.x * 0.9f, -260.f, 6.f + E.wind.z * 0.9f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glLineWidth(1.6f);
    float b = 0.1f + 0.45f * (1.f - E.night) + E.lightning * 2.f;
    int splash = 0;
    glBegin(GL_LINES);
    for (auto& d : g_drops) {
        d.p += fall * dt;
        if (d.p.y < d.floorY || std::fabs(d.p.x - eye.x) > 75.f || std::fabs(d.p.z - eye.z) > 75.f || d.p.y < eye.y - 45.f) {
            if (d.p.y < d.floorY && splash < 40 && length(d.p - eye) < 45.f) {  // splash where it lands
                splash++;
                spawnEffect(V3(d.p.x, d.floorY + 0.2f, d.p.z), V3(frnd2() * 3.f, 4.f + frnd() * 3.f, frnd2() * 3.f), 0.18f, 0.25f, 190, 200, 215, 5);
            }
            respawnDrop(d, eye, false);
            continue;
        }
        glColor4f(0.75f * b, 0.8f * b, 0.9f * b, 0.42f);
        glVertex3f(d.p.x, d.p.y, d.p.z);
        glVertex3f(d.p.x - fall.x * 0.03f, d.p.y - fall.y * 0.03f, d.p.z - fall.z * 0.03f);
    }
    glEnd();
    // lightning bolt: a jagged bright line with a few branches
    if (g_bolt.t > 0) {
        uint32_t sd = g_bolt.seed;
        auto rnd = [&]() { sd = sd * 1664525u + 1013904223u; return ((sd >> 8) & 0xFFFF) / 32768.f - 1.f; };
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        float al = std::min(1.f, g_bolt.t / 0.15f);
        for (int pass = 0; pass < 2; pass++) {
            glLineWidth(pass ? 2.f : 7.f);
            glColor4f(pass ? 1.f : 0.5f, pass ? 1.f : 0.6f, 1.f, pass ? al : al * 0.35f);
            sd = g_bolt.seed;
            glBegin(GL_LINES);
            V3 p = g_bolt.a;
            const int N = 18;
            for (int i = 1; i <= N; i++) {
                V3 q = g_bolt.a + (g_bolt.b - g_bolt.a) * ((float)i / N);
                if (i < N) q += V3(rnd() * 9.f, rnd() * 3.f, rnd() * 9.f);
                glVertex3f(p.x, p.y, p.z);
                glVertex3f(q.x, q.y, q.z);
                if (i % 5 == 2) {  // branch
                    V3 e = q + V3(rnd() * 25.f, -18.f - rnd() * 6.f, rnd() * 25.f);
                    glVertex3f(q.x, q.y, q.z);
                    glVertex3f(e.x, e.y, e.z);
                }
                p = q;
            }
            glEnd();
        }
        glLineWidth(1.f);
    }
    glDisable(GL_BLEND);
}

// ---------------------------------------------------------------- GPU timing (for the demo log / F3)
enum { TQ_SHADOW, TQ_GI, TQ_GBUF, TQ_AO_SSR, TQ_PART, TQ_FOG, TQ_VM, TQ_POST, TQ_N };
static const char* TQ_NAMES[TQ_N] = {"shadow", "gi", "gbuf", "ao+ssr", "particles", "fog", "viewmodel", "post"};
static GLuint g_tq[3][TQ_N + 1];
static int g_tqFrame = 0;
static bool g_tqUsed[3] = {false, false, false};
static float g_tqMs[TQ_N] = {};
float g_secCpu[TQ_N + 1];
static double g_secT = 0;
static int g_secPrev = -1;
static void tqMark(int i) {
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    double t = c.QuadPart * 1000.0 / f.QuadPart;
    if (g_secPrev >= 0 && i > g_secPrev) g_secCpu[g_secPrev] = std::max(g_secCpu[g_secPrev], (float)(t - g_secT));
    g_secPrev = i == TQ_N ? -1 : i;
    g_secT = t;
    glQueryCounter(g_tq[g_tqFrame % 3][i], GL_TIMESTAMP);
}
static void tqCollect() {
    static bool init = false;
    if (!init) {
        init = true;
        for (auto& set : g_tq) glGenQueries(TQ_N + 1, set);
    }
    int f = (g_tqFrame + 1) % 3;  // the set written two frames ago
    if (!g_tqUsed[f]) return;
    GLint avail = 0;
    glGetQueryObjectiv(g_tq[f][TQ_N], GL_QUERY_RESULT_AVAILABLE, &avail);
    if (!avail) return;
    GLuint64_t t[TQ_N + 1];
    for (int i = 0; i <= TQ_N; i++) glGetQueryObjectui64v(g_tq[f][i], GL_QUERY_RESULT, &t[i]);
    for (int i = 0; i < TQ_N; i++) g_tqMs[i] += ((float)(t[i + 1] - t[i]) * 1e-6f - g_tqMs[i]) * 0.1f;
    g_tqUsed[f] = false;
}
float g_rcpu[6];  // max CPU ms this interval: mip, gi, shadow, upload, instances, rest
static double rnow() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
const char* renderStats() {
    static char buf[512];
    int n = 0;
    float total = 0;
    for (int i = 0; i < TQ_N; i++) {
        n += snprintf(buf + n, sizeof(buf) - n, "%s %.1f ", TQ_NAMES[i], g_tqMs[i]);
        total += g_tqMs[i];
    }
    snprintf(buf + n, sizeof(buf) - n, "| vbo %lld MB | gpu %.1f ms | chunks drawn %d (lod %d) occluded %d | dynq %d | cpu mip %.0f gi %.0f sh %.0f up %.0f inst %.0f", g_vboBytes >> 20, total, g_statDrawn, g_statLod, g_statOccluded, g_dynLevel,
             g_rcpu[0], g_rcpu[1], g_rcpu[2], g_rcpu[3], g_rcpu[4]);
    for (float& f : g_rcpu) f = 0;
    n = (int)strlen(buf);
    n += snprintf(buf + n, sizeof(buf) - n, " | cpuSec");
    for (int i = 0; i < TQ_N; i++) n += snprintf(buf + n, sizeof(buf) - n, " %s %.0f", TQ_NAMES[i], g_secCpu[i]);
    for (float& f : g_secCpu) f = 0;
    return buf;
}

// ---------------------------------------------------------------- frame helpers
struct FrameCtx {
    M4 vp, lightVP, lightVPN, vpNoJ;  // vpNoJ: without the TAA sub-pixel jitter (for reprojection)
    V3 eye, fwd, right, up;
    float tanX, tanY, nearP, farP;
};
static FrameCtx F;

static void bindShadowUnits() {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_shadowTex);
    glBindSampler(0, g_sampCmp);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, g_shadowTex);
    glBindSampler(4, g_sampRaw);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_3D, g_voxTex);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_3D, g_radTex);
    glActiveTexture(GL_TEXTURE0 + 8);
    glBindTexture(GL_TEXTURE_2D, g_shadowNTex);
    glBindSampler(8, g_sampCmp);
    glActiveTexture(GL_TEXTURE0 + 9);
    glBindTexture(GL_TEXTURE_2D, g_shadowNTex);
    glBindSampler(9, g_sampRaw);
    glActiveTexture(GL_TEXTURE0 + 10);
    glBindTexture(GL_TEXTURE_3D, g_heatTex);
    glActiveTexture(GL_TEXTURE0);
}
static void unbindSamplers() {
    glBindSampler(0, 0);
    glBindSampler(4, 0);
    glBindSampler(8, 0);
    glBindSampler(9, 0);
}

static void setLights(GLuint p) {
    static float lp[MAXL * 4], lc[MAXL * 4], ld[MAXL * 4];
    int n = (int)g_lights.size();
    for (int i = 0; i < n; i++) {
        const LightC& l = g_lights[i];
        lp[i * 4] = l.p.x; lp[i * 4 + 1] = l.p.y; lp[i * 4 + 2] = l.p.z; lp[i * 4 + 3] = l.radius;
        lc[i * 4] = l.col.x; lc[i * 4 + 1] = l.col.y; lc[i * 4 + 2] = l.col.z; lc[i * 4 + 3] = 0;
        ld[i * 4] = l.dir.x; ld[i * 4 + 1] = l.dir.y; ld[i * 4 + 2] = l.dir.z; ld[i * 4 + 3] = l.cosCut;
    }
    if (n) {
        if (U(p, "uLPos") >= 0) glUniform4fv(U(p, "uLPos"), n, lp);
        if (U(p, "uLCol") >= 0) glUniform4fv(U(p, "uLCol"), n, lc);
        if (U(p, "uLDir") >= 0) glUniform4fv(U(p, "uLDir"), n, ld);
    }
    glUniform1i(U(p, "uNL"), n);
}

// binds the program and sets the uniforms shared by scene and post programs (missing ones are -1 and ignored)
static void setCommon(GLuint p) {
    glUseProgram(p);
    M4 ident = m4Identity();
    glUniformMatrix4fv(U(p, "uVP"), 1, GL_FALSE, F.vp.m);
    glUniformMatrix4fv(U(p, "uModel"), 1, GL_FALSE, ident.m);
    glUniformMatrix4fv(U(p, "uLightVP"), 1, GL_FALSE, F.lightVP.m);
    glUniform3f(U(p, "uSun"), E.sunDir.x, E.sunDir.y, E.sunDir.z);
    glUniform3f(U(p, "uSunCol"), E.sunCol.x, E.sunCol.y, E.sunCol.z);
    glUniform3f(U(p, "uSkyAmb"), E.skyAmb.x + E.lightning * 0.4f, E.skyAmb.y + E.lightning * 0.4f, E.skyAmb.z + E.lightning * 0.5f);
    glUniform3f(U(p, "uCam"), F.eye.x, F.eye.y, F.eye.z);
    glUniform3f(U(p, "uFwd"), F.fwd.x, F.fwd.y, F.fwd.z);
    glUniform3f(U(p, "uRight"), F.right.x, F.right.y, F.right.z);
    glUniform3f(U(p, "uUp"), F.up.x, F.up.y, F.up.z);
    glUniform2f(U(p, "uTan"), F.tanX, F.tanY);
    glUniform2f(U(p, "uNF"), F.nearP, F.farP);
    glUniform1i(U(p, "uShadow"), 0);
    glUniform1i(U(p, "uVox"), 1);
    glUniform1i(U(p, "uRad"), 2);
    glUniform1i(U(p, "uShadowRaw"), 4);
    glUniform1i(U(p, "uShadowN"), 8);
    glUniform1i(U(p, "uShadowNRaw"), 9);
    glUniform1i(U(p, "uHeat"), 10);
    glUniformMatrix4fv(U(p, "uLightVPN"), 1, GL_FALSE, F.lightVPN.m);
    glUniform1f(U(p, "uShadowSoftN"), g_shadowSoftN);
    glUniform1f(U(p, "uDetail"), DYN_DETAIL[g_dynLevel] * (S.quality == 2 ? 1.25f : S.quality == 0 ? 0.6f : 1.f));
    glUniform2f(U(p, "uCloudOff"), g_cloudOffX, g_cloudOffZ);
    glUniform3f(U(p, "uWind"), E.wind.x, E.wind.y, E.wind.z);
    glUniform1f(U(p, "uFog"), E.fogDens);
    glUniform1f(U(p, "uWet"), std::min(1.f, E.rain * 1.4f));
    glUniform1f(U(p, "uTime"), (GetTickCount() % 1000000) / 1000.f);
    glUniform1i(U(p, "uQuality"), S.quality);
    glUniform1f(U(p, "uGI"), (S.gi && S.quality > 0) ? 1.f : 0.f);
    glUniform1f(U(p, "uShadowSoft"), 2600.f);
    float a = (S.timeOfDay - 6.f) / 12.f * 3.14159265f;
    V3 skySun = normalize(V3(-std::cos(a), std::sin(a) * 0.95f, 0.38f));
    glUniform3f(U(p, "uSkySun"), skySun.x, skySun.y, skySun.z);
    glUniform1f(U(p, "uNight"), E.night);
    glUniform1f(U(p, "uClouds"), E.clouds);
    glUniform1f(U(p, "uLightning"), E.lightning);
    glUniform1i(U(p, "uNShadow"), S.quality == 0 ? 0 : S.quality == 1 ? 4 : 8);
    glUniform1i(U(p, "uMode"), 0);
    setLights(p);
}

static void fullscreen() {
    glBindVertexArray(g_emptyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
static void bindTex(int unit, GLuint tex, GLenum target = GL_TEXTURE_2D) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(target, tex);
    glActiveTexture(GL_TEXTURE0);
}
static void postBegin(GLuint prog, const Target* dst, int w, int h) {
    glBindFramebuffer(GL_FRAMEBUFFER, dst ? dst->fbo : 0);
    glViewport(0, 0, w, h);
    setCommon(prog);
    glUniform2f(U(prog, "uTexel"), 1.f / w, 1.f / h);
    glUniform1i(U(prog, "uColor"), 5);
    glUniform1i(U(prog, "uNormal"), 6);
    glUniform1i(U(prog, "uDepth"), 7);
}

// Camera shake: smooth noise driven by "trauma" (g_shake, squared so small hits stay subtle),
// plus head bob while walking, a dip on landing, rumble in fast vehicles and wind buffeting.
static float shakeNoise(float t, float seed) {
    return std::sin(t * 23.f + seed) * 0.5f + std::sin(t * 37.f + seed * 2.3f) * 0.3f + std::sin(t * 61.f + seed * 4.1f) * 0.2f;
}
static void applyCameraShake(float dt) {
    static float t = 0, bobPhase = 0, bobAmp = 0, dip = 0, dipV = 0;
    static bool prevGround = true;
    static float prevVy = 0;
    t += dt;
    if (!S.camShake) return;
    float trauma = std::min(1.f, g_shake);
    float k = trauma * trauma;
    V3 right = normalize(cross(g_cam.fwd, V3(0, 1, 0)));
    V3 up = cross(right, g_cam.fwd);
    float yawJ = 0, pitchJ = 0;
    V3 off(0, 0, 0);
    // trauma
    off += (right * shakeNoise(t, 1.f) + up * shakeNoise(t, 7.f)) * (k * 1.4f);
    yawJ += shakeNoise(t, 3.f) * k * 0.035f;
    pitchJ += shakeNoise(t, 5.f) * k * 0.035f;
    bool onFoot = P.vehicle < 0 && !P.fly;
    if (onFoot) {
        // head bob: up-down twice per stride, side-to-side once
        float hs = std::sqrt(P.v.x * P.v.x + P.v.z * P.v.z);
        float target = P.ground ? std::min(1.f, hs / 60.f) : 0.f;
        bobAmp += (target - bobAmp) * std::min(1.f, dt * 8.f);
        bobPhase += dt * (4.f + hs * 0.09f);
        off += up * (std::fabs(std::sin(bobPhase)) - 0.5f) * (0.55f * bobAmp);
        off += right * std::sin(bobPhase) * (0.3f * bobAmp);
        // landing dip: a damped spring kicked by the impact speed
        if (P.ground && !prevGround && prevVy < -20.f) dipV -= std::min(60.f, -prevVy * 0.35f);
        dipV += (-dip * 160.f - dipV * 14.f) * dt;
        dip += dipV * dt;
        off += V3(0, dip * 0.06f, 0);
        prevGround = P.ground;
        prevVy = P.v.y;
    } else if (P.vehicle >= 0 && P.vehicle < (int)g_vehicles.size()) {
        // engine / road rumble grows with speed
        const Vehicle& v = g_vehicles[P.vehicle];
        float sp = std::fabs(v.speed);
        if (Body* b = findBody(v.bodyId)) sp = std::max(sp, length(b->v));
        float r = std::min(1.f, sp / 250.f) * (v.type == VT_TANK ? 0.6f : 0.25f) + (v.type == VT_HELI ? 0.12f * v.engine : 0.f);
        off += (right * shakeNoise(t * 0.7f, 11.f) + up * shakeNoise(t * 0.7f, 13.f)) * r;
    }
    // wind buffeting outside
    float ws = length(E.wind);
    if (ws > 100.f && g_state == GS_PLAY) {
        float w = (ws - 100.f) / 320.f;
        off += (right * shakeNoise(t * 0.35f, 17.f)) * (w * 0.5f);
        yawJ += shakeNoise(t * 0.3f, 19.f) * w * 0.01f;
    }
    g_cam.eye += off;
    g_cam.fwd = normalize(g_cam.fwd + right * yawJ + up * pitchJ);
}

static void computeCamera() {
    if (g_state == GS_MENU) {
        float t = GetTickCount() / 1000.f * 0.03f;
        g_cam.eye = V3(WX * 0.5f + std::cos(t) * 300.f, 150.f, WZ * 0.5f + std::sin(t) * 300.f);
        g_cam.fwd = normalize(V3(WX * 0.5f, 25.f, WZ * 0.5f) - g_cam.eye);
        return;
    }
    if (g_state == GS_EDITOR || g_state == GS_EDITOR_MENU) {
        g_cam.eye = g_edCam;
        g_cam.fwd = V3(std::sin(g_edYaw) * std::cos(g_edPitch), std::sin(g_edPitch), -std::cos(g_edYaw) * std::cos(g_edPitch));
        return;
    }
    g_cam.fwd = camForward();
    if (P.vehicle >= 0 && P.vehicle < (int)g_vehicles.size()) {
        const Vehicle& veh = g_vehicles[P.vehicle];
        if (Body* b = findBody(veh.bodyId)) {
            bool plane = veh.type == VT_PLANE || veh.type == VT_HELI;
            bool big = veh.type == VT_TRUCK || veh.type == VT_BUS || veh.type == VT_TANK;
            V3 target = b->pos + V3(0, plane ? 10.f : big ? 9.f : 6.f, 0);
            V3 back = normalize((g_cam.fwd * -1.f) + V3(0, 0.25f, 0));
            float dist = veh.type == VT_PLANE ? 85.f : veh.type == VT_HELI ? 70.f : big ? 60.f : 42.f;
            int h[3], n[3];
            float t;
            if (W->raycast(target, back, dist, h, n, t)) dist = std::max(4.f, t - 1.5f);
            g_cam.eye = target + back * dist;
            return;
        }
    }
    g_cam.eye = eyePos();
}

// view frustum from the view-projection matrix, for culling chunks and bodies
struct Frustum {
    float p[6][4];
    void from(const M4& m) {
        const float* a = m.m;
        auto row = [&](int r, int c) { return a[c * 4 + r]; };
        for (int i = 0; i < 3; i++)
            for (int s = 0; s < 2; s++) {
                float* pl = p[i * 2 + s];
                float sg = s ? -1.f : 1.f;
                for (int c = 0; c < 4; c++) pl[c] = row(3, c) + sg * row(i, c);
            }
    }
    bool visible(float x0, float y0, float z0, float x1, float y1, float z1) const {
        for (auto& pl : p) {
            float x = pl[0] > 0 ? x1 : x0, y = pl[1] > 0 ? y1 : y0, z = pl[2] > 0 ? z1 : z0;
            if (pl[0] * x + pl[1] * y + pl[2] * z + pl[3] < 0) return false;
        }
        return true;
    }
};

static void shadowPass() {
    const V3 sun = E.sunDir;
    V3 center(WX * 0.5f, WY * 0.4f, WZ * 0.5f);
    M4 lightView = m4LookAt(center + sun * 700.f, center, std::fabs(sun.y) > 0.99f ? V3(0, 0, 1) : V3(0, 1, 0));
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    for (int i = 0; i < 8; i++) {
        V3 c((i & 1) ? (float)WX : 0.f, (i & 2) ? (float)WY + 40.f : 0.f, (i & 4) ? (float)WZ : 0.f);
        V3 l = m4TransformPoint(lightView, c);
        for (int a = 0; a < 3; a++) {
            mn[a] = std::min(mn[a], l[a]);
            mx[a] = std::max(mx[a], l[a]);
        }
    }
    M4 lightProj = m4Ortho(mn[0], mx[0], mn[1], mx[1], -mx[2] - 10.f, -mn[2] + 10.f);
    F.lightVP = m4Mul(lightProj, lightView);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);
    glViewport(0, 0, SHADOW_RES, SHADOW_RES);
    M4 ident = m4Identity();
    // static world: rendered again only when the world or the sun direction changed
    static DWORD lastStatic = 0;
    DWORD nowMs = GetTickCount();
    bool sunMoved = dot(sun, g_shadowSun) < 0.99998f;
    if (sunMoved || (g_worldShadowDirty && nowMs - lastStatic > 500)) {
        lastStatic = nowMs;
        g_worldShadowDirty = false;
        g_shadowSun = sun;
        glBindFramebuffer(GL_FRAMEBUFFER, g_shadowStaticFbo);
        glClear(GL_DEPTH_BUFFER_BIT);
        glUseProgram(g_shadowProg);
        glUniformMatrix4fv(U(g_shadowProg, "uLightVP"), 1, GL_FALSE, F.lightVP.m);
        glUniformMatrix4fv(U(g_shadowProg, "uModel"), 1, GL_FALSE, ident.m);
        for (int i = 0; i < NCHUNK; i++) g_md.addAll(chunkMesh(i));
        g_md.flush();
    }
    if (sunMoved) g_nearShadowDirty = true;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_shadowStaticFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_shadowFbo);
    glBlitFramebuffer(0, 0, SHADOW_RES, SHADOW_RES, 0, 0, SHADOW_RES, SHADOW_RES, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, g_shadowFbo);
    auto drawMovers = [&](const M4& lvp, bool nearOnly, float cx, float cy) {
        glUseProgram(g_shadowProg);
        glUniformMatrix4fv(U(g_shadowProg, "uLightVP"), 1, GL_FALSE, lvp.m);
        for (auto& b : g_bodies) {
            if (b->dead) continue;
            if (nearOnly) {  // skip bodies whose box is outside the near cascade
                V3 l = m4TransformPoint(lightView, (b->aabbMin + b->aabbMax) * 0.5f);
                float r = length(b->aabbMax - b->aabbMin) * 0.5f + 2.f;
                if (std::fabs(l.x - cx) > SHADOWN_R + r || std::fabs(l.y - cy) > SHADOWN_R + r) continue;
            }
            M4 model = m4FromRigid(b->pos, b->R, b->com);
            glUniformMatrix4fv(U(g_shadowProg, "uModel"), 1, GL_FALSE, model.m);
            meshDraw(b->vao, b->nverts);
        }
        if (!g_inst.empty()) {
            glUseProgram(g_shadowInstProg);
            glUniformMatrix4fv(U(g_shadowInstProg, "uLightVP"), 1, GL_FALSE, lvp.m);
            glBindVertexArray(g_cubeVao);
            glDrawArraysInstanced(GL_TRIANGLES, 0, 36, (GLsizei)g_inst.size());
        }
    };
    drawMovers(F.lightVP, false, 0, 0);

    // ---- near cascade, centred a bit ahead of the camera; the centre moves in 16 voxel steps in
    // light space so the cached static part stays valid while the player walks around
    V3 focus = F.eye + V3(F.fwd.x, 0, F.fwd.z) * (SHADOWN_R * 0.45f);
    V3 lf = m4TransformPoint(lightView, focus);
    const float SNAP = 16.f;
    float cx = std::floor(lf.x / SNAP + 0.5f) * SNAP, cy = std::floor(lf.y / SNAP + 0.5f) * SNAP;
    M4 projN = m4Ortho(cx - SHADOWN_R, cx + SHADOWN_R, cy - SHADOWN_R, cy + SHADOWN_R, -mx[2] - 10.f, -mn[2] + 10.f);
    F.lightVPN = m4Mul(projN, lightView);
    // penumbra in texels scales with the texel size ratio between the two maps
    g_shadowSoftN = 2600.f * ((mx[0] - mn[0]) / SHADOW_RES) / (2.f * SHADOWN_R / SHADOWN_RES);
    static float lastCx = 1e9f, lastCy = 1e9f;
    static DWORD lastNear = 0;
    glViewport(0, 0, SHADOWN_RES, SHADOWN_RES);
    if (cx != lastCx || cy != lastCy || (g_nearShadowDirty && nowMs - lastNear > 150)) {
        lastCx = cx;
        lastCy = cy;
        lastNear = nowMs;
        g_nearShadowDirty = false;
        glBindFramebuffer(GL_FRAMEBUFFER, g_shadowNStaticFbo);
        glClear(GL_DEPTH_BUFFER_BIT);
        glUseProgram(g_shadowProg);
        glUniformMatrix4fv(U(g_shadowProg, "uLightVP"), 1, GL_FALSE, F.lightVPN.m);
        glUniformMatrix4fv(U(g_shadowProg, "uModel"), 1, GL_FALSE, ident.m);
        for (int i = 0; i < NCHUNK; i++) {
            const Mesh& m = g_chunks[i];
            if (!m.n) continue;
            int ix = i % NCX, iz = (i / NCX) % NCZ, iy = i / (NCX * NCZ);
            V3 l = m4TransformPoint(lightView, V3((ix + 0.5f) * CS, (iy + 0.5f) * CS, (iz + 0.5f) * CS));
            const float rr = CS * 0.87f;  // chunk bounding sphere
            if (std::fabs(l.x - cx) > SHADOWN_R + rr || std::fabs(l.y - cy) > SHADOWN_R + rr) continue;
            g_md.addAll(m);
        }
        g_md.flush();
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_shadowNStaticFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_shadowNFbo);
    glBlitFramebuffer(0, 0, SHADOWN_RES, SHADOWN_RES, 0, 0, SHADOWN_RES, SHADOWN_RES, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, g_shadowNFbo);
    drawMovers(F.lightVPN, true, cx, cy);
    glDisable(GL_POLYGON_OFFSET_FILL);
}

// bounce light volume: albedo upload + a few radiance slices per frame
static void giPass() {
    if (!(S.gi && S.quality > 0)) return;
    if (g_albDirty) {
        glBindTexture(GL_TEXTURE_3D, g_albTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (g_albChunks.size() > 200) glTexSubImage3D(GL_TEXTURE_3D, 0, 0, 0, 0, GX, GY, GZ, GL_RGBA, GL_UNSIGNED_BYTE, g_alb.data());
        else {
            const int C = CS / 4;
            static uint8_t box[C * C * C * 4];
            for (int key : g_albChunks) {
                int cx = key % NCX, cy = (key / NCX) % NCY, cz = key / (NCX * NCY);
                for (int z = 0; z < C; z++)
                    for (int y = 0; y < C; y++)
                        memcpy(box + ((z * C + y) * C) * 4, &g_alb[((((size_t)(cz * C + z)) * GY + cy * C + y) * GX + cx * C) * 4], C * 4);
                glTexSubImage3D(GL_TEXTURE_3D, 0, cx * C, cy * C, cz * C, C, C, C, GL_RGBA, GL_UNSIGNED_BYTE, box);
            }
        }
        g_albChunks.clear();
        g_albDirty = false;
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, g_radFbo);
    glViewport(0, 0, GX, GY);
    setCommon(g_radProg);
    glUniform1i(U(g_radProg, "uAlb"), 3);
    bindTex(3, g_albTex, GL_TEXTURE_3D);
    bindShadowUnits();
    bindTex(2, 0, GL_TEXTURE_3D);  // the radiance volume is the render target here
    int slices = S.quality == 2 ? 16 : 8;
    bool wrapped = false;
    for (int i = 0; i < slices; i++) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, g_radTex, 0, g_radLayer);
        glUniform1i(U(g_radProg, "uLayer"), g_radLayer);
        fullscreen();
        g_radLayer = (g_radLayer + 1) % GZ;
        wrapped |= g_radLayer == 0;
    }
    unbindSamplers();
    if (wrapped) mip3D(g_radTex, GX, GY, GZ, 4, 0, 0, 0, GX, GY, GZ);  // once per sweep through the volume
    glEnable(GL_DEPTH_TEST);
}

void render() {
    static LARGE_INTEGER lastT = {};
    LARGE_INTEGER nowT, fq;
    QueryPerformanceCounter(&nowT);
    QueryPerformanceFrequency(&fq);
    float rdt = lastT.QuadPart ? std::min(0.05f, (float)(nowT.QuadPart - lastT.QuadPart) / fq.QuadPart) : 0.016f;
    lastT = nowT;
    ensureTargets();

    computeCamera();
    if (g_state == GS_PLAY) applyCameraShake(rdt);
    F.eye = g_cam.eye;
    F.fwd = normalize(g_cam.fwd);
    F.right = normalize(cross(F.fwd, V3(0, 1, 0)));
    F.up = cross(F.right, F.fwd);
    float fovy = S.fov * 3.14159f / 180.f, aspect = (float)g_tw / std::max(1, g_th);
    F.tanY = std::tan(fovy * 0.5f);
    F.tanX = F.tanY * aspect;
    F.nearP = 0.3f;
    F.farP = 1400.f;
    M4 view = m4LookAt(F.eye, F.eye + F.fwd, V3(0, 1, 0));
    M4 proj = m4Perspective(fovy, aspect, F.nearP, F.farP);
    F.vpNoJ = m4Mul(proj, view);
    // TAA: shift the projection by a sub-pixel Halton(2,3) offset each frame
    bool taa = S.taa;
    if (taa) {
        static int jIdx = 0;
        auto halton = [](int i, int b) {
            float f = 1.f, r = 0.f;
            for (; i > 0; i /= b) {
                f /= (float)b;
                r += f * (float)(i % b);
            }
            return r;
        };
        jIdx = (jIdx + 1) % 8;
        proj.m[8] += (halton(jIdx + 1, 2) - 0.5f) * 2.f / (float)g_tw;
        proj.m[9] += (halton(jIdx + 1, 3) - 0.5f) * 2.f / (float)g_th;
    }
    F.vp = m4Mul(proj, view);
    bool editor = g_state == GS_EDITOR || g_state == GS_EDITOR_MENU;
    // dynamic quality: step the distance-based detail and the reflection / fog resolution down when
    // the frame time stays above ~45 fps worth, back up when there is headroom again
    g_dynFt += (rdt - g_dynFt) * 0.05f;
    g_dynHold -= rdt;
    if (!S.dynQuality) g_dynLevel = 0;
    else if (g_dynHold <= 0) {
        if (g_dynFt > 1.f / 45.f && g_dynLevel < 2) { g_dynLevel++; g_dynHold = 1.5f; }
        else if (g_dynFt < 1.f / 56.f && g_dynLevel > 0) { g_dynLevel--; g_dynHold = 3.f; }
    }
    // clouds drift with the wind (plus a slow base drift)
    g_cloudOffX += (E.wind.x * 0.6f + 2.f) * rdt;
    g_cloudOffZ += (E.wind.z * 0.6f + 0.8f) * rdt;

    double rt0 = rnow();
    g_mipTimer -= rdt;
    if (g_mipDirty && g_mipTimer <= 0) {
        voxMipGPU();
        g_mipDirty = false;
        g_mipTimer = 1.0f;
    }
    double rt1 = rnow();
    g_rcpu[0] = std::max(g_rcpu[0], (float)(rt1 - rt0));

    updateBodyMeshes();
    buildInstances(F.eye);
    gatherLights(F.eye);
    g_rcpu[4] = std::max(g_rcpu[4], (float)(rnow() - rt1));
    glBindBuffer(GL_ARRAY_BUFFER, g_instVbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(g_inst.size() * sizeof(Inst)), g_inst.empty() ? nullptr : g_inst.data(), GL_STREAM_DRAW);

    tqCollect();
    tqMark(TQ_SHADOW);
    double rt2 = rnow();
    shadowPass();
    double rt3 = rnow();
    tqMark(TQ_GI);
    giPass();
    g_rcpu[2] = std::max(g_rcpu[2], (float)(rt3 - rt2));
    g_rcpu[1] = std::max(g_rcpu[1], (float)(rnow() - rt3));
    tqMark(TQ_GBUF);

    // ---- G-buffer: sky, opaque scene, water
    glBindFramebuffer(GL_FRAMEBUFFER, g_gFbo);
    glViewport(0, 0, g_tw, g_th);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    setCommon(g_skyProg);
    fullscreen();
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    bindShadowUnits();

    Frustum fr;
    fr.from(F.vp);
    setCommon(g_prog);
    // visible chunks front to back, so the expensive lighting shader is mostly skipped by early depth test
    static std::vector<std::pair<float, int>> order;
    static std::vector<int> inView;
    order.clear();
    inView.clear();
    g_frameNo++;
    // distances (voxels) where chunks switch to half and quarter resolution meshes
    const float LOD1 = S.quality == 2 ? 200.f : S.quality == 1 ? 150.f : 100.f, LOD2 = LOD1 * 2.f, LOD3 = LOD1 * 3.6f;
    const float LODD[4] = {0.f, LOD1, LOD2, LOD3};
    // beyond this the fog hides everything (transmittance under 1 %): skip those chunks entirely
    const float fogCull = 4.6f / std::max(1e-4f, E.fogDens);
    int lodBudget = 8;
    g_statDrawn = g_statOccluded = g_statLod = 0;
    // one availability check for all: when the newest query is done, every older one is too
    bool qReady = true;
    if (g_lastQuery) {
        GLint av = 0;
        glGetQueryObjectiv(g_lastQuery, GL_QUERY_RESULT_AVAILABLE, &av);
        qReady = av != 0;
    }
    for (int i = 0; i < NCHUNK; i++) {
        if (!g_chunks[i].n) continue;
        int cx = i % NCX, cz = (i / NCX) % NCZ, cy = i / (NCX * NCZ);
        float x0 = (float)cx * CS, y0 = (float)cy * CS, z0 = (float)cz * CS;
        if (!fr.visible(x0, y0, z0, x0 + CS, y0 + CS, z0 + CS)) continue;
        ChunkLod& L = g_lod[i];
        V3 c(x0 + CS * 0.5f, y0 + CS * 0.5f, z0 + CS * 0.5f);
        V3 d = c - F.eye;
        float dist = std::sqrt(d.x * d.x + d.z * d.z + d.y * d.y * 0.25f);
        if (dist - CS > fogCull) continue;
        // level with hysteresis so chunks do not flicker between meshes at the boundary
        int want = dist > LOD3 ? 3 : dist > LOD2 ? 2 : dist > LOD1 ? 1 : 0;
        if (want < L.level && dist > LODD[L.level] - 16.f) want = L.level;
        L.level = S.quality == 0 && want == 0 ? 0 : want;
        if (L.level > 0 && !L.lodOk[L.level - 1] && lodBudget > 0) {
            static std::vector<Vtx> lv;
            lv.clear();
            W->meshChunkLod(i, 1 << L.level, lv);
            Mesh& m = L.lod[L.level - 1];
            meshUploadGrouped(m, lv, GL_STATIC_DRAW);
            L.lodOk[L.level - 1] = true;
            lodBudget--;
        }
        // occlusion: result of last frame's box query; a chunk that just entered the view is drawn
        if (L.queryPending && qReady) {
            GLint any = 1;
            glGetQueryObjectiv(L.query, GL_QUERY_RESULT, &any);
            L.occluded = any == 0;
            L.queryPending = false;
        }
        bool camInside = F.eye.x > x0 - 4 && F.eye.x < x0 + CS + 4 && F.eye.y > y0 - 4 && F.eye.y < y0 + CS + 4 &&
                         F.eye.z > z0 - 4 && F.eye.z < z0 + CS + 4;
        bool fresh = L.lastSeenFrame < g_frameNo - 1;
        L.lastSeenFrame = g_frameNo;
        if (camInside || fresh) L.occluded = false;
        if (!camInside) inView.push_back(i);
        if (L.occluded) {
            g_statOccluded++;
            continue;
        }
        order.push_back({dot(d, d), i});
    }
    std::sort(order.begin(), order.end());
    g_glassOrder.clear();
    for (auto& o : order)
        if (g_chunkGlass[o.second]) g_glassOrder.push_back(o.second);
    for (auto& o : order) {
        int i = o.second;
        const Mesh& m = chunkMesh(i);
        if (&m != &g_chunks[i]) g_statLod++;
        int cx = i % NCX, cz = (i / NCX) % NCZ, cy = i / (NCX * NCZ);
        g_md.addVisible(m, F.eye, (float)cx * CS, (float)cy * CS, (float)cz * CS, (float)cx * CS + CS, (float)cy * CS + CS, (float)cz * CS + CS);
    }
    g_md.flush();
    g_statDrawn = (int)order.size();
    // issue box queries against the depth of what was drawn; results are used next frame
    if (!inView.empty()) {
        if (!g_boxProg) g_boxProg = linkProgram(BOX_VS, BOX_FS);
        glUseProgram(g_boxProg);
        glUniformMatrix4fv(U(g_boxProg, "uVP"), 1, GL_FALSE, F.vp.m);
        glBindVertexArray(g_emptyVao);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        for (int i : inView) {
            ChunkLod& L = g_lod[i];
            if (L.queryPending) continue;
            if (!L.query) glGenQueries(1, &L.query);
            int cx = i % NCX, cz = (i / NCX) % NCZ, cy = i / (NCX * NCZ);
            glUniform3f(U(g_boxProg, "uMin"), cx * CS - 0.5f, cy * CS - 0.5f, cz * CS - 0.5f);
            glUniform3f(U(g_boxProg, "uMax"), cx * CS + CS + 0.5f, cy * CS + CS + 0.5f, cz * CS + CS + 0.5f);
            glBeginQuery(GL_ANY_SAMPLES_PASSED, L.query);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 14);
            glEndQuery(GL_ANY_SAMPLES_PASSED);
            L.queryPending = true;
            g_lastQuery = L.query;
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        glEnable(GL_CULL_FACE);
        glBindVertexArray(0);
        setCommon(g_prog);
    }
    glUniform1i(U(g_prog, "uMode"), 1);
    for (auto& b : g_bodies) {
        if (b->dead) continue;
        if (!fr.visible(b->aabbMin.x - 1, b->aabbMin.y - 1, b->aabbMin.z - 1, b->aabbMax.x + 1, b->aabbMax.y + 1, b->aabbMax.z + 1)) continue;
        M4 model = m4FromRigid(b->pos, b->R, b->com);
        glUniformMatrix4fv(U(g_prog, "uModel"), 1, GL_FALSE, model.m);
        meshDraw(b->vao, b->nverts);
    }
    if (!g_inst.empty()) {
        setCommon(g_instProg);
        glUniform1i(U(g_instProg, "uMode"), 2);
        glBindVertexArray(g_cubeVao);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 36, (GLsizei)g_inst.size());
    }
    // transparent glass: blended over what is behind it, back to front; it keeps the depth and
    // normals of the scene behind it (fog, AO and reflections belong to what you see through it)
    {
        glUseProgram(g_prog);
        glUniform1i(U(g_prog, "uGlass"), 1);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glUniform1i(U(g_prog, "uMode"), 0);
        M4 ident = m4Identity();
        glUniformMatrix4fv(U(g_prog, "uModel"), 1, GL_FALSE, ident.m);
        for (int k = (int)g_glassOrder.size() - 1; k >= 0; k--) {  // back to front: one chunk at a time
            g_md.addAll(chunkMesh(g_glassOrder[k]));
            g_md.flush();
        }
        glUniform1i(U(g_prog, "uMode"), 1);
        for (auto& b : g_bodies) {
            if (b->dead || !b->hasGlass) continue;
            if (!fr.visible(b->aabbMin.x - 1, b->aabbMin.y - 1, b->aabbMin.z - 1, b->aabbMax.x + 1, b->aabbMax.y + 1, b->aabbMax.z + 1)) continue;
            M4 model = m4FromRigid(b->pos, b->R, b->com);
            glUniformMatrix4fv(U(g_prog, "uModel"), 1, GL_FALSE, model.m);
            meshDraw(b->vao, b->nverts);
        }
        glUniform1i(U(g_prog, "uGlass"), 0);
        glDepthMask(GL_TRUE);
        glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
    }
    if (g_waterN || g_liqN) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisablei(GL_BLEND, 1);  // the water's normal / reflectivity replace what is below it
        glDisable(GL_CULL_FACE);
        setCommon(g_waterProg);
        if (g_waterN) {
            glBindVertexArray(g_waterVao);
            glVertexAttrib1f(1, 0.f);
            glVertexAttrib3f(2, 0.f, 1.f, 0.f);
            glDrawArrays(GL_TRIANGLES, 0, g_waterN);
        }
        if (g_liqN) {
            glBindVertexArray(g_liqVao);
            glDrawArrays(GL_TRIANGLES, 0, g_liqN);
        }
        glDisable(GL_BLEND);
    }
    unbindSamplers();
    glDisable(GL_CULL_FACE);

    // depth copy: later passes sample it while the G-buffer depth stays attached for depth testing
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_gFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_depthCopyFbo);
    glBlitFramebuffer(0, 0, g_tw, g_th, 0, 0, g_tw, g_th, GL_DEPTH_BUFFER_BIT, GL_NEAREST);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    bindTex(5, g_gColor);
    bindTex(6, g_gNormal);
    bindTex(7, g_depthCopy);
    bindTex(1, g_voxTex, GL_TEXTURE_3D);

    tqMark(TQ_AO_SSR);
    // ---- SSAO (half resolution) + depth-aware blur
    bool useAO = S.ssao && S.quality > 0;
    if (useAO) {
        postBegin(g_ssaoProg, &g_aoT, g_aoT.w, g_aoT.h);
        fullscreen();
        postBegin(g_blurAOProg, &g_aoBlurT, g_aoBlurT.w, g_aoBlurT.h);
        glUniform1i(U(g_blurAOProg, "uAO"), 3);
        bindTex(3, g_aoT.tex);
        fullscreen();
    }
    // ---- reflections: ray marched at half resolution (quarter when dynamic quality is low)
    bool useSSR = S.ssr && S.quality > 0;
    Target& ssrT = g_dynLevel >= 2 ? g_ssrQT : g_ssrT;
    if (useSSR) {
        postBegin(g_ssrProg, &ssrT, ssrT.w, ssrT.h);
        fullscreen();
    }
    // ---- composite: AO + reflections
    postBegin(g_compProg, &g_compT, g_tw, g_th);
    glUniform1i(U(g_compProg, "uAO"), 3);
    glUniform1i(U(g_compProg, "uSSRTex"), 4);
    glUniform1i(U(g_compProg, "uUseAO"), useAO ? 1 : 0);
    glUniform1i(U(g_compProg, "uSSR"), useSSR ? 1 : 0);
    bindTex(3, g_aoBlurT.tex);
    bindTex(4, ssrT.tex);
    fullscreen();
    bindTex(4, 0);

    tqMark(TQ_PART);
    // ---- lines and particles on top of the composite (scene depth test, no depth writes)
    glEnable(GL_DEPTH_TEST);
    glUseProgram(0);
    glBindVertexArray(0);
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(F.vp.m);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    V3 hand = F.eye + F.fwd * 2.4f + F.right * 1.2f - F.up * 1.1f;
    if (g_beamOn) {
        glLineWidth(curTool() == T_LASER ? 3.f : 2.f);
        glBegin(GL_LINES);
        if (curTool() == T_LASER) glColor3f(6.f, 0.6f, 0.4f);
        else glColor3f(0.6f, 1.6f, 3.f);
        glVertex3f(hand.x, hand.y, hand.z);
        glVertex3f(g_beamEnd.x, g_beamEnd.y, g_beamEnd.z);
        glEnd();
    }
    glLineWidth(2.f);
    if (g_state == GS_PLAY && (g_plankStarted || g_ropeStage)) {
        RayHit h;
        V3 tgt = raycastAll(F.eye, F.fwd, 70.f, h) ? h.pos : F.eye + F.fwd * 25.f;
        V3 from = g_plankA;
        if (g_ropeStage) {
            Body* rb = g_ropeBody ? findBody(g_ropeBody) : nullptr;
            from = rb ? rb->toWorld(g_ropeA) : g_ropeA;
        }
        bool ok = length(tgt - from) <= 80.f;
        glLineWidth(3.f);
        glBegin(GL_LINES);
        glColor3f(ok ? 0.8f : 2.f, ok ? 2.f : 0.6f, 0.8f);
        glVertex3f(from.x, from.y, from.z);
        glVertex3f(tgt.x, tgt.y, tgt.z);
        glEnd();
    }
    if (editor) editorDrawWorld(F.vp.m);
    drawRain(F.eye, rdt);

    // soft particles: smoke (alpha blended, sorted back to front) and fire (additive)
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    setCommon(g_bbProg);
    glUniform1i(U(g_bbProg, "uDepth"), 7);
    glUniform2f(U(g_bbProg, "uScreen"), (float)g_tw, (float)g_th);
    bindShadowUnits();
    glBindVertexArray(g_bbVao);
    if (!g_smokeInst.empty()) {
        glBindBuffer(GL_ARRAY_BUFFER, g_bbInstVbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(g_smokeInst.size() * sizeof(Inst)), g_smokeInst.data(), GL_STREAM_DRAW);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUniform1f(U(g_bbProg, "uAdd"), 0.f);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, (GLsizei)g_smokeInst.size());
    }
    if (!g_fireInst.empty()) {
        glBindBuffer(GL_ARRAY_BUFFER, g_bbInstVbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(g_fireInst.size() * sizeof(Inst)), g_fireInst.data(), GL_STREAM_DRAW);
        glBlendFunc(GL_ONE, GL_ONE);
        glUniform1f(U(g_bbProg, "uAdd"), 1.f);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, (GLsizei)g_fireInst.size());
    }
    unbindSamplers();
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);

    tqMark(TQ_FOG);
    // ---- volumetric fog: ray marched at half resolution, applied at full resolution
    Target& fogLo = g_dynLevel >= 1 ? g_fogQT : g_fogHalfT;
    postBegin(g_fogProg, &fogLo, fogLo.w, fogLo.h);
    glUniform1i(U(g_fogProg, "uVol"), (S.volumetric && S.quality > 0) ? 1 : 0);
    bindShadowUnits();
    fullscreen();
    unbindSamplers();
    bindTex(5, g_compT.tex);
    bool mblur = S.motionBlur && g_prevVPok && g_state == GS_PLAY;
    postBegin(g_fogApplyProg, mblur ? &g_mbT : &g_fogT, g_tw, g_th);
    glUniform1i(U(g_fogApplyProg, "uFogTex"), 3);
    glUniform1i(U(g_fogApplyProg, "uFogDepth"), 7);
    bindTex(3, fogLo.tex);
    fullscreen();
    if (mblur) {
        postBegin(g_mblurProg, &g_fogT, g_tw, g_th);
        glUniform1i(U(g_mblurProg, "uSrc"), 3);
        glUniformMatrix4fv(U(g_mblurProg, "uPrevVP"), 1, GL_FALSE, g_prevVP.m);
        // scaled to a 1/60 s exposure, so the smear does not depend on the frame rate
        glUniform1f(U(g_mblurProg, "uStrength"), std::min(1.5f, (1.f / 60.f) / std::max(0.004f, rdt)) * 0.45f);
        bindTex(3, g_mbT.tex);
        fullscreen();
    }
    g_prevVP = F.vpNoJ;
    g_prevVPok = true;

    tqMark(TQ_VM);
    // ---- first-person tool, drawn over everything
    bool vmDrawn = g_state != GS_MENU && !editor && !P.fly && P.vehicle < 0;
    if (vmDrawn) {
        buildViewModel(F.eye, P.yaw, P.pitch);
        glBindFramebuffer(GL_FRAMEBUFFER, g_fogT.fbo);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        setCommon(g_instProg);
        glUniform1i(U(g_instProg, "uMode"), 2);
        glUniform1f(U(g_instProg, "uGI"), 0.f);
        bindShadowUnits();
        glBindBuffer(GL_ARRAY_BUFFER, g_instVbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr_t)(g_vmInst.size() * sizeof(Inst)), g_vmInst.data(), GL_STREAM_DRAW);
        glBindVertexArray(g_cubeVao);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 36, (GLsizei)g_vmInst.size());
        unbindSamplers();
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask(GL_FALSE);

    tqMark(TQ_POST);
    // ---- bloom: threshold + downsample chain, then additive upsampling
    if (S.bloom) {
        GLuint src = g_fogT.tex;
        int sw = g_tw, sh = g_th;
        for (int i = 0; i < 6; i++) {
            postBegin(g_brightProg, &g_bloomT[i], g_bloomT[i].w, g_bloomT[i].h);
            glUniform1i(U(g_brightProg, "uSrc"), 3);
            glUniform1f(U(g_brightProg, "uThresh"), i == 0 ? 1.0f : 0.f);
            glUniform2f(U(g_brightProg, "uTexel"), 1.f / sw, 1.f / sh);
            bindTex(3, src);
            fullscreen();
            src = g_bloomT[i].tex;
            sw = g_bloomT[i].w;
            sh = g_bloomT[i].h;
        }
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int i = 5; i > 0; i--) {
            postBegin(g_upProg, &g_bloomT[i - 1], g_bloomT[i - 1].w, g_bloomT[i - 1].h);
            glUniform1i(U(g_upProg, "uSrc"), 3);
            glUniform2f(U(g_upProg, "uTexel"), 1.f / g_bloomT[i].w, 1.f / g_bloomT[i].h);
            bindTex(3, g_bloomT[i].tex);
            fullscreen();
        }
        glDisable(GL_BLEND);
    }
    // ---- tone mapping + grading
    bindTex(5, g_fogT.tex);
    postBegin(g_toneProg, &g_ldrT, g_tw, g_th);
    glUniform1i(U(g_toneProg, "uBloom"), 3);
    bindTex(3, g_bloomT[0].tex);
    glUniform1f(U(g_toneProg, "uBloomK"), S.bloom ? 0.09f : 0.f);
    glUniform1f(U(g_toneProg, "uExposure"), S.exposure * (0.85f + 0.9f * E.night));
    glUniform1f(U(g_toneProg, "uWarm"), 1.f - E.night);
    fullscreen();
    // ---- TAA (history ping-pong), then FXAA or a light sharpen into the window
    GLuint finalTex = g_ldrT.tex;
    static int lastState = -1;
    if (g_state != lastState) g_taaReset = true;  // menu <-> game <-> editor: the old history is unrelated
    lastState = g_state;
    if (taa) {
        Target& dst = g_taaT[g_taaCur];
        bindTex(5, g_ldrT.tex);
        postBegin(g_taaProg, &dst, g_tw, g_th);
        glUniform1i(U(g_taaProg, "uHist"), 3);
        glUniform1i(U(g_taaProg, "uVMDepth"), 4);
        glUniform1i(U(g_taaProg, "uVM"), vmDrawn ? 1 : 0);
        glUniform1i(U(g_taaProg, "uReset"), g_taaReset ? 1 : 0);
        glUniformMatrix4fv(U(g_taaProg, "uPrevVP"), 1, GL_FALSE, g_taaPrevVP.m);
        bindTex(3, g_taaT[1 - g_taaCur].tex);
        bindTex(4, g_gDepth);
        fullscreen();
        bindTex(4, 0);
        finalTex = dst.tex;
        g_taaCur = 1 - g_taaCur;
        g_taaReset = false;
    } else g_taaReset = true;
    g_taaPrevVP = F.vpNoJ;
    bindTex(5, finalTex);
    postBegin(g_fxaaProg, nullptr, g_w, g_h);
    glUniform2f(U(g_fxaaProg, "uTexel"), 1.f / g_tw, 1.f / g_th);
    glUniform1i(U(g_fxaaProg, "uAA"), (S.aa && !taa) ? 1 : 0);
    glUniform1f(U(g_fxaaProg, "uSharp"), taa ? 0.14f : 0.f);
    fullscreen();
    tqMark(TQ_N);
    g_tqUsed[g_tqFrame % 3] = true;
    g_tqFrame++;

    glUseProgram(0);
    glBindVertexArray(0);
    for (int u = 9; u >= 0; u--) {
        glActiveTexture(GL_TEXTURE0 + u);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindTexture(GL_TEXTURE_3D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
}
