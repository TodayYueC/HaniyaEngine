#include "Platform.hpp"
#include "WindowIcon.hpp"
#include "imgui_impl_opengl3.h"
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cfloat>

namespace haniya::studio {
namespace {
void fonts(ImGuiIO& io) {
    ImFontConfig config;
    config.OversampleH = 2;
    config.OversampleV = 1;
    for (auto path : {"C:/Windows/Fonts/segoeui.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                      "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf"}) {
        if (FileExists(path) && io.Fonts->AddFontFromFileTTF(path,17,&config)) break;
    }
    if (io.Fonts->Fonts.empty()) io.Fonts->AddFontDefault();
    for (auto path : {"C:/Windows/Fonts/msyh.ttc","/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"}) {
        if (!FileExists(path)) continue;
        config.MergeMode = true;
        config.OversampleH = 1;
        io.Fonts->AddFontFromFileTTF(path,17,&config,io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        break;
    }
}
void input(ImGuiIO& io) {
    io.AddFocusEvent(IsWindowFocused());
    const auto p = GetMousePosition();
    io.AddMousePosEvent(p.x,p.y);
    for (int i = 0; i < 5; ++i) io.AddMouseButtonEvent(i,IsMouseButtonDown(i));
    const auto wheel = GetMouseWheelMoveV();
    io.AddMouseWheelEvent(wheel.x,wheel.y);
    io.AddKeyEvent(ImGuiMod_Ctrl,IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL));
    io.AddKeyEvent(ImGuiMod_Shift,IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
    io.AddKeyEvent(ImGuiMod_Alt,IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT));
    io.AddKeyEvent(ImGuiMod_Super,IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER));
    auto range = [&](int start, ImGuiKey first, int count) {
        for (int i = 0; i < count; ++i) io.AddKeyEvent(ImGuiKey(first+i),IsKeyDown(start+i));
    };
    range(KEY_A,ImGuiKey_A,26);
    range(KEY_ZERO,ImGuiKey_0,10);
    range(KEY_F1,ImGuiKey_F1,12);
    range(KEY_KP_0,ImGuiKey_Keypad0,10);
    static constexpr std::pair<int,ImGuiKey> keys[] = {
        {KEY_TAB,ImGuiKey_Tab},{KEY_ENTER,ImGuiKey_Enter},{KEY_KP_ENTER,ImGuiKey_KeypadEnter},
        {KEY_SPACE,ImGuiKey_Space},{KEY_ESCAPE,ImGuiKey_Escape},{KEY_DELETE,ImGuiKey_Delete},
        {KEY_BACKSPACE,ImGuiKey_Backspace},{KEY_INSERT,ImGuiKey_Insert},{KEY_LEFT,ImGuiKey_LeftArrow},
        {KEY_RIGHT,ImGuiKey_RightArrow},{KEY_UP,ImGuiKey_UpArrow},{KEY_DOWN,ImGuiKey_DownArrow},
        {KEY_HOME,ImGuiKey_Home},{KEY_END,ImGuiKey_End},{KEY_PAGE_UP,ImGuiKey_PageUp},
        {KEY_PAGE_DOWN,ImGuiKey_PageDown},{KEY_MINUS,ImGuiKey_Minus},{KEY_EQUAL,ImGuiKey_Equal},
        {KEY_PERIOD,ImGuiKey_Period},{KEY_SLASH,ImGuiKey_Slash},{KEY_COMMA,ImGuiKey_Comma},
        {KEY_GRAVE,ImGuiKey_GraveAccent},{KEY_LEFT_SHIFT,ImGuiKey_LeftShift},{KEY_RIGHT_SHIFT,ImGuiKey_RightShift},
        {KEY_LEFT_CONTROL,ImGuiKey_LeftCtrl},{KEY_RIGHT_CONTROL,ImGuiKey_RightCtrl},
        {KEY_LEFT_ALT,ImGuiKey_LeftAlt},{KEY_RIGHT_ALT,ImGuiKey_RightAlt}
    };
    for (const auto& [key,code] : keys) io.AddKeyEvent(code,IsKeyDown(key));
    while (const int ch = GetCharPressed()) io.AddInputCharacter(unsigned(ch));
}
}

Platform::Platform() {
    Image icons[] = {LoadImageFromMemory(".png",icon16,sizeof icon16),
                     LoadImageFromMemory(".png",icon32,sizeof icon32),
                     LoadImageFromMemory(".png",icon64,sizeof icon64)};
    if (IsImageValid(icons[0]) && IsImageValid(icons[1]) && IsImageValid(icons[2]))
        SetWindowIcons(icons,3);
    for (auto image : icons) if (image.data) UnloadImage(image);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.ConfigDockingTransparentPayload = true;
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
    io.BackendPlatformName = "HaniyaEngine";
    auto& platform = ImGui::GetPlatformIO();
    platform.Platform_GetClipboardTextFn = [](ImGuiContext*) { return GetClipboardText(); };
    platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* value) { SetClipboardText(value); };
    fonts(io);
    ui::style();
    if (!ImGui_ImplOpenGL3_Init("#version 330")) {
        ImGui::DestroyContext();
        throw std::runtime_error("Cannot initialize HaniyaEngine UI renderer");
    }
}
Platform::~Platform() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui::DestroyContext();
}
void Platform::begin(bool snapshot) {
    auto& io = ImGui::GetIO();
    io.DisplaySize = {float(GetScreenWidth()),float(GetScreenHeight())};
    io.DeltaTime = snapshot ? 1.f/60 : std::clamp(GetFrameTime(),.001f,.25f);
    if (!snapshot) input(io);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
}
void Platform::render() {
    ImGui::Render();
    rlDrawRenderBatchActive();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    int cursor = MOUSE_CURSOR_DEFAULT;
    switch (ImGui::GetMouseCursor()) {
    case ImGuiMouseCursor_TextInput: cursor = MOUSE_CURSOR_IBEAM; break;
    case ImGuiMouseCursor_ResizeAll: cursor = MOUSE_CURSOR_RESIZE_ALL; break;
    case ImGuiMouseCursor_ResizeNS: cursor = MOUSE_CURSOR_RESIZE_NS; break;
    case ImGuiMouseCursor_ResizeEW: cursor = MOUSE_CURSOR_RESIZE_EW; break;
    case ImGuiMouseCursor_ResizeNESW: cursor = MOUSE_CURSOR_RESIZE_NESW; break;
    case ImGuiMouseCursor_ResizeNWSE: cursor = MOUSE_CURSOR_RESIZE_NWSE; break;
    case ImGuiMouseCursor_Hand: cursor = MOUSE_CURSOR_POINTING_HAND; break;
    case ImGuiMouseCursor_NotAllowed: cursor = MOUSE_CURSOR_NOT_ALLOWED; break;
    default: break;
    }
    if (cursor != cursor_) SetMouseCursor(cursor_ = cursor);
}
}
