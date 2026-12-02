// Viewport quality mode: shadow maps of every light, environment maps and plane mirrors.
#include "editor/viewport.hpp"
#include "editor/viewport_internal.hpp"
#include "materials/image.hpp"
#include "materials/texture.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

using namespace Editor;
using namespace Editor::ViewportDetail;

// The 3 passes of one shadow map (or one face of a point light) into layer `layer`:
// opaque depth, transparent depth, transmittance (product of (1 - alpha)).
void Viewport::shadowPasses(const float viewProj[16], int layer, GLuint depthArray, GLuint transDepthArray,
    GLuint transArray, int vx, int vy, int size) const
{
    glViewport(vx, vy, size, size);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vx, vy, size, size);
    auto depthItems = [&](bool opaque) {
        glUseProgram(depthProgram);
        glUniformMatrix4fv(glGetUniformLocation(depthProgram, "uMat"), 1, GL_TRUE, viewProj);
        GLint model = glGetUniformLocation(depthProgram, "uModel");
        for (const GpuItem &g : gpuItems) {
            float a = g.item->color[3];
            if (g.vertexCount == 0 || g.analyticShadow || (opaque ? a < 0.999f : (a >= 0.999f || a <= 0.0f)))
                continue;
            glUniformMatrix4fv(model, 1, GL_TRUE, g.item->model);
            glBindVertexArray(g.vao);
            glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
        }
    };
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depthArray, 0, layer);
    glDrawBuffer(GL_NONE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    depthItems(true);
    if (hasTranslucent) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, transDepthArray, 0, layer);
        glClear(GL_DEPTH_BUFFER_BIT);
        depthItems(false);
        // Transmittance: every transparent fragment multiplies the stored value by (1 - alpha)
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, 0, 0, 0);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, transArray, 0, layer);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glClearColor(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        glUseProgram(transmitProgram);
        glUniformMatrix4fv(glGetUniformLocation(transmitProgram, "uMat"), 1, GL_TRUE, viewProj);
        for (const GpuItem &g : gpuItems) {
            float a = g.item->color[3];
            if (g.vertexCount == 0 || g.analyticShadow || a >= 0.999f || a <= 0.0f)
                continue;
            glUniform1f(glGetUniformLocation(transmitProgram, "uTransmit"), 1.0f - a);
            glUniformMatrix4fv(glGetUniformLocation(transmitProgram, "uModel"), 1, GL_TRUE, g.item->model);
            glBindVertexArray(g.vao);
            glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
        }
        glDisable(GL_BLEND);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);
        glDrawBuffer(GL_NONE);
        glEnable(GL_DEPTH_TEST);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_SCISSOR_TEST);
}

