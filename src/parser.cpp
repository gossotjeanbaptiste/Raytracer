#include "utility/sceneparser.hpp"
#include "utility/factory.hpp"
#include "utility/objloader.hpp"
#include "primitives/group.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace RayTracer;

static constexpr std::size_t MAX_INCLUDE_DEPTH = 16;

static void reportError(const std::string &file, int lineNum, const std::string &message)
{
    std::cerr << "Error: " << file << ":" << lineNum << ": " << message << "\n";
}

static void reportWarning(const std::string &file, int lineNum, const std::string &message)
{
    std::cerr << "Warning: " << file << ":" << lineNum << ": " << message << "\n";
}

// Removes comments ('#' to end of line), '\r' (Windows line endings) and surrounding blanks.
static std::string cleanLine(const std::string &raw)
{
    std::string line = raw.substr(0, raw.find('#'));
    for (char &c : line)
        if (c == '\r' || c == '\t')
            c = ' ';
    std::size_t begin = line.find_first_not_of(' ');
    if (begin == std::string::npos)
        return "";
    std::size_t end = line.find_last_not_of(' ');
    return line.substr(begin, end - begin + 1);
}

static bool toNumber(const std::string &token, double &value)
{
    std::size_t used = 0;
    try {
        value = std::stod(token, &used);
    } catch (const std::exception &) {
        return false;
    }
    return used == token.size() && std::isfinite(value);
}

static bool toNumbers(const std::vector<std::string> &tokens, std::size_t from,
    std::vector<double> &out, const std::string &file, int lineNum)
{
    for (std::size_t i = from; i < tokens.size(); ++i) {
        double value = 0.0;
        if (!toNumber(tokens[i], value)) {
            reportError(file, lineNum, "'" + tokens[i] + "' is not a valid number");
            return false;
        }
        out.push_back(value);
    }
    return true;
}

// Paths in a scene file are relative to that scene file.
static std::string resolvePath(const std::string &currentFile, const std::string &path)
{
    std::filesystem::path p(path);
    if (p.is_absolute())
        return path;
    return (std::filesystem::path(currentFile).parent_path() / p).lexically_normal().string();
}

template <typename Product>
static bool checkArgCount(const typename Factory<Product>::Entry &entry,
    const std::string &name, std::size_t count, const std::string &file, int lineNum)
{
    if (count < entry.minArgs || count > entry.maxArgs) {
        reportError(file, lineNum, "wrong number of parameters for '" + name
            + ":' (expected: " + entry.usage + ")");
        return false;
    }
    return true;
}

static bool validRGB(const std::vector<double> &v, std::size_t i)
{
    for (std::size_t k = i; k < i + 3; ++k)
        if (v[k] < 0.0 || v[k] > 255.0)
            return false;
    return true;
}

// ============ TRANSFORMATIONS ============

bool SceneParser::parseTransform(const std::vector<std::string> &tokens, State &state)
{
    static const char *USAGE = "expected 'transform: rotate|translate|scale x y z', "
        "'transform: shear xy xz yx yz zx zy' or 'transform: matrix m00 m01 m02 m10 m11 m12 m20 m21 m22 [tx ty tz]'";
    if (tokens.size() < 2) {
        reportError(state.file, state.lineNum, USAGE);
        return false;
    }
    std::vector<double> v;
    if (!toNumbers(tokens, 2, v, state.file, state.lineNum))
        return false;
    const std::string &type = tokens[1];
    if (type == "shear") {
        if (v.size() != 6) {
            reportError(state.file, state.lineNum, USAGE);
            return false;
        }
        state.pendingTransform.shear(v[0], v[1], v[2], v[3], v[4], v[5]);
        return true;
    }
    if (type == "matrix") {
        if (v.size() != 9 && v.size() != 12) {
            reportError(state.file, state.lineNum, USAGE);
            return false;
        }
        Math::Matrix4 m;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                m.m[r][c] = v[r * 3 + c];
        if (v.size() == 12) {
            m.m[0][3] = v[9];
            m.m[1][3] = v[10];
            m.m[2][3] = v[11];
        }
        if (std::abs(m.determinant3()) < 1e-12) {
            reportError(state.file, state.lineNum, "transformation matrix is not invertible");
            return false;
        }
        state.pendingTransform.applyMatrix(m);
        return true;
    }
    if (v.size() != 3) {
        reportError(state.file, state.lineNum, USAGE);
        return false;
    }
    Math::Vector3D xyz(v[0], v[1], v[2]);
    if (type == "rotate") {
        state.pendingTransform.rotate(xyz);
    } else if (type == "translate") {
        state.pendingTransform.translate(xyz);
    } else if (type == "scale") {
        if (v[0] == 0.0 || v[1] == 0.0 || v[2] == 0.0) {
            reportError(state.file, state.lineNum, "scale factors must not be zero");
            return false;
        }
        state.pendingTransform.setScale(xyz);
    } else {
        reportError(state.file, state.lineNum, "unknown transform type '" + type + "'");
        return false;
    }
    return true;
}

