// Tests of the editor logic that do not need a window.
//
//   editor_tests                       run every unit test (from the scenes/ directory)
//   editor_tests --render SCENE OUT    progressive render to the end, written as PPM
#include "editor/document.hpp"
#include "editor/editing.hpp"
#include "editor/orbitcamera.hpp"
#include "editor/renderjob.hpp"
#include "editor/sceneview.hpp"
#include "gpu/gpurenderer.hpp"
#include "materials/planet.hpp"
#include "primitives/animation.hpp"
#include "primitives/asteroids.hpp"
#include "primitives/wireframe.hpp"
#include "utility/multithreading.hpp"
#include "utility/sceneparser.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

using namespace Editor;

static int failures = 0;

static void check(bool ok, const std::string &what)
{
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << "\n";
    if (!ok)
        ++failures;
}

static Document docFromText(const std::string &text, const std::string &name = "_test.cfg")
{
    std::ofstream(name, std::ios::binary) << text;
    Document doc;
    std::string error;
    if (!Document::load(name, doc, error))
        std::cout << "load error: " << error << "\n";
    std::remove(name.c_str());
    return doc;
}

static Math::Point3D centerOf(const SceneView &view, const NodePath &path)
{
    for (const DrawItem &it : view.items)
        if (it.path == path)
            return it.bounds.center();
    return Math::Point3D(1e9, 1e9, 1e9);
}

static double dist(const Math::Point3D &a, const Math::Point3D &b)
{
    return (a - b).length();
}

static void testDefaults()
{
    std::vector<std::string> types = primitiveTypes();
    std::vector<std::string> lights = lightTypes();
    types.insert(types.end(), lights.begin(), lights.end());
    types.push_back("group");
    bool all = true;
    for (const std::string &t : types) {
        Document doc = docFromText("camera: 0 0 -5 60 32 18\nambient: 0.5 255 255 255\n");
        doc.path = "_test.cfg";
        insertNode(doc, {}, makeNode(t, Math::Point3D(0.5, 0.25, 1), doc.path));
        std::string error;
        bool ok = validateSceneText(doc.serialize(), doc.path, error);
        if (!ok) {
            std::cout << "   default '" << t << "' rejected: " << error;
            all = false;
        }
    }
    check(all, "default values of the " + std::to_string(types.size()) + " creatable types pass the engine parser");
}

static void testEuler()
{
    double worst = 0.0;
    const double angles[][3] = {{10, 20, 30}, {-45, 89.9, 12}, {170, -60, -120}, {0, 90, 0}, {35, -90, 50}, {0, 0, 0}, {90, 45, 90}};
    for (const auto &a : angles) {
        Math::Matrix4 r = Math::Matrix4::rotation(Math::Vector3D(a[0], a[1], a[2]));
        Math::Vector3D e = eulerFromRotation(r);
        Math::Matrix4 r2 = Math::Matrix4::rotation(e);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                worst = std::max(worst, std::abs(r.m[i][j] - r2.m[i][j]));
    }
    check(worst < 1e-9, "Euler decomposition round trip (incl. ry = +-90), max error " + std::to_string(worst));
}

static void testZeroDelta()
{
    Document doc;
    std::string error;
    Document::load("scene_graph.cfg", doc, error);
    std::string before = doc.serialize();
    bool changed = false;
    for (std::size_t i = 0; i < doc.roots.size(); ++i) {
        NodePath p = {static_cast<int>(i)};
        changed |= translateNode(doc, p, Math::Vector3D(0, 0, 0));
        Math::Matrix4 r;
        Math::Vector3D s;
        std::string why;
        if (getRotationScale(doc, p, r, s, why))
            changed |= setRotationScale(*findNode(doc, p), r, s);
    }
    check(!changed && doc.serialize() == before, "gizmo edits with a zero delta leave the file byte-identical");
}

static void testTranslateInRotatedGroup()
{
    Document doc = docFromText(
        "camera: 0 0 -5 60 32 18\nambient: 0.5 255 255 255\n"
        "transform: rotate 0 90 0\ngroup:\n    sphere: 1 0 0 0.5 255 0 0\nend:\n");
    MeshCache cache;
    NodePath sphere = {2, 0};
    Math::Point3D before = centerOf(buildSceneView(doc, cache), sphere);
    translateNode(doc, sphere, Math::Vector3D(0, 0, 1));
    Math::Point3D after = centerOf(buildSceneView(doc, cache), sphere);
    Math::Point3D expected(before.x, before.y, before.z + 1);
    check(dist(after, expected) < 1e-4, "translate inside a rotated group moves by the world delta");

    // Rotating a sphere's frame: an off-centre torus shows whether the rotation is right
    Document doc2 = docFromText("camera: 0 0 -5 60 32 18\nambient: 0.5 255 255 255\n"
                                "transform: rotate 10 20 30\ntorus: 0 0 0 1 0.2 255 0 0\n");
    Math::Matrix4 r;
    Math::Vector3D s;
    std::string why;
    NodePath torus = {2};
    bool ok = getRotationScale(doc2, torus, r, s, why);
    Math::Matrix4 delta = Math::Matrix4::rotationZ(15);
    Math::Matrix4 target = delta * r;
    setRotationScale(*findNode(doc2, torus), target, s);
    Math::Matrix4 m = nodeMatrix(*findNode(doc2, torus));
    double worst = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            worst = std::max(worst, std::abs(m.m[i][j] - target.m[i][j]));
    check(ok && worst < 1e-5, "rotation written back as 'transform: rotate' reproduces the gizmo matrix");

    Document doc3 = docFromText("camera: 0 0 -5 60 32 18\nambient: 0.5 255 255 255\n"
                                "transform: shear 0.5 0 0 0 0 0\ngroup:\n    sphere: 0 0 0 1 255 0 0\nend:\n");
    check(!getRotationScale(doc3, {2, 0}, r, s, why), "rotation refused under a sheared parent (" + why + ")");
}

