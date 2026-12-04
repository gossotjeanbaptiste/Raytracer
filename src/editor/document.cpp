#include "editor/document.hpp"
#include "utility/factory.hpp"
#include "utility/sceneparser.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace Editor;

namespace {
    bool isSetting(const std::string &cmd)
    {
        return cmd == "camera" || cmd == "antialiasing" || cmd == "background" || cmd == "cluster"
            || cmd == "animation";
    }

    std::string trim(const std::string &s)
    {
        std::size_t b = s.find_first_not_of(" \t\r");
        if (b == std::string::npos)
            return "";
        std::size_t e = s.find_last_not_of(" \t\r");
        return s.substr(b, e - b + 1);
    }

    std::string readFile(const std::string &path, bool &ok)
    {
        std::ifstream in(path, std::ios::binary);
        ok = in.is_open();
        std::stringstream buffer;
        if (ok)
            buffer << in.rdbuf();
        return buffer.str();
    }

    // Builds the node tree of one file. The text has already been validated by the engine,
    // so this only has to follow the structure, not report syntax errors.
    class StructureParser {
        public:
            StructureParser(const std::string &file, bool readOnly, std::vector<std::string> includeStack)
                : file(file), readOnly(readOnly), includeStack(std::move(includeStack))
            {
            }

            void parse(const std::string &text, std::vector<Node> &roots, std::vector<std::string> &trailing)
            {
                stack.push_back(&roots);
                std::istringstream in(text);
                std::string rawLine;
                int number = 0;
                while (std::getline(in, rawLine)) {
                    ++number;
                    handleLine(rawLine, number);
                }
                flushOrphans();
                trailing = std::move(pendingComments);
            }

        private:
            std::string file;
            bool readOnly;
            std::vector<std::string> includeStack;
            std::vector<std::vector<Node> *> stack;      // children list being filled
            std::vector<Node *> openGroups;
            std::vector<Line> pendingPrefix;
            std::vector<std::string> pendingComments;

            Node makeNode(NodeKind kind, Line head, bool takePrefix)
            {
                Node node;
                node.kind = kind;
                node.head = std::move(head);
                node.readOnly = readOnly;
                node.sourceFile = file;
                if (takePrefix) {
                    node.prefix = std::move(pendingPrefix);
                    pendingPrefix.clear();
                }
                return node;
            }

            void flushOrphans()
            {
                if (pendingPrefix.empty())
                    return;
                Node orphan;
                orphan.kind = NodeKind::Orphan;
                orphan.readOnly = readOnly;
                orphan.sourceFile = file;
                orphan.prefix = std::move(pendingPrefix);
                pendingPrefix.clear();
                stack.back()->push_back(std::move(orphan));
            }

            void handleLine(const std::string &rawLine, int number)
            {
                std::string trimmed = trim(rawLine);
                if (trimmed.empty() || trimmed[0] == '#') {
                    pendingComments.push_back(trimmed);
                    return;
                }
                Line line;
                line.lineNumber = number;
                std::size_t hash = trimmed.find('#');
                std::string code = trimmed.substr(0, hash);
                std::size_t codeEnd = code.find_last_not_of(" \t");
                line.raw = code.substr(0, codeEnd + 1);
                if (hash != std::string::npos)
                    line.inlineComment = trimmed.substr(codeEnd + 1);
                std::istringstream tokens(line.raw);
                std::string first;
                tokens >> first;
                line.command = first.substr(0, first.size() - 1); // drop ':'
                for (std::string tok; tokens >> tok;)
                    line.args.push_back(tok);
                line.comments = std::move(pendingComments);
                pendingComments.clear();
                dispatch(std::move(line));
            }

