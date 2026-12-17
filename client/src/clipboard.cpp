#include "clipboard.h"

#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QtEndian>

#include <freerdp/channels/cliprdr.h>
#include <winpr/clipboard.h>
#include <winpr/shell.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace
{
// Windows' standard clipboard formats.
constexpr quint32 cfUnicodeText = 13;
constexpr quint32 cfDib = 8;
// Nothing larger is taken from either side: a picture this size is
// already well past anything worth pasting.
constexpr qsizetype maxBytes = 256 * 1024 * 1024;
// The list of files has no fixed number: each side picks one and says it
// by name.
// How long Windows may go without reading dropped files before they count as
// copied: a question such as "Replace the file?" holds it up.
constexpr int quietMs = 10000;
constexpr quint32 ownFilesFormat = 0xC0F1;
char filesFormatName[] = "FileGroupDescriptorW";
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
        ++m_offers;
    }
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
    // The files Windows offered before are gone, whatever this list holds.
    const bool filesWork = cliprdr_file_context_notify_new_server_format_list(self->m_files) == CHANNEL_RC_OK
        && cliprdr_file_context_has_local_support(self->m_files);
    quint32 files = 0;
    bool text = false;
    bool image = false;
    for (UINT32 i = 0; i < list->numFormats; ++i) {
        text |= list->formats[i].formatId == cfUnicodeText;
        image |= list->formats[i].formatId == cfDib;
        if (filesWork && list->formats[i].formatName && std::strcmp(list->formats[i].formatName, filesFormatName) == 0) {
            files = list->formats[i].formatId;
        }
    }
    CLIPRDR_FORMAT_LIST_RESPONSE response = {};
    response.common.msgFlags = CB_RESPONSE_OK;
    const UINT rc = context->ClientFormatListResponse(context, &response);
    if (debugging()) {
        qInfo("clipboard: Windows offers text %d, picture %d, files %d", text, image, files != 0);
    }
    ++self->m_offers;
    QMetaObject::invokeMethod(
        self,
        [self, text, image, files] {
            // Something was copied in Windows: that is what it has now.
            self->m_dropped.clear();
            self->m_dropEnd.stop();
            self->m_offerText = text;
            self->m_offerImage = image;
            self->m_offerFiles = files;
            self->m_text.clear();
            self->m_image.clear();
            self->m_fileList.clear();
            self->m_requested = 0;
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
    if (!mayRead(self->m_given, self->m_offers, self->m_lastRead, now)) {
        qWarning("lsw-client: Windows asked for files that are no longer offered to it; refused");
        CLIPRDR_FILE_CONTENTS_RESPONSE response = {};
        response.common.msgFlags = CB_RESPONSE_FAIL;
        response.streamId = request->streamId;
        return context->ClientFileContentsResponse(context, &response);
    }
    self->m_lastRead = now;
    return self->m_fileContents(context, request);
}

UINT Clipboard::serverDataResponse(CliprdrClientContext *context, const CLIPRDR_FORMAT_DATA_RESPONSE *response)
{
    auto *self = ::self(context);
    QByteArray data;
    if ((response->common.msgFlags & CB_RESPONSE_OK) && response->requestedFormatData && response->common.dataLen <= maxBytes) {
        data = QByteArray(reinterpret_cast<const char *>(response->requestedFormatData), qsizetype(response->common.dataLen));
    }
    QMetaObject::invokeMethod(self, [self, data] { self->received(self->m_requested, data); }, Qt::QueuedConnection);
    return CHANNEL_RC_OK;
}

void Clipboard::fetchNext()
{
    quint32 format = 0;
    if (m_offerText && m_text.isNull()) {
        format = cfUnicodeText;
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
    CLIPRDR_FORMAT_DATA_REQUEST request = {};
    request.requestedFormatId = format;
    if (m_context->ClientFormatDataRequest(m_context, &request) != CHANNEL_RC_OK) {
        m_requested = 0;
    }
}

void Clipboard::received(quint32 format, const QByteArray &data)
{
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
    return urls;
}

// The connection is gone and the files with it: a paste would only fail.
void Clipboard::dropWindowsFiles()
{
    m_unanswered = 0;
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

void Clipboard::announce(bool afterDrop)
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    // Windows' own copy is not offered back to it, except that after a drop
    // something has to take the dropped files' place, if only nothing.
    const bool own = mime && mime->data(ownMark) == ownMarkValue();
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
    if (mime && mime->hasText()) {
        formats.append({cfUnicodeText, nullptr});
    }
    if (mime && mime->hasImage()) {
        formats.append({cfDib, nullptr});
    }
    (void)offer(formats);
}

bool Clipboard::mayRead(quint64 given, quint64 offered, qint64 lastRead, qint64 now)
{
    return given == offered || (lastRead > 0 && now - lastRead < quietMs);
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

bool Clipboard::offer(QList<CLIPRDR_FORMAT> formats)
{
    std::lock_guard lock(m_lock);
    if (!m_context || !m_ready) {
        return false;
    }
    CLIPRDR_FORMAT_LIST list = {};
    list.common.msgType = CB_FORMAT_LIST;
    list.numFormats = UINT32(formats.size());
    list.formats = formats.data();
    ++m_offers;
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
