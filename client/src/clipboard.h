#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QThreadPool>
#include <QUrl>

#include <freerdp/client/client_cliprdr_file.h>
#include <freerdp/client/cliprdr.h>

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
// copied here through the clipboard channel, those and no others.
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

    // On FreeRDP's channel threads.
    void attach(CliprdrClientContext *context);
    void detach(CliprdrClientContext *context);

private:
    static UINT monitorReady(CliprdrClientContext *context, const CLIPRDR_MONITOR_READY *ready);
    static UINT serverCapabilities(CliprdrClientContext *context, const CLIPRDR_CAPABILITIES *caps);
    static UINT serverFormatList(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST *list);
    static UINT serverFormatListResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST_RESPONSE *response);
    static UINT serverDataRequest(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_REQUEST *request);
    static UINT serverDataResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_RESPONSE *response);

    // On the GUI thread.
    void announce();
    void fetchNext();
    void received(quint32 format, const QByteArray &data);
    void answer(quint32 format);
    void answerFiles();
    void respond(const QByteArray &data);
    QList<QUrl> windowsFiles();
    void dropWindowsFiles();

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
    quint32 m_requested = 0;
    QByteArray m_text;
    QByteArray m_image;
    QByteArray m_fileList;
    bool m_settingOwn = false;
};
