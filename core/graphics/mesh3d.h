#pragma once
// NÚCLEO PURO · Mallas 3D (.obj + .mtl, .glb glTF 2.0 binario y primitivas).
// Sin dependencias de GPU ni de Qt: solo geometría, materiales PBR y carga de disco.
#include <cstdint>
#include <string>
#include <vector>

namespace dcore {

struct MeshVertex {
    float px = 0.f, py = 0.f, pz = 0.f;
    float nx = 0.f, ny = 0.f, nz = 1.f;
    float u = 0.f, v = 0.f;
};

struct MeshMaterial {
    std::string name;
    float baseColor[4] = {0.86f, 0.88f, 0.94f, 1.f};
    float metallic = 0.15f;
    float roughness = 0.42f;
    std::string texturePath;                // ruta a textura externa (.mtl map_Kd)
    std::vector<uint8_t> embeddedTexture;   // bytes PNG/JPEG embebidos (.glb)
};

struct MeshSubmesh {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    int materialIndex = 0;
};

struct Mesh3D {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<MeshMaterial> materials;
    std::vector<MeshSubmesh> submeshes;

    bool empty() const { return vertices.empty() || indices.size() < 3; }
    size_t triangleCount() const { return indices.size() / 3; }
};

// Centra la malla en (0, 0, 0) y escala su extensión máxima a 1.0 (unidades de escena).
void normalizeMesh3D(Mesh3D& mesh);

// Simplifica mallas de muy alto poligonaje conservando silueta, materiales, UVs, costuras estancas y normales.
void simplifyMesh3D(Mesh3D& mesh, size_t maxTriangles = 450000);

// Calcula normales suaves por vértice cuando el archivo no las trae.
void computeSmoothNormals(Mesh3D& mesh);

// Carga un archivo Wavefront .obj (con .mtl opcional junto al archivo).
bool loadObjMesh(const std::string& path, Mesh3D* out, std::string* error = nullptr);

// Carga un archivo glTF 2.0 binario (.glb) con materiales PBR y texturas embebidas.
bool loadGlbMesh(const std::string& path, Mesh3D* out, std::string* error = nullptr);

// Despacha según extensión (.obj o .glb).
bool loadMesh3D(const std::string& path, Mesh3D* out, std::string* error = nullptr);

// Primitivas 3D listas para animar: "cube" · "sphere" · "torus" · "cylinder" · "cone" · "pyramid".
Mesh3D makePrimitiveMesh(const std::string& kind);

} // namespace dcore
