#pragma once

#include <algorithm>
#include <cmath>
#include "../utility/math/math.hpp"

namespace RayTracer {
    // Shared tools for surfaces defined by an equation f(p) = 0 (torus, tanglecube, Möbius strip).
    // All functions work with a ray origin `o` relative to the object centre and a unit direction `d`.
    namespace Implicit {
        // Entry / exit distances of the ray in a sphere of radius `radius` centred on the origin.
        inline bool boundingSphere(const Math::Vector3D &o, const Math::Vector3D &d, double radius,
            double minT, double &tStart, double &tEnd)
        {
            double b = o.dot(d);
            double c = o.dot(o) - radius * radius;
            double disc = b * b - c;
            if (disc < 0.0)
                return false;
            double sq = std::sqrt(disc);
            tStart = std::max(-b - sq, minT);
            tEnd = -b + sq;
            return tEnd > tStart;
        }

        // Marches along the ray with a fixed step, refines each sign change of f with
        // bisection and returns the first root accepted by `accept` (or -1).
        // Rejected roots do not stop the search (needed for the bounded Möbius strip).
        template <typename F, typename Accept>
        double march(const F &f, const Math::Vector3D &o, const Math::Vector3D &d,
            double tStart, double tEnd, double step, const Accept &accept)
        {
            int steps = std::clamp(static_cast<int>(std::ceil((tEnd - tStart) / step)), 8, 4000);
            step = (tEnd - tStart) / steps;
            double prevT = tStart;
            double prevF = f(o + d * prevT);
            for (int i = 1; i <= steps; ++i) {
                double t = tStart + step * i;
                double value = f(o + d * t);
                if ((prevF > 0.0) != (value > 0.0)) {
                    double lo = prevT;
                    double hi = t;
                    double flo = prevF;
                    for (int k = 0; k < 40; ++k) {
                        double mid = 0.5 * (lo + hi);
                        double fmid = f(o + d * mid);
                        if ((fmid > 0.0) == (flo > 0.0)) {
                            lo = mid;
                            flo = fmid;
                        } else {
                            hi = mid;
                        }
                    }
                    double root = 0.5 * (lo + hi);
                    if (accept(o + d * root))
                        return root;
                }
                prevT = t;
                prevF = value;
            }
            return -1.0;
        }

        inline bool acceptAll(const Math::Vector3D &) { return true; }
    }
}
