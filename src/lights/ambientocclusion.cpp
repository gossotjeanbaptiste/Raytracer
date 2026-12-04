#include "lights/ambientocclusion.hpp"
#include "gpu/gpuscene.hpp"
#include "utility/scene.hpp"
#include <random>

using namespace RayTracer;

AmbientOcclusion::AmbientOcclusion(double intens, const Math::Vector3D &col, int numSamples, double maxDist)
    : intensity(intens), color(col), samples(numSamples), maxDistance(maxDist)
{
}

Math::Vector3D AmbientOcclusion::randomHemisphereDirection(const Math::Vector3D &normal)
{
    // One generator per thread: no data race and no lock contention.
    thread_local std::mt19937 generator(std::random_device{}());
    std::uniform_real_distribution<double> dist(-1.0, 1.0);
    Math::Vector3D dir;
    double lengthSq = 0.0;
    do {
        dir = Math::Vector3D(dist(generator), dist(generator), dist(generator));
        lengthSq = dir.dot(dir);
    } while (lengthSq > 1.0 || lengthSq < 1e-12);
    dir /= std::sqrt(lengthSq);
    if (dir.dot(normal) < 0.0)
        dir *= -1.0;
    return dir;
}

double AmbientOcclusion::calculateOcclusion(const HitRecord &hit, const Scene &scene) const
{
    if (samples <= 0)
        return 1.0;
    int occluded = 0;
    for (int i = 0; i < samples; ++i) {
        Ray testRay(hit.point + hit.normal * Scene::SHADOW_EPSILON, randomHemisphereDirection(hit.normal));
        HitRecord blocker = scene.raycast(testRay);
        if (blocker.hit && blocker.t < maxDistance)
            ++occluded;
    }
    return 1.0 - static_cast<double>(occluded) / samples;
}

LightContribution AmbientOcclusion::illuminate(const HitRecord &hit, const Scene &scene,
    const Math::Vector3D &) const
{
    return LightContribution(color * (intensity * calculateOcclusion(hit, scene)), Math::Vector3D(0, 0, 0));
}

bool AmbientOcclusion::encodeGpu(Gpu::Encoder &encoder) const
{
    return encoder.addLight(Gpu::OCCLUSION, color * intensity, Math::Vector3D(0, 0, 0), samples, maxDistance);
}
