#include "utility/scene.hpp"
#include "materials/material.hpp"
#include <algorithm>
#include <cmath>

using namespace RayTracer;

void Scene::addPrimitive(std::shared_ptr<IPrimitive> prim)
{
    primitives.push_back(std::move(prim));
    root.reset();
}

void Scene::addLight(std::shared_ptr<ILight> light)
{
    lights.push_back(std::move(light));
}

void Scene::setBackgroundColor(const Math::Vector3D &color)
{
    backgroundColor = color;
}

void Scene::build(bool useBVH)
{
    root = std::make_shared<Group>(primitives, useBVH);
}

HitRecord Scene::raycast(const Ray &ray) const
{
    if (root)
        return root->hit(ray);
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

Math::Vector3D Scene::shadeSurface(const HitRecord &record, const Math::Vector3D &toViewer) const
{
    if (record.material != nullptr && record.material->emissive)
        return Math::Vector3D(record.color.x, record.color.y, record.color.z);
    Math::Vector3D diffuse(0, 0, 0);
    Math::Vector3D specular(0, 0, 0);
    for (const auto &source : lights) {
        LightContribution c = source->illuminate(record, *this, toViewer);
        diffuse += c.diffuse;
        specular += c.specular;
    }
    // Diffuse light (0..255 per channel) modulated by the surface colour, plus the highlight.
    return Math::Vector3D(
        std::min(255.0, diffuse.x * record.color.x / 255.0 + specular.x),
        std::min(255.0, diffuse.y * record.color.y / 255.0 + specular.y),
        std::min(255.0, diffuse.z * record.color.z / 255.0 + specular.z)
    );
}

static Math::Vector3D reflect(const Math::Vector3D &dir, const Math::Vector3D &normal)
{
    return dir - normal * (2.0 * dir.dot(normal));
}

Math::Vector3D Scene::traceRay(const Ray &ray, int depth) const
{
    if (depth <= 0)
        return backgroundColor;

    HitRecord record = raycast(ray);
    if (!record.hit)
        return backgroundColor;

    Math::Vector3D dir = ray.direction / ray.direction.length();
    // Face-forward: always shade the side of the surface facing the viewer,
    // but remember whether the ray enters or leaves the object (needed by refraction).
    record.frontFace = record.normal.dot(dir) < 0.0;
    if (!record.frontFace)
        record.normal *= -1.0;
    const Math::Vector3D &n = record.normal;
    const Material *material = record.material;

    Math::Vector3D color = shadeSurface(record, dir * -1.0);

    // Transparency (alpha) and refraction
    double alpha = record.color.w;
    if (alpha < 0.999) {
        Ray next(record.point + dir * SHADOW_EPSILON, dir);
        if (material != nullptr && material->refractionIndex > 0.0) {
            // Snell-Descartes: n1 sin(i) = n2 sin(t)
            double eta = record.frontFace ? 1.0 / material->refractionIndex : material->refractionIndex;
            double cosI = -dir.dot(n);
            double k = 1.0 - eta * eta * (1.0 - cosI * cosI);
            if (k < 0.0) {
                // Total internal reflection
                next = Ray(record.point + n * SHADOW_EPSILON, reflect(dir, n));
            } else {
                Math::Vector3D refracted = dir * eta + n * (eta * cosI - std::sqrt(k));
                next = Ray(record.point - n * SHADOW_EPSILON, refracted / refracted.length());
            }
        }
        Math::Vector3D behind = traceRay(next, depth - 1);
        color = behind * (1.0 - alpha) + color * alpha;
    }

    // Mirror reflection
    if (material != nullptr && material->reflection > 0.0) {
        Ray mirror(record.point + n * SHADOW_EPSILON, reflect(dir, n));
        Math::Vector3D reflected = traceRay(mirror, depth - 1);
        color = color * (1.0 - material->reflection) + reflected * material->reflection;
    }
    return color;
}
