#pragma once

namespace kol {
class Capture;
// Release a warm microphone when the desktop locks or goes to sleep.
void watchSession(Capture* audio);
} // namespace kol
