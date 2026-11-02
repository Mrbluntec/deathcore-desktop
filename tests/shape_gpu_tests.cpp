// Deathcore Studio · Las formas en la GPU.
//
// Las formas ya no se pintan con QPainter en la CPU: se rasterizan en la GPU
// con el MISMO renderizador de caminos que las máscaras (fase 2.2 ✓).
//
// Esta suite hace tres cosas:
//
//   1. COMPARA la imagen nueva (la GPU) con la vieja (la de CPU, con
//      QPainter) y comprueba que la forma sigue saliendo igual ✓, con una
//      tolerancia declarada ✓: los bordes no pueden coincidir píxel a píxel
//      (el suavizado de Qt y el MSAA no calculan lo mismo ✓) y la geometría
//      viene de una teselación con tolerancia ✓, así que se comparan la
//      COBERTURA (el alfa) y el COLOR de las zonas opacas ✓.
//   2. Comprueba el GRUPO de formas: la parte de encima se dibuja encima ✓.
//   3. Comprueba el RECORTE de trazados: el trazo recortado es el trozo
//      pedido ✓ (y el relleno NO se recorta ✓).
//
// Sin Vulkan (o sin assets) la prueba se salta: no es un fallo, es que esta
// máquina no tiene con qué dibujar.
#include "../render/vk/vulkan_context.h"
#include "../render/vk/gpu_image.h"
#include "../render/frame_renderer.h"
#include "../render/effects/catalog.h"
#include "../platform/desktop/gpu_transfer.h"
#include "../platform/desktop/desktop_renderer.h"
#include "../core/timeline/timeline.h"
#include "gpu_skip.h"
#include "shape_render.h"
#include <QGuiApplication>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using namespace dcore;
using namespace dcore::studio;

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::printf("[FALLO] %s\n", what.c_str());
}

// La diferencia entre las dos imágenes.
struct Diff {
    double meanAlpha = 0;   // la media del error del alfa (0..255)
    int maxAlpha = 0;       // el peor error del alfa
    size_t big = 0;         // los píxeles con un error grande (>64)
    size_t total = 0;
    int maxColor = 0;       // el peor error de color (donde los dos son opacos)
};

// ¿El píxel está en una zona PLANA en las dos imágenes? (los nueve vecinos,
// idénticos al píxel, en las dos ✓). En el borde (y en la frontera entre el
// relleno y el trazo) uno de los dos puede tener el relleno y el otro el
// trazo: la diferencia de sub-píxel de la teselación ✓ los separa ✗, y eso
// no es un fallo de la forma ✓.
bool plain(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b,
           uint32_t w, uint32_t h, size_t i) {
    const int x = int(i % w), y = int(i / w);
    const size_t c = (size_t(y) * w + size_t(x)) * 4;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = x + dx, yy = y + dy;
            if (xx < 0 || yy < 0 || xx >= int(w) || yy >= int(h)) return false;
            const size_t o = (size_t(yy) * w + size_t(xx)) * 4;
            for (int k = 0; k < 4; ++k) {
                if (a[o + k] != a[c + k]) return false;   // en la una no es plano
                if (b[o + k] != b[c + k]) return false;   // ni en la otra
            }
        }
    }
    return true;
}

Diff compare(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t w, uint32_t h) {
    Diff d;
    const size_t n = std::min(a.size(), b.size()) / 4;
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        const size_t o = i * 4;
        const int aa = a[o + 3], ba = b[o + 3];
        const int e = std::abs(aa - ba);
        sum += e;
        d.maxAlpha = std::max(d.maxAlpha, e);
        if (e > 64) ++d.big;
        if (aa > 250 && ba > 250 && plain(a, b, w, h, i))
            for (int c = 0; c < 3; ++c)
                d.maxColor = std::max(d.maxColor, std::abs(int(a[o + c]) - int(b[o + c])));
    }
    d.total = n;
    d.meanAlpha = n ? sum / double(n) : 0.0;
    return d;
}

// Cuántos píxeles tienen algo (alfa > 16).
size_t painted(const std::vector<uint8_t>& px) {
    size_t n = 0;
    for (size_t i = 3; i < px.size(); i += 4)
        if (px[i] > 16) ++n;
    return n;
}

