// Round-trip test of the editor's scene document (no OpenGL needed).
//
//   roundtrip SCENE.cfg OUT.cfg    load, serialize to OUT.cfg, report whether the text is identical
//   roundtrip --edit-test          change a sphere radius through the API and check the rebuilt scene
#include "editor/document.hpp"
#include "utility/sceneparser.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

static std::string normalize(std::string s)
{
    std::string out;
    for (char c : s)
        if (c != '\r')
            out += c;
    while (!out.empty() && out.back() == '\n')
        out.pop_back();
    return out;
}

static int roundtrip(const std::string &in, const std::string &outPath)
{
    Editor::Document doc;
    std::string error;
    if (!Editor::Document::load(in, doc, error)) {
        std::cout << "LOAD-FAILED " << in << ": " << error << "\n";
        return 1;
    }
    std::string text = doc.serialize();
    std::ofstream(outPath, std::ios::binary) << text;
    std::ifstream original(in, std::ios::binary);
    std::stringstream buffer;
    buffer << original.rdbuf();
    std::string a = normalize(buffer.str());
    std::string b = normalize(text);
    if (a == b) {
        std::cout << "TEXT-EQUAL " << in << "\n";
        return 0;
    }
    std::istringstream sa(a), sb(b);
    std::string la, lb;
    int n = 0;
    while (true) {
        bool ga = static_cast<bool>(std::getline(sa, la));
        bool gb = static_cast<bool>(std::getline(sb, lb));
        ++n;
        if (!ga && !gb)
            break;
        if (!ga || !gb || la != lb) {
            std::cout << "TEXT-DIFF  " << in << " line " << n << ": [" << (ga ? la : "<eof>") << "] -> ["
                      << (gb ? lb : "<eof>") << "]\n";
            break;
        }
    }
    return 0;
}

static Editor::Node *firstOfType(std::vector<Editor::Node> &nodes, const std::string &type)
{
    for (auto &n : nodes)
        if (n.type() == type)
            return &n;
    return nullptr;
}

static int editTest()
{
    const char *scene =
        "camera: 0 0 -5 60 64 36\n"
        "ambient: 1 255 255 255\n"
        "# the sphere we edit\n"
        "sphere: 0 0 0 1 255 0 0\n";
    std::ofstream("_edit_test.cfg") << scene;
    Editor::Document doc;
    std::string error;
    if (!Editor::Document::load("_edit_test.cfg", doc, error)) {
        std::cout << "EDIT-TEST load failed: " << error << "\n";
        return 1;
    }
    Editor::Node *sphere = firstOfType(doc.roots, "sphere");
    if (!sphere) {
        std::cout << "EDIT-TEST no sphere\n";
        return 1;
    }
    sphere->head.args[3] = "0.25";
    sphere->head.markEdited();
    std::string text = doc.serialize();

    RayTracer::Scene rebuilt;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    if (!RayTracer::SceneParser::loadSceneFromString(text, "_edit_test.cfg", rebuilt, camera, settings)) {
        std::cout << "EDIT-TEST reparse failed\n";
        return 1;
    }
    // A ray from z = -5 towards the centre must now hit at z = -0.25 (distance 4.75).
    RayTracer::HitRecord hit = rebuilt.raycast(RayTracer::Ray(Math::Point3D(0, 0, -5), Math::Vector3D(0, 0, 1)));
    bool commentKept = text.find("# the sphere we edit\nsphere: 0 0 0 0.25 255 0 0\n") != std::string::npos;
    if (!hit.hit || std::abs(hit.t - 4.75) > 1e-6 || !commentKept) {
        std::cout << "EDIT-TEST FAILED (hit=" << hit.hit << " t=" << hit.t << " comment=" << commentKept << ")\n"
                  << text;
        return 1;
    }
    std::cout << "EDIT-TEST OK (new radius visible in the rebuilt scene, comment kept)\n";
    std::remove("_edit_test.cfg");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && std::string(argv[1]) == "--edit-test")
        return editTest();
    if (argc != 3) {
        std::cerr << "usage: roundtrip SCENE.cfg OUT.cfg | roundtrip --edit-test\n";
        return 84;
    }
    return roundtrip(argv[1], argv[2]);
}
