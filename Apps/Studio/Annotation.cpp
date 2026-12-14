#include "Annotation.hpp"
#include "Panels.hpp"
#include "Apps/Window.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace haniya::studio {
namespace {
namespace ig = ImGui;
using ui::words;
constexpr ImU32 apricot = IM_COL32(255,191,136,255);
constexpr ImU32 ink = IM_COL32(25,26,30,255);
constexpr std::size_t maxPoints = 1024;

bool hasText(std::string_view text) {
    while (!text.empty()) {
        const auto first = text.find_first_not_of(" \t\r\n\f\v");
        if (first == text.npos) return false;
        text.remove_prefix(first);
        // Other Unicode White_Space characters, including the IME full-width space.
        if (text.starts_with("\xc2\x85") || text.starts_with("\xc2\xa0")) {
            text.remove_prefix(2);
            continue;
        }
        if (text.size()<3) return true;
        const auto ch = text.substr(0,3);
        if (ch != "\xe1\x9a\x80" && !(ch >= "\xe2\x80\x80" && ch <= "\xe2\x80\x8a") &&
            ch != "\xe2\x80\xa8" && ch != "\xe2\x80\xa9" && ch != "\xe2\x80\xaf" &&
            ch != "\xe2\x81\x9f" && ch != "\xe3\x80\x80") return true;
        text.remove_prefix(3);
    }
    return false;
}
}

void Annotation::begin() {
    if (active_) return;
    active_ = focus_ = true;
}

void Annotation::draft(const nlohmann::json& request) {
    const auto text = request.at("text").get<std::string>();
    if (text.size()>=sizeof note_) throw std::invalid_argument("feedback text too long");
    const auto polygon = request.value("polygon",nlohmann::json::array());
    if (!polygon.is_array() || polygon.size()>maxPoints || (!polygon.empty() && polygon.size()<3))
        throw std::invalid_argument("invalid annotation polygon");
    std::vector<ImVec2> points;
    for (const auto& p : polygon) {
        if (!p.is_array() || p.size()!=2) throw std::invalid_argument("expected [x,y]");
        const auto x=p[0].get<float>(),y=p[1].get<float>();
        if (!(x>=0 && x<=width && y>=0 && y<=height)) throw std::invalid_argument("point outside viewport");
        points.push_back({x,y});
    }
    cancel();
    points_=std::move(points);
    std::copy(text.begin(),text.end(),note_);
    note_[text.size()]=0;
    active_=true;
}

void Annotation::cancel() {
    active_ = drawing_ = focus_ = false;
    points_.clear();
    note_[0] = '\0';
}

void Annotation::sent() { cancel(); }

void Annotation::lasso(const ViewArea& view) {
    const auto p = view.origin, size = view.size;
    if (size.x <= 0 || size.y <= 0) {
        if (drawing_) points_.clear();
        drawing_ = false;
        return;
    }
    ig::SetCursorScreenPos(p);
    ig::InvisibleButton("##lasso",size);
    if (ig::IsItemActivated() && ig::IsMouseClicked(ImGuiMouseButton_Left)) {
        drawing_ = true;
        focus_ = false;
        points_.clear();
    }
    if (ig::IsItemHovered() || drawing_) ig::SetMouseCursor(ImGuiMouseCursor_Hand);
    const auto mouse = ig::GetIO().MousePos;
    if (drawing_ && ig::IsMousePosValid(&mouse)) {
        const auto pixel = view.pixel(mouse);
        const ImVec2 next{std::clamp(std::round(pixel.x),0.f,float(width)),
                          std::clamp(std::round(pixel.y),0.f,float(height))};
        if (points_.empty() || next.x != points_.back().x || next.y != points_.back().y) {
            // Decimate the whole path instead of truncating the end of a long stroke.
            if (points_.size() == maxPoints) {
                for (std::size_t i=1;i<maxPoints/2;++i) points_[i] = points_[2*i];
                points_.resize(maxPoints/2);
            }
            points_.push_back(next);
        }
    }
    if (drawing_ && !ig::IsMouseDown(ImGuiMouseButton_Left)) {
        drawing_ = false;
        focus_ = true;
        if (points_.size()>1 && points_.front().x == points_.back().x &&
            points_.front().y == points_.back().y) points_.pop_back();
        if (points_.size()<3) points_.clear();
    }
    if (points_.size()<2) return;

    std::array<ImVec2,maxPoints> screen;
    for (std::size_t i=0;i<points_.size();++i)
        screen[i] = {p.x+points_[i].x*size.x/width,p.y+points_[i].y*size.y/height};
    auto* d = ig::GetWindowDrawList();
    d->PushClipRect(p,{p.x+size.x,p.y+size.y},true);
    const auto flags = drawing_ ? ImDrawFlags_None : ImDrawFlags_Closed;
    d->AddPolyline(screen.data(),int(points_.size()),ink,flags,3.5f);
    d->AddPolyline(screen.data(),int(points_.size()),apricot,flags,1.5f);
    d->PopClipRect();
}

