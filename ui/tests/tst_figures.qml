// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtTest
import "../qml/figures.js" as F

// figures.js: the graphs' points from two answers of `lsw ui live`.
TestCase {
    name: "Figures"

    function answer(time, counters, usage, host) {
        return { time: time, host: host || { memTotal: 1000, memAvailable: 400, cpuBusy: 0, cpuAll: 0, cores: 4 },
                 machines: { w: { counters: counters, usage: usage || {} }, off: { counters: {} } } }
    }
    readonly property var c0: ({ cpu: 0, memory: 300, read: 0, written: 0, received: 0, sent: 0, started: 7 })

    function test_ratesFromTwoAnswers() {
        let s = F.advance(null, answer(100, c0))
        compare(s.machines.w.cpu.length, 0, "one answer is no rate yet")
        s = F.advance(s, answer(102, { cpu: 3e6, memory: 300, read: 1000, written: 200, received: 50, sent: 10, started: 7 }))
        compare(s.machines.w.cpu, [1.5])
        compare(s.machines.w.disk, [600])
        compare(s.machines.w.network, [30])
        compare(s.machines.w.memory, [300])
        compare(s.machines.w.now.read, 500)
        compare(s.machines.off.cpu, [])
    }

    function test_windowsOwnMemoryWhileFresh() {
        let s = F.advance(null, answer(100, c0))
        s = F.advance(s, answer(102, Object.assign({}, c0, { cpu: 1e6 }), { memory: 2, time: 90 }))
        compare(s.machines.w.memory, [2 * 1048576])
        verify(s.machines.w.now.ownMemory)
        s = F.advance(s, answer(104, Object.assign({}, c0, { cpu: 2e6 }), { memory: 2, time: 10 }))
        compare(s.machines.w.memory[1], 300, "an old count of its own is not used")
        verify(!s.machines.w.now.ownMemory)
    }

    function test_aRestartStartsTheGraphsOver() {
        let s = F.advance(null, answer(100, c0))
        s = F.advance(s, answer(102, Object.assign({}, c0, { cpu: 2e6 })))
        s = F.advance(s, answer(104, Object.assign({}, c0, { cpu: 1, started: 8 })))
        compare(s.machines.w.cpu, [1], "kept until a rate can be had again")
        s = F.advance(s, answer(106, {}))
        compare(s.machines.w.cpu, [], "stopped: nothing")
        compare(s.machines.w.now, null)
    }

    function test_graphsKeepTheLastMinutes() {
        let s = F.advance(null, answer(0, c0))
        for (let i = 1; i <= F.KEEP + 5; i++)
            s = F.advance(s, answer(i, Object.assign({}, c0, { cpu: i * 1e6 })))
        compare(s.machines.w.cpu.length, F.KEEP)
    }

    function test_thisComputerSplitBetweenWindowsAndLinux() {
        let s = F.advance(null, answer(100, c0, {}, { memTotal: 1000, memAvailable: 400, cpuBusy: 100, cpuAll: 1000, cores: 4 }))
        s = F.advance(s, answer(102, Object.assign({}, c0, { cpu: 2e6 }), {}, { memTotal: 1000, memAvailable: 400, cpuBusy: 600, cpuAll: 2000, cores: 4 }))
        compare(s.host.memWindows, 300)
        compare(s.host.memLinux, 300)
        compare(s.host.memFree, 400)
        compare(s.host.memory, [60, 60], "memory in use over time, in %")
        compare(s.host.cpu, [50], "the processor once there are two answers")
        compare(s.host.cpuWindows, 25, "1 core of 4")
        compare(s.host.cpuLinux, 25, "50 % busy in all")
    }
}
