// Dibuja un fotograma de la escena de demostración FUERA de pantalla y lo
// guarda como PNG. No abre ventana: sirve para comprobar el dibujo en
// cualquier máquina con Vulkan y para pruebas automáticas.
//
//   dcore_render_still --out still.png --effect vignette --param intensity=0.9
//   dcore_render_still --sweep carpeta/      (un PNG por cada efecto del catálogo)
//   dcore_render_still --video clip.mp4 --frame 120 --out f120.png   (lienzo = tamaño del video)
//   dcore_render_still --video clip.mp4 --clip-speed 0.55 --effect time_warp  (efectos de tiempo)
//   dcore_render_still --video clip.mp4 --bench 5      (reproduce 5 s sin ventana y mide la velocidad)
//   dcore_render_still --list-effects
//
// Código de salida: 0 correcto · 1 fallo · 2 dibujó pero hubo avisos de validación.
#include "../platform/desktop/demo_scene.h"
#include "../platform/desktop/gpu_transfer.h"
#include "../platform/desktop/png_write.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef DCORE_ASSETS_DIR
#define DCORE_ASSETS_DIR "assets"
#endif

using namespace dcore;
using namespace dcore::desktop;

static bool renderTo(VulkanContext& ctx, const std::string& assets, uint32_t w, uint32_t h,
                     const DemoOptions& opt, TimeUs t, std::vector<uint8_t>& pixels, std::string& error) {
    DesktopRenderer r;
    bool ok = false;
    {
        Timeline tl; // debe destruirse antes de r.shutdown(): sus efectos usan programas compartidos
        if (!r.init(ctx, assets, w, h)) error = "no se pudo iniciar el dibujo";
        else if (error = buildDemoScene(r, ctx, tl, opt); error.empty()) {
            const uint64_t v = r.render(tl, t);
            if (!v || !r.wait(v)) error = "la GPU no completó el fotograma";
            else if (!readbackRgba(ctx, r.target(), pixels)) error = "no se pudo leer el fotograma de la GPU";
            else ok = true;
        }
    }
    r.shutdown();
    return ok;
}

// Reproduce `seconds` del video fotograma a fotograma, sin ventana y sin
// esperar al reloj: mide cuánto tarda de verdad cada fotograma (decodificar,
// subir a la GPU, componer y aplicar efectos). Para reproducir en tiempo real
// hace falta que la velocidad medida supere la cadencia del video.
static int benchVideo(VulkanContext& ctx, const std::string& assets, uint32_t w, uint32_t h,
                      const DemoOptions& opt, double seconds) {
    DesktopRenderer r;
    int rc = 1;
    {
        Timeline tl;
        TimeUs duration = 0;
        std::string error;
        if (!r.init(ctx, assets, w, h)) error = "no se pudo iniciar el dibujo";
        else error = buildDemoScene(r, ctx, tl, opt, &duration);
        const VideoInfo* vi = nullptr;
        for (SourceId id = 1; id < 8 && !vi; ++id) vi = r.videoInfo(id);
        if (error.empty() && (!vi || vi->fps <= 0)) error = "el video no declara su cadencia";
        if (!error.empty()) std::printf("Fallo: %s\n", error.c_str());
        else {
            const long total = long(std::min(seconds, double(duration) / 1e6) * vi->fps);
            double worst = 0;
            long done = 0;
            const auto begin = std::chrono::steady_clock::now();
            for (long i = 0; i < total; ++i, ++done) {
                const auto t0 = std::chrono::steady_clock::now();
                const uint64_t v = r.render(tl, TimeUs((double(i) + 0.5) / vi->fps * 1e6));
                if (!v || !r.wait(v)) { std::printf("Fallo al dibujar el fotograma %ld\n", i); break; }
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (i > 0 && ms > worst) worst = ms; // el primero incluye abrir el decodificador y crear programas
            }
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
            uint64_t decoded = 0, seeks = 0;
            r.videoStats(&decoded, &seeks);
            if (done == total && total > 0) {
                const double fps = double(done) / secs;
                std::printf("%ux%u a %.2f fps (%s, color por %s), lienzo %ux%u, %zu efecto(s)%s\n",
                            vi->width, vi->height, vi->fps, vi->hardware ? "hardware" : "software",
                            opt.gpuColor ? "GPU" : "CPU", w, h, opt.effects.size(), opt.overlay ? " + capa" : "");
                std::printf("%ld fotogramas en %.2f s: %.1f por segundo (%.2f ms de media, peor %.2f ms), %llu decodificados, %llu saltos\n",
                            done, secs, fps, 1000.0 / fps, worst, (unsigned long long)decoded, (unsigned long long)seeks);
                std::printf("Tiempo real: %s (hace falta %.1f por segundo)\n", fps >= vi->fps ? "SÍ" : "NO", vi->fps);
                rc = 0;
            }
        }
    }
    r.shutdown();
    return rc;
}

