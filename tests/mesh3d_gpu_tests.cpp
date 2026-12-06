// Prueba GPU del renderizador 3D modular (`Mesh3DRenderer` + shaders SPIR-V).
// Comprueba en Vulkan real:
//   1. Renderizado PBR de malla indexada + centrado en lienzo transparente.
//   2. Caché GPU por `PreparedMeshAsset::signature`.
//   3. Textura RGBA8 subida por command buffer + muestreo UV.
//   4. Escena multi-objeto con oclusión por Z-buffer D32 y shadow map PCF (tanto en modo
//      escena completa como en modo objeto aislado con depth pre-pass).
//   5. Modo wireframe (LINE_LIST sin fillModeNonSolid).
#include "../render/vk/vulkan_context.h"
#include "../render/vk/mesh3d_renderer.h"
#include "../render/frame_renderer.h"
#include "../render/effects/catalog.h"
#include "../render/vk/pipeline_util.h"
#include "../render/vk/descriptor_pool.h"
#include "../platform/desktop/gpu_transfer.h"
#include <android/asset_manager.h>
#include "../core/graphics/scene3d.h"
#include "../core/timeline/timeline.h"
#include "gpu_skip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace dcore;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what);
}

std::vector<uint32_t> loadSpvFile(const std::string& relPath) {
    const std::string path = std::string(DCORE_ASSETS_DIR) + "/" + relPath;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    const long bytes = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (bytes <= 0 || (bytes % 4) != 0) {
        std::fclose(f);
        return {};
    }
    std::vector<uint32_t> out(size_t(bytes) / 4);
    const size_t read = std::fread(out.data(), 1, size_t(bytes), f);
    std::fclose(f);
    if (read != size_t(bytes)) out.clear();
    return out;
}

std::shared_ptr<PreparedMeshAsset> makeUnitCube(uint64_t signature, float r, float g, float b, bool withChecker = false) {
    auto asset = std::make_shared<PreparedMeshAsset>();
    asset->signature = signature;

    MeshMaterial mat;
    mat.baseColor[0] = r;
    mat.baseColor[1] = g;
    mat.baseColor[2] = b;
    mat.baseColor[3] = 1.f;
    mat.metallic = 0.1f;
    mat.roughness = 0.35f;
    asset->mesh.materials.push_back(mat);

    if (withChecker) {
        Scene3DTexture tex;
        tex.width = 4;
        tex.height = 4;
        tex.rgba.resize(4 * 4 * 4);
        for (uint32_t y = 0; y < 4; ++y) {
            for (uint32_t x = 0; x < 4; ++x) {
                const bool bright = ((x + y) & 1u) == 0u;
                const size_t o = (size_t(y) * 4 + x) * 4;
                tex.rgba[o + 0] = bright ? 255 : 40;
                tex.rgba[o + 1] = bright ? 80 : 240;
                tex.rgba[o + 2] = 60;
                tex.rgba[o + 3] = 255;
            }
        }
        asset->textures.push_back(std::move(tex));
    }

    auto addFace = [&](Vec3f n, Vec3f p0, Vec3f p1, Vec3f p2, Vec3f p3) {
        const uint32_t base = uint32_t(asset->mesh.vertices.size());
        asset->mesh.vertices.push_back({p0.x, p0.y, p0.z, n.x, n.y, n.z, 0.f, 0.f});
        asset->mesh.vertices.push_back({p1.x, p1.y, p1.z, n.x, n.y, n.z, 1.f, 0.f});
        asset->mesh.vertices.push_back({p2.x, p2.y, p2.z, n.x, n.y, n.z, 1.f, 1.f});
        asset->mesh.vertices.push_back({p3.x, p3.y, p3.z, n.x, n.y, n.z, 0.f, 1.f});
        asset->mesh.indices.push_back(base + 0);
        asset->mesh.indices.push_back(base + 1);
        asset->mesh.indices.push_back(base + 2);
        asset->mesh.indices.push_back(base + 0);
        asset->mesh.indices.push_back(base + 2);
        asset->mesh.indices.push_back(base + 3);
    };

    const float s = 0.5f;
    addFace({0, 0,  1}, {-s,-s, s}, { s,-s, s}, { s, s, s}, {-s, s, s});
    addFace({0, 0, -1}, { s,-s,-s}, {-s,-s,-s}, {-s, s,-s}, { s, s,-s});
    addFace({ 1, 0, 0}, { s,-s, s}, { s,-s,-s}, { s, s,-s}, { s, s, s});
    addFace({-1, 0, 0}, {-s,-s,-s}, {-s,-s, s}, {-s, s, s}, {-s, s,-s});
    addFace({0,  1, 0}, {-s, s, s}, { s, s, s}, { s, s,-s}, {-s, s,-s});
    addFace({0, -1, 0}, {-s,-s,-s}, { s,-s,-s}, { s,-s, s}, {-s,-s, s});

    MeshSubmesh sm;
    sm.firstIndex = 0;
    sm.indexCount = uint32_t(asset->mesh.indices.size());
    sm.materialIndex = 0;
    asset->mesh.submeshes.push_back(sm);
    return asset;
}

