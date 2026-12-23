#pragma once
// haniya_platform: windows and input over SDL3 (D-003). No SDL type appears in this header.
#include <haniya/base/Result.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace haniya::platform {
using base::Error;
using base::Result;

// Main thread only. Starts video and input, not audio or a graphics loader. Idempotent.
// With drawsComposition the program shows CompositionEvent text itself; otherwise the input method does.
std::optional<Error> initialize(bool drawsComposition = false);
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
    bool fullscreen = false;  // borderless, at the desktop resolution
};

// Key codes follow USB HID usage values (the same numbering SDL scancodes use).
enum class Key : std::uint16_t {
    Unknown = 0, A = 4, Z = 29, Num1 = 30, Num0 = 39, Enter = 40, Escape = 41, Backspace = 42,
    Tab = 43, Space = 44, F1 = 58, F12 = 69, Right = 79, Left = 80, Down = 81, Up = 82,
    LeftCtrl = 224, LeftShift = 225, LeftAlt = 226,
};
enum class MouseButton : std::uint8_t { Left = 1, Middle = 2, Right = 3, X1 = 4, X2 = 5 };

// Named by position: South is A on an Xbox pad and Cross on a PlayStation one.
enum class GamepadButton : std::uint8_t {
    South, East, West, North, Back, Guide, Start, LeftStick, RightStick, LeftShoulder, RightShoulder,
    Up, Down, Left, Right, Misc1, RightPaddle1, LeftPaddle1, RightPaddle2, LeftPaddle2, Touchpad,
    Misc2, Misc3, Misc4, Misc5, Misc6
};
enum class GamepadAxis : std::uint8_t { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger };
enum class TouchPhase : std::uint8_t { Began, Moved, Ended };

struct QuitEvent {};
struct CloseEvent {};
struct ResizeEvent { std::uint32_t width, height; };  // drawable pixels
struct KeyEvent { Key key; std::uint16_t scancode; bool down; bool repeat; };
struct TextEvent { std::string utf8; };
// Text an input method is composing; empty when it ends. cursor and length count characters.
struct CompositionEvent { std::string utf8; std::uint32_t cursor, length; };
struct DisplaysEvent {};  // A display came, left or changed, or the window moved to another one.
struct LocaleEvent {};
struct MouseMoveEvent { float x, y, dx, dy; };
struct MouseButtonEvent { MouseButton button; bool down; float x, y; };
struct WheelEvent { float x, y; };
struct FocusEvent { bool focused; };
struct MinimizeEvent { bool minimized; };  // false on restore
struct DisplayScaleEvent { float scale; };
// Controllers are numbered by slot, lowest free slot first, and shared by all windows.
struct GamepadEvent { std::uint32_t slot; bool connected; std::string name; };
struct GamepadAxisEvent { std::uint32_t slot; GamepadAxis axis; float value; };  // sticks -1..1, triggers 0..1
struct GamepadButtonEvent { std::uint32_t slot; GamepadButton button; bool down; };
struct TouchEvent { std::uint64_t id; TouchPhase phase; float x, y, dx, dy, pressure; };  // like the mouse, in window units
using Event = std::variant<QuitEvent, CloseEvent, ResizeEvent, KeyEvent, TextEvent, MouseMoveEvent,
                           MouseButtonEvent, WheelEvent, FocusEvent, MinimizeEvent, DisplayScaleEvent,
                           GamepadEvent, GamepadAxisEvent, GamepadButtonEvent, TouchEvent, CompositionEvent,
                           DisplaysEvent, LocaleEvent>;

struct Rumble { float low = 0, high = 0, leftTrigger = 0, rightTrigger = 0, seconds = 0; };
// False when the slot is empty or the controller has no motors.
bool rumble(std::uint32_t slot, const Rumble& motors);

// Empty when there is no text. The clipboard belongs to the whole system, so another program can change it at any time.
std::string clipboard();
std::optional<Error> setClipboard(const std::string& text);
std::string preferredLanguage();  // "zh-CN"; empty when unknown.
struct Display {
    std::string name;
    std::int32_t x, y;  // Desktop coordinates in window units.
    std::uint32_t width, height;
    float refreshRate, scale;
};
std::vector<Display> displays();  // The main one first.
// A folder of this user for the game's own files, made when it is missing.
Result<std::string> dataFolder(const std::string& organization, const std::string& application);

struct TextField { float x, y, width, height, cursor; };  // In window units; cursor from x.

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
    // Input methods show their candidates below this field.
    std::optional<Error> setTextField(const TextField& field);
    bool textInput() const;
    std::uint32_t display() const;  // Index into displays().
    void setTitle(const std::string& title);
    std::optional<Error> setFullscreen(bool enabled);
    bool fullscreen() const;
    // Hides the cursor, keeps it inside and makes mouse moves unbounded while the window has focus.
    std::optional<Error> setMouseLocked(bool enabled);
    bool mouseLocked() const;
    // default, pointer, text, crosshair, move, wait, progress, notAllowed, resizeX, resizeY,
    // resizeNwse, resizeNesw or hidden.
    std::optional<Error> setCursor(std::string_view style);
    // The SDL_Window*, for native backends only. Not part of the game API.
    void* native() const noexcept;

private:
    struct Impl;
    explicit Window(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}
