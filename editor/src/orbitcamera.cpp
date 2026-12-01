#include "editor/orbitcamera.hpp"
#include "editor/editing.hpp"
#include <algorithm>
#include <cmath>

using namespace Editor;

namespace {
    const double PI = 3.14159265358979323846;

    double dot3(const double a[3], const double b[3])
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    void cross3(const double a[3], const double b[3], double out[3])
    {
        out[0] = a[1] * b[2] - a[2] * b[1];
        out[1] = a[2] * b[0] - a[0] * b[2];
        out[2] = a[0] * b[1] - a[1] * b[0];
    }

    void normalize3(double v[3])
    {
        double l = std::sqrt(dot3(v, v));
        if (l > 1e-12)
            for (int i = 0; i < 3; ++i)
                v[i] /= l;
    }
}

void OrbitCamera::setFromScene(const ViewCamera &cam, double focus)
{
    scene = cam;
    exactScene = true;
    fov = cam.fov;
    pitch = std::asin(std::clamp(-cam.forward[1], -1.0, 1.0));
    yaw = std::atan2(cam.forward[0], cam.forward[2]);
    distance = std::max(focus, 0.5);
    for (int i = 0; i < 3; ++i)
        target[i] = cam.position[i] + cam.forward[i] * distance;
}

void OrbitCamera::frame(const RayTracer::AABB &box)
{
    if (!(box.min.x <= box.max.x))
        return;
    Math::Point3D c = box.center();
    Math::Vector3D half = (box.max - box.min) / 2.0;
    double radius = std::max(half.length(), 0.1);
    target[0] = c.x;
    target[1] = c.y;
    target[2] = c.z;
    distance = radius / std::sin(fov * PI / 360.0) * 1.1;
    exactScene = false;
}

void OrbitCamera::orbit(double dx, double dy)
{
    yaw += dx * 0.006;
    pitch = std::clamp(pitch + dy * 0.006, -1.55, 1.55);
    exactScene = false;
}

void OrbitCamera::pan(double dx, double dy)
{
    double eye[3], r[3], u[3], f[3];
    basis(eye, r, u, f);
    double k = distance * 0.0015;
    for (int i = 0; i < 3; ++i)
        target[i] += (-r[i] * dx + u[i] * dy) * k;
    exactScene = false;
}

void OrbitCamera::zoom(double steps)
{
    distance = std::clamp(distance * std::pow(0.88, steps), 0.05, 5000.0);
    exactScene = false;
}

void OrbitCamera::basis(double eye[3], double right[3], double up[3], double forward[3]) const
{
    if (exactScene) {
        for (int i = 0; i < 3; ++i) {
            eye[i] = scene.position[i];
            right[i] = scene.right[i];
            up[i] = scene.up[i];
            forward[i] = scene.forward[i];
        }
        return;
    }
    forward[0] = std::sin(yaw) * std::cos(pitch);
    forward[1] = -std::sin(pitch);
    forward[2] = std::cos(yaw) * std::cos(pitch);
    const double worldUp[3] = {0, 1, 0};
    cross3(worldUp, forward, right); // left-handed: +X right, +Y up, +Z forward
    normalize3(right);
    cross3(forward, right, up);
    for (int i = 0; i < 3; ++i)
        eye[i] = target[i] - forward[i] * distance;
}

void OrbitCamera::ray(double ndcX, double ndcY, double aspect, double origin[3], double direction[3]) const
{
    double r[3], u[3], f[3];
    basis(origin, r, u, f);
    double t = std::tan(fov * PI / 360.0);
    for (int i = 0; i < 3; ++i)
        direction[i] = f[i] + r[i] * ndcX * t * aspect + u[i] * ndcY * t;
    normalize3(direction);
}

Frustum OrbitCamera::frustum(double aspect, double nearZ, double farZ) const
{
    Frustum f;
    basis(f.eye, f.right, f.up, f.forward);
    f.tanY = std::tan(fov * PI / 360.0);
    f.tanX = f.tanY * aspect;
    f.nearZ = nearZ;
    f.farZ = farZ;
    return f;
}

bool Frustum::visible(const RayTracer::AABB &box) const
{
    if (!(box.min.x <= box.max.x))
        return false;
    // Corners in camera space
    double c[8][3];
    for (int i = 0; i < 8; ++i) {
        double p[3] = {((i & 1) ? box.max.x : box.min.x) - eye[0], ((i & 2) ? box.max.y : box.min.y) - eye[1],
            ((i & 4) ? box.max.z : box.min.z) - eye[2]};
        c[i][0] = dot3(p, right);
        c[i][1] = dot3(p, up);
        c[i][2] = dot3(p, forward);
    }
    // For each plane: if all 8 corners are outside, the box cannot be seen.
    auto allOutside = [&](auto outside) {
        for (const auto &corner : c)
            if (!outside(corner))
                return false;
        return true;
    };
    if (allOutside([&](const double *q) { return q[2] < nearZ; }))
        return false;
    if (allOutside([&](const double *q) { return q[2] > farZ; }))
        return false;
    if (allOutside([&](const double *q) { return q[0] < -q[2] * tanX; }))
        return false;
    if (allOutside([&](const double *q) { return q[0] > q[2] * tanX; }))
        return false;
    if (allOutside([&](const double *q) { return q[1] < -q[2] * tanY; }))
        return false;
    if (allOutside([&](const double *q) { return q[1] > q[2] * tanY; }))
        return false;
    return true;
}

std::vector<std::string> OrbitCamera::cameraArgs(int width, int height) const
{
    double eye[3], r[3], u[3], f[3];
    basis(eye, r, u, f);
    // The engine builds forward = Ry(ry) * Rx(rx) * (0, 0, 1) = (cos rx sin ry, -sin rx, cos rx cos ry)
    double rx = std::asin(std::clamp(-f[1], -1.0, 1.0)) * 180.0 / PI;
    double ry = std::atan2(f[0], f[2]) * 180.0 / PI;
    return {formatNumber(eye[0]), formatNumber(eye[1]), formatNumber(eye[2]), formatNumber(fov),
        std::to_string(width), std::to_string(height), formatNumber(rx), formatNumber(ry), "0"};
}