Scene3DFrame makeSingleCubeScene(uint32_t W, uint32_t H,
                                 const std::shared_ptr<PreparedMeshAsset>& asset,
                                 bool wireframe = false) {
    Timeline tl;
    const TrackId tid = tl.addVideoTrack(TrackType::Main);
    auto c = std::make_unique<Clip>();
    c->id = 101;
    c->sourceType = SourceType::Image;
    c->start = 0;
    c->duration = 3000000;
    c->layer3d.is3D = true;
    c->layer3d.acceptLights = true;
    c->text.bitmapPath = std::string("model3d:{\"source\":\"3d:cube\",\"rotX\":18,\"rotY\":28,\"scale\":1.2,\"wireframe\":")
                         + (wireframe ? "1" : "0") + "}";
    tl.findTrackMut(false, tid)->insert(std::move(c));

    Scene3DFrame frame;
    auto loader = [&](const std::string&) -> std::shared_ptr<const PreparedMeshAsset> {
        return asset;
    };
    buildScene3DFrame(tl, 101, 0, W, H, loader, &frame);
    return frame;
}

} // namespace

int main() {
    VulkanContext ctx;
    if (!ctx.init(true))
        return dcore::test::skipWithoutGpu("dcore_mesh3d_gpu_tests");

    const auto vs  = loadSpvFile("shaders/mesh3d.vert.spv");
    const auto fs  = loadSpvFile("shaders/mesh3d.frag.spv");
    const auto svs = loadSpvFile("shaders/mesh3d_shadow.vert.spv");
    const auto sfs = loadSpvFile("shaders/mesh3d_shadow.frag.spv");
    if (vs.empty() || fs.empty() || svs.empty() || sfs.empty()) {
        std::printf("[FALLO] faltan shaders mesh3d*.spv en %s\n", DCORE_ASSETS_DIR);
        ctx.shutdown();
        return 1;
    }

    Mesh3DRenderer r3d;
    check(r3d.init(ctx, VK_FORMAT_R8G8B8A8_UNORM,
                   vs.data(), vs.size() * 4,
                   fs.data(), fs.size() * 4,
                   svs.data(), svs.size() * 4,
                   sfs.data(), sfs.size() * 4),
          "Mesh3DRenderer::init con validación");
    check(r3d.isValid(), "Mesh3DRenderer::isValid");

    const uint32_t W = 320, H = 180;
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                    VK_IMAGE_USAGE_SAMPLED_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    GpuImage target = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
    check(target.image != VK_NULL_HANDLE, "GpuImage target creado");

    // 0. Unidad: simplifyMesh3D no abre grietas entre islas UV adyacentes en costura
    {
        Mesh3D seamMesh;
        const int N = 16;
        // Malla densa dividida en mitad izquierda (UV [0..0.2]) y mitad derecha (UV [0.8..1.0])
        for (int side = 0; side < 2; ++side) {
            const float x0 = (side == 0) ? -1.f : 0.f;
            const float x1 = (side == 0) ? 0.f : 1.f;
            const float u0 = (side == 0) ? 0.05f : 0.80f;
            const float u1 = (side == 0) ? 0.20f : 0.95f;
            const uint32_t base = uint32_t(seamMesh.vertices.size());
            for (int iy = 0; iy <= N; ++iy) {
                for (int ix = 0; ix <= N; ++ix) {
                    const float fx = float(ix) / float(N);
                    const float fy = float(iy) / float(N);
                    // En costura x == 0: isla izquierda usa ix==N y derecha usa ix==0 (misma posición, distinto UV).
                    const float px = x0 + (x1 - x0) * fx;
                    const float py = -1.f + 2.f * fy;
                    const float u = u0 + (u1 - u0) * fx;
                    seamMesh.vertices.push_back({px, py, 0.f, 0.f, 0.f, 1.f, u, fy});
                }
            }
            for (int iy = 0; iy < N; ++iy) {
                for (int ix = 0; ix < N; ++ix) {
                    const uint32_t row0 = base + uint32_t(iy * (N + 1) + ix);
                    const uint32_t row1 = row0 + uint32_t(N + 1);
                    seamMesh.indices.push_back(row0); seamMesh.indices.push_back(row0 + 1); seamMesh.indices.push_back(row1 + 1);
                    seamMesh.indices.push_back(row0); seamMesh.indices.push_back(row1 + 1); seamMesh.indices.push_back(row1);
                }
            }
        }
        seamMesh.submeshes.push_back({0, uint32_t(seamMesh.indices.size()), 0});
        simplifyMesh3D(seamMesh, 64);
        // En la costura x ≈ 0, todo vértice con distintos UVs que comparte celda espacial
        // debe colapsar exactamente a la MISMA coordenada (sin desplazamiento por UV).
        int seamPairsMatched = 0;
        for (size_t i = 0; i < seamMesh.vertices.size(); ++i) {
            const auto& a = seamMesh.vertices[i];
            if (std::fabs(a.px) > 0.05f) continue;
            for (size_t j = i + 1; j < seamMesh.vertices.size(); ++j) {
                const auto& b = seamMesh.vertices[j];
                if (std::fabs(a.u - b.u) > 0.3f &&
                    std::fabs(a.py - b.py) < 1e-5f &&
                    std::fabs(a.px - b.px) < 1e-5f &&
                    std::fabs(a.pz - b.pz) < 1e-5f) {
                    ++seamPairsMatched;
                }
            }
        }
        check(seamPairsMatched >= 3, "simplifyMesh3D mantiene costuras UV herméticas sin grietas");
    }

    auto cubeRed = makeUnitCube(0x1111222233334444ULL, 0.95f, 0.25f, 0.2f, false);
    auto cubeChecker = makeUnitCube(0x5555666677778888ULL, 1.f, 1.f, 1.f, true);

    // 1. Cubo rojo simple + comprobación de transparencia exterior y caché GPU
    {
        r3d.beginFrame();
        const Scene3DFrame s = makeSingleCubeScene(W, H, cubeRed, false);
        check(!s.objects.empty(), "buildScene3DFrame produce objeto");
        VkCommandBuffer cmd = ctx.beginOneShot();
        check(r3d.drawScene(cmd, s, target), "drawScene cubo rojo");
        ctx.endOneShot(cmd);

        std::vector<uint8_t> px;
        check(desktop::readbackRgba(ctx, target, px), "readback cubo rojo");
        const size_t c = (size_t(H / 2) * W + (W / 2)) * 4;
        const size_t corner = 0;
        check(px[c + 3] > 200 && px[c + 0] > px[c + 2], "centro del cubo rojo opaco y rojo");
        check(px[corner + 3] == 0, "esquina transparente fuera del cubo");
        check(r3d.cachedMeshCount() == 1, "caché GPU almacena 1 malla");
    }

    // 2. Malla con textura UV subida al vuelo en command buffer
    {
        r3d.beginFrame();
        const Scene3DFrame s = makeSingleCubeScene(W, H, cubeChecker, false);
        VkCommandBuffer cmd = ctx.beginOneShot();
        check(r3d.drawScene(cmd, s, target), "drawScene cubo texturizado");
        ctx.endOneShot(cmd);

        std::vector<uint8_t> px;
        check(desktop::readbackRgba(ctx, target, px), "readback cubo texturizado");
        int minC = 255, maxC = 0, opaque = 0;
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
            if (px[i + 3] > 200) {
                ++opaque;
                minC = std::min(minC, int(px[i]));
                maxC = std::max(maxC, int(px[i]));
            }
        }
        check(opaque > 1000, "cubo texturizado cubre píxeles");
        check(maxC - minC > 40, "textura tablero genera contraste UV");
        check(r3d.cachedMeshCount() == 2, "caché GPU suma segunda malla");
    }

    // 3. Escena multi-objeto: cubo delantero verde ocluye parcialmente al rojo trasero
    {
        Timeline tl;
        const TrackId t1 = tl.addVideoTrack(TrackType::Main);
        const TrackId t2 = tl.addVideoTrack(TrackType::Secondary);

        auto cBack = std::make_unique<Clip>();
        cBack->id = 201;
        cBack->sourceType = SourceType::Image;
        cBack->start = 0; cBack->duration = 3000000;
        cBack->layer3d.is3D = true;
        cBack->text.bitmapPath = "model3d:{\"source\":\"3d:red\",\"scale\":1.2}";
        tl.findTrackMut(false, t1)->insert(std::move(cBack));

        auto cFront = std::make_unique<Clip>();
        cFront->id = 202;
        cFront->sourceType = SourceType::Image;
        cFront->start = 0; cFront->duration = 3000000;
        cFront->layer3d.is3D = true;
        cFront->layer3d.posZ.setKey(0, -180.f);
        cFront->text.bitmapPath = "model3d:{\"source\":\"3d:green\",\"scale\":0.7}";
        tl.findTrackMut(false, t2)->insert(std::move(cFront));

        auto cubeGreen = makeUnitCube(0x9999AAAABBBBCCCCULL, 0.2f, 0.95f, 0.25f, false);
        auto loader = [&](const std::string& src) -> std::shared_ptr<const PreparedMeshAsset> {
            return (src == "3d:green") ? cubeGreen : cubeRed;
        };

        Scene3DFrame sceneIso;
        buildScene3DFrame(tl, 201, 0, W, H, loader, &sceneIso);
        check(sceneIso.objects.size() == 2 && sceneIso.targetIndex == 0, "escena de 2 objetos construida");

        // Modo aislado (targetIndex = rojo con depth pre-pass del verde delante → centro transparente)
        r3d.beginFrame();
        VkCommandBuffer cmdIso = ctx.beginOneShot();
        check(r3d.drawScene(cmdIso, sceneIso, target, Mesh3DRenderOptions{.isolateTarget = true}),
              "drawScene multi-objeto aislado");
        ctx.endOneShot(cmdIso);
        std::vector<uint8_t> pxIso;
        check(desktop::readbackRgba(ctx, target, pxIso), "readback multi-objeto aislado");
        const size_t c = (size_t(H / 2) * W + (W / 2)) * 4;
        check(pxIso[c + 3] == 0, "cubo delantero en depth pre-pass recorta centro del cubo trasero");

        // Modo escena completa (isolateTarget = false → centro se pinta con cubo delantero verde)
        r3d.beginFrame();
        VkCommandBuffer cmdFull = ctx.beginOneShot();
        check(r3d.drawScene(cmdFull, sceneIso, target, Mesh3DRenderOptions{.isolateTarget = false}),
              "drawScene multi-objeto completo");
        ctx.endOneShot(cmdFull);
        std::vector<uint8_t> pxFull;
        check(desktop::readbackRgba(ctx, target, pxFull), "readback multi-objeto completo");
        check(pxFull[c + 3] > 200 && pxFull[c + 1] > pxFull[c + 0],
              "en escena completa el cubo verde delantero gana el Z-buffer en el centro");
    }

    // 4. Modo wireframe (LINE_LIST sin fillModeNonSolid)
    {
        r3d.beginFrame();
        const Scene3DFrame s = makeSingleCubeScene(W, H, cubeRed, true);
        VkCommandBuffer cmd = ctx.beginOneShot();
        check(r3d.drawScene(cmd, s, target), "drawScene wireframe");
        ctx.endOneShot(cmd);

        std::vector<uint8_t> px;
        check(desktop::readbackRgba(ctx, target, px), "readback wireframe");
        int lit = 0;
        for (size_t i = 3; i < px.size(); i += 4)
            if (px[i] > 50) ++lit;
        check(lit > 30 && lit < int(W * H / 2), "wireframe dibuja líneas sin rellenar todo");
    }

    // 5. Bloque B3: Profundidad D32 compartida en FrameRenderer entre plano 3D inclinado y malla 3D
    {
        AAssetManager am;
        am.root = DCORE_ASSETS_DIR;
        setAssetManager(&am);
        registerCatalog(ctx);

        const auto compVs = loadSpv(assetManager(), "shaders/compositor.vert.spv");
        const auto compFs = loadSpv(assetManager(), "shaders/copy.frag.spv");
        check(!compVs.empty() && !compFs.empty(), "shaders compositor disponibles para prueba B3");

        DescriptorPool pool;
        check(pool.init(ctx, 2, 32), "DescriptorPool init para prueba B3");
        FrameRenderer fr;
        const bool frOk = fr.init(ctx, W, H,
                                  compVs.data(), compVs.size() * 4,
                                  compFs.data(), compFs.size() * 4,
                                  nullptr, 0, nullptr, 0, nullptr, 0,
                                  vs.data(), vs.size() * 4,
                                  fs.data(), fs.size() * 4,
                                  svs.data(), svs.size() * 4,
                                  sfs.data(), sfs.size() * 4);
        check(frOk, "FrameRenderer::init con Mesh3DRenderer (B3)");
        if (frOk) {
            check(fr.meshRendererReady(), "FrameRenderer::meshRendererReady");

            // Textura azul sólida 64x64 para la capa plana Capa 3D inclinada
            std::vector<uint8_t> bluePx(64 * 64 * 4);
            for (size_t i = 0; i < 64 * 64; ++i) {
                bluePx[i * 4 + 0] = 20;
                bluePx[i * 4 + 1] = 80;
                bluePx[i * 4 + 2] = 245;
                bluePx[i * 4 + 3] = 255;
            }
            GpuImage planeImg = desktop::uploadRgba(ctx, bluePx.data(), 64, 64);
            check(planeImg.image != VK_NULL_HANDLE, "textura plano 3D azul subida");

            Timeline tl;
            const TrackId tPlane = tl.addVideoTrack(TrackType::Main);
            const TrackId tMesh  = tl.addVideoTrack(TrackType::Secondary);

            // Plano inclinado en Y (+60 deg): un lado queda delante (-Z) y el otro detrás (+Z) del origen.
            auto cPlane = std::make_unique<Clip>();
            cPlane->id = 301;
            cPlane->sourceId = 10;
            cPlane->sourceType = SourceType::Image;
            cPlane->start = 0; cPlane->duration = 3000000;
            cPlane->layer3d.is3D = true;
            cPlane->layer3d.acceptLights = false;
            cPlane->layer3d.rotY.setKey(0, 60.f);
            tl.findTrackMut(false, tPlane)->insert(std::move(cPlane));

            // Cubo rojo 3D en Z = 0 que atraviesa al plano inclinado.
            auto cMesh = std::make_unique<Clip>();
            cMesh->id = 302;
            cMesh->sourceId = 11;
            cMesh->sourceType = SourceType::Image;
            cMesh->start = 0; cMesh->duration = 3000000;
            cMesh->layer3d.is3D = true;
            cMesh->text.bitmapPath = "model3d:{\"source\":\"3d:cube\",\"rotX\":0,\"rotY\":0,\"scale\":0.9}";
            tl.findTrackMut(false, tMesh)->insert(std::move(cMesh));

            auto loader = [&](const std::string&) -> std::shared_ptr<const PreparedMeshAsset> {
                return cubeRed;
            };
            auto scenePtr = std::make_shared<Scene3DFrame>();
            buildScene3DFrame(tl, 302, 0, W, H, loader, scenePtr.get());

            SourceProvider provider = [&](const FrameRequest& req) -> SourceFrame {
                SourceFrame sf;
                if (req.src == 10) {
                    sf.view = planeImg.view;
                    sf.sampler = fr.compositor().regularSampler();
                    sf.srcW = 64; sf.srcH = 64;
                } else if (req.src == 11) {
                    sf.scene3d = scenePtr;
                    sf.sampler = fr.compositor().regularSampler();
                    sf.srcW = W; sf.srcH = H;
                }
                return sf;
            };

            VkCommandBuffer cmd = fr.render(tl, 0, pool, provider);
            check(cmd != VK_NULL_HANDLE, "FrameRenderer::render con escena mixta 3D");
            ctx.endOneShot(cmd);

            std::vector<uint8_t> px;
            check(desktop::readbackRgba(ctx, fr.target(), px), "readback FrameRenderer B3");

            int leftBlue = 0, leftRed = 0, rightBlue = 0, rightRed = 0;
            const uint32_t yMid = H / 2;
            for (uint32_t y = yMid - 25; y <= yMid + 25; ++y) {
                for (uint32_t x = W / 2 - 55; x < W / 2 - 10; ++x) {
                    const size_t o = (size_t(y) * W + x) * 4;
                    if (px[o + 3] > 200) {
                        if (px[o + 2] > px[o + 0] + 30) ++leftBlue;
                        if (px[o + 0] > px[o + 2] + 30) ++leftRed;
                    }
                }
                for (uint32_t x = W / 2 + 10; x <= W / 2 + 55; ++x) {
                    const size_t o = (size_t(y) * W + x) * 4;
                    if (px[o + 3] > 200) {
                        if (px[o + 2] > px[o + 0] + 30) ++rightBlue;
                        if (px[o + 0] > px[o + 2] + 30) ++rightRed;
                    }
                }
            }
            std::printf("  · B3 intersección plano+malla: izq(B=%d,R=%d) der(B=%d,R=%d)\n",
                        leftBlue, leftRed, rightBlue, rightRed);
            check((leftBlue > 50 && rightRed > 50) || (leftRed > 50 && rightBlue > 50),
                  "intersección real D32 entre capa plana Capa 3D y malla 3D en ambas mitades");

            fr.destroy();
            planeImg.destroy();
        }
        pool.destroy();
        GpuEffectNode::destroySharedPrograms(ctx);
    }

    target.destroy();
    r3d.shutdown();
    ctx.shutdown();

    std::printf("mesh3d_gpu_tests: %d/%d comprobaciones OK\n", g_checks - g_fail, g_checks);
    return g_fail == 0 ? 0 : 1;
}
