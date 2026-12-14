#include "Apps/Studio/Panels.hpp"
#include "Apps/Offscreen.hpp"
#include <iostream>

using namespace haniya;
using namespace haniya::studio;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

int main(int argc, char** argv) try {
    CHECK(argc == 2);
    Session session(argv[1]);
    Window window("Panels",true,canvasW,canvasH);
    Target screen(canvasW,canvasH), view;
    Panels ui;
    auto click = [&](float x, float y, bool playing = false, bool closing = false) {
        Pass pass(screen.texture);
        return ui.draw(session,view.texture.texture,{x,y},"Harbor","Ready",playing,closing,true);
    };
    CHECK(click(240,24).op == Op::None);
    CHECK(click(603,75).op == Op::Move);
    CHECK(click(715,75).op == Op::Resize);
    CHECK(click(810,75).op == Op::Rotate);
    CHECK(click(810,75,true).op == Op::None);
    CHECK(click(810,75,false,true).op == Op::None);
    CHECK(click(715,75,true).op == Op::None);
    const auto small = CanvasFit(720,480).local({349,233});
    CHECK(small.x-viewport.x == 480 && small.y-viewport.y == 270);
    const auto wide = CanvasFit(1800,768).local({878,370});
    CHECK(wide.x-viewport.x == 480 && wide.y-viewport.y == 270);
    CHECK(CanvasFit(0,0).local({0,0}).x == -1);
    auto create = click(330,686);
    CHECK(create.op == Op::Create && create.value == "box");
    session.add(create.value);
    CHECK(click(240,24).op == Op::Save);
    CHECK(click(310,24).op == Op::Undo);
    CHECK(click(330,686,true).op == Op::None);
    CHECK(click(700,24,true).op == Op::Play);
    CHECK(click(700,24,false,true).op == Op::None);
    CHECK(click(550,420,false,true).op == Op::Cancel);
    CHECK(click(700,420,false,true).op == Op::Discard);
    CHECK(click(860,420,false,true).op == Op::Save);
    const auto plus = click(1400,195);
    CHECK(plus.op == Op::Adjust && plus.axis == 0 && plus.sign == 1 && plus.value == "position");
    CHECK(click(1214,580).op == Op::Color);
    CHECK(click(1250,700).op == Op::Clone);
    CHECK(click(1340,700).op == Op::Delete);
    CHECK(click(45,115).op == Op::Select);
    CHECK(click(450,325).op == Op::None);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
