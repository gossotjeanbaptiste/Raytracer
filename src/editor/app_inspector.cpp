// Editor: inspector of the selected object (parameters, transform / animate / material lines).
#include "editor/app.hpp"
#include "materials/planet.hpp"
#include "primitives/wireframe.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

// Number editor bound to arguments [offset, offset + count) of a line.
bool App::numbers(const char *label, Line &line, std::size_t offset, int count, double speed, double min, double max,
    bool integer)
{
    if (offset + count > line.args.size())
        return false;
    double v[12];
    for (int k = 0; k < count; ++k) {
        // Only the edited arguments are parsed (an obj: line starts with a file path)
        try {
            v[k] = std::stod(line.args[offset + k]);
        } catch (const std::exception &) {
            return false;
        }
    }
    bool changed = ImGui::DragScalarN(label, ImGuiDataType_Double, v, count, float(speed), &min, &max,
        integer ? "%.0f" : "%.4g");
    trackItem();
    if (changed) {
        ensureSnapshot();
        bool any = false;
        for (int k = 0; k < count; ++k)
            any |= setArgNumber(line, offset + k, integer ? std::round(v[k]) : v[k]);
        if (any)
            rebuild();
    }
    return changed;
}

// Kinds offered for a "transform:", "material:" or "animate:" line of this node
static std::vector<const char *> prefixKinds(const std::string &command, const Node &node)
{
    // Shapes that can slide along themselves (see RayTracer::primitiveHasTube)
    bool obj = node.kind == NodeKind::Obj
        || (node.kind == NodeKind::Primitive && RayTracer::primitiveHasTube(node.type()));
    if (command == "transform")
        return {"rotate", "translate", "scale", "shear", "matrix"};
    if (command == "animate") {
        std::vector<const char *> kinds = {"rotate", "translate", "oscillate", "swing", "pulse"};
        if (node.kind == NodeKind::Primitive)
            kinds.push_back("morph");
        if (obj)
            kinds.push_back("flow");
        return kinds;
    }
    std::vector<const char *> kinds = {"reflection", "refraction", "phong", "chessboard", "perlin", "texture",
        "normalmap", "emissive", "planet"};
    if (obj) {
        kinds.push_back("wireframe");
        kinds.push_back("wave");
    }
    if (node.kind == NodeKind::Primitive && node.type() == "torus")
        kinds.push_back("asteroids");
    return kinds;
}

void App::addPrefixMenu(Node &node, const char *command, const char *button)
{
    std::vector<const char *> kinds = prefixKinds(command, node);
    if (ImGui::Button(button))
        ImGui::OpenPopup(command);
    if (ImGui::BeginPopup(command)) {
        for (const char *k : kinds)
            if (ImGui::MenuItem(k)) {
                ensureSnapshot();
                Line l;
                l.command = command;
                l.args = std::string(command) == "animate" && std::string(k) == "morph" ? defaultMorphArgs(node)
                    : defaultPrefixArgs(command, k);
                node.prefix.push_back(l);
                rebuild();
                endGesture();
            }
        ImGui::EndPopup();
    }
}

bool App::color(const char *label, Line &line, std::size_t offset)
{
    if (offset + 3 > line.args.size())
        return false;
    float c[3];
    for (int k = 0; k < 3; ++k) {
        try {
            c[k] = float(std::stod(line.args[offset + k]) / 255.0);
        } catch (const std::exception &) {
            return false;
        }
    }
    bool changed = ImGui::ColorEdit3(label, c);
    trackItem();
    if (changed) {
        ensureSnapshot();
        bool any = false;
        for (int k = 0; k < 3; ++k)
            any |= setArgNumber(line, offset + k, std::round(std::clamp(c[k], 0.0f, 1.0f) * 255.0)); // integers 0..255
        if (any)
            rebuild();
    }
    return changed;
}

// Text argument (file path, host): applied when the field loses focus.
void App::textArg(const char *label, Line &line, std::size_t index)
{
    if (index >= line.args.size())
        return;
    char buffer[512];
    std::snprintf(buffer, sizeof(buffer), "%s", line.args[index].c_str());
    ImGui::InputText(label, buffer, sizeof(buffer));
    if (ImGui::IsItemDeactivatedAfterEdit() && buffer[0] != '\0' && line.args[index] != buffer
        && std::strchr(buffer, ' ') == nullptr) {
        ensureSnapshot();
        line.args[index] = buffer;
        line.markEdited();
        cache.clear();
        rebuild();
        endGesture();
    }
}