Action Annotation::draw(const ViewArea& view, const Session& s) {
    if (!active_) return {};
    if (ig::IsKeyPressed(ImGuiKey_Escape,false)) {
        cancel();
        return {};
    }
    ig::PushID(this);
    lasso(view);

    const auto [w,h] = ig::GetIO().DisplaySize;
    const float left = std::max(0.f,std::floor((w-1000)*.5f));
    const float right = w-left;
    const float top = h-62;
    auto* d = ig::GetWindowDrawList();
    d->AddRectFilled({0,top},{w,h},ink);
    const bool compact = w<760;
    if (!compact) {
        const auto scope = points_.empty()
            ? (s.selection() ? words("当前选择","Selection") : words("全图","Full image"))
            : words("圈选区域","Lasso");
        if (connected) {
            ig::SetCursorScreenPos({left+12,top+5});
            ig::Checkbox(words("复杂意见自动交给 Codex","Send complex edits to Codex"),&allowCodex);
        } else {
            const auto hint = std::string(scope) + words("  ·  本机快改","  /  Quick edit");
            d->AddText({left+12,top+9},apricot,hint.c_str());
        }
        const char* help = connected && allowCodex ?
            words("会发送意见、截图和场景内容","Shares the note, images and scene") :
            words("支持改色、放大、缩小；其他进入待办","Color or size locally; others queued");
        d->AddText({left+12,top+34},ui::muted,help);
    }

    ig::PushStyleVar(ImGuiStyleVar_FrameRounding,5);
    ig::PushStyleVar(ImGuiStyleVar_FramePadding,{7,5});
    ig::PushStyleColor(ImGuiCol_FrameBg,ui::raised);
    ig::PushStyleColor(ImGuiCol_Text,ui::text);
    ig::PushStyleColor(ImGuiCol_Button,ui::raised);
    ig::PushStyleColor(ImGuiCol_ButtonHovered,ui::hovered);
    ig::PushStyleColor(ImGuiCol_ButtonActive,ui::field);
    const float x = left+(compact ? 8.f : 312.f);
    const float inputWidth = std::max(1.f,right-240-x);
    ig::SetCursorScreenPos({x,top+7});
    if (focus_) {
        ig::SetKeyboardFocusHere();
        focus_ = false;
    }
    const bool enter = ig::InputTextMultiline("##opinion",note_,sizeof note_,{inputWidth,48},
                                              ImGuiInputTextFlags_EnterReturnsTrue);
    if (!note_[0] && !ig::IsItemActive())
        d->AddText({x+8,top+13},ui::muted,words("例如：改成蓝色","Example: blue"));
    if (ig::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ig::SetTooltip("%s",words("Enter 换行，Ctrl+Enter 提交，Esc 取消",
                                "Enter: new line   Ctrl+Enter: submit   Esc: cancel"));

    ig::SetCursorScreenPos({right-232,top+14});
    ig::BeginDisabled(points_.empty() || drawing_);
    if (ig::Button(words("清圈","Clear"),{62,34})) {
        points_.clear();
        focus_ = true;
    }
    ig::EndDisabled();
    ig::SetCursorScreenPos({right-164,top+14});
    const bool close = ig::Button(words("取消","Cancel"),{66,34});
    ig::SetCursorScreenPos({right-92,top+14});
    ig::PushStyleColor(ImGuiCol_Button,apricot);
    ig::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(255,209,165,255));
    ig::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(232,160,105,255));
    ig::PushStyleColor(ImGuiCol_Text,ink);
    const bool ready = !drawing_ && hasText(note_) && !busy;
    ig::BeginDisabled(!ready);
    const bool submit = ig::Button(busy ? words("处理中","Working") : words("提交意见","Submit"),{82,34});
    ig::EndDisabled();
    ig::PopStyleColor(9);
    ig::PopStyleVar(2);
    ig::PopID();

    if (close) cancel();
    else if (ready && (submit || enter)) {
        auto polygon = nlohmann::json::array();
        for (const auto point : points_) polygon.push_back({int(point.x),int(point.y)});
        return {Op::SubmitNote,note_,{{"polygon",polygon}}};
    }
    return {};
}
}
