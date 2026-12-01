#include "editor/viewport.hpp"
#include <algorithm>
#include <cmath>

using namespace Editor;

namespace {
    const double PI = 3.14159265358979323846;
    const int MAX_LIGHTS = 8;

    const char *VERTEX_SHADER = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 uViewProj;
out vec3 vPos;
out vec3 vNormal;
void main()
{
    vPos = aPos;
    vNormal = aNormal;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

    // Same lighting model as the raytracer: diffuse * colour + Phong highlight, normal facing
    // the viewer. No shadows here: the viewport stays cheap for an integrated GPU.
    const char *FRAGMENT_SHADER = R"(#version 330 core
in vec3 vPos;
in vec3 vNormal;
out vec4 fragColor;
uniform vec4 uColor;
uniform int uUnlit;
uniform vec3 uEye;
uniform float uSpecular;
uniform float uShininess;
uniform vec3 uAmbient;
uniform int uDirCount;
uniform vec3 uDirDir[8];
uniform vec3 uDirColor[8];
uniform int uPointCount;
uniform vec3 uPointPos[8];
uniform vec3 uPointColor[8];

vec3 contribution(vec3 N, vec3 V, vec3 L, vec3 color)
{
    float lambert = max(dot(N, L), 0.0);
    vec3 result = vec3(0.0);
    if (lambert > 0.0) {
        result = color * lambert * uColor.rgb;
        if (uSpecular > 0.0) {
            vec3 R = reflect(-L, N);
            result += color * uSpecular * pow(max(dot(R, V), 0.0), uShininess);
        }
    }
    return result;
}

void main()
{
    if (uUnlit == 1) {
        fragColor = uColor;
        return;
    }
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uEye - vPos);
    if (dot(N, V) < 0.0)
        N = -N;
    vec3 color = uAmbient * uColor.rgb;
    for (int i = 0; i < uDirCount; ++i)
        color += contribution(N, V, normalize(-uDirDir[i]), uDirColor[i]);
    for (int i = 0; i < uPointCount; ++i)
        color += contribution(N, V, normalize(uPointPos[i] - vPos), uPointColor[i]);
    fragColor = vec4(min(color, vec3(1.0)), uColor.a);
}
)";

    void sub(const double a[3], const double b[3], double out[3])
    {
        for (int i = 0; i < 3; ++i)
            out[i] = a[i] - b[i];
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

    GLuint compile(GLenum type, const char *source, std::string &error)
    {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &source, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            error = std::string("shader compilation failed: ") + log;
            glDeleteShader(s);
            return 0;
        }
        return s;
    }
}

// ---------------- Camera ----------------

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

// ---------------- Viewport ----------------

Viewport::~Viewport()
{
    release();
    if (program)
        glDeleteProgram(program);
    if (boxVbo)
        glDeleteBuffers(1, &boxVbo);
    if (boxVao)
        glDeleteVertexArrays(1, &boxVao);
}

bool Viewport::init(std::string &error)
{
    GLuint vs = compile(GL_VERTEX_SHADER, VERTEX_SHADER, error);
    if (!vs)
        return false;
    GLuint fs = compile(GL_FRAGMENT_SHADER, FRAGMENT_SHADER, error);
    if (!fs)
        return false;
    program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        error = std::string("shader link failed: ") + log;
        return false;
    }
    glGenVertexArrays(1, &boxVao);
    glGenBuffers(1, &boxVbo);
    glBindVertexArray(boxVao);
    glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);
    return true;
}

void Viewport::release()
{
    for (GpuItem &g : gpuItems) {
        if (g.vbo) glDeleteBuffers(1, &g.vbo);
        if (g.vao) glDeleteVertexArrays(1, &g.vao);
        if (g.lineVbo) glDeleteBuffers(1, &g.lineVbo);
        if (g.lineVao) glDeleteVertexArrays(1, &g.lineVao);
    }
    gpuItems.clear();
}

