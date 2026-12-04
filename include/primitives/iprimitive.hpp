#pragma once

#include <algorithm>
#include <limits>
#include "../utility/math/math.hpp"
#include "../utility/ray.hpp"

namespace RayTracer {
    struct Material;
    namespace Gpu { class Encoder; }

    struct HitRecord {
        // Ray parameter of the hit: point = ray.origin + ray.direction * t
        // (in units of the ray direction as given, which is not always normalised).
        double t = 0.0;
        Math::Point3D point;
        Math::Vector3D normal;          // unit outward normal (face-forwarded by the Scene)
        Math::Vector4D color;           // RGBA (w = alpha / opacity)
        bool hit = false;
        bool frontFace = true;          // true if the ray enters the surface (set by the Scene)
        const Material *material = nullptr; // optional material (reflection, refraction, phong...)
    };

    // Axis-aligned bounding box, used by the BVH (space partitioning).
    struct AABB {
        Math::Point3D min;
        Math::Point3D max;

        AABB()
            : min(std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
                  std::numeric_limits<double>::infinity()),
              max(-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
                  -std::numeric_limits<double>::infinity())
        {
        }
        AABB(const Math::Point3D &a, const Math::Point3D &b) : AABB() { expand(a); expand(b); }

        void expand(const Math::Point3D &p)
        {
            min = Math::Point3D(std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z));
            max = Math::Point3D(std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z));
        }
        bool empty() const { return min.x > max.x; }
        // An empty box (nothing added yet) leaves this one unchanged
        void expand(const AABB &o)
        {
            if (o.empty())
                return;
            expand(o.min);
            expand(o.max);
        }

        Math::Point3D center() const
        {
            return Math::Point3D((min.x + max.x) / 2.0, (min.y + max.y) / 2.0, (min.z + max.z) / 2.0);
        }

        // Slab test: returns the entry distance (ray parameter) or -1 if the ray misses.
        double intersect(const Ray &ray, double maxT) const
        {
            double tmin = 0.0;
            double tmax = maxT;
            const double o[3] = {ray.origin.x, ray.origin.y, ray.origin.z};
            const double d[3] = {ray.direction.x, ray.direction.y, ray.direction.z};
            const double lo[3] = {min.x, min.y, min.z};
            const double hi[3] = {max.x, max.y, max.z};
            for (int i = 0; i < 3; ++i) {
                if (std::abs(d[i]) < 1e-300) {
                    if (o[i] < lo[i] || o[i] > hi[i])
                        return -1.0;
                    continue;
                }
                double inv = 1.0 / d[i];
                double t0 = (lo[i] - o[i]) * inv;
                double t1 = (hi[i] - o[i]) * inv;
                if (t0 > t1)
                    std::swap(t0, t1);
                tmin = std::max(tmin, t0);
                tmax = std::min(tmax, t1);
                if (tmax < tmin)
                    return -1.0;
            }
            return tmin;
        }
    };

    // Interface implemented by every primitive.
    class IPrimitive {
        public:
            virtual ~IPrimitive() = default;
            virtual HitRecord hit(const Ray &ray) const = 0;
            // Fills `box` and returns true if the primitive is bounded
            // (planes, infinite cylinders and cones are not).
            virtual bool boundingBox(AABB &) const { return false; }
            // Describes the primitive to the GPU raytracer (gpu/gpuscene.hpp). False: not supported,
            // the scene is rendered by the CPU.
            virtual bool encodeGpu(Gpu::Encoder &) const { return false; }
    };
}