void App::headFields(Node &node)
{
    Line &head = node.head;
    std::size_t off = numberOffset(node);
    if (node.kind == NodeKind::Obj || node.kind == NodeKind::Include)
        textArg(node.kind == NodeKind::Obj ? "Fichier .obj" : "Scène importée", head, 0);
    if (node.type() == "cluster") {
        textArg("Hôte", head, 0);
        numbers("Port", head, 1, 1, 1, 1, 65535, true);
        return;
    }
    if (node.type() == "antialiasing") {
        bool adaptive = !head.args.empty() && head.args[0] == "adaptive";
        int mode = adaptive ? 1 : 0;
        if (ImGui::Combo("Mode", &mode, "Suréchantillonnage N x N\0Adaptatif\0")) {
            ensureSnapshot();
            head.args = mode == 1 ? std::vector<std::string>{"adaptive", "2", "16"} : std::vector<std::string>{"2"};
            head.markEdited();
            rebuild();
            endGesture();
        }
        if (head.args.empty())
            return;
        if (head.args[0] == "adaptive") {
            std::vector<double> v;
            if (lineNumbers(head, v, 1) && v.size() == 2) {
                Line tmp = head; // numbers() works on numeric lines: edit a copy without the keyword
                tmp.args.erase(tmp.args.begin());
                bool c1 = numbers("Profondeur", tmp, 0, 1, 0.05, 1, 6, true);
                bool c2 = numbers("Seuil", tmp, 1, 1, 0.2, 1, 255);
                if (c1 || c2) {
                    head.args = {"adaptive", tmp.args[0], tmp.args[1]};
                    head.markEdited();
                }
            }
        } else {
            numbers("N", head, 0, 1, 0.05, 1, 16, true);
        }
        return;
    }
    std::string usage = usageOf(node);
    for (const Field &f : fieldsFromUsage(usage)) {
        std::size_t index = off + f.first;
        int count = f.kind == Field::Vec3 || f.kind == Field::Color ? 3 : 1;
        ImGui::PushID(int(f.first));
        bool present = index + count <= head.args.size();
        if (f.optional) {
            bool enabled = present;
            if (ImGui::Checkbox(("##opt" + f.label).c_str(), &enabled)) {
                ensureSnapshot();
                if (enabled) {
                    while (head.args.size() < index)
                        head.args.push_back("0");
                    for (int k = 0; k < count; ++k)
                        head.args.push_back(f.label.find("alpha") != std::string::npos ? "1" : "0");
                } else {
                    head.args.resize(index);
                }
                head.markEdited();
                rebuild();
                endGesture();
                present = enabled;
            }
            ImGui::SameLine();
            if (!present) {
                ImGui::TextDisabled("%s (désactivé)", f.label.c_str());
                ImGui::PopID();
                continue;
            }
        }
        if (present) {
            if (f.kind == Field::Color)
                color(f.label.c_str(), head, index);
            else
                numbers(f.label.c_str(), head, index, count, f.speed, f.kind == Field::Vec3 ? -1e9 : f.min,
                    f.kind == Field::Vec3 ? 1e9 : f.max, f.kind == Field::Integer);
        }
        ImGui::PopID();
    }
    if (node.type() == "camera") {
        if (ImGui::Button("Prendre la vue actuelle")) {
            std::vector<double> v;
            lineNumbers(head, v);
            ensureSnapshot();
            head.args = camera.cameraArgs(v.size() > 4 ? int(v[4]) : 1920, v.size() > 5 ? int(v[5]) : 1080);
            head.markEdited();
            rebuild();
            endGesture();
            resetCamera();
        }
        ImGui::SameLine();
        if (ImGui::Button("Voir par cette caméra"))
            resetCamera();
    }
}

