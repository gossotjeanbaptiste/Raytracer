#pragma once

#include "image.hpp"
#include <memory>
#include <string>
#include <vector>

namespace RayTracer {
    // "material: planet NAME": a procedural map of a body of the solar system, wrapped with the
    // spherical mapping (poles on the Y axis). Made once per name and shared (thread-safe).
    // Throws std::runtime_error for an unknown name.
    std::shared_ptr<Image> planetImage(const std::string &name);

    // sun mercury venus earth moon mars jupiter saturn uranus neptune
    const std::vector<std::string> &planetNames();

    // The editor names a planet map "planet:NAME" where an image texture has a file path:
    // loads either kind (throws like Image::loadPPM / planetImage).
    std::shared_ptr<Image> loadTextureImage(const std::string &path);
}
