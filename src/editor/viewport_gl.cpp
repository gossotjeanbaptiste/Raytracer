// Viewport helpers: 4x4 matrices (view, projections, cube faces), shader compilation, texture arrays.
#include "editor/viewport_internal.hpp"
#include <cmath>

namespace Editor::ViewportDetail {
    // ---- Small row-major 4x4 helpers (uploaded with transpose = GL_TRUE) ----

    M4 mul(const M4 &a, const M4 &b)
    {
        M4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) {
                double s = 0;
                for (int k = 0; k < 4; ++k)
                    s += a.m[i][k] * b.m[k][j];
                r.m[i][j] = s;
            }
        return r;
    }

    void toFloat(const M4 &a, float out[16])
    {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                out[i * 4 + j] = static_cast<float>(a.m[i][j]);
    }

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

    // Left-handed view (same convention as the viewport camera: +X right, +Y up, +Z forward).
    M4 viewMatrix(const double eye[3], const double forwardIn[3], const double upHint[3])
    {
        double f[3] = {forwardIn[0], forwardIn[1], forwardIn[2]}, r[3], u[3];
        normalize3(f);
        cross3(upHint, f, r);
        if (dot3(r, r) < 1e-12) {
            const double alt[3] = {1, 0, 0};
            cross3(alt, f, r);
        }
        normalize3(r);
        cross3(f, r, u);
        M4 v;
        for (int k = 0; k < 3; ++k) {
            v.m[0][k] = r[k];
            v.m[1][k] = u[k];
            v.m[2][k] = f[k];
        }
        v.m[0][3] = -dot3(r, eye);
        v.m[1][3] = -dot3(u, eye);
        v.m[2][3] = -dot3(f, eye);
        return v;
    }

    M4 perspective(double focal, double aspect, double nearZ, double farZ)
    {
        M4 p;
        p.m[0][0] = focal / aspect;
        p.m[1][1] = focal;
        p.m[2][2] = (farZ + nearZ) / (farZ - nearZ);
        p.m[2][3] = -2.0 * farZ * nearZ / (farZ - nearZ);
        p.m[3][2] = 1.0;
        p.m[3][3] = 0.0;
        return p;
    }

    M4 ortho(double x0, double x1, double y0, double y1, double z0, double z1)
    {
        M4 o;
        o.m[0][0] = 2.0 / (x1 - x0);
        o.m[0][3] = -(x1 + x0) / (x1 - x0);
        o.m[1][1] = 2.0 / (y1 - y0);
        o.m[1][3] = -(y1 + y0) / (y1 - y0);
        o.m[2][2] = 2.0 / (z1 - z0);
        o.m[2][3] = -(z1 + z0) / (z1 - z0);
        return o;
    }

    // The 6 faces used by point-light shadows and environment maps (+X -X +Y -Y +Z -Z).
    // The shader rebuilds the same projection from uFaceR/U/F, so rendering and sampling agree.
    M4 faceView(int face, const double eye[3])
    {
        static const double dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const double upY[3] = {0, 1, 0}, upZ[3] = {0, 0, 1};
        return viewMatrix(eye, dirs[face], face == 2 || face == 3 ? upZ : upY);
    }

    GLuint compile(GLenum type, const char *source, std::string &error)
    {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &source, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            error = std::string("shader compilation failed: ") + log;
            glDeleteShader(s);
            return 0;
        }
        return s;
    }

    GLuint link(const char *vs, const char *fs, std::string &error)
    {
        GLuint v = compile(GL_VERTEX_SHADER, vs, error);
        if (!v)
            return 0;
        GLuint f = compile(GL_FRAGMENT_SHADER, fs, error);
        if (!f)
            return 0;
        GLuint p = glCreateProgram();
        glAttachShader(p, v);
        glAttachShader(p, f);
        glLinkProgram(p);
        glDeleteShader(v);
        glDeleteShader(f);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetProgramInfoLog(p, sizeof(log), nullptr, log);
            error = std::string("shader link failed: ") + log;
            return 0;
        }
        return p;
    }

    void deleteTexture(GLuint &t)
    {
        if (t)
            glDeleteTextures(1, &t);
        t = 0;
    }

    // 2D texture array: depth (with hardware comparison) or single-channel transmittance.
    GLuint makeArray(int width, int height, int layers, bool depth)
    {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
        if (depth)
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, width, height, layers, 0, GL_DEPTH_COMPONENT,
                GL_UNSIGNED_INT, nullptr);
        else
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, width, height, layers, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (depth) {
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        }
        return tex;
    }
}
