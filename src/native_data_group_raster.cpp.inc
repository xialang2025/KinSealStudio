//20261129-31 add: Render the reopened V122 data-group backdrop from its saved primitives.

#include <QtEndian>

enum class NativePlotKind //20261201-1 add
{
    DataGroup,
    HistoryTrend,
    Trend,
    XyCurve
};

/******************************************************************************
 * Function Name   : paintNativePlotFrame
 * Description     : Rasterize the saved V122 chart axes and labels into RGB565.
 * Input Parameters: complete V122 source, frame destination, layout family, diagnostic
 * Return Value    : True after writing the verified 241 by 161 pixel frame.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool paintNativePlotFrame(const QByteArray &source, QByteArray *pixels, NativePlotKind kind,
                                 QString *error) //20261201-1 change
{
    constexpr int width = 241;
    constexpr int height = 161;
    const bool history = kind == NativePlotKind::HistoryTrend;
    const bool numericCurve = kind == NativePlotKind::Trend || kind == NativePlotKind::XyCurve;
    const QRect bounds(0, 0, width, height);
    SourceDocument document(source);
    HmiProject project;
    HmiConfigurationNode collection;
    HmiObject object;
    QString prefix, child, name, caption;
    QColor color, borderColor;
    QImage mask;
    QPointF start, end, sourceOrigin;
    QPoint first, last, labelOrigin, point;
    QRect clip;
    QRectF label;
    QByteArray raw(width * height * 2, char(0));
    int index, type, count, pen, step, x, y, labelRight;
    bool borderRectangle, partialRectangle;

    const auto field = [&](const char *suffix) {
        return document.value(child + QLatin1String(suffix));
    };
    const auto local = [&](const char *xField, const char *yField) {
        return QPointF(field(xField).toDouble(), field(yField).toDouble());
    };
    const auto inFrame = [&](const QPointF &position) {
        return position.x() >= 0 && position.x() <= width - 1 &&
               position.y() >= 0 && position.y() <= height - 1;
    };
    // Qt4 cosmetic paths resolve fractional coordinates on a 1/64 pixel grid.
    const auto rasterPoint = [](const QPointF &position) {
        return QPoint(int(std::floor((position.x() * 64.0 + 31.0) / 64.0)),
                      int(std::floor((position.y() * 64.0 + 31.0) / 64.0)));
    };
    const auto putPixel = [&](int column, int row, u16 value) {
        qToLittleEndian<u16>(value, raw.data() + 2 * (row * width + column));
    };
    const auto rgb565 = [](const QColor &value) {
        return u16(((value.red() >> 3) << 11) | ((value.green() >> 2) << 5) | (value.blue() >> 3));
    };

    if (!pixels || !document.parse() || document.objectPrefixes.size() != 1) {
        return fail(error, QStringLiteral("采样图底图需要结构完整的单对象原厂工程。"));
    }
    prefix = document.objectPrefixes.first();
    if (history) {
        if (!readNativeHistoryCollection(document, &collection, error)) {
            return false;
        }
        project.languages = {document.value(QStringLiteral("system.164[0]")).toString()};
        project.configurationNodes.append(collection);
        if (!sourceNativeHistoryTrend(document, prefix, 0, project, &object, error)) {
            return false;
        }
        // The original background is visible on the terminal row and column of the control frame.
        for (y = 0; y < height; ++y) {
            putPixel(width - 1, y, 0xc6ff);
        }
        for (x = 0; x < width - 1; ++x) {
            putPixel(x, height - 1, 0xc6ff);
        }
    } else if (kind == NativePlotKind::Trend) {
        if (!sourceNativeTrend(document, prefix, 0, &object, error)) {
            return false;
        }
    } else if (kind == NativePlotKind::XyCurve) {
        if (!sourceNativeXyCurve(document, prefix, 0, &object, error)) {
            return false;
        }
    } else if (!sourceDataGroupControl(document, prefix, 0, &object, error)) {
        return false;
    }
    count = document.value(prefix + QStringLiteral("children.count")).toInt();
    if (count != (history ? 45 : 57) || (kind == NativePlotKind::DataGroup && object.dataGroup.rangeSource != 0)) {
        return fail(error, QStringLiteral("数据群组底图当前使用已验证的常量量程重开场景。"));
    }
    sourceOrigin = QPointF(object.geometry.topLeft()) + object.subpixelOffset;
    for (index = 0; index < count; ++index) {
        child = SourceDocument::indexed(prefix + QStringLiteral("child"), index) + QLatin1Char('.');
        type = field("type").toInt();
        if (index == count - 1 && type == 0x10013 && field("stroke.6").toString() == QStringLiteral("PenLine0")) {
            continue; // The editor's demonstration curve is replaced by the firmware's live trace.
        }
        if (index < 2 && type == 0x1000f) {
            start = local("rectangle.0", "rectangle.1") + (local("rectangle.9", "rectangle.10") - sourceOrigin);
            end = local("rectangle.2", "rectangle.3") + (local("rectangle.9", "rectangle.10") - sourceOrigin);
            if ((!history && !numericCurve && local("rectangle.9", "rectangle.10") != sourceOrigin) ||
                !inFrame(start) || !inFrame(end) ||
                start.x() >= end.x() || start.y() >= end.y()) {
                return fail(error, QStringLiteral("数据群组背景矩形与设备帧的原点或边界不符。"));
            }
            first = rasterPoint(start);
            last = rasterPoint(end);
            color = field("rectangle.6").value<QColor>();
            borderRectangle = numericCurve || (history ? index == 1 : index == 0);
            borderColor = numericCurve ? field("rectangle.4").value<QColor>() : QColor(Qt::black);
            if (numericCurve && borderColor != (index == 0 ? QColor(Qt::black) : QColor(192, 192, 192))) {
                return fail(error, QStringLiteral("曲线绘图区的边线颜色与原厂底图不一致。"));
            }
            partialRectangle = history && index == 0;
            if (partialRectangle) {
                last -= QPoint(1, 1);
            }
            for (y = first.y(); y <= last.y(); ++y) {
                for (x = first.x(); x <= last.x(); ++x) {
                    const bool border = borderRectangle &&
                        (x == first.x() || x == last.x() || y == first.y() || y == last.y());
                    putPixel(x, y, rgb565(border ? borderColor : color));
                }
            }
            continue;
        }
        if (type == 0x10011) {
            name = field("stroke.6").toString();
            color = field("stroke.2").value<QColor>();
            pen = field("stroke.7").toInt();
            start = local("element[0].1", "element[0].2") + (local("stroke.3", "stroke.4") - sourceOrigin);
            end = local("element[1].1", "element[1].2") + (local("stroke.3", "stroke.4") - sourceOrigin);
            if ((!history && !numericCurve && local("stroke.3", "stroke.4") != sourceOrigin) ||
                field("path.count").toInt() != 2 ||
                field("stroke.1").toInt() != 0 || !inFrame(start) || !inFrame(end) ||
                (start.x() != end.x() && start.y() != end.y()) ||
                (color == QColor(Qt::black) ? (pen != 1 || !name.contains(QStringLiteral("Scale"))) :
                 (color != QColor(Qt::darkGreen) || (pen != 1 && pen != 3) || !name.contains(QStringLiteral("Line"))))) {
                return fail(error, QStringLiteral("数据群组的坐标轴线型或子图元坐标超出已验证范围。"));
            }
            first = rasterPoint(start);
            last = rasterPoint(end);
            step = pen == 3 ? 3 : 1;
            if (first.x() == last.x()) {
                // Reopened vertical paths exclude the terminal pixel. Dots retain their original phase.
                for (y = first.y(); y < last.y(); y += step) {
                    putPixel(first.x(), y, rgb565(color));
                }
            } else {
                // History and trend include the horizontal endpoint only for dotted lines.
                if (history || kind == NativePlotKind::Trend ? pen == 3 : color != QColor(Qt::black)) {
                    ++last.rx();
                }
                for (x = first.x(); x < last.x(); x += step) {
                    putPixel(x, first.y(), rgb565(color));
                }
            }
            continue;
        }
        if (history && type == 0x10016 &&
            (index == 3 || index == 6 || index == 9 || index == 12 || index == 14)) {
            continue; // The firmware draws X labels from the clock and configured history window.
        }
        if (type != 0x10016 || field("font.family").toString() != QStringLiteral("宋体") ||
            field("font.tail.1").toInt() != 16 || field("text.tail.3").toInt() != 5 ||
            field("text.tail.0").value<QColor>() != QColor(Qt::black) ||
            (!history && !numericCurve && local("text.tail.10", "text.tail.11") != sourceOrigin)) {
            return fail(error, QStringLiteral("数据群组刻度标注需要原厂 16 像素宋体及默认字形布局。"));
        }
        label = QRectF(local("text.head.0", "text.head.1") + (local("text.tail.10", "text.tail.11") - sourceOrigin),
                       QSizeF(field("text.head.2").toDouble(), field("text.head.3").toDouble()));
        if (!label.isValid() || !inFrame(label.topLeft()) || !inFrame(label.bottomRight())) {
            return fail(error, QStringLiteral("数据群组刻度标注框超出控件底图。"));
        }
        caption = field("text.head.4").toString();
        if (caption.isEmpty() || caption.size() > 16 || !nativeScaleLabelMask(caption, &mask)) {
            return fail(error, QStringLiteral("当前系统无法生成数据群组的原厂刻度字形。"));
        }
        // Layout rounds the source box origin, then clips the centered full-sized glyph to its truncated height.
        labelRight = qRound(label.right());
        if (kind == NativePlotKind::XyCurve) {
            // The XY label bounds include a partially covered column at the right edge.
            labelRight = int(std::ceil(label.right()));
        }
        clip = QRect(qRound(label.x()), qRound(label.y()), labelRight - qRound(label.x()), int(label.height()));
        labelOrigin = QPoint(qRound(label.center().x() - mask.width() / 2.0),
                             clip.y() + clip.height() / 2 - mask.height() / 2);
        if (!bounds.contains(clip)) {
            return fail(error, QStringLiteral("数据群组刻度标注裁剪区超出控件底图。"));
        }
        for (y = 0; y < mask.height(); ++y) {
            for (x = 0; x < mask.width(); ++x) {
                point = labelOrigin + QPoint(x, y);
                if (clip.contains(point) && qRed(mask.pixel(x, y)) == 0) {
                    putPixel(point.x(), point.y(), 0);
                }
            }
        }
    }
    *pixels = std::move(raw);
    return true;
}

/******************************************************************************
 * Function Name   : paintNativeDataGroupFrame
 * Description     : Rasterize the original data-group axes and scale labels.
 * Input Parameters: original source bytes, frame destination, diagnostic
 * Return Value    : True with one RGB565 frame.
 * Date            : 2026.11.30
 ******************************************************************************/
