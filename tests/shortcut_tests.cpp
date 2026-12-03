// Deathcore Studio · El registro de atajos, de extremo a extremo.
//
// La comprobación estática (tools/check_shortcuts.py) vigila que el registro y
// los `Shortcut {}` no se separen. Esto vigila lo que el estático no puede:
// que un atajo reasignado sobreviva a la sesión (QSettings) y que el registro
// que leen los `Shortcut {}` sea el mismo que ve el diálogo.
//
// Se mueve la aplicación de verdad (--action shortcuts:…), con un perfil
// aparte para no tocar los ajustes de la persona.
#include "gpu_skip.h"
#include "../render/vk/vulkan_context.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

int g_fail = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (ok) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << "\n";
}

void eq(const std::string& a, const std::string& b, const std::string& what) {
    ++g_checks;
    if (a == b) return;
    ++g_fail;
    std::cerr << "[FALLO] " << what << " (obtenido \"" << a << "\", esperado \"" << b << "\")\n";
}

// Los ajustes del perfil de la prueba: fuera de los de la persona.
void wipeProfile() {
    const char* home = std::getenv("HOME");
    if (!home) return;
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::path(home) / "Library";
    std::filesystem::remove(base / "Preferences" / "com.deathcore.Deathcore Studio (TestShortcuts).plist", ec);
    // En macOS las preferencias las guarda cfprefsd: borrar el fichero no
    // basta, el daemon las tiene en caché y las vuelve a escribir.
    std::system("defaults delete \"com.deathcore.Deathcore Studio (TestShortcuts)\" >/dev/null 2>&1");
}

// El autoguardado de la sesión anterior: si está, la app ofrece recuperar esa
// copia y el diálogo se cuela en la prueba (y el guardado no llega a tiempo).
void wipeAutosave() {
    const char* home = std::getenv("HOME");
    if (!home) return;
    std::error_code ec;
    const std::filesystem::path autosave = std::filesystem::path(home) / "Library" / "Application Support" /
                                           "Deathcore" / "Deathcore Studio (TestShortcuts)" / "autosave";
    for (const auto& e : std::filesystem::directory_iterator(autosave, ec))
        std::filesystem::remove(e.path(), ec);
}

// Corre la app con las acciones dadas y vuelca el registro en un fichero.
bool runApp(const std::string& appPath, const std::string& actions, const std::string& dumpPath) {
    const std::string cap = "/tmp/dcore_shortcut_capture.png";
    wipeAutosave();
    std::string cmd = "QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \"" + appPath + "\" "
                      "--profile TestShortcuts " + actions +
                      " --action shortcuts:dump:\"" + dumpPath + "\""
                      " --capture \"" + cap + "\" --capture-after 5000 > /dev/null 2>&1";
    const int ret = std::system(cmd.c_str());
    if (ret != 0) {
        std::cerr << "[ERROR] la aplicación salió con código " << ret << "\n";
        return false;
    }
    return std::filesystem::exists(dumpPath);
}

// El atajo del volcado con ese id (vacío si no está).
QJsonObject findShortcut(const QJsonObject& root, const QString& id) {
    const QJsonArray rows = root.value("shortcuts").toArray();
    for (const QJsonValue& v : rows) {
        const QJsonObject o = v.toObject();
        if (o.value("id").toString() == id) return o;
    }
    return {};
}

// El volcado del registro.
QJsonObject readDump(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Uso: dcore_shortcut_tests <ruta_al_bundle_o_binario_dcore_studio>\n";
        return 1;
    }
    // La aplicación levanta el motor de dibujo: sin Vulkan no se puede hacer
    // nada, así que la prueba se OMITE (nunca se da por buena).
    dcore::VulkanContext gpu;
    if (!gpu.init(true)) return dcore::test::skipWithoutGpu("dcore_shortcut_tests");

    const std::string appPath = argv[1];
    const std::string dump1 = "/tmp/dcore_shortcut_dump1.json";
    const std::string dump2 = "/tmp/dcore_shortcut_dump2.json";
    const std::string dump3 = "/tmp/dcore_shortcut_dump3.json";
    for (const std::string& p : {dump1, dump2, dump3}) std::filesystem::remove(p);
    wipeProfile();

    // ── 1. Reasignar un atajo ────────────────────────────────────────────
    if (!runApp(appPath, "--action shortcuts:assign:file.save:Ctrl+Alt+S", dump1)) {
        std::cerr << "[ERROR] la primera ejecución no dejó el volcado\n";
        return 2;
    }
    {
        const QJsonObject root = readDump(dump1);
        const QJsonArray rows = root.value("shortcuts").toArray();
        check(rows.size() > 50, "el registro debe traer todos sus atajos");
        const QJsonObject save = findShortcut(root, "file.save");
        check(!save.isEmpty(), "file.save debe estar en el registro");
        eq(save.value("effective").toArray().at(0).toString().toStdString(), "Ctrl+Alt+S",
           "el atajo reasignado debe usar la secuencia nueva");
        check(save.value("custom").toBool(), "el atajo reasignado debe marcarse como personalizado");
        // Los demás siguen como estaban.
        const QJsonObject split = findShortcut(root, "edit.split");
        eq(split.value("effective").toArray().at(0).toString().toStdString(), "Ctrl+K",
           "un atajo que no se tocó debe seguir con su secuencia de fábrica");
        check(!split.value("custom").toBool(), "un atajo que no se tocó no debe marcarse como personalizado");
    }

    // ── 2. La asignación sobrevive a la sesión ───────────────────────────
    if (!runApp(appPath, "", dump2)) {
        std::cerr << "[ERROR] la segunda ejecución no dejó el volcado\n";
        return 3;
    }
    {
        const QJsonObject root = readDump(dump2);
        const QJsonObject save = findShortcut(root, "file.save");
        eq(save.value("effective").toArray().at(0).toString().toStdString(), "Ctrl+Alt+S",
           "la reasignación debe seguir ahí al arrancar otra vez");
        check(save.value("custom").toBool(), "la reasignación debe seguir marcada al arrancar otra vez");
    }

    // ── 3. Restablecer lo devuelve a la de fábrica ───────────────────────
    if (!runApp(appPath, "--action shortcuts:resetall", dump3)) {
        std::cerr << "[ERROR] la tercera ejecución no dejó el volcado\n";
        return 4;
    }
    {
        const QJsonObject root = readDump(dump3);
        const QJsonObject save = findShortcut(root, "file.save");
        eq(save.value("effective").toArray().at(0).toString().toStdString(), "Ctrl+S",
           "tras restablecer, el atajo debe volver a la de fábrica");
        check(!save.value("custom").toBool(), "tras restablecer no debe quedar como personalizado");
    }

    wipeProfile();
    for (const std::string& p : {dump1, dump2, dump3}) std::filesystem::remove(p);

    if (g_fail > 0) {
        std::cerr << "\natajos: " << g_fail << " fallo(s) de " << g_checks << " comprobaciones\n";
        return 1;
    }
    std::cout << "atajos: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
