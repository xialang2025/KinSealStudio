//20261129-23 add: Verified V122 local U16 slider records.

/******************************************************************************
 * Function Name   : sourceSliderLocalRegister
 * Description     : Read the matching display string and local address primitives.
 * Input Parameters: source document, descriptor prefix, output address
 * Return Value    : True for a canonical LW0 through LW4095 descriptor.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceSliderLocalRegister(const SourceDocument &document, const QString &prefix,
                                       QString &address)
{
    const QString digits = document.value(prefix + QStringLiteral(".4")).toString();
    const QString space = document.value(prefix + QStringLiteral(".5")).toString();
    bool ok;
    const uint index = digits.toUInt(&ok);

    address = document.value(prefix + QStringLiteral(".0")).toString();
    return ok && index <= 4095 && digits == QString::number(index) && space == QStringLiteral("LW") &&
        address == space + digits && document.value(prefix + QStringLiteral(".1")).toInt() == 0 &&
        document.value(prefix + QStringLiteral(".2")).toInt() == 1 &&
        document.value(prefix + QStringLiteral(".3")).toInt() == 0 &&
        document.value(prefix + QStringLiteral(".6")).toInt() == 1 &&
        document.value(prefix + QStringLiteral(".7")).toInt() == 1 &&
        document.value(prefix + QStringLiteral(".8")).toString().isEmpty();
}

/******************************************************************************
 * Function Name   : sourceNativeSlider
 * Description     : Restore the supported device slider and confirm the four saved preview rectangles agree.
 * Input Parameters: parsed source, object prefix and index, output object, error
 * Return Value    : True for a plain horizontal or vertical local U16 slider.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool sourceNativeSlider(const SourceDocument &document, const QString &prefix,
                                int index, HmiObject *out, QString *error)
{
    const QString base = prefix + QStringLiteral("private.");
    const QString frame = prefix + QStringLiteral("child[0].rectangle.");
    const double x = document.value(frame + QStringLiteral("9")).toDouble();
    const double y = document.value(frame + QStringLiteral("10")).toDouble();
    const double width = document.value(frame + QStringLiteral("2")).toDouble();
    const double height = document.value(frame + QStringLiteral("3")).toDouble();
    const int pointing = document.value(base + QStringLiteral("28")).toInt();
    const int direction = document.value(base + QStringLiteral("29")).toInt();
    const bool vertical = pointing == 2 && direction == 0;
    const int horizontalBounds[4][4] = {{0, 0, 200, 54}, {5, 22, 195, 32},
                                        {5, 22, 100, 32}, {95, 2, 105, 52}};
    const int verticalBounds[4][4] = {{0, 0, 54, 54}, {22, 5, 32, 49},
                                      {22, 27, 32, 49}, {2, 22, 52, 32}};
    const int (*bounds)[4] = vertical ? verticalBounds : horizontalBounds;
    const QString childNames[] = {QStringLiteral("sFramRect"), QStringLiteral("Slide1"),
                                  QStringLiteral("Slide2"), QStringLiteral("Slider")};
    HmiObject object;
    QString child, inactive, address;
    int field, indexInChild;

    if (document.value(QStringLiteral("header.1")).toInt() != 122 ||
        document.value(prefix + QStringLiteral("children.count")).toInt() != 4 ||
        (!vertical && (pointing != 0 || direction != 1)) ||
        width != bounds[0][2] || height != bounds[0][3] ||
        !(x >= -32768 && x <= 32768 && y >= -32768 && y <= 32768) ||
        document.value(prefix + QStringLiteral("common.visibility.0")).toInt() != 0 ||
        document.value(prefix + QStringLiteral("common.touch.0")).toInt() != 0 ||
        document.value(prefix + QStringLiteral("common.58.2")).toInt() != 0 ||
        document.value(prefix + QStringLiteral("common.118.1")).toInt() != 0 ||
        !sourceSliderLocalRegister(document, base + QStringLiteral("1"), address)) {
        return fail(error, QStringLiteral("滑动开关当前支持 V122 本地 LW、已核实的两个矩形方向和默认权限。"));
    }
    for (const int offset : {0, 2, 3, 9, 10, 16, 17, 23, 25, 26, 27, 41, 42}) {
        if (document.value(base + QString::number(offset)).toInt() != 0) {
            return fail(error, QStringLiteral("滑动开关的数值、通知、宏或外观选项超出已核实的配置。"));
        }
    }
    if (document.value(base + QStringLiteral("4")).toString() != QStringLiteral("80") ||
        !document.value(base + QStringLiteral("24")).toString().isEmpty() ||
        document.value(base + QStringLiteral("39")).toString() != QStringLiteral("16") ||
        document.value(base + QStringLiteral("46")).toString() != QStringLiteral("100") ||
        document.value(base + QStringLiteral("47")).toString() != QStringLiteral("0")) {
        return fail(error, QStringLiteral("滑动开关当前要求原厂常量范围 0 至 100。"));
    }
    for (const auto &[offset, value] : {std::pair{11, 1}, {15, 10}, {20, 1}, {21, 10},
                                     {22, 50}, {30, 5}, {32, 10}, {33, 1},
                                     {34, 1}, {36, 5}, {37, 1}, {40, 5}}) {
        if (document.value(base + QString::number(offset)).toInt() != value) {
            return fail(error, QStringLiteral("滑动开关的轨道、滑块或刻度与已核实的尺寸不同。"));
        }
    }
    for (const auto &[fieldOffset, registerIndex] : {std::pair{5, 1}, {44, 2}, {45, 3}}) {
        if (!sourceSliderLocalRegister(document, base + QString::number(fieldOffset), inactive) ||
            inactive != QStringLiteral("LW%1").arg(registerIndex)) {
            return fail(error, QStringLiteral("滑动开关的备用寄存器配置未经核实。"));
        }
    }
    object.slider.address = address;
    object.slider.pointing = pointing;
    object.slider.direction = direction;
    const QPair<int, QColor> privateColors[] = {
        {6, QColor(QStringLiteral("#ff0000"))}, {7, QColor(object.slider.background)},
        {8, QColor(object.slider.borderColor)}, {12, QColor(object.slider.railBackground)},
        {13, QColor(object.slider.fillColor)}, {14, QColor(object.slider.railBorderColor)},
        {18, QColor(object.slider.thumbBackground)}, {19, QColor(object.slider.thumbBorderColor)},
        {31, Qt::black}, {35, Qt::black}, {38, Qt::black}, {43, Qt::black}};
    for (const auto &[offset, color] : privateColors) {
        if (document.value(base + QString::number(offset)).value<QColor>() != color) {
            return fail(error, QStringLiteral("滑动开关目前只接受原厂矩形外观配色。"));
        }
    }
    const QColor border = QColor(object.slider.borderColor);
    const QColor railBorder = QColor(object.slider.railBorderColor);
    const QColor pens[] = {border, vertical ? border : railBorder, railBorder, QColor(object.slider.thumbBorderColor)};
    const QColor brushes[] = {QColor(object.slider.background), QColor(object.slider.railBackground),
                              QColor(object.slider.fillColor), QColor(object.slider.thumbBackground)};
    for (indexInChild = 0; indexInChild < 4; ++indexInChild) {
        child = prefix + QStringLiteral("child[%1].").arg(indexInChild);
        if (document.value(child + QStringLiteral("type")).toInt() != 0x1000f) {
            return fail(error, QStringLiteral("滑动开关的预览子项不是矩形。"));
        }
        child += QStringLiteral("rectangle.");
        for (field = 0; field < 4; ++field) {
            if (document.value(child + QString::number(field)).toDouble() != bounds[indexInChild][field]) {
                return fail(error, QStringLiteral("滑动开关的预览位置与方向不一致。"));
            }
        }
        if (document.value(child + QStringLiteral("4")).value<QColor>() != pens[indexInChild] ||
            document.value(child + QStringLiteral("6")).value<QColor>() != brushes[indexInChild] ||
            document.value(child + QStringLiteral("7")).value<QColor>() != (vertical && indexInChild == 1 ? railBorder : border) ||
            document.value(child + QStringLiteral("9")).toDouble() != x ||
            document.value(child + QStringLiteral("10")).toDouble() != y ||
            document.value(child + QStringLiteral("13")).toString() != childNames[indexInChild] ||
            document.value(child + QStringLiteral("labels.count")).toInt() != 0) {
            return fail(error, QStringLiteral("滑动开关的预览外观或共同原点与原厂样本不同。"));
        }
        for (const int offset : {5, 14, 15}) {
            if (document.value(child + QString::number(offset)).toInt() != 0) {
                return fail(error, QStringLiteral("滑动开关含有尚未支持的预览矩形设置。"));
            }
        }
        for (const int offset : {8, 11, 12}) {
            if (document.value(child + QString::number(offset)).toInt() != 1) {
                return fail(error, QStringLiteral("滑动开关含有尚未支持的预览填充或状态。"));
            }
        }
    }
    object.id = QStringLiteral("native-slider-%1").arg(index);
    object.type = QStringLiteral("slider");
    object.name = document.value(prefix + QStringLiteral("group.metadata-name")).toString();
    if (object.name.isEmpty()) { object.name = QStringLiteral("滑动开关%1").arg(index + 1); }
    object.geometry = QRect(int(std::floor(x)), int(std::floor(y)), int(width), int(height));
    object.subpixelOffset = QPointF(x - std::floor(x), y - std::floor(y));
    *out = object;
    return true;
}

/******************************************************************************
 * Function Name   : writeNativeSlider
 * Description     : Update the retained slider's local register, label and all four shared preview origins.
 * Input Parameters: prior and edited control, source document and prefix, output body, diagnostic
 * Return Value    : True when the remaining slider state is unchanged and every source edit is encoded.
 * Date            : 2026.11.29
 ******************************************************************************/
