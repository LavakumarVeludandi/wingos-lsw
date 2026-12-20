#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>

#include <freerdp/client/client_cliprdr_file.h>
#include <freerdp/client/cliprdr.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

// Copy and paste between Windows apps and the desktop: text, pictures and
// files, both ways. When Windows says it has something new on its clipboard
// the text, picture and list of files are fetched at once and put on the
// desktop's clipboard; when the desktop's clipboard changes, Windows is told
// which of them it can ask for, and gets them when it asks.
//
// What is in the files moves only when they are pasted. FreeRDP's file
// context does that part: files copied in Windows show up in a folder of
// their own (FUSE) that reads them from Windows, and Windows reads files
// copied here through the clipboard channel, those and no others. With a
// fast lane lsw-bridge puts its own copy of these in Windows' clipboard,
// read over that (lend).
class CopiedFiles;
class LentFiles;
class QMimeData;

class Clipboard : public QObject
{
    Q_OBJECT

public:
    explicit Clipboard(QObject *parent = nullptr);
    ~Clipboard() override;

    // Copied files as the list Windows takes for them ("FileGroupDescriptorW"),
    // folders with all they hold. Empty when there is nothing to give.
    static QByteArray toWindowsFiles(const QByteArray &uriList, quint32 flags);
    // The local files among what was copied, as text/uri-list.
    static QByteArray localUriList(const QList<QUrl> &urls);

    // Formatted text as Windows keeps it ("HTML Format": UTF-8 with the places
    // the page and the copied part of it start and end) and back. Empty when
    // what Windows sent is not that.
    static QByteArray toWindowsHtml(const QString &html);
    static QString fromWindowsHtml(const QByteArray &data);
    // HTML for a Windows copy, from lsw-bridge: added to the desktop's copy
    // whose text has `textHash`, whether it is made yet or not.
    void bridgeHtml(quint64 textHash, const QByteArray &windowsHtml);

    // Offers Windows these files in place of what the desktop's clipboard
    // holds, whatever happens to that meanwhile (a window getting the focus
    // is enough for it to be announced anew). dropReady follows once Windows
    // has taken note of them. False when there is nothing to offer.
    bool offerDrop(const QList<QUrl> &urls);
    // Whether a paste in Windows would still get those files.
    bool dropOffered() const { return !m_dropped.isEmpty() && !m_dropPending; }
    // The files were pasted, or will not be: once Windows has stopped
    // reading them, it is offered the desktop's clipboard again.
    void finishDrop(bool pasted);
    // Whether Windows may read the files it was last given: while they are
    // what is offered, and after that only to finish a copy it is in the
    // middle of, and not for ever. FreeRDP itself would let it read them
    // until the next files.
    static bool mayRead(quint64 given, quint64 offered, qint64 lastRead, qint64 replaced, qint64 now);