// ============ MATERIALS ============

std::shared_ptr<Image> SceneParser::loadImage(const std::string &path, State &state)
{
    auto it = state.images.find(path);
    if (it != state.images.end())
        return it->second;
    try {
        auto img = Image::loadPPM(path);
        state.images[path] = img;
        return img;
    } catch (const std::exception &e) {
        reportError(state.file, state.lineNum, e.what());
        return nullptr;
    }
}

static bool parseMapping(const std::string &word, UVMapping &mapping)
{
    if (word == "planar")
        mapping = UVMapping::Planar;
    else if (word == "spherical")
        mapping = UVMapping::Spherical;
    else if (word == "cylindrical")
        mapping = UVMapping::Cylindrical;
    else
        return false;
    return true;
}

bool SceneParser::parseMaterial(const std::vector<std::string> &tokens, State &state)
{
    static const char *USAGE = "expected one of: 'material: reflection R', 'material: refraction IOR', "
        "'material: phong KS SHININESS', 'material: chessboard r g b r g b SIZE', "
        "'material: perlin r g b r g b SCALE', 'material: texture FILE.ppm planar|spherical|cylindrical SCALE', "
        "'material: normalmap FILE.ppm planar|spherical|cylindrical SCALE STRENGTH'";
    if (tokens.size() < 2) {
        reportError(state.file, state.lineNum, USAGE);
        return false;
    }
    if (!state.pendingMaterial)
        state.pendingMaterial = std::make_shared<Material>();
    Material &m = *state.pendingMaterial;
    const std::string &type = tokens[1];

    if (type == "texture" || type == "normalmap") {
        std::size_t expected = type == "texture" ? 5 : 6;
        if (tokens.size() != expected) {
            reportError(state.file, state.lineNum, USAGE);
            return false;
        }
        UVMapping mapping;
        if (!parseMapping(tokens[3], mapping)) {
            reportError(state.file, state.lineNum, "unknown UV mapping '" + tokens[3]
                + "' (planar, spherical or cylindrical)");
            return false;
        }
        std::vector<double> v;
        if (!toNumbers(tokens, 4, v, state.file, state.lineNum))
            return false;
        if (v[0] <= 0.0 || (type == "normalmap" && (v[1] < 0.0 || v[1] > 10.0))) {
            reportError(state.file, state.lineNum, "invalid values for 'material: " + type + "'");
            return false;
        }
        auto img = loadImage(resolvePath(state.file, tokens[2]), state);
        if (!img)
            return false;
        m.mapping = mapping;
        m.uvScale = v[0];
        if (type == "texture") {
            m.texture = std::make_shared<ImageTexture>(img);
        } else {
            m.normalMap = img;
            m.normalStrength = v[1];
        }
        return true;
    }

    std::vector<double> v;
    if (!toNumbers(tokens, 2, v, state.file, state.lineNum))
        return false;
    if (type == "reflection" && v.size() == 1 && v[0] >= 0.0 && v[0] <= 1.0) {
        m.reflection = v[0];
    } else if (type == "refraction" && v.size() == 1 && v[0] >= 1.0 && v[0] <= 5.0) {
        m.refractionIndex = v[0];
    } else if (type == "phong" && v.size() == 2 && v[0] >= 0.0 && v[0] <= 10.0 && v[1] >= 1.0 && v[1] <= 10000.0) {
        m.specular = v[0];
        m.shininess = v[1];
    } else if ((type == "chessboard" || type == "perlin") && v.size() == 7
        && validRGB(v, 0) && validRGB(v, 3) && v[6] > 0.0) {
        Math::Vector3D a(v[0], v[1], v[2]);
        Math::Vector3D b(v[3], v[4], v[5]);
        if (type == "chessboard")
            m.texture = std::make_shared<ChessboardTexture>(a, b, v[6]);
        else
            m.texture = std::make_shared<PerlinTexture>(a, b, v[6]);
    } else {
        reportError(state.file, state.lineNum, "invalid 'material: " + type + "' line ("
            + std::string(USAGE) + ")");
        return false;
    }
    return true;
}

