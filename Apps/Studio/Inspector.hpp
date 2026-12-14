#pragma once
#include "Ui.hpp"

namespace haniya::studio {
class Inspector {
public:
    Action draw(const Session& s, bool playing);
    const Scene* preview() const { return preview_ ? &*preview_ : nullptr; }

private:
    std::string selection_;
    int scope_ = 0;
    bool playing_ = false;
    ImGuiID editing_ = 0;
    float draft_ = 0;
    float tint_[3]{};
    std::optional<Scene> preview_;
};
}
