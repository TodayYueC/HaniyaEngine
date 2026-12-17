#pragma once
// haniya_platform: windows and input over SDL3 (D-003). No SDL type appears in this header.
#include <haniya/base/Result.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace haniya::platform {
using base::Error;
using base::Result;

// Main thread only. Starts video and input, not audio or a graphics loader. Idempotent.
std::optional<Error> initialize();
// Destroy presenting instances and windows before releasing the platform.
void shutdown();
// For a custom loader, call before creating the first Vulkan window. Must match
// gpu::InstanceOptions::loader. An empty path selects the system loader.
std::optional<Error> loadVulkan(const std::string& loader = {});
// Empty until loadVulkan succeeds.
std::vector<std::string> vulkanInstanceExtensions();

enum class WindowSurface { Plain, Vulkan, OpenGL };

struct WindowDesc {
    std::string title = "HaniyaEngine";
    std::uint32_t width = 1280, height = 720;
    bool resizable = true;
    bool hidden = false;
    WindowSurface surface = WindowSurface::Plain;
};

// Key codes follow USB HID usage values (the same numbering SDL scancodes use).
enum class Key : std::uint16_t {
    Unknown = 0, A = 4, Z = 29, Num1 = 30, Num0 = 39, Enter = 40, Escape = 41, Backspace = 42,
    Tab = 43, Space = 44, F1 = 58, F12 = 69, Right = 79, Left = 80, Down = 81, Up = 82,
    LeftCtrl = 224, LeftShift = 225, LeftAlt = 226,
};
enum class MouseButton : std::uint8_t { Left = 1, Middle = 2, Right = 3, X1 = 4, X2 = 5 };

struct QuitEvent {};
struct CloseEvent {};
struct ResizeEvent { std::uint32_t width, height; };  // drawable pixels
struct KeyEvent { Key key; std::uint16_t scancode; bool down; bool repeat; };
struct TextEvent { std::string utf8; };
struct MouseMoveEvent { float x, y, dx, dy; };
struct MouseButtonEvent { MouseButton button; bool down; float x, y; };
struct WheelEvent { float x, y; };
struct FocusEvent { bool focused; };
struct MinimizeEvent { bool minimized; };  // false on restore
struct DisplayScaleEvent { float scale; };
using Event = std::variant<QuitEvent, CloseEvent, ResizeEvent, KeyEvent, TextEvent, MouseMoveEvent,
                           MouseButtonEvent, WheelEvent, FocusEvent, MinimizeEvent, DisplayScaleEvent>;

class Window {
public:
    static Result<std::unique_ptr<Window>> create(const WindowDesc& desc);
    ~Window();
    // Events for this window since the last call, plus process-wide quit requests.
    std::vector<Event> poll();
    // Called synchronously while any window polls, before translation. The native event
    // is borrowed only for the call. Pass nullptr to detach; do not re-enter poll().
    using NativeEventHook = void (*)(const void* event, void* user);
    void setNativeEventHook(NativeEventHook hook, void* user = nullptr);
    std::uint32_t pixelWidth() const;
    std::uint32_t pixelHeight() const;
    std::uint32_t logicalWidth() const;
    std::uint32_t logicalHeight() const;
    float displayScale() const;
    void setSize(std::uint32_t width, std::uint32_t height);
    bool minimized() const;
    std::optional<Error> setTextInput(bool enabled);
    void setTitle(const std::string& title);
    // The SDL_Window*, for native backends only. Not part of the game API.
    void* native() const noexcept;

private:
    struct Impl;
    explicit Window(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}
