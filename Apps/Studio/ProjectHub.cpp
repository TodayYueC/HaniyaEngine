#include "ProjectHub.hpp"
#include "Ui.hpp"
#include <raylib.h>
#include <algorithm>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define Rectangle WinRectangle
#define CloseWindow WinCloseWindow
#define ShowCursor WinShowCursor
#include <windows.h>
#include <commdlg.h>
#undef Rectangle
#undef CloseWindow
#undef ShowCursor
#endif

namespace haniya::studio {
namespace {
namespace fs = std::filesystem;
using ui::words;

std::string utf8(const fs::path& path) {
    const auto bytes = path.u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

fs::path pathOf(const char* text) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(text)));
}

fs::path resolve(const projects::Project& project, const fs::path& scene) {
    return fs::absolute(project.root / scene).lexically_normal();
}

void caption(const char* label) {
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::muted), "%s", label);
}

bool primary(const char* label) {
    ImGui::PushStyleColor(ImGuiCol_Button, ui::selected);
    const bool clicked = ImGui::Button(label, {144, 34});
    ImGui::PopStyleColor();
    return clicked;
}

bool row(const std::string& title, const std::string& detail, bool active) {
    const auto p = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float line = ImGui::GetTextLineHeight();
    const float height = 12 + line * (detail.empty() ? 1 : 2);
    const bool clicked = ImGui::Selectable("##row", active, 0, {width, height});
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(p, {p.x + width - 6, p.y + height}, true);
    draw->AddText({p.x + 8, p.y + 6}, ui::text, title.c_str());
    draw->AddText({p.x + 8, p.y + 6 + line}, active ? ui::text : ui::muted, detail.c_str());
    draw->PopClipRect();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", (detail.empty() ? title : title + "\n" + detail).c_str());
    return clicked;
}

#ifdef _WIN32
fs::path browse() {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFilter = L"HaniyaEngine (project.haniya)\0project.haniya\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&dialog)) return file;
    if (CommDlgExtendedError()) throw std::runtime_error(words("无法打开文件选择器", "File dialog failed"));
    return {};
}
#endif
}

ProjectHub::ProjectHub(const fs::path& examples) : examples_(examples) {
    try {
        auto root = utf8(projects::defaultRoot());
        if (root.size() >= sizeof(parent_)) throw std::runtime_error("Project path too long");
        std::copy(root.begin(), root.end(), parent_);
        recent_ = projects::recent();
        if (!recent_.empty()) select(recent_.front());
    } catch (const std::exception& e) { error_ = e.what(); }
}

void ProjectHub::select(const fs::path& path) {
    project_ = projects::open(path);
    selected_ = project_->entry;
    page_ = Page::Scenes;
    adding_ = false;
    scene_[0] = '\0';
    error_.clear();
}

