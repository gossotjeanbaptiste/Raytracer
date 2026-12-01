#include "utility/scene.hpp"
#include <algorithm>

using namespace RayTracer;

void Scene::addPrimitive(std::shared_ptr<IPrimitive> prim)
{
    primitives.push_back(std::move(prim));
}

void Scene::addLight(std::shared_ptr<ILight> light)
{
    lights.push_back(std::move(light));
}

void Scene::setBackgroundColor(const Math::Vector3D &color)
{
    backgroundColor = color;
}

HitRecord Scene::raycast(const Ray &ray) const
{
    HitRecord closest;
    closest.hit = false;
    closest.t = 1e30;

    for (const auto &prim : primitives) {
        HitRecord record = prim->hit(ray);
        if (record.hit && record.t < closest.t)
            closest = record;
    }
    return closest;
}

double Scene::transmittance(const Ray &ray, double maxDistance) const
{
    double transmitted = 1.0;
    Ray current = ray;
    double travelled = 0.0;

    for (int i = 0; i < MAX_DEPTH; ++i) {
        HitRecord blocker = raycast(current);
        if (!blocker.hit || travelled + blocker.t >= maxDistance)
            return transmitted;
        transmitted *= (1.0 - blocker.color.w);
        if (transmitted < 1e-3)
            return 0.0;
        travelled += blocker.t + SHADOW_EPSILON;
        current = Ray(blocker.point + current.direction * SHADOW_EPSILON, current.direction);
    }
    return transmitted;
}

Math::Vector3D Scene::computeLighting(const HitRecord &record) const
{
    Math::Vector3D light(0, 0, 0);
    for (const auto &source : lights)
        light += source->illuminate(record, *this);
    return light;
}

Math::Vector3D Scene::traceRay(const Ray &ray, int depth) const
{
    if (depth <= 0)
        return backgroundColor;

    HitRecord record = raycast(ray);
    if (!record.hit)
        return backgroundColor;

    // Face-forward: always shade the side of the surface facing the viewer.
    if (record.normal.dot(ray.direction) > 0.0)
        record.normal *= -1.0;

    // Light colour (0..255 per channel) modulated by the flat material colour.
    Math::Vector3D light = computeLighting(record);
    Math::Vector3D color(
        std::min(255.0, light.x * record.color.x / 255.0),
        std::min(255.0, light.y * record.color.y / 255.0),
        std::min(255.0, light.z * record.color.z / 255.0)
    );

    double alpha = record.color.w;
    if (alpha < 0.999) {
        Ray continued(record.point + ray.direction * SHADOW_EPSILON, ray.direction);
        Math::Vector3D behind = traceRay(continued, depth - 1);
        color = behind * (1.0 - alpha) + color * alpha;
    }
    return color;
}
