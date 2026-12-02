// Editor: move / rotate / scale gizmo (picking, drawing, dragging).
#include "editor/app.hpp"

using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace Editor {

float App::segmentDistance(const ImVec2 &p, const ImVec2 &a, const ImVec2 &b)
{
    ImVec2 ab(b.x - a.x, b.y - a.y), ap(p.x - a.x, p.y - a.y);
    float len2 = ab.x * ab.x + ab.y * ab.y;
    float t = len2 > 0 ? std::clamp((ap.x * ab.x + ap.y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
    float dx = a.x + ab.x * t - p.x, dy = a.y + ab.y * t - p.y;
    return std::sqrt(dx * dx + dy * dy);
}

bool App::toScreen(const double p[3], ImVec2 &out) const
{
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    double d[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
    double z = dot3(d, f);
    if (z < 0.05)
        return false;
    double focal = 1.0 / std::tan(camera.fov * PI / 360.0);
    double aspect = vw / vh;
    double nx = dot3(d, r) / z * focal / aspect, ny = dot3(d, u) / z * focal;
    out = ImVec2(float(vx + (nx * 0.5 + 0.5) * vw), float(vy + (0.5 - ny * 0.5) * vh));
    return true;
}

void App::mouseRay(const ImVec2 &m, double origin[3], double direction[3]) const
{
    double ndcX = (m.x - vx) / vw * 2.0 - 1.0, ndcY = 1.0 - (m.y - vy) / vh * 2.0;
    camera.ray(ndcX, ndcY, vw / vh, origin, direction);
}

// Parameter along the line (p, a) of the point closest to the mouse ray.
double App::closestOnAxis(const double p[3], const double a[3], const ImVec2 &m) const
{
    double o[3], d[3];
    mouseRay(m, o, d);
    double w0[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
    double b = dot3(a, d), dd = dot3(a, w0), e = dot3(d, w0);
    double denom = 1.0 - b * b;
    if (std::abs(denom) < 1e-9)
        return 0.0;
    return (b * e - dd) / denom;
}

bool App::planeHit(const double p[3], const double n[3], const ImVec2 &m, double out[3]) const
{
    double o[3], d[3];
    mouseRay(m, o, d);
    double denom = dot3(d, n);
    if (std::abs(denom) < 1e-9)
        return false;
    double w[3] = {p[0] - o[0], p[1] - o[1], p[2] - o[2]};
    double t = dot3(w, n) / denom;
    if (t < 0)
        return false;
    for (int i = 0; i < 3; ++i)
        out[i] = o[i] + d[i] * t;
    return true;
}

void App::updateGizmoFrame()
{
    gizmo.visible = false;
    Node *node = selectedNode();
    if (!node || node->readOnly || showRender)
        return;
    if (animTime != 0.0 && selectionAnimated())
        return; // drawn elsewhere by the animation: the gizmo edits the rest pose (t = 0)
    Point3D pivot;
    if (node->kind == NodeKind::Light && node->type() == "point") {
        std::vector<double> v;
        if (!lineNumbers(node->head, v) || v.size() < 3)
            return;
        pivot = Point3D(v[0], v[1], v[2]);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                gizmo.axes[i][j] = i == j;
        gizmo.canRotateScale = false;
        gizmo.why = "une lumière ponctuelle n'a pas d'orientation";
    } else if (node->kind == NodeKind::Primitive || node->kind == NodeKind::Obj || node->kind == NodeKind::Group
        || node->kind == NodeKind::Include) {
        Point3D local;
        if (!nodePivot(*node, local))
            return;
        Matrix4 m = parentMatrix(doc, *selected) * nodeMatrix(*node);
        pivot = m.transformPoint(local);
        Matrix4 r;
        Vector3D s;
        gizmo.why.clear();
        gizmo.canRotateScale = getRotationScale(doc, *selected, r, s, gizmo.why);
        for (int axis = 0; axis < 3; ++axis) {
            double len = 0;
            for (int k = 0; k < 3; ++k) {
                double value = gizmo.mode == Gizmo::Scale ? m.m[k][axis] : (k == axis ? 1.0 : 0.0);
                gizmo.axes[axis][k] = value;
                len += value * value;
            }
            len = std::sqrt(len);
            for (int k = 0; k < 3; ++k)
                gizmo.axes[axis][k] = len > 1e-12 ? gizmo.axes[axis][k] / len : (k == axis);
        }
    } else {
        return;
    }
    gizmo.pivot[0] = pivot.x;
    gizmo.pivot[1] = pivot.y;
    gizmo.pivot[2] = pivot.z;
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    double d[3] = {pivot.x - eye[0], pivot.y - eye[1], pivot.z - eye[2]};
    gizmo.length = std::sqrt(dot3(d, d)) * 0.16;
    ImVec2 dummy;
    gizmo.visible = toScreen(gizmo.pivot, dummy);
}

// Screen points of the gizmo handles; returns false if not drawable.
void App::ringPoints(int axis, std::vector<ImVec2> &pts) const
{
    double u[3], w[3];
    const double *a = gizmo.axes[axis];
    double ref[3] = {std::abs(a[1]) < 0.9 ? 0.0 : 1.0, std::abs(a[1]) < 0.9 ? 1.0 : 0.0, 0.0};
    u[0] = a[1] * ref[2] - a[2] * ref[1];
    u[1] = a[2] * ref[0] - a[0] * ref[2];
    u[2] = a[0] * ref[1] - a[1] * ref[0];
    double ul = std::sqrt(dot3(u, u));
    for (double &x : u)
        x /= ul;
    w[0] = a[1] * u[2] - a[2] * u[1];
    w[1] = a[2] * u[0] - a[0] * u[2];
    w[2] = a[0] * u[1] - a[1] * u[0];
    pts.clear();
    for (int i = 0; i <= 64; ++i) {
        double t = 2 * PI * i / 64;
        double p[3];
        for (int k = 0; k < 3; ++k)
            p[k] = gizmo.pivot[k] + (u[k] * std::cos(t) + w[k] * std::sin(t)) * gizmo.length;
        ImVec2 s;
        if (toScreen(p, s))
            pts.push_back(s);
    }
}

int App::gizmoHover(const ImVec2 &m) const
{
    ImVec2 c;
    if (!toScreen(gizmo.pivot, c))
        return -1;
    if (gizmo.mode != Gizmo::Rotate && std::abs(m.x - c.x) < 9 && std::abs(m.y - c.y) < 9)
        return 3;
    if (gizmo.mode != Gizmo::Move && !gizmo.canRotateScale)
        return -1;
    int best = -1;
    float bestDist = 8.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (gizmo.mode == Gizmo::Rotate) {
            std::vector<ImVec2> pts;
            ringPoints(axis, pts);
            for (std::size_t i = 1; i < pts.size(); ++i) {
                float d = segmentDistance(m, pts[i - 1], pts[i]);
                if (d < bestDist) {
                    bestDist = d;
                    best = axis;
                }
            }
        } else {
            double end[3];
            for (int k = 0; k < 3; ++k)
                end[k] = gizmo.pivot[k] + gizmo.axes[axis][k] * gizmo.length;
            ImVec2 e;
            if (!toScreen(end, e))
                continue;
            float d = segmentDistance(m, c, e);
            if (d < bestDist) {
                bestDist = d;
                best = axis;
            }
        }
    }
    return best;
}

void App::drawGizmo()
{
    if (!gizmo.visible)
        return;
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2(vx, vy), ImVec2(vx + vw, vy + vh), true);
    ImVec2 c;
    toScreen(gizmo.pivot, c);
    const ImU32 colors[3] = {IM_COL32(230, 70, 70, 255), IM_COL32(90, 200, 90, 255), IM_COL32(80, 130, 240, 255)};
    const ImU32 highlight = IM_COL32(255, 220, 60, 255);
    int hot = gizmo.active >= 0 ? gizmo.active : gizmo.hover;
    bool axesEnabled = gizmo.mode == Gizmo::Move || gizmo.canRotateScale;
    for (int axis = 0; axis < 3 && axesEnabled; ++axis) {
        ImU32 col = hot == axis ? highlight : colors[axis];
        if (gizmo.mode == Gizmo::Rotate) {
            std::vector<ImVec2> pts;
            ringPoints(axis, pts);
            if (pts.size() > 1)
                dl->AddPolyline(pts.data(), int(pts.size()), col, 0, hot == axis ? 3.5f : 2.0f);
            continue;
        }
        double end[3];
        for (int k = 0; k < 3; ++k)
            end[k] = gizmo.pivot[k] + gizmo.axes[axis][k] * gizmo.length;
        ImVec2 e;
        if (!toScreen(end, e))
            continue;
        dl->AddLine(c, e, col, hot == axis ? 3.5f : 2.5f);
        if (gizmo.mode == Gizmo::Move) {
            ImVec2 dir(e.x - c.x, e.y - c.y);
            float l = std::sqrt(dir.x * dir.x + dir.y * dir.y);
            if (l > 1) {
                dir.x /= l;
                dir.y /= l;
                ImVec2 n(-dir.y, dir.x);
                dl->AddTriangleFilled(ImVec2(e.x + dir.x * 12, e.y + dir.y * 12), ImVec2(e.x + n.x * 6, e.y + n.y * 6),
                    ImVec2(e.x - n.x * 6, e.y - n.y * 6), col);
            }
        } else {
            dl->AddRectFilled(ImVec2(e.x - 6, e.y - 6), ImVec2(e.x + 6, e.y + 6), col);
        }
    }
    if (gizmo.mode != Gizmo::Rotate && (gizmo.mode == Gizmo::Move || gizmo.canRotateScale))
        dl->AddRect(ImVec2(c.x - 7, c.y - 7), ImVec2(c.x + 7, c.y + 7), hot == 3 ? highlight : IM_COL32(240, 240, 240, 230), 0, 0, 2.0f);
    dl->PopClipRect();
}

void App::beginGizmoDrag(const ImVec2 &m)
{
    gizmo.active = gizmo.hover;
    gizmo.startDoc = doc;
    // The drag is measured against the frame at the start: the live pivot moves with the
    // object, and measuring against it made the object jump back every other frame.
    for (int i = 0; i < 3; ++i) {
        gizmo.startPivot[i] = gizmo.pivot[i];
        for (int k = 0; k < 3; ++k)
            gizmo.startAxes[i][k] = gizmo.axes[i][k];
    }
    gizmo.path = *selected;
    if (gizmo.canRotateScale) {
        std::string why;
        getRotationScale(doc, *selected, gizmo.startRotation, gizmo.startScale, why);
    }
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    if (gizmo.mode == Gizmo::Move) {
        if (gizmo.active == 3)
            planeHit(gizmo.startPivot, f, m, gizmo.startPoint);
        else
            gizmo.startParam = closestOnAxis(gizmo.startPivot, gizmo.startAxes[gizmo.active], m);
    } else if (gizmo.mode == Gizmo::Rotate) {
        planeHit(gizmo.startPivot, gizmo.startAxes[gizmo.active], m, gizmo.startPoint);
    } else {
        if (gizmo.active == 3) {
            ImVec2 c;
            toScreen(gizmo.startPivot, c);
            gizmo.startMouseDistance = std::max(4.0f, std::sqrt((m.x - c.x) * (m.x - c.x) + (m.y - c.y) * (m.y - c.y)));
        } else {
            gizmo.startParam = closestOnAxis(gizmo.startPivot, gizmo.startAxes[gizmo.active], m);
        }
    }
}

// Applied to a copy of the document taken at the start of the drag (no drift).
void App::updateGizmoDrag(const ImVec2 &m, bool snap)
{
    doc = gizmo.startDoc;
    int a = gizmo.active;
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    if (gizmo.mode == Gizmo::Move) {
        Vector3D delta;
        if (a == 3) {
            double p[3];
            if (!planeHit(gizmo.startPivot, f, m, p))
                return;
            delta = Vector3D(p[0] - gizmo.startPoint[0], p[1] - gizmo.startPoint[1], p[2] - gizmo.startPoint[2]);
        } else {
            double s = closestOnAxis(gizmo.startPivot, gizmo.startAxes[a], m) - gizmo.startParam;
            if (snap)
                s = std::round(s * 10.0) / 10.0;
            delta = Vector3D(gizmo.startAxes[a][0] * s, gizmo.startAxes[a][1] * s, gizmo.startAxes[a][2] * s);
        }
        translateNode(doc, gizmo.path, delta);
    } else if (gizmo.mode == Gizmo::Rotate) {
        double p[3];
        if (!planeHit(gizmo.startPivot, gizmo.startAxes[a], m, p))
            return;
        double v0[3], v1[3];
        for (int k = 0; k < 3; ++k) {
            v0[k] = gizmo.startPoint[k] - gizmo.startPivot[k];
            v1[k] = p[k] - gizmo.startPivot[k];
        }
        double c[3] = {v0[1] * v1[2] - v0[2] * v1[1], v0[2] * v1[0] - v0[0] * v1[2], v0[0] * v1[1] - v0[1] * v1[0]};
        double angle = std::atan2(dot3(gizmo.startAxes[a], c), dot3(v0, v1));
        if (snap)
            angle = std::round(angle / (PI / 12)) * (PI / 12);
        Matrix4 world = axisRotation(Vector3D(gizmo.startAxes[a][0], gizmo.startAxes[a][1], gizmo.startAxes[a][2]), angle);
        // World rotation expressed in the parent's space (parent = rotation x uniform scale)
        Matrix4 parent = linearOnly(parentMatrix(doc, gizmo.path));
        Matrix4 local = parent.inverseAffine() * world * parent;
        if (Node *n = findNode(doc, gizmo.path))
            setRotationScale(*n, local * gizmo.startRotation, gizmo.startScale);
    } else {
        Vector3D s = gizmo.startScale;
        if (a == 3) {
            ImVec2 c;
            toScreen(gizmo.startPivot, c);
            double factor = std::sqrt((m.x - c.x) * (m.x - c.x) + (m.y - c.y) * (m.y - c.y)) / gizmo.startMouseDistance;
            if (snap)
                factor = std::max(0.1, std::round(factor * 10.0) / 10.0);
            factor = std::max(0.01, factor);
            s = s * factor;
        } else {
            double current = closestOnAxis(gizmo.startPivot, gizmo.startAxes[a], m);
            double factor = std::abs(gizmo.startParam) > 1e-6 ? current / gizmo.startParam : 1.0;
            if (snap)
                factor = std::round(factor * 10.0) / 10.0;
            if (std::abs(factor) < 0.01)
                factor = factor < 0 ? -0.01 : 0.01;
            (a == 0 ? s.x : a == 1 ? s.y : s.z) *= factor;
        }
        if (Node *n = findNode(doc, gizmo.path))
            setRotationScale(*n, gizmo.startRotation, s);
    }
    rebuild();
}

void App::endGizmoDrag()
{
    if (gizmo.startDoc.serialize() != doc.serialize()) {
        undoStack.push_back(gizmo.startDoc);
        redoStack.clear();
        edited();
    }
    gizmo.active = -1;
}

void App::frameSelection()
{
    RayTracer::AABB box;
    for (const DrawItem &it : view.items)
        if (selected && isPrefix(*selected, it.path) && !it.unbounded)
            box.expand(it.bounds);
    camera.frame(selected && box.min.x <= box.max.x ? box : view.bounds);
}

} // namespace Editor