static void testPicking()
{
    Document doc = docFromText("camera: 0 0 -5 60 64 36\nambient: 0.5 255 255 255\n"
                               "sphere: 0 0 0 1 255 0 0\nsphere: 3 0 0 0.5 0 255 0\nplane: 0 -1 0 0 1 0 200 200 200\n");
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    OrbitCamera cam;
    cam.setFromScene(view.camera, 5.0);
    double o[3], d[3];
    cam.ray(0, 0, 64.0 / 36.0, o, d);
    auto hit = pick(view, o, d);
    check(hit && *hit == NodePath{2}, "picking the centre pixel returns the big sphere");
    double dir[3] = {3, 0, 5};
    double l = std::sqrt(9.0 + 25.0);
    for (double &x : dir)
        x /= l;
    hit = pick(view, o, dir);
    check(hit && *hit == NodePath{3}, "picking towards (3, 0, 0) returns the small sphere");
    double down[3] = {0, -0.6, 0.8};
    hit = pick(view, o, down);
    check(hit && *hit == NodePath{4}, "picking downwards returns the plane");
}

static void testFractalMeshes()
{
    Document doc = docFromText("camera: 0 0 -5 60 64 36\nambient: 0.5 255 255 255\n"
                               "mandelbulb: 0 0 0 1 8 8 255 0 0\ntanglecube: 3 0 0 0.3 0 255 0\n");
    MeshCache cache;
    auto t0 = std::chrono::steady_clock::now();
    SceneView view = buildSceneView(doc, cache);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::size_t bulb = view.items.size() > 0 ? view.items[0].triangles.size() / (3 * VERTEX_FLOATS) : 0;
    std::size_t tangle = view.items.size() > 1 ? view.items[1].triangles.size() / (3 * VERTEX_FLOATS) : 0;
    check(bulb > 1000 && tangle > 1000, "surface nets: mandelbulb " + std::to_string(bulb) + " triangles, tanglecube "
        + std::to_string(tangle) + " triangles, built in " + std::to_string(int(ms)) + " ms");
    auto t1 = std::chrono::steady_clock::now();
    buildSceneView(doc, cache);
    double cached = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    check(cached < ms / 5 + 5, "rebuild with the mesh cache: " + std::to_string(int(cached)) + " ms");
}

static void testCacheWhileMoving()
{
    Document doc = docFromText("camera: 0 0 -5 60 64 36\nambient: 0.5 255 255 255\n"
                               "mandelbulb: 0 0 0 1 8 8 255 0 0\nobj: assets/torus_knot.obj 3 0 0 1 0 255 0\n");
    MeshCache cache;
    buildSceneView(doc, cache);
    double worst = 0.0;
    for (int i = 0; i < 20; ++i) {
        translateNode(doc, {2}, Math::Vector3D(0.1, 0, 0));
        translateNode(doc, {3}, Math::Vector3D(0, 0.1, 0));
        auto t = std::chrono::steady_clock::now();
        buildSceneView(doc, cache);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    }
    check(cache.implicitMeshes.size() == 1 && cache.objFiles.size() == 1 && worst < 100,
        "moving a fractal and an .obj 20 times keeps one cached mesh each (slowest rebuild "
        + std::to_string(int(worst)) + " ms)");
    // Changing the fractal's shape replaces its cache entry instead of adding one
    Node *bulb = findNode(doc, {2});
    bulb->head.args[5] = "6";
    bulb->head.markEdited();
    buildSceneView(doc, cache);
    check(cache.implicitMeshes.size() == 1 && cache.implicitMeshes.count("mandelbulb|8|6"),
        "changing the fractal parameters replaces its cache entry");
}

static std::string readFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// Restart and pause paths of the progressive renderer (F5 "Relancer", auto render, unfocused window).
static void testRendererRestart(const std::string &scene, const std::string &reference)
{
    RenderRequest req;
    req.sceneText = readFile(scene);
    req.scenePath = scene;
    req.threads = 4;
    req.options.useGpu = false; // exactly the CPU image (the GPU one is checked by testGpu)
    ProgressiveRenderer renderer;
    std::string error;
    bool ok = renderer.start(req, error);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    ok = ok && renderer.start(req, error); // restart while running
    renderer.setPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    bool pausedSeen = renderer.status().paused;
    renderer.setPaused(false);
    renderer.wait();
    std::vector<unsigned char> rgb;
    int w = 0, h = 0;
    std::uint64_t version = ~0ull;
    renderer.copyIfChanged(rgb, w, h, version);
    std::string expected = readFile(reference);
    std::string header = "P6\n" + std::to_string(w) + " " + std::to_string(h) + "\n255\n";
    bool same = expected == header + std::string(rgb.begin(), rgb.end());
    check(ok && pausedSeen && renderer.status().finished && same,
        "renderer restart + pause/resume ends with the exact CLI image");
}

static void testCameraSync()
{
    OrbitCamera cam;
    cam.target[0] = 1;
    cam.target[1] = 0.5;
    cam.target[2] = 2;
    cam.yaw = 0.7;
    cam.pitch = 0.35;
    cam.distance = 6;
    cam.fov = 55;
    std::string line = "camera:";
    for (const std::string &a : cam.cameraArgs(64, 36))
        line += " " + a;
    Document doc = docFromText(line + "\nambient: 0.5 255 255 255\n");
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    double eye[3], r[3], u[3], f[3];
    cam.basis(eye, r, u, f);
    double worst = 0;
    for (int i = 0; i < 3; ++i) {
        worst = std::max(worst, std::abs(view.camera.position[i] - eye[i]) / 10);
        worst = std::max(worst, std::abs(view.camera.right[i] - r[i]));
        worst = std::max(worst, std::abs(view.camera.up[i] - u[i]));
        worst = std::max(worst, std::abs(view.camera.forward[i] - f[i]));
    }
    check(worst < 1e-5, "'view -> camera:' line gives back the same camera (max error " + std::to_string(worst) + ")");
}

