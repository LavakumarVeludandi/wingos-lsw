#include "selftest.h"
#include "desktopwindow.h"

#include "input.h"
#include "client.h"
#include "rail.h"
#include "railwindow.h"

#include <chrono>
#include <QCoreApplication>
#include <QDropEvent>
#include <QMimeData>
#include <QCoreApplication>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>

#include <memory>
#include <utility>

namespace
{
// US positions of the characters the test types, as Linux key codes.
int evdevFor(QChar c, bool *shift)
{
    static const char *rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
    static const int starts[] = {16, 30, 44};
    *shift = c.isUpper();
    const char l = char(c.toLower().unicode());
    for (int r = 0; r < 3; ++r) {
        for (int i = 0; rows[r][i]; ++i) {
            if (rows[r][i] == l) {
                return starts[r] + i;
            }
        }
    }
    if (l >= '1' && l <= '9') {
        return 2 + (l - '1');
    }
    switch (l) {
    case '0': return 11;
    case ' ': return 57;
    case '\n': return 28;
    case '.': return 52;
    case ',': return 51;
    case '-': return 12;
    default: return 0;
    }
}

void key(QWindow *w, int evdev, bool down)
{
    QKeyEvent e(down ? QEvent::KeyPress : QEvent::KeyRelease, 0, Qt::NoModifier, quint32(evdev + 8), 0, 0);
    QCoreApplication::sendEvent(w, &e);
}
}

static void copyHere(const QString &file)
{
    auto *files = new QMimeData;
    files->setUrls({QUrl::fromLocalFile(file)});
    files->setText(file);
    QGuiApplication::clipboard()->setMimeData(files);
}

