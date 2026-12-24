#include "PreviewControl.hpp"
#include <haniya/script/Input.hpp>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#ifndef _WIN32
#include <cerrno>
#include <utility>
#include <unistd.h>
#endif

namespace haniya {
namespace {
// Nobody else reads standard input.
bool nextLine(std::string& line, std::string& buffer) {
#ifdef _WIN32
    (void)buffer;
    return bool(std::getline(std::cin, line));
#else
    // Not std::cin: it holds the lock of stdin while it waits, and newer C libraries take that lock when the program ends.
    for (;;) {
        if (const auto end = buffer.find('\n'); end != buffer.npos) {
            line = buffer.substr(0, end);
            buffer.erase(0, end + 1);
            return true;
        }
        char bytes[4096];
        const auto count = ::read(STDIN_FILENO, bytes, sizeof bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        buffer.append(bytes, std::size_t(count));
    }
#endif
}
}  // namespace

struct ControlLines::Shared {
    std::mutex mutex;
    std::vector<std::string> lines;
};

void ControlLines::start() {
    shared_ = std::make_shared<Shared>();
    std::thread([shared = shared_] {
        for (std::string line, buffer; nextLine(line, buffer);) {
            if (line.find_first_not_of(" \t\r") == line.npos) continue;
            const std::lock_guard lock(shared->mutex);
            shared->lines.push_back(std::move(line));
        }
    }).detach();
}

std::vector<std::string> ControlLines::take() {
    if (!shared_) return {};
    const std::lock_guard lock(shared_->mutex);
    return std::exchange(shared_->lines, {});
}

std::vector<platform::Event> ControlInput::events(const nlohmann::json& request) {
    std::vector<platform::Event> out;
    const auto button = [](const std::string& name) {
        if (name == "left") return platform::MouseButton::Left;
        if (name == "middle") return platform::MouseButton::Middle;
        if (name == "right") return platform::MouseButton::Right;
        throw std::invalid_argument("mouse buttons are left, middle and right, not " + name);
    };
    const auto key = [](const std::string& name, bool down) {
        const auto code = script::keyNamed(name);
        if (!code) throw std::invalid_argument("unknown key " + name + "; names are those of KeyboardEvent.code, such as KeyW");
        return platform::KeyEvent{platform::Key(*code), std::uint16_t(*code), down, false};
    };
    for (const auto& e : request.at("events")) {
        if (!e.is_object() || e.size() != 1) throw std::invalid_argument("an input event is an object with one of move, press, release, keyDown, keyUp, wheel and focus");
        const auto entry = e.begin();
        const auto& kind = entry.key();
        const auto& value = entry.value();
        if (kind == "move") {
            const float x = value.at(0).get<float>(), y = value.at(1).get<float>();
            out.push_back(platform::MouseMoveEvent{x, y, x - x_, y - y_});
            x_ = x, y_ = y;
        } else if (kind == "press" || kind == "release") {
            out.push_back(platform::MouseButtonEvent{button(value.get<std::string>()), kind == "press", x_, y_});
        } else if (kind == "keyDown" || kind == "keyUp") {
            out.push_back(key(value.get<std::string>(), kind == "keyDown"));
        } else if (kind == "wheel") {
            out.push_back(platform::WheelEvent{0, value.get<float>()});
        } else if (kind == "focus") {
            out.push_back(platform::FocusEvent{value.get<bool>()});
        } else {
            throw std::invalid_argument("unknown input event " + kind);
        }
    }
    return out;
}
}  // namespace haniya
