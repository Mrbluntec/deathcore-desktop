// Deathcore Studio · escritorio — ventana de vista previa (etapa 2).
// Abre una ventana y reproduce en bucle la escena de demostración con el
// compositor y los efectos reales del motor. Todavía no carga video.
//
//   dcore_preview [--video archivo] [--effect NOMBRE] [--param nombre=valor] [--frames N]
//                 [--capture archivo.png] [--no-validation]
//
// Teclas: Espacio pausa · ← → mueven medio segundo · Esc sale.
#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include "../platform/desktop/demo_scene.h"
#include "../platform/desktop/gpu_transfer.h"
#include "../platform/desktop/png_write.h"
#include "../render/vk/preview_surface.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef DCORE_ASSETS_DIR
#define DCORE_ASSETS_DIR "assets"
#endif

using namespace dcore;
using namespace dcore::desktop;

namespace {
struct AppState {
    PreviewSurface* surface = nullptr;
    bool paused = false;
    double seekSeconds = 0;
    bool resized = false;
    int fbW = 0, fbH = 0;
};
void onKey(GLFWwindow* win, int key, int, int action, int) {
    if (action != GLFW_PRESS && action != GLFW_REPEAT) return;
    auto* st = static_cast<AppState*>(glfwGetWindowUserPointer(win));
    if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(win, GLFW_TRUE);
    else if (key == GLFW_KEY_SPACE && action == GLFW_PRESS) st->paused = !st->paused;
    else if (key == GLFW_KEY_RIGHT) st->seekSeconds += 0.5;
    else if (key == GLFW_KEY_LEFT) st->seekSeconds -= 0.5;
}
void onResize(GLFWwindow* win, int w, int h) {
    auto* st = static_cast<AppState*>(glfwGetWindowUserPointer(win));
    st->fbW = w; st->fbH = h; st->resized = true;
}
} // namespace

