//20261130-2 add: Decode the saved default dropdown shape into its exact device RGB565 surface.

/******************************************************************************
 * Function Name   : buildNativeDropdownFrame
 * Description     : Rasterize the verified 200 by 100 default V122 dropdown.
 * Input Parameters: output frame, diagnostic
 * Return Value    : True after replacing the output with 40,000 RGB565 bytes.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeDropdownFrame(QByteArray *frame, QString *error) //20261130-2 add
{
    constexpr int width = 200;
    constexpr int height = 100;
    constexpr int stripStart = 156;
    constexpr int stripGray = 204;
    constexpr u16 border = 0x7cf7; // The top and left retain the mFrameRect pen (#7f9db9).
    constexpr u16 body = 0x632c;   // The rest of the collapsed body is #646464.
    QPainterPath arrow;
    QByteArray coverage;
    QByteArray generated(width * height * 2, char(0));
    int x, y, component, product;
    u16 pixel;

    if (frame == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("下拉框设备底图缺少输出缓冲区。");
        }
        return false;
    }

    // Follow the original directed mLine triangle; its 26.6 edge rounding is order-sensitive.
    arrow.moveTo(4250.0 / 27.0, 100.0 / 9.0);
    arrow.lineTo(1600.0 / 9.0, 50.0);
    arrow.lineTo(5350.0 / 27.0, 100.0 / 9.0);
    arrow.closeSubpath();
    if (!deviceStraightPathCoverage(arrow, DeviceStraightCoveragePrecision::Quantized26_6,
                                    &coverage, error)) {
        return false;
    }

    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            pixel = x == 0 || y == 0 ? border : body;
            if (x >= stripStart) {
                // Composite black over the #ccc arrow strip in RGB888 before quantizing.
                product = stripGray * (255 - u8(coverage.at(y * 800 + x)));
                component = (product + (product >> 8) + 128) >> 8;
                pixel = u16(((component >> 3) << 11) | ((component >> 2) << 5) | (component >> 3));
            }
            qToLittleEndian<u16>(pixel, generated.data() + 2 * (y * width + x));
        }
    }
    *frame = std::move(generated);
    return true;
}
