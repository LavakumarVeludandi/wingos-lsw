#pragma once

class DesktopWindow;
class Rail;
class Client;

// For the automated lsw test (the release checks under
// Hardening): driven by environment variables, it types into and clicks
// the first app window through the same input path a person's keyboard
// and mouse take, and saves each window's pixels as Windows sent them.
//
//   LSW_TEST_TYPE   text to type once the first window has drawn;
//                          <ctrl+v> is a chord, <wait> half a second
//   LSW_TEST_TITLE  required with LSW_TEST_TYPE: only a window whose
//                   title contains this is typed into
//   LSW_TEST_CLICK  x,y in the window to click before typing
//   LSW_TEST_DUMP   folder for <window id>.png, written after typing
//   LSW_TEST_QUIT   seconds after typing to end the session
void startSelfTest(Rail *rail, Client *client);
// LSW_TEST_DROP: that file dropped in the middle of the whole desktop, LSW_TEST_DROP_AFTER ms from now.
// LSW_TEST_COPY: that file copied here then; in app windows once the one with LSW_TEST_TITLE shows.
// LSW_TEST_FRAMES: a folder for every picture a window here is given, as <microseconds>-<window>-<how>.bmp.
#include <QtGlobal>
class QPaintDevice;
void testFrame(QPaintDevice *shown, quint32 window, const char *how);
void startDesktopSelfTest(DesktopWindow *window);