    // On FreeRDP's channel threads.
    void attach(CliprdrClientContext *context);
    void detach(CliprdrClientContext *context);

Q_SIGNALS:
    void dropReady(bool ok);
    // HTML for lsw-bridge to add to Windows' copy of the desktop's one.
    void htmlForWindows(quint64 textHash, const QByteArray &windowsHtml);

public:
    // Offers files copied here over the fast lane too, and returns the number
    // (bridgeproto::ClipFiles), or 0 when it can't. Files only, or with their names as text.
    std::function<quint32(const std::shared_ptr<LentFiles> &, const QString &text)> lend;
    // Has Windows connect for these over the fast lane.
    std::function<void(const std::shared_ptr<CopiedFiles> &)> readCopied;
    // The fast lane is there now: files copied before it was are offered again.
    void laneReady();

private:
    static UINT monitorReady(CliprdrClientContext *context, const CLIPRDR_MONITOR_READY *ready);
    static UINT serverCapabilities(CliprdrClientContext *context, const CLIPRDR_CAPABILITIES *caps);
    static UINT serverFormatList(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST *list);
    static UINT serverFormatListResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST_RESPONSE *response);
    static UINT serverDataRequest(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_REQUEST *request);
    static UINT serverFileContents(CliprdrClientContext *context, const CLIPRDR_FILE_CONTENTS_REQUEST *request);
    static UINT clientFileContents(CliprdrClientContext *context, const CLIPRDR_FILE_CONTENTS_REQUEST *request);
    static UINT serverDataResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_RESPONSE *response);

    // On the GUI thread.
    void announce(bool afterDrop = false);
    bool offer(QList<CLIPRDR_FORMAT> formats, const std::shared_ptr<LentFiles> &lent = {});
    void offerAnswered(bool ok);
    void replaceOffer();
    void fetchNext();
    void received(const QByteArray &data);
    void answer(quint32 format);
    void answerFiles();
    void respond(const QByteArray &data);
    QList<QUrl> windowsFiles();
    void dropWindowsFiles();
    quint32 endCopied();

    std::mutex m_lock;
    CliprdrClientContext *m_context = nullptr;
    // Made with the first connection and kept through reconnects.
    CliprdrFileContext *m_files = nullptr;
    // Held while the list of files offered to Windows is replaced.
    std::mutex m_filesLock;
    // Walks copied folders, which can take a while, off the GUI thread.
    QThreadPool m_worker;
    bool m_ready = false;

    // What Windows offered last, and what has arrived of it so far.
    bool m_offerText = false;
    bool m_offerImage = false;
    // Windows' own number for its list of files; 0 when it offers none.
    quint32 m_offerFiles = 0;
    // The same for formatted text, as a web page and as RTF.
    quint32 m_offerHtml = 0;
    quint32 m_offerRtf = 0;
    // The format Windows was asked for and has not answered yet, one at a
    // time; with m_discard its answer is about an older copy.
    quint32 m_requested = 0;
    qint64 m_requestedAt = 0;
    bool m_discard = false;
    QByteArray m_text;
    QByteArray m_html;
    QByteArray m_rtf;
    QByteArray m_image;
    QByteArray m_fileList;
    bool m_settingOwn = false;
    // lsw-bridge's HTML for a Windows copy (bridgeHtml), until it is used,
    // and the text hash of the copy last put on the desktop's clipboard.
    QByteArray m_bridgeHtml;
    quint64 m_bridgeHash = 0;
    qint64 m_bridgeAt = 0;
    quint64 m_ownHash = 0;
    QMimeData *useBridgeHtml(QMimeData *mime, quint64 textHash);
    // Files dropped on a window, offered instead of the clipboard's.
    QList<QUrl> m_dropped;
    bool m_dropPending = false;
    // Offers Windows has not answered yet; it answers each, in order.
    int m_unanswered = 0;
    QTimer m_dropEnd;
    qint64 m_pasted = 0;
    // FreeRDP's own answer to Windows reading a file, and when it last did.
    pcCliprdrServerFileContentsRequest m_fileContents = nullptr;
    std::atomic<qint64> m_lastRead = 0;
    // Counts offers: a list of files still being made for an earlier one is
    // thrown away.
    std::atomic<quint64> m_offers = 0;
    // The offer whose files Windows was given.
    std::atomic<quint64> m_given = 0;
    // When the files Windows was given stopped being what is offered.
    std::atomic<qint64> m_replaced = 0;
    // What is offered over the fast lane, until something else is.
    std::mutex m_lentLock;
    std::shared_ptr<LentFiles> m_lent;
    // The files copied in Windows, for FreeRDP's folder of them: its questions
    // are answered over the fast lane where that can be (clientFileContents).
    struct CopiedFile {
        QString path;
        qint64 size;
        quint64 changed;
    };
    std::mutex m_copiedLock;
    std::shared_ptr<CopiedFiles> m_copied;
    QList<CopiedFile> m_copiedList;
    quint32 m_copiedEpoch = 0;  // One more with each end: a list from before it isn't read.
    quint32 m_fileListEpoch = 0;  // That of m_fileList; the window's thread only.
    pcCliprdrClientFileContentsRequest m_askContents = nullptr;
};
