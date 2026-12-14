#include "Apps/Studio/Session.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>

using namespace haniya;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

struct Folder {
    fs::path path = fs::temp_directory_path() /
        ("haniya-studio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Folder() { CHECK(fs::create_directory(path)); }
    ~Folder() { std::error_code ec; fs::remove_all(path,ec); }
};

int main() try {
    Folder folder;
    const auto file = folder.path / "test.json";
    save(file,{});
    studio::Session s(file);
    CHECK(!s.dirty() && !s.selection());
    s.add("box");
    const auto root = s.selected();
    s.change({{"position",{2,0,0}}});
    s.add("sphere");
    const auto child = s.selected();
    s.reparent(root);
    CHECK(s.rows().size() == 2 && s.rows()[1].depth == 1);
    CHECK(s.selection()->position[0] == -2 && s.view().entities[1].position[0] == 0);
    s.select(root);
    bool rejected = false;
    try { s.remove(); } catch (const std::invalid_argument&) { rejected = true; }
    CHECK(rejected && s.rows().size() == 2);
    s.select(child);
    s.save();
    CHECK(!s.dirty() && load(file).revision == 1);
    s.duplicate();
    CHECK(s.dirty() && s.selected() != child && s.selection()->parent == root);
    s.undo();
    CHECK(!s.dirty() && s.selected() == child);
    s.redo();
    CHECK(s.dirty() && s.rows().size() == 3);
    s.remove();
    CHECK(s.selected() == root && s.rows().size() == 2);
    s.undo();
    s.change({{"color","#00FF00"}});
    CHECK(!s.canRedo());
    s.save();
    CHECK(load(file).revision == 2 && !s.dirty());
    studio::Session concurrent(file);
    concurrent.add("disc");
    concurrent.save();
    s.undo();
    CHECK(s.dirty());
    bool conflict = false;
    try { s.save(); } catch (const std::runtime_error&) { conflict = true; }
    CHECK(conflict && s.dirty() && load(file).entities.size() == 4);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
