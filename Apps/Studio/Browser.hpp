#pragma once

#include "Ui.hpp"
#include <memory>

namespace haniya::studio {
class Browser {
public:
    explicit Browser(const std::filesystem::path& sceneFile);
    ~Browser();
    Action draw(const Session& s, bool playing);
    Action openMenu() const;
    void refresh();

private:
    struct State;
    std::unique_ptr<State> state_;
};
}
