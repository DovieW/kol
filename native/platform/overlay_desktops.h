#pragma once
#include <QString>
#include <functional>

class QWindow;

namespace kol {
void followDesktops(QWindow* panel, std::function<void(QString)> report);
}
