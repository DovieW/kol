#pragma once
#include <QtGlobal>

class QWindow;
namespace kol {
#ifdef Q_OS_MACOS
bool macPanelOnActiveSpace(QWindow* window);
void prepareMacLibrary();
void presentMacLibrary(QWindow* window);
#endif
class Capture;
// Release microphone capture when the desktop locks or goes to sleep.
void watchSession(Capture* audio);
} // namespace kol
