#include "icons.h"
#include <QFile>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>

namespace kol {
QImage iconImage(const QString& name, QColor color, int size) {
    static const QRegularExpression safeName(QStringLiteral("^[a-z0-9-]+$"));
    if (!safeName.match(name).hasMatch() || size <= 0 || size > 512)
        return {};
    QFile svg(":/glyphs/" + name + ".svg");
    if (!svg.open(QIODevice::ReadOnly))
        return {};
    auto data = svg.readAll();
    // Qt SVG has no inherited text color for a standalone document.
    data.replace("currentColor", color.name().toLatin1());
    data.replace("=\"1em\"", "=\"24\"");
    if (name == "play" || name == "square" || name == "pause")
        data.replace("fill=\"none\"", "fill=\"" + color.name().toLatin1() + "\"");
    QSvgRenderer renderer(data);
    if (!renderer.isValid())
        return {};
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setOpacity(color.alphaF());
    renderer.render(&painter);
    // Some brand SVGs use an implicit black fill, others have several
    // fixed colors. Preserve their alpha mask and use the label color.
    if (name.startsWith("brand-")) {
        painter.setOpacity(1);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(image.rect(), QColor(color.rgb()));
    }
    return image;
}
} // namespace kol
