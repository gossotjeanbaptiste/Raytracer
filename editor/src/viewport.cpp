#include "editor/viewport.hpp"
#include "materials/image.hpp"
#include "materials/texture.hpp"
#include <algorithm>
#include <cmath>

using namespace Editor;

namespace {
    const double PI = 3.14159265358979323846;
    const int MAX_LIGHTS = 8;

    const char *VERTEX_SHADER = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aLocal;
layout(location = 3) in vec3 aLocalNormal;
uniform mat4 uViewProj;
out vec3 vPos;
out vec3 vNormal;
out vec3 vLocal;
out vec3 vLocalNormal;
void main()
{
    vPos = aPos;
    vNormal = aNormal;
    vLocal = aLocal;
    vLocalNormal = aLocalNormal;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

    // Same lighting and textures as the raytracer (ported from lights/phong.cpp,
    // materials/texture.cpp and materials/materialprimitive.cpp). No shadows: the viewport
    // stays cheap for an integrated GPU.
    const char *FRAGMENT_SHADER = R"(#version 330 core
in vec3 vPos;
in vec3 vNormal;
in vec3 vLocal;
in vec3 vLocalNormal;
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
// Textures
uniform int uTexture;        // 0 none, 1 chessboard, 2 perlin, 3 image
uniform vec3 uColorB;
uniform float uTexScale;
uniform int uMapping;        // 0 planar, 1 spherical, 2 cylindrical
uniform float uUvScale;
uniform vec3 uPivot;
uniform mat3 uMatNormal;
uniform int uHasNormalMap;
uniform float uNormalStrength;
uniform sampler2D uImage;
uniform sampler2D uNormalMap;
uniform int uPerm[256];

const float PI = 3.14159265358979;

int perm(int i) { return uPerm[i & 255]; }
float fade(float t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
float grad(int hash, float x, float y, float z)
{
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}
float noise(vec3 p)
{
    int X = int(floor(p.x)) & 255, Y = int(floor(p.y)) & 255, Z = int(floor(p.z)) & 255;
    p -= floor(p);
    float u = fade(p.x), v = fade(p.y), w = fade(p.z);
    int A = perm(X) + Y, AA = perm(A) + Z, AB = perm(A + 1) + Z;
    int B = perm(X + 1) + Y, BA = perm(B) + Z, BB = perm(B + 1) + Z;
    return mix(mix(mix(grad(perm(AA), p.x, p.y, p.z), grad(perm(BA), p.x - 1.0, p.y, p.z), u),
                   mix(grad(perm(AB), p.x, p.y - 1.0, p.z), grad(perm(BB), p.x - 1.0, p.y - 1.0, p.z), u), v),
               mix(mix(grad(perm(AA + 1), p.x, p.y, p.z - 1.0), grad(perm(BA + 1), p.x - 1.0, p.y, p.z - 1.0), u),
                   mix(grad(perm(AB + 1), p.x, p.y - 1.0, p.z - 1.0), grad(perm(BB + 1), p.x - 1.0, p.y - 1.0, p.z - 1.0), u), v), w);
}
float turbulence(vec3 p)
{
    float sum = 0.0, frequency = 1.0, amplitude = 1.0, norm = 0.0;
    for (int i = 0; i < 5; ++i) {
        sum += amplitude * abs(noise(p * frequency));
        norm += amplitude;
        frequency *= 2.0;
        amplitude *= 0.5;
    }
    return sum / norm;
}

vec2 computeUV(vec3 p, vec3 n)
{
    vec3 d = p - uPivot;
    if (uMapping == 1) {
        float len = length(d);
        vec3 dir = len > 1e-12 ? d / len : vec3(0.0, 1.0, 0.0);
        return vec2(0.5 + atan(dir.z, dir.x) / (2.0 * PI), 0.5 + asin(clamp(dir.y, -1.0, 1.0)) / PI);
    }
    if (uMapping == 2)
        return vec2(0.5 + atan(d.z, d.x) / (2.0 * PI), d.y / uUvScale);
    vec3 a = abs(n);
    vec2 uv;
    if (a.y >= a.x && a.y >= a.z)
        uv = vec2(d.x, d.z);
    else if (a.x >= a.z)
        uv = vec2(d.z, d.y);
    else
        uv = vec2(d.x, d.y);
    return uv / uUvScale;
}

vec3 contribution(vec3 albedo, vec3 N, vec3 V, vec3 L, vec3 color)
{
    float lambert = max(dot(N, L), 0.0);
    vec3 result = vec3(0.0);
    if (lambert > 0.0) {
        result = color * lambert * albedo;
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
    vec3 albedo = uColor.rgb;
    vec3 ln = normalize(vLocalNormal);
    vec2 uv = vec2(0.0);
    if (uTexture == 3 || uHasNormalMap == 1)
        uv = computeUV(vLocal, ln);
    if (uTexture == 1) {
        ivec3 c = ivec3(floor((vLocal + 1e-6) / uTexScale));
        albedo = ((c.x + c.y + c.z) & 1) == 0 ? uColor.rgb : uColorB;
    } else if (uTexture == 2) {
        vec3 q = vLocal * uTexScale;
        float t = 0.5 + 0.5 * sin(q.x + 6.0 * turbulence(q));
        albedo = mix(uColor.rgb, uColorB, t);
    } else if (uTexture == 3) {
        albedo = texture(uImage, vec2(uv.x, 1.0 - uv.y)).rgb;
    }

    vec3 N = normalize(vNormal);
    if (uHasNormalMap == 1) {
        vec3 s = texture(uNormalMap, vec2(uv.x, 1.0 - uv.y)).rgb;
        float x = (s.r * 2.0 - 1.0) * uNormalStrength;
        float y = (s.g * 2.0 - 1.0) * uNormalStrength;
        float z = max(s.b * 2.0 - 1.0, 0.05);
        vec3 t;
        if (uMapping == 0) {
            vec3 a = abs(ln);
            t = (a.y >= a.x && a.y >= a.z) ? vec3(1.0, 0.0, 0.0) : (a.x >= a.z ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0));
        } else {
            vec3 d = vLocal - uPivot;
            t = vec3(-d.z, 0.0, d.x);
        }
        t = t - ln * dot(ln, t);
        if (length(t) < 1e-9)
            t = abs(ln.y) < 0.999 ? normalize(cross(vec3(0.0, 1.0, 0.0), ln)) : normalize(cross(vec3(1.0, 0.0, 0.0), ln));
        t = normalize(t);
        vec3 b = cross(ln, t);
        N = normalize(uMatNormal * normalize(t * x + b * y + ln * z));
    }

    vec3 V = normalize(uEye - vPos);
    if (dot(N, V) < 0.0)
        N = -N;
    vec3 color = uAmbient * albedo;
    for (int i = 0; i < uDirCount; ++i)
        color += contribution(albedo, N, V, normalize(-uDirDir[i]), uDirColor[i]);
    for (int i = 0; i < uPointCount; ++i)
        color += contribution(albedo, N, V, normalize(uPointPos[i] - vPos), uPointColor[i]);
    fragColor = vec4(min(color, vec3(1.0)), uColor.a);
}
)";

    double dot3(const double a[3], const double b[3])
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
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
}

Viewport::~Viewport()
{
    release();
    releaseTextures();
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
        char log[4096];
        glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        error = std::string("shader link failed: ") + log;
        return false;
    }
    glUseProgram(program);
    glUniform1iv(glGetUniformLocation(program, "uPerm"), 256, RayTracer::PerlinTexture::permutationTable());
    glUniform1i(glGetUniformLocation(program, "uImage"), 0);
    glUniform1i(glGetUniformLocation(program, "uNormalMap"), 1);
    glUseProgram(0);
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
        if (g.vbo)
            glDeleteBuffers(1, &g.vbo);
        if (g.vao)
            glDeleteVertexArrays(1, &g.vao);
    }
    gpuItems.clear();
}

