// Deathcore Studio · Pruebas de integración de la interfaz (Etapa 6).
// Ejecuta acciones sin ratón (--action) sobre el motor Qt Quick y comprueba
// que las operaciones de edición, historial y guardado funcionan en el entorno real.
#include "gpu_skip.h"
#include "../render/vk/vulkan_context.h"
#include <chrono>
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
    // Cada ejecución usa perfiles ÚNICOS ✓: un perfil arrastra el candado
    // de la sesión anterior (el autoguardado ✓) y, al arrancar, la app
    // ofrece la RECUPERACIÓN de esa copia ✗ — un diálogo que se cuela en la
    // prueba ✗ y que hace que el guardado no llegue a tiempo ✗. Con un perfil
    // por ejecución, la prueba es hermética ✓ (da igual cuántas veces se
    // repita ✓, y da igual cuántas veces se haya ejecutado antes ✓).
    const std::string runId = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    // El clip de prueba va junto al binario. La ruta puede traer espacios
    // (el repo vive en "/Volumes/Miguel SSD"), y todo lo que se pase al
    // shell tiene que ir entre comillas por eso.
    std::string clipPath = argc > 2 ? argv[2]
                                    : (std::filesystem::path(argv[0]).parent_path() / "test_clip.mp4").string();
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
                      "--profile TestUI-" + runId + " "
                      "--action import:\"" + clipPath + "\" "
                      "--action seek:1.0 "
                      "--action split:1 "
                      "--action effect:2:sepia "
                      "--action undo "
                      "--action redo "
                      "--action ducking:1:0.4 "
                      "--action import_subtitles:\"" + subsIn + "\" "
                      "--action save:\"" + projOut + "\" "
                      "--action export_subtitles:\"" + subsOut + "\" "
                      "--capture \"" + captureOut + "\" "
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
                           "--profile TestTracker-" + runId + " "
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

    // ── La rotoscopia: la orden cambia el MODELO de verdad ────────────────
    // La orden «rotoscope_mask» (el registro único ✓) enciende el
    // interruptor de una máscara ✓. Aquí se comprueba que el modelo cambia
    // DE VERDAD: el proyecto guardado lleva la máscara con el interruptor
    // encendido ✓ (no un ok() vacío ✗).
    {
        const std::string rotoProj = "/tmp/dcore_ui_test_roto.dcproj";
        std::filesystem::remove(rotoProj);
        // La ruta va entre comillas ✓: el repo vive en "/Volumes/Miguel SSD" ✓.
        // El JSON va ESCAPADO para el shell ✓: si no, el shell se come las
        // comillas ✗ y la orden recibe los argumentos vacíos ✗ (con el clip
        // a 0, la rotoscopia no hace nada ✗ y la prueba no probaría nada ✓).
        std::string cmd3 = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                           "--profile TestRoto-" + runId + " "
                           "--action import:\"" + clipPath + "\" "
                           "--action 'cmd:add_mask:{\"clip\":1}' "
                           "--action 'cmd:rotoscope_mask:{\"clip\":1,\"index\":0,\"follow\":true}' "
                           "--action save:\"" + rotoProj + "\" "
                           "--capture /tmp/dcore_ui_test_roto.png "
                           "--capture-after 6000 > /dev/null 2>&1";
        const int ret3 = std::system(cmd3.c_str());
        if (ret3 != 0) {
            std::cerr << "[ERROR] La app con la rotoscopia terminó con código: " << ret3 << "\n";
            return 12;
        }
        if (!std::filesystem::exists(rotoProj)) {
            std::cerr << "[ERROR] La rotoscopia rompió la app (no se guardó el proyecto).\n";
            return 13;
        }
        std::ifstream rf(rotoProj);
        const std::string rc((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
        // El interruptor tiene que estar ENCENDIDO en el proyecto guardado ✓
        // (el proyecto se guarda con sangrías ✓: "clave": valor ✓).
        if (rc.find("\"followsTrack\": 1") == std::string::npos) {
            std::cerr << "[ERROR] La orden no cambió el modelo: la máscara guardada no lleva el interruptor.\n";
            return 14;
        }
        std::filesystem::remove(rotoProj);
        std::filesystem::remove("/tmp/dcore_ui_test_roto.png");
    }

    // ── El historial CON NOMBRE: del motor hasta la orden ────────────────
    // Una orden que edita deja un paso en el historial con SU nombre; la
    // orden «history_labels» devuelve ese nombre (lo que el motor publicó de
    // vuelta al registro). Aquí se comprueba el camino entero —orden → puente
    // → motor → registro → orden—, no solo el motor.
    {
        // El log de la app: en macOS, ~/Library/Logs/<app>/studio.log (el
        // nombre lleva el perfil); en el resto, el directorio de datos local.
        auto readAppLog = [](const std::string& appName) -> std::string {
            const char* h = getenv("HOME");
            const std::string home = h ? h : "";
            const std::string paths[2] = {home + "/Library/Logs/" + appName + "/studio.log",
                                          home + "/.local/share/" + appName + "/logs/studio.log"};
            for (const std::string& p : paths) {
                std::ifstream f(p);
                if (f) return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            }
            return {};
        };
        // El JSON va entre comillas simples: si no, el shell se come las
        // comillas del JSON y el argumento llega sin ellas.
        std::string cmd4 = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                           "--profile TestHistorial-" + runId + " "
                           "--action import:\"" + clipPath + "\" "
                           "--action sleep:900 "
                           "--action 'cmd:duplicate_clip:{\"clip\":1}' "
                           "--action sleep:900 "
                           "--action 'cmd:history_labels:{}' "
                           "--capture /tmp/dcore_ui_test_historial.png "
                           "--capture-after 9000 > /dev/null 2>&1";
        const int ret4 = std::system(cmd4.c_str());
        if (ret4 != 0) {
            std::cerr << "[ERROR] La app con el historial con nombre terminó con código: " << ret4 << "\n";
            return 15;
        }
        const std::string hlog = readAppLog("Deathcore Studio (TestHistorial)");
        if (hlog.find("\"undo_label\":\"Duplicar clip\"") == std::string::npos) {
            std::cerr << "[ERROR] La orden history_labels no devolvió el nombre del paso del historial.\n"
                      << "--- log ---\n" << hlog << "\n--------\n";
            return 16;
        }
        std::filesystem::remove("/tmp/dcore_ui_test_historial.png");
    }

    // ── Recorte de trazo animable (Trim Path con keyframes) ─────────────
    {
        const std::string trimProj = "/tmp/dcore_ui_test_trim.dcproj";
        const std::string trimCap = "/tmp/dcore_ui_test_trim.png";
        std::filesystem::remove(trimProj);
        std::filesystem::remove(trimCap);
        std::string cmd5 = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                           "--profile TestTrim-" + runId + " "
                           "--action 'cmd:new_project:{}' "
                           "--action sleep:400 "
                           "--action 'cmd:add_shape:{\"type\":\"ellipse\",\"style\":{\"stroke\":true,\"fill\":false,\"trim\":true}}' "
                           "--action sleep:700 "
                           "--action 'cmd:add_keyframe:{\"clip\":1,\"property\":\"trim_end\",\"time\":0.0,\"value\":0.15}' "
                           "--action 'cmd:add_keyframe:{\"clip\":1,\"property\":\"trim_end\",\"time\":2.0,\"value\":0.85}' "
                           "--action 'cmd:add_keyframe:{\"clip\":1,\"property\":\"trim_start\",\"time\":0.5,\"value\":0.05}' "
                           "--action 'cmd:add_keyframe:{\"clip\":1,\"property\":\"trim_start\",\"time\":2.0,\"value\":0.45}' "
                           "--action 'cmd:set_shape_style:{\"clip\":1,\"style\":{\"strokeCap\":\"square\",\"strokeJoin\":\"miter\",\"dashLength\":18,\"dashGap\":10,\"taperStartLength\":30,\"waveAmount\":40}}' "
                           "--action 'cmd:viewer_controls:{\"preview_resolution\":\"half\",\"show_layer_controls\":false,\"show_transparency_grid\":true}' "
                           "--action seek:1.0 "
                           "--action sleep:400 "
                           "--action save:\"" + trimProj + "\" "
                           "--capture \"" + trimCap + "\" "
                           "--capture-after 9000 > /dev/null 2>&1";
        const int ret5 = std::system(cmd5.c_str());
        if (ret5 != 0) {
            std::cerr << "[ERROR] La app con trim animable terminó con código: " << ret5 << "\n";
            return 17;
        }
        std::ifstream tf(trimProj);
        if (!tf) {
            std::cerr << "[ERROR] No se guardó el proyecto de recorte animable.\n";
            return 18;
        }
        const std::string tc((std::istreambuf_iterator<char>(tf)), std::istreambuf_iterator<char>());
        if (tc.find("\"customProps\"") == std::string::npos ||
            tc.find("\"trim_end\"") == std::string::npos ||
            tc.find("\"trim_start\"") == std::string::npos ||
            tc.find("dashLength") == std::string::npos ||
            tc.find("waveAmount") == std::string::npos ||
            tc.find("2000000") == std::string::npos) {
            std::cerr << "[ERROR] El proyecto guardado no conservó los keyframes de recorte de trazo.\n";
            return 19;
        }
        std::filesystem::remove(trimProj);
        std::filesystem::remove(trimCap);
    }

    std::filesystem::remove(projOut);
    std::filesystem::remove(captureOut);
    std::filesystem::remove(subsIn);
    std::filesystem::remove(subsOut);

    std::cout << "dcore_studio_ui_tests: todas las comprobaciones de UI pasaron correctamente.\n";
    return 0;
}