void Viewport::renderShadows()
{
    std::vector<const ViewLight *> dirs, points;
    for (const ViewLight &l : view->lights) {
        if (l.type == ViewLight::Directional)
            dirs.push_back(&l);
        else if (l.type == ViewLight::Point)
            points.push_back(&l);
    }
    // Same cap as the lighting: every light drawn by the viewport casts a shadow
    lastStats.lightsOverCap = int(dirs.size()) > MAX_LIGHTS || int(points.size()) > MAX_LIGHTS;
    const RayTracer::AABB &b = view->bounds;
    bool bounded = b.min.x <= b.max.x;
    int nDir = bounded ? std::min(int(dirs.size()), MAX_LIGHTS) : 0;
    int nPoint = std::min(int(points.size()), MAX_LIGHTS);
    // Infinite planes shadow analytically in the shader (exact everywhere, and they would
    // otherwise only shadow inside the maps, which are fitted to the bounded objects).
    planeCount = 0;
    for (GpuItem &g : gpuItems) {
        g.analyticShadow = false;
        if (g.vertexCount == 0 || !g.item->planar || planeCount >= MAX_ANALYTIC_PLANES)
            continue;
        g.analyticShadow = true;
        for (int k = 0; k < 3; ++k) {
            planePoints[planeCount][k] = g.item->planePoint[k];
            planeNormals[planeCount][k] = g.item->planeNormal[k];
        }
        planeTransmit[planeCount] = 1.0f - std::clamp(g.item->color[3], 0.0f, 1.0f);
        ++planeCount;
    }
    hasTranslucent = false;
    for (const GpuItem &g : gpuItems)
        hasTranslucent |= g.vertexCount > 0 && !g.analyticShadow && g.item->color[3] < 0.999f && g.item->color[3] > 0.0f;

    // Resolution adapts to the number of lights to keep the memory reasonable
    int wantDirSize = nDir <= 2 ? 2048 : 1024;
    int wantTile = nPoint <= 2 ? 768 : 512;
    bool realloc = nDir != dirLayers || wantDirSize != dirSize || nPoint != pointLayers || wantTile != pointTile
        || (hasTranslucent && !translucentAllocated);
    if (realloc) {
        for (GLuint *t : {&dirDepth, &dirTransDepth, &dirTrans, &pointDepth, &pointTransDepth, &pointTrans})
            deleteTexture(*t);
        dirLayers = nDir;
        dirSize = wantDirSize;
        pointLayers = nPoint;
        pointTile = wantTile;
        translucentAllocated = hasTranslucent;
        if (nDir > 0) {
            dirDepth = makeArray(dirSize, dirSize, nDir, true);
            if (hasTranslucent) {
                dirTransDepth = makeArray(dirSize, dirSize, nDir, true);
                dirTrans = makeArray(dirSize, dirSize, nDir, false);
            }
        }
        if (nPoint > 0) {
            pointDepth = makeArray(pointTile * 3, pointTile * 2, nPoint, true);
            if (hasTranslucent) {
                pointTransDepth = makeArray(pointTile * 3, pointTile * 2, nPoint, true);
                pointTrans = makeArray(pointTile * 3, pointTile * 2, nPoint, false);
            }
        }
        double perTexelBytes = 4.0 + (translucentAllocated ? 5.0 : 0.0);
        shadowBytes = (double(dirSize) * dirSize * nDir + double(pointTile) * pointTile * 6.0 * nPoint) * perTexelBytes;
    }
    if (!shadowFbo)
        glGenFramebuffers(1, &shadowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    glDisable(GL_BLEND);

    double diag = bounded ? (b.max - b.min).length() : 50.0;
    for (int i = 0; i < nDir; ++i) {
        // Orthographic map fitted to the bounded objects only (the 900-unit planes would
        // waste the resolution); receivers behind them are covered by a deep far plane.
        const ViewLight &l = *dirs[i];
        double origin[3] = {0, 0, 0}, dir[3] = {l.vector[0], l.vector[1], l.vector[2]};
        static const double up[3] = {0, 1, 0};
        M4 v = viewMatrix(origin, dir, up);
        double mn[3] = {1e30, 1e30, 1e30}, mx[3] = {-1e30, -1e30, -1e30};
        for (int c = 0; c < 8; ++c) {
            double p[3] = {(c & 1) ? b.max.x : b.min.x, (c & 2) ? b.max.y : b.min.y, (c & 4) ? b.max.z : b.min.z};
            for (int k = 0; k < 3; ++k) {
                double s = v.m[k][0] * p[0] + v.m[k][1] * p[1] + v.m[k][2] * p[2] + v.m[k][3];
                mn[k] = std::min(mn[k], s);
                mx[k] = std::max(mx[k], s);
            }
        }
        double pad = 0.02 * std::max(mx[0] - mn[0], mx[1] - mn[1]) + 0.05;
        toFloat(mul(ortho(mn[0] - pad, mx[0] + pad, mn[1] - pad, mx[1] + pad, mn[2] - diag, mx[2] + 1000.0), v),
            dirMatrices[i]);
        dirTexel[i] = float(std::max(mx[0] - mn[0], mx[1] - mn[1]) / dirSize);
        shadowPasses(dirMatrices[i], i, dirDepth, dirTransDepth, dirTrans, 0, 0, dirSize);
    }
    dirShadowCount = nDir;

    for (int i = 0; i < nPoint; ++i) {
        const ViewLight &l = *points[i];
        double pos[3] = {l.vector[0], l.vector[1], l.vector[2]};
        double farZ = 100.0;
        if (bounded) {
            Math::Point3D c = b.center();
            double d[3] = {c.x - pos[0], c.y - pos[1], c.z - pos[2]};
            farZ = std::max(50.0, std::sqrt(dot3(d, d)) + diag * 2.0);
        }
        pointFar[i] = float(farZ);
        for (int face = 0; face < 6; ++face) {
            float m[16];
            toFloat(mul(perspective(1.0, 1.0, FACE_NEAR, farZ), faceView(face, pos)), m);
            shadowPasses(m, i, pointDepth, pointTransDepth, pointTrans, (face % 3) * pointTile, (face / 3) * pointTile,
                pointTile);
        }
    }
    pointShadowCount = nPoint;
    lastStats.shadowedLights = dirShadowCount + pointShadowCount;
}

// ---------------- Quality: reflections ----------------

// Each reflective object (except planes, which use a true mirror) gets an environment map
// captured from its own centre, without itself.
void Viewport::renderEnvironments()
{
    std::vector<int> reflective;
    for (std::size_t i = 0; i < gpuItems.size(); ++i) {
        GpuItem &g = gpuItems[i];
        g.envLayer = -1;
        if (g.vertexCount > 0 && g.item->reflection > 0.0f && !g.item->planar && int(reflective.size()) < MAX_ENV_OBJECTS)
            reflective.push_back(int(i));
    }
    lastStats.envObjects = int(reflective.size());
    if (reflective.empty())
        return;
    int count = int(reflective.size());
    if (count != envLayers) {
        deleteTexture(envArray);
        glGenTextures(1, &envArray);
        glBindTexture(GL_TEXTURE_2D_ARRAY, envArray);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, ENV_TILE * 3, ENV_TILE * 2, count, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        envLayers = count;
        envBytes = double(ENV_TILE) * ENV_TILE * 6.0 * 4.0 * count;
    }
    if (!envFbo) {
        glGenFramebuffers(1, &envFbo);
        glGenRenderbuffers(1, &envDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, envDepth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, ENV_TILE * 3, ENV_TILE * 2);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, envFbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, envDepth);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    for (int k = 0; k < count; ++k) {
        int index = reflective[k];
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, envArray, 0, k);
        Math::Point3D c = gpuItems[index].item->bounds.center();
        double center[3] = {c.x, c.y, c.z};
        Pass pass;
        pass.shadows = true;
        pass.exclude = index; // the object does not see itself
        for (int face = 0; face < 6; ++face) {
            M4 fv = faceView(face, center);
            float m[16];
            toFloat(mul(perspective(1.0, 1.0, FACE_NEAR, ENV_FAR), fv), m);
            int tx = (face % 3) * ENV_TILE, ty = (face / 3) * ENV_TILE;
            glViewport(tx, ty, ENV_TILE, ENV_TILE);
            glScissor(tx, ty, ENV_TILE, ENV_TILE);
            glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            double forward[3] = {fv.m[2][0], fv.m[2][1], fv.m[2][2]};
            drawScene(m, center, forward, pass);
        }
        gpuItems[index].envLayer = k;
    }
    glDisable(GL_SCISSOR_TEST);
}

