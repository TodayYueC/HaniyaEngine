#pragma once
// Input as scripts see it, what they ask of the window, and the names of keys, buttons and axes.
#include <haniya/base/Result.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::script {
// Axis order: left x, left y, right x, right y, left trigger, right trigger. Buttons are bits in
// platform::GamepadButton order.
struct GamepadState {
    static constexpr std::size_t axisCount = 6;
    bool connected = false;
    std::string name;
    std::array<float, axisCount> axes{};
    std::uint32_t down{}, pressed{}, released{};
    bool operator==(const GamepadState&) const = default;
};

struct TouchState {
    enum class Phase : std::uint8_t { Began, Moved, Held, Ended };
    std::uint64_t id{};
    float x{}, y{}, dx{}, dy{}, pressure = 1;
    Phase phase = Phase::Began;
    bool lifted = false;  // Ended within the step it began; reported as Ended in the next one.
    bool operator==(const TouchState&) const = default;
};

// Text an input method is still composing. cursor and length count characters.
struct Composition {
    std::string text;
    std::uint32_t cursor{}, length{};
    bool operator==(const Composition&) const = default;
};

struct DisplayInfo {
    std::string name;
    std::int32_t x{}, y{};          // On the desktop, like width and height in window units.
    std::uint32_t width{}, height{};
    float refreshRate{}, scale{1};
    bool operator==(const DisplayInfo&) const = default;
};

// What seldom changes. Recordings store it apart from the rest.
struct SystemInfo {
    bool server = false;                 // Runs without a window, for others to join.
    std::vector<std::string> arguments;  // What the game was started with, after "--".
    std::string language;  // The user's first choice, as "zh-CN"; empty when unknown.
    std::vector<DisplayInfo> displays;  // The first is the main one.
    std::uint32_t display{};            // The one with the window.
    std::vector<std::uint32_t> sampleCounts{1, 4};  // What RenderSettings::msaa accepts here.
    std::map<std::string, std::string> native;  // What C++ extensions record: empty when it runs here, otherwise why it does not.
    bool operator==(const SystemInfo&) const = default;
};

struct InputState {
    static constexpr std::size_t keyCount = 512;
    static constexpr std::size_t mouseButtonCount = 8;

    std::array<std::uint8_t, keyCount> keysDown{};
    std::array<std::uint8_t, keyCount> keysPressed{};
    std::array<std::uint8_t, keyCount> keysReleased{};
    std::array<std::uint8_t, mouseButtonCount> mouseDown{};
    std::array<std::uint8_t, mouseButtonCount> mousePressed{};
    std::array<std::uint8_t, mouseButtonCount> mouseReleased{};
    float mouseX{}, mouseY{}, mouseDx{}, mouseDy{};
    float wheelX{}, wheelY{};
    std::uint32_t width{1280}, height{720};
    std::uint32_t logicalWidth{1280}, logicalHeight{720};
    float dpiScale{1.0f};
    bool focused{true};
    bool closing{false};  // The last step: the window was closed, or the server told to stop.
    std::string text;  // Typed in this step, finished input method text included.
    std::optional<Composition> composition;
    bool textInput{false};  // The system sends text and shows input methods.
    std::optional<std::string> clipboard;  // The answer to a request, for one step.
    std::optional<std::string> bindingsError;  // Why the player's controls are not stored, while they are not.
    bool mouseLocked{false}, fullscreen{false};
    std::vector<GamepadState> gamepads;  // By slot; an empty slot is not connected.
    std::vector<TouchState> touches;
    SystemInfo system;

    void beginStep() noexcept {
        keysPressed.fill(0);
        keysReleased.fill(0);
        mousePressed.fill(0);
        mouseReleased.fill(0);
        mouseDx = mouseDy = wheelX = wheelY = 0;
        text.clear();
        clipboard.reset();
        for (auto& pad : gamepads) pad.pressed = pad.released = 0;
        std::erase_if(touches, [](const TouchState& t) { return t.phase == TouchState::Phase::Ended; });
        for (auto& t : touches) {
            t.dx = t.dy = 0;
            t.phase = t.lifted ? TouchState::Phase::Ended : TouchState::Phase::Held;
        }
    }

