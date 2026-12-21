// lsw-client: lsw's RemoteApp client. Each Windows app window is a
// window of its own on the desktop, drawn at the screen's own scale.
//
//   lsw-client [--app-id ID --title TITLE --icon ICON --reason TEXT --program EXE] /args-from:stdin
//   lsw-client --desktop /args-from:stdin
//
// The FreeRDP arguments are the ones xfreerdp3 takes, one per line on
// standard input with the password last, so nothing secret is ever on a
// command line. With --app-id the loading window for that app is on screen
// before they arrive: the agent starts this the moment an app is opened
// and writes them once Windows is awake.
//
// --desktop opens the whole Windows desktop in one window instead, for
// Settings' "Open Windows desktop"; the arguments arrive the same way.

#include "client.h"
#include "disks.h"
#include "lane.h"
#include "lanefiles.h"
#include "clipboard.h"
#include "desktopwindow.h"
#include "rail.h"
#include "input.h"
#include "railwindow.h"
#include "screens.h"
#include "selftest.h"
#include "loading.h"
#include "machinemenu.h"
#include "service.h"
#include "tray.h"

#include <algorithm>
#include <chrono>
#include <optional>

#include <QBuffer>
#include <QDateTime>
#include <QDrag>
#include <QEventLoop>
#include <QMimeData>
#include <QPointer>
#include <QUrl>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QStandardPaths>
#include <QSaveFile>
#include <QGuiApplication>
#include <QStyleHints>
#include <QDBusConnection>
#include <QDirIterator>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QIcon>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScreen>
#include <QSocketNotifier>
#include <QTimer>

#include <cmath>
#include <functional>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