// ============ CAMERA / RENDER SETTINGS ============

// camera: x y z fov width height [rx ry rz]
bool SceneParser::parseCamera(const std::vector<double> &v, State &state)
{
    if (state.includeStack.size() > 1) {
        reportWarning(state.file, state.lineNum, "camera of an included scene ignored");
        return true;
    }
    if (v.size() != 6 && v.size() != 9) {
        reportError(state.file, state.lineNum, "expected 'camera: x y z fov width height [rx ry rz]'");
        return false;
    }
    if (v[3] <= 0.0 || v[3] >= 180.0 || v[4] < 1.0 || v[5] < 1.0 || v[4] > 16384.0 || v[5] > 16384.0
        || v[4] != std::floor(v[4]) || v[5] != std::floor(v[5])) {
        reportError(state.file, state.lineNum,
            "invalid camera parameters (0 < fov < 180, integer width/height in [1, 16384])");
        return false;
    }
    if (state.cameraFound) {
        reportError(state.file, state.lineNum, "camera defined more than once");
        return false;
    }
    state.settings.width = static_cast<int>(v[4]);
    state.settings.height = static_cast<int>(v[5]);
    Math::Vector3D rotation = v.size() == 9 ? Math::Vector3D(v[6], v[7], v[8]) : Math::Vector3D(0, 0, 0);
    state.camera = Camera(Math::Point3D(v[0], v[1], v[2]), rotation, v[3],
        static_cast<double>(state.settings.width) / state.settings.height);
    state.cameraFound = true;
    return true;
}

// antialiasing: N                          -> N x N regular supersampling
// antialiasing: adaptive DEPTH THRESHOLD   -> adaptive supersampling
bool SceneParser::parseAntialiasing(const std::vector<std::string> &tokens, State &state)
{
    static const char *USAGE = "expected 'antialiasing: N' (1 to 16) or "
        "'antialiasing: adaptive DEPTH THRESHOLD' (DEPTH 1 to 6, THRESHOLD 1 to 255)";
    if (state.includeStack.size() > 1) {
        reportWarning(state.file, state.lineNum, "antialiasing of an included scene ignored");
        return true;
    }
    bool adaptive = tokens.size() > 1 && tokens[1] == "adaptive";
    std::vector<double> v;
    if (!toNumbers(tokens, adaptive ? 2 : 1, v, state.file, state.lineNum))
        return false;
    if (adaptive) {
        if (v.size() != 2 || v[0] < 1.0 || v[0] > 6.0 || v[0] != std::floor(v[0]) || v[1] < 1.0 || v[1] > 255.0) {
            reportError(state.file, state.lineNum, USAGE);
            return false;
        }
        state.settings.adaptive = true;
        state.settings.adaptiveDepth = static_cast<int>(v[0]);
        state.settings.adaptiveThreshold = v[1];
        return true;
    }
    if (v.size() != 1 || v[0] < 1.0 || v[0] > 16.0 || v[0] != std::floor(v[0])) {
        reportError(state.file, state.lineNum, USAGE);
        return false;
    }
    state.settings.adaptive = false;
    state.settings.samplesPerAxis = static_cast<int>(v[0]);
    return true;
}

