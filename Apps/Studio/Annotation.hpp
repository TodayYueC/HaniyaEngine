#pragma once
#include "Ui.hpp"
#include <vector>

namespace haniya::studio {
struct ViewArea;

class Annotation {
public:
    void begin();
    void draft(const nlohmann::json& request);
    bool active() const { return active_; }
    void cancel();
    Action draw(const ViewArea& view, const Session& s);
    void sent();
    bool connected = false;
    bool busy = false;
    bool allowCodex = false;

private:
    bool active_ = false, drawing_ = false, focus_ = false;
    std::vector<ImVec2> points_; // Scene pixels, independent of the current window.
    char note_[4096]{};

    void lasso(const ViewArea& view);
};
}