namespace
{
int signalPipe[2] = {-1, -1};

void onSignal(int)
{
    const char c = 1;
    (void)!write(signalPipe[1], &c, 1);
}

struct Options {
    QString appId;
    QString title;
    QString icon;
    QString reason;
    QString program;
    // The machine as lsw names it, and the lsw command, for the tray menu.
    QString machine;
    QString lsw;
    // Disconnects after this long with no window on screen; 0 never.
    double idleMinutes = 0;
    // lsw shows Windows a folder, \\tsclient\lsw-setup, holding lsw-bridge.exe
    // to install when it is missing or old.
    // "install" or "remove".
    QString bridgeSetup;
    // Shown to Windows as \\tsclient\lsw-drop: links to the files dropped
    // on its apps, one folder per drop.
    QString dropDir;
    // Shown to Windows as \\tsclient\lsw-out: files dragged out of its
    // apps are copied there, one folder per drag, and offered to Linux.
    QString outDir;
    // For lsw-bridge: Windows' folders to become Linux's, or "off".
    QString sameFolders;
    // For lsw-bridge: "on" or "off", links in Windows open in Linux.
    QString links;
    // Windows' light or dark mode follows GNOME's.
    bool followTheme = false;
    bool trayIcons = true;
    bool lanePictures = false;  // Windows' pictures over the fast lane too (a test).
    // Isolated from Linux: nothing of Linux's goes through lsw-bridge
    // either (formatted copies are its own channel, not the clipboard's).
    bool isolated = false;
    // Where Linux's apps are left for lsw-bridge (lsw-setup\linux-apps).
    QString linuxAppsDir;
    // Read-only folders and their read-only views: a file dropped from one
    // is linked through its view, or Windows could change it.
    QList<QPair<QString, QString>> readOnly;
    bool fromStdin = false;
    // Signs in and leaves the session ready, disconnected, for the next app.
    bool prepareSession = false;
    // Waits for the helper's app list, has lsw save it, and disconnects.
    bool listApps = false;
    // Windows' disks in Files (disks.h).
    bool disks = false;
    // The fast lane's socket, opened by lsw, and where Windows finds it.
    int lane = -1;
    QString laneAddress;
    // The whole desktop in one window (desktopwindow.h).
    bool desktop = false;
    QList<QByteArray> freerdp;
};

Options parse(int argc, char **argv)
{
    Options o;
    for (int i = 1; i < argc; ++i) {
        const QByteArray a(argv[i]);
        if ((a == "--app-id" || a == "--title" || a == "--icon" || a == "--reason" || a == "--program" || a == "--machine" || a == "--lsw") && i + 1 < argc) {
            const QString value = QString::fromUtf8(argv[++i]);
            (a == "--app-id" ? o.appId : a == "--title" ? o.title : a == "--icon" ? o.icon : a == "--reason" ? o.reason : a == "--machine" ? o.machine : a == "--lsw" ? o.lsw : o.program) = value;
        } else if (a == "--bridge-setup" && i + 1 < argc) {
            o.bridgeSetup = QString::fromUtf8(argv[++i]);
        } else if (a == "--drop-dir" && i + 1 < argc) {
            o.dropDir = QString::fromUtf8(argv[++i]);
        } else if (a == "--read-only-view" && i + 2 < argc) {
            o.readOnly.append({QString::fromUtf8(argv[i + 1]), QString::fromUtf8(argv[i + 2])});
            i += 2;
        } else if (a == "--linux-apps-dir" && i + 1 < argc) {
            o.linuxAppsDir = QString::fromUtf8(argv[++i]);
        } else if (a == "--isolated") {
            o.isolated = true;
        } else if (a == "--lane-pictures") {
            o.lanePictures = true;
        } else if (a == "--follow-theme") {
            o.followTheme = true;
        } else if (a == "--no-tray-icons") {
            o.trayIcons = false;
        } else if (a == "--links" && i + 1 < argc) {
            o.links = QString::fromUtf8(argv[++i]);
        } else if (a == "--same-folders" && i + 1 < argc) {
            o.sameFolders = QString::fromUtf8(argv[++i]);
        } else if (a == "--out-dir" && i + 1 < argc) {
            o.outDir = QString::fromUtf8(argv[++i]);
        } else if (a == "--idle-minutes" && i + 1 < argc) {
            o.idleMinutes = QByteArray(argv[++i]).toDouble();
        } else if (a == "/args-from:stdin") {
            o.fromStdin = true;
        } else if (a == "--prepare-session") {
            o.prepareSession = true;
        } else if (a == "--list-apps") {
            o.listApps = true;
        } else if (a == "--disks") {
            o.disks = true;
        } else if (a == "--lane" && i + 2 < argc) {
            o.lane = QByteArray(argv[++i]).toInt();
            o.laneAddress = QString::fromLatin1(argv[++i]);
        } else if (a == "--desktop") {
            o.desktop = true;
        } else if (a.startsWith("--")) {
            // FreeRDP's own options start with / or +; this one is lsw's,
            // from an lsw newer than this client.
            std::fprintf(stderr, "lsw-client: unknown option %s; lsw and lsw-client are from different versions\n", a.constData());
            std::exit(2);
        } else {
            o.freerdp.append(a);
        }
    }
    return o;
}

// The scale Windows was asked to draw at by the caller, as a fallback for
// when no window has been on screen yet to say what the screen's is.
double askedScale(const QList<QByteArray> &args)
{
    for (const QByteArray &a : args) {
        if (a.startsWith("/scale-desktop:")) {
            bool ok = false;
            const double percent = a.mid(15).toDouble(&ok);
            if (ok && percent >= 100 && percent <= 500) {
                return percent / 100.0;
            }
        }
    }
    return 0;
}

// Files dropped on Windows: linked into a new folder of the drop folder
// (nothing is copied, so a film drops as fast as a picture), for lsw-bridge
// to drag onto the point as Explorer would. False when nothing was sent.
// `lend` is given those that may go, before that.
bool sendDropped(Bridge &bridge, const Options &options, QPoint at, const QStringList &files, const std::function<void(const LentFiles::Files &)> &lend = {})
{
    static int drops = 0;
    const QString folder = QString::number(QDateTime::currentSecsSinceEpoch()) + u'-' + QString::number(++drops);
    const QDir dir(options.dropDir);
    if (!dir.mkpath(folder)) {
        return false;
    }
    QStringList names;
    LentFiles::Files allowed;
    for (const QString &file : files) {
        QString name = QFileInfo(file).fileName();
        if (name.isEmpty() || name.contains(u'\n') || name.contains(u'\\')) {
            continue;
        }
        for (int n = 2; names.contains(name, Qt::CaseInsensitive); ++n) {
            name = QStringLiteral("%1 %2").arg(n).arg(QFileInfo(file).fileName());
        }
        QString target = QFileInfo(file).canonicalFilePath();
        bool refused = target.isEmpty();
        for (const auto &[real, view] : std::as_const(options.readOnly)) {
            if (target == real || target.startsWith(real + u'/')) {
                target = view + target.mid(real.size());
                break;
            }
            if (real.startsWith(target + u'/')) {
                refused = true;  // A folder holding a read-only one: not given writable.
            }
        }
        // A dropped folder, while some folder is read-only: it may hold
        // no link at all, and every folder in it must be readable, or
        // Windows could write through a link that wasn't seen.
        if (!refused && !options.readOnly.isEmpty() && QFileInfo(target).isDir() && !(QFileInfo(target).isReadable() && QFileInfo(target).isExecutable())) {
            refused = true;
        }
        if (!refused && !options.readOnly.isEmpty() && QFileInfo(target).isDir()
            && !std::any_of(options.readOnly.cbegin(), options.readOnly.cend(), [&](const auto &p) { return target.startsWith(p.second); })) {
            QDirIterator it(target, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (!refused && it.hasNext()) {
                const QFileInfo entry(it.next());
                refused = entry.isSymLink() || (entry.isDir() && !(entry.isReadable() && entry.isExecutable()));
            }
        }
        if (!refused && QFile::link(target, dir.filePath(folder + u'/' + name))) {
            names.append(name);
            allowed.append({name, target});
        }
    }
    if (!names.isEmpty() && lend) {
        lend(allowed);
    }
    return !names.isEmpty() && bridge.send(bridgeproto::DropFiles, bridgeproto::dropFiles(at.x(), at.y(), folder, names));
}

void notDropped(const QString &why)
{
    QDBusMessage notify = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                         QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    notify << QStringLiteral("WingOS-LSW") << quint32(0) << QString() << QStringLiteral("The files weren't dropped") << why << QStringList()
           << QVariantMap() << -1;
    QDBusConnection::sessionBus().asyncCall(notify);
}

// LSW_LANE_PICTURES: the pictures the helper sends over the lane, to their windows on the main thread.
void readPictures(int fd, Rail *rail)
{
    QElapsedTimer second;
    second.start();
    int pictures = 0;
    qint64 bytes = 0;
    QByteArray rows;
    for (;;) {
        quint16 head[8];
        if (!readAll(fd, head, sizeof(head))) {
            break;
        }
        rows.resize(qsizetype(head[6]) * head[7] * 4);
        if (!readAll(fd, rows.data(), size_t(rows.size()))) {
            break;
        }
        ++pictures;
        bytes += rows.size();
        quint32 id;
        std::memcpy(&id, head, 4);
        const qint64 arrived = std::chrono::steady_clock::now().time_since_epoch().count();
        QMetaObject::invokeMethod(rail, [rail, id, window = QSize(head[2], head[3]), rect = QRect(head[4], head[5], head[6], head[7]), rows, arrived] {
            if (RailWindow *w = rail->window(id)) {
                w->lanePicture(window, rect, rows, arrived);
            }
        });
        if (second.elapsed() >= 1000 && qEnvironmentVariableIsSet("LSW_DEBUG")) {
            qInfo("lane: %d window pictures in %lld ms, %lld KB", pictures, qlonglong(second.restart()), bytes / 1024);
            pictures = 0;
            bytes = 0;
        }
    }
    close(fd);
}

// For sendDropped: offers the files over the fast lane, where there is one.
std::function<void(const LentFiles::Files &)> lendOver(std::optional<Lane> &lane, Bridge &bridge, int helper)
{
    return [&lane, &bridge, helper](const LentFiles::Files &allowed) {
        if (helper >= 39 && lane && !lane->ready()) {
            lane->offer();  // Dropped just after the helper came.
        }
        if (helper >= 39 && lane && lane->ready()) {
            const auto lent = std::make_shared<LentFiles>(allowed);
            bridge.send(bridgeproto::LaneFiles, bridgeproto::u32(lane->serve([lent](int fd) { lent->serve(fd); })));
        }
    };
}

// The same for files copied here, until something else is (Clipboard::lend).
std::function<quint32(const std::shared_ptr<LentFiles> &, const QString &)> lendCopied(std::optional<Lane> &lane, Bridge &bridge, const int &helper)
{
    return [&lane, &bridge, &helper](const std::shared_ptr<LentFiles> &lent, const QString &text) -> quint32 {
        if (helper < 42 || !lane || !lane->ready()) {
            return 0;
        }
        const quint32 number = lane->serve([lent](int fd) { lent->serve(fd); });
        return bridge.send(bridgeproto::ClipFiles, bridgeproto::u32(number) + text.left(64 * 1024).toUtf8()) ? number : 0;
    };
}

// The other way round: files copied in Windows (Clipboard::readCopied).
std::function<void(const std::shared_ptr<CopiedFiles> &)> readCopied(std::optional<Lane> &lane, Bridge &bridge, const int &helper)
{
    return [&lane, &bridge, &helper](const std::shared_ptr<CopiedFiles> &copied) {
        if (helper >= 43 && lane && lane->ready()) {
            bridge.send(bridgeproto::ClipRead, bridgeproto::u32(lane->serve([copied](int fd) { copied->run(fd); })));
        }
    };
}

// Reads the arguments (password last) from standard input, keeps the
// window's title out of them, and runs until the window closes or the
// session ends.
int runDesktop(QGuiApplication &app, const Options &options)
{
    QList<QByteArray> args = options.freerdp;
    QString title = QStringLiteral("Windows desktop");
    QFile in;
    if (options.fromStdin && in.open(stdin, QIODevice::ReadOnly)) {
        while (!in.atEnd()) {
            QByteArray line = in.readLine();
            while (line.endsWith('\n') || line.endsWith('\r')) {
                line.chop(1);
            }
            if (line.startsWith("/title:")) {
                title = QString::fromUtf8(line.mid(7));
            } else if (!line.isEmpty()) {
                args.append(line);
            }
        }
    }
    if (args.isEmpty()) {
        return 1;
    }
    QGuiApplication::setQuitOnLastWindowClosed(true);
    // Its own entry in the dock, apart from the app windows'.
    if (!options.appId.isEmpty()) {
        QGuiApplication::setDesktopFileName(options.appId);
    }
    int status = 0;
    QString error;
    {
        DesktopWindow window(title);
        QObject::connect(&window, &DesktopWindow::ended, &app, [&status](const QString &code) {
            if (!code.isEmpty()) {
                qWarning("lsw-client: the Windows desktop ended: %s", qPrintable(code));
                status = 1;
            }
            QCoreApplication::quit();
        });
        std::optional<Lane> lane;
        if (options.lane > 2) {
            lane.emplace(window.client(), options.lane, options.laneAddress == QLatin1String("gateway") ? QString() : options.laneAddress);
        }
        int helper = 0;
        if (Clipboard *clipboard = window.client()->clipboard()) {
            clipboard->lend = lendCopied(lane, window.client()->bridge(), helper);
            clipboard->readCopied = readCopied(lane, window.client()->bridge(), helper);
        }
        QElapsedTimer open;
        open.start();
        QObject::connect(window.client(), &Client::bridgeMessage, &app, [&](quint8 type, const QByteArray &payload) {
            if (type == bridgeproto::Hello) {
                helper = payload.toInt();
                window.setPointerNames(helper >= 38);
                qInfo("lsw-client: lsw-bridge %d is running on the Windows desktop", helper);
                // An older one changes itself for a newer one installed meanwhile.
                window.client()->bridge().send(bridgeproto::Hello, QByteArray::number(bridgeproto::helperVersion));
                if (lane) {
                    lane->closeAll();
                    // Later, as for the app windows: an old helper may still be leaving.
                    QTimer::singleShot(2000, window.client(), [&lane, &helper, &window] {
                        if (helper >= 39 && !lane->ready()) {
                            lane->offer();
                        }
                        if (Clipboard *clipboard = window.client()->clipboard()) {
                            clipboard->laneReady();
                        }
                    });
                }
            } else if (type == bridgeproto::Pointer && payload.size() == 5) {
                window.pointerNamed(payload);
            } else if (type == bridgeproto::DropDone && payload.size() == 1) {
                qInfo("lsw-client: %s", payload[0] ? "Windows took the drop" : "nothing there took the drop");
                if (!payload[0]) {
                    notDropped(QStringLiteral("What is under the pointer in Windows doesn't take them. Copy and paste may work."));
                }
            }
        });
        // Without --drop-dir Windows gets nothing of Linux's (isolated), or has no helper.
        window.setTakesFiles(!options.dropDir.isEmpty());
        QObject::connect(&window, &DesktopWindow::filesDropped, &app, [&](QPoint at, const QStringList &files) {
            // Windows starts the helper a while after signing in. One before 37
            // misses the point on a scaled screen; only an app's connection brings a new one.
            if (helper == 0 && open.elapsed() < 60000) {
                notDropped(QStringLiteral("Windows is still starting. Try again in half a minute."));
            } else if (helper < 37) {
                notDropped(QStringLiteral("Open any Windows app once, then sign out of this desktop and open it again: lsw's helper in Windows is missing or old. Copy and paste works."));
            } else if (!sendDropped(window.client()->bridge(), options, at, files, lendOver(lane, window.client()->bridge(), helper))) {
                notDropped(QStringLiteral("They couldn't be handed to Windows."));
            }
        });
        startDesktopSelfTest(&window);
        const bool started = window.start(args, &error);
        for (QByteArray &a : args) {
            a.fill('\0');
        }
        if (!started) {
            qWarning("lsw-client: the Windows desktop couldn't open: %s", qPrintable(error));
            return 1;
        }
        const int code = app.exec();
        if (code != 0) {
            status = code;
        }
    }
    return status;
}
}

// Files dragged out of a Windows app, offered to Linux. The helper is
// still copying them when the drag starts: their list is handed over once
// it is done (only a drop asks for it).
class DragOutData : public QMimeData
{
public:
    DragOutData(const QString &folder, const QStringList &names, const int *copied)
        : m_folder(folder)
        , m_names(names)
        , m_copied(copied)
    {
    }
    QStringList formats() const override { return {QStringLiteral("text/uri-list")}; }
    bool hasFormat(const QString &mime) const override { return mime == QLatin1String("text/uri-list"); }

protected:
    QVariant retrieveData(const QString &mime, QMetaType) const override
    {
        if (mime != QLatin1String("text/uri-list")) {
            return {};
        }
        QElapsedTimer waited;
        waited.start();
        while (*m_copied < 0 && waited.elapsed() < 10 * 60 * 1000) {
            QEventLoop wait;
            QTimer::singleShot(100, &wait, &QEventLoop::quit);
            wait.exec();
        }
        if (*m_copied != 1) {
            return QByteArray();
        }
        QByteArray list;
        for (const QString &name : m_names) {
            list += QUrl::fromLocalFile(m_folder + u'/' + name).toEncoded() + "\r\n";
        }
        return list;
    }

private:
    QString m_folder;
    QStringList m_names;
    const int *m_copied;
};

// Windows' Start menu, from the helper: lsw adds new apps to the app grid
// and takes out the ones uninstalled.
static void syncApps(const QByteArray &payload, const QHash<QString, QString> &types, const QString &lsw, const QString &machine, const std::function<void(int)> &done)
{
    QList<bridgeproto::App> apps;
    if (!bridgeproto::parseApps(payload, apps)) {
        qWarning("lsw-client: the helper's app list doesn't hold together");
        return;
    }
    QJsonArray list;
    for (const bridgeproto::App &a : apps) {
        QJsonObject o{{QStringLiteral("name"), a.name}, {QStringLiteral("program"), a.program}, {QStringLiteral("exts"), types.value(a.program.toLower())}};
        if (a.iconSide > 0) {
            const QImage image(reinterpret_cast<const uchar *>(a.icon.constData()), a.iconSide, a.iconSide, a.iconSide * 4,
                               QImage::Format_ARGB32_Premultiplied);
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "PNG");
            o.insert(QStringLiteral("icon"), QString::fromLatin1(png.toBase64()));
        }
        list.append(o);
    }
    auto *process = new QProcess;
    QObject::connect(process, &QProcess::finished, process, [process, done](int code) {
        process->deleteLater();
        done(code);
    });
    QObject::connect(process, &QProcess::errorOccurred, process, [process, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            process->deleteLater();
            done(1);
        }
    });
    process->setProcessChannelMode(QProcess::ForwardedChannels);
    process->start(lsw, {QStringLiteral("sync-apps"), machine});
    process->write(QJsonDocument(QJsonObject{{QStringLiteral("apps"), list}}).toJson(QJsonDocument::Compact));
    process->closeWriteChannel();
}

