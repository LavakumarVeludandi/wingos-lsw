#include "clipboard.h"
#include "bridgeproto.h"
#include "lanefiles.h"

#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QStringDecoder>
#include <QtEndian>

#include <freerdp/channels/cliprdr.h>
#include <freerdp/utils/cliprdr_utils.h>
#include <winpr/clipboard.h>
#include <winpr/shell.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace
{
// Windows' standard clipboard formats.
constexpr quint32 cfUnicodeText = 13;
constexpr quint32 cfDib = 8;
// Nothing larger is taken from either side: a picture this size is
// already well past anything worth pasting.
constexpr qsizetype maxBytes = 256 * 1024 * 1024;
// Formatted text past this is left out; the plain text still comes.
constexpr qsizetype maxFormattedBytes = 32 * 1024 * 1024;
// The list of files has no fixed number: each side picks one and says it
// by name.
// How long Windows may go without reading dropped files before they count as
// copied: a question such as "Replace the file?" holds it up.
constexpr int quietMs = 10000;
// How long a copy under way may go on once its files are no longer offered.
constexpr int finishMs = 15 * 60 * 1000;
// After this long without an answer to a question, none is expected.
constexpr int answerMs = 60000;
constexpr quint32 ownFilesFormat = 0xC0F1;
char filesFormatName[] = "FileGroupDescriptorW";
// Windows 11 (26200) leaves this one out in both directions whenever long
// format names are on, which files need. RTF gets through. Temporary folder,
// file flags, shared drives and the name's case make no difference.
constexpr quint32 ownHtmlFormat = 0xC0F2;
char htmlFormatName[] = "HTML Format";
constexpr quint32 ownRtfFormat = 0xC0F3;
char rtfFormatName[] = "Rich Text Format";
// Names the files for lsw-bridge (bridgeproto::copiedMark).
constexpr quint32 ownLentFormat = 0xC0F4;
// What Linux apps call RTF; the first is the usual one.
const QStringList rtfTypes{QStringLiteral("text/rtf"), QStringLiteral("application/rtf"), QStringLiteral("text/richtext")};
// On what this client puts on the desktop's clipboard, so it is not offered
// back to the Windows it came from. Another machine's client does take it.
const QString ownMark = QStringLiteral("application/x-lsw-clipboard");

QByteArray ownMarkValue()
{
    return QByteArray::number(QCoreApplication::applicationPid());
}

struct SystemClipboard
{
    wClipboard *clip = ClipboardCreate();
    ~SystemClipboard() { ClipboardDestroy(clip); }
    // data in one format, as another; empty when it cannot be turned into it.
    QByteArray convert(const char *from, const QByteArray &data, const char *to)
    {
        const UINT32 source = ClipboardRegisterFormat(clip, from);
        const UINT32 target = ClipboardRegisterFormat(clip, to);
        UINT32 size = 0;
        if (!source || !target || !ClipboardSetData(clip, source, data.constData(), UINT32(data.size()))) {
            return {};
        }
        void *out = ClipboardGetData(clip, target, &size);
        const QByteArray result = out ? QByteArray(static_cast<const char *>(out), qsizetype(size)) : QByteArray();
        std::free(out);
        return result;
    }
};

bool debugging()
{
    return qEnvironmentVariableIsSet("LSW_DEBUG");
}

QString fromWindowsText(const QByteArray &data)
{
    const auto *units = reinterpret_cast<const char16_t *>(data.constData());
    qsizetype n = data.size() / 2;
    for (qsizetype i = 0; i < n; ++i) {
        if (units[i] == 0) {
            n = i;
            break;
        }
    }
    QString text = QString::fromUtf16(units, n);
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    return text;
}

QByteArray toWindowsText(QString text)
{
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    text.replace(u'\n', QLatin1String("\r\n"));
    QByteArray out(reinterpret_cast<const char *>(text.utf16()), text.size() * 2);
    out.append(2, '\0');
    return out;
}

QByteArray rtfOf(const QMimeData *mime)
{
    for (const QString &type : rtfTypes) {
        if (mime && mime->hasFormat(type)) {
            return mime->data(type);
        }
    }
    return {};
}

// A device-independent bitmap as Windows keeps it on the clipboard is a
// BMP file without its first 14 bytes.
QImage fromDib(const QByteArray &dib)
{
    if (dib.size() < 40) {
        return {};
    }
    const auto *h = reinterpret_cast<const uchar *>(dib.constData());
    const quint32 headerSize = qFromLittleEndian<quint32>(h);
    const quint16 bitCount = qFromLittleEndian<quint16>(h + 14);
    const quint32 compression = qFromLittleEndian<quint32>(h + 16);
    const quint32 coloursUsed = qFromLittleEndian<quint32>(h + 32);
    quint32 masks = 0;
    if (headerSize == 40 && compression == 3) {
        masks = 12;
    } else if (headerSize == 40 && compression == 6) {
        masks = 16;
    }
    const quint32 palette = coloursUsed ? coloursUsed * 4 : (bitCount <= 8 ? (1u << bitCount) * 4 : 0);
    QByteArray file(14, '\0');
    file[0] = 'B';
    file[1] = 'M';
    qToLittleEndian<quint32>(quint32(14 + dib.size()), file.data() + 2);
    qToLittleEndian<quint32>(14 + headerSize + masks + palette, file.data() + 10);
    file.append(dib);
    return QImage::fromData(file, "BMP");
}

QByteArray toDib(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_ARGB32);
    const int w = image.width();
    const int h = image.height();
    QByteArray dib(40 + qsizetype(w) * h * 4, '\0');
    auto *p = reinterpret_cast<uchar *>(dib.data());
    qToLittleEndian<quint32>(40, p);
    qToLittleEndian<qint32>(w, p + 4);
    qToLittleEndian<qint32>(h, p + 8);
    qToLittleEndian<quint16>(1, p + 12);
    qToLittleEndian<quint16>(32, p + 14);
    qToLittleEndian<quint32>(quint32(w) * h * 4, p + 20);
    uchar *pixels = p + 40;
    for (int y = 0; y < h; ++y) {
        // Bottom-up rows; ARGB32 in memory is B, G, R, A, as Windows has it.
        std::memcpy(pixels + qsizetype(h - 1 - y) * w * 4, image.constScanLine(y), size_t(w) * 4);
    }
    return dib;
}
}

