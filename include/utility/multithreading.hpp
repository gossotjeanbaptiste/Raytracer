#pragma once

#include "scene.hpp"
#include "camera.hpp"
#include "rendersettings.hpp"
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

    // Whole image, top row first (PPM order).
    std::vector<Math::Vector3D> renderMultithreaded(const Scene &scene, const Camera &camera,
        const RenderSettings &settings);
}