// What Windows said of itself, with when it did, for lsw: the last of each
// kind stays there after the connection.
static void saveDetails(const QByteArray &payload, const QString &machine)
{
    const QJsonObject news = payload.size() < 16384 ? QJsonDocument::fromJson(payload).object() : QJsonObject();
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + QStringLiteral("/lsw/details-%1.json").arg(machine);
    QFile old(path);
    QJsonObject all = old.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(old.readAll()).object() : QJsonObject();
    for (const QString &kind : {QStringLiteral("facts"), QStringLiteral("usage")}) {
        if (news.value(kind).isObject()) {
            QJsonObject part = news.value(kind).toObject();
            part.insert(QStringLiteral("time"), QDateTime::currentSecsSinceEpoch());
            all.insert(kind, part);
        }
    }
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) {
        file.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

int main(int argc, char **argv)
{
    QElapsedTimer clock;
    clock.start();
    // Each window carries its own app's id; this is only the fallback.
    QGuiApplication::setDesktopFileName(QStringLiteral("lsw"));
    QGuiApplication app(argc, argv);
    QGuiApplication::setQuitOnLastWindowClosed(false);

    Options options = parse(argc, argv);

    if (options.desktop) {
        return runDesktop(app, options);
    }

    if (pipe2(signalPipe, O_CLOEXEC) == 0) {
        std::signal(SIGTERM, onSignal);
        std::signal(SIGINT, onSignal);
    }

    Client client;
    QScreen *screen = QGuiApplication::primaryScreen();
    Rail rail(&client, screen ? screen->devicePixelRatio() : 1.0);
    Service service(&rail, &client);
    Tray tray(&client);
    tray.iconsShown = options.trayIcons;
    LoadingView::setMachineName(options.machine);
    std::optional<MachineMenu> machineMenu;
    if (!options.machine.isEmpty() && !options.lsw.isEmpty() && !options.prepareSession && !options.listApps) {
        machineMenu.emplace(&client, options.machine, options.lsw);
    }
    // Listing apps opens none: lsw must not send any to it.
    if (!options.listApps && !service.registerOnBus(options.machine)) {
        qInfo("lsw-client: its name on the session bus is taken");
    }

    quint32 coldToken = 0;
    // A program lsw has no entry for still has a name to show; its
    // window gets the program's own app id when Windows names it.
    if (!options.appId.isEmpty() || !options.title.isEmpty()) {
        coldToken = rail.prepare(options.appId, options.title, options.icon, options.program);
        rail.setCold(coldToken);
        if (!options.reason.isEmpty()) {
            rail.update(coldToken, QString(), options.reason, -1, QString());
        }
    }
    QObject::connect(&rail, &Rail::loadingVisible, &app, [&clock](quint32 token, qint64 ms) {
        qInfo("lsw-client: loading window %u on screen %lld ms after it was asked for (%lld ms after start)", token, ms, qint64(clock.elapsed()));
    });

    QElapsedTimer connecting;
    bool firstFrame = false;
    QObject::connect(&rail, &Rail::windowShown, &app, [&](quint32 id, const QString &title) {
        if (!firstFrame && connecting.isValid()) {
            firstFrame = true;
            Q_UNUSED(title) // titles name documents; kept out of the log
            qInfo("lsw-client: first window (%08x) %lld ms after connecting began", id, qint64(connecting.elapsed()));
        }
    });

    startSelfTest(&rail, &client);

    // Installs lsw-bridge (or a newer one) when Windows is ready and none
    // has said hello by then: once a connection, without a window.
    QTimer bridgeWait;
    bridgeWait.setSingleShot(true);
    bool bridgeAsked = false;
    // Windows starts nothing before its windows are in: an old helper can
    // say hello sooner, and its upgrade waits until then.
    bool canStart = false;
    bool bridgeWanted = false;
    auto installBridge = [&] {
        if (bridgeAsked || options.bridgeSetup.isEmpty()) {
            return;
        }
        if (!canStart) {
            bridgeWanted = true;
            return;
        }
        bridgeAsked = true;
        const bool remove = options.bridgeSetup == QLatin1String("remove");
        qInfo("lsw-client: %s lsw-bridge in Windows", remove ? "removing" : "installing");
        client.launch(QStringLiteral("\\\\tsclient\\lsw-setup\\lsw-bridge.exe"), remove ? QStringLiteral("--uninstall") : QStringLiteral("--install"), QString());
    };
    QObject::connect(&bridgeWait, &QTimer::timeout, &app, installBridge);
    QObject::connect(&client, &Client::desktopSynced, &app, [&] {
        canStart = true;
        if (bridgeWanted) {
            bridgeWanted = false;
            installBridge();
        }
        if (!options.bridgeSetup.isEmpty() && !bridgeAsked) {
            bridgeWait.start(options.bridgeSetup == QLatin1String("remove") ? 0 : 8000);
        }
    });
    QObject::connect(&client, &Client::connectionBack, &app, [&] { bridgeAsked = false; });
    // A permission prompt nobody can see would leave its app waiting: said here.
    QTimer hidden;
    hidden.setSingleShot(true);
    hidden.setInterval(2000);
    QObject::connect(&client, &Client::desktopHidden, &app, [&] {
        if (canStart && !options.listApps && !options.prepareSession) {
            hidden.start();
        }
    });
    QObject::connect(&client, &Client::desktopSynced, &hidden, &QTimer::stop);
    QObject::connect(&client, &Client::finished, &hidden, &QTimer::stop);
    QObject::connect(&hidden, &QTimer::timeout, &app, [] {
        QDBusMessage notify = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                             QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
        notify << QStringLiteral("WingOS-LSW") << 0u << QStringLiteral("org.wingos.lsw.App") << QStringLiteral("Windows is waiting for you")
               << QStringLiteral("It asks for permission on its own screen, which app windows can't show. Answer it on the Windows desktop.") << QStringList()
               << QVariantMap() << -1;
        QDBusConnection::sessionBus().asyncCall(notify);
    });
    int helperRunning = 0;
    QHash<QString, QString> appTypes;  // Program to extensions, as the helper said last.
    std::optional<Lane> lane;
    if (options.lane > 2 && !options.listApps && !options.isolated) {
        lane.emplace(&client, options.lane, options.laneAddress == QLatin1String("gateway") ? QString() : options.laneAddress);
    }
    std::optional<Disks> disks;
    if (options.disks && !options.listApps && !options.isolated && !options.lsw.isEmpty() && !options.machine.isEmpty()) {
        disks.emplace(&client, lane ? &*lane : nullptr, options.lsw, options.machine);
    }
    int listed = -1;  // --list-apps: how saving the list went.
    struct {
        QPointer<RailWindow> window;
        QPoint at;
        quint32 number = 0;
        int copied = -1;
        QElapsedTimer asked;
    } dragOut;
    quint32 dropWindow = 0;
    // Linux's apps, as lsw lists them (none when isolated), with icons
    // drawn here, for Windows' Start menu and "Open with".
    const auto sendLinuxApps = [&] {
        auto *lsw = new QProcess(&app);
        QObject::connect(lsw, &QProcess::finished, &app, [&, lsw](int code) {
            lsw->deleteLater();
            const QJsonArray apps = QJsonDocument::fromJson(lsw->readAllStandardOutput()).object().value("apps").toArray();
            if (code != 0) {
                return;
            }
            const QDir dir(options.linuxAppsDir);
            QByteArray list;
            for (const QJsonValue &v : apps) {
                const QJsonObject a = v.toObject();
                const QString id = a.value("id").toString();
                if (id.isEmpty() || id.contains('/') || id.startsWith('.')) {
                    continue;
                }
                const QString name = a.value("icon").toString();
                const QIcon icon = name.startsWith('/') ? QIcon(name) : QIcon::fromTheme(name);
                if (!icon.isNull()) {
                    icon.pixmap(48, 48).toImage().save(dir.filePath(id + ".png"), "PNG");
                }
                QStringList exts;
                for (const QJsonValue &e : a.value("exts").toArray()) {
                    exts << e.toString();
                }
                list += id.toUtf8() + '\t' + a.value("name").toString().simplified().remove('\t').toUtf8() + '\t' + exts.join(';').toUtf8() + '\n';
            }
            QFile file(dir.filePath("apps.txt"));
            if (file.open(QIODevice::WriteOnly) && file.write(list) == list.size()) {
                file.close();
                qInfo("lsw-client: %lld Linux apps for Windows", qlonglong(apps.size()));
                client.bridge().send(bridgeproto::LinuxApps, "ready");
            }
        });
        lsw->start(options.lsw, {QStringLiteral("linux-apps"), options.machine});
    };
    const auto sendTheme = [&] {
        const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
        client.bridge().send(bridgeproto::Theme, dark ? "dark" : "light");
    };
    if (options.followTheme) {
        QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &app, [&] {
            if (helperRunning >= 20) {
                sendTheme();
            }
        });
    }
    // A frozen app, or one whose window closed here without Windows closing
    // it: its program is ended.
    QObject::connect(&rail, &Rail::closeStalled, &app, [&](quint32, quint32 pid, const QString &program) {
        const bool store = program.contains(u'!');  // By its id: the process is Windows', shared by all of them.
        if (helperRunning >= (store ? 30 : 20) && pid) {
            client.bridge().send(bridgeproto::ForceQuit, bridgeproto::u32(pid) + (store ? program.toUtf8() : QByteArray()));
        }
    });
    QObject::connect(&client, &Client::bridgeMessage, &app, [&](quint8 type, const QByteArray &payload) {
        if (type == bridgeproto::Hello) {
            qInfo("lsw-client: lsw-bridge %s is running in Windows", payload.left(32).constData());
            helperRunning = payload.toInt();
            if (lane) {
                lane->closeAll();
            }
            rail.setPointerNames(helperRunning >= 38);
            rail.setNotificationsForwarded(helperRunning >= 29 && !options.isolated);
            // A little later: right after an upgrade the old helper may still
            // hold the channel and swallow what is sent now.
            QTimer::singleShot(2000, &app, [&, version = helperRunning] {
                if (version != helperRunning) {
                    return;  // Another helper said hello since; it gets its own.
                }
                if (version >= 28 && !options.linuxAppsDir.isEmpty() && !options.lsw.isEmpty() && !options.machine.isEmpty()) {
                    sendLinuxApps();
                }
                if (version >= 20 && options.followTheme) {
                    sendTheme();
                }
                if (version >= 15 && (options.links == "on" || options.links == "off")) {
                    client.bridge().send(bridgeproto::Links, options.links.toUtf8());
                }
                if (version >= 32 && !options.listApps) {
                    client.bridge().send(bridgeproto::Details, "facts");
                    client.bridge().send(bridgeproto::Details, "usage");
                }
                if (version >= 36 && lane && !lane->ready()) {
                    lane->offer();
                }
                if (version >= 80 && lane && lane->ready() && !options.isolated && (options.lanePictures || qEnvironmentVariableIsSet("LSW_LANE_PICTURES"))) {
                    client.bridge().send(bridgeproto::Pictures, bridgeproto::u32(lane->serve([&rail](int fd) { readPictures(fd, &rail); })));
                }
                if (lane && client.clipboard()) {
                    client.clipboard()->laneReady();
                }
                if (version >= 31 && disks) {
                    disks->ask();
                }
                if (version >= 13 && !options.sameFolders.isEmpty()) {
                    client.bridge().send(bridgeproto::Folders, options.sameFolders.toUtf8());
                }
            });
            bridgeWait.stop();
            if (payload.toInt() < bridgeproto::helperVersion && options.bridgeSetup == QLatin1String("install")) {
                installBridge();
            }
            client.bridge().send(bridgeproto::Hello, QByteArray::number(bridgeproto::helperVersion));
            for (const auto &[token, program] : rail.waitingPrograms()) {
                client.bridge().send(bridgeproto::Watch, bridgeproto::u32(token) + program.toUtf8());
            }
        } else if (type == bridgeproto::ClipHtml && payload.size() > 8 && client.clipboard() && !options.isolated) {
            client.clipboard()->bridgeHtml(bridgeproto::hashOf(payload), payload.mid(8));
        } else if (type == bridgeproto::Pointer && payload.size() == 5) {
            rail.pointerNamed(payload);
        } else if (type == bridgeproto::PointerNow) {
            rail.pointerNow(payload);
        } else if (type == bridgeproto::DropDone && payload.size() == 1) {
            qInfo("lsw-client: %s", payload[0] ? "the app took the drop" : "nothing there took the drop");
            if (!payload[0]) {
                notDropped(QStringLiteral("What is under the pointer in Windows doesn't take them. Copy and paste may work."));
            }
            // The helper stepped in front for the drop; the app comes back.
            if (dropWindow) {
                client.activate(dropWindow, true);
            }
        } else if (type == bridgeproto::DragOffer && payload.size() >= 4) {
            const quint32 number = bridgeproto::u32At(payload);
            QStringList names = QString::fromUtf8(payload.mid(4)).split(u'\n', Qt::SkipEmptyParts);
            names.removeIf([](const QString &n) { return n.contains(u'/') || n == QLatin1String("..") || n == QLatin1String("."); });
            if (names.isEmpty() || !dragOut.window || options.outDir.isEmpty()) {
                dragOut.window.clear();
                return;  // No drag: it was a selection, or a window being moved.
            }
            dragOut.number = number;
            dragOut.copied = -1;
            const QPoint at = dragOut.at;
            QDrag drag(dragOut.window.data());
            drag.setMimeData(new DragOutData(options.outDir + u'/' + QString::number(number), names, &dragOut.copied));
            const Qt::DropAction done = drag.exec(Qt::CopyAction, Qt::CopyAction);
            qInfo("lsw-client: %d dragged out of Windows, %s", int(names.size()), done == Qt::CopyAction ? "dropped" : "not dropped");
            client.bridge().send(bridgeproto::DragEnd, bridgeproto::u32(number) + char(done == Qt::CopyAction ? 1 : 0));
            // The button is still down in Windows: letting go there ends
            // its drag, on the helper's target.
            rdpinput::button(&client, Qt::LeftButton, false, at);
            dragOut.window.clear();
        } else if (type == bridgeproto::OpenInLinux && payload.size() > 1 && payload.size() < 64 * 1024 && quint8(payload[0]) <= 4
                   && !options.lsw.isEmpty() && !options.machine.isEmpty()) {
            static const char *const kinds[] = {"open", "show", "link", "app", "with"};
            QProcess::startDetached(options.lsw, {QStringLiteral("open-from-windows"), options.machine, QLatin1String(kinds[quint8(payload[0])]),
                                                  QString::fromUtf8(payload.mid(1))});
        } else if (type == bridgeproto::Notify && payload.size() >= 6 && !options.isolated) {
            QList<QByteArray> parts;
            qsizetype at = 0;
            while (parts.size() < 3 && at + 2 <= payload.size()) {
                const quint16 n = quint16(quint8(payload[at])) | quint16(quint8(payload[at + 1])) << 8;
                parts << payload.mid(at + 2, n);
                at += 2 + n;
            }
            if (parts.size() == 3) {
                const QString app = bridgeproto::notifierName(QString::fromUtf8(parts[0]));
                qInfo("lsw-client: a Windows notification from %s", qPrintable(app));
                QDBusMessage notify = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                                     QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
                // The body as plain text: GNOME reads markup in it.
                notify << app + QStringLiteral(" (Windows)") << 0u << QStringLiteral("org.wingos.lsw.App") << QString::fromUtf8(parts[1])
                       << QString::fromUtf8(parts[2]).toHtmlEscaped() << QStringList() << QVariantMap() << -1;
                QDBusConnection::sessionBus().asyncCall(notify);
            }
        } else if (type == bridgeproto::Attention && payload.size() == 4) {
            if (RailWindow *w = rail.window(bridgeproto::u32At(payload, 0))) {
                qInfo("lsw-client: window %08x wants attention", bridgeproto::u32At(payload, 0));
                w->alert(0);  // GNOME: "… is ready".
                rail.noticeActivation(bridgeproto::u32At(payload, 0), true);
            }
        } else if (type == bridgeproto::Details && !options.machine.isEmpty()) {
            saveDetails(payload, options.machine);
        } else if (lane && type == bridgeproto::LaneFailed && payload.size() == 4) {
            lane->failed(bridgeproto::u32At(payload));
        } else if (disks && type >= bridgeproto::Disks && type <= bridgeproto::TunnelClose) {
            disks->message(type, payload);
        } else if (type == bridgeproto::FoldersDone) {
            qInfo("lsw-client: lsw-bridge: %s", payload.left(500).constData());
        } else if (type == bridgeproto::DragCopied && payload.size() == 5) {
            if (bridgeproto::u32At(payload) == dragOut.number) {
                dragOut.copied = payload[4] ? 1 : 0;
            }
        } else if (type == bridgeproto::Ended && payload.size() == 4) {
            const quint32 token = quint32(quint8(payload[0])) | quint32(quint8(payload[1])) << 8 | quint32(quint8(payload[2])) << 16
                | quint32(quint8(payload[3])) << 24;
            // A launcher's real program may still be putting up its window.
            QTimer::singleShot(2000, &rail, [&rail, token] { rail.update(token, QStringLiteral("ended"), {}, -1, {}); });
        } else if (type == bridgeproto::AppTypes && payload.size() < 1024 * 1024) {
            appTypes.clear();
            for (const QByteArray &line : payload.split('\n')) {
                if (const qsizetype tab = line.indexOf('\t'); tab > 0) {
                    appTypes.insert(QString::fromUtf8(line.left(tab)), QString::fromUtf8(line.mid(tab + 1)));
                }
            }
        } else if (type == bridgeproto::AppList && !options.lsw.isEmpty() && !options.machine.isEmpty()) {
            syncApps(payload, appTypes, options.lsw, options.machine, [&](int code) {
                if (options.listApps) {
                    qInfo("lsw-client: Windows' apps are listed; disconnecting");
                    listed = code;
                    client.stop();
                    QTimer::singleShot(2000, &app, [code] { QCoreApplication::exit(code); });
                }
            });
        }
    });
    rail.dropHandler = [&](quint32 id, QPoint at, const QStringList &files) {
        if (helperRunning < 12 || options.dropDir.isEmpty()) {
            return false;
        }
        dropWindow = id;
        return sendDropped(client.bridge(), options, at, files, lendOver(lane, client.bridge(), helperRunning));
    };
    rail.dragOutHandler = [&](RailWindow *window, QPoint at) {
        // One at a time; a probe with no answer in ten seconds is given up.
        if (helperRunning < 12 || options.outDir.isEmpty() || (dragOut.window && dragOut.asked.isValid() && dragOut.asked.elapsed() < 10000)) {
            return;
        }
        dragOut.asked.start();
        dragOut.window = window;
        dragOut.at = at;
        if (helperRunning >= 39 && lane && lane->ready()) {
            client.bridge().send(bridgeproto::LaneFiles, bridgeproto::u32(lane->serve([into = options.outDir](int fd) { receiveFiles(fd, into); })));
        }
        client.bridge().send(bridgeproto::DragProbe, bridgeproto::point(at.x(), at.y()));
    };
    // Sent again with the helper's hello, for one that wasn't listening yet.
    QObject::connect(&rail, &Rail::watchProgram, &app, [&client](quint32 token, const QString &program) {
        client.bridge().send(bridgeproto::Watch, bridgeproto::u32(token) + program.toUtf8());
    });
    if (client.clipboard() && !options.isolated) {
        QObject::connect(client.clipboard(), &Clipboard::htmlForWindows, &app, [&client](quint64 hash, const QByteArray &html) {
            client.bridge().send(bridgeproto::ClipHtml, bridgeproto::withHash(hash, html));
        });
        client.clipboard()->lend = lendCopied(lane, client.bridge(), helperRunning);
        client.clipboard()->readCopied = readCopied(lane, client.bridge(), helperRunning);
    }

    // Pause when idle: nothing on screen for a while ends the connection, so
    // lsw can pause the machine. Apps keep running in Windows.
    QTimer idle;
    QElapsedTimer lastSeen;
    lastSeen.start();
    if (options.idleMinutes > 0) {
        const qint64 limit = qint64(options.idleMinutes * 60000);
        QObject::connect(&idle, &QTimer::timeout, &app, [&, limit] {
            const QList<quint32> ids = rail.windowIds();
            const bool shown = std::any_of(ids.begin(), ids.end(), [&](quint32 id) {
                RailWindow *w = rail.window(id);
                return w && w->isVisible();
            });
            if (shown || !client.running() || (disks && disks->busy())) {
                lastSeen.restart();
            } else if (lastSeen.elapsed() >= limit) {
                qInfo("lsw-client: no window for %lld minutes; disconnecting", limit / 60000);
                idle.stop();
                client.stop();
            }
        });
        idle.start(std::min<qint64>(30000, std::max<qint64>(1000, limit / 4)));
    }


    Screens screens;
    QObject::connect(&screens, &Screens::changed, &app, [&] {
        if (client.running()) {
            rail.relayout(screens.layout(rail.scale()));
        }
    });

    bool quitting = false;
    if (options.listApps) {
        client.setPrepareOnly(true);
    } else if (options.prepareSession) {
        client.setPrepareOnly(true);
        // Windows has started the session's shell and sent its windows: the
        // session is ready. Leaving it disconnected (not signed out) keeps it
        // so; the next connection takes it over in a moment instead of
        // signing in afresh.
        QObject::connect(&client, &Client::desktopSynced, &app, [&] {
            qInfo("lsw-client: session ready; disconnecting");
            QTimer::singleShot(500, &app, [&] {
                client.stop();
                QTimer::singleShot(2000, &app, [] { QCoreApplication::exit(0); });
            });
        });
    }
    QObject::connect(&client, &Client::finished, &app, [&](const QString &error, bool authFailed) {
        rail.closeAll();
        if (authFailed) {
            qWarning("lsw-client: Windows refused the account (%s)", qPrintable(error));
        }
        quitting = true;
        QCoreApplication::exit(listed >= 0 ? listed : options.listApps && !authFailed ? 1 : error.isEmpty() ? 0 : authFailed ? 2 : 1);
    });

    // The first app's arguments, as they are: FreeRDP's /app option splits
    // at commas, which file names may have.
    QByteArray appCommand;
    auto begin = [&](const QList<QByteArray> &args) {
        QString error;
        if (!client.configure(args, &error)) {
            qWarning("lsw-client: %s", qPrintable(error));
            rail.closeAll();
            QCoreApplication::exit(1);
            return;
        }
        if (!appCommand.isEmpty()) {
            (void)freerdp_settings_set_string(client.context()->settings, FreeRDP_RemoteApplicationCmdLine, appCommand.constData());
        }
        // Without --program the app is the one /app names.
        if (coldToken && options.program.isEmpty()) {
            rail.setProgram(coldToken, QString::fromUtf8(freerdp_settings_get_string(client.context()->settings, FreeRDP_RemoteApplicationProgram)));
        }
        // The screen's scale as a window on it reports it, which on a
        // fractional scale is only known once one has been shown.
        double scale = 0;
        for (QWindow *w : QGuiApplication::topLevelWindows()) {
            if (w->isExposed()) {
                scale = w->devicePixelRatio();
                break;
            }
        }
        if (scale <= 0) {
            scale = askedScale(args);
        }
        if (scale <= 0) {
            scale = screen ? screen->devicePixelRatio() : 1.0;
        }
        // A monitor in Windows for every screen, each at its own scale;
        // Windows' primary is this desktop's.
        QList<Monitor> layout = screens.layout(scale);
        if (layout.isEmpty()) {
            const QSize logical = screen ? screen->geometry().size() : QSize(1920, 1080);
            Monitor only;
            only.logical = QRect(QPoint(0, 0), logical);
            only.scale = scale;
            layout = monitors::arrange({only});
        }
        const Monitor &primary = layout.first();
        rail.setScale(primary.scale);
        rail.setLayout(layout);
        client.setLayout(layout);
        client.setDisplay(layout.size() > 1 ? monitors::bounds(layout).size() : primary.rect.size(), primary.scale);
        qInfo("lsw-client: connecting at scale %.2f, monitors %s", primary.scale, qPrintable(monitors::describe(layout)));
        connecting.start();
        client.start();
    };

    // The screen's real scale (150% say) is only known once a window is on
    // screen; connecting earlier took 100% and drew every app too small. So
    // with a loading window up, wait for it to show, but never long.
    bool begun = false;
    auto beginWhenScaled = [&](const QList<QByteArray> &args) {
        auto go = [&, args] {
            if (!begun) {
                begun = true;
                begin(args);
            }
        };
        bool exposed = false;
        for (QWindow *w : QGuiApplication::topLevelWindows()) {
            exposed = exposed || w->isExposed();
        }
        if (!coldToken || exposed) {
            go();
            return;
        }
        QObject::connect(&rail, &Rail::loadingVisible, &app, [go](quint32, qint64) { QTimer::singleShot(50, go); });
        QTimer::singleShot(1500, &app, go);
    };

    QByteArray input;
    QSocketNotifier *reader = nullptr;
    if (options.fromStdin) {
        const int flags = fcntl(STDIN_FILENO, F_GETFL);
        fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
        reader = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, &app);
        QObject::connect(reader, &QSocketNotifier::activated, &app, [&] {
            char buffer[4096];
            for (;;) {
                const ssize_t n = read(STDIN_FILENO, buffer, sizeof buffer);
                if (n > 0) {
                    input.append(buffer, n);
                    continue;
                }
                if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
                    return;
                }
                break;
            }
            reader->setEnabled(false);
            QList<QByteArray> args = options.freerdp;
            for (const QByteArray &line : input.split('\n')) {
                const QByteArray arg = line.trimmed();
                if (arg.startsWith("/lsw-cmd:")) {
                    appCommand = arg.mid(9);
                } else if (!arg.isEmpty()) {
                    args.append(arg);
                }
            }
            input.fill('\0');
            input.clear();
            if (args.isEmpty()) {
                // The agent gave up before Windows woke: nothing to connect to.
                rail.closeAll();
                QCoreApplication::exit(1);
                return;
            }
            beginWhenScaled(args);
        });
    } else {
        QTimer::singleShot(0, &app, [&] { beginWhenScaled(options.freerdp); });
    }

    if (signalPipe[0] >= 0) {
        auto *stopper = new QSocketNotifier(signalPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(stopper, &QSocketNotifier::activated, &app, [&] {
            char c;
            (void)!read(signalPipe[0], &c, 1);
            if (quitting) {
                return;
            }
            if (client.running()) {
                // A clean goodbye to Windows, but never longer than it takes
                // to say it.
                client.stop();
                QTimer::singleShot(2000, &app, [] { QCoreApplication::exit(0); });
            } else {
                rail.closeAll();
                QCoreApplication::exit(0);
            }
        });
    }

    const int code = app.exec();
    rail.closeAll();
    if (client.running()) {
        // FreeRDP is stuck in a call that does not return (a connection to a
        // Windows that stopped answering): waiting for its thread would leave
        // this process, and its windows, behind. Nothing is left to save.
        qWarning("lsw-client: the connection did not end in time; leaving without it");
        fflush(stderr);
        std::_Exit(code);
    }
    return code;
}