            void dispatch(Line line)
            {
                const std::string &cmd = line.command;
                if (cmd == "transform" || cmd == "material" || cmd == "animate") {
                    pendingPrefix.push_back(std::move(line));
                } else if (cmd == "group") {
                    stack.back()->push_back(makeNode(NodeKind::Group, std::move(line), true));
                    Node *group = &stack.back()->back();
                    openGroups.push_back(group);
                    stack.push_back(&group->children);
                } else if (cmd == "end") {
                    flushOrphans();
                    if (!openGroups.empty()) {
                        openGroups.back()->end = std::move(line);
                        openGroups.pop_back();
                        stack.pop_back();
                    }
                } else if (cmd == "include") {
                    Node node = makeNode(NodeKind::Include, std::move(line), true);
                    expandInclude(node);
                    stack.back()->push_back(std::move(node));
                } else if (cmd == "obj") {
                    stack.back()->push_back(makeNode(NodeKind::Obj, std::move(line), true));
                } else if (isSetting(cmd)) {
                    // Settings and lights do not consume the pending transform / material.
                    stack.back()->push_back(makeNode(NodeKind::Setting, std::move(line), false));
                } else if (RayTracer::defaultLightFactory().find(cmd)) {
                    stack.back()->push_back(makeNode(NodeKind::Light, std::move(line), false));
                } else {
                    stack.back()->push_back(makeNode(NodeKind::Primitive, std::move(line), true));
                }
            }

            void expandInclude(Node &node)
            {
                if (node.head.args.size() != 1)
                    return;
                std::string path = RayTracer::SceneParser::resolvePath(file, node.head.args[0]);
                std::error_code ec;
                std::string canonical = std::filesystem::weakly_canonical(path, ec).string();
                if (ec)
                    canonical = path;
                if (std::find(includeStack.begin(), includeStack.end(), canonical) != includeStack.end()
                    || includeStack.size() >= RayTracer::SceneParser::MAX_INCLUDE_DEPTH) {
                    node.includeError = "recursive include";
                    return;
                }
                bool ok = false;
                std::string text = readFile(path, ok);
                if (!ok) {
                    node.includeError = "cannot open " + path;
                    return;
                }
                std::vector<std::string> nextStack = includeStack;
                nextStack.push_back(canonical);
                StructureParser sub(path, true, nextStack);
                std::vector<std::string> ignored;
                sub.parse(text, node.children, ignored);
            }
    };

    void writeLine(std::ostream &out, const Line &line, int depth)
    {
        std::string indent(static_cast<std::size_t>(depth) * 4, ' ');
        for (const std::string &c : line.comments)
            out << (c.empty() ? "" : indent + c) << "\n";
        out << indent << line.text() << "\n";
    }

    void writeNode(std::ostream &out, const Node &node, int depth)
    {
        for (const Line &p : node.prefix)
            writeLine(out, p, depth);
        if (node.kind == NodeKind::Orphan)
            return;
        writeLine(out, node.head, depth);
        if (node.kind == NodeKind::Group) {
            for (const Node &child : node.children)
                writeNode(out, child, depth + 1);
            Line end = node.end;
            if (end.command.empty()) {
                end.command = "end";
                end.raw = "end:";
            }
            writeLine(out, end, depth);
        }
    }

    std::string formatNumber(const std::string &token)
    {
        double v = 0.0;
        try {
            v = std::stod(token);
        } catch (const std::exception &) {
            return token;
        }
        std::ostringstream os;
        os << v;
        return os.str();
    }
}

std::string Line::text() const
{
    std::string body = raw;
    if (body.empty()) {
        body = command + ":";
        for (const std::string &a : args)
            body += " " + a;
    }
    return body + inlineComment;
}

std::string Node::label() const
{
    switch (kind) {
        case NodeKind::Group:
            return "group" + std::string(head.args.empty() ? "" : " (pivot)");
        case NodeKind::Include:
            return "include " + (head.args.empty() ? std::string("?") : head.args[0]);
        case NodeKind::Obj:
            return "obj " + (head.args.empty() ? std::string("?") : std::filesystem::path(head.args[0]).filename().string());
        case NodeKind::Orphan:
            return "(transform / material without object)";
        default:
            break;
    }
    std::string s = head.command;
    bool positioned = kind == NodeKind::Primitive || head.command == "point" || head.command == "camera";
    if (positioned && head.args.size() >= 3)
        s += " (" + formatNumber(head.args[0]) + ", " + formatNumber(head.args[1]) + ", "
            + formatNumber(head.args[2]) + ")";
    return s;
}

