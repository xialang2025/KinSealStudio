#include "device_ellipse_raster.h"
#include "device_polygon_raster.h"
#include <QImage>
#include <QPainter>
#include <QPainterPathStroker>

#include <algorithm>
#include <cmath>

namespace
{
using u8 = unsigned char; //20261129-11 add

//20261114-2 add: These private statistics and budgets describe geometry only, not compiler acceptance.
struct EllipseFlattenStats
{
    qint64 inputElements = 0;
    qint64 generatedElements = 0;
    qint64 extentX = 0;
    qint64 extentY = 0;
    qint64 adaptation = 0;
    qint64 cubicThreshold = 0;
    qint64 thirdThreshold = 0;
    QVector<qint64> depths;
};

constexpr qint64 kMaxInputElements = 512;
constexpr qint64 kMaxOutputElements = 4096;
constexpr qint64 kMaxDepth = 8;

struct Point
{
    qint64 x;
    qint64 y;
};

struct Cubic
{
    Point a;
    Point b;
    Point c;
    Point d;
};

/******************************************************************************
 * Function Name   : refuse
 * Description     : Preserve caller outputs while returning an explicit diagnostic.
 * Input Parameters: error, message
 * Return Value    : False.
 * Date            : 2026.11.14
 ******************************************************************************/
bool refuse(QString *error, const QString &message) //20261114-2 add
{
    if (error)
    {
        *error = message;
    }
    return false;
}

/******************************************************************************
 * Function Name   : magnitude
 * Description     : Compute a signed magnitude after the bounded coordinate guard.
 * Input Parameters: value, whose magnitude is below 2^30 in this candidate
 * Return Value    : Nonnegative magnitude.
 * Date            : 2026.11.14
 ******************************************************************************/
qint64 magnitude(qint64 value) //20261114-2 add
{
    return value < 0 ? -value : value;
}

/******************************************************************************
 * Function Name   : midpoint
 * Description     : Retain every integer de Casteljau rounding on nonnegative coordinates.
 * Input Parameters: first, second in the 8-bit subpixel lattice
 * Return Value    : Truncated integer midpoint, equivalent to floor for accepted coordinates.
 * Date            : 2026.11.14
 ******************************************************************************/
Point midpoint(const Point &first, const Point &second) //20261114-2 add
{
    return {(first.x + second.x) / 2, (first.y + second.y) / 2};
}

/******************************************************************************
 * Function Name   : appendPoint
 * Description     : Bound generated geometry before allocating the next straight element.
 * Input Parameters: path, stats, point, error
 * Return Value    : False when the element budget would be exceeded.
 * Date            : 2026.11.14
 ******************************************************************************/
bool appendPoint(QPainterPath *path, EllipseFlattenStats *stats,
                 const Point &point, QString *error) //20261114-2 add
{
    if (stats->generatedElements >= kMaxOutputElements)
    {
        return refuse(error, QStringLiteral("Generated element budget exceeded (4096)."));
    }
    path->lineTo(qreal(point.x) / 256, qreal(point.y) / 256);
    stats->generatedElements++;
    return true;
}

/******************************************************************************
 * Function Name   : emitCubic
 * Description     : Expand a finite binary subdivision and emit each leaf midpoint and end.
 * Input Parameters: curve, depth, path, stats, error
 * Return Value    : True after all leaf edges were emitted within the resource budgets.
 * Date            : 2026.11.14
 ******************************************************************************/
bool emitCubic(const Cubic &curve, qint64 depth, QPainterPath *path,
               EllipseFlattenStats *stats, QString *error) //20261114-2 add
{
    Point ab;
    Point bc;
    Point cd;
    Point abc;
    Point bcd;
    Point center;
    Point leafMidpoint;
    Cubic left;
    Cubic right;

    if (depth < 0 || depth > kMaxDepth)
    {
        return refuse(error, QStringLiteral("Cubic subdivision depth outside 0..8."));
    }
    if (depth != 0)
    {
        ab = midpoint(curve.a, curve.b);
        bc = midpoint(curve.b, curve.c);
        cd = midpoint(curve.c, curve.d);
        abc = midpoint(ab, bc);
        bcd = midpoint(bc, cd);
        center = midpoint(abc, bcd);
        left = {curve.a, ab, abc, center};
        right = {center, bcd, cd, curve.d};
        return emitCubic(left, depth - 1, path, stats, error)
                && emitCubic(right, depth - 1, path, stats, error);
    }
    leafMidpoint = {(curve.a.x + 3 * curve.b.x + 3 * curve.c.x + curve.d.x) / 8,
                    (curve.a.y + 3 * curve.b.y + 3 * curve.c.y + curve.d.y) / 8};
    return appendPoint(path, stats, leafMidpoint, error)
            && appendPoint(path, stats, curve.d, error);
}

/******************************************************************************
 * Function Name   : chooseDepth
 * Description     : Preserve the historical diagnostic heuristic including its XY cross-term.
 * Input Parameters: curve in 26.6 coordinates, cubicThreshold, thirdThreshold, depth, error
 * Return Value    : True after proving the subdivision depth is within the fixed budget.
 * Date            : 2026.11.14
 ******************************************************************************/
bool chooseDepth(const Cubic &curve, qint64 cubicThreshold, qint64 thirdThreshold,
                 qint64 *depth, QString *error) //20261114-2 add
{
    qint64 secondMagnitude;
    qint64 thirdMagnitude;
    qint64 result;

    secondMagnitude = std::max(magnitude(curve.a.x + curve.d.x - 2 * curve.b.x),
                               magnitude(curve.a.y + curve.d.y - 2 * curve.b.y)) / cubicThreshold;
    // This X/Y cross-term is intentional compatibility behavior, not a geometry simplification.
    thirdMagnitude = std::max(magnitude(curve.a.x + curve.d.x - 3 * (curve.b.x + curve.c.x)),
                              magnitude(curve.a.y + curve.d.y - 3 * (curve.b.x + curve.c.y))) / thirdThreshold;
    result = 0;
    while (secondMagnitude != 0 || thirdMagnitude != 0)
    {
        secondMagnitude >>= 2;
        thirdMagnitude >>= 3;
        result++;
        if (result > kMaxDepth)
        {
            return refuse(error, QStringLiteral("Historical depth exceeds the maximum of 8."));
        }
    }
    *depth = result;
    return true;
}

/******************************************************************************
 * Function Name   : upscale
 * Description     : Convert already guarded 26.6 coordinates to the 8-bit subpixel lattice.
 * Input Parameters: point
 * Return Value    : Equivalent subpixel point.
 * Date            : 2026.11.14
 ******************************************************************************/
Point upscale(const Point &point) //20261114-2 add
{
    return {point.x * 4, point.y * 4};
}
}

