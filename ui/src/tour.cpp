// SPDX-License-Identifier: GPL-3.0-or-later
// The screenshot tour (a developer build only: -DLSW_UI_TOUR=ON). LSW_TOUR names a JSON list of
// steps, LSW_TOUR_OUT the folder for the pictures (NNN-name.png) and tour.log. Items are found by
// what they show (text, title, accessibleName) or "#objectName"; "name@2" is the second one shown.
//   ["shot", name]  ["click"|"rclick"|"hover"|"press", item]  ["wheel", item, notches]
//   ["key", "Escape"|"Tab"|"Return"|"Down"|"Up"]  ["type", text]  ["size", w, h]  ["window", "max"|"min"|"normal"|"full"]
//   ["js", code] (in Main.qml's scope)  ["wait", ms]  ["dump"] (what is shown and its names, in the log)
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QTextStream>
#include <QTimer>

namespace {

struct Tour {
    QQmlApplicationEngine *engine;
    QQuickWindow *window = nullptr;
    QJsonArray steps;
    int next = 0, shots = 0;
    QString out;
    QFile log;

    void say(const QString &line)
    {
        QTextStream(&log) << line << '\n';
        log.flush();
    }
    static qreal shownOpacity(QQuickItem *i)
    {
        qreal o = 1;
        for (; i; i = i->parentItem())
            o *= i->opacity();
        return o;
    }
    static QString words(QQuickItem *i)
    {
        for (const char *p : {"text", "title", "accessibleName"}) {
            const QVariant v = i->property(p);
            if (v.metaType().id() == QMetaType::QString && !v.toString().isEmpty())
                return v.toString();
        }
        return {};
    }
    bool shown(QQuickItem *i) const
    {
        if (!i->isVisible() || shownOpacity(i) < 0.05 || i->width() < 1 || i->height() < 1)
            return false;
        const QRectF r = i->mapRectToScene(QRectF(0, 0, i->width(), i->height()));
        return r.intersects(QRectF(0, 0, window->width(), window->height()));
    }
    void collect(QQuickItem *i, QList<QQuickItem *> &all) const
    {
        QList<QQuickItem *> kids = i->childItems();
        std::stable_sort(kids.begin(), kids.end(), [](QQuickItem *a, QQuickItem *b) { return a->z() < b->z(); });
        all << i;
        for (QQuickItem *k : kids)
            if (k->isVisible())
                collect(k, all);
    }
    // The one drawn last (on top) unless "@n" asks for the n-th, in drawing order.
    QQuickItem *find(const QString &what)
    {
        QString name = what;
        int nth = 0;
        if (const qsizetype at = what.lastIndexOf(QLatin1Char('@')); at > 0) {
            nth = what.mid(at + 1).toInt();
            name = what.left(at);
        }
        QList<QQuickItem *> all, hits;
        collect(window->contentItem(), all);
        for (QQuickItem *i : all)
            if (shown(i) && (name.startsWith(QLatin1Char('#')) ? i->objectName() == name.mid(1) : words(i) == name))
                hits << i;
        if (hits.isEmpty())
            return nullptr;
        return nth > 0 ? (nth <= hits.size() ? hits[nth - 1] : nullptr) : hits.last();
    }
    QPoint centre(QQuickItem *i) { return i->mapToScene(QPointF(i->width() / 2, i->height() / 2)).toPoint(); }
    void grab(const QString &name) { window->grabWindow().save(QStringLiteral("%1/%2-%3.png").arg(out).arg(++shots, 3, 10, QLatin1Char('0')).arg(name)); }