bool paintNativeDataGroupFrame(const QByteArray &source, QByteArray *pixels,
                              QString *error) //20261130-6 change
{
    return paintNativePlotFrame(source, pixels, NativePlotKind::DataGroup, error);
}

/******************************************************************************
 * Function Name   : paintNativeHistoryTrendFrame
 * Description     : Rasterize the history plot with static Y labels and firmware-owned X labels.
 * Input Parameters: original source bytes, frame destination, diagnostic
 * Return Value    : True with one RGB565 frame.
 * Date            : 2026.11.30
 ******************************************************************************/
bool paintNativeHistoryTrendFrame(const QByteArray &source, QByteArray *pixels,
                                  QString *error) //20261130-6 add
{
    return paintNativePlotFrame(source, pixels, NativePlotKind::HistoryTrend, error);
}

/******************************************************************************
 * Function Name   : paintNativeNumericCurveFrame
 * Description     : Rasterize the static numerical labels and backdrop of a trend or XY control.
 * Input Parameters: V122 source bytes, frame destination, whether the X axis is numerical, diagnostic
 * Return Value    : True after constructing one 241x161 frame from the native scene.
 * Date            : 2026.12.01
 ******************************************************************************/
bool paintNativeNumericCurveFrame(const QByteArray &source, QByteArray *pixels,
                                   bool xy, QString *error) //20261201-1 add
{
    return paintNativePlotFrame(source, pixels, xy ? NativePlotKind::XyCurve : NativePlotKind::Trend, error);
}
