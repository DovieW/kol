#pragma once
#include <QStringList>

namespace kol {
inline const QStringList indicatorStyles{
    "studio", "wave",      "sine",   "dots",     "level",   "line",      "ribbon",
    "echo",   "fireflies", "scope",  "prism",    "pulse",   "waterfall", "radial",
    "stars",  "peaks",     "comets", "fountain", "ripples", "braid",     "needle"};
inline const QStringList overlayPositions{"topLeft",    "top",    "topRight",    "left", "right",
                                          "bottomLeft", "bottom", "bottomRight", "off"};
inline const QStringList overlayShapes{"capsule", "rounded",    "square", "squircle",
                                       "bevel",   "asymmetric", "ticket", "contour"};
inline const QStringList overlayStages{"Recording", "Stopping",     "Copying",   "Connecting",
                                       "Uploading", "Transcribing", "Receiving", "Cleaning",
                                       "Waiting",   "Copy",         "Inserting", "Cancelling"};
} // namespace kol
