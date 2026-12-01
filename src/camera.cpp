#include "utility/camera.hpp"
#include <cmath>

using namespace RayTracer;

static Math::Vector3D rotateXYZ(const Math::Vector3D &v, const Math::Vector3D &rotation)
{
    return v.rotateX(rotation.x).rotateY(rotation.y).rotateZ(rotation.z);
}

Camera::Camera()
    : Camera(Math::Point3D(0, 0, 0), Math::Vector3D(0, 0, 0), 72.0, 16.0 / 9.0)
{
}

Camera::Camera(const Math::Point3D &position, const Math::Vector3D &rotation,
    double fovDegrees, double aspectRatio)
    : origin(position),
      screen(Math::Point3D(0, 0, 0), Math::Vector3D(1, 0, 0), Math::Vector3D(0, 1, 0))
{
    // fovDegrees is the vertical field of view.
    double viewportHeight = 2.0 * std::tan(fovDegrees * M_PI / 360.0);
    double viewportWidth = viewportHeight * aspectRatio;

    Math::Vector3D forward = rotateXYZ(Math::Vector3D(0, 0, 1), rotation);
    Math::Vector3D right = rotateXYZ(Math::Vector3D(1, 0, 0), rotation);
    Math::Vector3D up = rotateXYZ(Math::Vector3D(0, 1, 0), rotation);

    Math::Vector3D horizontal = right * viewportWidth;
    Math::Vector3D vertical = up * viewportHeight;
    Math::Point3D bottomLeft = position + forward - horizontal / 2.0 - vertical / 2.0;
    screen = Rectangle3D(bottomLeft, horizontal, vertical);
}
