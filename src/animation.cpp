#include "primitives/animation.hpp"
#include <cmath>
#include <sstream>

using namespace RayTracer;

static const double PI = 3.14159265358979323846;

static bool parseNumber(const std::string &token, double &value)
{
    std::size_t used = 0;
    try {
        value = std::stod(token, &used);
    } catch (const std::exception &) {
        return false;
    }
    return used == token.size() && std::isfinite(value);
}

static double wave(double time, double period)
{
    return std::sin(2.0 * PI * time / period);
}

bool Animation::applyLine(const std::vector<std::string> &args, double time, Transform &transform,
    std::vector<Morph> &morphs, std::string &error)
{
    static const char *USAGE = "expected 'animate: rotate RX RY RZ', 'animate: translate X Y Z', "
        "'animate: oscillate X Y Z PERIOD', 'animate: swing RX RY RZ PERIOD', "
        "'animate: pulse AMPLITUDE PERIOD', 'animate: morph PARAM VALUE PERIOD' or 'animate: flow SPEED'";
    if (args.empty()) {
        error = USAGE;
        return false;
    }
    const std::string &type = args[0];
    std::size_t first = type == "morph" ? 2 : 1;
    if (type == "morph" && args.size() < 2) {
        error = USAGE;
        return false;
    }
    std::vector<double> v;
    for (std::size_t i = first; i < args.size(); ++i) {
        double value = 0.0;
        if (!parseNumber(args[i], value)) {
            error = "'" + args[i] + "' is not a valid number";
            return false;
        }
        v.push_back(value);
    }
    std::size_t expected = type == "rotate" || type == "translate" ? 3
        : type == "oscillate" || type == "swing" ? 4 : type == "pulse" || type == "morph" ? 2
        : type == "flow" ? 1 : 0;
    if (expected == 0) {
        error = "unknown animation '" + type + "' (" + USAGE + ")";
        return false;
    }
    if (v.size() != expected) {
        error = USAGE;
        return false;
    }
    double period = v.back();
    if (expected != 3 && type != "flow" && period <= 0.0) {
        error = "the period of 'animate: " + type + "' must be positive (seconds)";
        return false;
    }
    if (type == "rotate") {
        transform.rotate(Math::Vector3D(v[0], v[1], v[2]) * time);
    } else if (type == "translate") {
        transform.translate(Math::Vector3D(v[0], v[1], v[2]) * time);
    } else if (type == "oscillate") {
        transform.translate(Math::Vector3D(v[0], v[1], v[2]) * wave(time, period));
    } else if (type == "swing") {
        transform.rotate(Math::Vector3D(v[0], v[1], v[2]) * wave(time, period));
    } else if (type == "pulse") {
        if (std::abs(v[0]) >= 1.0) {
            error = "the amplitude of 'animate: pulse' must be between -1 and 1 (exclusive)";
            return false;
        }
        double s = 1.0 + v[0] * wave(time, period);
        transform.setScale(Math::Vector3D(s, s, s));
    } else if (type == "flow") {
        morphs.push_back(Morph{FLOW_PARAM, v[0] * time, 0.0});
    } else {
        morphs.push_back(Morph{args[1], v[0], period});
    }
    return true;
}

int Animation::paramIndex(const std::string &usage, const std::string &param)
{
    std::istringstream in(usage);
    int i = 0;
    for (std::string tok; in >> tok; ++i) {
        if (tok.size() > 2 && tok.front() == '[' && tok.back() == ']')
            tok = tok.substr(1, tok.size() - 2);
        if (tok == param)
            return i;
    }
    return -1;
}

bool Animation::targetValues(const std::vector<Morph> &morphs, const std::string &usage, std::vector<double> &values,
    std::string &error)
{
    // Half a period = the target (k = 1 in applyMorphs)
    for (const Morph &m : morphs) {
        std::vector<Morph> one = {m};
        if (!applyMorphs(one, usage, m.period / 2.0, values, error))
            return false;
    }
    return true;
}

bool Animation::applyMorphs(const std::vector<Morph> &morphs, const std::string &usage, double time,
    std::vector<double> &values, std::string &error)
{
    for (const Morph &m : morphs) {
        if (m.param == FLOW_PARAM) {
            error = "'animate: flow' only applies to an obj with 'material: wireframe'";
            return false;
        }
        int index = paramIndex(usage, m.param);
        if (index < 0) {
            error = "'animate: morph': no parameter '" + m.param + "' (expected one of: " + usage + ")";
            return false;
        }
        if (static_cast<std::size_t>(index) >= values.size()) {
            error = "'animate: morph " + m.param + "': write this optional parameter on the object first";
            return false;
        }
        double &value = values[static_cast<std::size_t>(index)];
        double from = value;
        // Starts at the written value and comes back to it: at rest at t = 0 and every PERIOD.
        double k = 0.5 - 0.5 * std::cos(2.0 * PI * time / m.period);
        value = from + (m.target - from) * k;
        // The only integer parameter of the primitives (Mandelbulb) stays an integer.
        if (m.param == "iterations")
            value = std::round(value);
    }
    return true;
}
