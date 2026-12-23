// SPDX-License-Identifier: GPL-3.0-or-later
// lsw-ui: WingOS-LSW's own screens, made with Strata (the Wing OS UI engine),
// so they can become Wing OS's Windows mode as they are.
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStandardPaths>
#include <QUrl>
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

// One window: lsw-ui opened again (the tray's menu, a program from the file manager) hands its
// arguments to the one running, which shows them (Launch.asked).
class Launch : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList arguments MEMBER m_arguments CONSTANT)
public:
    explicit Launch(const QStringList &arguments, QObject *parent = nullptr)
        : QObject(parent), m_arguments(arguments) {}
Q_SIGNALS:
    void asked(const QStringList &arguments);
private:
    QStringList m_arguments;
};

// What was asked for: a machine's name, or a file; not Qt's own options. A file is made absolute
// here, where it was named: the window it goes to may have been started in another folder.
QStringList asked(const QStringList &all)
{
    QStringList out;
    for (const QString &a : all.mid(1)) {
        if (a.startsWith(QLatin1Char('-')))
            continue;
        if (a.startsWith(QLatin1String("file:")))
            out << QFileInfo(QUrl(a).toLocalFile()).absoluteFilePath();
        else if (a.contains(QLatin1Char('/')) || a.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) || a.endsWith(QLatin1String(".msi"), Qt::CaseInsensitive))
            out << QFileInfo(a).absoluteFilePath();
        else
            out << a;
    }
    return out;
}

} // namespace

#ifdef LSW_UI_TOUR
void startTour(QQmlApplicationEngine &engine);
#endif

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setDesktopFileName(QStringLiteral("org.wingos.lsw.App"));
    const bool smoke = app.arguments().contains(QStringLiteral("--smoke"));
    if (smoke) {
        g_previousHandler = qInstallMessageHandler(smokeHandler);
    }
    const QStringList arguments = asked(app.arguments());
    // In the user's own runtime folder (0700): no one else can listen there first. None: no handing over.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    const QString key = runtime.isEmpty() ? QString() : runtime + QStringLiteral("/org.wingos.lsw.App.socket");
    QLocalServer server;
    if (!smoke && !key.isEmpty()) {
        QLocalSocket running;
        running.connectToServer(key);
        if (running.waitForConnected(500)) {
            running.write(arguments.join(QChar(0)).toUtf8() + QByteArray(1, 0));
            running.waitForBytesWritten(1000);
            running.disconnectFromServer();
            return 0;
        }
        QLocalServer::removeServer(key); // (one left by a crash)
        server.setSocketOptions(QLocalServer::UserAccessOption);
        server.listen(key);
    }
    Launch launch(arguments);
    QObject::connect(&server, &QLocalServer::newConnection, &launch, [&server, &launch] {
        while (QLocalSocket *other = server.nextPendingConnection()) {
            QObject::connect(other, &QLocalSocket::disconnected, &launch, [other, &launch] { // (it has said all)
                QStringList args = QString::fromUtf8(other->readAll()).split(QChar(0), Qt::SkipEmptyParts);
                if (!args.isEmpty() && args.first().contains(QLatin1Char('/')) && !QFileInfo(args.first()).isAbsolute())
                    args.clear(); // (a file always comes absolute: asked())
                Q_EMIT launch.asked(args);
                other->deleteLater();
            });
        }
    });
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("Launch"), &launch);
    engine.addImportPath(QStringLiteral(STRATA_QML_IMPORT_DIR));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("WingOS.Lsw", "Main");
#ifdef LSW_UI_TOUR
    startTour(engine);
#endif
    if (smoke) {
        QTimer::singleShot(1500, &app, [] {
            std::printf("smoke: %s (%d problems)\n", g_problems ? "FAILED" : "ok", g_problems);
            QCoreApplication::exit(g_problems ? 1 : 0);
        });
    }
    return app.exec();
}

#include "main.moc"
