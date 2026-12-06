#include "mesh3d.h"
#include "../serialize/json.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace dcore {

namespace {

constexpr float kPi = 3.14159265358979323846f;

std::string lowerExt(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

std::string trimStr(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

uint32_t readU32LE(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint16_t readU16LE(const uint8_t* p) {
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}
float readF32LE(const uint8_t* p) {
    float f = 0.f;
    std::memcpy(&f, p, 4);
    return f;
}

// Matriz 4x4 en orden de columnas (como glTF).
using Mat4 = std::array<float, 16>;

Mat4 mat4Identity() {
    return {1,0,0,0,  0,1,0,0,  0,0,1,0,  0,0,0,1};
}

Mat4 mat4Mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            float s = 0.f;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + row] * b[col * 4 + k];
            r[col * 4 + row] = s;
        }
    return r;
}

Mat4 mat4FromTRS(const float t[3], const float q[4], const float s[3]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;
    Mat4 m = mat4Identity();
    m[0]  = (1.f - 2.f * (yy + zz)) * s[0];
    m[1]  = (2.f * (xy + wz)) * s[0];
    m[2]  = (2.f * (xz - wy)) * s[0];
    m[4]  = (2.f * (xy - wz)) * s[1];
    m[5]  = (1.f - 2.f * (xx + zz)) * s[1];
    m[6]  = (2.f * (yz + wx)) * s[1];
    m[8]  = (2.f * (xz + wy)) * s[2];
    m[9]  = (2.f * (yz - wx)) * s[2];
    m[10] = (1.f - 2.f * (xx + yy)) * s[2];
    m[12] = t[0]; m[13] = t[1]; m[14] = t[2];
    return m;
}

void transformPoint(const Mat4& m, float x, float y, float z, float& ox, float& oy, float& oz) {
    ox = m[0] * x + m[4] * y + m[8]  * z + m[12];
    oy = m[1] * x + m[5] * y + m[9]  * z + m[13];
    oz = m[2] * x + m[6] * y + m[10] * z + m[14];
}

void transformNormal(const Mat4& m, float x, float y, float z, float& ox, float& oy, float& oz) {
    ox = m[0] * x + m[4] * y + m[8]  * z;
    oy = m[1] * x + m[5] * y + m[9]  * z;
    oz = m[2] * x + m[6] * y + m[10] * z;
    const float len = std::sqrt(ox * ox + oy * oy + oz * oz);
    if (len > 1e-6f) { ox /= len; oy /= len; oz /= len; }
}

void parseMtlFile(const std::filesystem::path& mtlPath,
                  std::vector<MeshMaterial>& materials,
                  std::unordered_map<std::string, int>& nameToIdx) {
    std::ifstream in(mtlPath);
    if (!in) return;
    int cur = -1;
    std::string line;
    while (std::getline(in, line)) {
        line = trimStr(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string key;
        ss >> key;
        if (key == "newmtl") {
            std::string name;
            std::getline(ss, name);
            name = trimStr(name);
            cur = int(materials.size());
            MeshMaterial mat;
            mat.name = name;
            materials.push_back(mat);
            nameToIdx[name] = cur;
        } else if (cur >= 0) {
            auto& mat = materials[size_t(cur)];
            if (key == "Kd") {
                ss >> mat.baseColor[0] >> mat.baseColor[1] >> mat.baseColor[2];
            } else if (key == "d") {
                ss >> mat.baseColor[3];
            } else if (key == "Ns") {
                float ns = 32.f;
                ss >> ns;
                mat.roughness = std::clamp(1.f - std::sqrt(std::max(0.f, ns) / 1000.f), 0.08f, 0.95f);
            } else if (key == "Pm") {
                ss >> mat.metallic;
            } else if (key == "Pr") {
                ss >> mat.roughness;
            } else if (key == "map_Kd") {
                std::string tex;
                std::getline(ss, tex);
                tex = trimStr(tex);
                if (!tex.empty()) {
                    std::filesystem::path p(tex);
                    if (p.is_relative()) p = mtlPath.parent_path() / p;
                    mat.texturePath = p.string();
                }
            }
        }
    }
}

} // namespace

void normalizeMesh3D(Mesh3D& mesh) {
    if (mesh.vertices.empty()) return;
    float minX = std::numeric_limits<float>::max(), minY = minX, minZ = minX;
    float maxX = std::numeric_limits<float>::lowest(), maxY = maxX, maxZ = maxX;
    for (const auto& v : mesh.vertices) {
        minX = std::min(minX, v.px); maxX = std::max(maxX, v.px);
        minY = std::min(minY, v.py); maxY = std::max(maxY, v.py);
        minZ = std::min(minZ, v.pz); maxZ = std::max(maxZ, v.pz);
    }
    const float cx = 0.5f * (minX + maxX);
    const float cy = 0.5f * (minY + maxY);
    const float cz = 0.5f * (minZ + maxZ);
    const float span = std::max({maxX - minX, maxY - minY, maxZ - minZ, 1e-5f});
    const float inv = 1.0f / span;
    for (auto& v : mesh.vertices) {
        v.px = (v.px - cx) * inv;
        v.py = (v.py - cy) * inv;
        v.pz = (v.pz - cz) * inv;
    }
}

void computeSmoothNormals(Mesh3D& mesh);

void simplifyMesh3D(Mesh3D& mesh, size_t maxTriangles) {
    if (mesh.triangleCount() <= maxTriangles || mesh.vertices.empty() || maxTriangles == 0) return;

    float minX = std::numeric_limits<float>::max(), minY = minX, minZ = minX;
    float maxX = std::numeric_limits<float>::lowest(), maxY = maxX, maxZ = maxX;
    for (const auto& v : mesh.vertices) {
        minX = std::min(minX, v.px); maxX = std::max(maxX, v.px);
        minY = std::min(minY, v.py); maxY = std::max(maxY, v.py);
        minZ = std::min(minZ, v.pz); maxZ = std::max(maxZ, v.pz);
    }
    const float spanX = std::max(maxX - minX, 1e-5f);
    const float spanY = std::max(maxY - minY, 1e-5f);
    const float spanZ = std::max(maxZ - minZ, 1e-5f);
    const float maxSpan = std::max({spanX, spanY, spanZ});

    auto clusterAtGrid = [&](const Mesh3D& src, uint32_t gridRes) -> Mesh3D {
        const uint32_t clampedGrid = std::min<uint32_t>(gridRes, 4095);
        const float invCell = float(clampedGrid) / maxSpan;
        struct PosAccum {
            double sx = 0, sy = 0, sz = 0;
            uint32_t count = 0;
        };
        struct Accum {
            uint64_t posKey = 0;
            double nx = 0, ny = 0, nz = 0;
            double u = 0, v = 0;
            uint32_t count = 0;
        };

        auto spatialKey = [&](const MeshVertex& mv) -> uint64_t {
            const uint64_t ix = uint64_t(std::clamp(int((mv.px - minX) * invCell), 0, int(clampedGrid)));
            const uint64_t iy = uint64_t(std::clamp(int((mv.py - minY) * invCell), 0, int(clampedGrid)));
            const uint64_t iz = uint64_t(std::clamp(int((mv.pz - minZ) * invCell), 0, int(clampedGrid)));
            return (ix << 24) | (iy << 12) | iz;
        };

        // Paso 1: posición espacial ÚNICA compartida por celda pura (ix,iy,iz),
        // garantizando que vértices de distintas islas UV en una misma costura
        // colapsen exactamente al mismo punto 3D sin abrir grietas.
        std::unordered_map<uint64_t, PosAccum> spatialPos;
        spatialPos.reserve(std::min<size_t>(src.vertices.size(), maxTriangles));
        for (const auto& mv : src.vertices) {
            PosAccum& pa = spatialPos[spatialKey(mv)];
            pa.sx += mv.px;
            pa.sy += mv.py;
            pa.sz += mv.pz;
            ++pa.count;
        }

        Mesh3D out;
        out.materials = src.materials;
        out.vertices.reserve(std::min<size_t>(src.vertices.size(), maxTriangles));
        out.indices.reserve(std::min<size_t>(src.indices.size(), maxTriangles * 3));

        std::vector<MeshSubmesh> submeshes = src.submeshes;
        if (submeshes.empty() && src.indices.size() >= 3)
            submeshes.push_back({0, uint32_t(src.indices.size()), 0});

        // Paso 2: clustering por (celda espacial + cubo UV) conservando UVs/normales por isla,
        // pero leyendo la posición final exclusivamente de spatialPos[posKey].
        for (size_t smIdx = 0; smIdx < submeshes.size(); ++smIdx) {
            const auto& sm = submeshes[smIdx];
            const uint32_t endIdx = std::min<uint32_t>(uint32_t(src.indices.size()), sm.firstIndex + sm.indexCount);
            if (endIdx <= sm.firstIndex + 2) continue;

            std::unordered_map<uint64_t, uint32_t> cellToVert;
            std::vector<Accum> accums;
            const uint32_t vertBase = uint32_t(out.vertices.size());

            auto cellKey = [&](const MeshVertex& mv, uint64_t pKey) -> uint64_t {
                const float fu = mv.u - std::floor(mv.u);
                const float fv = mv.v - std::floor(mv.v);
                const uint64_t iu = uint64_t(std::clamp(int(fu * 32.f), 0, 31));
                const uint64_t iv = uint64_t(std::clamp(int(fv * 32.f), 0, 31));
                return (pKey << 10) | (iu << 5) | iv;
            };

            auto mapVert = [&](uint32_t origIdx, uint64_t pKey) -> uint32_t {
                const MeshVertex& mv = src.vertices[origIdx];
                const uint64_t key = cellKey(mv, pKey);
                auto it = cellToVert.find(key);
                uint32_t localIdx = 0;
                if (it == cellToVert.end()) {
                    localIdx = uint32_t(accums.size());
                    cellToVert.emplace(key, localIdx);
                    accums.push_back(Accum{pKey});
                } else {
                    localIdx = it->second;
                }
                Accum& a = accums[localIdx];
                a.nx += mv.nx; a.ny += mv.ny; a.nz += mv.nz;
                a.u += mv.u;   a.v += mv.v;
                ++a.count;
                return vertBase + localIdx;
            };

            MeshSubmesh outSm;
            outSm.firstIndex = uint32_t(out.indices.size());
            outSm.materialIndex = sm.materialIndex;

            const size_t nv = src.vertices.size();
            for (uint32_t i = sm.firstIndex; i + 2 < endIdx; i += 3) {
                const uint32_t i0 = src.indices[i], i1 = src.indices[i + 1], i2 = src.indices[i + 2];
                if (i0 >= nv || i1 >= nv || i2 >= nv) continue;
                const uint64_t k0 = spatialKey(src.vertices[i0]);
                const uint64_t k1 = spatialKey(src.vertices[i1]);
                const uint64_t k2 = spatialKey(src.vertices[i2]);
                if (k0 == k1 || k1 == k2 || k2 == k0) continue;
                const uint32_t o0 = mapVert(i0, k0);
                const uint32_t o1 = mapVert(i1, k1);
                const uint32_t o2 = mapVert(i2, k2);
                out.indices.push_back(o0);
                out.indices.push_back(o1);
                out.indices.push_back(o2);
            }

            outSm.indexCount = uint32_t(out.indices.size()) - outSm.firstIndex;
            out.vertices.reserve(out.vertices.size() + accums.size());
            for (const auto& a : accums) {
                const float invC = a.count > 0 ? 1.f / float(a.count) : 1.f;
                const auto spIt = spatialPos.find(a.posKey);
                MeshVertex v{};
                if (spIt != spatialPos.end() && spIt->second.count > 0) {
                    const float invP = 1.f / float(spIt->second.count);
                    v.px = float(spIt->second.sx) * invP;
                    v.py = float(spIt->second.sy) * invP;
                    v.pz = float(spIt->second.sz) * invP;
                }
                const float nlen = std::sqrt(float(a.nx * a.nx + a.ny * a.ny + a.nz * a.nz));
                if (nlen > 1e-6f) {
                    v.nx = float(a.nx) / nlen;
                    v.ny = float(a.ny) / nlen;
                    v.nz = float(a.nz) / nlen;
                } else {
                    v.nz = 1.f;
                }
                v.u = float(a.u) * invC;
                v.v = float(a.v) * invC;
                out.vertices.push_back(v);
            }
            if (outSm.indexCount >= 3) out.submeshes.push_back(outSm);
        }
        return out;
    };

    uint32_t grid = (mesh.triangleCount() > 1500000) ? 420 : 520;
    Mesh3D res = clusterAtGrid(mesh, grid);
    for (int pass = 0; pass < 3 && res.triangleCount() > maxTriangles && grid > 48; ++pass) {
        const double ratio = std::sqrt(double(maxTriangles) / double(std::max<size_t>(1, res.triangleCount())));
        grid = std::max<uint32_t>(48, uint32_t(double(grid) * ratio * 0.90));
        res = clusterAtGrid(mesh, grid);
    }
    if (!res.empty()) mesh = std::move(res);
}

void computeSmoothNormals(Mesh3D& mesh) {
    for (auto& v : mesh.vertices) { v.nx = 0.f; v.ny = 0.f; v.nz = 0.f; }
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const uint32_t i0 = mesh.indices[i], i1 = mesh.indices[i + 1], i2 = mesh.indices[i + 2];
        if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) continue;
        const auto& a = mesh.vertices[i0];
        const auto& b = mesh.vertices[i1];
        const auto& c = mesh.vertices[i2];
        const float ux = b.px - a.px, uy = b.py - a.py, uz = b.pz - a.pz;
        const float vx = c.px - a.px, vy = c.py - a.py, vz = c.pz - a.pz;
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;
        mesh.vertices[i0].nx += nx; mesh.vertices[i0].ny += ny; mesh.vertices[i0].nz += nz;
        mesh.vertices[i1].nx += nx; mesh.vertices[i1].ny += ny; mesh.vertices[i1].nz += nz;
        mesh.vertices[i2].nx += nx; mesh.vertices[i2].ny += ny; mesh.vertices[i2].nz += nz;
    }
    for (auto& v : mesh.vertices) {
        const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        if (len > 1e-6f) { v.nx /= len; v.ny /= len; v.nz /= len; }
        else { v.nx = 0.f; v.ny = 0.f; v.nz = 1.f; }
    }
}

