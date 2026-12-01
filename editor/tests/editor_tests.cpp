// Tests of the editor logic that do not need a window.
//
//   editor_tests                       run every unit test (from the scenes/ directory)
//   editor_tests --render SCENE OUT    progressive render to the end, written as PPM
#include "editor/document.hpp"
#include "editor/editing.hpp"
#include "editor/orbitcamera.hpp"
#include "editor/renderjob.hpp"
#include "editor/sceneview.hpp"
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
    if (argc == 3 && std::string(argv[1]) == "--restart-test")
        testRendererRestart(argv[2], std::string(argv[2]) + ".cli.ppm");
    std::cout << (failures ? std::to_string(failures) + " test(s) failed\n" : std::string("all tests passed\n"));
    return failures ? 1 : 0;
}