fs::path ProjectHub::draw() {
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::field);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20, 20});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, 8});
    ImGui::Begin("##ProjectHub", nullptr, ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    fs::path result;
    try {
        if (IsFileDropped()) {
            auto files = LoadDroppedFiles();
            std::string first = files.count ? files.paths[0] : "";
            UnloadDroppedFiles(files);
            if (!first.empty()) select(pathOf(first.c_str()));
        }
    } catch (const std::exception& e) { error_ = e.what(); }

    const auto space = ImGui::GetContentRegionAvail();
    const float width = std::min(900.f, space.x);
    const float height = std::min(530.f, std::max(180.f, space.y - 48));
    const float left = ImGui::GetCursorPosX() + (space.x - width) / 2;
    ImGui::SetCursorPos({left, ImGui::GetCursorPosY() + std::max(0.f, (space.y - height - 48) / 2)});
    ImGui::BeginChild("navigation", {width * .32f, height});
    if (ImGui::Button(words("新建项目", "New project"), {-1, 34})) {
        page_ = Page::Create;
        error_.clear();
    }
    if (ImGui::Button(words("打开项目", "Open project"), {-1, 34})) {
        page_ = Page::Open;
        error_.clear();
#ifdef _WIN32
        try {
            const auto file = browse();
            if (!file.empty()) select(file);
        } catch (const std::exception& e) { error_ = e.what(); }
#endif
    }
    ImGui::Spacing();
    caption(words("最近项目", "Recent projects"));
    if (recent_.empty()) caption(words("暂无记录", "No recent projects"));
    for (const auto& root : recent_) {
        ImGui::PushID(&root);
        if (row(utf8(root.filename()), utf8(root.parent_path()),
                page_ == Page::Scenes && project_->root == root)) {
            try { select(root); }
            catch (const std::exception& e) { error_ = e.what(); }
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::SameLine(0, 24);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::base);
    ImGui::BeginChild("details", {width * .68f - 24, height}, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushItemWidth(-1);
    try { result = content(); }
    catch (const std::exception& e) { error_ = e.what(); }
    ImGui::PopItemWidth();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (!error_.empty()) {
        ImGui::SetCursorPosX(left);
        ImGui::PushStyleColor(ImGuiCol_Text, ui::red);
        ImGui::TextWrapped("%s: %s", words("操作失败", "Error"), error_.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return result;
}

fs::path ProjectHub::content() {
    if (page_ == Page::Open) {
        ImGui::TextWrapped("%s", words("将 project.haniya 拖入窗口，或输入项目目录",
            "Drop project.haniya here or enter a project folder"));
        const bool enter = ImGui::InputText("##manifest", manifest_, sizeof(manifest_), ImGuiInputTextFlags_EnterReturnsTrue);
        if ((primary(words("查看场景", "View scenes")) || enter) && manifest_[0])
            select(pathOf(manifest_));
        return {};
    }
    if (page_ == Page::Create) {
        ImGui::TextUnformatted(words("新建项目", "New project"));
        ImGui::Separator();
        caption(words("项目名称", "Project name"));
        ImGui::InputText("##name", name_, sizeof(name_));
        caption(words("父目录", "Parent folder"));
        ImGui::InputText("##parent", parent_, sizeof(parent_));
        ImGui::Spacing();
        caption(words("选择起点  ·  示例将创建独立副本", "Start from a blank scene or a copy of an example"));
        constexpr const char* types[] = {"2d", "3d", "Orchard", "Valley", "Glide", "Switchback"};
        const char* labels[] = {words("空白 2D", "Blank 2D"), words("空白 3D", "Blank 3D"),
            "Orchard", "Valley", "Glide", "Switchback"};
        const float cell=(ImGui::GetContentRegionAvail().x-8)*.5f;
        for (int i=0;i<6;++i) {
            if (i%2) ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button,i==source_ ? ImGui::GetColorU32(ImGuiCol_HeaderActive) : ui::field);
            if (ImGui::Button(labels[i],{cell,48})) source_=i;
            ImGui::PopStyleColor();
        }
        ImGui::Spacing();
        ImGui::Separator();
        caption(words("创建位置", "Project location"));
        ImGui::TextWrapped("%s",utf8(pathOf(parent_)/pathOf(name_)).c_str());
        ImGui::Spacing();
        if (primary(words("创建并打开", "Create & open"))) {
            const auto leaf = pathOf(name_);
            if (!parent_[0] || leaf.empty() || leaf != leaf.filename() || leaf == "." || leaf == "..")
                throw std::runtime_error(words("请输入有效的名称和父目录", "Enter a valid name and folder"));
            project_ = projects::create(fs::absolute(pathOf(parent_) / leaf), name_, types[source_], examples_);
            selected_ = project_->entry;
            page_ = Page::Scenes;
            adding_ = false;
            projects::remember(*project_);
            return resolve(*project_, selected_);
        }
        return {};
    }

    auto& project = *project_;
    ImGui::TextWrapped("%s", project.name.c_str());
    ImGui::Separator();
    if (ImGui::Button(adding_ ? words("取消", "Cancel") : words("添加场景", "Add scene"))) {
        adding_ = !adding_;
        error_.clear();
    }
    if (adding_) {
        ImGui::InputTextWithHint("##scene", words("场景名称", "Scene name"), scene_, sizeof(scene_));
        ImGui::RadioButton("2D", &dimension_, 0);
        ImGui::SameLine();
        ImGui::RadioButton("3D", &dimension_, 1);
        ImGui::SameLine();
        if (ImGui::Button(words("添加", "Add"))) {
            auto updated = projects::addScene(project, scene_, dimension_ ? "3d" : "2d");
            for (const auto& path : updated.scenes)
                if (std::find(project.scenes.begin(), project.scenes.end(), path) == project.scenes.end())
                    selected_ = path;
            project = std::move(updated);
            adding_ = false;
            scene_[0] = '\0';
            error_.clear();
        }
    }
    const auto entry = resolve(project, project.entry);
    ImGui::BeginChild("scenes", {0, std::max(90.f, ImGui::GetContentRegionAvail().y - 48)});
    for (const auto& scene : project.scenes) {
        ImGui::PushID(&scene);
        const auto label = utf8(scene.lexically_relative(project.root).empty() ? scene : scene.lexically_relative(project.root));
        if (row(label, resolve(project, scene) == entry ? words("入口场景", "Entry scene") : "", scene == selected_))
            selected_ = scene;
        ImGui::PopID();
    }
    ImGui::EndChild();
    const auto target = resolve(project, selected_);
    if (primary(words("打开场景", "Open scene"))) {
        if (!fs::is_regular_file(target)) throw std::runtime_error(words("场景不存在", "Scene not found"));
        projects::remember(project);
        return target;
    }
    if (target != entry) {
        ImGui::SameLine();
        if (ImGui::Button(words("设为入口", "Set as entry"), {0, 34})) {
            project = projects::setEntry(project, selected_);
            error_.clear();
        }
    }
    return {};
}
}
