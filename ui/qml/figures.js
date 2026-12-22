// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// From two answers of `lsw ui live`, a few seconds apart, the figures lsw-ui draws: per machine,
// the processor (cores busy), memory (bytes), disk and network (bytes a second) over the last minutes,
// and this computer's memory and processor split between Windows and Linux.

var KEEP = 60 // points in a graph

function _push(list, value) {
    var out = (list || []).concat([value])
    return out.length > KEEP ? out.slice(out.length - KEEP) : out
}

// Windows' own count of its memory while it is fresh (true), else what Linux holds for its container.
function _ownMemory(m, now) {
    var u = m.usage || {}
    return u.memory !== undefined && u.time !== undefined && now - u.time < 60
}

// state: what advance() last returned, or null; live: the new answer. Returns the next state:
// { live, machines: { name: { cpu: [], memory: [], disk: [], network: [], now: {...} } }, host }
// host.memory and host.cpu: this computer's memory and processor in use, in %, over the last minutes.
function advance(state, live) {
    var before = state && state.live
    var dt = before ? live.time - before.time : 0
    var machines = {}
    var windowsCores = 0, windowsMemory = 0
    for (var name in live.machines) {
        var m = live.machines[name]
        var c1 = m.counters || {}, was = before && before.machines[name]
        var c0 = (was && was.counters) || {}
        var old = (state && state.machines[name]) || {}
        if (c1.memory !== undefined)
            windowsMemory += c1.memory
        // A machine that stopped, or started again, starts its graphs over.
        if (c1.cpu === undefined || c0.cpu === undefined || c1.started !== c0.started || dt <= 0) {
            machines[name] = c1.cpu === undefined ? { cpu: [], memory: [], disk: [], network: [], now: null }
                                                  : { cpu: old.cpu || [], memory: old.memory || [], disk: old.disk || [], network: old.network || [], now: old.now || null }
            continue
        }
        var now = {
            cores: Math.max(0, (c1.cpu - c0.cpu) / 1e6 / dt),
            ownMemory: _ownMemory(m, live.time),
            memory: _ownMemory(m, live.time) ? m.usage.memory * 1048576 : c1.memory,
            read: Math.max(0, (c1.read - c0.read) / dt), written: Math.max(0, (c1.written - c0.written) / dt),
            received: Math.max(0, (c1.received - c0.received) / dt), sent: Math.max(0, (c1.sent - c0.sent) / dt)
        }
        windowsCores += now.cores
        machines[name] = { cpu: _push(old.cpu, now.cores), memory: _push(old.memory, now.memory),
                           disk: _push(old.disk, now.read + now.written), network: _push(old.network, now.received + now.sent), now: now }
    }
    var h1 = live.host, h0 = before && before.host
    var used = h1.memTotal - h1.memAvailable
    var host = {
        memTotal: h1.memTotal, memWindows: Math.min(windowsMemory, used), memLinux: Math.max(0, used - windowsMemory), memFree: h1.memAvailable,
        cores: h1.cores, cpuWindows: 0, cpuLinux: 0
    }
    if (h0 && h1.cpuAll > h0.cpuAll) {
        var busy = (h1.cpuBusy - h0.cpuBusy) / (h1.cpuAll - h0.cpuAll) * 100
        host.cpuWindows = Math.min(busy, windowsCores / h1.cores * 100)
        host.cpuLinux = Math.max(0, busy - host.cpuWindows)
    }
    var old = (state && state.host) || {}
    host.memory = _push(old.memory, h1.memTotal > 0 ? used / h1.memTotal * 100 : 0)
    host.cpu = h0 && h1.cpuAll > h0.cpuAll ? _push(old.cpu, host.cpuWindows + host.cpuLinux) : (old.cpu || [])
    return { live: live, machines: machines, host: host }
}
