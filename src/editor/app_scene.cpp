// Editor: left panel (file, scene list, add / duplicate / delete).
#include "editor/app.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

void App::tree(const std::vector<Node> &nodes, const NodePath &parent)
{
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const Node &n = nodes[i];
        if (n.kind == NodeKind::Orphan)
            continue;
        NodePath path = parent;
        path.push_back(static_cast<int>(i));
        ImGui::PushID(static_cast<int>(i));
        bool container = (n.kind == NodeKind::Group || n.kind == NodeKind::Include) && !n.children.empty();
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (!container)
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (selected && *selected == path)
            flags |= ImGuiTreeNodeFlags_Selected;
        if (selected && isPrefix(path, *selected) && path != *selected)
            ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        bool dim = n.readOnly || n.kind == NodeKind::Setting || n.kind == NodeKind::Light;
        if (dim)
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
        bool openNode = ImGui::TreeNodeEx("node", flags, "%s", n.label().c_str());
        if (dim)
            ImGui::PopStyleColor();
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
            selected = path;
        if (container && openNode) {
            tree(n.children, path);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

void App::addMenu()
{
    if (ImGui::Button("Ajouter..."))
        ImGui::OpenPopup("add");
    if (ImGui::BeginPopup("add")) {
        Point3D at(camera.target[0], camera.target[1], camera.target[2]);
        std::string chosen;
        ImGui::TextDisabled("Primitives");
        for (const std::string &t : primitiveTypes())
            if (ImGui::MenuItem(t.c_str()))
                chosen = t;
        ImGui::Separator();
        ImGui::TextDisabled("Lumières");
        for (const std::string &t : lightTypes())
            if (ImGui::MenuItem(t.c_str()))
                chosen = t;
        ImGui::Separator();
        if (ImGui::MenuItem("group (groupe vide)"))
            chosen = "group";
        if (!chosen.empty() && !doc.path.empty()) {
            ensureSnapshot();
            selected = insertNode(doc, selected ? *selected : NodePath(), makeNode(chosen, at, doc.path));
            rebuild();
            endGesture();
        }
        ImGui::EndPopup();
    }
}

void App::duplicateSelected()
{
    if (!selected || isReadOnly(doc, *selected))
        return;
    ensureSnapshot();
    NodePath p = duplicateNode(doc, *selected);
    if (!p.empty())
        selected = p;
    rebuild();
    endGesture();
}

void App::deleteSelected()
{
    if (!selected || isReadOnly(doc, *selected))
        return;
    ensureSnapshot();
    removeNode(doc, *selected);
    selected.reset();
    rebuild();
    endGesture();
}

void App::leftPanel(float height)
{
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(leftWidth(), height - statusHeight()));
    ImGui::Begin("Scène", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
    ImGui::TextUnformatted("Fichier (.cfg)");
    ImGui::SetNextItemWidth(-1);
    bool enter = ImGui::InputText("##path", pathBuffer, sizeof(pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
    if (enter)
        requestOpen(pathBuffer, Confirm::Open);
    if (ImGui::Button("Nouveau"))
        requestNew();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Créer une scène (caméra, lumières et sol), Ctrl+N");
    ImGui::SameLine();
    if (ImGui::Button("Ouvrir..."))
        browseRequested = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Choisir un fichier .cfg (ou taper son chemin ci-dessus puis Entrée)");
    ImGui::SameLine();
    ImGui::BeginDisabled(doc.path.empty() || doc.untitled);
    if (ImGui::Button("Recharger"))
        requestOpen(doc.path, Confirm::Reload);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Relire le fichier depuis le disque (après une modification dans un autre éditeur)");
    ImGui::BeginDisabled(doc.path.empty());
    if (ImGui::Button(dirty ? "Enregistrer *" : "Enregistrer"))
        requestSave();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Ctrl+S");
    ImGui::SameLine();
    if (ImGui::Button("Enregistrer sous..."))
        saveAsRequested = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Enregistrer dans un autre fichier, Ctrl+Maj+S");
    ImGui::EndDisabled();
    if (!message.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, messageIsError ? ImVec4(1.0f, 0.45f, 0.4f, 1.0f) : ImVec4(0.6f, 0.85f, 0.6f, 1.0f));
        ImGui::TextWrapped("%s", message.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    ImGui::BeginDisabled(doc.path.empty());
    addMenu();
    ImGui::SameLine();
    bool canEdit = selected && !isReadOnly(doc, *selected);
    ImGui::BeginDisabled(!canEdit);
    if (ImGui::Button("Dupliquer"))
        duplicateSelected();
    ImGui::SameLine();
    if (ImGui::Button("Supprimer"))
        deleteSelected();
    ImGui::EndDisabled();
    ImGui::BeginDisabled(undoStack.empty());
    if (ImGui::Button("Annuler"))
        undo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redoStack.empty());
    if (ImGui::Button("Rétablir"))
        redo();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::Separator();
    ImGui::BeginChild("tree");
    tree(doc.roots, {});
    ImGui::EndChild();
    ImGui::End();
}

} // namespace Editor