void startDesktopSelfTest(DesktopWindow *window)
{
    if (const QString copied = qEnvironmentVariable("LSW_TEST_COPY"); !copied.isEmpty()) {
        QTimer::singleShot(qEnvironmentVariableIntValue("LSW_TEST_DROP_AFTER"), window, [=] { copyHere(copied); });
    }
    const QString dropped = qEnvironmentVariable("LSW_TEST_DROP");
    if (dropped.isEmpty()) {
        return;
    }
    QTimer::singleShot(qEnvironmentVariableIntValue("LSW_TEST_DROP_AFTER"), window, [=] {
        QMimeData files;
        files.setUrls({QUrl::fromLocalFile(dropped)});
        QDropEvent drop(QPointF(window->width() / 2.0, window->height() / 2.0), Qt::CopyAction, &files, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(window, &drop);
        qInfo("lsw-client: test: the drop was %s", drop.isAccepted() ? "taken" : "refused");
        // LSW_TEST_DUMP: what Windows shows a while later.
        if (const QString dump = qEnvironmentVariable("LSW_TEST_DUMP"); !dump.isEmpty()) {
            QTimer::singleShot(5000, window, [=] {
                window->client()->withPrimary([&](const uchar *data, int stride, QSize size) {
                    QImage(data, size.width(), size.height(), stride, QImage::Format_RGB32).save(dump + QStringLiteral("/desktop.png"));
                });
            });
        }
    });
}

void startSelfTest(Rail *rail, Client *client)
{
    // Typing is only ever done into a window whose title names the test's
    // own file: an app that reopens someone's documents (Notepad's tabs)
    // must never get the keystrokes. Without a title: pictures only.
    const QString target = qEnvironmentVariable("LSW_TEST_TITLE");
    const QString text = target.isEmpty() ? QString() : qEnvironmentVariable("LSW_TEST_TYPE");
    const QString click = target.isEmpty() ? QString() : qEnvironmentVariable("LSW_TEST_CLICK");
    if (target.isEmpty() && qEnvironmentVariableIsSet("LSW_TEST_TYPE")) {
        qWarning("lsw-client: LSW_TEST_TYPE needs LSW_TEST_TITLE; not typing");
    }
    // LSW_TEST_DROP: everything a drop does on that window but the paste.
    const QString dropped = target.isEmpty() ? QString() : qEnvironmentVariable("LSW_TEST_DROP");
    if (!dropped.isEmpty()) {
        QObject::connect(rail, &Rail::windowShown, rail, [=](quint32 id) {
            QTimer::singleShot(1500, rail, [=] {
                RailWindow *w = rail->window(id);
                if (w && w->title().contains(target, Qt::CaseInsensitive)) {
                    // LSW_TEST_DROP_REAL: a true drop, in the window's middle.
                    const bool real = qEnvironmentVariableIsSet("LSW_TEST_DROP_REAL");
                    w->whenInPlace([=] { rail->dropFiles(w, {QUrl::fromLocalFile(dropped)}, !real, w->toRemote(QPointF(w->width() / 2.0, w->height() / 2.0))); });
                }
            });
        });
    }
    // LSW_TEST_DRAGOUT: press in that window, then move off every Windows
    // window, as a drag of files out of it would.
    if (!target.isEmpty() && qEnvironmentVariableIsSet("LSW_TEST_DRAGOUT")) {
        QObject::connect(rail, &Rail::windowShown, rail, [=](quint32 id) {
            QTimer::singleShot(3000, rail, [=] {
                RailWindow *w = rail->window(id);
                if (!w || !w->title().contains(target, Qt::CaseInsensitive) || !rail->dragOutHandler) {
                    return;
                }
                const QRect f = w->frame();
                const QPoint start = f.center();
                const QPoint out(f.right() + 80 < 1550 ? f.right() + 80 : f.left() - 80, start.y());
                rdpinput::move(client, start);
                rdpinput::button(client, Qt::LeftButton, true, start);
                for (int i = 1; i <= 10; ++i) {
                    QTimer::singleShot(150 * i, rail, [=] {
                        rdpinput::move(client, start + (out - start) * i / 10);
                        if (i == 10) {
                            rail->dragOutHandler(w, out);
                        }
                    });
                }
                for (int i = 1; i <= 10; ++i) {
                    QTimer::singleShot(1500 + 100 * i, rail, [=] { rdpinput::move(client, out + QPoint(i % 2, 0)); });
                }
            });
        });
    }
    // LSW_TEST_FORCEQUIT=ms: that long after that window shows, end its program.
    if (const int after = qEnvironmentVariableIntValue("LSW_TEST_FORCEQUIT"); !target.isEmpty() && after > 0) {
        QObject::connect(rail, &Rail::windowShown, rail, [=](quint32 id) {
            QTimer::singleShot(after, rail, [=] {
                RailWindow *w = rail->window(id);
                if (w && w->title().contains(target, Qt::CaseInsensitive)) {
                    qInfo("lsw-client: test: force quit, process %u", rail->pidOf(id));
                    Q_EMIT rail->closeStalled(id, rail->pidOf(id), QString());
                }
            });
        });
    }
    // LSW_TEST_COPY: that file or folder copied here, as a file manager does, once that window shows.
    if (const QString copied = qEnvironmentVariable("LSW_TEST_COPY"); !target.isEmpty() && !copied.isEmpty()) {
        QObject::connect(rail, &Rail::windowShown, rail, [=](quint32 id) {
            QTimer::singleShot(1500, rail, [=] {
                if (RailWindow *w = rail->window(id); w && w->title().contains(target, Qt::CaseInsensitive)) {
                    copyHere(copied);
                }
            });
        });
    }
    const QString dump = qEnvironmentVariable("LSW_TEST_DUMP");
    const int quit = qEnvironmentVariableIntValue("LSW_TEST_QUIT");
    if (text.isEmpty() && click.isEmpty() && dump.isEmpty()) {
        return;
    }
    if (!dump.isEmpty()) {
        // The loading window every quarter of a second while it is up, at
        // a 4K laptop's 2.25 scale.
        QObject::connect(rail, &Rail::loadingVisible, rail, [=](quint32 token) {
            QDir().mkpath(dump);
            auto *frames = new QTimer(rail);
            auto count = std::make_shared<int>(0);
            QObject::connect(frames, &QTimer::timeout, rail, [=] {
                RailWindow *w = rail->loadingWindow(token);
                if (!w || !w->loading() || ++*count > 120) {
                    frames->deleteLater();
                    return;
                }
                w->loadingSnapshot(1.5).save(dump + QStringLiteral("/loading-%1-%2.png").arg(token).arg(*count, 3, 10, QLatin1Char('0')));
            });
            frames->start(250);
        });
    }
    QObject::connect(rail, &Rail::windowShown, rail, [=](quint32) {
        static bool started = false;
        if (started) {
            return;
        }
        started = true;
        auto *search = new QTimer(rail);
        auto tries = std::make_shared<int>(0);
        QObject::connect(search, &QTimer::timeout, rail, [=] {
            quint32 id = 0;
            for (quint32 other : rail->windowIds()) {
                RailWindow *rw = rail->window(other);
                if (rw && rw->isVisible() && (target.isEmpty() || rw->title().contains(target, Qt::CaseInsensitive))) {
                    id = other;
                }
            }
            if (!id && ++*tries < 40) {
                return;
            }
            search->deleteLater();
            if (!id) {
                qWarning("lsw-client: no window titled with the test file; not typing");
                return;
            }
            if (!target.isEmpty()) {
                client->activate(id, true);
            }
            QPointer<RailWindow> w = rail->window(id);
            if (!w) {
                return;
            }
            if (!click.isEmpty()) {
                const QPointF at(click.section(u',', 0, 0).toDouble(), click.section(u',', 1, 1).toDouble());
                QMouseEvent press(QEvent::MouseButtonPress, at, w->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &press);
                QMouseEvent release(QEvent::MouseButtonRelease, at, w->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &release);
            }
            // At a quick typist's pace, one key every 30 ms; <ctrl+c> is a
            // chord with Ctrl, <wait> a pause of half a second.
            int at = 0;
            for (qsizetype i = 0; i < text.size(); ++i) {
                bool shift = false;
                bool ctrl = false;
                int code = 0;
                if (text[i] == u'<' && text.indexOf(u'>', i) > i) {
                    const qsizetype end = text.indexOf(u'>', i);
                    const QString token = text.mid(i + 1, end - i - 1);
                    i = end;
                    if (token == QLatin1String("wait")) {
                        at += 16;
                        continue;
                    }
                    ctrl = token.startsWith(QLatin1String("ctrl+"));
                    code = evdevFor(token.back(), &shift);
                } else {
                    code = evdevFor(text[i], &shift);
                }
                if (!code) {
                    continue;
                }
                QTimer::singleShot(30 * at++, rail, [w, code, shift, ctrl] {
                    if (!w) {
                        return;
                    }
                    for (const auto &[held, mod] : {std::pair{ctrl, 29}, std::pair{shift, 42}}) {
                        if (held) {
                            key(w, mod, true);
                        }
                    }
                    key(w, code, true);
                    key(w, code, false);
                    for (const auto &[held, mod] : {std::pair{shift, 42}, std::pair{ctrl, 29}}) {
                        if (held) {
                            key(w, mod, false);
                        }
                    }
                });
            }
            QTimer::singleShot(1500 + 30 * at, rail, [=] {
                if (!dump.isEmpty()) {
                    QDir().mkpath(dump);
                    for (quint32 other : rail->windowIds()) {
                        if (RailWindow *rw = rail->window(other); rw && rw->isVisible()) {
                            const QImage image = rw->snapshot();
                            if (!image.isNull()) {
                                image.save(dump + QStringLiteral("/%1.png").arg(other, 8, 16, QLatin1Char('0')));
                            }
                        }
                    }
                    qInfo("lsw-client: test pictures in %s", qPrintable(dump));
                }
                if (quit > 0) {
                    QTimer::singleShot(quit * 1000, rail, [client] { client->stop(); });
                }
            });
        });
        // Long enough for the app to finish drawing and take the keyboard.
        search->start(500);
    });
}

void testFrame(QPaintDevice *shown, quint32 window, const char *how)
{
    static const QString folder = qEnvironmentVariable("LSW_TEST_FRAMES");
    if (const auto *image = folder.isEmpty() ? nullptr : dynamic_cast<QImage *>(shown)) {
        const qint64 now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        image->copy().save(QStringLiteral("%1/%2-%3-%4.bmp").arg(folder).arg(now).arg(window, 8, 16, QLatin1Char('0')).arg(QLatin1String(how)), "BMP");
    }
}
