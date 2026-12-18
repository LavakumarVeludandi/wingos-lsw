#include "bridge.h"
#include "client.h"

#include <freerdp/channels/channels.h>
#include <freerdp/svc.h>

#include <QMutexLocker>

#include <cstring>

bool Bridge::load(rdpContext *context)
{
    QMutexLocker lock(&m_lock);
    m_open = false;
    m_openHandle = 0;
    m_reader.reset();
    lock.unlock();
    const int rc = freerdp_channels_client_load_ex(context->channels, context->settings, entry, this);
    if (rc != CHANNEL_RC_OK) {
        qWarning("lsw-client: bridge channel: load returned %d", rc);
    }
    return rc == CHANNEL_RC_OK;
}

BOOL VCAPITYPE Bridge::entry(PCHANNEL_ENTRY_POINTS_EX points, PVOID initHandle)
{
    auto *ep = reinterpret_cast<CHANNEL_ENTRY_POINTS_FREERDP_EX *>(points);
    if (ep->cbSize < sizeof(CHANNEL_ENTRY_POINTS_FREERDP_EX) || ep->MagicNumber != FREERDP_CHANNEL_MAGIC_NUMBER) {
        return FALSE;
    }
    auto *self = static_cast<Bridge *>(ep->pExtendedData);
    {
        QMutexLocker lock(&self->m_lock);
        self->m_points = *ep;
        self->m_initHandle = initHandle;
    }
    CHANNEL_DEF def{};
    std::strncpy(def.name, bridgeproto::channelName, sizeof(def.name) - 1);
    def.options = CHANNEL_OPTION_INITIALIZED | CHANNEL_OPTION_ENCRYPT_RDP | CHANNEL_OPTION_COMPRESS_RDP;
    return self->m_points.pVirtualChannelInitEx(self, nullptr, initHandle, &def, 1, VIRTUAL_CHANNEL_VERSION_WIN2000, initEvent) == CHANNEL_RC_OK;
}

VOID VCAPITYPE Bridge::initEvent(LPVOID user, LPVOID initHandle, UINT event, LPVOID, UINT)
{
    auto *self = static_cast<Bridge *>(user);
    if (qEnvironmentVariableIsSet("LSW_DEBUG")) {
        qInfo("bridge: channel event %u", event);
    }
    QMutexLocker lock(&self->m_lock);
    if (event == CHANNEL_EVENT_CONNECTED) {
        DWORD handle = 0;
        char name[CHANNEL_NAME_LEN + 1] = {};
        std::strncpy(name, bridgeproto::channelName, CHANNEL_NAME_LEN);
        if (self->m_points.pVirtualChannelOpenEx(initHandle, &handle, name, openEvent) == CHANNEL_RC_OK) {
            self->m_openHandle = handle;
            self->m_open = true;
            self->m_reader.reset();
        } else {
            qWarning("lsw-client: the bridge channel would not open");
        }
    } else if (event == CHANNEL_EVENT_DISCONNECTED || event == CHANNEL_EVENT_TERMINATED) {
        if (self->m_open && event == CHANNEL_EVENT_DISCONNECTED) {
            (void)self->m_points.pVirtualChannelCloseEx(initHandle, self->m_openHandle);
        }
        self->m_open = false;
        self->m_openHandle = 0;
        if (event == CHANNEL_EVENT_TERMINATED) {
            self->m_initHandle = nullptr;
        }
    }
}

VOID VCAPITYPE Bridge::openEvent(LPVOID user, DWORD, UINT event, LPVOID data, UINT32 length, UINT32, UINT32)
{
    auto *self = static_cast<Bridge *>(user);
    if (event == CHANNEL_EVENT_WRITE_COMPLETE || event == CHANNEL_EVENT_WRITE_CANCELLED) {
        delete static_cast<QByteArray *>(data);
        return;
    }
    if (event != CHANNEL_EVENT_DATA_RECEIVED || !data || length == 0) {
        return;
    }
    QList<QPair<quint8, QByteArray>> frames;
    {
        QMutexLocker lock(&self->m_lock);
        if (!self->m_reader.add(QByteArray(static_cast<const char *>(data), qsizetype(length)), frames)) {
            qWarning("lsw-client: the bridge sent something that isn't a message; ignoring it from now on");
        }
    }
    for (const auto &f : frames) {
        Q_EMIT self->m_client->bridgeMessage(f.first, f.second);
    }
}

bool Bridge::open() const
{
    QMutexLocker lock(&m_lock);
    return m_open;
}

bool Bridge::send(quint8 type, const QByteArray &payload)
{
    QMutexLocker lock(&m_lock);
    if (!m_open || !m_initHandle) {
        return false;
    }
    auto *bytes = new QByteArray(bridgeproto::frame(type, payload));
    // FreeRDP keeps the pointer until it reports the write done or cancelled.
    if (m_points.pVirtualChannelWriteEx(m_initHandle, m_openHandle, bytes->data(), ULONG(bytes->size()), bytes) != CHANNEL_RC_OK) {
        delete bytes;
        return false;
    }
    return true;
}
