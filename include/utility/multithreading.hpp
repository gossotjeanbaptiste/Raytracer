#pragma once

#include "scene.hpp"
#include "camera.hpp"
#include "rendersettings.hpp"
#include <vector>

namespace RayTracer {
    // Renders the scene using all but one hardware thread.
    // Pixels are returned row by row, top row first (PPM order).
    std::vector<Math::Vector3D> renderMultithreaded(const Scene &scene, const Camera &camera,
        const RenderSettings &settings);
}