static void testFrustumCulling()
{
    OrbitCamera cam; // eye at (0, 0, -5), looking towards +Z
    cam.fov = 60;
    Frustum f = cam.frustum(1.0);
    using RayTracer::AABB;
    using Math::Point3D;
    bool front = f.visible(AABB(Point3D(-0.5, -0.5, -0.5), Point3D(0.5, 0.5, 0.5)));
    bool behind = f.visible(AABB(Point3D(-0.5, -0.5, -10), Point3D(0.5, 0.5, -9)));
    bool beside = f.visible(AABB(Point3D(50, -0.5, -0.5), Point3D(51, 0.5, 0.5)));
    bool above = f.visible(AABB(Point3D(-0.5, 40, 0), Point3D(0.5, 41, 1)));
    // Straddling the right edge: at z = 0 (distance 5) the half width is 5 * tan(30) ~ 2.89
    bool straddling = f.visible(AABB(Point3D(2.5, -0.5, -0.5), Point3D(3.5, 0.5, 0.5)));
    bool aroundEye = f.visible(AABB(Point3D(-1, -1, -6), Point3D(1, 1, -4)));
    check(front && !behind && !beside && !above && straddling && aroundEye,
        "frustum culling: front / edge / around the eye kept, behind / beside / above culled");
}

