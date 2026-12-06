// ESCRITORIO · Estudio: órdenes de intercambio con otras herramientas.
//
// Aquí viven las órdenes que sacan el proyecto del editor: el FCPXML, que es
// el formato con el que DaVinci Resolve y Premiere abren una línea de tiempo.
// (Lottie y los subtítulos ya tienen su sitio: Lottie en commands_builtin.cpp
// y los subtítulos en el worker.)
#include "commands.h"
#include "studio_controller.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
namespace dcore::studio {
namespace {
CommandParam P(const char *name, const char *type, const QString &desc, bool required = false,
               QStringList choices = {}) {
    return CommandParam{QString::fromLatin1(name), QString::fromLatin1(type), desc, required, std::move(choices), {}};
}
} // namespace

void registerInterchangeCommands(Commands &R, StudioController &S) {
    using enum CmdTraits;
    StudioController *s = &S;
    // ── FCPXML (Resolve, Premiere) ───────────────────────────────────
    R.add({"export_fcpxml",
           "Exportar a FCPXML",
           "Exportar e importar",
           "Exporta la línea de tiempo a un archivo FCPXML (.fcpxml), el formato con el que DaVinci Resolve y Premiere "
           "abren un montaje. "
           "Los clips, sus tiempos y su transformación se exportan, y los medios con su ruta completa para que el otro "
           "editor los encuentre; "
           "lo que no se pueda expresar (efectos, máscaras, 3D, transiciones) se avisa.",
           {P("name", "string", "nombre del archivo, sin extensión"),
            P("path", "string", "ruta completa del .fcpxml (si no, se usa la carpeta de exportación)")},
           Agent,
           [s](const QVariantMap &a) {
               QString name = a.value("name").toString().trimmed();
               if (name.isEmpty())
                   name = s->projectName() + QDateTime::currentDateTime().toString(QStringLiteral("_yyyyMMdd_HHmm"));
               name.replace(QRegularExpression(QStringLiteral("[/\\:]")), QStringLiteral("-"));
               QString path = a.value("path").toString().trimmed();
               if (path.isEmpty()) {
                   const QString dir = s->defaultExportFolder();
                   QDir().mkpath(dir);
                   path = QDir(dir).filePath(name + QStringLiteral(".fcpxml"));
               }
               s->startFcpxmlExport(path);
               return Commands::ok({{"path", path}});
           }});
}
} // namespace dcore::studio
