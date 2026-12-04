#include "materials/planet.hpp"
#include "gpu/gpuscene.hpp"
#include "materials/material.hpp"
#include "materials/texture.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <stdexcept>

using namespace RayTracer;
using Math::Vector3D;

namespace {
    // Width of the maps (height = half): enough for a sphere filling a 1080p image
    const int MAP_WIDTH = 1024;

    // Fractal noise around 0 (roughly -0.7..0.7), sampled at p
    double fbm(const Vector3D &p, int octaves)
    {
        double sum = 0.0, amplitude = 1.0, frequency = 1.0, norm = 0.0;
        for (int i = 0; i < octaves; ++i) {
            sum += amplitude * PerlinTexture::noise(p.x * frequency, p.y * frequency, p.z * frequency);
            norm += amplitude;
            amplitude *= 0.5;
            frequency *= 2.0;
        }
        return sum / norm;
    }

    double smooth(double edge0, double edge1, double x)
    {
        double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }

    Vector3D mix(const Vector3D &a, const Vector3D &b, double t)
    {
        return a * (1.0 - t) + b * t;
    }

    // Light and dark bands along the latitude, bent by turbulence (gas giants). y = sin(latitude).
    double bands(const Vector3D &d, double count, double warp, double seed)
    {
        double bend = warp * fbm(d * 3.0 + Vector3D(seed, 0, 0), 5);
        return 0.5 + 0.5 * std::sin(d.y * count + bend + 1.7 * std::sin(d.y * count * 0.37 + seed));
    }

    // Rocky ground with craters (Moon, Mercury): `dark` seas, `light` highlands
    Vector3D cratered(const Vector3D &d, const Vector3D &dark, const Vector3D &light, double seas, double seed)
    {
        double sea = smooth(seas - 0.08, seas + 0.08, fbm(d * 1.6 + Vector3D(seed, 0, 0), 4));
        Vector3D c = mix(light, dark, sea);
        // Crater rims: the creases of the noise are thin bright rings, their insides slightly darker
        double rims = 0.0;
        for (double f : {6.0, 13.0, 27.0}) {
            double n = std::abs(PerlinTexture::noise(d.x * f + seed, d.y * f, d.z * f));
            rims += (1.0 - smooth(0.0, 0.12, n)) * 0.35 - smooth(0.12, 0.5, n) * 0.08;
        }
        double grain = fbm(d * 40.0, 3) * 0.12;
        return c * (1.0 + rims * 0.6 + grain);
    }

    Vector3D sun(const Vector3D &d)
    {
        double cells = fbm(d * 18.0, 4);
        double spots = smooth(0.42, 0.5, fbm(d * 2.5 + Vector3D(9, 0, 0), 4)) * smooth(0.6, 0.2, std::abs(d.y));
        Vector3D c = mix(Vector3D(255, 120, 10), Vector3D(255, 230, 120), 0.5 + cells * 1.4);
        return mix(c, Vector3D(120, 40, 5), spots * 0.8);
    }

    Vector3D mercury(const Vector3D &d)
    {
        return cratered(d, Vector3D(95, 88, 82), Vector3D(165, 155, 145), 0.25, 3.0);
    }

    Vector3D venus(const Vector3D &d)
    {
        Vector3D warped = d + Vector3D(fbm(d * 2.0, 4), 0, fbm(d * 2.0 + Vector3D(5, 5, 5), 4)) * 0.8;
        double t = 0.5 + 0.5 * std::sin(warped.y * 7.0 + 3.0 * fbm(warped * 3.0, 5));
        return mix(Vector3D(240, 215, 160), Vector3D(195, 150, 90), t * 0.8);
    }

    Vector3D moon(const Vector3D &d)
    {
        return cratered(d, Vector3D(80, 80, 82), Vector3D(170, 170, 168), 0.08, 11.0);
    }

