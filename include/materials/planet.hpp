#pragma once

#include "image.hpp"
#include "../primitives/iprimitive.hpp"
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

    // Rings of a planet, in planet radii from its centre, in its equatorial plane (local Y up)
    struct RingBand {
        double inner;
        double outer;
        Math::Vector3D color;
        double opacity; // 0..1
    };
    // Saturn, Uranus, Neptune and Jupiter have rings; the other names give an empty list.
    const std::vector<RingBand> &planetRingBands(const std::string &name);

    // The rings of a "material: planet NAME" sphere, as a flat see-through primitive with fine
    // ringlets (its own colours: the planet map does not cover it). nullptr if NAME has no rings.
    std::shared_ptr<IPrimitive> planetRings(const std::string &name, const Math::Point3D &center, double radius);

    // The editor names a planet map "planet:NAME" where an image texture has a file path:
    // loads either kind (throws like Image::loadPPM / planetImage).
    std::shared_ptr<Image> loadTextureImage(const std::string &path);
}