int main(int argc, char** argv) {
    std::string assets = DCORE_ASSETS_DIR, capture;
    bool validation = true;
    long maxFrames = -1;
    DemoOptions opt;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--assets") assets = next();
        else if (a == "--effect") opt.effects.emplace_back(next());
        else if (a == "--param") {
            const std::string kv = next(); const size_t eq = kv.find('=');
            if (eq == std::string::npos) { std::printf("--param nombre=valor\n"); return 1; }
            opt.params.emplace_back(kv.substr(0, eq), float(std::atof(kv.c_str() + eq + 1)));
        }
        else if (a == "--video") opt.videoPath = next();
        else if (a == "--software") opt.hardwareDecode = false;
        else if (a == "--cpu-color") opt.gpuColor = false;
        else if (a == "--no-overlay") opt.overlay = false;
        else if (a == "--frames") maxFrames = std::atol(next());
        else if (a == "--capture") capture = next();
        else if (a == "--no-validation") validation = false;
        else { std::printf("opción desconocida: %s\n", a.c_str()); return 1; }
    }

    // Lienzo: 1920x1080, o el tamaño del video (ya girado) si se da uno.
    uint32_t canvasW = 1920, canvasH = 1080;
    if (!opt.videoPath.empty()) {
        VideoSource probe;
        std::string why;
        if (!probe.open(opt.videoPath, false, &why)) { std::printf("Fallo: %s\n", why.c_str()); return 1; }
        const VideoInfo& vi = probe.info();
        const bool sideways = vi.rotationDeg == 90 || vi.rotationDeg == 270;
        canvasW = sideways ? vi.height : vi.width;
        canvasH = sideways ? vi.width : vi.height;
        if (canvasW < 16 || canvasH < 16 || canvasW > 8192 || canvasH > 8192) { std::printf("tamaño de video fuera de rango\n"); return 1; }
    }

    if (!glfwInit()) { std::printf("No se pudo iniciar GLFW.\n"); return 1; }
    if (!glfwVulkanSupported()) { std::printf("GLFW no encuentra Vulkan en este equipo.\n"); glfwTerminate(); return 1; }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    // Ventana con la proporción del lienzo, de 720 de alto como mucho 1280 de ancho.
    int winH = 720, winW = int(720.0 * canvasW / canvasH + 0.5);
    if (winW > 1280) { winW = 1280; winH = int(1280.0 * canvasH / canvasW + 0.5); }
    GLFWwindow* win = glfwCreateWindow(winW, winH, "Deathcore Studio — vista previa", nullptr, nullptr);
    if (!win) { std::printf("No se pudo crear la ventana.\n"); glfwTerminate(); return 1; }
    glfwSetWindowAspectRatio(win, int(canvasW), int(canvasH));

    int rc = 0;
    VulkanContext ctx;
    uint32_t extCount = 0;
    const char** exts = glfwGetRequiredInstanceExtensions(&extCount);
    for (uint32_t i = 0; i < extCount; ++i) ctx.addInstanceExtension(exts[i]);
    if (!ctx.init(validation)) { std::printf("No se pudo iniciar Vulkan.\n"); glfwDestroyWindow(win); glfwTerminate(); return 1; }
    const bool validationWasActive = ctx.validationActive();

    PreviewSurface surface;
    DesktopRenderer renderer;
    AppState st; st.surface = &surface;
    glfwSetWindowUserPointer(win, &st);
    glfwSetKeyCallback(win, onKey);
    glfwSetFramebufferSizeCallback(win, onResize);
    glfwGetFramebufferSize(win, &st.fbW, &st.fbH);
    {
        Timeline tl; // se destruye antes de renderer.shutdown()
        TimeUs sceneDuration = kDemoDuration;
        VkSurfaceKHR vkSurface = VK_NULL_HANDLE;
        std::string error;
        if (glfwCreateWindowSurface(ctx.instance(), win, nullptr, &vkSurface) != VK_SUCCESS) error = "no se pudo crear la superficie de la ventana";
        else if (!surface.create(ctx, vkSurface, uint32_t(st.fbW), uint32_t(st.fbH))) error = "no se pudo crear la cadena de presentación";
        else if (!renderer.init(ctx, assets, canvasW, canvasH)) error = "no se pudo iniciar el dibujo";
        else error = buildDemoScene(renderer, ctx, tl, opt, &sceneDuration);

        if (!error.empty()) { std::printf("Fallo: %s\n", error.c_str()); rc = 1; }
        else {
            using clock = std::chrono::steady_clock;
            auto last = clock::now();
            const auto begin = last;
            double playhead = 0; // segundos
            long frames = 0, presented = 0;
            while (!glfwWindowShouldClose(win) && (maxFrames < 0 || frames < maxFrames)) {
                glfwPollEvents();
                const auto now = clock::now();
                const double dt = std::chrono::duration<double>(now - last).count();
                last = now;
                if (!st.paused) playhead += dt;
                playhead += st.seekSeconds; st.seekSeconds = 0;
                const double loop = double(sceneDuration) / 1e6;
                playhead = playhead - loop * std::floor(playhead / loop);
                if (st.resized) { st.resized = false; surface.requestRecreate(uint32_t(st.fbW), uint32_t(st.fbH)); }
                if (st.fbW == 0 || st.fbH == 0) { glfwWaitEventsTimeout(0.1); continue; } // minimizada

                const uint64_t v = renderer.render(tl, TimeUs(playhead * 1e6));
                if (!v) { std::printf("Fallo al dibujar; se detiene.\n"); rc = 1; break; }
                if (surface.present(renderer.target(), renderer.sync(), v)) ++presented;
                ++frames;
            }
            const double total = std::chrono::duration<double>(clock::now() - begin).count();
            if (rc == 0 && !capture.empty()) {
                std::vector<uint8_t> px;
                vkDeviceWaitIdle(ctx.device());
                if (readbackRgba(ctx, renderer.target(), px) &&
                    writePng(capture.c_str(), px.data(), renderer.width(), renderer.height()))
                    std::printf("Último fotograma guardado en %s\n", capture.c_str());
                else { std::printf("No se pudo guardar la captura.\n"); rc = 1; }
            }
            std::printf("%ld fotogramas dibujados, %ld presentados en %.2f s (%.1f por segundo)\n",
                        frames, presented, total, total > 0 ? frames / total : 0.0);
            if (!opt.videoPath.empty()) {
                uint64_t decoded = 0, seeks = 0;
                renderer.videoStats(&decoded, &seeks);
                std::printf("Video: %llu fotogramas decodificados (%.1f por segundo), %llu saltos\n",
                            (unsigned long long)decoded, total > 0 ? double(decoded) / total : 0.0, (unsigned long long)seeks);
            }
            if (rc == 0 && frames > 0 && presented == 0) { std::printf("Ningún fotograma llegó a la ventana.\n"); rc = 1; }
        }
    }
    surface.destroy();
    renderer.shutdown();
    ctx.shutdown();
    glfwDestroyWindow(win);
    glfwTerminate();
    const uint32_t msgs = VulkanContext::validationMessageCount();
    if (validationWasActive) std::printf("Avisos de validación de Vulkan: %u\n", msgs);
    else if (validation) std::printf("Validación de Vulkan NO activa: este resultado no la incluye.\n");
    if (rc == 0 && validationWasActive && msgs) rc = 2;
    return rc;
}