    Vector3D earth(const Vector3D &d)
    {
        double lat = std::abs(d.y);
        double height = fbm(d * 1.8 + Vector3D(4.3, 1.1, 0.0), 7);
        Vector3D c;
        if (height < 0.04) {
            c = mix(Vector3D(8, 28, 80), Vector3D(30, 95, 165), smooth(-0.3, 0.04, height));
        } else {
            double dry = fbm(d * 3.0 + Vector3D(0, 7, 0), 4) + 0.6 * (1.0 - smooth(0.1, 0.45, std::abs(lat - 0.4)));
            Vector3D ground = mix(Vector3D(45, 105, 40), Vector3D(195, 165, 105), smooth(0.25, 0.55, dry));
            c = mix(ground, Vector3D(115, 95, 75), smooth(0.25, 0.45, height));
            if (lat > 0.75)
                c = mix(c, Vector3D(70, 85, 55), smooth(0.75, 0.85, lat)); // tundra
        }
        double ice = smooth(0.86, 0.9, lat + 0.06 * fbm(d * 6.0, 3));
        c = mix(c, Vector3D(240, 245, 250), ice);
        double clouds = smooth(0.08, 0.35, fbm(d * 3.2 + Vector3D(20, 0, 0), 6));
        return mix(c, Vector3D(250, 250, 250), clouds * 0.85);
    }

    Vector3D mars(const Vector3D &d)
    {
        double n = fbm(d * 2.0 + Vector3D(2, 0, 0), 6);
        Vector3D c = mix(Vector3D(200, 105, 55), Vector3D(110, 55, 35), smooth(0.0, 0.3, n));
        c = c * (1.0 + fbm(d * 12.0, 4) * 0.25);
        double cap = smooth(0.9, 0.93, std::abs(d.y) + 0.04 * fbm(d * 8.0, 3));
        return mix(c, Vector3D(245, 240, 235), cap);
    }

    Vector3D jupiter(const Vector3D &d)
    {
        double t = bands(d, 22.0, 2.5, 1.0);
        double hue = bands(d, 9.0, 1.5, 4.0);
        Vector3D light = mix(Vector3D(235, 225, 205), Vector3D(225, 200, 160), hue);
        Vector3D dark = mix(Vector3D(170, 115, 75), Vector3D(140, 95, 70), hue);
        Vector3D c = mix(dark, light, t);
        // Great Red Spot: an oval at 22 degrees south, facing -Z (the default camera), swirls bent by the noise
        double lon = std::atan2(d.z, d.x), lat = std::asin(std::clamp(d.y, -1.0, 1.0));
        double dx = (lon + M_PI / 2.0) / 0.28, dy = (lat + 0.38) / 0.12;
        double r = std::sqrt(dx * dx + dy * dy) + 0.25 * fbm(d * 10.0, 3);
        Vector3D spot = mix(Vector3D(200, 85, 55), Vector3D(225, 150, 110), 0.5 + 0.5 * std::sin(r * 9.0));
        return mix(c, spot, 1.0 - smooth(0.8, 1.05, r));
    }

    Vector3D saturn(const Vector3D &d)
    {
        double t = bands(d, 26.0, 1.2, 2.0);
        return mix(Vector3D(185, 150, 100), Vector3D(235, 215, 165), t * 0.8 + 0.2 * smooth(0.0, 0.6, std::abs(d.y)));
    }

    Vector3D uranus(const Vector3D &d)
    {
        double t = bands(d, 14.0, 0.6, 3.0);
        return mix(Vector3D(150, 205, 215), Vector3D(185, 230, 235), t * 0.35);
    }

    Vector3D neptune(const Vector3D &d)
    {
        double t = bands(d, 16.0, 1.5, 5.0);
        Vector3D c = mix(Vector3D(40, 70, 180), Vector3D(75, 120, 225), t);
        double streaks = smooth(0.25, 0.45, fbm(Vector3D(d.x * 2.0, d.y * 25.0, d.z * 2.0), 4));
        c = mix(c, Vector3D(220, 230, 250), streaks * 0.6);
        double lon = std::atan2(d.z, d.x), lat = std::asin(std::clamp(d.y, -1.0, 1.0));
        double dx = (lon + 1.1) / 0.25, dy = (lat + 0.35) / 0.1;
        return mix(c, Vector3D(20, 35, 110), (1.0 - smooth(0.7, 1.0, std::sqrt(dx * dx + dy * dy))) * 0.8);
    }

