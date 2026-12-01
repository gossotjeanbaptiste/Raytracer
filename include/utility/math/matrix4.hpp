#pragma once

#include <cmath>
#include "vector3d.hpp"
#include "point3d.hpp"

namespace Math {
    // 4x4 homogeneous matrix used for affine transformations
    // (the last row is always 0 0 0 1).
    class Matrix4 {
        public:
            double m[4][4];

            Matrix4()
            {
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c)
                        m[r][c] = (r == c) ? 1.0 : 0.0;
            }

            static Matrix4 identity() { return Matrix4(); }

            static Matrix4 translation(const Vector3D &t)
            {
                Matrix4 res;
                res.m[0][3] = t.x;
                res.m[1][3] = t.y;
                res.m[2][3] = t.z;
                return res;
            }

            static Matrix4 scaling(const Vector3D &s)
            {
                Matrix4 res;
                res.m[0][0] = s.x;
                res.m[1][1] = s.y;
                res.m[2][2] = s.z;
                return res;
            }

            static Matrix4 rotationX(double degrees)
            {
                double a = degrees * M_PI / 180.0;
                Matrix4 res;
                res.m[1][1] = std::cos(a); res.m[1][2] = -std::sin(a);
                res.m[2][1] = std::sin(a); res.m[2][2] = std::cos(a);
                return res;
            }

            static Matrix4 rotationY(double degrees)
            {
                double a = degrees * M_PI / 180.0;
                Matrix4 res;
                res.m[0][0] = std::cos(a); res.m[0][2] = std::sin(a);
                res.m[2][0] = -std::sin(a); res.m[2][2] = std::cos(a);
                return res;
            }

            static Matrix4 rotationZ(double degrees)
            {
                double a = degrees * M_PI / 180.0;
                Matrix4 res;
                res.m[0][0] = std::cos(a); res.m[0][1] = -std::sin(a);
                res.m[1][0] = std::sin(a); res.m[1][1] = std::cos(a);
                return res;
            }

            // Rotation around X, then Y, then Z (degrees).
            static Matrix4 rotation(const Vector3D &degrees)
            {
                return rotationZ(degrees.z) * rotationY(degrees.y) * rotationX(degrees.x);
            }

            // x' = x + xy*y + xz*z ; y' = yx*x + y + yz*z ; z' = zx*x + zy*y + z
            static Matrix4 shear(double xy, double xz, double yx, double yz, double zx, double zy)
            {
                Matrix4 res;
                res.m[0][1] = xy; res.m[0][2] = xz;
                res.m[1][0] = yx; res.m[1][2] = yz;
                res.m[2][0] = zx; res.m[2][1] = zy;
                return res;
            }

            Matrix4 operator*(const Matrix4 &o) const
            {
                Matrix4 res;
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c) {
                        double sum = 0.0;
                        for (int k = 0; k < 4; ++k)
                            sum += m[r][k] * o.m[k][c];
                        res.m[r][c] = sum;
                    }
                return res;
            }

            Point3D transformPoint(const Point3D &p) const
            {
                return Point3D(
                    m[0][0] * p.x + m[0][1] * p.y + m[0][2] * p.z + m[0][3],
                    m[1][0] * p.x + m[1][1] * p.y + m[1][2] * p.z + m[1][3],
                    m[2][0] * p.x + m[2][1] * p.y + m[2][2] * p.z + m[2][3]
                );
            }

            // Directions ignore the translation part.
            Vector3D transformVector(const Vector3D &v) const
            {
                return Vector3D(
                    m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
                    m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                    m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z
                );
            }

            double determinant3() const
            {
                return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
                     - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
                     + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
            }

            // Inverse of an affine matrix (assumes the 3x3 part is invertible).
            Matrix4 inverseAffine() const
            {
                double det = determinant3();
                Matrix4 inv;
                double id = 1.0 / det;
                inv.m[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * id;
                inv.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
                inv.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
                inv.m[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * id;
                inv.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
                inv.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
                inv.m[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * id;
                inv.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
                inv.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
                Vector3D t(m[0][3], m[1][3], m[2][3]);
                Vector3D it = inv.transformVector(t);
                inv.m[0][3] = -it.x;
                inv.m[1][3] = -it.y;
                inv.m[2][3] = -it.z;
                return inv;
            }

            Matrix4 transposed() const
            {
                Matrix4 res;
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c)
                        res.m[r][c] = m[c][r];
                return res;
            }
    };
}
