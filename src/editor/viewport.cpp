#include "editor/viewport.hpp"
#include "editor/viewport_internal.hpp"
#include "materials/image.hpp"
#include "materials/texture.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

using namespace Editor;
using namespace Editor::ViewportDetail;

// ---------------- Setup ----------------

Viewport::~Viewport()
{
    release();
    releaseTextures();
    releaseQuality();
    for (GLuint p : {program, depthProgram, transmitProgram})
        if (p)
            glDeleteProgram(p);
    deleteTexture(permTexture);
    if (boxVbo)
        glDeleteBuffers(1, &boxVbo);
    if (boxVao)
        glDeleteVertexArrays(1, &boxVao);
}

bool Viewport::init(std::string &error)
{
    program = link(VERTEX_SHADER, FRAGMENT_SHADER, error);
    if (!program)
        return false;
    depthProgram = link(DEPTH_VERTEX_SHADER, DEPTH_FRAGMENT_SHADER, error);
    if (!depthProgram)
        return false;
    transmitProgram = link(DEPTH_VERTEX_SHADER, TRANSMIT_FRAGMENT_SHADER, error);
    if (!transmitProgram)
        return false;

    // Perlin permutation table as a 256 x 1 texture (keeps the uniform budget small)
    const int *perm = RayTracer::PerlinTexture::permutationTable();
    unsigned char bytes[256];
    for (int i = 0; i < 256; ++i)
        bytes[i] = static_cast<unsigned char>(perm[i]);
    glGenTextures(1, &permTexture);
    glBindTexture(GL_TEXTURE_2D, permTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 256, 1, 0, GL_RED, GL_UNSIGNED_BYTE, bytes);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glUseProgram(program);
    const std::pair<const char *, int> samplers[] = {{"uImage", U_IMAGE}, {"uNormalMap", U_NORMAL},
        {"uDirDepth", U_DIR_DEPTH}, {"uDirTransDepth", U_DIR_TDEPTH}, {"uDirTrans", U_DIR_TRANS},
        {"uPointDepth", U_POINT_DEPTH}, {"uPointTransDepth", U_POINT_TDEPTH}, {"uPointTrans", U_POINT_TRANS},
        {"uEnv", U_ENV}, {"uPermTex", U_PERM}, {"uMirror", U_MIRROR}};
    for (const auto &s : samplers)
        glUniform1i(glGetUniformLocation(program, s.first), s.second);
    // Face bases shared by the C++ face matrices and the shader
    double origin[3] = {0, 0, 0};
    for (int f = 0; f < 6; ++f) {
        M4 v = faceView(f, origin);
        for (int k = 0; k < 3; ++k) {
            faceRight[f][k] = float(v.m[0][k]);
            faceUp[f][k] = float(v.m[1][k]);
            faceForward[f][k] = float(v.m[2][k]);
        }
    }
    glUniform3fv(glGetUniformLocation(program, "uFaceR"), 6, &faceRight[0][0]);
    glUniform3fv(glGetUniformLocation(program, "uFaceU"), 6, &faceUp[0][0]);
    glUniform3fv(glGetUniformLocation(program, "uFaceF"), 6, &faceForward[0][0]);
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

void Viewport::releaseQuality()
{
    if (msaaFbo)
        glDeleteFramebuffers(1, &msaaFbo);
    if (msaaColor)
        glDeleteRenderbuffers(1, &msaaColor);
    if (msaaDepth)
        glDeleteRenderbuffers(1, &msaaDepth);
    msaaFbo = msaaColor = msaaDepth = 0;
    msaaWidth = msaaHeight = 0;
    if (shadowFbo)
        glDeleteFramebuffers(1, &shadowFbo);
    shadowFbo = 0;
    for (GLuint *t : {&dirDepth, &dirTransDepth, &dirTrans, &pointDepth, &pointTransDepth, &pointTrans, &envArray})
        deleteTexture(*t);
    dirLayers = dirSize = pointLayers = pointTile = 0;
    translucentAllocated = false;
    if (envFbo)
        glDeleteFramebuffers(1, &envFbo);
    if (envDepth)
        glDeleteRenderbuffers(1, &envDepth);
    envFbo = envDepth = 0;
    envLayers = 0;
    for (Mirror &m : mirrors) {
        if (m.fbo)
            glDeleteFramebuffers(1, &m.fbo);
        deleteTexture(m.color);
        if (m.depth)
            glDeleteRenderbuffers(1, &m.depth);
        m = Mirror();
    }
    dirShadowCount = pointShadowCount = 0;
    shadowBytes = envBytes = 0;
    for (GpuItem &g : gpuItems)
        g.envLayer = g.planar = -1;
}

void Viewport::setQuality(bool quality)
{
    if (quality == qualityMode)
        return;
    qualityMode = quality;
    lightingDirty = true;
    if (!quality)
        releaseQuality(); // Ã©conome allocates nothing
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
    lightingDirty = true;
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

void Viewport::moved()
{
    lightingDirty = true;
}

void Viewport::reupload(std::size_t index)
{
    if (index >= gpuItems.size())
        return;
    GpuItem &g = gpuItems[index];
    const DrawItem &item = *g.item;
    if (!g.vao) {
        glGenVertexArrays(1, &g.vao);
        glGenBuffers(1, &g.vbo);
        glBindVertexArray(g.vao);
        glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
        const GLsizei stride = VERTEX_FLOATS * sizeof(float);
        for (GLuint a = 0; a < 4; ++a) {
            glVertexAttribPointer(a, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(a * 3 * sizeof(float)));
            glEnableVertexAttribArray(a);
        }
    }
    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(item.triangles.size() * sizeof(float)),
        item.triangles.empty() ? nullptr : item.triangles.data(), GL_STATIC_DRAW);
    g.vertexCount = static_cast<GLsizei>(item.triangles.size() / VERTEX_FLOATS);
    glBindVertexArray(0);
    lightingDirty = true;
}

// ---------------- Drawing ----------------

void Viewport::drawItem(const GpuItem &g, const Pass &pass) const
{
    if (g.vertexCount == 0)
        return;
    const DrawItem &item = *g.item;
    glUniform4fv(glGetUniformLocation(program, "uColor"), 1, item.color);
    glUniform1f(glGetUniformLocation(program, "uSpecular"), item.specular);
    glUniform1f(glGetUniformLocation(program, "uShininess"), item.shininess);
    glUniform1f(glGetUniformLocation(program, "uReflection"), item.reflection);
    glUniform1i(glGetUniformLocation(program, "uUnlit"), item.emissive ? 1 : 0);
    int tex = item.texture;
    if (tex == DrawItem::Image && !g.image)
        tex = DrawItem::None; // missing file: flat average colour
    glUniform1i(glGetUniformLocation(program, "uTexture"), tex);
    glUniform3fv(glGetUniformLocation(program, "uColorB"), 1, item.colorB);
    glUniform1f(glGetUniformLocation(program, "uTexScale"), item.textureScale);
    glUniform1i(glGetUniformLocation(program, "uMapping"), item.mapping);
    glUniform1f(glGetUniformLocation(program, "uUvScale"), item.uvScale);
    glUniform3fv(glGetUniformLocation(program, "uPivot"), 1, item.pivot);
    glUniformMatrix4fv(glGetUniformLocation(program, "uModel"), 1, GL_TRUE, item.model);
    glUniformMatrix3fv(glGetUniformLocation(program, "uModelNormal"), 1, GL_TRUE, item.modelNormal);
    if (item.moving) {
        // Normal maps: material space -> rest world -> current world
        float m[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                m[i * 3 + j] = 0.0f;
                for (int k = 0; k < 3; ++k)
                    m[i * 3 + j] += item.modelNormal[i * 3 + k] * item.materialToWorldNormal[k * 3 + j];
            }
        glUniformMatrix3fv(glGetUniformLocation(program, "uMatNormal"), 1, GL_TRUE, m);
    } else {
        glUniformMatrix3fv(glGetUniformLocation(program, "uMatNormal"), 1, GL_TRUE, item.materialToWorldNormal);
    }
    glUniform1i(glGetUniformLocation(program, "uHasNormalMap"), g.normalMap ? 1 : 0);
    glUniform1f(glGetUniformLocation(program, "uNormalStrength"), item.normalStrength);
    // Reflections: mirror texture for planes (main pass only), environment map for the others
    int envLayer = pass.environment ? g.envLayer : -1;
    bool planar = pass.planar && g.planar >= 0;
    glUniform1i(glGetUniformLocation(program, "uEnvLayer"), envLayer);
    glUniform1i(glGetUniformLocation(program, "uPlanar"), planar ? 1 : 0);
    if (envLayer >= 0) {
        Math::Point3D c = item.bounds.center();
        float center[3] = {float(c.x), float(c.y), float(c.z)};
        glUniform3fv(glGetUniformLocation(program, "uEnvCenter"), 1, center);
    }
    if (planar) {
        glActiveTexture(GL_TEXTURE0 + U_MIRROR);
        glBindTexture(GL_TEXTURE_2D, mirrors[g.planar].color);
    }
    glActiveTexture(GL_TEXTURE0 + U_IMAGE);
    glBindTexture(GL_TEXTURE_2D, g.image);
    glActiveTexture(GL_TEXTURE0 + U_NORMAL);
    glBindTexture(GL_TEXTURE_2D, g.normalMap);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(g.vao);
    glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
}

void Viewport::setLightUniforms(const double forward[3]) const
{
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
        // A headlight, so objects stay visible while editing a scene without lights
        ambient[0] = ambient[1] = ambient[2] = 0.25f;
        dirDir = {float(forward[0]), float(forward[1]), float(forward[2])};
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
}

int Viewport::drawScene(const float viewProj[16], const double eye[3], const double forward[3], const Pass &pass) const
{
    glUseProgram(program);
    glUniformMatrix4fv(glGetUniformLocation(program, "uViewProj"), 1, GL_TRUE, viewProj);
    float eyeF[3] = {float(eye[0]), float(eye[1]), float(eye[2])};
    glUniform3fv(glGetUniformLocation(program, "uEye"), 1, eyeF);
    setLightUniforms(forward);
    glUniform1i(glGetUniformLocation(program, "uUsePre"), pass.pre ? 1 : 0);
    if (pass.pre)
        glUniformMatrix4fv(glGetUniformLocation(program, "uPre"), 1, GL_TRUE, pass.pre);
    glUniform1i(glGetUniformLocation(program, "uUseClip"), pass.clip ? 1 : 0);
    if (pass.clip)
        glUniform4fv(glGetUniformLocation(program, "uClipPlane"), 1, pass.clipPlane);
    glUniform2f(glGetUniformLocation(program, "uViewOrigin"), pass.viewOrigin[0], pass.viewOrigin[1]);
    glActiveTexture(GL_TEXTURE0 + U_PERM);
    glBindTexture(GL_TEXTURE_2D, permTexture);

    // Shadows (quality mode only; counts are 0 otherwise)
    int dirCount = pass.shadows ? dirShadowCount : 0, pointCount = pass.shadows ? pointShadowCount : 0;
    glUniform1i(glGetUniformLocation(program, "uDirShadowCount"), dirCount);
    glUniform1i(glGetUniformLocation(program, "uPointShadowCount"), pointCount);
    glUniform1i(glGetUniformLocation(program, "uHasTranslucent"), pass.shadows && hasTranslucent ? 1 : 0);
    int planes = dirCount > 0 || pointCount > 0 ? planeCount : 0;
    glUniform1i(glGetUniformLocation(program, "uPlaneCount"), planes);
    if (planes > 0) {
        glUniform3fv(glGetUniformLocation(program, "uPlanePoint"), planes, &planePoints[0][0]);
        glUniform3fv(glGetUniformLocation(program, "uPlaneNormal"), planes, &planeNormals[0][0]);
        glUniform1fv(glGetUniformLocation(program, "uPlaneTransmit"), planes, planeTransmit);
    }
    if (dirCount > 0) {
        glUniformMatrix4fv(glGetUniformLocation(program, "uDirMat"), dirCount, GL_TRUE, &dirMatrices[0][0]);
        glUniform1fv(glGetUniformLocation(program, "uDirTexel"), dirCount, dirTexel);
    }
    if (pointCount > 0) {
        glUniform1fv(glGetUniformLocation(program, "uPointFar"), pointCount, pointFar);
        glUniform1f(glGetUniformLocation(program, "uPointTexel"), 2.0f / float(pointTile));
    }
    if (dirCount > 0 || pointCount > 0) {
        const std::pair<int, GLuint> arrays[] = {{U_DIR_DEPTH, dirDepth}, {U_DIR_TDEPTH, dirTransDepth},
            {U_DIR_TRANS, dirTrans}, {U_POINT_DEPTH, pointDepth}, {U_POINT_TDEPTH, pointTransDepth},
            {U_POINT_TRANS, pointTrans}};
        for (const auto &a : arrays) {
            glActiveTexture(GLenum(GL_TEXTURE0 + a.first));
            glBindTexture(GL_TEXTURE_2D_ARRAY, a.second);
        }
    }
    if (pass.environment && envLayers > 0) {
        glActiveTexture(GL_TEXTURE0 + U_ENV);
        glBindTexture(GL_TEXTURE_2D_ARRAY, envArray);
    }
    glActiveTexture(GL_TEXTURE0);

    // Opaque objects first, then transparent ones from back to front without writing depth.
    int drawn = 0;
    std::vector<const GpuItem *> transparent;
    for (std::size_t i = 0; i < gpuItems.size(); ++i) {
        const GpuItem &g = gpuItems[i];
        if (int(i) == pass.exclude)
            continue;
        if (pass.frustum && !g.item->unbounded && !pass.frustum->visible(g.item->bounds))
            continue; // not on screen: not drawn
        ++drawn;
        if (g.item->color[3] < 0.999f)
            transparent.push_back(&g);
        else
            drawItem(g, pass);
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
        drawItem(*g, pass);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    return drawn;
}

// ---------------- Quality: shadows ----------------

void Viewport::updateLighting()
{
    auto start = std::chrono::steady_clock::now();
    GLint previous = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
    renderShadows();
    renderEnvironments();
    float pixel[4];
    glBindFramebuffer(GL_FRAMEBUFFER, envFbo ? envFbo : 0);
    if (envFbo)
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, pixel); // waits for the GPU (timing)
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previous));
    lightingDirty = false;
    lastStats.lightingMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    lastStats.textureMB = (shadowBytes + envBytes) / (1024.0 * 1024.0);
}