/******************************************************************************
 * Function Name   : ellipseFlattenPath
 * Description     : Flatten bounded independently generated paths without any native DLL input.
 * Input Parameters: input, output, error, optional stats
 * Return Value    : True only after output and stats can be atomically replaced.
 * Date            : 2026.11.14
 ******************************************************************************/
static bool ellipseFlattenPath(const QPainterPath &input, QPainterPath *output,
                                      QString *error, EllipseFlattenStats *stats) //20261114-2 add
{
    QPainterPath candidate;
    EllipseFlattenStats details;
    QVector<Point> quantized;
    QPainterPath::Element element;
    Point point;
    Point previous = {0, 0};
    Cubic curve;
    Cubic highResolution;
    qint64 minimumX;
    qint64 maximumX;
    qint64 minimumY;
    qint64 maximumY;
    qint64 depth;
    qint64 leafElements;
    qint64 index;
    bool havePrevious;

    if (!output || input.elementCount() == 0 || input.elementCount() > kMaxInputElements)
    {
        return refuse(error, QStringLiteral("Null output, empty path or input element budget exceeded (512)."));
    }
    details.inputElements = input.elementCount();
    quantized.reserve(input.elementCount());
    minimumX = 800 * 64;
    maximumX = 0;
    minimumY = 480 * 64;
    maximumY = 0;
    for (index = 0; index < details.inputElements; index++)
    {
        element = input.elementAt(int(index));
        if (!std::isfinite(element.x) || !std::isfinite(element.y)
                || element.x < 0 || element.x > 800 || element.y < 0 || element.y > 480)
        {
            return refuse(error, QStringLiteral("Control point is nonfinite or outside the nonnegative 800x480 guard."));
        }
        point = {qint64(element.x * 64), qint64(element.y * 64)};
        quantized.append(point);
        minimumX = std::min(minimumX, point.x);
        maximumX = std::max(maximumX, point.x);
        minimumY = std::min(minimumY, point.y);
        maximumY = std::max(maximumY, point.y);
    }
    details.extentX = (maximumX + 63) / 64 - minimumX / 64;
    details.extentY = (maximumY + 63) / 64 - minimumY / 64;
    details.adaptation = (details.extentX > 24 || details.extentY > 24 ? 1 : 0)
            + (details.extentX > 120 || details.extentY > 120 ? 1 : 0);
    details.cubicThreshold = qint64(16) << details.adaptation;
    details.thirdThreshold = qint64(32) << details.adaptation;
    candidate.setFillRule(input.fillRule());
    havePrevious = false;
    for (index = 0; index < details.inputElements; index++)
    {
        element = input.elementAt(int(index));
        point = quantized.at(int(index));
        if (element.type == QPainterPath::MoveToElement)
        {
            if (details.generatedElements >= kMaxOutputElements)
            {
                return refuse(error, QStringLiteral("Generated move element exceeds budget."));
            }
            candidate.moveTo(qreal(point.x) / 64, qreal(point.y) / 64);
            details.generatedElements++;
            previous = point;
            havePrevious = true;
        }
        else if (element.type == QPainterPath::LineToElement)
        {
            if (!havePrevious || !appendPoint(&candidate, &details, upscale(point), error))
            {
                return refuse(error, QStringLiteral("Line has no preceding move or exceeds the element budget."));
            }
            previous = point;
        }
        else if (element.type == QPainterPath::CurveToElement)
        {
            if (!havePrevious || index + 2 >= details.inputElements
                    || input.elementAt(int(index + 1)).type != QPainterPath::CurveToDataElement
                    || input.elementAt(int(index + 2)).type != QPainterPath::CurveToDataElement)
            {
                return refuse(error, QStringLiteral("Malformed cubic element sequence."));
            }
            curve = {previous, point, quantized.at(int(index + 1)), quantized.at(int(index + 2))};
            if (!chooseDepth(curve, details.cubicThreshold, details.thirdThreshold, &depth, error))
            {
                return false;
            }
            leafElements = qint64(2) << depth;
            if (leafElements > kMaxOutputElements - details.generatedElements)
            {
                return refuse(error, QStringLiteral("Whole cubic would exceed the generated element budget."));
            }
            details.depths.append(depth);
            highResolution = {upscale(curve.a), upscale(curve.b), upscale(curve.c), upscale(curve.d)};
            if (!emitCubic(highResolution, depth, &candidate, &details, error))
            {
                return false;
            }
            previous = curve.d;
            index += 2;
        }
        else
        {
            return refuse(error, QStringLiteral("Unattached curve data or unknown element type."));
        }
    }
    *output = candidate;
    if (stats)
    {
        *stats = details;
    }
    if (error)
    {
        error->clear();
    }
    return true;
}