Clipboard::Clipboard(QObject *parent)
    : QObject(parent)
{
    m_worker.setMaxThreadCount(1);
    m_dropEnd.setInterval(1000);
    connect(&m_dropEnd, &QTimer::timeout, this, [this] {
        if (QDateTime::currentMSecsSinceEpoch() - std::max(m_pasted, m_lastRead.load()) >= quietMs) {
            finishDrop(false);
        }
    });
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        if (!m_settingOwn) {
            announce();
        }
    });
}

Clipboard::~Clipboard()
{
    endCopied();
    m_worker.waitForDone();
    if (m_files) {
        cliprdr_file_context_free(m_files);
    }
}

void Clipboard::attach(CliprdrClientContext *context)
{
    std::lock_guard lock(m_lock);
    if (!m_files) {
        m_files = cliprdr_file_context_new(this);
        if (!m_files || !cliprdr_file_context_set_locally_available(m_files, TRUE)) {
            qWarning("lsw-client: copy and paste is off: no folder for copied files could be made");
            return;
        }
    }
    // Takes context->custom for itself; self() finds the way back.
    if (!cliprdr_file_context_init(m_files, context)) {
        qWarning("lsw-client: copy and paste is off: the file clipboard did not start");
        return;
    }
    m_fileContents = context->ServerFileContentsRequest;
    context->ServerFileContentsRequest = serverFileContents;
    // The channel's own, and a context can come here more than once.
    if (context->ClientFileContentsRequest != clientFileContents) {
        m_askContents = context->ClientFileContentsRequest;
        context->ClientFileContentsRequest = clientFileContents;
    }
    // Locking keeps an older list of files readable next to the current one.
    // It is not among the capabilities sent, so Windows has no use for it.
    context->ServerLockClipboardData = [](CliprdrClientContext *, const CLIPRDR_LOCK_CLIPBOARD_DATA *) -> UINT { return CHANNEL_RC_OK; };
    context->ServerUnlockClipboardData = [](CliprdrClientContext *, const CLIPRDR_UNLOCK_CLIPBOARD_DATA *) -> UINT { return CHANNEL_RC_OK; };
    m_context = context;
    m_ready = false;
    context->MonitorReady = monitorReady;
    context->ServerCapabilities = serverCapabilities;
    context->ServerFormatList = serverFormatList;
    context->ServerFormatListResponse = serverFormatListResponse;
    context->ServerFormatDataRequest = serverDataRequest;
    context->ServerFormatDataResponse = serverDataResponse;
}

void Clipboard::detach(CliprdrClientContext *context)
{
    {
        std::lock_guard lock(m_lock);
        if (m_context != context) {
            return;
        }
        m_context = nullptr;
        m_ready = false;
        replaceOffer();
    }
    endCopied();
    {
        std::lock_guard lock(m_filesLock);
        cliprdr_file_context_uninit(m_files, context);
    }
    QMetaObject::invokeMethod(this, &Clipboard::dropWindowsFiles, Qt::QueuedConnection);
}

namespace
{
Clipboard *self(CliprdrClientContext *context)
{
    return static_cast<Clipboard *>(cliprdr_file_context_get_context(static_cast<CliprdrFileContext *>(context->custom)));
}
}

