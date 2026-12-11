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

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <string>
#include <utility>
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
// `out` y `err` solo se llenan si se pidió capturar la salida (RunOptions).
struct RunResult {
    int exitCode = -1;
    bool started = false;
    bool timedOut = false;
    bool crashed = false;
    QByteArray out;
    QByteArray err;
    bool ok() const { return started && !timedOut && !crashed && exitCode == 0; }
    std::string describe() const {
        if (!started) return "no se pudo arrancar";
        if (timedOut) return "no terminó a tiempo (se mató)";
        if (crashed) return "se cayó";
        return "código " + std::to_string(exitCode);
    }
};

// Cómo se lanza: variables de entorno añadidas, lo que se escribe en la
// entrada estándar (que se cierra después: para el servidor MCP eso es el fin
// de la sesión) y si se guarda la salida.
struct RunOptions {
    std::vector<std::pair<std::string, std::string>> env;
    QByteArray input;
    bool captureOutput = false;
    int timeoutMs = 120000;
};

// La plataforma sin ventana (offscreen, Qt Quick por software, como en el CI)
// más las variables que pida quien llama.
inline QProcessEnvironment studioEnvironment(const std::vector<std::pair<std::string, std::string>>& extra) {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    env.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
    for (const auto& [k, v] : extra) env.insert(QString::fromStdString(k), QString::fromStdString(v));
    return env;
}

inline QStringList toQArgs(const std::vector<std::string>& args) {
    QStringList qargs;
    qargs.reserve(qsizetype(args.size()));
    for (const std::string& a : args) qargs << QString::fromStdString(a);
    return qargs;
}

// Corre la app sin ventana con los argumentos dados y espera a que termine.
inline RunResult runStudio(const std::string& appPath, const std::vector<std::string>& args,
                           const RunOptions& opt) {
    QProcess p;
    p.setProcessEnvironment(studioEnvironment(opt.env));
    if (!opt.captureOutput) {
        p.setStandardOutputFile(QProcess::nullDevice());
        p.setStandardErrorFile(QProcess::nullDevice());
    }
    p.start(QString::fromStdString(appPath), toQArgs(args));

    RunResult r;
    r.started = p.waitForStarted(30000);
    if (!r.started) return r;
    if (!opt.input.isEmpty()) {
        p.write(opt.input);
        p.waitForBytesWritten(30000);
        p.closeWriteChannel();
    }
    if (!p.waitForFinished(opt.timeoutMs)) {
        r.timedOut = true;
        p.kill();
        p.waitForFinished(5000);
    } else {
        r.crashed = p.exitStatus() != QProcess::NormalExit;
        r.exitCode = p.exitCode();
    }
    if (opt.captureOutput) {
        r.out = p.readAllStandardOutput();
        r.err = p.readAllStandardError();
    }
    return r;
}

// La forma corta: sin entrada y con la salida descartada (lo que se comprueba
// son los ficheros que deja).
inline RunResult runStudio(const std::string& appPath, const std::vector<std::string>& args,
                           int timeoutMs = 120000) {
    RunOptions opt;
    opt.timeoutMs = timeoutMs;
    return runStudio(appPath, args, opt);
}

} // namespace dcore::test
