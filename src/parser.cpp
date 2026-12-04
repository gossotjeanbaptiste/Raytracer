#include "utility/sceneparser.hpp"
#include "utility/factory.hpp"
#include "utility/objloader.hpp"
#include "primitives/group.hpp"
#include "materials/planet.hpp"
#include "primitives/asteroids.hpp"
#include "primitives/wireframe.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace RayTracer;

// Where this thread's parse reports problems (see loadSceneFromString)
static thread_local std::ostream *parserLog = &std::cerr;

static void reportError(const std::string &file, int lineNum, const std::string &message)
{
    *parserLog << "Error: " << file << ":" << lineNum << ": " << message << "\n";
}

static void reportWarning(const std::string &file, int lineNum, const std::string &message)
{
    *parserLog << "Warning: " << file << ":" << lineNum << ": " << message << "\n";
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

std::string SceneParser::resolvePath(const std::string &currentFile, const std::string &path)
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
    // Shared with the editor: see Transform::applyLine
    std::string error;
    std::vector<std::string> args(tokens.begin() + 1, tokens.end());
    if (!state.pendingTransform.applyLine(args, error)) {
        reportError(state.file, state.lineNum, error);
        return false;
    }
    return true;
}

// animate: KIND ...  -> see primitives/animation.hpp (evaluated at settings.time)
bool SceneParser::parseAnimate(const std::vector<std::string> &tokens, State &state)
{
    std::string error;
    std::vector<std::string> args(tokens.begin() + 1, tokens.end());
    if (!Animation::applyLine(args, state.settings.time, state.pendingTransform, state.pendingMorphs, error)) {
        reportError(state.file, state.lineNum, error);
        return false;
    }
    return true;
}

// "animate: morph" changes the parameters of a primitive line: not possible on the others.
bool SceneParser::refuseMorphs(const std::string &what, State &state)
{
    if (state.pendingMorphs.empty())
        return true;
    reportError(state.file, state.lineNum, "'animate: morph' only applies to primitives, not to " + what);
    return false;
}

