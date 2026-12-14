#include "Apps/Offscreen.hpp"
#include <iostream>

using namespace haniya;
namespace fs = std::filesystem;

// Compare the CPU editor's geometric hit test against the GPU scene pass.
// Reject edge pixels: an exact raster edge can differ by a subpixel.
void compare(Scene scene, const fs::path& file) {
    Simulation game(std::move(scene));
    game.step({-1,0});
    const auto& world = game.world();
    RenderAssets editor(world,file,RenderAssets::Usage::Editor);
    RenderAssets ids(world,file,RenderAssets::Usage::IdMask);
    const auto camera = viewCamera(world.camera);
    Target target;
    {
        Pass pass(target.texture);
        drawObjectIds(world,ids,camera,width,height);
    }
    auto image = LoadImageFromTexture(target.texture.texture);
    if (!IsImageValid(image)) throw std::runtime_error("ID readback failed");
    auto code = [&](int x,int y) { return objectCode(GetImageColor(image,x,height-1-y)); };
    int hits = 0, misses = 0, errors = 0;
    for (int y = 145; y < 395; y += 6) for (int x = 355; x < 605; x += 6) {
        const auto gpu = code(x,y);
        if (code(x-1,y) != gpu || code(x+1,y) != gpu || code(x,y-1) != gpu || code(x,y+1) != gpu) continue;
        const auto cpu = pick(world,editor,camera,width,height,{x+.5f,y+.5f});
        if ((gpu == 1 ? "player" : "") != cpu) ++errors;
        if (gpu) ++hits;
        else ++misses;
    }
    UnloadImage(image);
    if (hits < 50 || misses < 50 || errors)
        throw std::runtime_error(file.string() + ": GPU / editor mismatches " + std::to_string(errors));
}

int main(int argc, char** argv) try {
    if (argc != 2) return 1;
    const fs::path root(argv[1]);
    Window window("Rotated picking",true);
    auto orchard = load(root / "Orchard.json");
    auto actor = orchard.entities.back();
    actor.position = {484,270,0};
    actor.size = {182,136,1};
    actor.rotation = {0,0,33};
    compare(Scene{0,{actor}},root / "Orchard.json");
    Entity box{"player","box",{},{1.7f,2.2f,.8f},{},"#FFFFFF"};
    box.rotation = {-18,25,47};
    Scene scene{0,{box}};
    scene.camera.orthographic = true;
    scene.camera.span = 6;
    compare(scene,root / "Valley.json");
    scene.entities[0].model = "Models/spruce.glb";
    compare(scene,root / "Valley.json");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