    using Painter = Vector3D (*)(const Vector3D &);

    const std::map<std::string, Painter> &painters()
    {
        static const std::map<std::string, Painter> table = {{"sun", sun}, {"mercury", mercury}, {"venus", venus},
            {"earth", earth}, {"moon", moon}, {"mars", mars}, {"jupiter", jupiter}, {"saturn", saturn},
            {"uranus", uranus}, {"neptune", neptune}};
        return table;
    }

    // Equirectangular map, laid out like MaterialPrimitive's spherical mapping:
    // u = 0.5 + atan2(z, x) / 2pi, v = 0.5 + asin(y) / pi, v = 0 at the bottom row
    std::shared_ptr<Image> paint(Painter painter)
    {
        const int w = MAP_WIDTH, h = MAP_WIDTH / 2;
        std::vector<Vector3D> pixels(static_cast<std::size_t>(w) * h);
        for (int row = 0; row < h; ++row) {
            double lat = (0.5 - (row + 0.5) / h) * M_PI;
            for (int col = 0; col < w; ++col) {
                double lon = ((col + 0.5) / w - 0.5) * 2.0 * M_PI;
                Vector3D d(std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon));
                Vector3D c = painter(d);
                pixels[static_cast<std::size_t>(row) * w + col] = Vector3D(std::clamp(c.x, 0.0, 255.0),
                    std::clamp(c.y, 0.0, 255.0), std::clamp(c.z, 0.0, 255.0));
            }
        }
        return Image::fromPixels(w, h, std::move(pixels));
    }
}

namespace {
    // Flat rings around the local Y axis: a radial profile of colour and opacity, looked up per hit
    class PlanetRings : public IPrimitive {
        public:
            PlanetRings(const std::vector<RingBand> &bands, const Math::Point3D &center, double radius)
                : center(center), radius(radius), first(bands.front().inner), last(bands.back().outer)
            {
                profile.resize(SAMPLES);
                for (std::size_t i = 0; i < SAMPLES; ++i) {
                    double r = first + (last - first) * (i + 0.5) / SAMPLES;
                    Math::Vector4D &p = profile[i];
                    p = Math::Vector4D(0, 0, 0, 0);
                    for (const RingBand &b : bands)
                        if (r >= b.inner && r < b.outer) {
                            // Ringlets: the opacity and the shade change along the radius
                            double o = b.opacity * std::clamp(0.75 + 0.6 * PerlinTexture::noise(r * 90.0, 1.3, 7.1), 0.0, 1.0);
                            double shade = 0.9 + 0.2 * PerlinTexture::noise(r * 35.0, 3.3, 1.7);
                            p = Math::Vector4D(b.color.x * shade, b.color.y * shade, b.color.z * shade, o);
                        }
                }
            }

            HitRecord hit(const Ray &ray) const override
            {
                HitRecord record;
                if (std::abs(ray.direction.y) < 1e-12)
                    return record;
                double t = (center.y - ray.origin.y) / ray.direction.y;
                if (t * ray.direction.length() < 1e-4)
                    return record;
                Math::Point3D p = ray.origin + ray.direction * t;
                double r = std::sqrt((p.x - center.x) * (p.x - center.x) + (p.z - center.z) * (p.z - center.z)) / radius;
                if (r < first || r >= last)
                    return record;
                const Math::Vector4D &c = profile[std::min(SAMPLES - 1,
                    static_cast<std::size_t>((r - first) / (last - first) * SAMPLES))];
                if (c.w < 0.01)
                    return record; // a gap: the ray goes through
                record.hit = true;
                record.t = t;
                record.point = p;
                record.normal = Math::Vector3D(0, ray.direction.y > 0 ? -1.0 : 1.0, 0);
                record.color = Math::Vector4D(std::min(c.x, 255.0), std::min(c.y, 255.0), std::min(c.z, 255.0), c.w);
                record.material = &OWN; // keeps these colours under the planet's texture
                return record;
            }