// background: r g b
bool SceneParser::parseBackground(const std::vector<double> &v, State &state)
{
    if (state.includeStack.size() > 1) {
        reportWarning(state.file, state.lineNum, "background of an included scene ignored");
        return true;
    }
    if (v.size() != 3 || !validRGB(v, 0)) {
        reportError(state.file, state.lineNum, "expected 'background: r g b' with values in [0, 255]");
        return false;
    }
    state.scene.setBackgroundColor(Math::Vector3D(v[0], v[1], v[2]));
    return true;
}

// ============ SCENE GRAPH ============

// Wraps a freshly created object with the pending material and transform
// (Decorators) and adds it to the current group.
bool SceneParser::addPrimitive(std::shared_ptr<IPrimitive> object, const Math::Point3D &pivot, State &state)
{
    if (state.pendingMaterial) {
        object = std::make_shared<MaterialPrimitive>(object, state.pendingMaterial, pivot);
        state.pendingMaterial.reset();
    }
    if (state.pendingTransform.hasTransform()) {
        if (!state.pendingTransform.isInvertible()) {
            reportError(state.file, state.lineNum, "the transformation is not invertible (flat shear?)");
            return false;
        }
        state.pendingTransform.setPivot(pivot);
        object = std::make_shared<TransformedPrimitive>(object, state.pendingTransform);
        state.pendingTransform = Transform();
    }
    state.contexts.back().children.push_back(object);
    return true;
}

// group: [x y z]   -> the optional point is the pivot used by rotate / scale (default: origin)
bool SceneParser::parseGroup(const std::vector<double> &v, State &state)
{
    if (v.size() != 0 && v.size() != 3) {
        reportError(state.file, state.lineNum, "expected 'group:' or 'group: x y z' (pivot)");
        return false;
    }
    Context ctx;
    ctx.transform = state.pendingTransform;
    ctx.material = state.pendingMaterial;
    ctx.pivot = v.size() == 3 ? Math::Point3D(v[0], v[1], v[2]) : Math::Point3D(0, 0, 0);
    ctx.openedAt = state.file + ":" + std::to_string(state.lineNum);
    state.pendingTransform = Transform();
    state.pendingMaterial.reset();
    state.contexts.push_back(std::move(ctx));
    return true;
}

bool SceneParser::closeContext(State &state)
{
    Context ctx = std::move(state.contexts.back());
    state.contexts.pop_back();
    if (ctx.children.empty())
        return true;
    std::shared_ptr<IPrimitive> group = std::make_shared<Group>(std::move(ctx.children), state.settings.useBVH);
    state.pendingTransform = ctx.transform;
    state.pendingMaterial = ctx.material;
    return addPrimitive(group, ctx.pivot, state);
}

bool SceneParser::parseEnd(const std::vector<double> &v, State &state)
{
    if (!v.empty()) {
        reportError(state.file, state.lineNum, "'end:' takes no parameter");
        return false;
    }
    if (state.contexts.size() <= 1 || state.contexts.back().isInclude) {
        reportError(state.file, state.lineNum, "'end:' without a matching 'group:'");
        return false;
    }
    if (state.pendingTransform.hasTransform() || state.pendingMaterial)
        reportWarning(state.file, state.lineNum, "transform/material before 'end:' ignored");
    state.pendingTransform = Transform();
    state.pendingMaterial.reset();
    return closeContext(state);
}