bool loadObjMesh(const std::string& path, Mesh3D* out, std::string* error) {
    if (!out) return false;
    *out = Mesh3D{};
    std::ifstream in(path);
    if (!in) {
        if (error) *error = "No se pudo abrir el archivo OBJ: " + path;
        return false;
    }

    std::vector<std::array<float, 3>> pos;
    std::vector<std::array<float, 3>> norm;
    std::vector<std::array<float, 2>> uv;
    {
        MeshMaterial defMat;
        defMat.name = "default";
        out->materials.push_back(std::move(defMat));
    }
    std::unordered_map<std::string, int> matMap{{"default", 0}};
    int activeMat = 0;
    bool hasNormals = false;

    std::unordered_map<int, std::vector<uint32_t>> matIndices;
    std::string line;
    const auto baseDir = std::filesystem::path(path).parent_path();

    auto resolveIdx = [](int idx, size_t count) -> int {
        if (idx > 0) return idx - 1;
        if (idx < 0) return int(count) + idx;
        return -1;
    };

    while (std::getline(in, line)) {
        line = trimStr(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string key;
        ss >> key;
        if (key == "v") {
            float x = 0, y = 0, z = 0;
            ss >> x >> y >> z;
            pos.push_back({x, y, z});
        } else if (key == "vn") {
            float x = 0, y = 0, z = 1;
            ss >> x >> y >> z;
            norm.push_back({x, y, z});
        } else if (key == "vt") {
            float u = 0, v = 0;
            ss >> u >> v;
            uv.push_back({u, 1.f - v});   // V hacia abajo para QImage
        } else if (key == "mtllib") {
            std::string mtl;
            std::getline(ss, mtl);
            mtl = trimStr(mtl);
            if (!mtl.empty()) parseMtlFile(baseDir / mtl, out->materials, matMap);
        } else if (key == "usemtl") {
            std::string name;
            std::getline(ss, name);
            name = trimStr(name);
            auto it = matMap.find(name);
            activeMat = (it != matMap.end()) ? it->second : 0;
        } else if (key == "f") {
            std::vector<uint32_t> faceVerts;
            std::string tok;
            while (ss >> tok) {
                int vi = 0, ti = 0, ni = 0;
                const size_t s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vi = std::stoi(tok);
                } else {
                    vi = std::stoi(tok.substr(0, s1));
                    const size_t s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        if (s1 + 1 < tok.size()) ti = std::stoi(tok.substr(s1 + 1));
                    } else {
                        if (s2 > s1 + 1) ti = std::stoi(tok.substr(s1 + 1, s2 - s1 - 1));
                        if (s2 + 1 < tok.size()) ni = std::stoi(tok.substr(s2 + 1));
                    }
                }
                const int pi = resolveIdx(vi, pos.size());
                if (pi < 0 || size_t(pi) >= pos.size()) continue;
                MeshVertex v{};
                v.px = pos[size_t(pi)][0];
                v.py = pos[size_t(pi)][1];
                v.pz = pos[size_t(pi)][2];
                const int uvi = resolveIdx(ti, uv.size());
                if (uvi >= 0 && size_t(uvi) < uv.size()) {
                    v.u = uv[size_t(uvi)][0];
                    v.v = uv[size_t(uvi)][1];
                }
                const int nri = resolveIdx(ni, norm.size());
                if (nri >= 0 && size_t(nri) < norm.size()) {
                    v.nx = norm[size_t(nri)][0];
                    v.ny = norm[size_t(nri)][1];
                    v.nz = norm[size_t(nri)][2];
                    hasNormals = true;
                }
                faceVerts.push_back(uint32_t(out->vertices.size()));
                out->vertices.push_back(v);
            }
            // Triangulación en abanico para polígonos de N vértices
            auto& bucket = matIndices[activeMat];
            for (size_t i = 1; i + 1 < faceVerts.size(); ++i) {
                bucket.push_back(faceVerts[0]);
                bucket.push_back(faceVerts[i]);
                bucket.push_back(faceVerts[i + 1]);
            }
        }
    }

    for (auto& [matIdx, idxs] : matIndices) {
        if (idxs.empty()) continue;
        MeshSubmesh sm;
        sm.firstIndex = uint32_t(out->indices.size());
        sm.indexCount = uint32_t(idxs.size());
        sm.materialIndex = matIdx;
        out->indices.insert(out->indices.end(), idxs.begin(), idxs.end());
        out->submeshes.push_back(sm);
    }

    if (out->empty()) {
        if (error) *error = "El archivo OBJ no contiene geometría válida.";
        return false;
    }
    normalizeMesh3D(*out);
    if (!hasNormals) computeSmoothNormals(*out);
    simplifyMesh3D(*out);
    return true;
}