            bool boundingBox(AABB &box) const override
            {
                Math::Vector3D half(last * radius, 1e-3, last * radius);
                box = AABB(center - half, center + half);
                return true;
            }

            bool encodeGpu(Gpu::Encoder &encoder) const override
            {
                AABB box;
                boundingBox(box);
                int offset = encoder.addProfile(profile);
                return encoder.addObject(Gpu::RINGS, Math::Vector4D(0, 0, 0, 1),
                    {center.x, center.y, center.z, radius, first, last, static_cast<double>(offset),
                        static_cast<double>(SAMPLES)}, true, box, true);
            }

        private:
            static constexpr std::size_t SAMPLES = 4096;
            static const Material OWN;
            Math::Point3D center;
            double radius;
            double first;
            double last;
            std::vector<Math::Vector4D> profile;
    };
    const Material PlanetRings::OWN;
}

const std::vector<RingBand> &RayTracer::planetRingBands(const std::string &name)
{
    static const std::map<std::string, std::vector<RingBand>> rings = {
        {"saturn", {{1.11, 1.24, Vector3D(120, 110, 100), 0.06}, {1.24, 1.53, Vector3D(150, 135, 115), 0.25},
            {1.53, 1.95, Vector3D(225, 205, 170), 0.9}, {1.95, 2.03, Vector3D(120, 110, 95), 0.04},
            {2.03, 2.21, Vector3D(205, 190, 160), 0.65}, {2.215, 2.27, Vector3D(200, 185, 155), 0.55},
            {2.32, 2.335, Vector3D(220, 210, 190), 0.5}}},
        {"uranus", {{1.64, 1.66, Vector3D(150, 160, 170), 0.35}, {1.72, 1.735, Vector3D(150, 160, 170), 0.35},
            {1.84, 1.86, Vector3D(150, 160, 170), 0.4}, {1.95, 2.0, Vector3D(180, 190, 200), 0.65}}},
        {"neptune", {{1.69, 1.71, Vector3D(140, 140, 150), 0.3}, {2.15, 2.17, Vector3D(140, 140, 150), 0.25},
            {2.53, 2.55, Vector3D(160, 160, 170), 0.45}}},
        {"jupiter", {{1.72, 1.81, Vector3D(170, 150, 130), 0.15}}}};
    static const std::vector<RingBand> none;
    auto it = rings.find(name);
    return it == rings.end() ? none : it->second;
}

std::shared_ptr<IPrimitive> RayTracer::planetRings(const std::string &name, const Math::Point3D &center, double radius)
{
    const std::vector<RingBand> &bands = planetRingBands(name);
    if (bands.empty())
        return nullptr;
    return std::make_shared<PlanetRings>(bands, center, radius);
}

const std::vector<std::string> &RayTracer::planetNames()
{
    static const std::vector<std::string> names = {"sun", "mercury", "venus", "earth", "moon", "mars", "jupiter",
        "saturn", "uranus", "neptune"};
    return names;
}

std::shared_ptr<Image> RayTracer::planetImage(const std::string &name)
{
    auto painter = painters().find(name);
    if (painter == painters().end())
        throw std::runtime_error("unknown planet '" + name + "' (sun, mercury, venus, earth, moon, mars, jupiter, "
            "saturn, uranus or neptune)");
    static std::mutex lock;
    static std::map<std::string, std::shared_ptr<Image>> made;
    std::lock_guard<std::mutex> guard(lock);
    std::shared_ptr<Image> &image = made[name];
    if (!image)
        image = paint(painter->second);
    return image;
}

std::shared_ptr<Image> RayTracer::loadTextureImage(const std::string &path)
{
    static const std::string PREFIX = "planet:";
    if (path.compare(0, PREFIX.size(), PREFIX) == 0)
        return planetImage(path.substr(PREFIX.size()));
    return Image::loadPPM(path);
}