/******************************************************************************
 * Function Name   : ellipseDivide255
 * Description     : Preserve the verified per-component rounded division before source/destination addition.
 * Input Parameters: numerator in 0..65025
 * Return Value    : Rounded byte-range quotient.
 * Date            : 2026.11.14
 ******************************************************************************/
static qint64 ellipseDivide255(qint64 numerator) //20261114-2 add
{
    return (numerator + (numerator >> 8) + 128) >> 8;
}

/******************************************************************************
 * Function Name   : ellipseColorCoverageOver
 * Description     : Match the legacy separate rounding of opaque source and destination components.
 * Input Parameters: destination pixel, source color, coverage from 0 to 255
 * Return Value    : Composited RGB32 pixel.
 * Date            : 2026.11.29
 ******************************************************************************/
static QRgb ellipseColorCoverageOver(QRgb destination, QRgb source, int coverage) //20261129-11 add
{
    const int inverse = 255 - coverage;
    const int red = int(ellipseDivide255(qRed(destination) * inverse) +
                        ellipseDivide255(qRed(source) * coverage));
    const int green = int(ellipseDivide255(qGreen(destination) * inverse) +
                          ellipseDivide255(qGreen(source) * coverage));
    const int blue = int(ellipseDivide255(qBlue(destination) * inverse) +
                         ellipseDivide255(qBlue(source) * coverage));

    return qRgb(red, green, blue);
}

/******************************************************************************
 * Function Name   : paintDeviceOpaqueEllipse
 * Description     : Generate legacy fill and stroke coverage before modifying the initialized face.
 * Input Parameters: initialized RGB32 image, local ellipse bounds, opaque colors, error
 * Return Value    : True when fill and stroke were composited in that order.
 * Date            : 2026.11.29
 ******************************************************************************/