UINT Clipboard::monitorReady(CliprdrClientContext *context, const CLIPRDR_MONITOR_READY *)
{
    auto *self = ::self(context);
    CLIPRDR_GENERAL_CAPABILITY_SET general = {};
    general.capabilitySetType = CB_CAPSTYPE_GENERAL;
    general.capabilitySetLength = CB_CAPSTYPE_GENERAL_LEN;
    general.version = CB_CAPS_VERSION_2;
    general.generalFlags = CB_USE_LONG_FORMAT_NAMES | cliprdr_file_context_current_flags(self->m_files);
    CLIPRDR_CAPABILITIES caps = {};
    caps.cCapabilitiesSets = 1;
    caps.capabilitySets = reinterpret_cast<CLIPRDR_CAPABILITY_SET *>(&general);
    const UINT rc = context->ClientCapabilities(context, &caps);
    if (rc != CHANNEL_RC_OK) {
        return rc;
    }
    {
        std::lock_guard lock(self->m_lock);
        self->m_ready = true;
    }
    // Whatever the desktop's clipboard holds already can be pasted in
    // Windows straight away.
    QMetaObject::invokeMethod(self, [self] { self->announce(); }, Qt::QueuedConnection);
    return CHANNEL_RC_OK;
}

UINT Clipboard::serverCapabilities(CliprdrClientContext *context, const CLIPRDR_CAPABILITIES *caps)
{
    // What Windows can do with files, which decides what is asked of it.
    UINT32 flags = 0;
    const auto *at = reinterpret_cast<const BYTE *>(caps->capabilitySets);
    for (UINT32 i = 0; i < caps->cCapabilitiesSets; ++i) {
        const auto *set = reinterpret_cast<const CLIPRDR_CAPABILITY_SET *>(at);
        if (set->capabilitySetType == CB_CAPSTYPE_GENERAL) {
            flags = reinterpret_cast<const CLIPRDR_GENERAL_CAPABILITY_SET *>(set)->generalFlags;
        }
        at += set->capabilitySetLength;
    }
    (void)cliprdr_file_context_remote_set_flags(self(context)->m_files, flags);
    return CHANNEL_RC_OK;
}

UINT Clipboard::serverFormatList(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST *list)
{
    auto *self = ::self(context);
    // lsw-bridge's own copy of what was copied here: that stays what is offered.
    if (std::any_of(list->formats, list->formats + list->numFormats, [](const CLIPRDR_FORMAT &f) { return f.formatName && std::strcmp(f.formatName, bridgeproto::lentMark) == 0; })) {
        CLIPRDR_FORMAT_LIST_RESPONSE response = {};
        response.common.msgFlags = CB_RESPONSE_OK;
        return context->ClientFormatListResponse(context, &response);
    }
    // The files Windows offered before are gone, whatever this list holds.
    const quint32 epoch = self->endCopied();
    const bool filesWork = cliprdr_file_context_notify_new_server_format_list(self->m_files) == CHANNEL_RC_OK
        && cliprdr_file_context_has_local_support(self->m_files);
    quint32 files = 0;
    quint32 html = 0;
    quint32 rtf = 0;
    bool text = false;
    bool image = false;
    for (UINT32 i = 0; i < list->numFormats; ++i) {
        text |= list->formats[i].formatId == cfUnicodeText;
        image |= list->formats[i].formatId == cfDib;
        const char *name = list->formats[i].formatName;
        if (debugging()) {
            qInfo("clipboard: Windows has format %u %s", list->formats[i].formatId, name ? name : "");
        }
        if (!name) {
            continue;
        }
        if (filesWork && std::strcmp(name, filesFormatName) == 0) {
            files = list->formats[i].formatId;
        } else if (std::strcmp(name, htmlFormatName) == 0) {
            html = list->formats[i].formatId;
        } else if (std::strcmp(name, rtfFormatName) == 0) {
            rtf = list->formats[i].formatId;
        }
    }
    CLIPRDR_FORMAT_LIST_RESPONSE response = {};
    response.common.msgFlags = CB_RESPONSE_OK;
    const UINT rc = context->ClientFormatListResponse(context, &response);
    if (debugging()) {
        qInfo("clipboard: Windows offers text %d, html %d, rtf %d, picture %d, files %d", text, html != 0, rtf != 0, image, files != 0);
    }
    self->replaceOffer();
    QMetaObject::invokeMethod(
        self,
        [self, text, html, rtf, image, files, epoch] {
            // Something was copied in Windows: that is what it has now.
            self->m_dropped.clear();
            self->m_dropEnd.stop();
            self->m_offerText = text;
            self->m_offerImage = image;
            self->m_offerFiles = files;
            self->m_offerHtml = html;
            self->m_offerRtf = rtf;
            self->m_text.clear();
            self->m_html.clear();
            self->m_rtf.clear();
            self->m_image.clear();
            self->m_fileList.clear();
            self->m_fileListEpoch = epoch;
            if (self->m_requested && QDateTime::currentMSecsSinceEpoch() - self->m_requestedAt < answerMs) {
                // The answer still on its way is about the copy before this
                // one. Answers do not say what they are for, so asking now
                // would take each for the next.
                self->m_discard = true;
                return;
            }
            self->m_requested = 0;
            self->m_discard = false;
            self->fetchNext();
        },
        Qt::QueuedConnection);
    return rc;
}

UINT Clipboard::serverFormatListResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_LIST_RESPONSE *response)
{
    auto *self = ::self(context);
    const bool ok = response->common.msgFlags & CB_RESPONSE_OK;
    QMetaObject::invokeMethod(self, [self, ok] { self->offerAnswered(ok); }, Qt::QueuedConnection);
    return CHANNEL_RC_OK;
}