// animation: DURATION FPS
bool SceneParser::parseAnimation(const std::vector<double> &v, State &state)
{
    if (state.includeStack.size() > 1) {
        reportWarning(state.file, state.lineNum, "animation of an included scene ignored");
        return true;
    }
    if (v.size() != 2 || v[0] <= 0.0 || v[0] > 3600.0 || v[1] < 1.0 || v[1] > 240.0) {
        reportError(state.file, state.lineNum,
            "expected 'animation: DURATION FPS' (0 < DURATION <= 3600 seconds, 1 <= FPS <= 240)");
        return false;
    }
    state.settings.animationDuration = v[0];
    state.settings.animationFps = v[1];
    state.settings.animationDefined = true;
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
        "'material: normalmap FILE.ppm planar|spherical|cylindrical SCALE STRENGTH', 'material: emissive', "
        "'material: planet NAME' (sun, mercury, venus, earth, moon, mars, jupiter, saturn, uranus, neptune), "
        "'material: wireframe RADIUS [RING_STEP]' or 'material: wave r g b COUNT SHARPNESS' (the last two: obj, torus and mobius), 'material: asteroids COUNT SIZE [SEED]' (torus)";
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

    if (type == "planet") {
        if (tokens.size() != 3) {
            reportError(state.file, state.lineNum, USAGE);
            return false;
        }
        try {
            m.texture = std::make_shared<ImageTexture>(planetImage(tokens[2]));
        } catch (const std::exception &e) {
            reportError(state.file, state.lineNum, e.what());
            return false;
        }
        m.mapping = UVMapping::Spherical;
        m.planet = tokens[2];
        return true;
    }

    std::vector<double> v;
    if (!toNumbers(tokens, 2, v, state.file, state.lineNum))
        return false;
    if (type == "reflection" && v.size() == 1 && v[0] >= 0.0 && v[0] <= 1.0) {
        m.reflection = v[0];
    } else if (type == "refraction" && v.size() == 1 && v[0] >= 1.0 && v[0] <= 5.0) {
        m.refractionIndex = v[0];
    } else if (type == "emissive" && v.empty()) {
        m.emissive = true;
        state.emissive = true;
    } else if (type == "wireframe" && (v.size() == 1 || v.size() == 2) && v[0] > 0.0
        && (v.size() == 1 || (v[1] >= 1.0 && v[1] <= 1000.0 && v[1] == std::floor(v[1])))) {
        m.wireRadius = v[0];
        m.wireRingStep = v.size() == 2 ? static_cast<int>(v[1]) : 1;
    } else if (type == "wave" && v.size() == 5 && validRGB(v, 0) && v[3] >= 1.0 && v[3] <= 1000.0
        && v[3] == std::floor(v[3]) && v[4] > 0.0 && v[4] <= 100.0) {
        m.waveColor = Math::Vector3D(v[0], v[1], v[2]);
        m.waves = static_cast<int>(v[3]);
        m.waveSharpness = v[4];
    } else if (type == "asteroids" && (v.size() == 2 || v.size() == 3) && v[0] >= 1.0 && v[0] <= 5000.0
        && v[0] == std::floor(v[0]) && v[1] > 0.0
        && (v.size() == 2 || (v[2] >= 0.0 && v[2] <= 2147483647.0 && v[2] == std::floor(v[2])))) {
        m.asteroids = static_cast<int>(v[0]);
        m.asteroidSize = v[1];
        m.asteroidSeed = v.size() == 3 ? static_cast<unsigned>(v[2]) : 1u;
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
bool SceneParser::parseAntialiasingArgs(const std::vector<std::string> &args, RenderSettings &settings,
    std::string &error)
{
    static const char *USAGE = "expected 'antialiasing: N' (1 to 16) or "
        "'antialiasing: adaptive DEPTH THRESHOLD' (DEPTH 1 to 6, THRESHOLD 1 to 255)";
    bool adaptive = !args.empty() && args[0] == "adaptive";
    std::vector<double> v;
    for (std::size_t i = adaptive ? 1 : 0; i < args.size(); ++i) {
        std::size_t used = 0;
        double value = 0.0;
        try {
            value = std::stod(args[i], &used);
        } catch (const std::exception &) {
            used = 0;
        }
        if (used != args[i].size() || !std::isfinite(value)) {
            error = "'" + args[i] + "' is not a valid number";
            return false;
        }
        v.push_back(value);
    }
    if (adaptive) {
        if (v.size() != 2 || v[0] < 1.0 || v[0] > 6.0 || v[0] != std::floor(v[0]) || v[1] < 1.0 || v[1] > 255.0) {
            error = USAGE;
            return false;
        }
        settings.adaptive = true;
        settings.adaptiveDepth = static_cast<int>(v[0]);
        settings.adaptiveThreshold = v[1];
        return true;
    }
    if (v.size() != 1 || v[0] < 1.0 || v[0] > 16.0 || v[0] != std::floor(v[0])) {
        error = USAGE;
        return false;
    }
    settings.adaptive = false;
    settings.samplesPerAxis = static_cast<int>(v[0]);
    return true;
}

std::string SceneParser::antialiasingArgs(const RenderSettings &settings)
{
    std::ostringstream out;
    if (settings.adaptive)
        out << "adaptive " << settings.adaptiveDepth << " " << settings.adaptiveThreshold;
    else
        out << settings.samplesPerAxis;
    return out.str();
}

bool SceneParser::parseAntialiasing(const std::vector<std::string> &tokens, State &state)
{
    if (state.includeStack.size() > 1) {
        reportWarning(state.file, state.lineNum, "antialiasing of an included scene ignored");
        return true;
    }
    if (state.settings.fixedAntialiasing)
        return true; // given on the command line or by the editor
    std::string error;
    if (!parseAntialiasingArgs(std::vector<std::string>(tokens.begin() + 1, tokens.end()), state.settings, error)) {
        reportError(state.file, state.lineNum, error);
        return false;
    }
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

// "material: wireframe" and "material: wave" change how an obj, a torus or a mobius is built:
// elsewhere they do nothing
static void warnObjOnlyMaterial(const std::shared_ptr<Material> &material, const std::string &what,
    const std::string &file, int line)
{
    if (material && (material->wireRadius > 0.0 || material->waves > 0))
        reportWarning(file, line, "'material: wireframe' / 'material: wave' only apply to an obj, a torus or a mobius, "
            "ignored on " + what);
    if (material && material->asteroids > 0)
        reportWarning(file, line, "'material: asteroids' only applies to a torus, ignored on " + what);
}

// Colour (and alpha) of a primitive line: the values named "r g b [alpha]" in its usage
static Math::Vector4D colorFromUsage(const std::vector<double> &values, const std::string &usage)
{
    std::istringstream in(usage);
    std::size_t i = 0;
    for (std::string token; in >> token && token != "r";)
        ++i;
    if (i + 2 >= values.size())
        return Math::Vector4D(255, 255, 255, 1);
    return Math::Vector4D(values[i], values[i + 1], values[i + 2], i + 3 < values.size() ? values[i + 3] : 1.0);
}

// "animate: flow" lines (kept with the morphs) moved into the style: they slide a tube along itself
static void takeFlow(std::vector<Morph> &morphs, WireframeStyle &style)
{
    for (auto it = morphs.begin(); it != morphs.end();) {
        if (it->param != FLOW_PARAM) {
            ++it;
            continue;
        }
        style.flowing = true;
        style.flow += it->target;
        it = morphs.erase(it);
    }
}

// The colours of "material: wave" (if any) on an object of colour `color`
static void takeWaves(const Material *material, const Math::Vector4D &color, WireframeStyle &style)
{
    style.color = color;
    if (material != nullptr && material->waves > 0) {
        style.waves = material->waves;
        style.waveColor = material->waveColor;
        style.waveSharpness = material->waveSharpness;
    }
}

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
    if (!refuseMorphs("a group", state))
        return false;
    warnObjOnlyMaterial(state.pendingMaterial, "a group", state.file, state.lineNum);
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
    if (state.pendingTransform.hasTransform() || state.pendingMaterial || !state.pendingMorphs.empty())
        reportWarning(state.file, state.lineNum, "transform/material/animate before 'end:' ignored");
    state.pendingTransform = Transform();
    state.pendingMorphs.clear();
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
    if (!refuseMorphs("an included scene", state))
        return false;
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
    if (ok && (state.pendingTransform.hasTransform() || state.pendingMaterial || !state.pendingMorphs.empty()))
        reportWarning(state.file, state.lineNum, "trailing transform/material/animate ignored");
    state.pendingMorphs.clear();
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
    // "animate: flow" slides a tube mesh (wireframe or not) along itself, the other morphs are refused
    WireframeStyle style;
    takeFlow(state.pendingMorphs, style);
    if (!refuseMorphs("an obj file", state))
        return false;
    std::vector<double> v;
    if (!toNumbers(tokens, 2, v, state.file, state.lineNum))
        return false;
    double alpha = v.size() == 8 ? v[7] : 1.0;
    if (v[3] <= 0.0 || !validRGB(v, 4) || alpha < 0.0 || alpha > 1.0) {
        reportError(state.file, state.lineNum, std::string("invalid values, ") + USAGE);
        return false;
    }
    Math::Point3D position(v[0], v[1], v[2]);
    Math::Vector4D color(v[4], v[5], v[6], alpha);
    const Material *material = state.pendingMaterial.get();
    bool wireframe = material != nullptr && material->wireRadius > 0.0;
    bool waves = material != nullptr && material->waves > 0;
    if (material != nullptr && material->asteroids > 0)
        reportWarning(state.file, state.lineNum, "'material: asteroids' only applies to a torus, ignored on an obj");
    try {
        std::string path = resolvePath(state.file, tokens[1]);
        std::shared_ptr<IPrimitive> mesh;
        if (wireframe || waves || style.flowing) {
            takeWaves(material, color, style);
            ObjMesh objMesh = loadOBJMesh(path, position, v[3]);
            if (wireframe) {
                // The wire radius is in the units of the file, like the vertices
                style.radius = material->wireRadius * v[3];
                style.ringStep = material->wireRingStep;
                mesh = buildWireframe(wireframeCage(objMesh, style), style.radius, state.settings.useBVH);
            } else {
                mesh = buildTubeSurface(tubeSurface(objMesh, style), state.settings.useBVH);
            }
        } else {
            mesh = loadOBJ(path, position, v[3], color, state.settings.useBVH);
        }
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
    if (name == "animate")
        return parseAnimate(tokens, state);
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
    if (name == "animation")
        return parseAnimation(values, state);
    if (name == "group")
        return parseGroup(values, state);
    if (name == "end")
        return parseEnd(values, state);

    if (const auto *entry = defaultPrimitiveFactory().find(name)) {
        if (!checkArgCount<IPrimitive>(*entry, name, values.size(), state.file, state.lineNum))
            return false;
        WireframeStyle style;
        takeFlow(state.pendingMorphs, style);
        if (style.flowing && !primitiveHasTube(name)) {
            state.pendingMorphs.clear();
            reportError(state.file, state.lineNum, "'animate: flow' applies to an obj, a torus or a mobius, not to '"
                + name + ":' (nothing to slide along)");
            return false;
        }
        if (!state.pendingMorphs.empty()) {
            // The value moves between the written one and the target: both ends must be valid,
            // so that every frame of the animation is (not only the one at the current time).
            std::string error;
            std::vector<double> target = values;
            bool morphed = Animation::targetValues(state.pendingMorphs, entry->usage, target, error)
                && Animation::applyMorphs(state.pendingMorphs, entry->usage, state.settings.time, values, error);
            state.pendingMorphs.clear();
            if (!morphed) {
                reportError(state.file, state.lineNum, error);
                return false;
            }
            if (!entry->create(target).object) {
                reportError(state.file, state.lineNum, "'animate: morph': the target values are invalid for '" + name
                    + ":' (expected: " + entry->usage + ")");
                return false;
            }
        }
        if (!primitiveHasTube(name))
            warnObjOnlyMaterial(state.pendingMaterial, "'" + name + ":'", state.file, state.lineNum);
        else if (name != "torus" && state.pendingMaterial && state.pendingMaterial->asteroids > 0)
            reportWarning(state.file, state.lineNum, "'material: asteroids' only applies to a torus, ignored on '"
                + name + ":'");
        auto created = entry->create(values);
        if (!created.object) {
            reportError(state.file, state.lineNum, "invalid values for '" + name + ":' (expected: "
                + entry->usage + ")");
            return false;
        }
        // A torus / mobius with "material: wireframe" or "material: wave" becomes its tube
        // (wires, or faces coloured by the waves), which "animate: flow" slides along itself.
        const Material *material = state.pendingMaterial.get();
        bool wire = material != nullptr && material->wireRadius > 0.0;
        bool waves = material != nullptr && material->waves > 0;
        if (name == "torus" && material != nullptr && material->asteroids > 0) {
            if (wire) {
                reportError(state.file, state.lineNum, "'material: asteroids' and 'material: wireframe' cannot be combined");
                return false;
            }
            takeWaves(material, colorFromUsage(values, entry->usage), style);
            created.object = buildTubeSurface(asteroidBelt(values,
                {material->asteroids, material->asteroidSize, material->asteroidSeed}, style), state.settings.useBVH);
        } else if (primitiveHasTube(name) && (wire || waves)) {
            takeWaves(material, colorFromUsage(values, entry->usage), style);
            TubeMesh tube;
            primitiveTube(name, values, wire, tube);
            try {
                if (wire) {
                    style.ringStep = material->wireRingStep;
                    created.object = buildWireframe(wireframeCage(tube, style), material->wireRadius,
                        state.settings.useBVH);
                } else {
                    created.object = buildTubeSurface(tubeSurface(tube, style), state.settings.useBVH);
                }
            } catch (const std::exception &e) {
                reportError(state.file, state.lineNum, e.what());
                return false;
            }
        } else if (style.flowing) {
            reportWarning(state.file, state.lineNum, "'animate: flow' alone does not change how the '" + name
                + ":' looks: add 'material: wave' or 'material: wireframe' to see it slide");
        }
        // Saturn & co: the planet and its rings, tilted together by the transforms
        if (name == "sphere" && material != nullptr && !material->planet.empty())
            if (auto rings = planetRings(material->planet, created.pivot, values[3]))
                created.object = std::make_shared<Group>(std::vector<std::shared_ptr<IPrimitive>>{created.object, rings},
                    false);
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
        *parserLog << "Error: failed to read '" << state.file << "'\n";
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
    if (!state.cameraFound && state.settings.requireCamera) {
        *parserLog << "Error: no camera defined in '" << state.file << "'\n";
        return false;
    }
    if (state.pendingTransform.hasTransform() || state.pendingMaterial || !state.pendingMorphs.empty())
        *parserLog << "Warning: trailing 'transform:' / 'material:' / 'animate:' with no primitive after it was ignored\n";
    for (auto &prim : state.contexts.front().children)
        state.scene.addPrimitive(prim);
    state.scene.build(state.settings.useBVH);
    if (state.scene.lightCount() == 0 && !state.emissive)
        *parserLog << "Warning: no light in the scene, the image will be black\n";
    return true;
}

bool SceneParser::loadSceneFromString(const std::string &text, const std::string &filename,
    Scene &scene, Camera &camera, RenderSettings &settings, std::ostream &log)
{
    struct LogScope {
        std::ostream *previous = parserLog;
        explicit LogScope(std::ostream &log) { parserLog = &log; }
        ~LogScope() { parserLog = previous; }
    } scope(log);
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
        *parserLog << "Error: '" << filename << "' is a directory\n";
        return false;
    }
    std::ifstream file(filename);
    if (!file.is_open()) {
        *parserLog << "Error: could not open scene file '" << filename << "'\n";
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return loadSceneFromString(buffer.str(), filename, scene, camera, settings);
}