bool paintDeviceOpaqueEllipse(QImage &image, const QRectF &bounds, const QColor &fill,
                              const QColor &stroke, QString *error) //20261129-11 add
{
    QPainterPath path;
    QPainterPath flattened;
    QPainterPathStroker stroker;
    QByteArray fillMask;
    QByteArray strokeMask;
    QRgb *row;
    QRgb fillRgb;
    QRgb strokeRgb;
    int x, y, offset;

    if (image.isNull() || image.format() != QImage::Format_RGB32 || image.width() > 800 ||
        image.height() > 480 || bounds.isEmpty() ||
        !QRectF(image.rect()).contains(bounds.adjusted(-1, -1, 1, 1)) ||
        !fill.isValid() || !stroke.isValid() || fill.alpha() != 255 || stroke.alpha() != 255)
    {
        return refuse(error, QStringLiteral("彩色椭圆需要在有效的 RGB32 缓冲内使用不透明填充和单像素描边。"));
    }
    path.addEllipse(bounds);
    stroker.setWidth(1);
    stroker.setCapStyle(Qt::SquareCap);
    stroker.setJoinStyle(Qt::BevelJoin);
    if (!ellipseFlattenPath(path, &flattened, error, nullptr) ||
        !deviceStraightPathCoverage(flattened, DeviceStraightCoveragePrecision::Exact8Bit, &fillMask, error) ||
        !ellipseFlattenPath(stroker.createStroke(path), &flattened, error, nullptr) ||
        !deviceStraightPathCoverage(flattened, DeviceStraightCoveragePrecision::Exact8Bit, &strokeMask, error))
    {
        return false;
    }
    if (fillMask.size() != 800 * 480 || strokeMask.size() != 800 * 480)
    {
        return refuse(error, QStringLiteral("彩色椭圆的覆盖掩码不完整。"));
    }
    fillRgb = fill.rgb();
    strokeRgb = stroke.rgb();
    for (y = 0; y < image.height(); ++y)
    {
        row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (x = 0; x < image.width(); ++x)
        {
            offset = y * 800 + x;
            row[x] = ellipseColorCoverageOver(row[x], fillRgb, static_cast<u8>(fillMask[offset]));
            row[x] = ellipseColorCoverageOver(row[x], strokeRgb, static_cast<u8>(strokeMask[offset]));
        }
    }
    return true;
}

/******************************************************************************
 * Function Name   : ellipseOpaqueCoverageOver
 * Description     : Composite white or black coverage in RGB32 before the final RGB565 conversion.
 * Input Parameters: destination, alpha in 0..255, whiteSource
 * Return Value    : Opaque RGB32 pixel with separately rounded source and destination terms.
 * Date            : 2026.11.14
 ******************************************************************************/
static QRgb ellipseOpaqueCoverageOver(QRgb destination, int alpha, bool whiteSource) //20261114-2 add
{
    qint64 source = whiteSource ? alpha : 0;
    qint64 inverse = 255 - alpha;
    qint64 red = source + ellipseDivide255(qint64(qRed(destination)) * inverse);
    qint64 green = source + ellipseDivide255(qint64(qGreen(destination)) * inverse);
    qint64 blue = source + ellipseDivide255(qint64(qBlue(destination)) * inverse);

    return qRgb(int(red), int(green), int(blue));
}

/******************************************************************************
 * Function Name   : paintDeviceWhiteCurvePath
 * Description     : Prepare both guarded curve masks before painting a complete isolated RGB32 patch.
 * Input Parameters: painter, geometry, properties, path, error
 * Return Value    : True after painting; false before modifying the painter or its target.
 * Date            : 2026.11.14
 ******************************************************************************/