static double meanAbsDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    if (a.size() != b.size() || a.empty()) return -1;
    double s = 0;
    for (size_t i = 0; i < a.size(); ++i) s += std::abs(int(a[i]) - int(b[i]));
    return s / double(a.size());
}

// FNV-1a sobre los bytes crudos del fotograma: la misma idea que usa
// EffectCraft en crates/effects/tests/sim_golden.rs. Se hashan los píxeles, no
// el PNG: así el resultado no depende del codificador de PNG ni de la
// plataforma, solo de lo que la GPU calculó.
static uint64_t fnv1a(const std::vector<uint8_t>& v) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint8_t b : v) { h ^= b; h *= 0x100000001b3ull; }
    return h;
}

int main(int argc, char** argv) {
    std::string out = "still.png", assets = DCORE_ASSETS_DIR, sweepDir;
    uint32_t w = 1280, h = 720;
    bool sizeGiven = false;
    long frameIndex = -1;
    double benchSeconds = 0;
    double seconds = 2.0;
    bool validation = true, listOnly = false, hashOnly = false;
    DemoOptions opt;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--out") out = next();
        else if (a == "--assets") assets = next();
        else if (a == "--size") { if (std::sscanf(next(), "%ux%u", &w, &h) != 2) { std::printf("--size ANCHOxALTO\n"); return 1; } sizeGiven = true; }
        else if (a == "--video") opt.videoPath = next();
        else if (a == "--frame") frameIndex = std::atol(next());
        else if (a == "--bench") benchSeconds = std::atof(next());
        else if (a == "--software") opt.hardwareDecode = false;
        else if (a == "--cpu-color") opt.gpuColor = false;
        else if (a == "--time") seconds = std::atof(next());
        else if (a == "--clip-speed") opt.clipSpeed = std::atof(next());
        else if (a == "--effect") opt.effects.emplace_back(next());
        else if (a == "--param") {
            const std::string kv = next(); const size_t eq = kv.find('=');
            if (eq == std::string::npos) { std::printf("--param nombre=valor\n"); return 1; }
            opt.params.emplace_back(kv.substr(0, eq), float(std::atof(kv.c_str() + eq + 1)));
        }
        else if (a == "--no-overlay") opt.overlay = false;
        else if (a == "--scene-3d") opt.scene3D = true;
        else if (a == "--scene-3d-dof") { opt.scene3D = true; opt.sceneDof = true; }
        else if (a == "--scene-3d-cruce") { opt.scene3D = true; opt.sceneCross = true; }
        // Fase B1: la MISMA escena con la cámara como capa (los hashs de los
        // píxeles salen idénticos a los de su contraparte sin capa: la
        // resolución de cámara no movió el dibujo).
        else if (a == "--scene-3d-cam") { opt.scene3D = true; opt.sceneCam = true; }
        else if (a == "--scene-3d-cam-dof") { opt.scene3D = true; opt.sceneCam = true; opt.sceneDof = true; }
        else if (a == "--scene-shapes") { opt.sceneShapes = true; }
        // La mezcla en el espacio de la cámara (After Effects ✓): la misma
        // escena 3D con la capa de delante en "Multiplicar" ✓.
        else if (a == "--scene-3d-blend") { opt.scene3D = true; opt.scene3DBlend = true; }
        // Las máscaras 3D (con plano propio ✓).
        else if (a == "--scene-3d-mask") { opt.scene3D = true; opt.scene3DMask = true; }
        else if (a == "--no-validation") validation = false;
        else if (a == "--hash") hashOnly = true;
        else if (a == "--list-effects") listOnly = true;
        else if (a == "--sweep") sweepDir = next();
        else { std::printf("opción desconocida: %s\n", a.c_str()); return 1; }
    }
    if (!opt.videoPath.empty()) {
        // Con video, el lienzo toma su tamaño (ya girado) salvo que se pida otro,
        // y --frame N apunta al centro del fotograma N.
        VideoSource probe;
        std::string why;
        if (!probe.open(opt.videoPath, false, &why)) { std::printf("Fallo: %s\n", why.c_str()); return 1; }
        const VideoInfo& vi = probe.info();
        const bool sideways = vi.rotationDeg == 90 || vi.rotationDeg == 270;
        if (!sizeGiven) { w = sideways ? vi.height : vi.width; h = sideways ? vi.width : vi.height; }
        if (frameIndex >= 0) {
            if (vi.fps <= 0) { std::printf("el video no declara su cadencia; use --time\n"); return 1; }
            seconds = (double(frameIndex) + 0.5) / vi.fps;
        }
    }
    if (w < 16 || h < 16 || w > 8192 || h > 8192) { std::printf("tamaño fuera de rango\n"); return 1; }
    const TimeUs t = TimeUs(seconds * 1'000'000.0);

    VulkanContext ctx;
    if (!ctx.init(validation)) {
        // 77 = "no hay GPU" (no un fallo de dibujo): las pruebas de CTest lo
        // marcan como OMITIDA. Con DCORE_REQUIRE_GPU=1 es un fallo normal.
        std::printf("No se pudo iniciar Vulkan.\n");
        const char* req = std::getenv("DCORE_REQUIRE_GPU");
        return (req && *req && *req != '0') ? 1 : 77;
    }
    const bool validationWasActive = ctx.validationActive();
    int rc = 0;
    std::string error;
    std::vector<uint8_t> px;

    if (benchSeconds > 0) {
        if (opt.videoPath.empty()) { std::printf("--bench necesita --video\n"); rc = 1; }
        else rc = benchVideo(ctx, assets, w, h, opt, benchSeconds);
    } else if (listOnly || !sweepDir.empty()) {
        // Línea base (sin efectos) para medir cuánto cambia la imagen cada efecto.
        DemoOptions base; base.overlay = false;
        std::vector<uint8_t> basePx;
        if (!renderTo(ctx, assets, w, h, base, t, basePx, error)) { std::printf("Fallo: %s\n", error.c_str()); ctx.shutdown(); return 1; }
        const auto names = EffectRegistry::names();
        if (listOnly) { for (auto& n : names) std::printf("%s\n", n.c_str()); ctx.shutdown(); return 0; }
        std::printf("%-22s %-8s %-10s %s\n", "efecto", "estado", "cambio", "avisos");
        int failed = 0;
        for (auto& n : names) {
            // mask_composite no es un efecto de clip: el dibujante le inyecta la máscara.
            if (n == "mask_composite" || n == "mask_refine" || n == "dof_bokeh") { std::printf("%-22s %-8s\n", n.c_str(), "omitido"); continue; }
            DemoOptions o; o.overlay = false; o.effects = {n};
            const uint32_t before = VulkanContext::validationMessageCount();
            const bool ok = renderTo(ctx, assets, w, h, o, t, px, error);
            const uint32_t msgs = VulkanContext::validationMessageCount() - before;
            if (ok) {
                const std::string file = sweepDir + "/" + n + ".png";
                if (!writePng(file.c_str(), px.data(), w, h)) { error = "no se pudo escribir " + file; }
            }
            if (!ok || msgs) ++failed;
            std::printf("%-22s %-8s %-10.2f %u%s%s\n", n.c_str(), ok ? "ok" : "FALLO",
                        ok ? meanAbsDiff(px, basePx) : 0.0, msgs, ok ? "" : "  ", ok ? "" : error.c_str());
        }
        std::printf("\n%zu efectos, %d con problemas\n", names.size(), failed);
        rc = failed ? 1 : 0;
    } else if (hashOnly) {
        // Hash del fotograma, para la regresión golden (ver tools/golden.sh).
        // Se imprime el hash de los píxeles crudos: no depende del PNG.
        if (!renderTo(ctx, assets, w, h, opt, t, px, error)) { std::printf("Fallo: %s\n", error.c_str()); rc = 1; }
        else {
            // Fase B1: con la cámara como capa, el NOMBRE del caso lleva "cam".
            const bool sceneDof = opt.sceneDof;
            const bool sceneCam = opt.sceneCam && opt.scene3D && !opt.sceneCross;
            const std::string name = opt.scene3DMask ? std::string("scene_3d_mask")
                                   : opt.scene3DBlend ? std::string("scene_3d_blend")
                                   : opt.sceneShapes ? std::string("scene_shapes")
                                   : sceneCam ? (sceneDof ? std::string("scene_3d_cam_dof") : std::string("scene_3d_cam"))
                                   : sceneDof ? std::string("scene_3d_dof")
                                   : opt.sceneCross ? std::string("scene_3d_cruce")
                                   : opt.scene3D ? std::string("scene_3d")
                                   : (opt.effects.empty() ? std::string("base") : opt.effects.front());
            std::printf("%s %.3f %016llx\n", name.c_str(), seconds, (unsigned long long)fnv1a(px));
        }
    } else {
        if (!renderTo(ctx, assets, w, h, opt, t, px, error)) { std::printf("Fallo: %s\n", error.c_str()); rc = 1; }
        else if (!writePng(out.c_str(), px.data(), w, h)) { std::printf("No se pudo escribir %s\n", out.c_str()); rc = 1; }
        else std::printf("Fotograma %ux%u en t=%.2fs guardado en %s\n", w, h, seconds, out.c_str());
    }
    ctx.shutdown();
    const uint32_t msgs = VulkanContext::validationMessageCount();
    if (validationWasActive) std::printf("Avisos de validación de Vulkan: %u\n", msgs);
    else if (validation) std::printf("Validación de Vulkan NO activa: este resultado no la incluye.\n");
    if (rc == 0 && validationWasActive && msgs) rc = 2;
    return rc;
}
