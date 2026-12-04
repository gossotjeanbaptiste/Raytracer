#pragma once

#include "transform.hpp"
#include <string>
#include <vector>

namespace RayTracer {
    // "animate:" lines: like "transform:" lines, but their effect depends on the time
    // (RenderSettings::time, in seconds). They are prefix lines too: they apply to the next
    // primitive or group, in the order they are written, mixed with the "transform:" lines.
    // At time 0 every animation is at rest, so a scene renders as if they were not there.
    //
    //   animate: rotate RX RY RZ           degrees per second around the object's pivot
    //   animate: translate X Y Z           units per second
    //   animate: oscillate X Y Z PERIOD    back and forth: offset (X Y Z) * sin(2 pi t / PERIOD)
    //   animate: swing RX RY RZ PERIOD     pendulum: rotation (RX RY RZ) * sin(2 pi t / PERIOD)
    //   animate: pulse AMPLITUDE PERIOD    scale 1 + AMPLITUDE * sin(2 pi t / PERIOD), |AMPLITUDE| < 1
    //   animate: morph PARAM VALUE PERIOD  a parameter of the primitive (name taken from its usage,
    //                                      e.g. "power" for the Mandelbulb, "radius", "r") goes to
    //                                      VALUE and back once per PERIOD (primitives only)
    //   animate: flow SPEED                an .obj tube, a torus or a mobius (with wave / wireframe) slides along itself, SPEED in
    //                                      degrees of the curve per second (360 = the whole tube)
    //
    // A "group:" with a pivot and "animate: rotate" makes its content orbit around the pivot.
    struct Morph {
        std::string param;
        double target = 0.0;
        double period = 1.0;
    };

    // "animate: flow" is kept with the morphs (it is not a transform either), as the parameter
    // FLOW_PARAM, `target` holding the distance already travelled at the time of the scene (degrees).
    inline const char *const FLOW_PARAM = "flow";

    namespace Animation {
        // Applies one "animate:" line (given without the command) at `time`: rigid kinds are
        // added to `transform`, morphs are appended to `morphs`. Returns false and fills
        // `error` if the line is invalid. Shared by the scene parser and the editor.
        bool applyLine(const std::vector<std::string> &args, double time, Transform &transform,
            std::vector<Morph> &morphs, std::string &error);

        // Changes the numbers of a primitive line according to its morphs. `usage` is the
        // factory usage ("x y z scale power iterations r g b [alpha]"). False + `error` if a
        // parameter does not exist.
        bool applyMorphs(const std::vector<Morph> &morphs, const std::string &usage, double time,
            std::vector<double> &values, std::string &error);

        // The numbers of a primitive line with every morphed parameter at its target (the other
        // end of the movement), to check that the whole animation stays valid.
        bool targetValues(const std::vector<Morph> &morphs, const std::string &usage, std::vector<double> &values,
            std::string &error);

        // Index of a parameter in a usage string, or -1.
        int paramIndex(const std::string &usage, const std::string &param);
    }
}