bool Editor::lineNumbers(const Line &line, std::vector<double> &values, std::size_t first)
{
    values.clear();
    for (std::size_t i = first; i < line.args.size(); ++i) {
        std::size_t used = 0;
        double v = 0.0;
        try {
            v = std::stod(line.args[i], &used);
        } catch (const std::exception &) {
            return false;
        }
        if (used != line.args[i].size() || !std::isfinite(v))
            return false;
        values.push_back(v);
    }
    return true;
}

bool Editor::validateSceneText(const std::string &text, const std::string &path, std::string &error)
{
    std::stringstream captured; // the engine's messages, for the UI
    RayTracer::Scene scene;
    RayTracer::Camera camera;
    RayTracer::RenderSettings settings;
    settings.ignoreCluster = true;
    settings.requireCamera = false;
    bool ok = false;
    try {
        ok = RayTracer::SceneParser::loadSceneFromString(text, path, scene, camera, settings, captured);
    } catch (const std::exception &e) {
        captured << "Error: " << e.what() << "\n";
    }
    error = captured.str();
    return ok;
}

bool Document::load(const std::string &path, Document &doc, std::string &error)
{
    bool opened = false;
    std::string text = readFile(path, opened);
    if (!opened) {
        error = "cannot open '" + path + "'";
        return false;
    }
    return fromText(text, path, doc, error);
}

bool Document::fromText(const std::string &text, const std::string &path, Document &doc, std::string &error)
{
    if (!validateSceneText(text, path, error))
        return false;
    Document result;
    result.path = path;
    std::error_code ec;
    std::string canonical = std::filesystem::weakly_canonical(path, ec).string();
    StructureParser parser(path, false, {ec ? path : canonical});
    parser.parse(text, result.roots, result.trailingComments);
    doc = std::move(result);
    return true;
}

// A camera, light from the sky and a ground: objects are added from the editor.
static const char *const NEW_SCENE_TEXT =
    "# New scene\n"
    "camera: 0 2 -8 60 1920 1080 10 0 0\n"
    "antialiasing: 2\n"
    "background: 30 32 45\n"
    "\n"
    "ambient: 0.25 255 255 255\n"
    "directional: -0.5 -1 0.6 0.75 255 245 230\n"
    "\n"
    "material: chessboard 60 60 70 200 200 210 1\n"
    "plane: 0 0 0 0 1 0 255 255 255\n";

Document Document::createNew(const std::string &basePath)
{
    Document doc;
    std::string error;
    fromText(NEW_SCENE_TEXT, basePath, doc, error);
    doc.path = basePath;
    doc.untitled = true;
    return doc;
}

std::string Document::serialize() const
{
    std::ostringstream out;
    for (const Node &node : roots)
        writeNode(out, node, 0);
    for (const std::string &c : trailingComments)
        out << c << "\n";
    return out.str();
}

bool Document::save(const std::string &target, std::string &error) const
{
    std::string text = serialize();
    if (!validateSceneText(text, target, error))
        return false;
    // Written next to it first: a failed write never leaves a half scene in place of the old one
    std::filesystem::path file(target); // same encoding as the reading side (Document::load)
    std::filesystem::path temp = file;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary);
        if (!(out << text) || !out.flush()) {
            out.close();
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            error = "cannot write '" + target + "'";
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, file, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        error = "cannot replace '" + target + "': " + ec.message();
        return false;
    }
    return true;
}

static const Line *findCamera(const std::vector<Node> &nodes)
{
    for (const Node &n : nodes) {
        if (n.kind == NodeKind::Setting && n.head.command == "camera")
            return &n.head;
        if (n.kind == NodeKind::Group)
            if (const Line *c = findCamera(n.children))
                return c;
    }
    return nullptr;
}

const Line *Document::camera() const
{
    return findCamera(roots);
}

Line *Document::camera()
{
    return const_cast<Line *>(findCamera(roots));
}
