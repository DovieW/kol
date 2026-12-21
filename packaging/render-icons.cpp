// Build-time only. Render the same vector artwork for the PE, macOS bundle and Chrome.
#include <QBuffer>
#include <QDataStream>
#include <QDir>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

int main(int argc, char** argv) {
    const bool chrome = argc == 4 && QByteArray(argv[3]) == "--chrome";
    if (argc != 3 && !chrome)
        return 1;
    QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));
    QDir output(QString::fromLocal8Bit(argv[2]));
    if (!svg.isValid() || !output.mkpath(chrome ? "." : "Kol.iconset"))
        return 2;
    auto render = [&](int size) {
        QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter painter(&img);
        svg.render(&painter);
        painter.end();
        return img;
    };
    if (chrome) {
        for (int size : {16, 32, 48, 128})
            if (!render(size).save(output.filePath(QString("kol-%1.png").arg(size)), "PNG"))
                return 3;
        return 0;
    }
    for (int base : {16, 32, 128, 256, 512}) {
        for (int scale : {1, 2}) {
            const QString name =
                QString("Kol.iconset/icon_%1x%1%2.png").arg(base).arg(scale == 2 ? "@2x" : "");
            if (!render(base * scale).save(output.filePath(name), "PNG"))
                return 3;
        }
    }
    // ICO accepts multiple PNG images; 256 is encoded as zero in the directory.
    QFile file(output.filePath("kol.ico"));
    if (!file.open(QFile::WriteOnly))
        return 4;
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    const QList<int> sizes = {16, 24, 32, 48, 64, 128, 256};
    out << quint16(0) << quint16(1) << quint16(sizes.size());
    quint32 offset = 6 + 16 * sizes.size();
    QByteArray images;
    for (int size : sizes) {
        QBuffer png;
        if (!png.open(QIODevice::WriteOnly) || !render(size).save(&png, "PNG"))
            return 5;
        out << quint8(size) << quint8(size) << quint16(0) << quint16(1) << quint16(32)
            << quint32(png.size()) << offset;
        images.append(png.data());
        offset += png.size();
    }
    return out.status() == QDataStream::Ok && file.write(images) == images.size() && file.flush() ? 0 : 6;
}
