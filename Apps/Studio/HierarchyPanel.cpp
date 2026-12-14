#include "Panels.hpp"
#include <algorithm>
#include <cctype>

namespace haniya::studio {
namespace {
using ui::Icon;
bool matches(const std::string& text, std::string_view query) {
    return std::search(text.begin(),text.end(),query.begin(),query.end(),
        [](unsigned char a,unsigned char b){ return std::tolower(a) == std::tolower(b); }) != text.end();
}
}

void Panels::objectMenu(const Entity* e) {
    if (e) {
        if (ImGui::MenuItem("Focus selection","F",false,!e->flat())) issue({Op::SelectFocus,e->id});
        if (ImGui::MenuItem("Select parent","P",false,!e->parent.empty())) issue({Op::Parent,e->id});
        if (ImGui::MenuItem("Detach","U",false,!e->parent.empty())) issue({Op::Detach,e->id});
        ImGui::Separator();
        if (ImGui::MenuItem("Copy ID")) ImGui::SetClipboardText(e->id.c_str());
        if (ImGui::MenuItem("Duplicate","Ctrl+D")) issue({Op::Clone,e->id});
        if (ImGui::MenuItem("Delete","Del")) issue({Op::Delete,e->id});
        ImGui::Separator();
    }
    if (ImGui::BeginMenu("Create")) { createMenu(); ImGui::EndMenu(); }
}

void Panels::hierarchy(const Session& s) {
    ImGui::BeginDisabled(playing_);
    ImGui::SetNextItemWidth(std::max(40.f,ImGui::GetContentRegionAvail().x-34));
    if (ImGui::InputTextWithHint("##find","Search hierarchy",search_,sizeof search_,ImGuiInputTextFlags_EscapeClearsAll))
        treeVersion_.reset();
    ImGui::SameLine();
    if (ui::tool(Icon::Add,"Create object")) ImGui::OpenPopup("##add");
    if (ImGui::BeginPopup("##add")) { createMenu(); ImGui::EndPopup(); }
    const bool changed = previous_ != s.selected();
    previous_ = s.selected();
    if (ImGui::BeginChild("##entities",{0,0})) {
        const auto& rows = s.rows();
        const auto& entities = s.scene().entities;
        // Reveal parents when selection comes from the viewport or inspector.
        if (changed && !folded_.empty()) {
            std::size_t parentDepth = 0;
            for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
                const auto& id = entities[it->index].id;
                if (id == s.selected()) parentDepth = it->depth;
                else if (it->depth < parentDepth) {
                    folded_.erase(id);
                    parentDepth = it->depth;
                }
            }
        }
        auto drop = [&](const std::string& parent) {
            if (playing_ || !ImGui::BeginDragDropTarget()) return;
            if (auto* p = ImGui::AcceptDragDropPayload("HANIYA_NODE")) {
                std::string child(static_cast<const char*>(p->Data),p->DataSize);
                if (child != parent) issue({Op::Reparent,child,{{"parent",parent}}});
            }
            ImGui::EndDragDropTarget();
        };
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
        const auto root = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##root",false,0,{0,25})) { folded_.clear(); treeVersion_.reset(); }
        drop("");
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddText({root.x+5,root.y+3},ui::text,name_.c_str());
        const auto total = std::to_string(entities.size());
        dl->AddText({root.x+ImGui::GetContentRegionAvail().x-ImGui::CalcTextSize(total.c_str()).x-6,root.y+3},ui::muted,total.c_str());
        if (ImGui::BeginPopupContextItem("##rootMenu")) {
            if (ImGui::MenuItem("Expand all")) { folded_.clear(); treeVersion_.reset(); }
            if (ImGui::MenuItem("Collapse all")) {
                treeVersion_.reset();
                for (const auto& item : entities) if (!item.parent.empty()) folded_.insert(item.parent);
            }
            ImGui::EndPopup();
        }
        auto& indices = visibleRows_;
        const bool filtered = *search_ || !folded_.empty();
        int reveal = -1;
        if ((filtered && treeVersion_ != s.serial()) || changed) {
            treeVersion_ = s.serial();
            indices.clear();
            std::size_t skip = SIZE_MAX;
            for (int i = 0; i < int(rows.size()); ++i) {
                const auto& row = rows[i];
                const auto& e = entities[row.index];
                if (*search_) {
                    if (!matches(e.id,search_) && !matches(e.kind,search_)) continue;
                } else {
                    if (row.depth > skip) continue;
                    skip = folded_.contains(e.id) ? row.depth : SIZE_MAX;
                }
                if (e.id == s.selected()) reveal = filtered ? int(indices.size()) : i;
                if (filtered) indices.push_back(i);
            }
        }
        ImGuiListClipper clip;
        clip.Begin(filtered ? int(indices.size()) : int(rows.size()),ui::row);
        if (changed && reveal >= 0) clip.IncludeItemByIndex(reveal);
        while (clip.Step()) for (int n = clip.DisplayStart; n < clip.DisplayEnd; ++n) {
            const auto i = std::size_t(filtered ? indices[n] : n);
            const auto& row = rows[i];
            const auto& e = entities[row.index];
            const auto p = ImGui::GetCursorScreenPos();
            const bool active = e.id == s.selected();
            const bool branch = !*search_ && i+1 < rows.size() && rows[i+1].depth > row.depth;
            const float x = p.x + 4 + (*search_ ? 0 : float(std::min<std::size_t>(row.depth,12))*14);
            const bool arrow = branch && ImGui::GetMousePos().x < x+14;
            ImGui::PushID(int(row.index));
            ImGui::PushStyleColor(ImGuiCol_Header,ui::selected);
            const bool pressed = ImGui::Selectable("##item",active,ImGuiSelectableFlags_AllowDoubleClick,{0,ui::row});
            ImGui::PopStyleColor();
            if (pressed && arrow) {
                if (!folded_.erase(e.id)) folded_.insert(e.id);
                treeVersion_.reset();
            } else if (pressed && !ImGui::IsMouseDragging(0)) {
                if (ImGui::GetIO().KeyShift && s.selection()) issue({Op::Reparent,s.selected(),{{"parent",e.id}}});
                else issue({ImGui::IsMouseDoubleClicked(0) && !e.flat() ? Op::SelectFocus : Op::Select,e.id});
            }
            if (changed && active) ImGui::SetScrollHereY(.5f);
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("HANIYA_NODE",e.id.data(),e.id.size());
                ImGui::TextUnformatted(e.id.c_str());
                ImGui::EndDragDropSource();
            }
            drop(e.id);
            if (ImGui::BeginPopupContextItem("##context")) { objectMenu(&e); ImGui::EndPopup(); }
            if (branch) ui::chevron({x+4,p.y+11},!folded_.contains(e.id));
            const auto glyph = e.kind=="box" ? Icon::Box : e.kind=="sphere" ? Icon::Sphere :
                               e.kind=="rect" ? Icon::Rect : Icon::Disc;
            ui::icon(glyph,{x+21,p.y+11},e.flat() ? IM_COL32(173,157,222,255) : ui::blue);
            dl->AddText({x+35,p.y+3},active ? IM_COL32_WHITE : ui::text,e.id.c_str());
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s",e.id.c_str());
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        if (ImGui::BeginPopupContextWindow("##treeMenu",ImGuiPopupFlags_MouseButtonRight|ImGuiPopupFlags_NoOpenOverItems)) {
            createMenu(); ImGui::EndPopup();
        }
    }
    ImGui::EndChild();
    ImGui::EndDisabled();
}
}
