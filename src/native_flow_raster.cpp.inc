// 20261130-0 add: Device frames for the verified horizontal 200 by 100 flow block.

/******************************************************************************
 * Function Name   : buildNativeFlowFrames
 * Description     : Rasterize the three native phases of a default horizontal flow block.
 * Input Parameters: destination frame sequence, diagnostic
 * Return Value    : True with three complete 201 by 101 little-endian RGB565 frames.
 * Date            : 2026.11.30
 ******************************************************************************/
static bool buildNativeFlowFrames(QVector<QByteArray> *frames, QString *error) //20261130-0 add
{
    constexpr int pipeWidth = 200;
    constexpr int pipeHeight = 100;
    constexpr int frameWidth = pipeWidth + 1;
    constexpr int frameHeight = pipeHeight + 1;
    constexpr int phaseCount = 3;
    constexpr int cellCount = 9;
    constexpr int paletteLastIndex = 1023;
    constexpr int fixedOne = 256;
    constexpr int gradientStep = (paletteLastIndex * fixedOne) / pipeHeight;
    constexpr int gradientOrigin = (paletteLastIndex * fixedOne) / (2 * pipeHeight);
    constexpr u16 pageColor = 0xc6ff;
    constexpr u16 white = 0xffff;
    QVector<QByteArray> generated;
    QByteArray frame;
    u16 gradient[pipeHeight];
    u16 pixel;
    int phase, cell, left, right, x, y, index, symmetry, weight, channel;

    if (frames == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("缺少流动块图帧输出缓冲区。");
        }
        return false;
    }

    // Qt4's opaque RGB565 path truncates the vertical step and half-pixel origin separately.
    for (y = 0; y < pipeHeight; ++y) {
        index = (gradientOrigin + y * gradientStep + fixedOne / 2) / fixedOne;
        symmetry = qMin(2 * index + 1, 2 * paletteLastIndex + 1 - 2 * index);
        weight = (symmetry + 2) / 4;
        channel = (255 * (fixedOne - weight)) / fixedOne;
        gradient[y] = u16(0xf800 | ((channel >> 2) << 5) | (channel >> 3));
    }

    generated.reserve(phaseCount);
    for (phase = 0; phase < phaseCount; ++phase) {
        frame = QByteArray(frameWidth * frameHeight * 2, char(0));
        for (y = 0; y < pipeHeight; ++y) {
            // The cached source rectangles span thirds of each pipe period. Every phase moves
            // the white cell by one position and keeps the original fractional boundaries.
            for (cell = 0; cell < cellCount; ++cell) {
                left = (cell * pipeWidth + cellCount - 1) / cellCount;
                right = ((cell + 1) * pipeWidth + cellCount - 1) / cellCount;
                pixel = (cell + phase) % phaseCount == phaseCount - 1 ? white : gradient[y];
                for (x = left; x < right; ++x) {
                    qToLittleEndian<u16>(pixel, frame.data() + 2 * (y * frameWidth + x));
                }
            }
            qToLittleEndian<u16>(pageColor, frame.data() + 2 * (y * frameWidth + pipeWidth));
        }
        // The inclusive record bounds leave one unpainted column and row from the ordinary page.
        for (x = 0; x < frameWidth; ++x) {
            qToLittleEndian<u16>(pageColor, frame.data() + 2 * (pipeHeight * frameWidth + x));
        }
        generated.append(std::move(frame));
    }
    *frames = std::move(generated);
    return true;
}