static bool writeNativeSlider(const HmiObject &before, const HmiObject &after,
                               const SourceDocument &document, const QString &prefix,
                               QByteArray *output, QString *error)
{
    const auto local = QRegularExpression(QStringLiteral("^LW(0|[1-9][0-9]{0,3})$")).match(after.slider.address);
    SliderProperties intended = before.slider;
    SourceUpdates changes(document);
    QString preview;
    double newX, newY;

    intended.address = after.slider.address;
    if (!local.hasMatch() || local.captured(1).toInt() > 4095 || before.type != after.type ||
        intended.toJson() != after.slider.toJson() || before.geometry.size() != after.geometry.size() ||
        !after.address.isEmpty() || !after.text.isEmpty() || after.hasAppearanceFlip() || !after.extensions.isEmpty()) {
        return fail(error, QStringLiteral("滑动开关 SM 当前支持保留控件的名称、位置和本地 LW 地址编辑。"));
    }
    if (before.slider.address != after.slider.address) {
        changes.address(prefix + QStringLiteral("private.1"), after.slider.address);
    }
    if (before.name != after.name) {
        changes.set(prefix + QStringLiteral("group.metadata-name"), after.name);
    }
    if (before.geometry.topLeft() != after.geometry.topLeft() || before.subpixelOffset != after.subpixelOffset) {
        newX = after.geometry.x() + after.subpixelOffset.x();
        newY = after.geometry.y() + after.subpixelOffset.y();
        for (int child = 0; child < 4; ++child) {
            preview = prefix + QStringLiteral("child[%1].rectangle.").arg(child);
            changes.set(preview + QStringLiteral("9"), newX);
            changes.set(preview + QStringLiteral("10"), newY);
        }
    }
    *output = changes.render(document.values.value(prefix + QStringLiteral("type")).start,
                             document.values.value(prefix + QStringLiteral("private.47")).end);
    return changes.error.isEmpty() ? !output->isEmpty() : fail(error, changes.error);
}
