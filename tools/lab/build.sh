#!/bin/bash
# Client into ~/.cache/lsw-lab/build, helper (and lsw-capture.exe) into ~/.cache/lsw-lab/share/.
R=$(realpath "$(dirname "$0")/../.."); C=~/.cache/lsw-lab; mkdir -p $C/build $C/bridge $C/share
podman run --rm --memory 6g --memory-swap 6g --cpus 4 --security-opt label=disable -v $R:/src:ro -v $C/build:/build lsw-desk3 sh -c 'cmake -G Ninja -S /src/client -B /build -DCMAKE_BUILD_TYPE=RelWithDebInfo >/build/cmake.log 2>&1 || tail -20 /build/cmake.log; ninja -j4 -C /build 2>&1 | grep -E "error|warning: |FAILED"; cd /build && QT_QPA_PLATFORM=offscreen ctest 2>&1 | tail -2'
cp $R/bridge/lsw-bridge.cpp $R/bridge/lsw-capture.cpp $R/bridge/Makefile $C/bridge/
podman run --rm --memory 1g --security-opt label=disable -v $C/bridge:/b -w /b lsw-mingw make -B 2>&1 | grep -iE "error|warning"
cp $C/bridge/lsw-bridge.exe $C/bridge/lsw-capture.exe $C/share/
