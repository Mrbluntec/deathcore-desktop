// Deathcore Studio · El renderizador de caminos en la GPU.
//
// Comprueba lo que el STENCIL y el MSAA traen (y que no podrían traer sin
// ellos):
//
//   · el relleno cubre el interior del camino y nada más;
//   · el TRAZO se dibuja encima del relleno, con el ancho pedido;
//   · donde los tramos del trazo se SOLAPAN (las uniones de un camino con
//     esquinas), el alfa NO se acumula: es el del trazo, no el doble. Con un
//     trazo opaco esto no se vería (el color tapa igual), así que el trazo
//     del test es SEMIopaco: si el stencil no hiciera su trabajo, el alfa en
//     la unión sería mayor que en el resto del trazo;
//   · el borde tiene el ALFA proporcional a la cobertura (el MSAA): hay
//     píxeles del borde con alfa a medio camino.
//
// Sin Vulkan (o sin assets) la prueba se salta: no es un fallo, es que esta
// máquina no tiene con qué dibujar.
#include "../render/vk/path_renderer.h"
#include "../render/vk/gpu_image.h"
#include "../render/vk/vulkan_context.h"
#include "../render/effects/catalog.h"
#include "../render/effects/mask_refine.h"
#include "../core/graphics/path.h"
#include "../platform/desktop/gpu_transfer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace dcore;
using namespace dcore::desktop;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what.c_str());
}

// El píxel (x, y) de la imagen leída.
struct Px { int r = 0, g = 0, b = 0, a = 0; };
Px at(const std::vector<uint8_t>& px, uint32_t w, int x, int y) {
    const size_t i = (size_t(y) * w + size_t(x)) * 4;
    if (i + 3 >= px.size()) return {};
    return {int(px[i]), int(px[i + 1]), int(px[i + 2]), int(px[i + 3])};
}

// Un triángulo (con la punta ABAJO en la imagen): el trazo de sus dos lados
// se SOLAPA en la punta (justo donde el stencil importa).
//
// El espacio del camino tiene el origen en el centro del lienzo y la Y
// hacia arriba; la imagen la tiene hacia abajo. Con estos vértices, la base
// queda en la parte de arriba de la imagen (y=78) y la punta abajo (y=178).
dcore::Path triangle() {
    dcore::Path p;
    p.vertices.push_back({-70.f, 50.f, 0, 0, 0, 0, false});
    p.vertices.push_back({70.f, 50.f, 0, 0, 0, 0, false});
    p.vertices.push_back({0.f, -50.f, 0, 0, 0, 0, false});
    p.vertices.push_back({-70.f, 50.f, 0, 0, 0, 0, true});   // cierra
    return p;
}

} // namespace