    void clearOnFocusLost() noexcept {
        keysDown.fill(0);
        keysPressed.fill(0);
        keysReleased.fill(0);
        mouseDown.fill(0);
        mousePressed.fill(0);
        mouseReleased.fill(0);
        mouseDx = mouseDy = wheelX = wheelY = 0;
        text.clear();
        composition.reset();
        for (auto& pad : gamepads) {
            pad.axes.fill(0);
            pad.down = pad.pressed = pad.released = 0;
        }
        touches.clear();
        focused = false;
    }
};

// In window units, like the mouse. cursor is the text cursor's distance from x.
struct TextArea {
    float x{}, y{}, width{}, height{}, cursor{};
    bool operator==(const TextArea&) const = default;
};

// What a script asks of the window; unset values stay as they are.
struct WindowRequest {
    std::optional<bool> mouseLocked, fullscreen, vsync;
    std::optional<std::string> cursor;  // platform::cursorNamed
    std::optional<float> maxFps;
    std::optional<std::string> title;
    std::optional<std::uint32_t> width, height;
    // Where text is being entered, or none to end it. Input methods show their candidates next to it.
    std::optional<std::optional<TextArea>> textInput;
    std::optional<std::string> clipboard;  // To store there.
    bool requestClipboard = false, quit = false;
};
struct RumbleRequest {
    std::uint32_t gamepad{};
    float low{}, high{}, leftTrigger{}, rightTrigger{};
    float seconds{};
};

// One control that drives an action. `input` is "key:KeyW", "mouse:left", "mouse:x", "wheel:y", "pad:south",
// "pad:leftX", "touch:press", "touch:x" or "touch:stickX"; controlNames lists them.
struct ActionBinding {
    std::string input;
    float scale = 1;        // -1 for the other direction of an axis.
    float deadZone = 0.15f; // Sticks and triggers.
    std::optional<std::uint32_t> gamepad;     // Otherwise every connected one.
    std::array<float, 4> area{0, 0, 1, 1};    // Touch: left, top, right, bottom as parts of the window.
    float radius = 0.15f;                     // Touch sticks: full deflection, as a part of the shorter window side.
    bool operator==(const ActionBinding&) const = default;
};

struct Control {
    enum class Kind : std::uint8_t { Key, MouseButton, MouseMove, Wheel, PadButton, PadAxis, TouchPress, TouchMove, TouchStick };
    Kind kind = Kind::Key;
    std::uint32_t index{};  // Scancode, button bit, axis, or 0 for x and 1 for y.
};
base::Result<Control> controlNamed(std::string_view input);
[[nodiscard]] std::optional<base::Error> checkBinding(const ActionBinding& binding);

// Keys are named by position with the codes web pages use: KeyA is where A is on a US keyboard.
std::string keyName(std::uint32_t scancode);  // "Scancode<n>" for a key without a name.
std::optional<std::uint32_t> keyNamed(std::string_view name);
struct KeyCode { std::uint32_t scancode; const char* name; };
std::span<const KeyCode> namedKeys();
std::span<const char* const> gamepadButtonNames();
std::span<const char* const> gamepadAxisNames();
std::span<const char* const> mouseButtonNames();  // From button 1.
inline constexpr const char* mouseButtonHelp = "a mouse button is left, middle, right, x1 or x2, or its number: 1 left, 2 middle, 3 right, 4 x1, 5 x2";
std::vector<std::string> controlNames();          // Everything a binding can name.

// A stick with its radial dead zone removed and the rest rescaled to 0..1.
std::array<double, 2> stickOf(double x, double y, double deadZone);
}  // namespace haniya::script
