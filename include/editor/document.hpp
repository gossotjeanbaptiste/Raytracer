#pragma once

#include <string>
#include <vector>

// Editable description of a .cfg scene.
//
// The engine's SceneParser turns a file directly into ready-to-render objects and forgets
// the text. The editor needs the opposite: a structure it can modify and write back.
// Every line keeps its original text (and the comments above it), so a file opened and
// saved without modification stays identical; only edited lines are rewritten.
namespace Editor {
    // One line of the file: "command: arg arg arg   # inline comment"
    struct Line {
        std::vector<std::string> comments; // comment / blank lines written just above it
        std::string command;               // without the ':' ("sphere", "transform", ...)
        std::vector<std::string> args;     // tokens after the command
        std::string raw;                   // original text (trimmed, without the inline comment)
        std::string inlineComment;         // "# ..." at the end of the line, if any
        int lineNumber = 0;

        // Text written when saving: the original one unless the line was edited.
        std::string text() const;
        // Call after changing `command` or `args`.
        void markEdited() { raw.clear(); }
    };

    enum class NodeKind {
        Primitive,  // sphere:, plane:, torus: ...
        Light,      // ambient:, directional:, point:, ambientocclusion:
        Setting,    // camera:, antialiasing:, background:, cluster:
        Group,      // group: ... end:
        Include,    // include: file.cfg
        Obj,        // obj: file.obj ...
        Orphan      // transform: / material: lines with nothing after them (kept as written)
    };

    struct Node {
        NodeKind kind = NodeKind::Primitive;
        std::vector<Line> prefix;   // "transform:" and "material:" lines applying to this node, in order
        Line head;                  // the node's own line
        std::vector<Node> children; // group content, or the included scene (read only)
        Line end;                   // "end:" line of a group (keeps the comments above it)
        bool readOnly = false;      // comes from an included file
        std::string sourceFile;     // file the node was read from (relative paths are resolved from it)
        std::string includeError;   // why an include could not be expanded (shown in the UI)

        const std::string &type() const { return head.command; }
        // Short label for the scene tree, e.g. "sphere (-1.6, 1, 0)"
        std::string label() const;
    };

    struct Document {
        std::string path;
        bool untitled = false; // new scene never saved: `path` is only the base of its relative paths
        std::vector<Node> roots;
        std::vector<std::string> trailingComments; // comments after the last command

        // Reads and validates a scene with the engine's own parser. On failure, `error`
        // contains the parser messages ("file:line: ...").
        static bool load(const std::string &path, Document &doc, std::string &error);
        // Same from a text; `path` is the file the relative paths are resolved from.
        static bool fromText(const std::string &text, const std::string &path, Document &doc, std::string &error);
        // Starting point of a new scene (camera, lights, ground), not saved yet.
        static Document createNew(const std::string &basePath);
        std::string serialize() const;
        // Serializes, validates the result with the engine's parser, then writes the file.
        bool save(const std::string &path, std::string &error) const;

        // The camera line, or nullptr if the scene has none.
        const Line *camera() const;
        Line *camera();
    };

    // Runs the engine's parser on a scene text; returns its error messages through `error`.
    bool validateSceneText(const std::string &text, const std::string &path, std::string &error);

    // Parses the numbers of a line from token `first` on. Returns false if a token is not a number.
    bool lineNumbers(const Line &line, std::vector<double> &values, std::size_t first = 0);
}
