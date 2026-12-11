// Deathcore Studio · La cadena de traducción completa, en todas las plataformas.
//
// Catálogo → .qm → recurso del binario → traductor instalado. Si algo se rompe
// (un .ts que no compila, un recurso que no se incrusta, un idioma mal
// escrito), la app arranca en español sin avisar y nadie se entera hasta que
// alguien lo traduce.
//
// Sustituye a tools/i18n_test.sh, que solo corría en macOS (buscaba el log en
// ~/Library/Logs) y daba por buena una línea de una sesión ANTERIOR: el log
// de cada ejecución se borra antes de lanzarla, así que lo que se lee es de
// esta. Y hay un caso de control: un idioma que no existe TIENE que avisar
// (si no, la comprobación no distinguiría nada).
#include "gpu_skip.h"
#include "studio_process.h"
#include "../render/vk/vulkan_context.h"
#include <QCoreApplication>
#include <QFile>
#include <QSettings>
#include <QString>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

constexpr const char* kProfile = "Pruebas i18n";

int g_fail = 0;
int g_checks = 0;

void report(bool ok, const std::string& what, const std::string& detail = {}) {
    ++g_checks;
    if (ok) {
        std::cout << "  ✓ " << what << "\n";
        return;
    }
    ++g_fail;
    std::cout << "  x " << what << "\n";
    if (!detail.empty()) std::cout << "      " << detail << "\n";
}

void wipeProfile() {
    QSettings s(
        QString::fromLatin1(dcore::test::kStudioOrg), QString::fromStdString(dcore::test::studioAppName(kProfile)));
    s.clear();
    s.sync();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(dcore::test::studioLocalDataDir(kProfile)) / "autosave", ec);
}

// Arranca la app con DCORE_LANG=lang, deja que dibuje y salga (--capture), y
// devuelve el registro de ESA sesión (vacío si no arrancó).
QString runWithLanguage(const std::string& appPath, const std::string& lang) {
    const QString logPath = QString::fromStdString(dcore::test::studioLogPath(kProfile));
    QFile::remove(logPath);
    const std::string capture = dcore::test::tempPath("dcore_i18n_" + lang + ".png");
    std::error_code ec;
    std::filesystem::remove(capture, ec);

    dcore::test::RunOptions opt;
    opt.env = {{"DCORE_LANG", lang}};
    opt.timeoutMs = 90000;
    const auto r =
        dcore::test::runStudio(appPath, {"--profile", kProfile, "--capture", capture, "--capture-after", "1500"}, opt);
    report(r.ok() && std::filesystem::exists(capture), "la app arranca en \"" + lang + "\" y dibuja la ventana",
        r.describe());
    std::filesystem::remove(capture, ec);

    QFile f(logPath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll());
}

} // namespace

int main(int argc, char* argv[]) {
    QCoreApplication qapp(argc, argv);
    if (argc < 2) {
        std::cerr << "Uso: dcore_i18n_tests <ruta_al_binario_dcore_studio>\n";
        return 2;
    }
    {
        dcore::VulkanContext gpu;
        if (!gpu.init(true)) return dcore::test::skipWithoutGpu("dcore_i18n_tests");
        gpu.shutdown();
    }
    const std::string appPath = argv[1];
    const QString notFound = QStringLiteral("No se encontro la traduccion");
    wipeProfile();

    std::cout << "i18n: cadena de traducción\n";
    const QString en = runWithLanguage(appPath, "en");
    report(en.contains(QStringLiteral("Idioma: en")) && !en.contains(notFound),
        "el idioma \"en\" se carga (catálogo incrustado y traductor instalado)",
        en.isEmpty() ? "no hay registro de la sesión" : "el registro no dice «Idioma: en»");

    const QString es = runWithLanguage(appPath, "es");
    report(es.contains(QStringLiteral("Idioma: es")), "el idioma \"es\" (el de origen) se reconoce",
        es.isEmpty() ? "no hay registro de la sesión" : "el registro no dice «Idioma: es»");

    // Control: un catálogo que no existe tiene que avisar. Si esto pasara en
    // silencio, las dos comprobaciones de arriba no demostrarían nada.
    const QString zz = runWithLanguage(appPath, "zz");
    report(zz.contains(notFound) && !zz.contains(QStringLiteral("Idioma: zz")),
        "un idioma sin catálogo (\"zz\") avisa y no se da por cargado",
        zz.isEmpty() ? "no hay registro de la sesión" : "el registro no avisa");

    wipeProfile();
    if (g_fail > 0) {
        std::cout << "\ni18n: " << g_fail << " fallo(s) de " << g_checks << " comprobaciones\n"
                  << "  - comprueba que cmake genera los .qm (target release_translations)\n"
                  << "  - y que app/studio/CMakeLists.txt los incruste como recursos\n";
        return 1;
    }
    std::cout << "i18n: " << g_checks << " comprobaciones, 0 fallos\n";
    return 0;
}