bool Viewport::ensureMsaa(int width, int height)
{
    if (maxSamples == 0)
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    int samples = std::min(4, maxSamples);
    if (samples < 2)
        return false; // MSAA not available: plain rendering
    if (msaaFbo && msaaWidth >= width && msaaHeight >= height)
        return msaaOk; // the view uses the bottom-left corner of a larger buffer
    width = std::max(width, reservedWidth);
    height = std::max(height, reservedHeight);
    if (!msaaFbo) {
        glGenFramebuffers(1, &msaaFbo);
        glGenRenderbuffers(1, &msaaColor);
        glGenRenderbuffers(1, &msaaDepth);
    }
    glBindRenderbuffer(GL_RENDERBUFFER, msaaColor);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, msaaDepth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, width, height);
    GLint previous = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
    glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msaaColor);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msaaDepth);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previous));
    msaaWidth = width;
    msaaHeight = height;
    msaaOk = ok;
    lastStats.samples = ok ? samples : 0;
    return ok;
}

void Viewport::reserveSize(int width, int height)
{
    reservedWidth = std::max(0, width);
    reservedHeight = std::max(0, height);
}

// ---------------- Main view ----------------

void Viewport::render(int x, int y, int width, int height, const OrbitCamera &camera,
    const std::optional<NodePath> &selection, bool interacting, bool animating)
{
    if (width <= 0 || height <= 0 || !view)
        return;
    lastStats.total = int(gpuItems.size());

    // View * projection for a left-handed camera looking along +forward.
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    double aspect = static_cast<double>(width) / height;
    double focal = 1.0 / std::tan(camera.fov * PI / 360.0);
    const double nearZ = 0.05, farZ = 2000.0;
    M4 v;
    for (int k = 0; k < 3; ++k) {
        v.m[0][k] = r[k];
        v.m[1][k] = u[k];
        v.m[2][k] = f[k];
    }
    v.m[0][3] = -dot3(r, eye);
    v.m[1][3] = -dot3(u, eye);
    v.m[2][3] = -dot3(f, eye);
    float viewProj[16];
    toFloat(mul(perspective(focal, aspect, nearZ, farZ), v), viewProj);
    Frustum frustum = camera.frustum(aspect, nearZ, farZ);

    GLint target = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
    if (qualityMode && lightingDirty && !interacting) {
        if (animating) {
            // Playback: the shadows follow the objects (cheap), the environment maps wait for the
            // end of the playback (lightingDirty stays set).
            renderShadows();
        } else {
            updateLighting(); // shadows / environment maps follow the scene, not the camera
        }
    }
    lastStats.lightingPending = qualityMode && lightingDirty && !animating;
    if (qualityMode)
        renderMirrors(width, height, viewProj, eye, f); // mirror images follow the camera
    else
        lastStats.planarReflectors = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(target));

    bool msaa = qualityMode && ensureMsaa(width, height);
    if (!msaa)
        lastStats.samples = 0;
    Pass pass;
    pass.shadows = qualityMode;
    pass.environment = qualityMode;
    pass.planar = qualityMode;
    pass.frustum = &frustum;
    if (msaa) {
        glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo);
        glViewport(0, 0, width, height);
        glDisable(GL_SCISSOR_TEST);
    } else {
        glViewport(x, y, width, height);
        glEnable(GL_SCISSOR_TEST);
        glScissor(x, y, width, height);
        pass.viewOrigin[0] = float(x);
        pass.viewOrigin[1] = float(y);
    }
    glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    lastStats.drawn = drawScene(viewProj, eye, f, pass);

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
            glUniform1i(glGetUniformLocation(program, "uUsePre"), 0);
            static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            glUniformMatrix4fv(glGetUniformLocation(program, "uModel"), 1, GL_TRUE, identity);
            glBindVertexArray(boxVao);
            glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(lines.size() * sizeof(float)), lines.data(), GL_STATIC_DRAW);
            glDrawArrays(GL_LINES, 0, GLsizei(lines.size() / 3));
            glEnable(GL_DEPTH_TEST);
        }
    }
    glBindVertexArray(0);
    glUseProgram(0);
    if (msaa) {
        // Resolve the multisampled image into the target framebuffer, inside the view rectangle
        glBindFramebuffer(GL_READ_FRAMEBUFFER, msaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(target));
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(0, 0, width, height, x, y, x + width, y + height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(target));
    }
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
}