    void run()
    {
        if (next >= steps.size()) {
            say(QStringLiteral("end"));
            QCoreApplication::exit(0);
            return;
        }
        const QJsonArray s = steps[next++].toArray();
        const QString kind = s[0].toString();
        int settle = 900; // (springs come to rest)
        say(QStringLiteral("%1 %2").arg(next).arg(QString::fromUtf8(QJsonDocument(s).toJson(QJsonDocument::Compact))));
        if (kind == QLatin1String("shot")) {
            grab(s[1].toString());
            settle = 50;
        } else if (kind == QLatin1String("wait")) {
            settle = s[1].toInt();
        } else if (kind == QLatin1String("size")) {
            window->resize(s[1].toInt(), s[2].toInt());
        } else if (kind == QLatin1String("window")) {
            const QString w = s[1].toString();
            if (w == QLatin1String("max")) window->showMaximized();
            else if (w == QLatin1String("min")) window->showMinimized();
            else if (w == QLatin1String("full")) window->showFullScreen();
            else window->showNormal();
            settle = 1500;
        } else if (kind == QLatin1String("js")) {
            QObject *root = engine->rootObjects().first();
            QQmlExpression e(qmlContext(root), root, s[1].toString());
            const QVariant v = e.evaluate();
            say(QStringLiteral("  = ") + v.toString());
            if (e.hasError())
                say(QStringLiteral("  js error: ") + e.error().toString());
        } else if (kind == QLatin1String("key")) {
            static const QHash<QString, Qt::Key> keys{{QStringLiteral("Escape"), Qt::Key_Escape}, {QStringLiteral("Tab"), Qt::Key_Tab},
                {QStringLiteral("Return"), Qt::Key_Return}, {QStringLiteral("Down"), Qt::Key_Down}, {QStringLiteral("Up"), Qt::Key_Up}, {QStringLiteral("Backspace"), Qt::Key_Backspace}};
            QTest::keyClick(window, keys.value(s[1].toString(), Qt::Key_unknown));
        } else if (kind == QLatin1String("type")) { // (into this window only)
            for (const QChar c : s[1].toString())
                QTest::keyClick(window, c.toLatin1());
        } else if (kind == QLatin1String("dump")) {
            QList<QQuickItem *> all;
            collect(window->contentItem(), all);
            for (QQuickItem *i : all)
                if (shown(i) && (!words(i).isEmpty() || !i->objectName().isEmpty())) {
                    const QRect r = i->mapRectToScene(QRectF(0, 0, i->width(), i->height())).toRect();
                    say(QStringLiteral("  [%1] #%2 \"%3\" %4,%5 %6x%7").arg(QString::fromLatin1(i->metaObject()->className()).section(QLatin1Char('_'), 0, 0),
                        i->objectName(), words(i)).arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height()));
                }
            settle = 50;
        } else {
            QQuickItem *i = find(s[1].toString());
            if (!i) {
                say(QStringLiteral("  NOT FOUND: ") + s[1].toString());
                settle = 50;
            } else if (kind == QLatin1String("click")) {
                QTest::mouseClick(window, Qt::LeftButton, {}, centre(i));
            } else if (kind == QLatin1String("rclick")) {
                QTest::mouseClick(window, Qt::RightButton, {}, centre(i));
            } else if (kind == QLatin1String("hover")) {
                QTest::mouseMove(window, centre(i));
                settle = 1600; // (a tooltip waits)
            } else if (kind == QLatin1String("press")) { // held: the pressed look
                const QPoint p = centre(i);
                QTest::mousePress(window, Qt::LeftButton, {}, p);
                QTimer::singleShot(400, window, [this] { grab(QStringLiteral("pressed")); });
                QTimer::singleShot(500, window, [this, p] { QTest::mouseRelease(window, Qt::LeftButton, {}, p); });
                settle = 1300;
            } else if (kind == QLatin1String("wheel")) {
                const QPointF p = centre(i);
                for (int n = 0; n < std::abs(s[2].toInt()); n++) {
                    QWheelEvent e(p, window->mapToGlobal(p), QPoint(), QPoint(0, s[2].toInt() > 0 ? -120 : 120), Qt::NoButton, {}, Qt::NoScrollPhase, false);
                    QCoreApplication::sendEvent(window, &e);
                }
            }
        }
        QTimer::singleShot(settle, window, [this] { run(); });
    }
};

} // namespace

void startTour(QQmlApplicationEngine &engine)
{
    QFile file(qEnvironmentVariable("LSW_TOUR"));
    if (!file.open(QIODevice::ReadOnly) || engine.rootObjects().isEmpty())
        return;
    auto *t = new Tour{&engine};
    t->window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    t->steps = QJsonDocument::fromJson(file.readAll()).array();
    t->out = qEnvironmentVariable("LSW_TOUR_OUT", QStringLiteral("."));
    QDir().mkpath(t->out);
    t->log.setFileName(t->out + QStringLiteral("/tour.log"));
    if (!t->log.open(QIODevice::WriteOnly | QIODevice::Truncate))
        qWarning("tour: no log");
    QTimer::singleShot(3000, t->window, [t] { t->run(); }); // (the first answers from lsw are in)
}
