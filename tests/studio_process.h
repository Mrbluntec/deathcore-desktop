// Deathcore Studio · Lanzar la aplicación desde una prueba, sin shell.
//
// Las pruebas de interfaz mueven la app de verdad (--action …). Antes se
// componía una orden de shell POSIX (VAR=x cmd, comillas simples, > /dev/null,
// /tmp) y se pasaba a std::system: en Windows cmd.exe no entiende nada de eso.
// Aquí los argumentos van en una lista (QProcess, sin intérprete en medio): no
// hay que escapar comillas, espacios ni el JSON de las órdenes, y las rutas
// temporales y de datos salen de la plataforma (no de una ruta fija de Unix).
//
// Requisito: quien lo use crea un QCoreApplication en su main() (QProcess y
// QStandardPaths lo necesitan para los nombres y para esperar al proceso).
#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <string>
#include <vector>

namespace dcore::test {

// El organizador y el nombre que la app se pone con «--profile X»
// (app/studio/main.cpp): los ajustes, el log y el autoguardado cuelgan de ahí.
inline constexpr const char* kStudioOrg = "Deathcore";
inline std::string studioAppName(const std::string& profile) {
    return "Deathcore Studio (" + profile + ")";
}

// Una ruta en el directorio temporal del sistema (/tmp, %TEMP%...).
inline std::string tempPath(const std::string& fileName) {
    return (std::filesystem::temp_directory_path() / fileName).string();
}

// El directorio de datos LOCALES de un perfil de la app (el mismo que resuelve
// la app con QStandardPaths::AppLocalDataLocation): ahí van «logs/» y
// «autosave/». Los nombres de esta prueba se restauran al salir.
inline std::string studioLocalDataDir(const std::string& profile) {
    const QString prevOrg = QCoreApplication::organizationName();
    const QString prevApp = QCoreApplication::applicationName();
    QCoreApplication::setOrganizationName(QString::fromLatin1(kStudioOrg));
    QCoreApplication::setApplicationName(QString::fromStdString(studioAppName(profile)));
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QCoreApplication::setOrganizationName(prevOrg);
    QCoreApplication::setApplicationName(prevApp);
    return QDir::toNativeSeparators(dir).toStdString();
}

// El log de la app de un perfil (app/studio/app_log.cpp): en macOS va a
// ~/Library/Logs/<app>/studio.log; en el resto, a <datos locales>/logs.
inline std::string studioLogPath(const std::string& profile) {
#if defined(__APPLE__)
    return (std::filesystem::path(QDir::homePath().toStdString()) / "Library" / "Logs" /
            studioAppName(profile) / "studio.log").string();
#else
    return (std::filesystem::path(studioLocalDataDir(profile)) / "logs" / "studio.log").string();
#endif
}

// El resultado de una ejecución: el código de salida, o el motivo si no la hubo.
struct RunResult {
    int exitCode = -1;
    bool started = false;
    bool timedOut = false;
    bool crashed = false;
    bool ok() const { return started && !timedOut && !crashed && exitCode == 0; }
    std::string describe() const {
        if (!started) return "no se pudo arrancar";
        if (timedOut) return "no terminó a tiempo (se mató)";
        if (crashed) return "se cayó";
        return "código " + std::to_string(exitCode);
    }
};

// Corre la app sin ventana (plataforma offscreen, Qt Quick por software, como
// en el CI) con los argumentos dados y espera a que termine. La salida se
// descarta: lo que se comprueba son los ficheros que deja.
inline RunResult runStudio(const std::string& appPath, const std::vector<std::string>& args,
                           int timeoutMs = 120000) {
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    env.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
    p.setProcessEnvironment(env);
    p.setStandardOutputFile(QProcess::nullDevice());
    p.setStandardErrorFile(QProcess::nullDevice());
    QStringList qargs;
    qargs.reserve(qsizetype(args.size()));
    for (const std::string& a : args) qargs << QString::fromStdString(a);
    p.start(QString::fromStdString(appPath), qargs);

    RunResult r;
    r.started = p.waitForStarted(30000);
    if (!r.started) return r;
    if (!p.waitForFinished(timeoutMs)) {
        r.timedOut = true;
        p.kill();
        p.waitForFinished(5000);
        return r;
    }
    r.crashed = p.exitStatus() != QProcess::NormalExit;
    r.exitCode = p.exitCode();
    return r;
}

} // namespace dcore::test