void App::prefixLine(Node &node, std::size_t i)
{
    Line &l = node.prefix[i];
    ImGui::PushID(int(i));
    bool isTransform = l.command == "transform";
    bool isAnimate = l.command == "animate";
    std::vector<const char *> kinds = prefixKinds(l.command, node);
    int kindCount = int(kinds.size());
    int current = 0;
    for (int k = 0; k < kindCount; ++k)
        if (!l.args.empty() && l.args[0] == kinds[k])
            current = k;
    ImGui::SetNextItemWidth(px(130));
    if (ImGui::Combo(isTransform ? "##kindT" : isAnimate ? "##kindA" : "##kindM", &current, kinds.data(), kindCount)) {
        ensureSnapshot();
        l.args = isAnimate && std::string(kinds[current]) == "morph" ? defaultMorphArgs(node)
            : defaultPrefixArgs(l.command, kinds[current]);
        l.markEdited();
        cache.clear();
        rebuild();
        endGesture();
    }
    ImGui::SameLine();
    ImGui::TextDisabled(isTransform ? "transformation" : isAnimate ? "animation" : "matériau");
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ImGui::GetFrameHeight());
    bool remove = ImGui::SmallButton("x");
    Line numeric = l; // numbers() edits numeric arguments: work on the values after the keyword
    numeric.args.erase(numeric.args.begin());
    const std::string kind = l.args.empty() ? "" : l.args[0];
    bool changed = false;
    auto num = [&](const char *label, std::size_t off, int n, double speed, double mn, double mx) {
        changed |= numbers(label, numeric, off, n, speed, mn, mx);
    };
    // Whole numbers only (the parser refuses "6.5 waves")
    auto count = [&](const char *label, std::size_t off, double speed, double mn, double mx) {
        changed |= numbers(label, numeric, off, 1, speed, mn, mx, true);
    };
    auto col = [&](const char *label, std::size_t off) { changed |= color(label, numeric, off); };
    if (isAnimate) {
        if (kind == "rotate")
            num("Vitesse (°/s)", 0, 3, 0.5, -1e9, 1e9);
        else if (kind == "translate")
            num("Vitesse (/s)", 0, 3, 0.01, -1e9, 1e9);
        else if (kind == "oscillate") {
            num("Amplitude", 0, 3, 0.01, -1e9, 1e9);
            num("Période (s)", 3, 1, 0.01, 0.01, 1e9);
        } else if (kind == "swing") {
            num("Angles max (°)", 0, 3, 0.5, -1e9, 1e9);
            num("Période (s)", 3, 1, 0.01, 0.01, 1e9);
        } else if (kind == "pulse") {
            num("Amplitude", 0, 1, 0.005, -0.95, 0.95);
            num("Période (s)", 1, 1, 0.01, 0.01, 1e9);
        } else if (kind == "flow") {
            num("Vitesse (°/s)", 0, 1, 0.5, -1e9, 1e9);
        } else if (kind == "morph") {
            // "morph PARAM VALUE PERIOD": the parameter is chosen among the object's numbers
            std::vector<std::string> params;
            std::istringstream in(usageOf(node));
            for (std::string tok; in >> tok;)
                params.push_back(tok.front() == '[' ? tok.substr(1, tok.size() - 2) : tok);
            std::string currentParam = l.args.size() > 1 ? l.args[1] : "";
            if (ImGui::BeginCombo("Paramètre", currentParam.c_str())) {
                for (const std::string &param : params)
                    if (ImGui::Selectable(param.c_str(), param == currentParam) && l.args.size() > 1) {
                        ensureSnapshot();
                        l.args[1] = param;
                        l.markEdited();
                        rebuild();
                        endGesture();
                    }
                ImGui::EndCombo();
            }
            Line values = l; // numbers after "morph PARAM"
            values.args.erase(values.args.begin(), values.args.begin() + std::min<std::size_t>(2, values.args.size()));
            bool c = numbers("Valeur visée", values, 0, 1, 0.01, -1e9, 1e9);
            c |= numbers("Période (s)", values, 1, 1, 0.01, 0.01, 1e9);
            if (c) {
                for (std::size_t k = 0; k < values.args.size(); ++k)
                    l.args[2 + k] = values.args[k];
                l.markEdited();
                rebuild();
            }
        }
    } else if (kind == "rotate")
        num("Angles (°)", 0, 3, 0.5, -1e9, 1e9);
    else if (kind == "translate")
        num("Déplacement", 0, 3, 0.01, -1e9, 1e9);
    else if (kind == "scale")
        num("Facteurs", 0, 3, 0.005, -1e9, 1e9);
    else if (kind == "shear") {
        num("xy xz yx", 0, 3, 0.005, -1e9, 1e9);
        num("yz zx zy", 3, 3, 0.005, -1e9, 1e9);
    } else if (kind == "matrix") {
        num("Ligne 1", 0, 3, 0.005, -1e9, 1e9);
        num("Ligne 2", 3, 3, 0.005, -1e9, 1e9);
        num("Ligne 3", 6, 3, 0.005, -1e9, 1e9);
        if (numeric.args.size() >= 12)
            num("Translation", 9, 3, 0.01, -1e9, 1e9);
    } else if (kind == "reflection")
        num("Réflexion", 0, 1, 0.005, 0, 1);
    else if (kind == "refraction")
        num("Indice", 0, 1, 0.005, 1, 5);
    else if (kind == "phong") {
        num("Spéculaire", 0, 1, 0.01, 0, 10);
        num("Brillance", 1, 1, 1, 1, 10000);
    } else if (kind == "wireframe") {
        num("Rayon des fils", 0, 1, 0.001, 0.0001, 1e9);
        if (numeric.args.size() >= 2)
            count("Un anneau sur", 1, 0.05, 1, 1000);
    } else if (kind == "asteroids") {
        count("Astéroïdes", 0, 1, 1, 5000);
        num("Taille", 1, 1, 0.001, 0.0001, 1e9);
        if (numeric.args.size() >= 3)
            count("Graine", 2, 0.2, 0, 2147483647);
    } else if (kind == "wave") {
        col("Couleur des vagues", 0);
        count("Vagues", 3, 0.05, 1, 1000);
        num("Netteté", 4, 1, 0.01, 0.01, 100);
    } else if (kind == "chessboard" || kind == "perlin") {
        col("Couleur A", 0);
        col("Couleur B", 3);
        num(kind == "chessboard" ? "Taille des cases" : "Échelle", 6, 1, 0.005, 0.0001, 1e9);
    } else if (kind == "planet") {
        const std::vector<std::string> &names = RayTracer::planetNames();
        int current = 0;
        for (std::size_t k = 0; k < names.size(); ++k)
            if (l.args.size() > 1 && l.args[1] == names[k])
                current = int(k);
        if (ImGui::BeginCombo("Astre", names[std::size_t(current)].c_str())) {
            for (std::size_t k = 0; k < names.size(); ++k)
                if (ImGui::Selectable(names[k].c_str(), int(k) == current) && l.args.size() > 1) {
                    ensureSnapshot();
                    l.args[1] = names[k];
                    l.markEdited();
                    rebuild();
                    endGesture();
                }
            ImGui::EndCombo();
        }
    } else if (kind == "texture" || kind == "normalmap") {
        textArg("Image (.ppm)", l, 1);
        int mapping = l.args.size() > 2 ? (l.args[2] == "spherical" ? 1 : l.args[2] == "cylindrical" ? 2 : 0) : 0;
        if (ImGui::Combo("Projection", &mapping, "planar\0spherical\0cylindrical\0") && l.args.size() > 2) {
            ensureSnapshot();
            l.args[2] = mapping == 1 ? "spherical" : mapping == 2 ? "cylindrical" : "planar";
            l.markEdited();
            rebuild();
            endGesture();
        }
        Line nums = l; // numbers after "kind file mapping"
        nums.args.erase(nums.args.begin(), nums.args.begin() + std::min<std::size_t>(3, nums.args.size()));
        bool c = numbers("Échelle UV", nums, 0, 1, 0.005, 0.0001, 1e9);
        if (kind == "normalmap")
            c |= numbers("Force", nums, 1, 1, 0.01, 0, 10);
        if (c) {
            for (std::size_t k = 0; k < nums.args.size(); ++k)
                l.args[3 + k] = nums.args[k];
            l.markEdited();
            rebuild();
        }
    }
    if (changed) {
        for (std::size_t k = 0; k < numeric.args.size(); ++k)
            l.args[1 + k] = numeric.args[k];
        l.markEdited();
        rebuild();
    }
    ImGui::PopID();
    if (remove) {
        ensureSnapshot();
        node.prefix.erase(node.prefix.begin() + long(i));
        rebuild();
        endGesture();
    }
}

