#include "utility/sceneparser.hpp"
#include "utility/factory.hpp"
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace RayTracer;

static void reportError(int lineNum, const std::string &message)
{
    std::cerr << "Error: line " << lineNum << ": " << message << "\n";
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

static bool toNumbers(const std::vector<std::string> &tokens, std::size_t from,
    std::vector<double> &out, int lineNum)
{
    for (std::size_t i = from; i < tokens.size(); ++i) {
        std::size_t used = 0;
        double value = 0.0;
        try {
            value = std::stod(tokens[i], &used);
        } catch (const std::exception &) {
            used = 0;
        }
        if (used != tokens[i].size() || !std::isfinite(value)) {
            reportError(lineNum, "'" + tokens[i] + "' is not a valid number");
            return false;
        }
        out.push_back(value);
    }
    return true;
}

template <typename Product>
static bool checkArgCount(const typename Factory<Product>::Entry &entry,
    const std::string &name, std::size_t count, int lineNum)
{
    if (count < entry.minArgs || count > entry.maxArgs) {
        reportError(lineNum, "wrong number of parameters for '" + name
            + ":' (expected: " + entry.usage + ")");
        return false;
    }
    return true;
}

bool SceneParser::parseTransform(const std::vector<std::string> &tokens, State &state)
{
    if (tokens.size() != 5) {
        reportError(state.lineNum, "expected 'transform: rotate|translate|scale x y z'");
        return false;
    }
    std::vector<double> v;
    if (!toNumbers(tokens, 2, v, state.lineNum))
        return false;
    Math::Vector3D xyz(v[0], v[1], v[2]);
    const std::string &type = tokens[1];
    if (type == "rotate") {
        state.pendingTransform.rotate(xyz);
    } else if (type == "translate") {
        state.pendingTransform.translate(xyz);
    } else if (type == "scale") {
        if (v[0] == 0.0 || v[1] == 0.0 || v[2] == 0.0) {
            reportError(state.lineNum, "scale factors must not be zero");
            return false;
        }
        state.pendingTransform.setScale(xyz);
    } else {
        reportError(state.lineNum, "unknown transform type '" + type + "'");
        return false;
    }
    return true;
}

// camera: x y z fov width height [rx ry rz]
bool SceneParser::parseCamera(const std::vector<double> &v, State &state)
{
    if (v.size() != 6 && v.size() != 9) {
        reportError(state.lineNum, "expected 'camera: x y z fov width height [rx ry rz]'");
        return false;
    }
    if (v[3] <= 0.0 || v[3] >= 180.0 || v[4] < 1.0 || v[5] < 1.0 || v[4] > 16384.0 || v[5] > 16384.0
        || v[4] != std::floor(v[4]) || v[5] != std::floor(v[5])) {
        reportError(state.lineNum, "invalid camera parameters (0 < fov < 180, integer width/height in [1, 16384])");
        return false;
    }
    if (state.cameraFound) {
        reportError(state.lineNum, "camera defined more than once");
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

// antialiasing: N  -> N x N supersampling
bool SceneParser::parseAntialiasing(const std::vector<double> &v, State &state)
{
    if (v.size() != 1 || v[0] < 1.0 || v[0] > 16.0 || v[0] != std::floor(v[0])) {
        reportError(state.lineNum, "expected 'antialiasing: N' with N an integer between 1 and 16");
        return false;
    }
    state.settings.samplesPerAxis = static_cast<int>(v[0]);
    return true;
}

// background: r g b
bool SceneParser::parseBackground(const std::vector<double> &v, State &state)
{
    if (v.size() != 3 || v[0] < 0 || v[0] > 255 || v[1] < 0 || v[1] > 255 || v[2] < 0 || v[2] > 255) {
        reportError(state.lineNum, "expected 'background: r g b' with values in [0, 255]");
        return false;
    }
    state.scene.setBackgroundColor(Math::Vector3D(v[0], v[1], v[2]));
    return true;
}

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
        reportError(state.lineNum, "expected a command ending with ':' but got '" + command + "'");
        return false;
    }
    std::string name = command.substr(0, command.size() - 1);

    if (name == "transform")
        return parseTransform(tokens, state);

    std::vector<double> values;
    if (!toNumbers(tokens, 1, values, state.lineNum))
        return false;

    if (name == "camera")
        return parseCamera(values, state);
    if (name == "antialiasing")
        return parseAntialiasing(values, state);
    if (name == "background")
        return parseBackground(values, state);

    if (const auto *entry = defaultPrimitiveFactory().find(name)) {
        if (!checkArgCount<IPrimitive>(*entry, name, values.size(), state.lineNum))
            return false;
        auto created = entry->create(values);
        if (!created.object) {
            reportError(state.lineNum, "invalid values for '" + name + ":' (expected: " + entry->usage + ")");
            return false;
        }
        // A pending transform applies to this primitive only (Decorator pattern).
        if (state.pendingTransform.hasTransform()) {
            state.pendingTransform.setPivot(created.pivot);
            state.scene.addPrimitive(std::make_shared<TransformedPrimitive>(created.object, state.pendingTransform));
        } else {
            state.scene.addPrimitive(created.object);
        }
        state.pendingTransform = Transform();
        return true;
    }

    if (const auto *entry = defaultLightFactory().find(name)) {
        if (!checkArgCount<ILight>(*entry, name, values.size(), state.lineNum))
            return false;
        auto created = entry->create(values);
        if (!created.object) {
            reportError(state.lineNum, "invalid values for '" + name + ":' (expected: " + entry->usage + ")");
            return false;
        }
        state.scene.addLight(created.object);
        return true;
    }

    reportError(state.lineNum, "unknown command '" + command + "'");
    return false;
}

bool SceneParser::loadScene(const std::string &filename, Scene &scene,
    Camera &camera, RenderSettings &settings)
{
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "Error: could not open scene file '" << filename << "'\n";
        return false;
    }

    State state{scene, camera, settings, Transform(), false, 0};
    std::string line;
    while (std::getline(file, line)) {
        ++state.lineNum;
        if (!parseLine(line, state))
            return false;
    }
    if (file.bad()) {
        std::cerr << "Error: failed to read scene file '" << filename << "'\n";
        return false;
    }
    if (!state.cameraFound) {
        std::cerr << "Error: no camera defined in '" << filename << "'\n";
        return false;
    }
    if (state.pendingTransform.hasTransform())
        std::cerr << "Warning: trailing 'transform:' with no primitive after it was ignored\n";
    if (scene.lightCount() == 0)
        std::cerr << "Warning: no light in the scene, the image will be black\n";
    return true;
}