UINT Clipboard::serverDataRequest(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_REQUEST *request)
{
    auto *self = ::self(context);
    const quint32 format = request->requestedFormatId;
    QMetaObject::invokeMethod(self, [self, format] { self->answer(format); }, Qt::QueuedConnection);
    return CHANNEL_RC_OK;
}

UINT Clipboard::serverFileContents(CliprdrClientContext *context, const CLIPRDR_FILE_CONTENTS_REQUEST *request)
{
    auto *self = ::self(context);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!mayRead(self->m_given, self->m_offers, self->m_lastRead, self->m_replaced, now)) {
        qWarning("lsw-client: Windows asked for files that are no longer offered to it; refused");
        CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
        response.common.msgFlags = CB_RESPONSE_FAIL;
        response.streamId = request->streamId;
        return context->ClientFileContentsResponse(context, &response);
    }
    self->m_lastRead = now;
    return self->m_fileContents(context, request);
}

// FreeRDP's folder wants part of a file copied in Windows.
UINT Clipboard::clientFileContents(CliprdrClientContext *context, const CLIPRDR_FILE_CONTENTS_REQUEST *request)
{
    auto *self = ::self(context);
    std::shared_ptr<CopiedFiles> copied;
    CopiedFile file{};
    {
        std::lock_guard lock(self->m_copiedLock);
        if (self->m_copied && request->dwFlags == FILECONTENTS_RANGE && request->listIndex < quint32(self->m_copiedList.size())) {
            copied = self->m_copied;
            file = self->m_copiedList.at(request->listIndex);
        }
    }
    const auto answer = [self, context, request = *request](const QByteArray *data, bool ended) {
        if (!data && !ended) {
            (void)self->m_askContents(context, &request);  // As without a lane.
            return;
        }
        CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
        response.common.msgType = CB_FILECONTENTS_RESPONSE;
        response.common.msgFlags = data ? CB_RESPONSE_OK : CB_RESPONSE_FAIL;
        response.common.dataLen = data ? UINT32(data->size()) + 4 : 4;
        response.streamId = request.streamId;
        response.cbRequested = data ? UINT32(data->size()) : 0;
        response.requestedData = data ? reinterpret_cast<const BYTE *>(data->constData()) : nullptr;
        (void)context->ServerFileContentsResponse(context, &response);
    };
    const qint64 from = qint64(quint64(request->nPositionHigh) << 32 | request->nPositionLow);
    if (copied && !file.path.isEmpty() && copied->read(file.path, file.size, file.changed, from, request->cbRequested, answer)) {
        return CHANNEL_RC_OK;
    }
    return self->m_askContents(context, request);
}

// The number of what comes next.
quint32 Clipboard::endCopied()
{
    quint32 epoch = 0;
    std::shared_ptr<CopiedFiles> copied;
    {
        std::lock_guard lock(m_copiedLock);
        copied.swap(m_copied);
        m_copiedList.clear();
        epoch = ++m_copiedEpoch;
    }
    if (copied) {
        copied->end();
    }
    return epoch;
}

UINT Clipboard::serverDataResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_RESPONSE *response)
{
    auto *self = ::self(context);
    QByteArray data;
    if ((response->common.msgFlags & CB_RESPONSE_OK) && response->requestedFormatData && response->common.dataLen <= maxBytes) {
        data = QByteArray(reinterpret_cast<const char *>(response->requestedFormatData), qsizetype(response->common.dataLen));
    }
    QMetaObject::invokeMethod(self, [self, data] { self->received(data); }, Qt::QueuedConnection);
    return CHANNEL_RC_OK;
}

