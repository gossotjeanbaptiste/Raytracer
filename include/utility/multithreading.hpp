#pragma once

#include "scene.hpp"
#include "camera.hpp"
#include "rendersettings.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace RayTracer {
    // Number of local render threads: all hardware threads but one.
    unsigned int localThreadCount();

    // Colour of one pixel (row 0 = top), with the antialiasing of `settings`.
    // Public so the editor's progressive renderer produces exactly the same pixels.
    Math::Vector3D renderPixel(const Scene &scene, const Camera &camera,
        const RenderSettings &settings, int column, int row);

    // Renders rows [firstRow, firstRow + rowCount) (row 0 = top of the image) with
    // `threadCount` threads sharing an atomic pixel counter. Pixels are row by row.
    std::vector<Math::Vector3D> renderRows(const Scene &scene, const Camera &camera,
        const RenderSettings &settings, int firstRow, int rowCount, unsigned int threadCount);

    // Colour channel (0..255) to a byte: the one conversion of every output (PPM, video, cluster, editor),
    // so that they all produce the same bytes.
    inline unsigned char toByte(double value)
    {
        return static_cast<unsigned char>(std::clamp(std::lround(value), 0L, 255L));
    }
    // Pixels to RGB bytes, in the same order
    std::vector<unsigned char> toRGB(const std::vector<Math::Vector3D> &pixels);

    // Whole image, top row first (PPM order).
    std::vector<Math::Vector3D> renderMultithreaded(const Scene &scene, const Camera &camera,
        const RenderSettings &settings);
}