bool loadGlbMesh(const std::string& path, Mesh3D* out, std::string* error) {
    if (!out) return false;
    *out = Mesh3D{};
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "No se pudo abrir el archivo GLB: " + path;
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 20 || readU32LE(bytes.data()) != 0x46546C67u) {
        if (error) *error = "Cabecera GLB inválida.";
        return false;
    }
    const uint32_t version = readU32LE(bytes.data() + 4);
    if (version != 2) {
        if (error) *error = "Solo se admite glTF 2.0 binario (.glb).";
        return false;
    }

    std::string jsonStr;
    const uint8_t* binData = nullptr;
    size_t binSize = 0;
    size_t off = 12;
    while (off + 8 <= bytes.size()) {
        const uint32_t chunkLen = readU32LE(bytes.data() + off);
        const uint32_t chunkType = readU32LE(bytes.data() + off + 4);
        off += 8;
        if (off + chunkLen > bytes.size()) break;
        if (chunkType == 0x4E4F534Au) {        // JSON
            jsonStr.assign(reinterpret_cast<const char*>(bytes.data() + off), chunkLen);
        } else if (chunkType == 0x004E4942u) { // BIN
            binData = bytes.data() + off;
            binSize = chunkLen;
        }
        off += chunkLen;
    }
    if (jsonStr.empty() || !binData) {
        if (error) *error = "El archivo GLB no tiene bloques JSON/BIN.";
        return false;
    }

    json::Value root;
    try {
        root = json::parse(jsonStr);
    } catch (const std::exception& e) {
        if (error) *error = std::string("JSON GLB inválido: ") + e.what();
        return false;
    }

    const auto* bufferViews = root.find("bufferViews");
    const auto* accessors = root.find("accessors");
    const auto* meshes = root.find("meshes");
    if (!bufferViews || !accessors || !meshes) {
        if (error) *error = "El GLB no contiene mallas.";
        return false;
    }

    // Imágenes embebidas
    std::vector<std::vector<uint8_t>> images;
    if (const auto* imgs = root.find("images")) {
        for (const auto& im : imgs->arr) {
            std::vector<uint8_t> data;
            if (const auto* bvIdx = im.find("bufferView")) {
                const size_t bi = size_t(bvIdx->asNum());
                if (bi < bufferViews->arr.size()) {
                    const auto& bv = bufferViews->arr[bi];
                    const size_t boff = bv.find("byteOffset") ? size_t(bv.find("byteOffset")->asNum()) : 0;
                    const size_t blen = bv.find("byteLength") ? size_t(bv.find("byteLength")->asNum()) : 0;
                    if (boff + blen <= binSize)
                        data.assign(binData + boff, binData + boff + blen);
                }
            }
            images.push_back(std::move(data));
        }
    }

    std::vector<int> textureToImage;
    if (const auto* texs = root.find("textures")) {
        for (const auto& tx : texs->arr) {
            const auto* src = tx.find("source");
            textureToImage.push_back(src ? int(src->asNum()) : -1);
        }
    }

    // Materiales PBR
    if (const auto* mats = root.find("materials")) {
        for (const auto& m : mats->arr) {
            MeshMaterial mat;
            mat.baseColor[0] = 1.f; mat.baseColor[1] = 1.f; mat.baseColor[2] = 1.f; mat.baseColor[3] = 1.f;
            mat.metallic = 0.05f;
            mat.roughness = 0.55f;
            if (const auto* n = m.find("name")) mat.name = n->asStr();
            if (const auto* pbr = m.find("pbrMetallicRoughness")) {
                if (const auto* bcf = pbr->find("baseColorFactor"); bcf && bcf->arr.size() >= 4) {
                    for (int k = 0; k < 4; ++k) mat.baseColor[k] = float(bcf->arr[size_t(k)].asNum());
                }
                if (const auto* mf = pbr->find("metallicFactor")) mat.metallic = float(mf->asNum());
                if (const auto* rf = pbr->find("roughnessFactor")) mat.roughness = float(rf->asNum());
                if (const auto* bct = pbr->find("baseColorTexture")) {
                    if (const auto* ti = bct->find("index")) {
                        const size_t idx = size_t(ti->asNum());
                        if (idx < textureToImage.size()) {
                            const int imgIdx = textureToImage[idx];
                            if (imgIdx >= 0 && size_t(imgIdx) < images.size())
                                mat.embeddedTexture = images[size_t(imgIdx)];
                        }
                    }
                }
            }
            out->materials.push_back(std::move(mat));
        }
    }
    if (out->materials.empty()) {
        MeshMaterial defMat;
        defMat.name = "default";
        out->materials.push_back(std::move(defMat));
    }

    struct AccessorView {
        const uint8_t* ptr = nullptr;
        size_t count = 0;
        size_t stride = 0;
        int compType = 0;
    };
    auto getAccessor = [&](int accIdx, int defaultElemBytes) -> AccessorView {
        AccessorView av;
        if (accIdx < 0 || size_t(accIdx) >= accessors->arr.size()) return av;
        const auto& acc = accessors->arr[size_t(accIdx)];
        const auto* bvNode = acc.find("bufferView");
        if (!bvNode) return av;
        const size_t bvi = size_t(bvNode->asNum());
        if (bvi >= bufferViews->arr.size()) return av;
        const auto& bv = bufferViews->arr[bvi];
        const size_t bvOff = bv.find("byteOffset") ? size_t(bv.find("byteOffset")->asNum()) : 0;
        const size_t accOff = acc.find("byteOffset") ? size_t(acc.find("byteOffset")->asNum()) : 0;
        const size_t count = acc.find("count") ? size_t(acc.find("count")->asNum()) : 0;
        const size_t stride = bv.find("byteStride") ? size_t(bv.find("byteStride")->asNum()) : size_t(defaultElemBytes);
        if (bvOff + accOff >= binSize) return av;
        av.ptr = binData + bvOff + accOff;
        av.count = count;
        av.stride = std::max<size_t>(stride, size_t(defaultElemBytes));
        av.compType = acc.find("componentType") ? int(acc.find("componentType")->asNum()) : 0;
        return av;
    };

    bool hasNormals = false;
    auto emitMesh = [&](int meshIdx, const Mat4& xform) {
        if (meshIdx < 0 || size_t(meshIdx) >= meshes->arr.size()) return;
        const auto* prims = meshes->arr[size_t(meshIdx)].find("primitives");
        if (!prims) return;
        for (const auto& pr : prims->arr) {
            const auto* attrs = pr.find("attributes");
            if (!attrs || !attrs->find("POSITION")) continue;
            const AccessorView posV = getAccessor(int(attrs->find("POSITION")->asNum()), 12);
            if (!posV.ptr || posV.count == 0) continue;
            const AccessorView normV = attrs->find("NORMAL") ? getAccessor(int(attrs->find("NORMAL")->asNum()), 12) : AccessorView{};
            const AccessorView uvV = attrs->find("TEXCOORD_0") ? getAccessor(int(attrs->find("TEXCOORD_0")->asNum()), 8) : AccessorView{};

            const uint32_t baseVert = uint32_t(out->vertices.size());
            out->vertices.reserve(out->vertices.size() + posV.count);
            for (size_t i = 0; i < posV.count; ++i) {
                const uint8_t* pp = posV.ptr + i * posV.stride;
                if (pp + 12 > binData + binSize) break;
                MeshVertex v{};
                transformPoint(xform, readF32LE(pp), readF32LE(pp + 4), readF32LE(pp + 8), v.px, v.py, v.pz);
                if (normV.ptr && i < normV.count && normV.ptr + i * normV.stride + 12 <= binData + binSize) {
                    const uint8_t* np = normV.ptr + i * normV.stride;
                    transformNormal(xform, readF32LE(np), readF32LE(np + 4), readF32LE(np + 8), v.nx, v.ny, v.nz);
                    hasNormals = true;
                }
                if (uvV.ptr && i < uvV.count && uvV.ptr + i * uvV.stride + 8 <= binData + binSize) {
                    const uint8_t* up = uvV.ptr + i * uvV.stride;
                    v.u = readF32LE(up);
                    v.v = readF32LE(up + 4);
                }
                out->vertices.push_back(v);
            }

            MeshSubmesh sm;
            sm.firstIndex = uint32_t(out->indices.size());
            sm.materialIndex = pr.find("material") ? int(pr.find("material")->asNum()) : 0;
            if (sm.materialIndex < 0 || size_t(sm.materialIndex) >= out->materials.size()) sm.materialIndex = 0;

            if (const auto* idxNode = pr.find("indices")) {
                const int accI = int(idxNode->asNum());
                const int compT = (accI >= 0 && size_t(accI) < accessors->arr.size() &&
                                   accessors->arr[size_t(accI)].find("componentType"))
                                      ? int(accessors->arr[size_t(accI)].find("componentType")->asNum())
                                      : 5123;
                const int elemB = compT == 5125 ? 4 : (compT == 5121 ? 1 : 2);
                const AccessorView idxV = getAccessor(accI, elemB);
                for (size_t i = 0; i < idxV.count; ++i) {
                    const uint8_t* ip = idxV.ptr + i * idxV.stride;
                    if (ip + elemB > binData + binSize) break;
                    const uint32_t idx = compT == 5125 ? readU32LE(ip)
                                       : (compT == 5121 ? uint32_t(*ip) : uint32_t(readU16LE(ip)));
                    out->indices.push_back(baseVert + idx);
                }
            } else {
                for (uint32_t i = 0; i < uint32_t(posV.count); ++i)
                    out->indices.push_back(baseVert + i);
            }
            sm.indexCount = uint32_t(out->indices.size()) - sm.firstIndex;
            if (sm.indexCount >= 3) out->submeshes.push_back(sm);
        }
    };

    const auto* nodes = root.find("nodes");
    if (nodes && !nodes->arr.empty()) {
        std::vector<bool> isChild(nodes->arr.size(), false);
        for (const auto& n : nodes->arr)
            if (const auto* ch = n.find("children"))
                for (const auto& c : ch->arr) {
                    const size_t ci = size_t(c.asNum());
                    if (ci < isChild.size()) isChild[ci] = true;
                }
        auto visit = [&](auto& self, size_t ni, const Mat4& parentM) -> void {
            if (ni >= nodes->arr.size()) return;
            const auto& n = nodes->arr[ni];
            Mat4 local = mat4Identity();
            if (const auto* mat = n.find("matrix"); mat && mat->arr.size() == 16) {
                for (size_t k = 0; k < 16; ++k) local[k] = float(mat->arr[k].asNum());
            } else {
                float t[3] = {0, 0, 0}, q[4] = {0, 0, 0, 1}, s[3] = {1, 1, 1};
                if (const auto* tv = n.find("translation"); tv && tv->arr.size() >= 3)
                    for (int k = 0; k < 3; ++k) t[k] = float(tv->arr[size_t(k)].asNum());
                if (const auto* rv = n.find("rotation"); rv && rv->arr.size() >= 4)
                    for (int k = 0; k < 4; ++k) q[k] = float(rv->arr[size_t(k)].asNum());
                if (const auto* sv = n.find("scale"); sv && sv->arr.size() >= 3)
                    for (int k = 0; k < 3; ++k) s[k] = float(sv->arr[size_t(k)].asNum());
                local = mat4FromTRS(t, q, s);
            }
            const Mat4 world = mat4Mul(parentM, local);
            if (const auto* m = n.find("mesh")) emitMesh(int(m->asNum()), world);
            if (const auto* ch = n.find("children"))
                for (const auto& c : ch->arr) self(self, size_t(c.asNum()), world);
        };
        for (size_t i = 0; i < nodes->arr.size(); ++i)
            if (!isChild[i]) visit(visit, i, mat4Identity());
    } else {
        for (size_t i = 0; i < meshes->arr.size(); ++i) emitMesh(int(i), mat4Identity());
    }

    if (out->empty()) {
        if (error) *error = "El archivo GLB no contiene triángulos.";
        return false;
    }
    // En glTF 2.0 el frente apunta a +Z; la cámara de Deathcore mira desde -Z hacia +Z.
    // Girar 180° en Y (rotación propia, det=+1) para que el frente del modelo mire a la cámara.
    for (auto& v : out->vertices) {
        v.px = -v.px; v.pz = -v.pz;
        v.nx = -v.nx; v.nz = -v.nz;
    }
    normalizeMesh3D(*out);
    if (!hasNormals) computeSmoothNormals(*out);
    simplifyMesh3D(*out);
    return true;
}

