#pragma once

#include "wireframe.hpp"
#include <vector>

namespace RayTracer {
    // "material: asteroids COUNT SIZE [SEED]" before a "torus:" line: the torus becomes a belt of
    // COUNT lumpy rocks (up to SIZE across their radius) scattered through its volume. The same SEED
    // always gives the same belt. "animate: flow" makes the belt orbit around the torus axis
    // (FLOW degrees) while each rock tumbles a whole number of turns per orbit, so the loop is
    // seamless after a whole orbit; "material: wave" colours the rocks by their place in the belt.
    struct AsteroidBelt {
        int count = 0;
        double size = 0.0;
        unsigned seed = 1;
    };

    // The faces of the rocks, from the values of the torus line (x y z major minor ...) and the
    // colour / waves / flow of `style`. `wave` of each face is its rock's wave value (editor bands).
    std::vector<TubeTriangle> asteroidBelt(const std::vector<double> &torusValues, const AsteroidBelt &belt,
        const WireframeStyle &style);
}