// True mirror image for reflective planes: the scene reflected through the plane, seen by the
// real camera, clipped on the camera's side. Depends on the camera, so redone every frame.
void Viewport::renderMirrors(int width, int height, const float viewProj[16], const double eye[3], const double forward[3])
{
    int count = 0;
    for (std::size_t i = 0; i < gpuItems.size(); ++i) {
        GpuItem &g = gpuItems[i];
        g.planar = -1;
        if (g.vertexCount == 0 || !g.item->planar || g.item->reflection <= 0.0f || count >= MAX_PLANAR)
            continue;
        Mirror &mirror = mirrors[count];
        if (!mirror.fbo) {
            glGenFramebuffers(1, &mirror.fbo);
            glGenTextures(1, &mirror.color);
            glGenRenderbuffers(1, &mirror.depth);
        }
        if (mirror.width < width || mirror.height < height) {
            // Created at the reserved size (screen): the view uses its bottom-left corner
            int w = std::max(width, reservedWidth), h = std::max(height, reservedHeight);
            glBindTexture(GL_TEXTURE_2D, mirror.color);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindRenderbuffer(GL_RENDERBUFFER, mirror.depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
            glBindFramebuffer(GL_FRAMEBUFFER, mirror.fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mirror.color, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, mirror.depth);
            mirror.width = w;
            mirror.height = h;
        }
        const float *n = g.item->planeNormal, *p0 = g.item->planePoint;
        double nd = double(n[0]) * p0[0] + double(n[1]) * p0[1] + double(n[2]) * p0[2];
        // Reflection through the plane: x' = x - 2 (n.x - n.p0) n
        float reflectM[16];
        M4 r;
        for (int a = 0; a < 3; ++a) {
            for (int c = 0; c < 3; ++c)
                r.m[a][c] = (a == c ? 1.0 : 0.0) - 2.0 * n[a] * n[c];
            r.m[a][3] = 2.0 * nd * n[a];
        }
        toFloat(r, reflectM);
        double side = double(n[0]) * eye[0] + double(n[1]) * eye[1] + double(n[2]) * eye[2] - nd;
        double sign = side >= 0 ? 1.0 : -1.0;
        double mirroredEye[3], mirroredForward[3];
        for (int a = 0; a < 3; ++a) {
            mirroredEye[a] = eye[a] - 2.0 * side * n[a];
            mirroredForward[a] = forward[a] - 2.0 * (n[0] * forward[0] + n[1] * forward[1] + n[2] * forward[2]) * n[a];
        }
        Pass pass;
        pass.shadows = true;
        pass.environment = true;   // reflective objects seen in the mirror keep their own reflections
        pass.planar = false;       // one bounce: no mirror inside the mirror
        pass.exclude = int(i);
        pass.pre = reflectM;
        pass.clip = true;          // only what is on the camera's side of the plane is reflected
        pass.clipPlane[0] = float(sign * n[0]);
        pass.clipPlane[1] = float(sign * n[1]);
        pass.clipPlane[2] = float(sign * n[2]);
        pass.clipPlane[3] = float(-sign * nd + 1e-4);
        glBindFramebuffer(GL_FRAMEBUFFER, mirror.fbo);
        glViewport(0, 0, width, height);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glEnable(GL_CLIP_DISTANCE0);
        drawScene(viewProj, mirroredEye, mirroredForward, pass);
        glDisable(GL_CLIP_DISTANCE0);
        g.planar = count++;
    }
    lastStats.planarReflectors = count;
}