bool paintDeviceWhiteCurvePath(QPainter *painter, const QRect &geometry,
                              const GraphicProperties &properties, const QPainterPath &path,
                              QString *error) //20261114-3 change
{
    QPainterPath flattened;
    QPainterPath strokePath;
    QPainterPath::Element element;
    QPainterPathStroker stroker;
    QByteArray fill;
    QByteArray stroke;
    QRect patchRect;
    QImage patch;
    QRgb *row;
    QRgb pixel;
    int x;
    int y;
    int absoluteX;
    int absoluteY;
    int offset;
    int index;

    // The compiler owns the sampled geometry and peer-separation policy; this guard also protects direct callers.
    if (painter==nullptr || !painter->isActive() || geometry.x()<2 || geometry.y()<2
            || geometry.width()<100 || geometry.height()<100
            || qint64(geometry.x())+geometry.width()>698 || qint64(geometry.y())+geometry.height()>378
            || (properties.fillStyle!=0 && properties.fillStyle!=1)
            || (properties.lineStyle!=0 && properties.lineStyle!=1)
            || properties.lineWidth!=1 || properties.alpha!=255
            || properties.lineColor!=QColor(Qt::black) || properties.foreground!=QColor(Qt::black)
            || properties.background!=QColor(Qt::white) || properties.endArrow!=0 || properties.endCap!=0
            || path.elementCount()==0 || path.elementCount()>512)
    {
        if (error!=nullptr) { *error=QStringLiteral("曲线设备栅格参数超出已核范围，未绘制输出。"); }
        return false;
    }
    // A caller may choose the audited curve shape, but cannot draw geometry outside its isolated patch.
    for (index=0;index<path.elementCount();index++)
    {
        element=path.elementAt(index);
        if (!std::isfinite(element.x) || !std::isfinite(element.y)
                || element.x<geometry.x() || element.x>qreal(geometry.x())+geometry.width()
                || element.y<geometry.y() || element.y>qreal(geometry.y())+geometry.height())
        {
            if (error!=nullptr) { *error=QStringLiteral("曲线设备栅格路径超出几何框，未绘制输出。"); }
            return false;
        }
    }
    fill=QByteArray(800*480,0);stroke=QByteArray(800*480,0);
    if (properties.fillStyle==1)
    {
        if (!ellipseFlattenPath(path,&flattened,error,nullptr)
                || !deviceStraightPathCoverage(flattened,DeviceStraightCoveragePrecision::Exact8Bit,&fill,error))
        {
            return false;
        }
    }
    if (properties.lineStyle==1)
    {
        stroker.setWidth(1);stroker.setCapStyle(Qt::SquareCap);stroker.setJoinStyle(Qt::BevelJoin);
        strokePath=stroker.createStroke(path);
        for (index=0;index<strokePath.elementCount();index++)
        {
            element=strokePath.elementAt(index);
            if (!std::isfinite(element.x) || !std::isfinite(element.y)
                    || element.x<qreal(geometry.x())-1 || element.x>qreal(geometry.x())+geometry.width()+1
                    || element.y<qreal(geometry.y())-1 || element.y>qreal(geometry.y())+geometry.height()+1)
            {
                if (error!=nullptr) { *error=QStringLiteral("曲线设备栅格描边超出独立缓冲范围，未绘制输出。"); }
                return false;
            }
        }
        if (!ellipseFlattenPath(strokePath,&flattened,error,nullptr)
                || !deviceStraightPathCoverage(flattened,DeviceStraightCoveragePrecision::Exact8Bit,&stroke,error))
        {
            return false;
        }
    }
    if (fill.size()!=800*480 || stroke.size()!=800*480)
    {
        if (error!=nullptr) { *error=QStringLiteral("曲线设备栅格掩码不完整，未绘制输出。"); }
        return false;
    }
    patchRect=geometry.adjusted(-1,-1,2,2).intersected(QRect(0,0,800,480));
    patch=QImage(patchRect.size(),QImage::Format_RGB32);
    if (patch.isNull())
    {
        if (error!=nullptr) { *error=QStringLiteral("曲线设备栅格缓冲区无效，未绘制输出。"); }
        return false;
    }
    for (y=0;y<patch.height();y++)
    {
        row=reinterpret_cast<QRgb *>(patch.scanLine(y));absoluteY=patchRect.y()+y;
        for (x=0;x<patch.width();x++)
        {
            absoluteX=patchRect.x()+x;offset=absoluteY*800+absoluteX;
            // No peer can underlie this guarded patch, and the physical top/left page border stays black.
            pixel=absoluteX==0 || absoluteY==0?qRgb(0,0,0):qRgb(197,222,255);
            pixel=ellipseOpaqueCoverageOver(pixel,static_cast<unsigned char>(fill[offset]),true);
            row[x]=ellipseOpaqueCoverageOver(pixel,static_cast<unsigned char>(stroke[offset]),false);
        }
    }
    painter->save();painter->setRenderHint(QPainter::SmoothPixmapTransform,false);
    painter->drawImage(patchRect.topLeft(),patch);painter->restore();
    if (error!=nullptr) { error->clear(); }
    return true;
}

/******************************************************************************
 * Function Name   : paintDeviceEllipseGraphic
 * Description     : Preserve the verified absolute-coordinate ellipse path and delegate its unchanged stroke semantics.
 * Input Parameters: painter, geometry, properties, error
 * Return Value    : True after painting; false without changing the target.
 * Date            : 2026.11.14
 ******************************************************************************/
bool paintDeviceEllipseGraphic(QPainter *painter, const QRect &geometry,
                              const GraphicProperties &properties, QString *error) //20261114-3 change
{
    QPainterPath path;
    QString curveError;

    path.addEllipse(QRectF(geometry.x(),geometry.y(),geometry.width(),geometry.height()));
    if (!paintDeviceWhiteCurvePath(painter,geometry,properties,path,&curveError))
    {
        if (error!=nullptr)
        {
            curveError.replace(QStringLiteral("曲线设备栅格"),QStringLiteral("椭圆设备栅格"));
            *error=curveError;
        }
        return false;
    }
    if (error!=nullptr) { error->clear(); }
    return true;
}