int main() {
    VulkanContext ctx;
    if (!ctx.init(true)) {
        std::printf("dcore_path_render_tests: sin Vulkan en esta máquina: la prueba se salta.\n");
        return 0;
    }
    AAssetManager am;
    am.root = DCORE_ASSETS_DIR;
    setAssetManager(&am);
    // El catálogo (para crear el efecto de refinado de máscara ✓).
    registerCatalog(ctx);

    const auto vs = loadSpv(assetManager(), "shaders/path.vert.spv");
    const auto fs = loadSpv(assetManager(), "shaders/path.frag.spv");
    if (vs.empty() || fs.empty()) {
        std::printf("dcore_path_render_tests: faltan los shaders del camino: la prueba se salta.\n");
        ctx.shutdown();
        return 0;
    }

    const uint32_t W = 256, H = 256;
    PathRenderer pr;
    if (!pr.init(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, vs.data(), vs.size() * 4, fs.data(), fs.size() * 4)) {
        std::printf("[FALLO] no se pudo iniciar el renderizador de caminos\n");
        ++g_fail; ++g_checks;
        ctx.shutdown();
        return 1;
    }
    check(pr.ready(), "el renderizador de caminos queda listo");

    const Path p = triangle();
    const PathMesh mesh = buildPathMesh(p, 18.f, 0.4f);
    check(!mesh.fill.empty(), "la malla del relleno tiene triángulos");
    check(!mesh.stroke.empty(), "la malla del trazo tiene triángulos");
    check(pr.uploadMesh(mesh), "la malla se sube a la GPU");

    // El relleno verde opaco y el trazo ROJO SEMIopaco (alfa 0,5): si el
    // stencil no funcionara, la unión de los dos tramos del trazo tendría
    // alfa 0,75 en vez de 0,5.
    const float fill[4] = {0.f, 0.8f, 0.2f, 1.f};
    const float stroke[4] = {0.9f, 0.1f, 0.1f, 0.5f};

    GpuImage target = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                        VK_IMAGE_USAGE_SAMPLED_BIT |
                                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    check(target.image != VK_NULL_HANDLE, "se crea la imagen de destino");

    VkCommandBuffer cmd = ctx.beginOneShot();
    const bool drew = pr.draw(cmd, target, fill, stroke, 18.f);
    ctx.endOneShot(cmd);
    check(drew, "el camino se dibuja");

    std::vector<uint8_t> px;
    const bool read = desktop::readbackRgba(ctx, target, px);
    check(read && px.size() == size_t(W) * H * 4, "la imagen se puede leer");

    if (read && px.size() == size_t(W) * H * 4) {
        // 1) El interior del camino: verde (el relleno), opaco.
        //    El triángulo tiene la base arriba (y=78) y la punta abajo
        //    (y=178): su interior está entre las dos.
        const Px mid = at(px, W, 128, 100);
        check(mid.g > 150 && mid.r < 90, "el interior del camino lleva el relleno");
        check(mid.a > 240, "el relleno es opaco");

        // 2) Fuera del camino: nada.
        const Px out = at(px, W, 6, 6);
        check(out.a < 12, "fuera del camino no se dibuja nada");

        // 3) El trazo: sobre el borde del camino, rojo y con el alfa del
        //    trazo (0,5 → unos 128). El lado izquierdo va de (58,78) a
        //    (128,178): en x=90 el trazo está cerca de y=124.
        bool sawStroke = false;
        for (int y = 0; y < int(H) && !sawStroke; ++y) {
            const Px q = at(px, W, 90, y);
            if (q.r > 150 && q.a > 90 && q.a < 200) sawStroke = true;
        }
        check(sawStroke, "el trazo se dibuja con su color y su alfa");

        // 4) LA UNIÓN DE LOS TRAMOS (la punta, abajo en el centro). Aquí el
        //    trazo va ENCIMA del relleno opaco, así que el alfa sale a 1 (no
        //    dice nada del stencil): el solape se comprueba en el segundo
        //    dibujo, sin relleno debajo.
    }

    // 5) El stencil en solitario: el trazo SOLO (sin relleno debajo). En la
    //    punta, donde los dos tramos del trazo se cruzan, el alfa tiene que
    //    ser el del trazo (0,5 → unos 128) y no el doble (0,75 → unos 190):
    //    eso es lo que hace el stencil.
    {
        const float noFill[4] = {0.f, 0.f, 0.f, 0.f};
        const float semiStroke[4] = {0.45f, 0.05f, 0.05f, 0.5f};
        GpuImage t2 = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                       VK_IMAGE_USAGE_SAMPLED_BIT |
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        VkCommandBuffer c2 = ctx.beginOneShot();
        pr.draw(c2, t2, noFill, semiStroke, 18.f);
        ctx.endOneShot(c2);
        std::vector<uint8_t> p2;
        const bool r2 = desktop::readbackRgba(ctx, t2, p2);
        check(r2 && p2.size() == size_t(W) * H * 4, "el trazo solo se puede leer");
        if (r2 && p2.size() == size_t(W) * H * 4) {
            int maxAlpha = 0, nStroke = 0, nSolid = 0;
            for (int y = 150; y < 215; ++y) {
                for (int x = 95; x < 165; ++x) {
                    const Px q = at(p2, W, x, y);
                    if (q.a > 8) { maxAlpha = std::max(maxAlpha, q.a); ++nStroke; }
                    // El trazo "macizo" (no el borde suavizado por el MSAA):
                    // su alfa es el del trazo, 0,5 → unos 128.
                    if (q.a > 110 && q.a < 150) ++nSolid;
                }
            }
            check(nStroke > 0, "la unión de los tramos del trazo se dibuja");
            check(maxAlpha <= 165, "el solape del trazo NO suma alfa (stencil)");
            check(nSolid > 100, "el trazo conserva su alfa (semiopaco)");
        }
        t2.destroy();
    }

    if (read && px.size() == size_t(W) * H * 4) {

        // 5) El MSAA: en el borde del relleno hay píxeles con alfa a medio
        //    camino (ni 0 ni 255).
        int partial = 0;
        for (size_t i = 0; i < px.size(); i += 4) {
            const int a = int(px[i + 3]);
            if (a > 25 && a < 230) ++partial;
        }
        check(partial > 0, "el borde tiene cobertura parcial (MSAA)");
    }

    // ── El REFINADO de la máscara (el difuminado, el engorde y la inversión)
    {
        // Una cobertura: un cuadrado blanco en el centro de un lienzo negro.
        const uint32_t S = 64;
        std::vector<uint8_t> cov(size_t(S) * S * 4, 0);
        for (uint32_t y = 16; y < 48; ++y)
            for (uint32_t x = 16; x < 48; ++x) {
                const size_t i = (size_t(y) * S + x) * 4;
                cov[i] = cov[i + 1] = cov[i + 2] = cov[i + 3] = 255;
            }
        GpuImage in = uploadRgba(ctx, cov.data(), S, S);
        GpuImage out = GpuImage::create(ctx, S, S, VK_FORMAT_R8G8B8A8_UNORM,
                                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                        VK_IMAGE_USAGE_SAMPLED_BIT |
                                        VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        std::unique_ptr<GpuEffectNode> refineNode = EffectRegistry::create("mask_refine", ctx);
        auto* refine = dynamic_cast<MaskRefineEffect*>(refineNode.get());
        check(refine != nullptr && refine->isValid(), "el efecto de refinado de máscara se crea");
        if (refine && refine->isValid()) {
            DescriptorPool pool;
            pool.init(ctx, 1, 8);
            // Pase 1 con radio 0 y opacidad 1: la salida debe ser la cobertura
            // tal cual (sin difuminado, sin engorde y sin invertir).
            MaskRefineEffect::Params p{};
            p.dirX = 0.f; p.dirY = 0.f; p.radius = 0.f;
            p.center = 0.5f; p.halfW = 0.5f; p.opacity = 1.f;
            p.stage = 1; p.invert = 0; p.mode = 0; p.first = 1;
            refine->setParams(p);
            VkCommandBuffer c1 = ctx.beginOneShot();
            out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            refine->apply(c1, in, out, pool, 0, VK_NULL_HANDLE);
            ctx.endOneShot(c1);
            std::vector<uint8_t> px;
            readbackRgba(ctx, out, px);
            const size_t mid = (size_t(S / 2) * S + S / 2) * 4;
            const size_t corner = 0;
            check(px.size() == cov.size(), "la salida del refinado se puede leer");
            if (px.size() == cov.size()) {
                check(px[mid + 3] > 200, "sin difuminado, el centro sigue cubierto");
                check(px[corner + 3] < 40, "sin difuminado, la esquina sigue vacía");
            }

            // Con DIFUMINADO (radio 4): son DOS pases (el desenfoque en X y
            // luego en Y ✓), y el centro sigue cubierto (el cuadrado es
            // grande) mientras que el borde se suaviza ✓.
            p.radius = 4.f;
            p.center = 0.5f; p.halfW = 0.5f;
            // El pase 0: el desenfoque horizontal.
            MaskRefineEffect::Params p0 = p;
            p0.stage = 0;
            p0.dirX = 1.f / float(S);
            p0.dirY = 0.f;
            refine->setParams(p0);
            GpuImage midImg = GpuImage::create(ctx, S, S, VK_FORMAT_R8G8B8A8_UNORM,
                                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                             VK_IMAGE_USAGE_SAMPLED_BIT |
                                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
            VkCommandBuffer c2 = ctx.beginOneShot();
            midImg.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            refine->apply(c2, in, midImg, pool, 0, VK_NULL_HANDLE);
            // El pase 1: el vertical (y el nivel, la inversión y la opacidad).
            p.stage = 1;
            p.dirX = 0.f;
            p.dirY = 1.f / float(S);
            refine->setParams(p);
            out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            refine->apply(c2, midImg, out, pool, 0, VK_NULL_HANDLE);
            ctx.endOneShot(c2);
            px.clear();
            readbackRgba(ctx, out, px);
            if (px.size() == cov.size()) {
                check(px[mid + 3] > 200, "con difuminado, el centro sigue cubierto");
                // El borde del cuadrado (x=16) está a medio camino: hay
                // píxeles con un alfa intermedio ✓.
                int partial = 0;
                for (uint32_t x = 8; x < 24; ++x) {
                    const size_t i = (size_t(S / 2) * S + x) * 4;
                    if (px[i + 3] > 20 && px[i + 3] < 235) ++partial;
                }
                check(partial > 0, "con difuminado, el borde queda suavizado");
            }

            // INVERTIR: el centro se vacía y la esquina se cubre.
            p.radius = 0.f; p.invert = 1;
            refine->setParams(p);
            VkCommandBuffer c3 = ctx.beginOneShot();
            out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            refine->apply(c3, in, out, pool, 0, VK_NULL_HANDLE);
            ctx.endOneShot(c3);
            px.clear();
            readbackRgba(ctx, out, px);
            if (px.size() == cov.size()) {
                check(px[mid + 3] < 40, "invertida, el centro se vacía");
                check(px[corner + 3] > 200, "invertida, la esquina se cubre");
            }

            // La OPACIDAD: el alfa del centro es el de la máscara.
            p.invert = 0; p.opacity = 0.5f;
            refine->setParams(p);
            VkCommandBuffer c4 = ctx.beginOneShot();
            out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            refine->apply(c4, in, out, pool, 0, VK_NULL_HANDLE);
            ctx.endOneShot(c4);
            px.clear();
            readbackRgba(ctx, out, px);
            if (px.size() == cov.size()) {
                check(px[mid + 3] > 100 && px[mid + 3] < 160, "la opacidad se aplica");
            }
        }
    }

    const uint32_t msgs = VulkanContext::validationMessageCount();
    if (msgs) {
        std::printf("[FALLO] la prueba del renderizador de caminos dejó %u avisos de validación de Vulkan\n", msgs);
        ++g_fail; ++g_checks;
    }

    // La imagen se destruye ANTES que el contexto: si no, se intenta
    // destruir un recurso con el device ya apagado.
    target.destroy();
    pr.destroy();
    ctx.shutdown();
    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
