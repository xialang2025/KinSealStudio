//20261129-11 add: Draw only the cached static primitives. Firmware renders the live pointer.
#include "device_ellipse_raster.h"

/******************************************************************************
 * Function Name   : paintNativeMeterChartFace
 * Description     : Convert the default source circle, eight ticks and four labels to a device face.
 * Input Parameters: integer page position, output RGB32 image, diagnostic, fresh drawing mode
 * Return Value    : True after producing the whole independently rendered face.
 * Date            : 2026.11.29
 ******************************************************************************/
bool paintNativeMeterChartFace(const QPoint &pagePosition, QImage *image, QString *error,
                               bool createdDrawing) //20261129-11 add
{
    constexpr int size = 200;
    const SourceDocument *seed = nativeChartSeed(1);
    QImage face(size, size, QImage::Format_RGB32), mask;
    QString root, ellipse, group, child, label, colorField;
    QRectF bounds;
    QRect box;
    QPointF origin, offset;
    QPoint first, last, delta, anchor;
    QColor textColor;
    QPainter painter;
    int index, x, y;
    const auto number = [&](const QString &key) { return seed->value(key).toDouble(); };
    const auto color = [&](const QString &key) { return seed->value(key).value<QColor>(); };
    const auto sign = [](int value) { return (value > 0) - (value < 0); };

    if (!seed || !image || face.isNull())
    {
        return fail(error, QStringLiteral("仪表盘缺少有效的源图元或栅格缓冲区。"));
    }
    root = seed->objectPrefixes.first();
    ellipse = root + QStringLiteral("child[0].ellipse.");
    group = root + QStringLiteral("child[1].child");
    origin = nativeChartBaseline(1, *seed).geometry.topLeft();
    offset = QPointF(number(ellipse + QStringLiteral("pos.0")), number(ellipse + QStringLiteral("pos.1"))) - origin;
    bounds = QRectF(QPointF(number(ellipse + QStringLiteral("2")), number(ellipse + QStringLiteral("3"))),
                    QPointF(number(ellipse + QStringLiteral("4")), number(ellipse + QStringLiteral("5"))));
    face.fill(color(QStringLiteral("page.head.4")));
    // A face against the top or left inherits the ordinary unpainted page border.
    if (pagePosition.y() == 0)
    {
        std::fill_n(reinterpret_cast<QRgb *>(face.scanLine(0)), size, qRgb(0, 0, 0));
    }
    if (pagePosition.x() == 0)
    {
        for (y = 0; y < size; ++y)
        {
            reinterpret_cast<QRgb *>(face.scanLine(y))[0] = qRgb(0, 0, 0);
        }
    }
    if (!paintDeviceOpaqueEllipse(face, bounds.translated(offset), color(ellipse + QStringLiteral("11")),
                                  color(ellipse + QStringLiteral("0")), error))
    {
        return false;
    }
    if (!painter.begin(&face))
    {
        return fail(error, QStringLiteral("仪表盘底图栅格初始化失败。"));
    }
    painter.setRenderHint(QPainter::Antialiasing, false);
    // Children 2 through 9 are the four major and four intermediate marks.
    for (index = 2; index < 10; ++index)
    {
        child = SourceDocument::indexed(group, index) + QLatin1Char('.');
        offset = QPointF(number(child + QStringLiteral("stroke.3")),
                         number(child + QStringLiteral("stroke.4"))) - origin;
        first = (offset + QPointF(number(child + QStringLiteral("element[0].1")),
                                  number(child + QStringLiteral("element[0].2")))).toPoint();
        last = (offset + QPointF(number(child + QStringLiteral("element[1].1")),
                                 number(child + QStringLiteral("element[1].2")))).toPoint();
        if (!createdDrawing)
        {
            // The reopened native draw excludes the last pixel in increasing X (or Y for vertical lines).
            if (first.x() > last.x() || (first.x() == last.x() && first.y() > last.y()))
            {
                std::swap(first, last);
            }
            delta = last - first;
            last -= QPoint(sign(delta.x()), sign(delta.y()));
        }
        painter.setPen(QPen(color(child + QStringLiteral("stroke.2")), 1.0));
        painter.drawLine(first, last);
    }
    for (index = 0; index < 4; ++index)
    {
        child = SourceDocument::indexed(group + QStringLiteral("[0].child"), index) + QLatin1Char('.');
        label = seed->value(child + QStringLiteral("text.head.4")).toString();
        offset = QPointF(number(child + QStringLiteral("text.tail.10")),
                         number(child + QStringLiteral("text.tail.11"))) - origin;
        bounds = QRectF(number(child + QStringLiteral("text.head.0")),
                        number(child + QStringLiteral("text.head.1")),
                        number(child + QStringLiteral("text.head.2")),
                        number(child + QStringLiteral("text.head.3")));
        box = bounds.translated(offset).toRect();
        if (!nativeScaleLabelMask(label, &mask, seed->value(child + QStringLiteral("font.tail.1")).toInt()))
        {
            return fail(error, QStringLiteral("当前系统无法生成原厂仪表盘的 12 像素宋体数字。"));
        }
        // Native placement centers the monochrome Windows font cell in the rounded label rectangle.
        anchor = QPoint(box.x() + (box.width() - mask.width()) / 2,
                        box.y() + (box.height() - mask.height()) / 2);
        textColor = color(child + QStringLiteral("text.tail.0"));
        for (y = 0; y < mask.height(); ++y)
        {
            for (x = 0; x < mask.width(); ++x)
            {
                if (qRed(mask.pixel(x, y)) == 0)
                {
                    painter.fillRect(QRect(anchor + QPoint(x, y), QSize(1, 1)), textColor);
                }
            }
        }
    }
    painter.end();
    *image = face;
    clearError(error);
    return true;
}