void Clipboard::fetchNext()
{
    quint32 format = 0;
    if (m_offerText && m_text.isNull()) {
        format = cfUnicodeText;
    } else if (m_offerHtml && m_html.isNull()) {
        format = m_offerHtml;
    } else if (m_offerRtf && m_rtf.isNull()) {
        format = m_offerRtf;
    } else if (m_offerImage && m_image.isNull()) {
        format = cfDib;
    } else if (m_offerFiles && m_fileList.isNull()) {
        format = m_offerFiles;
    }
    if (!format) {
        auto *mime = new QMimeData;
        if (const QList<QUrl> urls = windowsFiles(); !urls.isEmpty()) {
            mime->setUrls(urls);
            // What file managers look for to tell a copy from a cut.
            QByteArray copied("copy");
            for (const QUrl &url : urls) {
                copied += '\n' + url.toEncoded();
            }
            mime->setData(QStringLiteral("x-special/gnome-copied-files"), copied);
        }
        if (!m_text.isEmpty()) {
            mime->setText(fromWindowsText(m_text));
        }
        if (const QString html = fromWindowsHtml(m_html); !html.isEmpty()) {
            mime->setHtml(html);
        }
        m_ownHash = m_text.isEmpty() ? 0 : bridgeproto::textHash(m_text);
        if (!mime->hasHtml()) {
            useBridgeHtml(mime, m_ownHash);
        }
        // RTF is 7-bit text; Windows ends it with a zero.
        if (m_rtf.startsWith("{\\rtf")) {
            const qsizetype zero = m_rtf.indexOf('\0');
            const QByteArray rtf = zero < 0 ? m_rtf : m_rtf.first(zero);
            mime->setData(rtfTypes[0], rtf);
            mime->setData(rtfTypes[1], rtf);
        }
        if (!m_image.isEmpty()) {
            const QImage image = fromDib(m_image);
            if (!image.isNull()) {
                mime->setImageData(image);
            }
        }
        if (mime->formats().isEmpty()) {
            delete mime;
            return;
        }
        mime->setData(ownMark, ownMarkValue());
        m_settingOwn = true;
        QGuiApplication::clipboard()->setMimeData(mime);
        m_settingOwn = false;
        if (debugging()) {
            qInfo("clipboard: the desktop's clipboard now holds Windows' copy");
        }
        return;
    }
    std::lock_guard lock(m_lock);
    if (!m_context || !m_ready) {
        return;
    }
    m_requested = format;
    m_requestedAt = QDateTime::currentMSecsSinceEpoch();
    CLIPRDR_FORMAT_DATA_REQUEST request = {};
    request.requestedFormatId = format;
    if (m_context->ClientFormatDataRequest(m_context, &request) != CHANNEL_RC_OK) {
        m_requested = 0;
    }
}

void Clipboard::received(const QByteArray &data)
{
    const quint32 format = std::exchange(m_requested, 0);
    if (std::exchange(m_discard, false)) {
        fetchNext();
        return;
    }
    if (debugging()) {
        qInfo("clipboard: format %u, %lld bytes from Windows", format, qint64(data.size()));
    }
    // A format Windows could not give is marked done with an empty array,
    // which is not a null one.
    const QByteArray value = data.isNull() ? QByteArray("") : data;
    if (format == cfUnicodeText) {
        m_text = value;
    } else if (format == cfDib) {
        m_image = value;
    } else if (format && format == m_offerFiles) {
        m_fileList = value;
    } else if (format && format == m_offerHtml) {
        m_html = value.size() > maxFormattedBytes ? QByteArray("") : value;
    } else if (format && format == m_offerRtf) {
        m_rtf = value.size() > maxFormattedBytes ? QByteArray("") : value;
    } else {
        return;
    }
    fetchNext();
}

// The files Windows offers, where they can be read on this side.
QList<QUrl> Clipboard::windowsFiles()
{
    if (m_fileList.isEmpty()) {
        return {};
    }
    SystemClipboard system;
    QByteArray uris;
    {
        std::lock_guard lock(m_lock);
        // Windows names the files: FreeRDP refuses names that would lead
        // out of the folder it shows them in.
        if (!m_context || !cliprdr_file_context_update_server_data(m_files, system.clip, m_fileList.constData(), size_t(m_fileList.size()))) {
            qWarning("lsw-client: the files copied in Windows cannot be pasted here");
            return {};
        }
        uris = system.convert(filesFormatName, m_fileList, "text/uri-list");
    }
    // FreeRDP checks the names too; a path outside its folder would be one of
    // this computer's own files, so this is not left to it alone.
    const QString folder = QDir::cleanPath(QString::fromUtf8(ClipboardGetDelegate(system.clip)->basePath)) + u'/';
    QList<QUrl> urls;
    // The list comes with the zero that ends it.
    for (const QByteArray &line : uris.replace('\0', "").split('\n')) {
        const QByteArray uri = line.trimmed();
        if (const QUrl url = QUrl::fromEncoded(uri); !uri.isEmpty()) {
            if (!url.isLocalFile() || !QDir::cleanPath(url.toLocalFile()).startsWith(folder)) {
                qWarning("lsw-client: a file copied in Windows has a name that leads elsewhere; none are taken");
                return {};
            }
            urls.append(url);
        }
    }
    if (debugging()) {
        qInfo("clipboard: %lld files from Windows", qint64(urls.size()));
    }
    FILEDESCRIPTORW *files = nullptr;
    UINT32 count = 0;
    if (readCopied && cliprdr_parse_file_list(reinterpret_cast<const BYTE *>(m_fileList.constData()), UINT32(m_fileList.size()), &files, &count) == CHANNEL_RC_OK) {
        QList<CopiedFile> list;
        for (UINT32 i = 0; i < count; ++i) {
            const FILEDESCRIPTORW &f = files[i];
            const auto *name = reinterpret_cast<const char16_t *>(f.cFileName);
            // Without both there is no telling whether it is the same file.
            const bool known = (f.dwFlags & FD_FILESIZE) && (f.dwFlags & FD_WRITESTIME);
            list.append({known ? QString::fromUtf16(name, qsizetype(std::find(name, name + std::size(f.cFileName), u'\0') - name)) : QString(),
                         qint64(quint64(f.nFileSizeHigh) << 32 | f.nFileSizeLow),
                         quint64(f.ftLastWriteTime.dwHighDateTime) << 32 | f.ftLastWriteTime.dwLowDateTime});
        }
        const auto copied = std::make_shared<CopiedFiles>();
        std::shared_ptr<CopiedFiles> before;
        bool current = false;
        {
            std::lock_guard lock(m_copiedLock);
            // Not when something else was copied, or the connection ended, meanwhile.
            current = m_fileListEpoch == m_copiedEpoch;
            if (current) {
                before = std::exchange(m_copied, copied);
                m_copiedList = list;
            }
        }
        if (before) {
            before->end();
        }
        if (current) {
            readCopied(copied);
        }
    }
    std::free(files);
    return urls;
}