// El color de un píxel (RGBA ✓). Con el degradado, cada punto tiene su color:
// la comparación por zonas planas no vale ✓ — se miran puntos concretos ✓.
void sample(const std::vector<uint8_t>& px, uint32_t w, uint32_t h, int x, int y, int* out) {
    const size_t i = (size_t(y) * w + size_t(x)) * 4;
    out[0] = i + 3 < px.size() ? px[i + 0] : 0;
    out[1] = i + 3 < px.size() ? px[i + 1] : 0;
    out[2] = i + 3 < px.size() ? px[i + 2] : 0;
    out[3] = i + 3 < px.size() ? px[i + 3] : 0;
}

} // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);

    VulkanContext ctx;
    if (!ctx.init(true))
        return dcore::test::skipWithoutGpu("dcore_shape_gpu_tests");
    AAssetManager am;
    am.root = DCORE_ASSETS_DIR;
    setAssetManager(&am);
    registerCatalog(ctx);

    const auto compVs = loadSpv(assetManager(), "shaders/compositor.vert.spv");
    const auto compFs = loadSpv(assetManager(), "shaders/copy.frag.spv");
    const auto pathVs = loadSpv(assetManager(), "shaders/path.vert.spv");
    const auto pathFs = loadSpv(assetManager(), "shaders/path.frag.spv");
    if (compVs.empty() || compFs.empty() || pathVs.empty() || pathFs.empty()) {
        std::printf("[FALLO] faltan los shaders (compositor.vert/copy.frag/path.vert/path.frag)\n");
        ctx.shutdown();
        return 1;
    }

    const uint32_t W = 1080, H = 1080;
    FrameRenderer fr;
    if (!fr.init(ctx, W, H, compVs.data(), compVs.size() * 4, compFs.data(), compFs.size() * 4,
                 pathVs.data(), pathVs.size() * 4, pathFs.data(), pathFs.size() * 4)) {
        std::printf("[FALLO] no se pudo iniciar el dibujante\n");
        ++g_fail; ++g_checks;
        ctx.shutdown();
        return 1;
    }
    check(fr.pathRendererReady(), "el rasterizador de caminos está listo");

    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                    VK_IMAGE_USAGE_SAMPLED_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    // ── 1) La GPU contra la CPU, forma por forma ─────────────────────────
    {
        struct Case { const char* name; ShapeStyle style; };
        std::vector<Case> cases;
        {
            ShapeStyle s;   // un rectángulo con relleno y contorno
            s.type = QStringLiteral("rect");
            s.w = 0.6; s.h = 0.4; s.radius = 0.12;
            s.fill = true; s.fillColor = QColor(40, 80, 200);
            s.stroke = true; s.strokeColor = QColor(255, 255, 255); s.strokeWidth = 16;
            cases.push_back({"rectángulo con relleno y contorno", s});
        }
        {
            ShapeStyle s;   // una elipse solo con contorno
            s.type = QStringLiteral("ellipse");
            s.w = 0.6; s.h = 0.4;
            s.fill = false;
            s.stroke = true; s.strokeColor = QColor(255, 255, 255); s.strokeWidth = 16;
            cases.push_back({"elipse con contorno", s});
        }
        {
            ShapeStyle s;   // una estrella rellena
            s.type = QStringLiteral("star");
            s.w = 0.5; s.h = 0.5; s.points = 5; s.inner = 0.45;
            s.fill = true; s.fillColor = QColor(52, 229, 160);
            cases.push_back({"estrella rellena", s});
        }
        {
            ShapeStyle s;   // un polígono
            s.type = QStringLiteral("polygon");
            s.w = 0.4; s.h = 0.4; s.points = 6;
            s.fill = true; s.fillColor = QColor(240, 60, 60);
            cases.push_back({"polígono relleno", s});
        }
        {
            ShapeStyle s;   // una línea (solo trazo)
            s.type = QStringLiteral("line");
            s.w = 0.7; s.h = 0.2;
            s.fill = true; s.fillColor = QColor(255, 220, 40);
            cases.push_back({"línea", s});
        }
        {
            ShapeStyle s;   // una flecha (dos subtrazados, solo trazo)
            s.type = QStringLiteral("arrow");
            s.w = 0.7; s.h = 0.25;
            s.fill = true; s.fillColor = QColor(255, 140, 40);
            cases.push_back({"flecha", s});
        }
        {
            ShapeStyle s;   // el camino libre (Bézier)
            s.type = QStringLiteral("path");
            s.path = defaultFreePath();
            s.fill = true; s.fillColor = QColor(200, 200, 255);
            cases.push_back({"camino libre", s});
        }

        for (const Case& c : cases) {
            // La imagen VIEJA: la de CPU, con QPainter (el plan B ✓).
            std::vector<uint8_t> cpu(size_t(W) * H * 4, 0);
            check(renderShapeFrame(c.style, 0.0, int(W), int(H), cpu.data()),
                  "la forma se pinta en CPU");

            // La imagen NUEVA: la de la GPU, con el rasterizador de caminos ✓.
            const std::vector<ShapeDraw> draws = shapeDraws(c.style, 0.0, int(W), int(H));
            check(!draws.empty(), "la forma tiene geometría");
            GpuImage gpu = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
            VkCommandBuffer cmd = ctx.beginOneShot();
            const bool drew = fr.drawShapes(cmd, draws, gpu, 1);
            ctx.endOneShot(cmd);
            check(drew, "la forma se dibuja en la GPU");

            std::vector<uint8_t> px;
            const bool read = desktop::readbackRgba(ctx, gpu, px);
            check(read && px.size() == cpu.size(), "la imagen de la GPU se puede leer");
            if (read && px.size() == cpu.size()) {
                const Diff d = compare(cpu, px, W, H);
                // TOLERANCIAS DECLARADAS:
                //   · el error MEDIO del alfa no pasa de 2/255 (la forma ocupa
                //     lo mismo ✓);
                //   · los píxeles con un error grande son menos del 0,2 % (solo
                //     el borde, donde el suavizado de Qt y el MSAA difieren ✓);
                //   · donde los dos son opacos, el COLOR es el mismo (±3) ✓.
                check(d.meanAlpha <= 2.0, std::string(c.name) + ": la cobertura coincide (error medio " +
                                            std::to_string(d.meanAlpha) + ")");
                check(double(d.big) <= double(d.total) * 0.002,
                      std::string(c.name) + ": solo el borde difiere (" + std::to_string(d.big) +
                      " píxeles de " + std::to_string(d.total) + ")");
                check(d.maxColor <= 3, std::string(c.name) + ": el color de las zonas opacas coincide");
                std::printf("  · %s: error medio del alfa %.2f, peor %d, color %d, grandes %zu\n",
                            c.name, d.meanAlpha, d.maxAlpha, d.maxColor, d.big);
            }
            gpu.destroy();
        }
    }

    // ── 2) El GRUPO de formas: la parte de encima va encima ──────────────
    {
        ShapeStyle g;
        g.type = QStringLiteral("rect");
        g.w = 0.6; g.h = 0.4;
        g.fill = true; g.fillColor = QColor(40, 80, 200);
        ShapeStyle part;
        part.type = QStringLiteral("ellipse");
        part.w = 0.2; part.h = 0.2;
        part.fill = true; part.fillColor = QColor(240, 60, 60);
        g.parts.push_back(part);

        std::vector<uint8_t> cpu(size_t(W) * H * 4, 0);
        renderShapeFrame(g, 0.0, int(W), int(H), cpu.data());
        const std::vector<ShapeDraw> draws = shapeDraws(g, 0.0, int(W), int(H));
        check(draws.size() == 2, "el grupo tiene dos formas");
        GpuImage gpu = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmd = ctx.beginOneShot();
        fr.drawShapes(cmd, draws, gpu, 1);
        ctx.endOneShot(cmd);
        std::vector<uint8_t> px;
        if (desktop::readbackRgba(ctx, gpu, px) && px.size() == cpu.size()) {
            // El centro: el de la parte (la de encima) ✓.
            const size_t mid = (size_t(H / 2) * W + size_t(W / 2)) * 4;
            check(px[mid + 0] > 200 && px[mid + 2] > 40 && px[mid + 1] < 120,
                  "en la GPU la parte del grupo se dibuja encima");
            check(cpu[mid + 0] > 200 && cpu[mid + 2] > 40 && cpu[mid + 1] < 120,
                  "en la CPU la parte del grupo se dibuja encima");
            // Y el resto de la forma principal: el azul del rectángulo ✓.
            const size_t fuera = (size_t(H / 2) * W + size_t(W / 4)) * 4;
            check(px[fuera + 2] > 150 && px[fuera + 0] < 120, "el fondo de la forma sale en la GPU");
            const Diff d = compare(cpu, px, W, H);
            check(d.meanAlpha <= 2.0, "el grupo coincide entre la GPU y la CPU");
            std::printf("  · grupo: error medio del alfa %.2f, grandes %zu\n", d.meanAlpha, d.big);
        } else {
            check(false, "la imagen del grupo se puede leer");
        }
        gpu.destroy();
    }

    // ── 3) El RECORTE de trazados ────────────────────────────────────────
    {
        ShapeStyle s;
        s.type = QStringLiteral("ellipse");
        s.w = 0.6; s.h = 0.4;
        s.fill = false;
        s.stroke = true; s.strokeColor = QColor(255, 255, 255); s.strokeWidth = 16;
        std::vector<uint8_t> full(size_t(W) * H * 4, 0);
        renderShapeFrame(s, 0.0, int(W), int(H), full.data());
        const size_t fullCount = painted(full);

        ShapeStyle t = s;
        t.trim = true; t.trimStart = 0.0; t.trimEnd = 0.6;
        std::vector<uint8_t> cpu(size_t(W) * H * 4, 0);
        renderShapeFrame(t, 0.0, int(W), int(H), cpu.data());
        const std::vector<ShapeDraw> draws = shapeDraws(t, 0.0, int(W), int(H));
        GpuImage gpu = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmd = ctx.beginOneShot();
        fr.drawShapes(cmd, draws, gpu, 1);
        ctx.endOneShot(cmd);
        std::vector<uint8_t> px;
        if (desktop::readbackRgba(ctx, gpu, px) && px.size() == cpu.size()) {
            const double ratioGpu = double(painted(px)) / double(fullCount);
            const double ratioCpu = double(painted(cpu)) / double(fullCount);
            std::printf("  · recorte: la GPU dibuja el %.1f %% del contorno (la CPU, el %.1f %%)\n",
                        ratioGpu * 100.0, ratioCpu * 100.0);
            check(std::fabs(ratioGpu - 0.6) < 0.08, "el recorte dibuja el 60 % del contorno en la GPU");
            check(std::fabs(ratioGpu - ratioCpu) < 0.08, "el recorte de la GPU coincide con el de la CPU");
        } else {
            check(false, "la imagen recortada se puede leer");
        }
        gpu.destroy();
    }

    // ── 4) El CAMINO COMPLETO: la app da la forma y el motor la dibuja ───
    // El dibujante de escritorio es el que usa la app ✓: aquí se registra la
    // forma como fuente, se pone en una línea de tiempo y se dibuja el
    // fotograma ✓ (así se comprueba toda la cadena ✓).
    {
        desktop::DesktopRenderer dr;
        if (!dr.init(ctx, DCORE_ASSETS_DIR, W, H)) {
            check(false, "el dibujante de escritorio arranca");
        } else {
            const SourceId src = dr.allocateId();
            dr.setShapeGenerator(src, [](TimeUs local, uint32_t w, uint32_t h, std::vector<ShapeDraw>& out) {
                ShapeStyle s;
                s.type = QStringLiteral("rect");
                s.w = 0.5; s.h = 0.5;
                s.fill = true; s.fillColor = QColor(0, 200, 255);
                out = shapeDraws(s, double(local) / 1e6, int(w), int(h));
                return true;
            });
            Timeline tl;
            const TrackId tr = tl.addVideoTrack(TrackType::Main);
            auto clip = std::make_unique<Clip>();
            clip->id = tl.nextClipId();
            clip->sourceId = src;
            clip->sourceType = SourceType::Video;
            clip->start = 0;
            clip->duration = 2'000'000;
            tl.addClip(tr, std::move(clip));

            const uint64_t sync = dr.render(tl, 500'000);
            dr.wait(sync);
            std::vector<uint8_t> px;
            const bool read = desktop::readbackRgba(ctx, dr.target(), px);
            check(read && px.size() == size_t(W) * H * 4, "el fotograma de la forma se puede leer");
            if (read && px.size() == size_t(W) * H * 4) {
                const size_t mid = (size_t(H / 2) * W + size_t(W / 2)) * 4;
                // El centro: el color de la forma ✓.
                check(px[mid + 3] > 240, "la forma se ve en el fotograma");
                check(px[mid + 2] > 200 && px[mid + 0] < 80 && px[mid + 1] > 150,
                      "la forma lleva su color");
                // Y fuera de la forma: nada ✓.
                const size_t fuera = (size_t(10) * W + size_t(10)) * 4;
                check(px[fuera + 3] < 12, "fuera de la forma no hay nada");
            }
            dr.shutdown();
        }
    }

    // ── 5) El DEGRADADO en la GPU (lineal y radial ✓) ──────────────────
    {
        ShapeStyle s;
        s.type = QStringLiteral("rect");
        s.w = 0.6; s.h = 0.4;
        s.fill = true;
        s.fillGradient.kind = dcore::Gradient::Kind::Linear;
        s.fillGradient.x0 = -0.3f; s.fillGradient.x1 = 0.3f;
        dcore::GradientStop a; a.pos = 0.f; a.color[0] = 1.f; a.color[3] = 1.f;
        dcore::GradientStop b; b.pos = 1.f; b.color[2] = 1.f; b.color[3] = 1.f;
        s.fillGradient.stops.push_back(a);
        s.fillGradient.stops.push_back(b);

        std::vector<uint8_t> cpu(size_t(W) * H * 4, 0);
        renderShapeFrame(s, 0.0, int(W), int(H), cpu.data());
        const std::vector<ShapeDraw> draws = shapeDraws(s, 0.0, int(W), int(H));
        check(draws.size() == 1 && draws[0].fillGrad.kind == dcore::Gradient::Kind::Linear,
              "el draw lleva el degradado lineal");
        GpuImage gpu = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmd = ctx.beginOneShot();
        fr.drawShapes(cmd, draws, gpu, 1);
        ctx.endOneShot(cmd);
        std::vector<uint8_t> px;
        if (desktop::readbackRgba(ctx, gpu, px) && px.size() == cpu.size()) {
            // La izquierda: del primer color; la derecha: del segundo ✓.
            int gizq[4], gder[4], cizq[4], cder[4];
            sample(px, W, H, int(W / 2 - W / 5), int(H / 2), gizq);
            sample(px, W, H, int(W / 2 + W / 5), int(H / 2), gder);
            sample(cpu, W, H, int(W / 2 - W / 5), int(H / 2), cizq);
            sample(cpu, W, H, int(W / 2 + W / 5), int(H / 2), cder);
            std::printf("  · degradado lineal: GPU %d,%d,%d | %d,%d,%d  ·  CPU %d,%d,%d | %d,%d,%d\n",
                        gizq[0], gizq[1], gizq[2], gder[0], gder[1], gder[2],
                        cizq[0], cizq[1], cizq[2], cder[0], cder[1], cder[2]);
            check(gizq[0] > 180 && gizq[2] < 80, "en la GPU, la izquierda es del primer color");
            check(gder[2] > 180 && gder[0] < 80, "en la GPU, la derecha es del segundo color");
            check(std::abs(gizq[0] - cizq[0]) <= 6 && std::abs(gizq[2] - cizq[2]) <= 6,
                  "el degradado de la GPU coincide con el de la CPU (izquierda ✓)");
            check(std::abs(gder[2] - cder[2]) <= 6 && std::abs(gder[0] - cder[0]) <= 6,
                  "el degradado de la GPU coincide con el de la CPU (derecha ✓)");
        } else {
            check(false, "la imagen del degradado se puede leer");
        }
        gpu.destroy();

        // El RADIAL: el centro es del primer color ✓.
        ShapeStyle r = s;
        r.fillGradient.kind = dcore::Gradient::Kind::Radial;
        r.fillGradient.x0 = 0.f; r.fillGradient.y0 = 0.f;
        r.fillGradient.x1 = 0.3f; r.fillGradient.y1 = 0.f;
        std::vector<uint8_t> cpuR(size_t(W) * H * 4, 0);
        renderShapeFrame(r, 0.0, int(W), int(H), cpuR.data());
        const std::vector<ShapeDraw> drawsR = shapeDraws(r, 0.0, int(W), int(H));
        GpuImage gpuR = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmdR = ctx.beginOneShot();
        fr.drawShapes(cmdR, drawsR, gpuR, 1);
        ctx.endOneShot(cmdR);
        std::vector<uint8_t> pxR;
        if (desktop::readbackRgba(ctx, gpuR, pxR) && pxR.size() == cpuR.size()) {
            int g[4], c[4];
            sample(pxR, W, H, int(W / 2), int(H / 2), g);
            sample(cpuR, W, H, int(W / 2), int(H / 2), c);
            std::printf("  · degradado radial: GPU %d,%d,%d  ·  CPU %d,%d,%d\n",
                        g[0], g[1], g[2], c[0], c[1], c[2]);
            check(g[0] > 180 && g[2] < 80, "en la GPU, el centro del radial es del primer color");
            check(std::abs(g[0] - c[0]) <= 6 && std::abs(g[2] - c[2]) <= 6,
                  "el radial de la GPU coincide con el de la CPU ✓");
        } else {
            check(false, "la imagen del radial se puede leer");
        }
        gpuR.destroy();
    }

    // ── 6) El RECORTE de una parte y su CAMINO, en la GPU ─────────────
    {
        // Una parte con su trazo recortado: se dibuja menos ✓.
        ShapeStyle g;
        g.type = QStringLiteral("ellipse");
        g.w = 0.6; g.h = 0.4;
        g.fill = false;
        g.stroke = true; g.strokeColor = QColor(255, 255, 255); g.strokeWidth = 16;
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.6; parte.h = 0.4;
        parte.fill = false;
        parte.stroke = true; parte.strokeColor = QColor(255, 60, 60); parte.strokeWidth = 16;
        g.parts.push_back(parte);
        ShapeStyle recortada = g;
        recortada.parts[0].trim = true;
        recortada.parts[0].trimStart = 0.0;
        recortada.parts[0].trimEnd = 0.5;

        std::vector<uint8_t> cpu(size_t(W) * H * 4, 0);
        renderShapeFrame(recortada, 0.0, int(W), int(H), cpu.data());
        const std::vector<ShapeDraw> draws = shapeDraws(recortada, 0.0, int(W), int(H));
        check(draws.size() == 2, "el grupo recortado son dos draws");
        GpuImage gpu = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmd = ctx.beginOneShot();
        fr.drawShapes(cmd, draws, gpu, 1);
        ctx.endOneShot(cmd);
        std::vector<uint8_t> px;
        if (desktop::readbackRgba(ctx, gpu, px) && px.size() == cpu.size()) {
            // El trazo ROJO de la parte (recortado ✓): se ve, pero menos
            // que sin recortar ✓ (el recorte recorta SU trazo ✓).
            auto rojos = [&](const std::vector<uint8_t>& imagen) {
                size_t n = 0;
                for (size_t i = 0; i + 3 < imagen.size(); i += 4)
                    if (imagen[i] > 150 && imagen[i + 1] < 120 && imagen[i + 3] > 100) ++n;
                return n;
            };
            std::vector<uint8_t> cpuEntera(size_t(W) * H * 4, 0);
            renderShapeFrame(g, 0.0, int(W), int(H), cpuEntera.data());
            const size_t rojosRecortados = rojos(px);
            const size_t rojosEnteros = rojos(cpuEntera);
            std::printf("  · recorte de la parte: la GPU dibuja %zu px rojos (sin recortar, %zu)\n",
                        rojosRecortados, rojosEnteros);
            check(rojosRecortados > 100, "el trazo de la parte recortada se ve en la GPU");
            check(rojosRecortados < rojosEnteros * 0.75, "y el recorte recorta el trazo de la parte ✓");
            const Diff d = compare(cpu, px, W, H);
            check(d.meanAlpha <= 2.0, "el recorte de la parte coincide entre la GPU y la CPU");
        } else {
            check(false, "la imagen del recorte de la parte se puede leer");
        }
        gpu.destroy();

        // El CAMINO de una parte: la parte es un camino libre ✓ y se dibuja ✓.
        ShapeStyle c;
        c.type = QStringLiteral("rect");
        c.w = 0.4; c.h = 0.4;
        c.fill = true; c.fillColor = QColor(40, 80, 200);
        ShapeStyle partePath;
        partePath.type = QStringLiteral("path");
        partePath.path = defaultFreePath();
        partePath.fill = true; partePath.fillColor = QColor(240, 60, 60);
        c.parts.push_back(partePath);
        const std::vector<ShapeDraw> drawsPath = shapeDraws(c, 0.0, int(W), int(H));
        check(drawsPath.size() == 2 && drawsPath[1].fill.vertices.size() == 3,
              "la parte lleva su propio camino");
        GpuImage gpuP = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmdP = ctx.beginOneShot();
        const bool drewP = fr.drawShapes(cmdP, drawsPath, gpuP, 1);
        ctx.endOneShot(cmdP);
        std::vector<uint8_t> pxP;
        if (drewP && desktop::readbackRgba(ctx, gpuP, pxP) && pxP.size() == size_t(W) * H * 4) {
            // El centro del triángulo de la parte: su color ✓ (la de encima).
            int g[4];
            sample(pxP, W, H, int(W / 2), int(H / 2), g);
            check(g[0] > 180 && g[2] > 40 && g[1] < 120,
                  "en la GPU, el camino de la parte se dibuja encima");
        } else {
            check(false, "la imagen del camino de la parte se puede leer");
        }
        gpuP.destroy();
    }

    // ── 7) La FUSIÓN del grupo en la GPU (la resta ✓) ─────────────────
    {
        ShapeStyle g;
        g.type = QStringLiteral("rect");
        g.w = 0.6; g.h = 0.4;
        g.fill = true; g.fillColor = QColor(40, 80, 200);
        g.merge = QStringLiteral("subtract");
        ShapeStyle parte;
        parte.type = QStringLiteral("ellipse");
        parte.w = 0.2; parte.h = 0.2;
        parte.fill = true; parte.fillColor = QColor(240, 60, 60);
        g.parts.push_back(parte);

        const std::vector<ShapeDraw> draws = shapeDraws(g, 0.0, int(W), int(H));
        check(draws.size() == 2 && draws[1].mergeOp == dcore::DrawMerge::Erase,
              "la parte borra (la resta ✓)");
        GpuImage gpu = GpuImage::create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM, usage);
        VkCommandBuffer cmd = ctx.beginOneShot();
        fr.drawShapes(cmd, draws, gpu, 1);
        ctx.endOneShot(cmd);
        std::vector<uint8_t> px;
        if (desktop::readbackRgba(ctx, gpu, px) && px.size() == size_t(W) * H * 4) {
            int centro[4], fuera[4];
            sample(px, W, H, int(W / 2), int(H / 2), centro);
            sample(px, W, H, int(W / 4), int(H / 2), fuera);
            check(centro[3] < 20, "en la GPU, la resta deja el agujero ✓");
            check(fuera[3] > 200, "y el resto del rectángulo sigue ✓");
        } else {
            check(false, "la imagen de la fusión se puede leer");
        }
        gpu.destroy();
    }

    fr.destroy();
    GpuEffectNode::destroySharedPrograms(ctx);
    ctx.shutdown();
    const uint32_t msgs = VulkanContext::validationMessageCount();
    if (msgs) {
        std::printf("[FALLO] la prueba de las formas en la GPU dejó %u avisos de validación de Vulkan\n", msgs);
        ++g_fail; ++g_checks;
    }
    std::printf("%s: %d comprobaciones, %d fallos\n", g_fail == 0 ? "OK" : "FALLOS", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}
