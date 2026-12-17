// Deathcore Studio · Pruebas de integración de la interfaz (Etapa 6).
// Ejecuta acciones sin ratón (--action) sobre el motor Qt Quick y comprueba
// que las operaciones de edición, historial y guardado funcionan en el entorno real.
//
// La app se lanza SIN shell (studio_process.h): los argumentos van en una
// lista, así que ni las rutas con espacios ("/Volumes/Miguel SSD") ni el JSON
// de las órdenes necesitan comillas, y la prueba corre igual en macOS, Linux
// y Windows. Los ficheros temporales van al directorio temporal del sistema.
#include "gpu_skip.h"
#include "studio_process.h"
#include "../render/vk/vulkan_context.h"
#include <QCoreApplication>
#include <QSettings>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// La altura guardada de la línea de tiempo en los ajustes de un PERFIL de la
// app: organización «Deathcore», aplicación «Deathcore Studio (perfil)» y
// categoría «workspaceLayoutV3» (la del tipo Settings de WorkspaceLayout.qml).
// El perfil es ÚNICO de cada ejecución: los ajustes de la persona no se tocan
// nunca (aquí no hay ni entorno ni HOME aparte: el aislamiento lo da el
// nombre del perfil, que nadie más usa).

// Con el perfil puesto, el QSettings del proceso apunta al de la app.
inline void useStudioProfile(const std::string& profile) {
    QCoreApplication::setOrganizationName(QString::fromLatin1(dcore::test::kStudioOrg));
    QCoreApplication::setApplicationName(QString::fromStdString(dcore::test::studioAppName(profile)));
}

// Devuelve el proceso a su aplicación (para no tocar la de la prueba).
inline void restoreAppName(const QString& org, const QString& app) {
    QCoreApplication::setOrganizationName(org);
    QCoreApplication::setApplicationName(app);
}

// Escribe el valor y comprueba que ha quedado donde la app lo va a leer.
inline bool writeStored(const QString& key, int value) {
    QSettings s;
    s.setValue(key, value);
    s.sync();
    return s.contains(key) && s.value(key).toInt() == value;
}

// El valor guardado (o «no está» si la clave no existe).
inline bool readStored(const QString& key, int* out) {
    QSettings s;
    if (!s.contains(key)) return false;
    *out = s.value(key).toInt();
    return true;
}

