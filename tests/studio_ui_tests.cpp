// Deathcore Studio · Pruebas de integración de la interfaz (Etapa 6).
// Ejecuta acciones sin ratón (--action) sobre el motor Qt Quick y comprueba
// que las operaciones de edición, historial y guardado funcionan en el entorno real.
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
    const std::string appPath = argv[1];
    std::string clipPath = argc > 2 ? argv[2] : (std::filesystem::current_path() / "build" / "test_clip.mp4").string();
    const std::string projOut = "/tmp/dcore_ui_test_project.dcproj";
    const std::string captureOut = "/tmp/dcore_ui_test_capture.png";

    std::filesystem::remove(projOut);
    std::filesystem::remove(captureOut);

    // Secuencia de prueba: importar, saltar, cortar, aplicar efecto, deshacer, rehacer, guardar
    std::string cmd = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                      "--profile TestUI "
                      "--action import:" + clipPath + " "
                      "--action seek:1.0 "
                      "--action split:1 "
                      "--action effect:2:sepia "
                      "--action undo "
                      "--action redo "
                      "--action ducking:1:0.4 "
                      "--action save:" + projOut + " "
                      "--capture " + captureOut + " "
                      "--capture-after 4500 > /dev/null 2>&1";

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

    std::filesystem::remove(projOut);
    std::filesystem::remove(captureOut);

    std::cout << "dcore_studio_ui_tests: todas las comprobaciones de UI pasaron correctamente.\n";
    return 0;
}
