// SPDX-License-Identifier: GPL-3.0-or-later
// lsw-ui: WingOS-LSW's own screens, made with Strata (the Wing OS UI engine),
// so they can become Wing OS's Windows mode as they are.
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QTimer>
#include <cstdio>

namespace {

// With --smoke it loads, then exits non-zero if Strata or QML warned.
int g_problems = 0;
QtMessageHandler g_previousHandler = nullptr;

void smokeHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if ((type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        && (message.startsWith(QLatin1String("Strata:")) || message.contains(QLatin1String("qrc:/")) || message.contains(QLatin1String("file:/")))) {
        ++g_problems;
    }
    if (g_previousHandler) {
        g_previousHandler(type, context, message);
    }
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setDesktopFileName(QStringLiteral("org.wingos.lsw.App"));
    const bool smoke = app.arguments().contains(QStringLiteral("--smoke"));
    if (smoke) {
        g_previousHandler = qInstallMessageHandler(smokeHandler);
    }
    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral(STRATA_QML_IMPORT_DIR));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("WingOS.Lsw", "Main");
    if (smoke) {
        QTimer::singleShot(1500, &app, [] {
            std::printf("smoke: %s (%d problems)\n", g_problems ? "FAILED" : "ok", g_problems);
            QCoreApplication::exit(g_problems ? 1 : 0);
        });
    }
    return app.exec();
}