void Viewport::upload(const SceneView &sceneView)
{
    release();
    view = &sceneView;
    for (const DrawItem &item : sceneView.items) {
        GpuItem g;
        g.item = &item;
        if (!item.triangles.empty()) {
            glGenVertexArrays(1, &g.vao);
            glGenBuffers(1, &g.vbo);
            glBindVertexArray(g.vao);
            glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(item.triangles.size() * sizeof(float)),
                item.triangles.data(), GL_STATIC_DRAW);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                reinterpret_cast<const void *>(3 * sizeof(float)));
            glEnableVertexAttribArray(1);
            g.vertexCount = static_cast<GLsizei>(item.triangles.size() / 6);
        }
        if (!item.lines.empty()) {
            glGenVertexArrays(1, &g.lineVao);
            glGenBuffers(1, &g.lineVbo);
            glBindVertexArray(g.lineVao);
            glBindBuffer(GL_ARRAY_BUFFER, g.lineVbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(item.lines.size() * sizeof(float)),
                item.lines.data(), GL_STATIC_DRAW);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
            glEnableVertexAttribArray(0);
            g.lineCount = static_cast<GLsizei>(item.lines.size() / 3);
        }
        gpuItems.push_back(g);
    }
    glBindVertexArray(0);
}

void Viewport::drawItem(const GpuItem &g, bool unlitLines) const
{
    const DrawItem &item = *g.item;
    glUniform4fv(glGetUniformLocation(program, "uColor"), 1, item.color);
    glUniform1f(glGetUniformLocation(program, "uSpecular"), item.specular);
    glUniform1f(glGetUniformLocation(program, "uShininess"), item.shininess);
    if (g.vertexCount > 0) {
        glUniform1i(glGetUniformLocation(program, "uUnlit"), 0);
        glBindVertexArray(g.vao);
        glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
    }
    if (g.lineCount > 0 && unlitLines) {
        glUniform1i(glGetUniformLocation(program, "uUnlit"), 1);
        glBindVertexArray(g.lineVao);
        glDrawArrays(GL_LINES, 0, g.lineCount);
    }
}

