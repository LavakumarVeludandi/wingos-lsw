# The helper inside Windows; needs MinGW-w64 (Fedora: mingw64-gcc-c++).
CXX = x86_64-w64-mingw32-g++
CXXFLAGS = -O2 -std=c++20 -Wall -Wextra -municode -static -mwindows -s
.DEFAULT_GOAL := all
lsw-bridge.exe: lsw-bridge.cpp
	$(CXX) $(filter-out -municode,$(CXXFLAGS)) -o $@ $< -lwtsapi32 -lpsapi -lshell32 -ladvapi32 -lole32 -luuid -lgdi32 -luser32 -lws2_32 -lshlwapi -liphlpapi -lbcrypt -ldwmapi
all: lsw-bridge.exe lsw-capture.exe
lsw-capture.exe: lsw-capture.cpp
	$(CXX) $(filter-out -municode,$(CXXFLAGS)) -o $@ $< -ldwmapi -ld3d11 -lruntimeobject