void Viewport::releaseTextures()
{
    for (auto &t : textures)
        if (t.second)
            glDeleteTextures(1, &t.second);
    textures.clear();
}

GLuint Viewport::texture(const std::string &path)
{
    if (path.empty())
        return 0;
    auto it = textures.find(path);
    if (it != textures.end())
        return it->second;
    GLuint tex = 0;
    try {
        auto img = RayTracer::Image::loadPPM(path);
        int w = img->getWidth(), h = img->getHeight();
        std::vector<unsigned char> rgb(static_cast<std::size_t>(w) * h * 3);
        // Row 0 of the GL texture = top row of the image (t = 1 - v in the shader)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                Math::Vector3D c = img->sample((x + 0.5) / w, 1.0 - (y + 0.5) / h);
                unsigned char *p = &rgb[(static_cast<std::size_t>(y) * w + x) * 3];
                p[0] = static_cast<unsigned char>(std::clamp(std::lround(c.x), 0L, 255L));
                p[1] = static_cast<unsigned char>(std::clamp(std::lround(c.y), 0L, 255L));
                p[2] = static_cast<unsigned char>(std::clamp(std::lround(c.z), 0L, 255L));
            }
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        glGenerateMipmap(GL_TEXTURE_2D); // no shimmering on distant textured surfaces
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    } catch (const std::exception &) {
        tex = 0;
    }
    textures[path] = tex;
    return tex;
}