bool loadMesh3D(const std::string& path, Mesh3D* out, std::string* error) {
    const std::string ext = lowerExt(path);
    if (ext == ".obj") return loadObjMesh(path, out, error);
    if (ext == ".glb") return loadGlbMesh(path, out, error);
    if (error) *error = "Formato 3D no soportado (usa .obj o .glb): " + ext;
    return false;
}

Mesh3D makePrimitiveMesh(const std::string& kind) {
    Mesh3D m;
    MeshMaterial mat;
    mat.name = kind;
    mat.baseColor[0] = 0.56f; mat.baseColor[1] = 0.40f; mat.baseColor[2] = 0.96f; mat.baseColor[3] = 1.f;
    mat.metallic = 0.25f;
    mat.roughness = 0.32f;
    m.materials.push_back(mat);

    auto pushQuad = [&](const MeshVertex& a, const MeshVertex& b, const MeshVertex& c, const MeshVertex& d) {
        const uint32_t base = uint32_t(m.vertices.size());
        m.vertices.push_back(a); m.vertices.push_back(b);
        m.vertices.push_back(c); m.vertices.push_back(d);
        m.indices.push_back(base + 0); m.indices.push_back(base + 1); m.indices.push_back(base + 2);
        m.indices.push_back(base + 0); m.indices.push_back(base + 2); m.indices.push_back(base + 3);
    };

    if (kind == "sphere") {
        const int stacks = 24, slices = 36;
        for (int i = 0; i <= stacks; ++i) {
            const float phi = kPi * float(i) / float(stacks);
            const float y = std::cos(phi) * 0.5f;
            const float r = std::sin(phi) * 0.5f;
            for (int j = 0; j <= slices; ++j) {
                const float theta = 2.f * kPi * float(j) / float(slices);
                const float x = r * std::cos(theta);
                const float z = r * std::sin(theta);
                m.vertices.push_back({x, y, z, x * 2.f, y * 2.f, z * 2.f, float(j) / slices, float(i) / stacks});
            }
        }
        for (int i = 0; i < stacks; ++i)
            for (int j = 0; j < slices; ++j) {
                const uint32_t a = uint32_t(i * (slices + 1) + j);
                const uint32_t b = a + uint32_t(slices + 1);
                m.indices.insert(m.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
            }
    } else if (kind == "torus") {
        const int segU = 36, segV = 20;
        const float R = 0.34f, r = 0.14f;
        for (int i = 0; i <= segU; ++i) {
            const float u = 2.f * kPi * float(i) / segU;
            const float cu = std::cos(u), su = std::sin(u);
            for (int j = 0; j <= segV; ++j) {
                const float v = 2.f * kPi * float(j) / segV;
                const float cv = std::cos(v), sv = std::sin(v);
                const float x = (R + r * cv) * cu;
                const float y = r * sv;
                const float z = (R + r * cv) * su;
                m.vertices.push_back({x, y, z, cv * cu, sv, cv * su, float(i) / segU, float(j) / segV});
            }
        }
        for (int i = 0; i < segU; ++i)
            for (int j = 0; j < segV; ++j) {
                const uint32_t a = uint32_t(i * (segV + 1) + j);
                const uint32_t b = a + uint32_t(segV + 1);
                m.indices.insert(m.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
            }
    } else if (kind == "cylinder" || kind == "cone") {
        const int segs = 32;
        const float rTop = (kind == "cone") ? 0.0f : 0.36f;
        const float rBot = 0.36f;
        for (int i = 0; i < segs; ++i) {
            const float a0 = 2.f * kPi * float(i) / segs;
            const float a1 = 2.f * kPi * float(i + 1) / segs;
            const float c0 = std::cos(a0), s0 = std::sin(a0);
            const float c1 = std::cos(a1), s1 = std::sin(a1);
            const float ny = (kind == "cone") ? 0.45f : 0.f;
            pushQuad({rBot * c0, -0.45f, rBot * s0, c0, ny, s0, float(i) / segs, 1},
                     {rBot * c1, -0.45f, rBot * s1, c1, ny, s1, float(i + 1) / segs, 1},
                     {rTop * c1,  0.45f, rTop * s1, c1, ny, s1, float(i + 1) / segs, 0},
                     {rTop * c0,  0.45f, rTop * s0, c0, ny, s0, float(i) / segs, 0});
            // Tapa inferior
            const uint32_t b = uint32_t(m.vertices.size());
            m.vertices.push_back({0, -0.45f, 0, 0, -1, 0, 0.5f, 0.5f});
            m.vertices.push_back({rBot * c1, -0.45f, rBot * s1, 0, -1, 0, 0.5f + 0.5f * c1, 0.5f + 0.5f * s1});
            m.vertices.push_back({rBot * c0, -0.45f, rBot * s0, 0, -1, 0, 0.5f + 0.5f * c0, 0.5f + 0.5f * s0});
            m.indices.insert(m.indices.end(), {b, b + 1, b + 2});
            if (rTop > 0.f) {
                const uint32_t t = uint32_t(m.vertices.size());
                m.vertices.push_back({0, 0.45f, 0, 0, 1, 0, 0.5f, 0.5f});
                m.vertices.push_back({rTop * c0, 0.45f, rTop * s0, 0, 1, 0, 0.5f + 0.5f * c0, 0.5f + 0.5f * s0});
                m.vertices.push_back({rTop * c1, 0.45f, rTop * s1, 0, 1, 0, 0.5f + 0.5f * c1, 0.5f + 0.5f * s1});
                m.indices.insert(m.indices.end(), {t, t + 1, t + 2});
            }
        }
    } else if (kind == "pyramid") {
        const float h = 0.45f, r = 0.45f;
        const float pts[4][3] = {{-r, -h, r}, {r, -h, r}, {r, -h, -r}, {-r, -h, -r}};
        for (int i = 0; i < 4; ++i) {
            const auto& p0 = pts[i];
            const auto& p1 = pts[(i + 1) % 4];
            const uint32_t b = uint32_t(m.vertices.size());
            m.vertices.push_back({p0[0], p0[1], p0[2], 0, 0.5f, 0, 0, 1});
            m.vertices.push_back({p1[0], p1[1], p1[2], 0, 0.5f, 0, 1, 1});
            m.vertices.push_back({0, h, 0, 0, 0.5f, 0, 0.5f, 0});
            m.indices.insert(m.indices.end(), {b, b + 1, b + 2});
        }
        pushQuad({-r, -h, -r, 0, -1, 0, 0, 0}, {r, -h, -r, 0, -1, 0, 1, 0},
                 {r, -h,  r, 0, -1, 0, 1, 1}, {-r, -h,  r, 0, -1, 0, 0, 1});
        computeSmoothNormals(m);
    } else if (kind == "plane") {
        // Plano / Suelo 3D horizontal (receptor de sombras proyectadas en escena 3D)
        m.materials[0].baseColor[0] = 0.20f;
        m.materials[0].baseColor[1] = 0.22f;
        m.materials[0].baseColor[2] = 0.30f;
        m.materials[0].baseColor[3] = 1.0f;
        m.materials[0].metallic = 0.08f;
        m.materials[0].roughness = 0.72f;
        const float s = 1.6f;
        const int segs = 4;
        for (int iz = 0; iz < segs; ++iz) {
            for (int ix = 0; ix < segs; ++ix) {
                const float x0 = -s + 2.f * s * float(ix) / float(segs);
                const float x1 = -s + 2.f * s * float(ix + 1) / float(segs);
                const float z0 = -s + 2.f * s * float(iz) / float(segs);
                const float z1 = -s + 2.f * s * float(iz + 1) / float(segs);
                const float u0 = float(ix) / float(segs), u1 = float(ix + 1) / float(segs);
                const float v0 = float(iz) / float(segs), v1 = float(iz + 1) / float(segs);
                pushQuad({x0, 0, z1, 0, 1, 0, u0, v1},
                         {x1, 0, z1, 0, 1, 0, u1, v1},
                         {x1, 0, z0, 0, 1, 0, u1, v0},
                         {x0, 0, z0, 0, 1, 0, u0, v0});
            }
        }
        m.submeshes.push_back({0, uint32_t(m.indices.size()), 0});
        return m; // no normalizar: mantener escala amplia de suelo en y=0
    } else {
        // Cubo por defecto
        const float s = 0.42f;
        pushQuad({-s,-s, s, 0,0,1, 0,1}, { s,-s, s, 0,0,1, 1,1}, { s, s, s, 0,0,1, 1,0}, {-s, s, s, 0,0,1, 0,0});
        pushQuad({ s,-s,-s, 0,0,-1, 0,1}, {-s,-s,-s, 0,0,-1, 1,1}, {-s, s,-s, 0,0,-1, 1,0}, { s, s,-s, 0,0,-1, 0,0});
        pushQuad({ s,-s, s, 1,0,0, 0,1}, { s,-s,-s, 1,0,0, 1,1}, { s, s,-s, 1,0,0, 1,0}, { s, s, s, 1,0,0, 0,0});
        pushQuad({-s,-s,-s, -1,0,0, 0,1}, {-s,-s, s, -1,0,0, 1,1}, {-s, s, s, -1,0,0, 1,0}, {-s, s,-s, -1,0,0, 0,0});
        pushQuad({-s, s, s, 0,1,0, 0,1}, { s, s, s, 0,1,0, 1,1}, { s, s,-s, 0,1,0, 1,0}, {-s, s,-s, 0,1,0, 0,0});
        pushQuad({-s,-s,-s, 0,-1,0, 0,1}, { s,-s,-s, 0,-1,0, 1,1}, { s,-s, s, 0,-1,0, 1,0}, {-s,-s, s, 0,-1,0, 0,0});
    }
    m.submeshes.push_back({0, uint32_t(m.indices.size()), 0});
    normalizeMesh3D(m);
    return m;
}

} // namespace dcore