void App::inspector()
{
    Node *node = selectedNode();
    if (!validation.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
        ImGui::TextWrapped("Le raytracer refuse la scène actuelle :\n%s", validation.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
    }
    if (!node) {
        ImGui::TextWrapped("Sélectionnez un objet (dans la liste ou par un clic dans la vue).");
        return;
    }
    ImGui::Text("%s", node->label().c_str());
    ImGui::TextDisabled("%s, ligne %d", std::filesystem::path(node->sourceFile).filename().string().c_str(),
        node->head.lineNumber);
    bool readOnly = node->readOnly;
    if (readOnly)
        ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "Objet d'un fichier importé : modifiez l'include ou ce fichier.");
    ImGui::Separator();
    ImGui::BeginDisabled(readOnly);
    ImGui::PushItemWidth(-px(130));
    headFields(*node);
    node = selectedNode(); // headFields may rebuild: re-resolve
    if (node && node->kind != NodeKind::Setting && node->kind != NodeKind::Light) {
        ImGui::Separator();
        ImGui::TextUnformatted("Transformations et matériaux");
        for (std::size_t i = 0; node && i < node->prefix.size(); ++i) {
            prefixLine(*node, i);
            node = selectedNode();
        }
        if (node) {
            addPrefixMenu(*node, "transform", "+ Transformation");
            ImGui::SameLine();
            addPrefixMenu(*node, "material", "+ Matériau");
            ImGui::SameLine();
            addPrefixMenu(*node, "animate", "+ Animation");
        }
        if (node && animTime != 0.0 && selectionAnimated())
            ImGui::TextDisabled("Objet animé : gizmo disponible à t = 0 (bouton Stop).");
        if (gizmo.visible && !gizmo.canRotateScale && !gizmo.why.empty())
            ImGui::TextDisabled("Gizmo rotation / échelle indisponible : %s", gizmo.why.c_str());
    }
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    if (node) {
        ImGui::Separator();
        ImGui::TextDisabled("Texte enregistré :");
        for (const Line &p : node->prefix)
            ImGui::TextWrapped("%s", p.text().c_str());
        ImGui::TextWrapped("%s", node->head.text().c_str());
    }
}

} // namespace Editor
