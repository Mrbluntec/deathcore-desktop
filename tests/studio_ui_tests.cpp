// Deathcore Studio · Pruebas de integración de la interfaz (Etapa 6).
// Ejecuta acciones sin ratón (--action) sobre el motor Qt Quick y comprueba
// que las operaciones de edición, historial y guardado funcionan en el entorno real.
#include "gpu_skip.h"
#include "../render/vk/vulkan_context.h"
#include <cstdlib>
#include <iostream>
#include <string>
#include <fstream>
#include <filesystem>

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Uso: dcore_studio_ui_tests <ruta_al_bundle_o_binario_dcore_studio>\n";
        return 1;
    }
    // La prueba mueve la aplicación de verdad: sin Vulkan (un runner sin GPU
    // ✓) no puede hacer nada, así que se OMITE (nunca se da por buena ✓).
    dcore::VulkanContext gpu;
    if (!gpu.init(true)) return dcore::test::skipWithoutGpu("dcore_studio_ui_tests");
    const std::string appPath = argv[1];
    std::string clipPath = argc > 2 ? argv[2] : (std::filesystem::current_path() / "build" / "test_clip.mp4").string();
    const std::string projOut = "/tmp/dcore_ui_test_project.dcproj";
    const std::string captureOut = "/tmp/dcore_ui_test_capture.png";
    const std::string subsIn = "/tmp/dcore_ui_test_subs.srt";
    const std::string subsOut = "/tmp/dcore_ui_test_subs_out.srt";

    std::filesystem::remove(projOut);
    std::filesystem::remove(captureOut);
    std::filesystem::remove(subsOut);
    // Subtítulos de entrada: dos bloques, con acentos y una segunda línea.
    {
        std::ofstream s(subsIn, std::ios::binary);
        s << "1\r\n00:00:00,500 --> 00:00:01,500\r\nHola, subtítulo\r\n\r\n"
             "2\r\n00:00:02,000 --> 00:00:03,000\r\nSegunda línea\r\ncon dos renglones\r\n\r\n";
    }

    // Secuencia de prueba: importar, saltar, cortar, aplicar efecto, deshacer,
    // rehacer, ducking, importar subtítulos, guardar y exportarlos.
    std::string cmd = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                      "--profile TestUI "
                      "--action import:" + clipPath + " "
                      "--action seek:1.0 "
                      "--action split:1 "
                      "--action effect:2:sepia "
                      "--action undo "
                      "--action redo "
                      "--action ducking:1:0.4 "
                      "--action import_subtitles:" + subsIn + " "
                      "--action save:" + projOut + " "
                      "--action export_subtitles:" + subsOut + " "
                      "--capture " + captureOut + " "
                      "--capture-after 6000 > /dev/null 2>&1";

    int ret = std::system(cmd.c_str());
    if (ret != 0) {
        std::cerr << "[ERROR] Falló la ejecución de Deathcore Studio con código: " << ret << "\n";
        return 1;
    }

    if (!std::filesystem::exists(projOut) || std::filesystem::file_size(projOut) < 500) {
        std::cerr << "[ERROR] No se generó el archivo de proyecto .dcproj o está incompleto.\n";
        return 2;
    }

    if (!std::filesystem::exists(captureOut) || std::filesystem::file_size(captureOut) < 5000) {
        std::cerr << "[ERROR] No se generó la captura de UI o está vacía.\n";
        return 3;
    }

    // Comprobar contenido básico del proyecto guardado
    std::ifstream f(projOut);
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (content.find("videoTracks") == std::string::npos || content.find("test_clip.mp4") == std::string::npos) {
        std::cerr << "[ERROR] El contenido del proyecto guardado no contiene los clips esperados.\n";
        return 4;
    }
    // El ducking es un ajuste del proyecto: tiene que llegar al archivo.
    if (content.find("\"ducking\"") == std::string::npos || content.find("\"duckingAmount\"") == std::string::npos) {
        std::cerr << "[ERROR] El proyecto guardado no guardó el ducking.\n";
        return 5;
    }
    // Los subtítulos importados tienen que ser clips de texto del proyecto.
    if (content.find("Hola, subt") == std::string::npos ||
        content.find("Segunda l") == std::string::npos) {
        std::cerr << "[ERROR] El proyecto guardado no contiene los subtítulos importados.\n";
        return 6;
    }
    // Y la exportación SRT tiene que escribir los dos bloques con sus tiempos.
    {
        std::ifstream sf(subsOut, std::ios::binary);
        if (!sf) {
            std::cerr << "[ERROR] No se generó el archivo SRT exportado.\n";
            return 7;
        }
        const std::string srt((std::istreambuf_iterator<char>(sf)), std::istreambuf_iterator<char>());
        if (srt.find("00:00:00,500 --> 00:00:01,500") == std::string::npos ||
            srt.find("00:00:02,000 --> 00:00:03,000") == std::string::npos ||
            srt.find("Segunda línea") == std::string::npos) {
            std::cerr << "[ERROR] El SRT exportado no tiene los subtítulos esperados.\n";
            return 8;
        }
    }

    // ── La herramienta del seguimiento en el visor ──────────────────────
    // La pestaña de seguimiento enciende el overlay (el recuadro y el punto
    // sobre el rasgo ✓) y al arrastrar se escribe el recuadro en el motor ✓.
    // Aquí se comprueba que la herramienta EXISTE y que se enciende sin
    // romper la app ✓ (que el recuadro llegue al motor lo comprueba la
    // prueba del núcleo, que ya lo hacía con la orden de IA ✓).
    {
        const std::string trkProj = "/tmp/dcore_ui_test_tracker.dcproj";
        std::filesystem::remove(trkProj);
        std::string cmd2 = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                           "--profile TestTracker "
                           "--action import:" + clipPath + " "
                           "--action insptab:track "
                           "--action tracker:on "
                           "--action save:" + trkProj + " "
                           "--capture /tmp/dcore_ui_test_tracker.png "
                           "--capture-after 6000 > /dev/null 2>&1";
        const int ret2 = std::system(cmd2.c_str());
        if (ret2 != 0) {
            std::cerr << "[ERROR] La app con la herramienta de seguimiento terminó con código: " << ret2 << "\n";
            return 9;
        }
        if (!std::filesystem::exists(trkProj)) {
            std::cerr << "[ERROR] La herramienta del seguimiento rompió la app (no se guardó el proyecto).\n";
            return 10;
        }
        // El proyecto tiene que llevar la región del seguimiento. Las claves
        // del formato son trackCx/trackCy/trackW/trackH ✓ (no "track": el
        // nombre del bloque del JSON es otro ✓).
        {
            std::ifstream tf(trkProj);
            const std::string tc((std::istreambuf_iterator<char>(tf)), std::istreambuf_iterator<char>());
            if (tc.find("trackCx") == std::string::npos || tc.find("trackCy") == std::string::npos ||
                tc.find("trackW") == std::string::npos || tc.find("trackH") == std::string::npos) {
                std::cerr << "[ERROR] El proyecto no guardó la región del seguimiento.\n";
                return 11;
            }
        }
        std::filesystem::remove(trkProj);
        std::filesystem::remove("/tmp/dcore_ui_test_tracker.png");
    }

    std::filesystem::remove(projOut);
    std::filesystem::remove(captureOut);
    std::filesystem::remove(subsIn);
    std::filesystem::remove(subsOut);

    std::cout << "dcore_studio_ui_tests: todas las comprobaciones de UI pasaron correctamente.\n";
    return 0;
}