void Viewport::render(int x, int y, int width, int height, const OrbitCamera &camera,
    const std::set<const Node *> &selection) const
{
    if (width <= 0 || height <= 0 || !view)
        return;
    glViewport(x, y, width, height);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, width, height);
    glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);

    // View * projection for a left-handed camera looking along +forward.
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    double aspect = static_cast<double>(width) / height;
    double focal = 1.0 / std::tan(camera.fov * PI / 360.0);
    double nearZ = 0.05, farZ = 2000.0;
    double view4[4][4] = {
        {r[0], r[1], r[2], -dot3(r, eye)},
        {u[0], u[1], u[2], -dot3(u, eye)},
        {f[0], f[1], f[2], -dot3(f, eye)},
        {0, 0, 0, 1}};
    double proj[4][4] = {
        {focal / aspect, 0, 0, 0},
        {0, focal, 0, 0},
        {0, 0, (farZ + nearZ) / (farZ - nearZ), -2.0 * farZ * nearZ / (farZ - nearZ)},
        {0, 0, 1, 0}};
    float viewProj[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += proj[i][k] * view4[k][j];
            viewProj[i * 4 + j] = static_cast<float>(s);
        }

    glUseProgram(program);
    glUniformMatrix4fv(glGetUniformLocation(program, "uViewProj"), 1, GL_TRUE, viewProj);
    float eyeF[3] = {float(eye[0]), float(eye[1]), float(eye[2])};
    glUniform3fv(glGetUniformLocation(program, "uEye"), 1, eyeF);

    // Lights (a headlight if the scene has none, so objects stay visible while editing)
    float ambient[3] = {0, 0, 0};
    std::vector<float> dirDir, dirColor, pointPos, pointColor;
    for (const ViewLight &l : view->lights) {
        if (l.type == ViewLight::Ambient) {
            for (int c = 0; c < 3; ++c)
                ambient[c] += l.color[c];
        } else if (l.type == ViewLight::Directional && dirDir.size() < MAX_LIGHTS * 3) {
            dirDir.insert(dirDir.end(), l.vector, l.vector + 3);
            dirColor.insert(dirColor.end(), l.color, l.color + 3);
        } else if (l.type == ViewLight::Point && pointPos.size() < MAX_LIGHTS * 3) {
            pointPos.insert(pointPos.end(), l.vector, l.vector + 3);
            pointColor.insert(pointColor.end(), l.color, l.color + 3);
        }
    }
    if (view->lights.empty()) {
        ambient[0] = ambient[1] = ambient[2] = 0.25f;
        dirDir = {float(f[0]), float(f[1]), float(f[2])};
        dirColor = {0.8f, 0.8f, 0.8f};
    }
    glUniform3fv(glGetUniformLocation(program, "uAmbient"), 1, ambient);
    glUniform1i(glGetUniformLocation(program, "uDirCount"), GLint(dirDir.size() / 3));
    if (!dirDir.empty()) {
        glUniform3fv(glGetUniformLocation(program, "uDirDir"), GLsizei(dirDir.size() / 3), dirDir.data());
        glUniform3fv(glGetUniformLocation(program, "uDirColor"), GLsizei(dirColor.size() / 3), dirColor.data());
    }
    glUniform1i(glGetUniformLocation(program, "uPointCount"), GLint(pointPos.size() / 3));
    if (!pointPos.empty()) {
        glUniform3fv(glGetUniformLocation(program, "uPointPos"), GLsizei(pointPos.size() / 3), pointPos.data());
        glUniform3fv(glGetUniformLocation(program, "uPointColor"), GLsizei(pointColor.size() / 3), pointColor.data());
    }

    // Opaque objects first, then transparent ones from back to front without writing depth.
    std::vector<const GpuItem *> transparent;
    for (const GpuItem &g : gpuItems) {
        if (g.item->color[3] < 0.999f)
            transparent.push_back(&g);
        else
            drawItem(g, true);
    }
    auto distanceOf = [&](const GpuItem *g) {
        Math::Point3D c = g->item->bounds.center();
        double d[3] = {c.x - eye[0], c.y - eye[1], c.z - eye[2]};
        return dot3(d, d);
    };
    std::sort(transparent.begin(), transparent.end(),
        [&](const GpuItem *a, const GpuItem *b) { return distanceOf(a) > distanceOf(b); });
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    for (const GpuItem *g : transparent)
        drawItem(*g, true);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    // Selection: yellow bounding box drawn on top
    if (!selection.empty()) {
        RayTracer::AABB box;
        for (const GpuItem &g : gpuItems)
            if (selection.count(g.item->node))
                box.expand(g.item->bounds);
        if (box.min.x <= box.max.x) {
            std::vector<float> lines;
            static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7},
                {0, 4}, {1, 5}, {2, 6}, {3, 7}};
            for (const auto &e : edges)
                for (int k = 0; k < 2; ++k) {
                    int i = e[k];
                    lines.push_back(float((i & 1) ? box.max.x : box.min.x));
                    lines.push_back(float((i & 2) ? box.max.y : box.min.y));
                    lines.push_back(float((i & 4) ? box.max.z : box.min.z));
                }
            glDisable(GL_DEPTH_TEST);
            float yellow[4] = {1.0f, 0.85f, 0.1f, 1.0f};
            glUniform4fv(glGetUniformLocation(program, "uColor"), 1, yellow);
            glUniform1i(glGetUniformLocation(program, "uUnlit"), 1);
            glBindVertexArray(boxVao);
            glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(lines.size() * sizeof(float)), lines.data(), GL_STATIC_DRAW);
            glDrawArrays(GL_LINES, 0, GLsizei(lines.size() / 3));
            glEnable(GL_DEPTH_TEST);
        }
    }
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
}