// include: other_scene.cfg  -> imports the primitives and lights of another scene.
// A pending transform / material applies to the whole imported scene.
bool SceneParser::parseInclude(const std::vector<std::string> &tokens, State &state)
{
    if (tokens.size() != 2) {
        reportError(state.file, state.lineNum, "expected 'include: path/to/scene.cfg'");
        return false;
    }
    std::string path = resolvePath(state.file, tokens[1]);
    std::error_code ec;
    std::string canonical = std::filesystem::weakly_canonical(path, ec).string();
    if (ec)
        canonical = path;
    if (std::find(state.includeStack.begin(), state.includeStack.end(), canonical) != state.includeStack.end()) {
        reportError(state.file, state.lineNum, "recursive include of '" + tokens[1] + "'");
        return false;
    }
    if (state.includeStack.size() >= MAX_INCLUDE_DEPTH) {
        reportError(state.file, state.lineNum, "too many nested includes");
        return false;
    }
    std::ifstream in(path);
    if (!in.is_open()) {
        reportError(state.file, state.lineNum, "could not open included scene '" + path + "'");
        return false;
    }

    // The imported scene becomes an implicit group.
    Context ctx;
    ctx.transform = state.pendingTransform;
    ctx.material = state.pendingMaterial;
    ctx.pivot = Math::Point3D(0, 0, 0);
    ctx.openedAt = state.file + ":" + std::to_string(state.lineNum);
    ctx.isInclude = true;
    state.pendingTransform = Transform();
    state.pendingMaterial.reset();
    state.contexts.push_back(std::move(ctx));

    std::string savedFile = state.file;
    int savedLine = state.lineNum;
    std::size_t depth = state.contexts.size();
    state.includeStack.push_back(canonical);
    state.file = path;
    state.lineNum = 0;
    bool ok = parseStream(in, state);
    if (ok && state.contexts.size() != depth) {
        reportError(state.file, state.lineNum, "'group:' opened at " + state.contexts.back().openedAt
            + " is never closed");
        ok = false;
    }
    if (ok && (state.pendingTransform.hasTransform() || state.pendingMaterial))
        reportWarning(state.file, state.lineNum, "trailing transform/material ignored");
    state.includeStack.pop_back();
    state.file = savedFile;
    state.lineNum = savedLine;
    if (!ok)
        return false;
    state.pendingTransform = Transform();
    state.pendingMaterial.reset();
    return closeContext(state);
}

// obj: path/to/model.obj x y z scale r g b [alpha]
bool SceneParser::parseObj(const std::vector<std::string> &tokens, State &state)
{
    static const char *USAGE = "expected 'obj: FILE.obj x y z scale r g b [alpha]'";
    if (tokens.size() != 9 && tokens.size() != 10) {
        reportError(state.file, state.lineNum, USAGE);
        return false;
    }
    std::vector<double> v;
    if (!toNumbers(tokens, 2, v, state.file, state.lineNum))
        return false;
    double alpha = v.size() == 8 ? v[7] : 1.0;
    if (v[3] <= 0.0 || !validRGB(v, 4) || alpha < 0.0 || alpha > 1.0) {
        reportError(state.file, state.lineNum, std::string("invalid values, ") + USAGE);
        return false;
    }
    Math::Point3D position(v[0], v[1], v[2]);
    try {
        auto mesh = loadOBJ(resolvePath(state.file, tokens[1]), position, v[3],
            Math::Vector4D(v[4], v[5], v[6], alpha), state.settings.useBVH);
        return addPrimitive(mesh, position, state);
    } catch (const std::exception &e) {
        reportError(state.file, state.lineNum, e.what());
        return false;
    }
}

// cluster: HOST PORT  -> a machine running "./raytracer --worker PORT" helps rendering
bool SceneParser::parseCluster(const std::vector<std::string> &tokens, State &state)
{
    double port = 0.0;
    if (tokens.size() != 3 || !toNumber(tokens[2], port) || port < 1.0 || port > 65535.0
        || port != std::floor(port)) {
        reportError(state.file, state.lineNum, "expected 'cluster: HOST PORT' (PORT between 1 and 65535)");
        return false;
    }
    if (state.settings.ignoreCluster)
        return true;
    if (state.includeStack.size() > 1) {
        reportWarning(state.file, state.lineNum, "cluster of an included scene ignored");
        return true;
    }
    state.settings.workers.emplace_back(tokens[1], static_cast<int>(port));
    return true;
}

// ============ DISPATCH ============

