#include "SdlPlayer.hpp"
#include "Graphics/GlCompat.hpp"

namespace {
using namespace haniya;
class GlDisplay : public SdlPlayer {
    glcompat::Renderer renderer_;

public:
    explicit GlDisplay(bool hidden)
        : SdlPlayer(hidden, platform::WindowSurface::OpenGL, glcompat::requestContext), renderer_(*window_) {}

    void draw(const Simulation& game, PlayerOverlay overlay) {
        if (!hidden_ && (window_->minimized() || !window_->pixelWidth() || !window_->pixelHeight())) {
            SDL_Delay(16);
            return;
        }
        const auto frame = snapshot(game,overlay);
        renderer_.draw(*frame, scene_->resources());
        renderer_.present();
    }
};
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--capabilities") {
        std::puts(haniya::glcompat::capabilities.data());
        return 0;
    }
    return haniya::runPlayer<GlDisplay, haniya::SdlPlayback>(argc, argv);
}