static int renderToFile(const std::string &scene, const std::string &out)
{
    std::ifstream in(scene, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    RenderRequest req;
    req.sceneText = text.str();
    req.scenePath = scene;
    req.threads = 8;
    ProgressiveRenderer renderer;
    std::string error;
    if (!renderer.start(req, error)) {
        std::cerr << error;
        return 84;
    }
    renderer.wait();
    std::vector<unsigned char> rgb;
    int w = 0, h = 0;
    std::uint64_t version = ~0ull;
    renderer.copyIfChanged(rgb, w, h, version);
    std::ofstream o(out, std::ios::binary);
    o << "P6\n" << w << " " << h << "\n255\n";
    o.write(reinterpret_cast<const char *>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    std::cout << "rendered " << scene << " (" << w << "x" << h << ", " << renderer.status().passCount << " passes)\n";
    return 0;
}

static const char *ANIMATED_SCENE =
    "camera: 0 2 -8 50 320 180 0 0 0\n"
    "animation: 4 24\n"
    "ambient: 0.3 255 255 255\n"
    "# spinning\n"
    "transform: translate 0 1 0\n"
    "animate: rotate 0 90 0\n"
    "animate: oscillate 0 0.5 0 2   # bounce\n"
    "sphere: 2 0 0 0.5 200 50 50\n"
    "animate: rotate 0 -45 0\n"
    "group: 0 0 0\n"
    "    sphere: 3 0 0 0.25 50 50 200\n"
    "end:\n"
    "animate: morph power 3 4\n"
    "mandelbulb: -3 1 0 1 8 4 230 160 90\n";

// Wireframe obj with waves and flow: one item per colour band (some may be empty), finite scene
// bounds (an empty band must not spread infinite bounds: the orbit camera frames them), re-meshed
// with the time.
static void testWireframe()
{
    Document doc = docFromText("camera: 0 0 -6.5 50 64 64\nanimate: flow 10\nmaterial: emissive\n"
                               "material: wireframe 0.0035 2\nmaterial: wave 255 205 90 6 3\n"
                               "obj: assets/torus_knot.obj 0 0 0 2.5 70 88 120\n");
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    std::size_t parts = 0, empty = 0;
    bool emissive = true;
    for (const DrawItem &it : view.items) {
        ++parts;
        empty += it.triangles.empty() ? 1 : 0;
        emissive &= it.emissive;
    }
    const RayTracer::AABB &b = view.bounds;
    bool finite = std::isfinite(b.min.x) && std::isfinite(b.max.x) && b.max.x - b.min.x < 10.0 && b.max.x > b.min.x;
    check(parts == 16 && emissive && finite, "wireframe obj: 16 colour bands (" + std::to_string(empty)
        + " empty), emissive, finite scene bounds");
    SceneView later = buildSceneView(doc, cache, 1.0, true, true);
    bool moved = later.items.size() == view.items.size() && !later.items.empty()
        && later.items[0].triangles != view.items[0].triangles;
    check(moved, "animate: flow re-meshes the wireframe with the time");

    // An open tube (3 rings of 4, the last ring not joined to the first) gets its plain edges:
    // 12 around the rings + 8 along, never a wire from the last ring back to the first
    RayTracer::ObjMesh open;
    for (int i = 0; i < 12; ++i)
        open.vertices.emplace_back(std::cos(i % 4 * 1.5707963), std::sin(i % 4 * 1.5707963), i / 4);
    for (std::size_t r = 0; r < 2; ++r)
        for (std::size_t j = 0; j < 4; ++j)
            open.faces.push_back({r * 4 + j, (r + 1) * 4 + j, (r + 1) * 4 + (j + 1) % 4, r * 4 + (j + 1) % 4});
    RayTracer::WireframeStyle style;
    std::size_t openWires = RayTracer::wireframeCage(open, style).wires.size();
    for (std::size_t j = 0; j < 4; ++j) // close it: the same mesh is now a tube of 3 rings
        open.faces.push_back({8 + j, j, (j + 1) % 4, 8 + (j + 1) % 4});
    std::size_t closedWires = RayTracer::wireframeCage(open, style).wires.size();
    check(openWires == 20 && closedWires == 24, "wireframe: an open tube keeps its edges, a closed one is a tube ("
        + std::to_string(openWires) + " / " + std::to_string(closedWires) + " wires)");

    // Without wireframe: the solid tube, coloured by the waves and slid by the flow
    Document solid = docFromText("camera: 0 0 -6.5 50 64 64\nambient: 1 255 255 255\nanimate: flow 10\n"
                                 "material: wave 255 205 90 6 3\nobj: assets/torus_knot.obj 0 0 0 2.5 70 88 120\n");
    MeshCache solidCache;
    SceneView still = buildSceneView(solid, solidCache);
    SceneView flowing = buildSceneView(solid, solidCache, 1.0, true, true);
    std::size_t solidTriangles = 0;
    for (const DrawItem &it : still.items)
        solidTriangles += it.triangles.size();
    std::string error;
    bool engine = validateSceneText(solid.serialize(), "_solid.cfg", error);
    check(engine && still.items.size() == 16 && solidTriangles > 0 && flowing.items.size() == 16
        && flowing.items[0].triangles != still.items[0].triangles,
        "solid obj tube: waves and flow without wireframe, in the engine and the view " + error);
}

// The engine against the reference images of the README (screenshots/): any change of a pixel fails
static void testScreenshots()
{
    for (const char *name : {"spheres", "cones", "limited_cylinders", "torus_test", "triangles", "material_refraction",
             "transform_shear", "texture_chessboard", "torus_knot_wire", "mobius"}) {
        RayTracer::Scene scene;
        RayTracer::Camera camera;
        RayTracer::RenderSettings settings;
        settings.ignoreCluster = true;
        std::string file = std::string(name) + ".cfg";
        bool same = RayTracer::SceneParser::loadScene(file, scene, camera, settings);
        if (same) {
            std::vector<unsigned char> rgb = RayTracer::toRGB(RayTracer::renderMultithreaded(scene, camera, settings));
            std::string header = "P6\n" + std::to_string(settings.width) + " " + std::to_string(settings.height) + "\n255\n";
            same = readFile("../screenshots/" + std::string(name) + ".ppm") == header + std::string(rgb.begin(), rgb.end());
        }
        check(same, file + " renders exactly like screenshots/" + name + ".ppm");
    }
}

// Bytes of a PPM file without its header
static std::string ppmPixels(const std::string &ppm)
{
    std::size_t pos = 0;
    for (int fields = 0; fields < 4 && pos < ppm.size(); ++fields) {
        while (pos < ppm.size() && std::isspace(static_cast<unsigned char>(ppm[pos])))
            ++pos;
        while (pos < ppm.size() && !std::isspace(static_cast<unsigned char>(ppm[pos])))
            ++pos;
    }
    return pos < ppm.size() ? ppm.substr(pos + 1) : std::string();
}

// Same image up to the rounding of the GPU: tiny average difference, very few visible pixels
static bool closeImages(const std::vector<unsigned char> &rgb, const std::string &expected, std::string &detail)
{
    if (rgb.size() != expected.size() || rgb.empty()) {
        detail = "size " + std::to_string(rgb.size()) + " instead of " + std::to_string(expected.size());
        return false;
    }
    double sum = 0.0;
    std::size_t visible = 0;
    for (std::size_t i = 0; i < rgb.size(); i += 3) {
        int worst = 0;
        for (std::size_t c = 0; c < 3; ++c) {
            int d = std::abs(int(rgb[i + c]) - int(static_cast<unsigned char>(expected[i + c])));
            sum += d;
            worst = std::max(worst, d);
        }
        visible += worst > 16;
    }
    double mean = sum / rgb.size(), share = 3.0 * visible / rgb.size();
    detail = "mean " + std::to_string(mean) + ", " + std::to_string(share * 100) + " % visible";
    return mean < 0.5 && share < 0.01;
}

// The GPU raytracer against the CPU references, within the rounding of single precision. Skipped
// without a graphics card (OpenGL 4.3): the CPU renders instead, as checked last.
static void testGpu()
{
    std::string why;
    if (!RayTracer::Gpu::available(&why)) {
        std::cout << "[SKIP] GPU raytracer: " << why << "\n";
    } else {
        for (const char *name : {"spheres", "cones", "limited_cylinders", "torus_test", "triangles", "material_refraction",
                 "transform_shear", "texture_chessboard", "torus_knot_wire", "mobius", "mandelbulb", "texture_file",
                 "normal_mapping", "antialiasing_adaptive", "obj_file", "scene_graph", "transparency_test"}) {
            RayTracer::Scene scene;
            RayTracer::Camera camera;
            RayTracer::RenderSettings settings;
            settings.ignoreCluster = true;
            std::string file = std::string(name) + ".cfg", detail = "invalid scene";
            std::vector<Math::Vector3D> pixels;
            bool ok = RayTracer::SceneParser::loadScene(file, scene, camera, settings)
                && RayTracer::Gpu::render(scene, camera, settings, pixels, detail)
                && closeImages(RayTracer::toRGB(pixels), ppmPixels(readFile("../screenshots/" + std::string(name) + ".ppm")),
                    detail);
            check(ok, file + " on the GPU looks like screenshots/" + name + ".ppm (" + detail + ")");
        }
        // The editor's progressive renderer on the GPU
        RenderRequest req;
        req.sceneText = readFile("texture_chessboard.cfg");
        req.scenePath = "texture_chessboard.cfg";
        ProgressiveRenderer renderer;
        std::string error, detail;
        bool ok = renderer.start(req, error);
        renderer.wait();
        std::vector<unsigned char> rgb;
        int w = 0, h = 0;
        std::uint64_t version = ~0ull;
        renderer.copyIfChanged(rgb, w, h, version);
        RenderStatus st = renderer.status();
        ok = ok && st.finished && st.device.rfind("GPU", 0) == 0
            && closeImages(rgb, ppmPixels(readFile("../screenshots/texture_chessboard.ppm")), detail);
        check(ok, "progressive render on the GPU (" + st.device + ", " + detail + ")");
        // Hybrid: the GPU and the CPU threads share the blocks of one image
        for (const char *name : {"material_refraction", "antialiasing_adaptive"}) {
            RayTracer::Scene scene;
            RayTracer::Camera camera;
            RayTracer::RenderSettings settings;
            settings.ignoreCluster = true;
            settings.hybrid = true;
            std::string file = std::string(name) + ".cfg", hybridDetail = "invalid scene";
            RayTracer::RenderReport report;
            bool hybridOk = RayTracer::SceneParser::loadScene(file, scene, camera, settings);
            std::vector<unsigned char> image = RayTracer::toRGB(RayTracer::render(scene, camera, settings, &report));
            hybridOk = hybridOk && report.gpu && closeImages(image,
                ppmPixels(readFile("../screenshots/" + std::string(name) + ".ppm")), hybridDetail);
            check(hybridOk, file + " on the GPU and the CPU together (" + report.device + ", " + hybridDetail + ")");
        }
    }
    // --cpu / RAYTRACER_GPU=0 / no graphics card: the CPU renders
    RayTracer::Scene scene;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    settings.ignoreCluster = true;
    settings.useGpu = false;
    RayTracer::RenderReport report;
    bool loaded = RayTracer::SceneParser::loadScene("spheres.cfg", scene, camera, settings);
    std::vector<unsigned char> rgb = RayTracer::toRGB(RayTracer::render(scene, camera, settings, &report));
    check(loaded && !report.gpu && report.device.rfind("CPU", 0) == 0
        && ppmPixels(readFile("../screenshots/spheres.ppm")) == std::string(rgb.begin(), rgb.end()),
        "without the GPU, RayTracer::render is the exact CPU image");
}

// --antialiasing / the render tab: the scene's "antialiasing:" line is ignored, and the same
// arguments are checked like the scene line
static void testAntialiasingOverride()
{
    RayTracer::Scene scene;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    settings.ignoreCluster = true;
    std::string error;
    bool ok = RayTracer::SceneParser::parseAntialiasingArgs({"adaptive", "3", "12"}, settings, error);
    settings.fixedAntialiasing = true;
    ok = ok && RayTracer::SceneParser::loadScene("epic.cfg", scene, camera, settings); // "antialiasing: adaptive 2 16"
    RayTracer::RenderSettings other;
    bool refused = !RayTracer::SceneParser::parseAntialiasingArgs({"17"}, other, error)
        && !RayTracer::SceneParser::parseAntialiasingArgs({"adaptive", "2"}, other, error)
        && !RayTracer::SceneParser::parseAntialiasingArgs({"x"}, other, error);
    check(ok && settings.adaptive && settings.adaptiveDepth == 3 && settings.adaptiveThreshold == 12.0 && refused
        && RayTracer::SceneParser::antialiasingArgs(settings) == "adaptive 3 12",
        "a given antialiasing replaces the scene's, invalid values are refused");
}

static void testAnimation()
{
    // Engine: at rest at t = 0, and the expected movement later
    RayTracer::Transform t0, t1;
    std::vector<RayTracer::Morph> morphs;
    std::string error;
    bool ok = RayTracer::Animation::applyLine({"rotate", "0", "45", "0"}, 0.0, t0, morphs, error)
        && RayTracer::Animation::applyLine({"rotate", "0", "45", "0"}, 2.0, t1, morphs, error);
    Math::Matrix4 m0 = t0.matrix(), m1 = t1.matrix();
    Math::Point3D p1 = m1.transformPoint(Math::Point3D(1, 0, 0));
    check(ok && dist(m0.transformPoint(Math::Point3D(1, 2, 3)), Math::Point3D(1, 2, 3)) < 1e-12
        && std::abs(p1.x) < 1e-9 && std::abs(std::abs(p1.z) - 1) < 1e-9,
        "animate: rotate is at rest at t = 0 and turns 90 degrees in 2 s at 45 deg/s");
    std::vector<double> values = {0, 0, 0, 1, 8, 4, 230, 160, 90};
    morphs.clear();
    RayTracer::Animation::applyLine({"morph", "power", "3", "4"}, 0.0, t0, morphs, error);
    bool atRest = RayTracer::Animation::applyMorphs(morphs, "x y z scale power iterations r g b [alpha]", 0.0, values, error)
        && values[4] == 8.0;
    bool half = RayTracer::Animation::applyMorphs(morphs, "x y z scale power iterations r g b [alpha]", 2.0, values, error)
        && std::abs(values[4] - 3.0) < 1e-12;
    std::string unknown;
    bool refused = !RayTracer::Animation::applyMorphs({RayTracer::Morph{"nope", 1, 1}}, "x y z radius r g b [alpha]", 1.0,
        values, unknown) && !unknown.empty();
    check(atRest && half && refused, "animate: morph goes to the target at half the period, unknown parameters refused");

    // Parser: valid scene, morph refused on a group, bad period refused
    std::string text = ANIMATED_SCENE;
    check(validateSceneText(text, "_anim.cfg", error), "the engine parser accepts 'animate:' and 'animation:' lines");
    check(!validateSceneText("camera: 0 0 -5 60 64 64\nanimate: morph radius 2 1\ngroup:\nsphere: 0 0 0 1 255 0 0\nend:\n",
              "_anim.cfg", error)
            && !validateSceneText("camera: 0 0 -5 60 64 64\nanimate: oscillate 0 1 0 0\nsphere: 0 0 0 1 255 0 0\n",
                "_anim.cfg", error),
        "'animate: morph' on a group and a zero period are refused");
    check(!validateSceneText("camera: 0 0 -5 60 64 64\nanimate: morph power 20 4\nmandelbulb: 0 0 0 1 8 4 255 0 0\n",
              "_anim.cfg", error) && error.find("target") != std::string::npos,
        "a morph target outside the primitive's range is refused at load time, not at t = PERIOD / 2");

    // Document: lossless round trip, animate lines kept as prefix lines
    Document doc = docFromText(text);
    check(doc.serialize() == text, "round trip of a scene with 'animate:' lines is byte-identical");
    AnimationInfo info = animationInfo(doc);
    check(info.animated && info.morphs && info.defined && info.duration == 4.0 && info.fps == 24.0,
        "animation info: animated, morphs, duration 4 s at 24 fps");

    // View: the GPU movement (rest triangles + model) puts the objects where the raytracer does
    MeshCache cache;
    SceneView rest = buildSceneView(doc, cache);
    SceneView moved = buildSceneView(doc, cache, 1.0);
    Math::Point3D c0 = centerOf(rest, {3}), c1 = centerOf(moved, {3});
    // sphere at (2, 0, 0) + translate (0, 1, 0), pivot = centre: at t = 1 the rotation of 90
    // degrees around its own centre leaves it in place and the bounce lifts it by 0.5 * sin(pi) = 0.
    // At t = 0.5: lifted by 0.5 * sin(pi / 2) = 0.5.
    SceneView half05 = buildSceneView(doc, cache, 0.5);
    Math::Point3D c05 = centerOf(half05, {3});
    bool sphereOk = dist(c0, Math::Point3D(2, 1, 0)) < 0.02 && dist(c1, Math::Point3D(2, 1, 0)) < 0.02
        && dist(c05, Math::Point3D(2, 1.5, 0)) < 0.02;
    // moon in a group rotating at -45 deg/s around the origin: at t = 2, (3, 0, 0) -> (0, 0, -3) or (0, 0, 3)
    SceneView two = buildSceneView(doc, cache, 2.0);
    Math::Point3D moon = centerOf(two, {4, 0});
    bool moonOk = std::abs(moon.x) < 0.02 && std::abs(std::abs(moon.z) - 3) < 0.02 && std::abs(moon.y) < 0.02;
    // The same moon through the rest view moved with animateSceneView (what the playback does)
    animateSceneView(doc, rest, 2.0);
    Math::Point3D moon2 = centerOf(rest, {4, 0});
    check(sphereOk && moonOk && dist(moon, moon2) < 1e-6,
        "animated positions: bounce of the sphere, orbit of the grouped moon, playback == rebuild");

    // Picking follows the movement: the moon at t = 2 is found where it is now
    double o[3] = {moon.x, moon.y + 5, moon.z}, d[3] = {0, -1, 0};
    std::optional<NodePath> hit = pick(two, o, d);
    check(hit && *hit == NodePath({4, 0}), "picking finds the moon at its animated position");

    // Morph: the fractal mesh changes with the time, the rest mesh stays cached
    SceneView morphed = buildSceneView(doc, cache, 2.0, true, true);
    bool onlyBulb = morphed.items.size() == 1 && morphed.items[0].path == NodePath({5}) && morphed.items[0].morphing;
    std::size_t restTriangles = 0;
    for (const DrawItem &it : buildSceneView(doc, cache).items)
        if (it.path == NodePath({5}))
            restTriangles = it.triangles.size();
    check(onlyBulb && !morphed.items[0].triangles.empty() && morphed.items[0].triangles.size() != restTriangles,
        "background re-mesh builds only the deforming Mandelbulb, with another shape");

    // Editing: the gizmo rewrites the rest pose before the animation lines
    Node *sphere = findNode(doc, {3});
    Math::Matrix4 r = Math::Matrix4::rotation(Math::Vector3D(0, 30, 0));
    bool changed = sphere && setRotationScale(*sphere, r, Math::Vector3D(1, 1, 1));
    std::size_t rotateIndex = 99, animateIndex = 99;
    for (std::size_t i = 0; sphere && i < sphere->prefix.size(); ++i) {
        if (sphere->prefix[i].command == "transform" && sphere->prefix[i].args[0] == "rotate" && rotateIndex == 99)
            rotateIndex = i;
        if (sphere->prefix[i].command == "animate" && animateIndex == 99)
            animateIndex = i;
    }
    check(changed && rotateIndex < animateIndex && sphere->prefix.size() == 4,
        "gizmo rotation written before the 'animate:' lines, which are kept");
}

// Torus and Möbius strip as tubes: same surfaces as the engine's shapes, seam of the twisted strip,
// a whole lap of flow gives the same cage, flow refused where there is nothing to slide along
static void testPrimitiveTubes()
{
    const double R = 2.0, r = 0.5;
    const std::vector<double> values = {1, -1, 3, R, r, 200, 100, 50};
    RayTracer::TubeMesh torus, strip;
    bool built = RayTracer::primitiveTube("torus", values, false, torus)
        && RayTracer::primitiveTube("mobius", values, false, strip)
        && !RayTracer::primitiveTube("sphere", {0, 0, 0, 1, 255, 255, 255}, false, torus);
    RayTracer::primitiveTube("torus", values, false, torus);
    double worst = 0.0;
    for (const Math::Point3D &q : torus.vertices) { // (sqrt(x^2 + y^2) - R)^2 + z^2 = r^2
        double x = q.x - 1, y = q.y + 1, z = q.z - 3, d = std::sqrt(x * x + y * y) - R;
        worst = std::max(worst, std::abs(d * d + z * z - r * r));
    }
    for (const Math::Point3D &q : strip.vertices) { // the cubic of MobiusStrip::hit
        double x = q.x - 1, y = q.y + 1, z = q.z - 3;
        worst = std::max(worst, std::abs(-R * R * y + x * x * y + y * y * y - 2 * R * x * z - 2 * x * x * z
            - 2 * y * y * z + y * z * z));
    }
    check(built && worst < 1e-9, "torus / mobius tubes lie on the engine's surfaces (error " + std::to_string(worst)
        + "), no tube for a sphere");

    RayTracer::TubeMesh cageMesh;
    RayTracer::primitiveTube("mobius", values, true, cageMesh);
    RayTracer::WireframeStyle style;
    auto longest = [](const RayTracer::WireCage &cage) {
        double l = 0.0;
        for (const auto &w : cage.wires)
            l = std::max(l, (w.b - w.a).length());
        return l;
    };
    auto midpoints = [](const RayTracer::WireCage &cage) {
        std::vector<std::array<long, 3>> m;
        for (const auto &w : cage.wires)
            m.push_back({std::lround((w.a.x + w.b.x) * 5e5), std::lround((w.a.y + w.b.y) * 5e5),
                std::lround((w.a.z + w.b.z) * 5e5)});
        std::sort(m.begin(), m.end());
        return m;
    };
    RayTracer::WireCage still = RayTracer::wireframeCage(cageMesh, style);
    style.flowing = true;
    style.flow = 360.0;
    RayTracer::WireCage lap = RayTracer::wireframeCage(cageMesh, style);
    style.flow = 37.0;
    RayTracer::WireCage moved = RayTracer::wireframeCage(cageMesh, style);
    double spacing = 2 * M_PI * (R + r) / cageMesh.rings();
    check(longest(still) < 2 * spacing && longest(moved) < 2 * spacing && midpoints(still) == midpoints(lap)
        && midpoints(still) != midpoints(moved),
        "mobius cage: no wire across the twisted seam or the strip, a whole lap of flow gives the same cage");

    std::string error;
    bool sphereRefused = !validateSceneText("camera: 0 0 -5 60 64 36\nanimate: flow 10\nsphere: 0 0 0 1 255 0 0\n",
        "_flow.cfg", error);
    Document doc = docFromText("camera: 0 0 -5 60 64 36\nambient: 1 255 255 255\nanimate: flow 10\n"
                               "material: wave 255 205 90 4 2\ntorus: 0 0 0 2 0.5 70 88 120\n"
                               "material: wireframe 0.02 2\nmobius: 0 0 0 2 0.5 70 88 120\n");
    bool engine = validateSceneText(doc.serialize(), "_flow.cfg", error);
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    std::size_t torusItems = 0, stripItems = 0;
    for (const DrawItem &it : view.items) {
        torusItems += it.path == NodePath{2} ? 1 : 0;
        stripItems += it.path == NodePath{3} ? 1 : 0;
    }
    // The waves must travel: the colour seen at one place changes with the time, and comes back
    // after one whole wave (4 waves of 90 degrees at 45 degrees per second: 2 s)
    // Seen along +z through `at`
    auto colorAt = [](const std::string &shape, const Math::Point3D &at, double time) {
        RayTracer::Scene scene;
        RayTracer::Camera camera;
        RayTracer::RenderSettings settings;
        settings.time = time;
        std::stringstream silent;
        RayTracer::SceneParser::loadSceneFromString("camera: 0 0 -9 50 64 64\nambient: 1 255 255 255\n"
            "animate: flow 45\nmaterial: wave 255 205 90 4 3\n" + shape + "\n", "_flow.cfg", scene, camera, settings, silent);
        RayTracer::HitRecord hit = scene.raycast(RayTracer::Ray(Math::Point3D(at.x, at.y, -9), Math::Vector3D(0, 0, 1)));
        return hit.hit ? hit.color.x : -1.0;
    };
    const Math::Point3D onKnot = RayTracer::loadOBJMesh("assets/torus_knot.obj", Math::Point3D(0, 0, 0), 2.5).vertices[0];
    bool travels = true;
    for (const auto &[shape, at] : {std::pair<std::string, Math::Point3D>{"torus: 0 0 0 1.5 0.5 70 88 120", {1.5, 0.2, 0}},
             {"obj: assets/torus_knot.obj 0 0 0 2.5 70 88 120", onKnot}}) {
        double start = colorAt(shape, at, 0.0), later = colorAt(shape, at, 0.5), loop = colorAt(shape, at, 2.0);
        travels &= start >= 0.0 && std::abs(start - later) > 1.0 && std::abs(start - loop) < 1.0;
    }
    check(travels, "animate: flow moves the waves of a torus and of a solid obj tube, back in place after one wave");
    check(sphereRefused && engine && torusItems == 16 && stripItems == 1,
        "flow refused on a sphere; torus with waves (16 bands) and mobius wireframe in the engine and the view " + error);
}

// Asteroid belt of a torus: same belt for the same seed, rocks inside the torus (plus their size),
// back in place after a whole orbit, shown by the editor
static void testAsteroids()
{
    const std::vector<double> torus = {0, 0, 0, 3, 0.6, 140, 130, 120};
    RayTracer::WireframeStyle style;
    style.color = Math::Vector4D(140, 130, 120, 1);
    RayTracer::AsteroidBelt belt{300, 0.1, 7};
    auto rocks = RayTracer::asteroidBelt(torus, belt, style);
    auto again = RayTracer::asteroidBelt(torus, belt, style);
    belt.seed = 8;
    auto other = RayTracer::asteroidBelt(torus, belt, style);
    belt.seed = 7;
    style.flow = 360.0;
    auto orbit = RayTracer::asteroidBelt(torus, belt, style);
    style.flow = 30.0;
    auto moved = RayTracer::asteroidBelt(torus, belt, style);
    double outside = 0.0, drift = 0.0;
    for (std::size_t i = 0; i < rocks.size(); ++i) {
        const Math::Point3D &p = rocks[i].a;
        double d = std::sqrt(p.x * p.x + p.y * p.y) - 3.0;
        outside = std::max(outside, std::sqrt(d * d + p.z * p.z) - 0.6 - 0.1 * 1.1);
        drift = std::max(drift, (orbit[i].a - p).length());
    }
    bool same = rocks.size() == 300 * 80 && again.size() == rocks.size() && other.size() == rocks.size()
        && again[123].a.x == rocks[123].a.x && other[123].a.x != rocks[123].a.x && moved[123].a.x != rocks[123].a.x;
    check(same && outside <= 1e-9 && drift < 1e-9, "asteroid belt: 300 rocks of 80 faces, same seed same belt, inside "
        "the torus, back in place after a whole orbit");

    std::string error;
    Document doc = docFromText("camera: 0 0 -9 60 64 36\nambient: 1 255 255 255\nanimate: flow 20\n"
                               "material: asteroids 200 0.08 3\ntorus: 0 0 0 3 0.6 140 130 120\n");
    bool engine = validateSceneText(doc.serialize(), "_belt.cfg", error);
    bool refused = !validateSceneText("camera: 0 0 -9 60 64 36\nmaterial: asteroids 0.5 0.1\ntorus: 0 0 0 3 0.6 1 1 1\n",
        "_belt.cfg", error);
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    std::size_t triangles = 0;
    for (const DrawItem &it : view.items)
        triangles += it.path == NodePath{2} ? it.triangles.size() / (VERTEX_FLOATS * 3) : 0;
    check(engine && refused && triangles == 200 * 80, "asteroids on a torus in the engine and the view ("
        + std::to_string(triangles) + " triangles), a fractional count refused");
}

// "material: planet NAME": a shared procedural map, no seam at the date line, in the engine and the view
static void testPlanets()
{
    bool seamless = true, shared = true;
    for (const std::string &name : RayTracer::planetNames()) {
        auto map = RayTracer::planetImage(name);
        shared = shared && map == RayTracer::planetImage(name) && map->getWidth() == 2 * map->getHeight();
        // Across the date line (last column -> first) the colours change no more than between two
        // neighbour columns elsewhere
        const double w = map->getWidth(), h = map->getHeight();
        double seam = 0.0, inside = 0.0;
        for (int row = 0; row < map->getHeight(); ++row) {
            double v = (row + 0.5) / h;
            seam += (map->sample((w - 0.5) / w, v) - map->sample(0.5 / w, v)).length();
            inside += (map->sample(0.5 / w, v) - map->sample(1.5 / w, v)).length();
        }
        seamless = seamless && seam <= 1.5 * inside + 1.0;
        if (seam > 1.5 * inside + 1.0)
            std::cout << "  seam of " << name << ": " << seam << " against " << inside << "\n";
    }
    Math::Vector3D pole = RayTracer::planetImage("earth")->sample(0.3, 0.999);
    check(seamless && shared && pole.x > 200 && pole.z > 200, "planet maps: shared, no seam, white Earth poles");

    std::string error;
    const std::string head = "camera: 0 0 -5 60 64 36\nambient: 1 255 255 255\n";
    Document doc = docFromText(head + "material: planet mars\nsphere: 0 0 0 1 255 255 255\n");
    bool engine = validateSceneText(doc.serialize(), "_planet.cfg", error);
    bool refused = !validateSceneText(head + "material: planet pluto\nsphere: 0 0 0 1 255 255 255\n", "_planet.cfg", error);
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    bool drawn = view.items.size() == 1 && view.items[0].texture == DrawItem::Image
        && view.items[0].imagePath == "planet:mars" && view.items[0].mapping == 1;
    check(engine && refused && drawn, "material: planet in the engine and the view, an unknown name refused");

    // Saturn's rings: see-through in the B ring (1.53 to 1.95 radii), nothing in the Cassini division
    // (1.95 to 2.03: almost empty), tilted with the planet, and one see-through item per ring in the view
    auto rayAt = [&](double x, double y) {
        RayTracer::Scene scene;
        RayTracer::Camera camera;
        RayTracer::RenderSettings settings;
        std::stringstream silent;
        RayTracer::SceneParser::loadSceneFromString(head + "material: planet saturn\ntransform: rotate 90 0 0\n"
            "sphere: 0 0 0 1 255 255 255\n", "_saturn.cfg", scene, camera, settings, silent);
        return scene.raycast(RayTracer::Ray(Math::Point3D(x, y, -9), Math::Vector3D(0, 0, 1)));
    };
    RayTracer::HitRecord ring = rayAt(1.75, 0.0), gap = rayAt(1.99, 0.0), past = rayAt(2.6, 0.0);
    Document saturn = docFromText(head + "material: planet saturn\nsphere: 0 0 0 1 255 255 255\n");
    SceneView ringed = buildSceneView(saturn, cache);
    bool items = ringed.items.size() == 1 + RayTracer::planetRingBands("saturn").size()
        && ringed.items.back().color[3] < 1.0f && ringed.items.back().texture == DrawItem::None;
    check(ring.hit && ring.color.w > 0.0 && ring.color.w < 1.0 && (!gap.hit || gap.color.w < 0.05) && !past.hit && items,
        "Saturn's rings: see-through, a gap at the Cassini division, drawn in the view");
}

// Duration / fps of the timeline: the "animation:" line is added after the camera, then edited in place
static void testAnimationTiming()
{
    Document doc = docFromText("camera: 0 0 -5 60 64 36\nambient: 1 255 255 255\nanimate: rotate 0 90 0\n"
                               "sphere: 0 0 0 1 255 0 0\n");
    bool added = setAnimationTiming(doc, 24, 30);
    std::string afterAdd = doc.serialize();
    bool edited = setAnimationTiming(doc, 6.5, 60);
    bool unchanged = !setAnimationTiming(doc, 6.5, 60);
    AnimationInfo info = animationInfo(doc);
    std::string error;
    check(added && afterAdd.rfind("camera: 0 0 -5 60 64 36\nanimation: 24 30\n", 0) == 0 && edited && unchanged
        && info.defined && info.duration == 6.5 && info.fps == 60
        && validateSceneText(doc.serialize(), "_timing.cfg", error),
        "timeline duration / fps: 'animation:' added after the camera, then edited in place");
}

static void testNewScene()
{
    Document doc = Document::createNew("_new_scene.cfg");
    std::string error;
    check(doc.untitled && doc.camera() != nullptr && !doc.roots.empty(),
        "new scene: untitled, with a camera and default nodes");
    check(validateSceneText(doc.serialize(), doc.path, error), "new scene passes the engine parser");
    MeshCache cache;
    SceneView view = buildSceneView(doc, cache);
    check(view.camera.valid && !view.items.empty(), "new scene is shown (camera + ground)");
    // Objects added to it, then saved: the file reads back identically
    insertNode(doc, {}, makeNode("sphere", Math::Point3D(0, 1, 0), doc.path));
    bool saved = doc.save("_new_scene.cfg", error);
    Document back;
    bool loaded = Document::load("_new_scene.cfg", back, error);
    std::remove("_new_scene.cfg");
    check(saved && loaded && !back.untitled && back.serialize() == doc.serialize(),
        "new scene with an added sphere saved and read back identically");
}

int main(int argc, char **argv)
{
    if (argc == 4 && std::string(argv[1]) == "--render")
        return renderToFile(argv[2], argv[3]);
    testDefaults();
    testEuler();
    testZeroDelta();
    testTranslateInRotatedGroup();
    testPicking();
    testFractalMeshes();
    testCacheWhileMoving();
    testCameraSync();
    testFrustumCulling();
    testAnimation();
    testWireframe();
    testPrimitiveTubes();
    testAsteroids();
    testPlanets();
    testAnimationTiming();
    testNewScene();
    testScreenshots();
    testGpu();
    testAntialiasingOverride();
    testRendererRestart("spheres.cfg", "../screenshots/spheres.ppm");
    std::cout << (failures ? std::to_string(failures) + " test(s) failed\n" : std::string("all tests passed\n"));
    return failures ? 1 : 0;
}