bool SceneParser::parseLine(const std::string &rawLine, State &state)
{
    std::string line = cleanLine(rawLine);
    if (line.empty())
        return true;

    std::istringstream iss(line);
    std::vector<std::string> tokens;
    for (std::string tok; iss >> tok;)
        tokens.push_back(tok);

    const std::string &command = tokens[0];
    if (command.size() < 2 || command.back() != ':') {
        reportError(state.file, state.lineNum, "expected a command ending with ':' but got '" + command + "'");
        return false;
    }
    std::string name = command.substr(0, command.size() - 1);

    // Commands with text arguments
    if (name == "transform")
        return parseTransform(tokens, state);
    if (name == "material")
        return parseMaterial(tokens, state);
    if (name == "antialiasing")
        return parseAntialiasing(tokens, state);
    if (name == "include")
        return parseInclude(tokens, state);
    if (name == "obj")
        return parseObj(tokens, state);
    if (name == "cluster")
        return parseCluster(tokens, state);

    std::vector<double> values;
    if (!toNumbers(tokens, 1, values, state.file, state.lineNum))
        return false;

    if (name == "camera")
        return parseCamera(values, state);
    if (name == "background")
        return parseBackground(values, state);
    if (name == "group")
        return parseGroup(values, state);
    if (name == "end")
        return parseEnd(values, state);

    if (const auto *entry = defaultPrimitiveFactory().find(name)) {
        if (!checkArgCount<IPrimitive>(*entry, name, values.size(), state.file, state.lineNum))
            return false;
        auto created = entry->create(values);
        if (!created.object) {
            reportError(state.file, state.lineNum, "invalid values for '" + name + ":' (expected: "
                + entry->usage + ")");
            return false;
        }
        return addPrimitive(created.object, created.pivot, state);
    }

    if (const auto *entry = defaultLightFactory().find(name)) {
        if (!checkArgCount<ILight>(*entry, name, values.size(), state.file, state.lineNum))
            return false;
        auto created = entry->create(values);
        if (!created.object) {
            reportError(state.file, state.lineNum, "invalid values for '" + name + ":' (expected: "
                + entry->usage + ")");
            return false;
        }
        // Lights are global: they are not affected by groups or transforms.
        state.scene.addLight(created.object);
        return true;
    }

    reportError(state.file, state.lineNum, "unknown command '" + command + "'");
    return false;
}

bool SceneParser::parseStream(std::istream &in, State &state)
{
    std::string line;
    while (std::getline(in, line)) {
        ++state.lineNum;
        if (!parseLine(line, state))
            return false;
    }
    if (in.bad()) {
        std::cerr << "Error: failed to read '" << state.file << "'\n";
        return false;
    }
    return true;
}

bool SceneParser::finish(State &state)
{
    if (state.contexts.size() > 1) {
        reportError(state.file, state.lineNum, "'group:' opened at " + state.contexts.back().openedAt
            + " is never closed");
        return false;
    }
    if (!state.cameraFound) {
        std::cerr << "Error: no camera defined in '" << state.file << "'\n";
        return false;
    }
    if (state.pendingTransform.hasTransform() || state.pendingMaterial)
        std::cerr << "Warning: trailing 'transform:' / 'material:' with no primitive after it was ignored\n";
    for (auto &prim : state.contexts.front().children)
        state.scene.addPrimitive(prim);
    state.scene.build(state.settings.useBVH);
    if (state.scene.lightCount() == 0)
        std::cerr << "Warning: no light in the scene, the image will be black\n";
    return true;
}

bool SceneParser::loadSceneFromString(const std::string &text, const std::string &filename,
    Scene &scene, Camera &camera, RenderSettings &settings)
{
    std::istringstream in(text);
    State state(scene, camera, settings);
    state.file = filename;
    state.contexts.emplace_back();
    std::error_code ec;
    std::string canonical = std::filesystem::weakly_canonical(filename, ec).string();
    state.includeStack.push_back(ec ? filename : canonical);
    if (!parseStream(in, state))
        return false;
    return finish(state);
}

bool SceneParser::loadScene(const std::string &filename, Scene &scene,
    Camera &camera, RenderSettings &settings)
{
    std::error_code ec;
    if (std::filesystem::is_directory(filename, ec)) {
        std::cerr << "Error: '" << filename << "' is a directory\n";
        return false;
    }
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "Error: could not open scene file '" << filename << "'\n";
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return loadSceneFromString(buffer.str(), filename, scene, camera, settings);
}
