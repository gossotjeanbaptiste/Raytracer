// Internals of the viewport shared by src/editor/viewport*.cpp: constants, GLSL sources,
// matrix helpers and OpenGL object helpers.
#pragma once

#include "editor/gl.hpp"
#include <string>

namespace Editor::ViewportDetail {
    const double PI = 3.14159265358979323846;
    const int ENV_TILE = 256;        // environment maps: 6 faces in a 3 x 2 atlas per object
    const double FACE_NEAR = 0.05;   // near plane of point-light faces and environment faces
    const double ENV_FAR = 2000.0;

    // Texture units (one per sampler: two sampler types must never share a unit)
    enum Unit { U_IMAGE = 0, U_NORMAL, U_DIR_DEPTH, U_DIR_TDEPTH, U_DIR_TRANS, U_POINT_DEPTH, U_POINT_TDEPTH,
        U_POINT_TRANS, U_ENV, U_PERM, U_MIRROR };

    // GLSL sources (viewport_shaders.cpp)
    extern const char *VERTEX_SHADER;
    extern const char *FRAGMENT_SHADER;
    extern const char *DEPTH_VERTEX_SHADER;
    extern const char *DEPTH_FRAGMENT_SHADER;
    extern const char *TRANSMIT_FRAGMENT_SHADER;

    struct M4 {
        double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    };

    M4 mul(const M4 &a, const M4 &b);
    void toFloat(const M4 &a, float out[16]);
    double dot3(const double a[3], const double b[3]);
    void cross3(const double a[3], const double b[3], double out[3]);
    void normalize3(double v[3]);
    M4 viewMatrix(const double eye[3], const double forwardIn[3], const double upHint[3]);
    M4 perspective(double focal, double aspect, double nearZ, double farZ);
    M4 ortho(double x0, double x1, double y0, double y1, double z0, double z1);
    M4 faceView(int face, const double eye[3]);
    GLuint compile(GLenum type, const char *source, std::string &error);
    GLuint link(const char *vs, const char *fs, std::string &error);
    void deleteTexture(GLuint &t);
    GLuint makeArray(int width, int height, int layers, bool depth);
}
