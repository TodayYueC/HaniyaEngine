// SDL-only contracts. No desktop, graphics loader or audio device required.
#include <haniya/platform/Window.hpp>

#include <SDL3/SDL.h>

#include <iostream>
#include <stdexcept>

using namespace haniya::platform;

namespace {
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(std::string(#__VA_ARGS__) + " @ line " + std::to_string(__LINE__)); } while (false)

void ok(std::optional<Error> error) {
    if (error)
        throw std::runtime_error(error->message);
}

std::unique_ptr<Window> plain(const char* title) {
    auto result = Window::create({title, 320, 240, true, true});
    if (auto* error = std::get_if<Error>(&result))
        throw std::runtime_error(error->message);
    auto window = std::get<std::unique_ptr<Window>>(std::move(result));
    auto flags = SDL_GetWindowFlags(static_cast<SDL_Window*>(window->native()));
    CHECK(!(flags & (SDL_WINDOW_VULKAN | SDL_WINDOW_OPENGL)));
    CHECK(flags & SDL_WINDOW_HIGH_PIXEL_DENSITY);
    CHECK(window->pixelWidth() == 320 && window->pixelHeight() == 240);
    return window;
}

void push(SDL_WindowID id, SDL_EventType type, int width = 0, int height = 0) {
    SDL_Event event{};
    event.type = type;
    event.window.windowID = id;
    event.window.data1 = width;
    event.window.data2 = height;
    CHECK(SDL_PushEvent(&event));
}

void windowEvents() {
    auto first = plain("first");
    auto second = plain("second");
    auto* native = static_cast<SDL_Window*>(second->native());
    auto a = SDL_GetWindowID(static_cast<SDL_Window*>(first->native()));
    auto b = SDL_GetWindowID(native);
    ok(second->setTextInput(true));
    CHECK(SDL_TextInputActive(native));
    first->poll();
    second->poll();

    push(b, SDL_EVENT_WINDOW_FOCUS_GAINED);
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = b;
    text.text.text = "中文输入";
    CHECK(SDL_PushEvent(&text));
    push(a, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
    // Logical size and drawable size differ on high-density displays.
    push(b, SDL_EVENT_WINDOW_RESIZED, 320, 240);
    push(b, SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, 640, 480);
    push(b, SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED);
    push(b, SDL_EVENT_WINDOW_MINIMIZED);
    push(b, SDL_EVENT_WINDOW_RESTORED);
    push(b, SDL_EVENT_WINDOW_FOCUS_LOST);
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    CHECK(SDL_PushEvent(&quit));

    auto local = first->poll();
    CHECK(local.size() == 2);
    CHECK(std::holds_alternative<CloseEvent>(local[0]));
    CHECK(std::holds_alternative<QuitEvent>(local[1]));
    CHECK(first->poll().empty());
    auto routed = second->poll();
    CHECK(routed.size() == 8);
    CHECK(std::get<FocusEvent>(routed[0]).focused);
    CHECK(std::get<TextEvent>(routed[1]).utf8 == "中文输入");
    auto resize = std::get<ResizeEvent>(routed[2]);
    CHECK(resize.width == 640 && resize.height == 480);
    CHECK(std::get<DisplayScaleEvent>(routed[3]).scale == SDL_GetWindowDisplayScale(native));
    CHECK(std::get<MinimizeEvent>(routed[4]).minimized);
    CHECK(!std::get<MinimizeEvent>(routed[5]).minimized);
    CHECK(!std::get<FocusEvent>(routed[6]).focused);
    CHECK(std::holds_alternative<QuitEvent>(routed[7]));
    CHECK(second->poll().empty());
    ok(second->setTextInput(false));
    CHECK(!SDL_TextInputActive(native));
}

template<class T> std::vector<T> only(const std::vector<Event>& events) {
    std::vector<T> out;
    for (const auto& e : events)
        if (const auto* match = std::get_if<T>(&e)) out.push_back(*match);
    return out;
}

// A virtual controller goes through SDL's real hotplug, mapping and rumble paths.
void gamepads() {
    struct Motors { int body = 0, triggers = 0; Uint16 low = 0; } motors;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    auto window = plain("pad");
    (void)window->poll();
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Test pad";
    desc.userdata = &motors;
    desc.Rumble = [](void* user, Uint16 low, Uint16) {
        auto& m = *static_cast<Motors*>(user);
        ++m.body;
        m.low = low;
        return true;
    };
    desc.RumbleTriggers = [](void* user, Uint16, Uint16) { return ++static_cast<Motors*>(user)->triggers > 0; };
    const auto id = SDL_AttachVirtualJoystick(&desc);
    CHECK(id != 0);
    std::uint32_t slot = 99;
    for (const auto& e : only<GamepadEvent>(window->poll()))
        if (e.connected && e.name == "Test pad") slot = e.slot;
    CHECK(slot != 99);
    auto late = plain("late");  // A window opened afterwards learns about it too.
    bool told = false;
    for (const auto& e : only<GamepadEvent>(late->poll())) told |= e.slot == slot && e.connected;
    CHECK(told);

    auto* stick = SDL_GetJoystickFromID(id);
    CHECK(stick != nullptr);
    CHECK(SDL_SetJoystickVirtualAxis(stick, SDL_GAMEPAD_AXIS_LEFTX, 32767) && SDL_SetJoystickVirtualButton(stick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    SDL_UpdateJoysticks();
    const auto events = window->poll();
    bool axis = false, button = false;
    for (const auto& e : only<GamepadAxisEvent>(events)) axis |= e.slot == slot && e.axis == GamepadAxis::LeftX && e.value == 1;
    for (const auto& e : only<GamepadButtonEvent>(events)) button |= e.slot == slot && e.button == GamepadButton::South && e.down;
    CHECK(axis && button);
    CHECK(rumble(slot, {.5f, 0, 0, 0, .2f}) && motors.body > 0 && motors.low == 32768);
    CHECK(SDL_DetachVirtualJoystick(id));
    bool left = false;
    for (const auto& e : only<GamepadEvent>(window->poll())) left |= e.slot == slot && !e.connected;
    CHECK(left && !rumble(slot, {1, 1, 0, 0, 1}));
}

void touchAndWindowState() {
    auto window = plain("touch");
    auto* native = static_cast<SDL_Window*>(window->native());
    (void)window->poll();
    for (const auto type : {SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_MOTION, SDL_EVENT_FINGER_CANCELED}) {
        SDL_Event e{};
        e.type = type;
        e.tfinger.windowID = SDL_GetWindowID(native);
        e.tfinger.fingerID = 5;
        e.tfinger.x = .5f;
        e.tfinger.y = .25f;
        e.tfinger.pressure = .75f;
        CHECK(SDL_PushEvent(&e));
    }
    const auto touches = only<TouchEvent>(window->poll());
    CHECK(touches.size() == 3 && touches[0].id == 5 && touches[0].x == 160 && touches[0].y == 60 && touches[0].pressure == .75f);
    CHECK(touches[0].phase == TouchPhase::Began && touches[1].phase == TouchPhase::Moved && touches[2].phase == TouchPhase::Ended);
    CHECK(!window->fullscreen() && !window->mouseLocked());
    // The dummy driver has no system cursors; WindowTests shows them in a real window.
    ok(window->setCursor("hidden"));
    CHECK(window->setCursor("pointer")->code == haniya::base::ErrorCode::Unsupported);
    CHECK(window->setCursor("arrow").has_value());
}
}

int main() try {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(std::holds_alternative<Error>(Window::create({})));
    // A separate SDL user must survive platform shutdown.
    CHECK(SDL_InitSubSystem(SDL_INIT_EVENTS));
    ok(initialize());
    ok(initialize());
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO));
    CHECK(vulkanInstanceExtensions().empty());
    CHECK(loadVulkan("missing-haniya-vulkan-loader").has_value());
    CHECK(vulkanInstanceExtensions().empty());
    windowEvents();
    gamepads();
    touchAndWindowState();
    shutdown();
    shutdown();
    CHECK(!SDL_WasInit(SDL_INIT_VIDEO));
    CHECK(SDL_WasInit(SDL_INIT_EVENTS));
    CHECK(std::holds_alternative<Error>(Window::create({})));
    ok(initialize());
    plain("restarted");
    shutdown();
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_Quit();
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    shutdown();
    SDL_Quit();
    return 1;
}
