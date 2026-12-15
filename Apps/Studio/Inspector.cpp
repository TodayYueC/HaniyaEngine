#include "Inspector.hpp"
#include "Engine/Formats.hpp"
#include "Engine/Hierarchy.hpp"
#include <charconv>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace haniya::studio {
namespace {
namespace ig = ImGui;

bool section(const char* name) {
    ig::Spacing();
    return ui::fold(name);
}

void label(const char* name) {
    const float x = ig::GetCursorPosX();
    ig::AlignTextToFramePadding();
    ig::PushStyleColor(ImGuiCol_Text, ui::muted);
    ig::TextUnformatted(name);
    ig::PopStyleColor();
    ig::SameLine(x + 72);
}

// Draw user strings literally, including '%' and ImGui's label separators.
void value(const char* text, ImU32 color = ui::text, bool field = false) {
    const ImVec2 a = ig::GetCursorScreenPos();
    const float width = std::max(1.f, ig::GetContentRegionAvail().x);
    ig::Dummy({width, ig::GetFrameHeight()});
    const ImVec2 b = ig::GetItemRectMax();
    auto* draw = ig::GetWindowDrawList();
    if (field) draw->AddRectFilled(a, b, ui::field, ig::GetStyle().FrameRounding);
    const float pad = field ? 6.f : 0.f;
    draw->PushClipRect(a, b, true);
    draw->AddText({a.x + pad, a.y + ig::GetStyle().FramePadding.y}, color, text);
    draw->PopClipRect();
    if (ig::IsItemHovered() && ig::CalcTextSize(text).x + 2 * pad > width)
        ig::SetTooltip("%s", text);
}

void reference(const Entity& e, Action& result, bool playing) {
    const bool texture = e.kind == "rect";
    const auto& path = texture ? e.texture : e.model;
    label(texture ? "Texture" : "Model");
    value(path.empty() ? (texture ? "Drop an image" : "Drop a model") : path.c_str(),
          path.empty() ? ui::muted : ui::text, true);
    if (playing || !ig::BeginDragDropTarget()) return;
    const auto* p = ig::GetDragDropPayload();
    if (p && p->IsDataType("HANIYA_ASSET") && p->Data && p->DataSize > 1) {
        const auto* data = static_cast<const char*>(p->Data);
        const std::string_view name(data, p->DataSize - 1);
        if (!data[name.size()] && name.find('\0') == name.npos &&
            !(texture ? imageFormat(name) : modelFormat(name)).empty() && name != path &&
            ig::AcceptDragDropPayload("HANIYA_ASSET")) {
            result = {Op::Change, e.id, {{texture ? "texture" : "model", std::string(name)}}};
            if (texture) result.changes["animation"] = nullptr;
        }
    }
    ig::EndDragDropTarget();
}

void clip(const char* name, const Clip& c) {
    label(name);
    ig::Text("%u frames from %u  /  %u ticks", c.count, c.first, c.ticks);
}

struct Limits {
    bool inheritsMotion = false;
    bool mustStayStill = false;
    bool hasPlayer = false;
};

Limits limits(const Session& s, const Entity& e) {
    Limits out;
    // Session rows are in preorder. Track moving ancestors and constrained descendants.
    std::optional<std::size_t> moving, subtree;
    for (const auto& row : s.rows()) {
        const auto& item = s.scene().entities[row.index];
        if (moving && row.depth <= *moving) moving.reset();
        if (subtree && row.depth <= *subtree) subtree.reset();
        if (&item == &e) {
            out.inheritsMotion = moving.has_value();
            subtree = row.depth;
        } else {
            if (item.id == "player" && item.flat() == e.flat()) out.hasPlayer = true;
            if (subtree && (item.id == "player" || item.body != Body::None || item.trigger != Trigger::None))
                out.mustStayStill = true;
        }
        if (!moving && (item.id == "player" || item.velocity != Vec3{} ||
                        (!s.scene().script.empty() && item.body == Body::Kinematic)))
            moving = row.depth;
    }
    return out;
}

void physics(const Entity& e, const Limits& l, bool scripted, Action& result) {
    constexpr const char* bodies[]{"none", "static", "kinematic"};
    constexpr const char* triggers[]{"none", "collect", "finish", "hazard"};
    const int body = int(e.body), trigger = int(e.trigger);
    label("Body");
    ig::SetNextItemWidth(-1);
    if (ui::combo("##body", bodies[body])) {
        for (int i = 0; i < 3; ++i) {
            const bool locked = i && (l.inheritsMotion || (i == 1 && e.id == "player") ||
                                       (i == 2 && scripted && l.mustStayStill));
            ig::BeginDisabled(locked);
            if (ig::Selectable(bodies[i], body == i) && body != i) {
                result = {Op::Change, e.id, {{"body", bodies[i]}}};
                if (i && trigger) result.changes["trigger"] = "none";
                if (i == 1) result.changes["velocity"] = Vec3{};
            }
            ig::EndDisabled();
        }
        ig::EndCombo();
    }
    label("Trigger");
    ig::BeginDisabled(!l.hasPlayer || l.inheritsMotion);
    ig::SetNextItemWidth(-1);
    if (ui::combo("##trigger", triggers[trigger])) {
        for (int i = 0; i < 4; ++i) {
            if (ig::Selectable(triggers[i], trigger == i) && trigger != i) {
                result = {Op::Change, e.id, {{"trigger", triggers[i]}}};
                if (i) {
                    result.changes["body"] = "none";
                    result.changes["velocity"] = Vec3{};
                }
            }
        }
        ig::EndCombo();
    }
    ig::EndDisabled();
    if (ig::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ig::SetTooltip("%s", l.inheritsMotion ? "A moving parent prevents triggers." :
                       !l.hasPlayer ? "Requires a separate player in the same dimension." :
                       "Enabling a trigger clears body and velocity.");
}
}

Action Inspector::draw(const Session& s, bool playing) {
    preview_.reset();
    if (selection_ != s.selected() || playing_ != playing) {
        selection_ = s.selected();
        playing_ = playing;
        ++scope_; // Invalidate active text input and popups even for IDs containing ###.
        editing_ = 0;
    }
    const auto* selected = s.selection();
    if (!selected) {
        ig::TextDisabled("Select an entity to inspect.");
        return {};
    }
    const Entity& e = *selected;
    const auto index = std::size_t(selected-s.scene().entities.data());
    auto preview = [&](auto edit) {
        auto pending = s.scene();
        edit(pending.entities[index]);
        try { preview_ = worldSpace(std::move(pending)); }
        catch (const std::invalid_argument&) { preview_.reset(); }
    };
    Action result;
    ImGuiID active = 0;
    ig::PushID(this);
    ig::PushStyleVar(ImGuiStyleVar_FramePadding, {5, std::max(0.f, (22 - ig::GetFontSize()) * .5f)});
    ig::PushStyleVar(ImGuiStyleVar_ItemSpacing, {4, 4});
    label("Entity");
    value(e.id.c_str());
    label("Type");
    value((e.kind + (e.flat() ? "   /   2D" : "   /   3D")).c_str(), ui::accent);
    label("Parent");
    if (e.parent.empty()) value("Root", ui::muted);
    else {
        ig::BeginDisabled(playing);
        if (ig::Button("Select")) result = {Op::Parent};
        ig::SameLine();
        if (ig::Button("Detach")) result = {Op::Detach};
        ig::EndDisabled();
        ig::SameLine();
        value(e.parent.c_str());
    }

    // An earlier field may activate before the previous field reports deactivation.
    const float previousDraft = draft_;
    auto vector = [&](const char* title, const char* key, Vec3 v, float speed,
                      bool size = false, bool zOnly = false) {
        constexpr ImU32 colors[]{ui::red, ui::green, ui::blue};
        constexpr const char* axes[]{"X", "Y", "Z"};
        ig::PushID(key);
        label(title);
        const float width = (ig::GetContentRegionAvail().x - (zOnly ? 0 : 8)) / (zOnly ? 1 : 3);
        for (int i = zOnly ? 2 : 0; i < 3; ++i) {
            ig::PushID(i);
            if (i && !zOnly) ig::SameLine();
            ig::AlignTextToFramePadding();
            ig::PushStyleColor(ImGuiCol_Text, colors[i]);
            ig::TextUnformatted(axes[i]);
            ig::PopStyleColor();
            ig::SameLine(0, 3);
            ig::SetNextItemWidth(std::max(1.f, width - ig::GetItemRectSize().x - 3));
            const ImGuiID id = ig::GetID("##axis");
            float n = editing_ == id ? previousDraft : v[i];
            ig::DragFloat("##axis", &n, speed * (ig::GetIO().KeyShift ? .1f : 1.f),
                          size ? .001f : 0.f, size ? FLT_MAX : 0.f, "%.3f",
                          ImGuiSliderFlags_NoSpeedTweaks | (size ? ImGuiSliderFlags_AlwaysClamp : 0));
            if (ig::IsItemActive()) {
                active = id;
                draft_ = n;
                if (n != v[i] && std::isfinite(n)) preview([&](Entity& target) {
                    const std::string_view property(key);
                    auto& field = property == "position" ? target.position : property == "rotation" ?
                                  target.rotation : property == "size" ? target.size : target.velocity;
                    field[i] = n;
                });
            }
            bool commit = ig::IsItemDeactivatedAfterEdit() && !ig::IsKeyPressed(ImGuiKey_Escape);
            ig::SetItemTooltip("Ctrl+click: type   Shift: fine   Right-click: options");
            if (ig::BeginPopupContextItem("axisOptions")) {
                if (ig::MenuItem("Copy value")) ig::SetClipboardText(std::to_string(v[i]).c_str());
                if (ig::MenuItem("Paste value")) {
                    if (const auto* data = ig::GetClipboardText()) {
                        const std::string_view input(data);
                        const auto end = input.data()+input.size();
                        const auto parsed = std::from_chars(input.data(),end,n);
                        commit = parsed.ec == std::errc{} && parsed.ptr == end && (!size || n > 0);
                    }
                }
                if (ig::MenuItem("Reset value")) { n = size ? 1.f : 0.f; commit = true; }
                ig::EndPopup();
            }
            if (commit && std::isfinite(n) && n != v[i]) {
                v[i] = n;
                result = {Op::Change, e.id, {{key, v}}};
            }
            ig::PopID();
        }
        ig::PopID();
    };

    if (section("Transform")) {
        ig::PushID(scope_);
        ig::BeginDisabled(playing);
        vector("Position", "position", e.position, e.flat() ? 1.f : .05f);
        vector("Rotation", "rotation", e.rotation, .5f, false, e.flat());
        vector("Size", "size", e.size, e.flat() ? 1.f : .05f, true);
        ig::EndDisabled();
        ig::PopID();
    }
    if (section("Appearance")) {
        ig::PushID(scope_);
        ig::BeginDisabled(playing);
        label("Color");
        const auto rgb = std::strtoul(e.color.c_str() + 1, nullptr, 16);
        const ImGuiID tintId = ig::GetID("tint");
        if (editing_ != tintId) {
            for (int i = 0; i < 3; ++i)
                tint_[i] = float((rgb >> (16 - 8 * i)) & 255) / 255.f;
        }
        ig::SetNextItemWidth(-1);
        const bool changed = ig::ColorEdit3("tint", tint_, ImGuiColorEditFlags_DisplayHex |
            ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoOptions);
        if (ig::IsItemActive()) active = tintId;
        if (changed || editing_ == tintId) {
            const auto channel = [](float n) { return unsigned(std::clamp(n, 0.f, 1.f) * 255 + .5f); };
            char hex[8];
            std::snprintf(hex, sizeof hex, "#%02X%02X%02X",
                          channel(tint_[0]), channel(tint_[1]), channel(tint_[2]));
            if (std::strtoul(hex + 1, nullptr, 16) != rgb) {
                if (active == tintId) preview([&](Entity& target){ target.color = hex; });
                else if (!ig::IsKeyPressed(ImGuiKey_Escape)) result = {Op::Change, e.id, {{"color", hex}}};
            }
        }
        ig::EndDisabled();
        if (e.kind == "rect" || e.kind == "box") reference(e, result, playing);
        ig::PopID();
    }
    if (section("Physics")) {
        ig::PushID(scope_);
        ig::BeginDisabled(playing);
        const auto l = limits(s, e);
        physics(e, l, !s.scene().script.empty(), result);
        ig::BeginDisabled(e.body == Body::Static || e.trigger != Trigger::None || l.mustStayStill);
        vector("Velocity", "velocity", e.velocity, e.flat() ? 1.f : .05f);
        ig::EndDisabled();
        ig::EndDisabled();
        ig::PopID();
    }
    if (e.animation && section("Animation")) {
        const auto& sheet = *e.animation;
        label("Sheet");
        ig::Text("%u columns  /  %u rows", sheet.columns, sheet.rows);
        clip("Idle", sheet.idle);
        if (sheet.move) clip("Move", *sheet.move);
        label("Facing");
        value(sheet.faceMotion ? "Follow motion" : "Fixed");
    }
    if (ig::TreeNode("Source")) {
        const auto path = s.file().u8string();
        ig::TextWrapped("Scene: %s", reinterpret_cast<const char*>(path.c_str()));
        ig::TextWrapped("Object: %s", e.id.c_str());
        ig::TextWrapped("Revision: %llu%s", static_cast<unsigned long long>(s.scene().revision),
                        s.dirty() ? " (unsaved)" : "");
        if (!e.model.empty()) ig::TextWrapped("Model: %s", e.model.c_str());
        if (!e.texture.empty()) ig::TextWrapped("Texture: %s", e.texture.c_str());
        if (!s.scene().script.empty()) ig::TextWrapped("Scene script: %s", s.scene().script.c_str());
        ig::TreePop();
    }
    editing_ = active;
    ig::PopStyleVar(2);
    ig::PopID();
    return playing ? Action{} : result;
}
}