// The connection is gone and the files with it: a paste would only fail.
void Clipboard::dropWindowsFiles()
{
    m_unanswered = 0;
    m_requested = 0;
    m_discard = false;
    m_dropEnd.stop();
    m_dropped.clear();
    if (m_dropPending) {
        m_dropPending = false;
        Q_EMIT dropReady(false);
    }
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasUrls() && mime->data(ownMark) == ownMarkValue()) {
        m_settingOwn = true;
        QGuiApplication::clipboard()->clear();
        m_settingOwn = false;
    }
}

QByteArray Clipboard::localUriList(const QList<QUrl> &urls)
{
    QByteArray list;
    for (const QUrl &url : urls) {
        if (url.isLocalFile() && url.host().isEmpty()) {
            list += url.toEncoded(QUrl::FullyEncoded) + "\r\n";
        }
    }
    return list;
}

QByteArray Clipboard::toWindowsFiles(const QByteArray &uriList, quint32 flags)
{
    SystemClipboard system;
    const QByteArray files = system.convert("text/uri-list", uriList, filesFormatName);
    const UINT32 count = UINT32(size_t(files.size()) / sizeof(FILEDESCRIPTORW));
    if (!count) {
        return {};
    }
    BYTE *packed = nullptr;
    UINT32 size = 0;
    const UINT error = cliprdr_serialize_file_list_ex(flags, reinterpret_cast<const FILEDESCRIPTORW *>(files.constData()), count, &packed, &size);
    const QByteArray result = error ? QByteArray() : QByteArray(reinterpret_cast<const char *>(packed), qsizetype(size));
    std::free(packed);
    return result;
}

QMimeData *Clipboard::useBridgeHtml(QMimeData *mime, quint64 textHash)
{
    if (textHash == 0 || textHash != m_bridgeHash || m_bridgeHtml.isEmpty()
        || QDateTime::currentMSecsSinceEpoch() - m_bridgeAt > answerMs) {
        return nullptr;
    }
    const QString html = fromWindowsHtml(m_bridgeHtml);
    m_bridgeHtml.clear();
    m_bridgeHash = 0;
    if (html.isEmpty()) {
        return nullptr;
    }
    mime->setHtml(html);
    return mime;
}

void Clipboard::bridgeHtml(quint64 textHash, const QByteArray &windowsHtml)
{
    if (windowsHtml.size() > maxFormattedBytes) {
        return;
    }
    m_bridgeHtml = windowsHtml;
    m_bridgeHash = textHash;
    m_bridgeAt = QDateTime::currentMSecsSinceEpoch();
    // The copy may be on the desktop's clipboard already, without it.
    const QMimeData *current = QGuiApplication::clipboard()->mimeData();
    if (!current || m_ownHash != textHash || current->hasHtml() || !current->hasFormat(ownMark)
        || current->data(ownMark) != ownMarkValue()) {
        return;
    }
    auto *mime = new QMimeData;
    for (const QString &format : current->formats()) {
        mime->setData(format, current->data(format));
    }
    if (current->hasImage()) {
        mime->setImageData(current->imageData());
    }
    if (current->hasUrls()) {
        mime->setUrls(current->urls());
    }
    if (!useBridgeHtml(mime, textHash)) {
        delete mime;
        return;
    }
    m_settingOwn = true;
    QGuiApplication::clipboard()->setMimeData(mime);
    m_settingOwn = false;
    if (debugging()) {
        qInfo("clipboard: added lsw-bridge's HTML to Windows' copy");
    }
}

QByteArray Clipboard::toWindowsHtml(const QString &source)
{
    QByteArray html = source.toUtf8();
    html.replace('\0', "");
    if (html.trimmed().isEmpty()) {
        return {};
    }
    // A whole page keeps its head, where the styles are; the copied part is
    // what is in its body. Anything less gets a page around it.
    const QByteArray lower = html.toLower();
    qsizetype start = lower.indexOf("<body");
    start = start < 0 ? -1 : lower.indexOf('>', start) + 1;
    qsizetype end = lower.lastIndexOf("</body");
    if (start <= 0 || end < start) {
        const QByteArray before("<html><body>");
        start = before.size();
        end = start + html.size();
        html = before + html + "</body></html>";
    }
    const QByteArray startMark("<!--StartFragment-->");
    html.insert(end, "<!--EndFragment-->");
    html.insert(start, startMark);
    start += startMark.size();
    end += startMark.size();
    auto header = [](qsizetype a, qsizetype b, qsizetype c, qsizetype d) {
        return QString::asprintf("Version:0.9\r\nStartHTML:%010lld\r\nEndHTML:%010lld\r\nStartFragment:%010lld\r\nEndFragment:%010lld\r\n", qint64(a),
                                 qint64(b), qint64(c), qint64(d))
            .toLatin1();
    };
    const qsizetype at = header(0, 0, 0, 0).size();
    return header(at, at + html.size(), at + start, at + end) + html + '\0';
}

