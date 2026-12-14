#pragma once
#include "Session.hpp"
#include <imgui.h>

namespace haniya::studio {
enum class Op {
    None, Save, Undo, Redo, Play, Pause, Step, Select, Create, Clone, Delete,
    Parent, Detach, Projection, Focus, Move, Resize, Rotate, Change, Reparent, Quit,
    Restart, ResetCamera, QuitSaved, Discard, Cancel, SelectFocus, Refresh, Keep, Reject, Open,
    Mode, Demo, Takeover, Seek, SubmitNote, Projects, Retry, Discover
};
struct Action {
    Op op = Op::None;
    std::string value{};
    nlohmann::json changes{};
};

namespace ui {
inline const char* words(const char* chinese, const char* english) {
    return ImGui::GetFont()->FindGlyphNoFallback(0x4e2d) ? chinese : english;
}
inline constexpr ImU32 text = IM_COL32(219,222,228,255);
inline constexpr ImU32 muted = IM_COL32(150,157,169,255);
inline constexpr ImU32 border = IM_COL32(30,32,36,255);
inline constexpr ImU32 accent = IM_COL32(99,165,245,255);
inline constexpr ImU32 red = IM_COL32(232,113,117,255);
inline constexpr ImU32 green = IM_COL32(114,194,135,255);
inline constexpr ImU32 blue = IM_COL32(106,166,239,255);
inline constexpr ImU32 base = IM_COL32(39,41,46,255);
inline constexpr ImU32 raised = IM_COL32(48,51,57,255);
inline constexpr ImU32 field = IM_COL32(31,33,37,255);
inline constexpr ImU32 hovered = IM_COL32(62,67,75,255);
inline constexpr ImU32 selected = IM_COL32(48,78,112,255);
inline constexpr float row = 23, gap = 4, toolbarHeight = 35, statusHeight = 23;
enum class Icon { Save, Undo, Redo, Add, Move, Rotate, Resize, Play, Stop, Pause, Step, Focus,
                  Box, Sphere, Rect, Disc, Camera, Grid, Expand, Layout, Search, Refresh, Clear };
void icon(Icon type, ImVec2 center, ImU32 color);
void chevron(ImVec2 center, bool open, ImU32 color = muted);
bool fold(const char* name);
bool combo(const char* id, const char* current);
bool tool(Icon id, const char* tip, bool active = false, bool enabled = true, ImU32 tint = text);
void divider();
void hint(const char* message);
void style();
}
}
