#pragma once
#include "insertion.h"
#include <qt_windows.h>

namespace kol {
// Exercise refusal without changing the test desktop's privileges.
std::unique_ptr<DesktopInput> windowsInput(decltype(&SendInput) send);
} // namespace kol