QString Clipboard::fromWindowsHtml(const QByteArray &data)
{
    // The numbers are the sender's: none is used before it is checked.
    auto between = [&data](const char *from, const char *to) -> QByteArray {
        auto number = [&data](const char *name) -> qsizetype {
            const qsizetype head = data.indexOf('<');
            const qsizetype at = data.indexOf(name);
            if (at < 0 || head < at) {
                return -1;
            }
            const qsizetype value = at + qsizetype(std::strlen(name));
            qsizetype stop = value;
            while (stop < head && data[stop] != '\r' && data[stop] != '\n') {
                ++stop;
            }
            bool ok = false;
            const qlonglong n = data.mid(value, stop - value).trimmed().toLongLong(&ok);
            return ok ? qsizetype(n) : -1;
        };
        const qsizetype a = number(from);
        const qsizetype b = number(to);
        return a > 0 && b > a && b <= data.size() ? data.mid(a, b - a) : QByteArray();
    };
    // The whole page, with its styles, or only the copied part when the app
    // gave no page.
    QByteArray html = between("StartHTML:", "EndHTML:");
    if (html.isEmpty()) {
        html = between("StartFragment:", "EndFragment:");
    }
    html.replace('\0', "");
    if (html.trimmed().isEmpty()) {
        return {};
    }
    // Windows' format is meant to be UTF-8 and does not say so; apps here
    // guess when nobody tells them. Some Windows programs (.NET Framework's
    // own clipboard) write their 8-bit code page instead.
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8(html);
    if (utf8.hasError()) {
        text = QString::fromLatin1(html);
    }
    return QStringLiteral("<meta http-equiv=\"content-type\" content=\"text/html; charset=utf-8\">") + text;
}

void Clipboard::announce(bool afterDrop)
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    // Windows' own copy is not offered back to it, except that after a drop
    // something has to take the dropped files' place, if only nothing.
    // The mark without its value is our copy just being replaced by a new one.
    const QByteArray mark = mime && mime->hasFormat(ownMark) ? mime->data(ownMark) : QByteArray("none");
    const bool own = mark.isEmpty() || mark == ownMarkValue();
    if (own && !afterDrop) {
        return;
    }
    if (!m_dropped.isEmpty()) {
        // Offered when the drop is done.
        return;
    }
    QList<CLIPRDR_FORMAT> formats;
    if (mime && !own && mime->hasUrls() && !localUriList(mime->urls()).isEmpty()) {
        formats.append({ownFilesFormat, filesFormatName});
    }
    if (mime && mime->hasHtml()) {
        formats.append({ownHtmlFormat, htmlFormatName});
        // Windows drops the format; lsw-bridge adds it to Windows' copy.
        if (mime->hasText()) {
            const QByteArray html = toWindowsHtml(mime->html());
            if (!html.isEmpty() && html.size() <= maxFormattedBytes) {
                Q_EMIT htmlForWindows(bridgeproto::textHash(toWindowsText(mime->text())), html);
            }
        }
    }
    if (mime && std::any_of(rtfTypes.begin(), rtfTypes.end(), [mime](const QString &type) { return mime->hasFormat(type); })) {
        formats.append({ownRtfFormat, rtfFormatName});
    }
    if (mime && mime->hasText()) {
        formats.append({cfUnicodeText, nullptr});
    }
    if (mime && mime->hasImage()) {
        formats.append({cfDib, nullptr});
    }
    if (debugging()) {
        qInfo("clipboard: the desktop has %s", qPrintable(mime ? mime->formats().join(u' ') : QString()));
    }
    std::shared_ptr<LentFiles> lent;
    QByteArray lentMark;
    if (lend && !formats.isEmpty() && std::all_of(formats.cbegin(), formats.cend(), [](const CLIPRDR_FORMAT &f) { return f.formatId == ownFilesFormat || f.formatId == cfUnicodeText; })
        && formats.first().formatId == ownFilesFormat) {
        LentFiles::Files files;
        for (const QUrl &url : mime->urls()) {
            if (url.isLocalFile() && url.host().isEmpty()) {
                const QString path = QDir::cleanPath(url.toLocalFile());
                files.append({QFileInfo(path).fileName(), path});
            }
        }
        lent = std::make_shared<LentFiles>(files);
        if (const quint32 number = lend(lent, mime->hasText() ? mime->text() : QString())) {
            lentMark = bridgeproto::copiedMark(number);
            formats.append({ownLentFormat, lentMark.data()});
        } else {
            lent->replaced();
            lent.reset();
        }
    }
    if (!offer(formats, lent) && lent) {
        lent->replaced();
    }
}