constexpr const char* kTimelineHeightKey = "workspaceLayoutV3/timelineHeight";

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication qapp(argc, argv);
    if (argc < 2) {
        std::cerr << "Uso: dcore_studio_ui_tests <ruta_al_bundle_o_binario_dcore_studio>\n";
        return 1;
    }
    // La prueba mueve la aplicación de verdad: sin Vulkan (un runner sin GPU
    // ✓) no puede hacer nada, así que se OMITE (nunca se da por buena ✓).
    dcore::VulkanContext gpu;
    if (!gpu.init(true)) return dcore::test::skipWithoutGpu("dcore_studio_ui_tests");
    gpu.shutdown();
    using dcore::test::runStudio;
    using dcore::test::tempPath;
    const std::string appPath = argv[1];
    // Cada ejecución usa perfiles ÚNICOS ✓: un perfil arrastra el candado
    // de la sesión anterior (el autoguardado ✓) y, al arrancar, la app
    // ofrece la RECUPERACIÓN de esa copia ✗ — un diálogo que se cuela en la
    // prueba ✗ y que hace que el guardado no llegue a tiempo ✗. Con un perfil
    // por ejecución, la prueba es hermética ✓ (da igual cuántas veces se
    // repita ✓, y da igual cuántas veces se haya ejecutado antes ✓).
    const std::string runId = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    // El clip de prueba: el que pasa CMake o, si no pasa ninguno, el que va
    // junto al binario. Sin clip no se prueba nada (importar "" no falla: la
    // app sigue con su proyecto vacío y la prueba se rompía mucho después,
    // con un mensaje que no decía por qué).
    const std::string clipPath = argc > 2 && argv[2][0] != '\0'
        ? std::string(argv[2])
        : (std::filesystem::path(argv[0]).parent_path() / "test_clip.mp4").string();
    if (!std::filesystem::exists(clipPath)) {
        std::cerr << "[ERROR] No está el clip de prueba (" << clipPath << "): hace falta ffmpeg al configurar.\n";
        return 1;
    }
    const std::string projOut = tempPath("dcore_ui_test_project.dcproj");
    const std::string captureOut = tempPath("dcore_ui_test_capture.png");
    const std::string subsIn = tempPath("dcore_ui_test_subs.srt");
    const std::string subsOut = tempPath("dcore_ui_test_subs_out.srt");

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
    const auto run1 = runStudio(appPath, {
        "--profile", "TestUI-" + runId,
        "--action", "import:" + clipPath,
        "--action", "seek:1.0",
        "--action", "split:1",
        "--action", "effect:2:sepia",
        "--action", "undo",
        "--action", "redo",
        "--action", "ducking:1:0.4",
        "--action", "import_subtitles:" + subsIn,
        "--action", "save:" + projOut,
        "--action", "export_subtitles:" + subsOut,
        "--capture", captureOut,
        "--capture-after", "6000"});
    if (!run1.ok()) {
        std::cerr << "[ERROR] Falló la ejecución de Deathcore Studio: " << run1.describe() << "\n";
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
    const std::string content = readFile(projOut);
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
        if (!std::filesystem::exists(subsOut)) {
            std::cerr << "[ERROR] No se generó el archivo SRT exportado.\n";
            return 7;
        }
        const std::string srt = readFile(subsOut);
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
        const std::string trkProj = tempPath("dcore_ui_test_tracker.dcproj");
        const std::string trkCap = tempPath("dcore_ui_test_tracker.png");
        std::filesystem::remove(trkProj);
        const auto run2 = runStudio(appPath, {
            "--profile", "TestTracker-" + runId,
            "--action", "import:" + clipPath,
            "--action", "insptab:track",
            "--action", "tracker:on",
            "--action", "save:" + trkProj,
            "--capture", trkCap,
            "--capture-after", "6000"});
        if (!run2.ok()) {
            std::cerr << "[ERROR] La app con la herramienta de seguimiento terminó: " << run2.describe() << "\n";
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
            const std::string tc = readFile(trkProj);
            if (tc.find("trackCx") == std::string::npos || tc.find("trackCy") == std::string::npos ||
                tc.find("trackW") == std::string::npos || tc.find("trackH") == std::string::npos) {
                std::cerr << "[ERROR] El proyecto no guardó la región del seguimiento.\n";
                return 11;
            }
        }
        std::filesystem::remove(trkProj);
        std::filesystem::remove(trkCap);
    }

    // ── La rotoscopia: la orden cambia el MODELO de verdad ────────────────
    // La orden «rotoscope_mask» (el registro único ✓) enciende el
    // interruptor de una máscara ✓. Aquí se comprueba que el modelo cambia
    // DE VERDAD: el proyecto guardado lleva la máscara con el interruptor
    // encendido ✓ (no un ok() vacío ✗). El JSON viaja tal cual: sin shell no
    // hay comillas que se coma nadie.
    {
        const std::string rotoProj = tempPath("dcore_ui_test_roto.dcproj");
        const std::string rotoCap = tempPath("dcore_ui_test_roto.png");
        std::filesystem::remove(rotoProj);
        const auto run3 = runStudio(appPath, {
            "--profile", "TestRoto-" + runId,
            "--action", "import:" + clipPath,
            "--action", R"(cmd:add_mask:{"clip":1})",
            "--action", R"(cmd:rotoscope_mask:{"clip":1,"index":0,"follow":true})",
            "--action", "save:" + rotoProj,
            "--capture", rotoCap,
            "--capture-after", "6000"});
        if (!run3.ok()) {
            std::cerr << "[ERROR] La app con la rotoscopia terminó: " << run3.describe() << "\n";
            return 12;
        }
        if (!std::filesystem::exists(rotoProj)) {
            std::cerr << "[ERROR] La rotoscopia rompió la app (no se guardó el proyecto).\n";
            return 13;
        }
        const std::string rc = readFile(rotoProj);
        // El interruptor tiene que estar ENCENDIDO en el proyecto guardado ✓
        // (el proyecto se guarda con sangrías ✓: "clave": valor ✓).
        if (rc.find("\"followsTrack\": 1") == std::string::npos) {
            std::cerr << "[ERROR] La orden no cambió el modelo: la máscara guardada no lleva el interruptor.\n";
            return 14;
        }
        std::filesystem::remove(rotoProj);
        std::filesystem::remove(rotoCap);
    }

    // ── El historial CON NOMBRE: del motor hasta la orden ────────────────
    // Una orden que edita deja un paso en el historial con SU nombre; la
    // orden «history_labels» devuelve ese nombre (lo que el motor publicó de
    // vuelta al registro). Aquí se comprueba el camino entero —orden → puente
    // → motor → registro → orden—, no solo el motor. El log es el del perfil
    // de ESTA ejecución (el nombre lleva el runId).
    {
        const std::string profile = "TestHistorial-" + runId;
        const std::string histCap = tempPath("dcore_ui_test_historial.png");
        const auto run4 = runStudio(appPath, {
            "--profile", profile,
            "--action", "import:" + clipPath,
            "--action", "sleep:900",
            "--action", R"(cmd:duplicate_clip:{"clip":1})",
            "--action", "sleep:900",
            "--action", "cmd:history_labels:{}",
            "--capture", histCap,
            "--capture-after", "9000"});
        if (!run4.ok()) {
            std::cerr << "[ERROR] La app con el historial con nombre terminó: " << run4.describe() << "\n";
            return 15;
        }
        const std::string logPath = dcore::test::studioLogPath(profile);
        const std::string hlog = readFile(logPath);
        if (hlog.find("\"undo_label\":\"Duplicar clip\"") == std::string::npos) {
            std::cerr << "[ERROR] La orden history_labels no devolvió el nombre del paso del historial.\n"
                      << "--- log (" << logPath << ") ---\n" << hlog << "\n--------\n";
            return 16;
        }
        std::filesystem::remove(histCap);
    }

    // ── Recorte de trazo animable (Trim Path con keyframes) ─────────────
    {
        const std::string trimProj = tempPath("dcore_ui_test_trim.dcproj");
        const std::string trimCap = tempPath("dcore_ui_test_trim.png");
        std::filesystem::remove(trimProj);
        std::filesystem::remove(trimCap);
        const auto run5 = runStudio(appPath, {
            "--profile", "TestTrim-" + runId,
            "--action", "cmd:new_project:{}",
            "--action", "sleep:400",
            "--action", R"(cmd:add_shape:{"type":"ellipse","style":{"stroke":true,"fill":false,"trim":true}})",
            "--action", "sleep:700",
            "--action", R"(cmd:add_keyframe:{"clip":1,"property":"trim_end","time":0.0,"value":0.15})",
            "--action", R"(cmd:add_keyframe:{"clip":1,"property":"trim_end","time":2.0,"value":0.85})",
            "--action", R"(cmd:add_keyframe:{"clip":1,"property":"trim_start","time":0.5,"value":0.05})",
            "--action", R"(cmd:add_keyframe:{"clip":1,"property":"trim_start","time":2.0,"value":0.45})",
            "--action", R"(cmd:set_shape_style:{"clip":1,"style":{"strokeCap":"square","strokeJoin":"miter","dashLength":18,"dashGap":10,"taperStartLength":30,"waveAmount":40}})",
            "--action", R"(cmd:viewer_controls:{"preview_resolution":"half","show_layer_controls":false,"show_transparency_grid":true})",
            "--action", "seek:1.0",
            "--action", "sleep:400",
            "--action", "save:" + trimProj,
            "--capture", trimCap,
            "--capture-after", "9000"});
        if (!run5.ok()) {
            std::cerr << "[ERROR] La app con trim animable terminó: " << run5.describe() << "\n";
            return 17;
        }
        if (!std::filesystem::exists(trimProj)) {
            std::cerr << "[ERROR] No se guardó el proyecto de recorte animable.\n";
            return 18;
        }
        const std::string tc = readFile(trimProj);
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

    // ── Los atajos del área de trabajo se apartan mientras se escribe ────
    // «Ctrl+Shift+I» limpia el In del área de trabajo. Con un campo de texto
    // enfocado (el buscador de la biblioteca), el atajo NO debe activarse: si
    // se activara, limpiaría el área de trabajo en silencio mientras la
    // persona escribe. Se comprueba con la app de verdad: la tecla se
    // sintetiza («key:») y el resultado se mira en el proyecto guardado.
    {
        // a) CONTROL: sin campo de texto, el atajo SÍ se activa (el área de
        //    trabajo queda vacía y no se guarda en el proyecto).
        const std::string ctrlProj = tempPath("dcore_ui_test_work_ctrl.dcproj");
        const std::string ctrlCap = tempPath("dcore_ui_test_work_ctrl.png");
        std::filesystem::remove(ctrlProj);
        const auto runA = runStudio(appPath, {
            "--profile", "TestWorkCtrl-" + runId,
            "--action", "import:" + clipPath,
            "--action", "seek:1.0",
            "--action", "key:I",              // marca el In en el cabezal
            "--action", "key:I:Shift:Ctrl",   // lo limpia
            "--action", "save:" + ctrlProj,
            "--capture", ctrlCap,
            "--capture-after", "6000"});
        if (!runA.ok()) {
            std::cerr << "[ERROR] La app del control del área de trabajo terminó: " << runA.describe() << "\n";
            return 20;
        }
        if (!std::filesystem::exists(ctrlProj)) {
            std::cerr << "[ERROR] El control no guardó el proyecto.\n";
            return 21;
        }
        if (readFile(ctrlProj).find("workArea") != std::string::npos) {
            std::cerr << "[ERROR] El atajo de limpiar el In NO se activó en el control: "
                         "sin campo de texto tiene que activarse (si no, la prueba no prueba nada).\n";
            return 22;
        }
        std::filesystem::remove(ctrlProj);
        std::filesystem::remove(ctrlCap);

        // b) Con un campo de texto enfocado, el atajo NO se activa: el área de
        //    trabajo sigue en pie (el In sigue donde se marcó).
        const std::string escProj = tempPath("dcore_ui_test_work_escribiendo.dcproj");
        const std::string escCap = tempPath("dcore_ui_test_work_escribiendo.png");
        std::filesystem::remove(escProj);
        const auto runB = runStudio(appPath, {
            "--profile", "TestWorkTxt-" + runId,
            "--action", "import:" + clipPath,
            "--action", "seek:1.0",
            "--action", "key:I",              // marca el In en el cabezal
            "--action", "focustext",          // enfoca un campo de texto visible
            "--action", "sleep:400",
            "--action", "key:I:Shift:Ctrl",   // NO debe limpiar el In
            "--action", "save:" + escProj,
            "--capture", escCap,
            "--capture-after", "6000"});
        if (!runB.ok()) {
            std::cerr << "[ERROR] La app con un campo de texto enfocado terminó: " << runB.describe() << "\n";
            return 23;
        }
        if (!std::filesystem::exists(escProj)) {
            std::cerr << "[ERROR] No se guardó el proyecto del caso «escribiendo».\n";
            return 24;
        }
        const std::string esc = readFile(escProj);
        if (esc.find("workArea") == std::string::npos || esc.find("1000000") == std::string::npos) {
            std::cerr << "[ERROR] El atajo limpió el área de trabajo mientras se escribía: "
                         "el In debe seguir en 1 s (workArea en el proyecto).\n"
                      << "--- proyecto ---\n" << esc << "\n------------\n";
            return 25;
        }
        std::filesystem::remove(escProj);
        std::filesystem::remove(escCap);
    }

    // ── La línea de tiempo se ve SIEMPRE al arrancar ────────────────────
    // La regla del producto: al abrir la app, la línea de tiempo está a la
    // vista y con su altura (nunca oculta, nunca por debajo de 160 px). Se
    // comprueba con la app de verdad, en tres frentes:
    //   A) arranque normal → visible y con altura ≥ 160 px;
    //   B) con una altura GUARDADA BASURA en los ajustes del perfil → sigue
    //      viéndose y el valor guardado queda dentro de [160, 540];
    //   C) con la línea de tiempo OCULTA a propósito → la guardia del
    //      arranque la devuelve, y lo deja escrito en el registro (si alguien
    //      quita la guardia, la acción asserttimeline falla y la app sale con
    //      un código ≠ 0: la prueba lo ve).
    {
        // A) Arranque normal.
        const std::string profileA = "TestTimeline-" + runId;
        const std::string capA = tempPath("dcore_ui_test_timeline_ok.png");
        std::filesystem::remove(capA);
        const auto runT = runStudio(appPath, {
            "--profile", profileA,
            "--action", "asserttimeline",
            "--capture", capA,
            "--capture-after", "6000"});
        if (!runT.ok()) {
            const std::string log = readFile(dcore::test::studioLogPath(profileA));
            std::cerr << "[ERROR] La línea de tiempo no se ve al arrancar (la acción asserttimeline falló): "
                      << runT.describe() << "\n--- log (" << dcore::test::studioLogPath(profileA) << ") ---\n"
                      << log << "\n--------\n";
            return 26;
        }
        std::filesystem::remove(capA);

        // B) Altura GUARDADA BASURA: 0 y un valor enorme. La app tiene que
        //    recortarlos al cargar (WorkspaceLayout) y la guardia tiene que
        //    dejar el valor guardado dentro de [160, 540].
        const int basura[] = {0, 999999};
        for (int i = 0; i < 2; ++i) {
            const std::string profileB = "TestTimelineBad" + std::to_string(i) + "-" + runId;
            const std::string capB = tempPath("dcore_ui_test_timeline_bad.png");
            std::filesystem::remove(capB);
            {
                const QString prevOrg = QCoreApplication::organizationName();
                const QString prevApp = QCoreApplication::applicationName();
                useStudioProfile(profileB);
                const bool written = writeStored(QString::fromLatin1(kTimelineHeightKey), basura[i]);
                restoreAppName(prevOrg, prevApp);
                if (!written) {
                    std::cerr << "[ERROR] No se pudo escribir la altura de prueba en los ajustes del perfil «"
                              << profileB << "» (la prueba no probaría nada).\n";
                    return 27;
                }
            }
            const auto runB = runStudio(appPath, {
                "--profile", profileB,
                "--action", "asserttimeline",
                "--capture", capB,
                "--capture-after", "6000"});
            if (!runB.ok()) {
                const std::string log = readFile(dcore::test::studioLogPath(profileB));
                std::cerr << "[ERROR] Con la altura guardada (" << basura[i]
                          << ") la línea de tiempo no se ve: la app terminó: " << runB.describe()
                          << "\n--- log (" << dcore::test::studioLogPath(profileB) << ") ---\n"
                          << log << "\n--------\n";
                return 28;
            }
            // El valor guardado tiene que quedar dentro de rango: la basura no
            // puede sobrevivir al arranque (si lo hace, la línea de tiempo
            // vuelve a aparecer rota la próxima vez).
            int stored = -1;
            bool present = false;
            {
                const QString prevOrg = QCoreApplication::organizationName();
                const QString prevApp = QCoreApplication::applicationName();
                useStudioProfile(profileB);
                present = readStored(QString::fromLatin1(kTimelineHeightKey), &stored);
                restoreAppName(prevOrg, prevApp);
            }
            if (!present || stored < 160 || stored > 540) {
                std::cerr << "[ERROR] La altura guardada de la línea de tiempo quedó fuera de rango: "
                          << (present ? std::to_string(stored) : std::string("(no está)"))
                          << " (se guardó " << basura[i] << ").\n";
                return 29;
            }
            std::filesystem::remove(capB);
        }

        // C) La línea de tiempo OCULTA a propósito: la guardia del arranque la
        //    devuelve. Y lo dice en el registro (no se autorepara en silencio).
        const std::string profileC = "TestTimelineGuard-" + runId;
        const std::string capC = tempPath("dcore_ui_test_timeline_guard.png");
        std::filesystem::remove(capC);
        const auto runC = runStudio(appPath, {
            "--profile", profileC,
            "--action", "hidetimeline",
            "--action", "sleep:400",
            "--action", "asserttimeline",
            "--capture", capC,
            "--capture-after", "8000"});
        if (!runC.ok()) {
            const std::string log = readFile(dcore::test::studioLogPath(profileC));
            std::cerr << "[ERROR] La guardia del arranque NO devolvió la línea de tiempo: la app terminó: "
                      << runC.describe() << "\n--- log (" << dcore::test::studioLogPath(profileC) << ") ---\n"
                      << log << "\n--------\n";
            return 30;
        }
        {
            const std::string log = readFile(dcore::test::studioLogPath(profileC));
            // «restaur» sin acentos: el registro es UTF-8 y el archivo puede
            // leerse en otra máquina (la prueba no depende del idioma).
            if (log.find("restaur") == std::string::npos) {
                std::cerr << "[ERROR] La guardia restauró la línea de tiempo pero NO lo dejó en el registro.\n"
                          << "--- log (" << dcore::test::studioLogPath(profileC) << ") ---\n"
                          << log << "\n--------\n";
                return 31;
            }
        }
        std::filesystem::remove(capC);
    }

    std::filesystem::remove(projOut);
    std::filesystem::remove(captureOut);
    std::filesystem::remove(subsIn);
    std::filesystem::remove(subsOut);

    std::cout << "dcore_studio_ui_tests: todas las comprobaciones de UI pasaron correctamente.\n";
    return 0;
}
