#pragma once

#include "bridgeproto.h"

#include <QByteArray>
#include <QMutex>

#include <freerdp/freerdp.h>
#include <freerdp/svc.h>

class Client;

// The LSWBRG static channel to lsw-bridge inside Windows. One per client;
// load() adds it to each connection before it is made. Messages arrive on
// FreeRDP's thread and go to Client::bridgeMessage.
class Bridge
{
public:
    explicit Bridge(Client *client) : m_client(client) {}
    bool load(rdpContext *context);
    // From any thread; false while the channel is closed.
    bool send(quint8 type, const QByteArray &payload);
    bool open() const;

private:
    static BOOL VCAPITYPE entry(PCHANNEL_ENTRY_POINTS_EX points, PVOID initHandle);
    static VOID VCAPITYPE initEvent(LPVOID self, LPVOID initHandle, UINT event, LPVOID data, UINT length);
    static VOID VCAPITYPE openEvent(LPVOID self, DWORD openHandle, UINT event, LPVOID data, UINT32 length, UINT32 total, UINT32 flags);

    Client *m_client;
    mutable QMutex m_lock;
    CHANNEL_ENTRY_POINTS_FREERDP_EX m_points{};
    void *m_initHandle = nullptr;
    DWORD m_openHandle = 0;
    bool m_open = false;
    bridgeproto::Reader m_reader;
};
