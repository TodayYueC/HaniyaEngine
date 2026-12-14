#include "Layout.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>

namespace haniya::studio {
namespace fs = std::filesystem;

fs::path Layout::preferences() {
#ifdef _MSC_VER
    wchar_t* path = nullptr;
    std::size_t count = 0;
    if (_wdupenv_s(&path,&count,L"LOCALAPPDATA") == 0 && path) {
        const fs::path base(path);
        std::free(path);
        return base/"HaniyaEngine/layout-v1.json";
    }
#elif defined(_WIN32)
    if (const auto* base = _wgetenv(L"LOCALAPPDATA")) return fs::path(base)/"HaniyaEngine/layout-v1.json";
#else
    if (const auto* base = std::getenv("XDG_CONFIG_HOME")) return fs::path(base)/"HaniyaEngine/layout-v1.json";
    if (const auto* home = std::getenv("HOME")) return fs::path(home)/".config/HaniyaEngine/layout-v1.json";
#endif
    return {};
}

void Layout::store(const fs::path& file) const {
    if (file.empty()) return;
    size_t size{};
    const char* ini = ImGui::SaveIniSettingsToMemory(&size);
    fs::create_directories(file.parent_path());
    std::ofstream out(file,std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << nlohmann::json{{"professional",professional},{"visible",visible},{"ini",std::string(ini,size)}}.dump();
    out.close();
}

bool Layout::load(const fs::path& file) {
    if (file.empty()) return false;
    std::ifstream in(file,std::ios::binary);
    if (!in) return false;
    try {
        const auto value = nlohmann::json::parse(in);
        const auto ini = value.at("ini").get<std::string>();
        if (ini.size() > 1048576 || (!ini.empty() && !ini.starts_with("[")) || value.at("visible").size() != Count)
            return false;
        visible = value.at("visible").get<decltype(visible)>();
        visible[SceneView] = true;
        professional = value.value("professional",false);
        if (!ini.empty()) ImGui::LoadIniSettingsFromMemory(ini.c_str(),ini.size());
        return true;
    } catch (const nlohmann::json::exception&) { return false; }
}

void Layout::host(float top) {
    const auto display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({0,top});
    const ImVec2 size{display.x,std::max(1.f,display.y-top-ui::statusHeight)};
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0);
    ImGui::Begin("##Workspace",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|
        ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoBringToFrontOnFocus|
        ImGuiWindowFlags_NoNavFocus);
    const auto dock = ImGui::GetID("WorkspaceDock");
    if (reset || !ImGui::DockBuilderGetNode(dock)) {
        if (reset) visible.fill(true);
        reset = false;
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock,ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock,size);
        ImGuiID main = dock;
        const auto right = ImGui::DockBuilderSplitNode(main,ImGuiDir_Right,
            std::clamp(330.f/size.x,.19f,.29f),nullptr,&main);
        const auto bottom = ImGui::DockBuilderSplitNode(main,ImGuiDir_Down,
            std::clamp(212.f/size.y,.22f,.32f),nullptr,&main);
        const auto left = ImGui::DockBuilderSplitNode(main,ImGuiDir_Left,.205f,nullptr,&main);
        ImGuiID assets;
        const auto console = ImGui::DockBuilderSplitNode(bottom,ImGuiDir_Right,.30f,nullptr,&assets);
        ImGui::DockBuilderDockWindow(names[SceneView],main);
        ImGui::DockBuilderDockWindow(names[Tree],left);
        ImGui::DockBuilderDockWindow(names[Properties],right);
        ImGui::DockBuilderDockWindow(names[Assets],assets);
        ImGui::DockBuilderDockWindow(names[Console],console);
        ImGui::DockBuilderFinish(dock);
    }
    ImGui::DockSpace(dock,{0,0},maximized ? ImGuiDockNodeFlags_KeepAliveOnly : ImGuiDockNodeFlags_None);
    ImGui::End();
    ImGui::PopStyleVar(2);
    if (focus_ >= 0) {
        ImGui::SetWindowFocus(names[focus_]);
        focus_ = -1;
    }
}

void Layout::focus(Slot slot) {
    maximized = false;
    visible[slot] = true;
    focus_ = slot;
}

void Layout::menu() {
    for (int i = 1; i < Count; ++i) {
        if (ImGui::MenuItem(names[i],i == Assets ? "Ctrl+1" : i == Console ? "Ctrl+2" : nullptr,&visible[i]))
            maximized = false;
    }
    ImGui::Separator();
    ImGui::MenuItem("Maximize viewport","Ctrl+Space",&maximized);
    if (ImGui::MenuItem("Reset layout")) { reset = true; maximized = false; }
}
}