void Clipboard::laneReady()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasUrls()) {
        announce();
    }
}

bool Clipboard::mayRead(quint64 given, quint64 offered, qint64 lastRead, qint64 replaced, qint64 now)
{
    return given == offered || (lastRead > 0 && now - lastRead < quietMs && now - replaced < finishMs);
}

void Clipboard::replaceOffer()
{
    if (m_given == m_offers) {
        m_replaced = QDateTime::currentMSecsSinceEpoch();
    }
    ++m_offers;
    std::lock_guard lock(m_lentLock);
    if (m_lent) {
        m_lent->replaced();
        m_lent.reset();
    }
}

bool Clipboard::offerDrop(const QList<QUrl> &urls)
{
    if (localUriList(urls).isEmpty()) {
        return false;
    }
    m_dropEnd.stop();
    m_dropped = urls;
    m_dropPending = offer({{ownFilesFormat, filesFormatName}});
    if (!m_dropPending) {
        m_dropped.clear();
    }
    return m_dropPending;
}

void Clipboard::finishDrop(bool pasted)
{
    if (pasted) {
        m_pasted = QDateTime::currentMSecsSinceEpoch();
        m_dropEnd.start();
        return;
    }
    m_dropEnd.stop();
    if (!m_dropped.isEmpty()) {
        m_dropped.clear();
        m_lastRead = 0;
        announce(true);
    }
}

void Clipboard::offerAnswered(bool ok)
{
    m_unanswered = std::max(0, m_unanswered - 1);
    if (m_dropPending && !m_unanswered) {
        m_dropPending = false;
        Q_EMIT dropReady(ok && !m_dropped.isEmpty());
    }
}

bool Clipboard::offer(QList<CLIPRDR_FORMAT> formats, const std::shared_ptr<LentFiles> &lent)
{
    std::lock_guard lock(m_lock);
    if (!m_context || !m_ready) {
        return false;
    }
    CLIPRDR_FORMAT_LIST list = {};
    list.common.msgType = CB_FORMAT_LIST;
    list.numFormats = UINT32(formats.size());
    list.formats = formats.data();
    replaceOffer();
    {
        std::lock_guard lentLock(m_lentLock);
        m_lent = lent;
    }
    // What Windows had copied is replaced by this.
    (void)cliprdr_file_context_notify_new_client_format_list(m_files);
    if (debugging()) {
        qInfo("clipboard: offering Windows %lld formats, files %d", qint64(formats.size()), !formats.isEmpty() && formats.first().formatId == ownFilesFormat);
    }
    if (m_context->ClientFormatList(m_context, &list) != CHANNEL_RC_OK) {
        return false;
    }
    ++m_unanswered;
    return true;
}

// Windows asks which files were copied. Its later questions about what is
// in them are answered by the file context, for the files in this list only.
void Clipboard::answerFiles()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    const QByteArray uris = localUriList(!m_dropped.isEmpty() ? m_dropped : mime && mime->hasUrls() ? mime->urls() : QList<QUrl>());
    m_worker.start([this, uris, offer = m_offers.load()] {
        QByteArray list;
        if (!uris.isEmpty()) {
            std::lock_guard lock(m_filesLock);
            if (offer == m_offers) {
                // Reads so far were of other files, and give no right to these.
                m_lastRead = 0;
                if (cliprdr_file_context_update_client_data(m_files, uris.constData(), size_t(uris.size()))) {
                    m_given = offer;
                    list = toWindowsFiles(uris, cliprdr_file_context_remote_get_flags(m_files));
                }
            }
        }
        respond(offer == m_offers ? list : QByteArray());
    });
}

void Clipboard::answer(quint32 format)
{
    if (format == ownFilesFormat) {
        answerFiles();
        return;
    }
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    QByteArray data;
    if (mime && format == cfUnicodeText && mime->hasText()) {
        data = toWindowsText(mime->text());
    } else if (mime && format == ownHtmlFormat && mime->hasHtml()) {
        data = toWindowsHtml(mime->html());
    } else if (format == ownRtfFormat) {
        data = rtfOf(mime);
        if (!data.isEmpty() && !data.endsWith('\0')) {
            data.append('\0');
        }
    } else if (mime && format == cfDib && mime->hasImage()) {
        data = toDib(qvariant_cast<QImage>(mime->imageData()));
    }
    respond(data);
}

void Clipboard::respond(const QByteArray &data)
{
    std::lock_guard lock(m_lock);
    if (!m_context) {
        return;
    }
    CLIPRDR_FORMAT_DATA_RESPONSE response = {};
    response.common.msgType = CB_FORMAT_DATA_RESPONSE;
    response.common.msgFlags = data.isEmpty() || data.size() > maxBytes ? CB_RESPONSE_FAIL : CB_RESPONSE_OK;
    response.common.dataLen = response.common.msgFlags == CB_RESPONSE_OK ? UINT32(data.size()) : 0;
    response.requestedFormatData = reinterpret_cast<const BYTE *>(data.constData());
    (void)m_context->ClientFormatDataResponse(m_context, &response);
}