void Viewport::upload(const SceneView &sceneView)
{
    release();
    view = &sceneView;
    for (const DrawItem &item : sceneView.items) {
        GpuItem g;
        g.item = &item;
        g.image = item.texture == DrawItem::Image ? texture(item.imagePath) : 0;
        g.normalMap = texture(item.normalMapPath);
        if (!item.triangles.empty()) {
            glGenVertexArrays(1, &g.vao);
            glGenBuffers(1, &g.vbo);
            glBindVertexArray(g.vao);
            glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(item.triangles.size() * sizeof(float)),
                item.triangles.data(), GL_STATIC_DRAW);
            const GLsizei stride = VERTEX_FLOATS * sizeof(float);
            for (GLuint a = 0; a < 4; ++a) {
                glVertexAttribPointer(a, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(a * 3 * sizeof(float)));
                glEnableVertexAttribArray(a);
            }
            g.vertexCount = static_cast<GLsizei>(item.triangles.size() / VERTEX_FLOATS);
        }
        gpuItems.push_back(g);
    }
    glBindVertexArray(0);
}

void Viewport::drawItem(const GpuItem &g) const
{
    if (g.vertexCount == 0)
        return;
    const DrawItem &item = *g.item;
    glUniform4fv(glGetUniformLocation(program, "uColor"), 1, item.color);
    glUniform1f(glGetUniformLocation(program, "uSpecular"), item.specular);
    glUniform1f(glGetUniformLocation(program, "uShininess"), item.shininess);
    glUniform1i(glGetUniformLocation(program, "uUnlit"), 0);
    int tex = item.texture;
    if (tex == DrawItem::Image && !g.image)
        tex = DrawItem::None; // missing file: flat average colour
    glUniform1i(glGetUniformLocation(program, "uTexture"), tex);
    glUniform3fv(glGetUniformLocation(program, "uColorB"), 1, item.colorB);
    glUniform1f(glGetUniformLocation(program, "uTexScale"), item.textureScale);
    glUniform1i(glGetUniformLocation(program, "uMapping"), item.mapping);
    glUniform1f(glGetUniformLocation(program, "uUvScale"), item.uvScale);
    glUniform3fv(glGetUniformLocation(program, "uPivot"), 1, item.pivot);
    glUniformMatrix3fv(glGetUniformLocation(program, "uMatNormal"), 1, GL_TRUE, item.materialToWorldNormal);
    glUniform1i(glGetUniformLocation(program, "uHasNormalMap"), g.normalMap ? 1 : 0);
    glUniform1f(glGetUniformLocation(program, "uNormalStrength"), item.normalStrength);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g.image);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, g.normalMap);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(g.vao);
    glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
}

void Viewport::render(int x, int y, int width, int height, const OrbitCamera &camera,
    const std::optional<NodePath> &selection) const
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
            drawItem(g);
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
        drawItem(*g);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    // Selection: yellow bounding box drawn on top
    if (selection) {
        RayTracer::AABB box;
        for (const GpuItem &g : gpuItems)
            if (isPrefix(*selection, g.item->path) && !g.item->unbounded)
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
