// package.haniya: what is refused and why, versions, and which packages a project gets.
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Project.hpp>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace haniya;
using runtime::Package;
namespace fs = std::filesystem;

namespace {
void need(bool good, const std::string& what) { if (!good) throw std::runtime_error(what); }

struct Bench {
    fs::path root = fs::temp_directory_path() / "haniya-package-rules";
    fs::path engine = root / "engine";
    Bench() { fs::remove_all(root); }
    ~Bench() { std::error_code ec; fs::remove_all(root, ec); }

    void put(const fs::path& in, const std::string& name, const std::string& version, const std::string& more = {}, const std::string& use = "runtime") const {
        const auto folder = in / name;
        fs::create_directories(folder / "src");
        std::ofstream(folder / "src/index.ts") << "\n";
        std::ofstream(folder / "LICENSE") << "x\n";
        std::ofstream(folder / "package.haniya") << R"({"format": 1, "name": ")" << name << R"(", "version": ")" << version << R"(", "summary": "s", "use": ")" << use
                                                 << R"(", "entry": "src/index.ts", "license": "MIT", "licenses": ["LICENSE"])" << more << "}";
    }
    std::string names(const std::map<std::string, std::string>& wanted) const {
        auto found = runtime::resolvePackages(root / "game", wanted, engine);
        if (auto* error = std::get_if<base::Error>(&found)) return error->path + ": " + error->message;
        std::string out;
        for (const auto& p : std::get<0>(found)) out += p.name + "=" + p.version + " ";
        return out;
    }
    void refuses(const std::map<std::string, std::string>& wanted, std::initializer_list<const char*> says) const {
        const auto text = names(wanted);
        for (const char* each : says) need(text.find(each) != text.npos, "expected \"" + std::string(each) + "\" in: " + text);
    }
};

void versions() {
    const struct { const char *version, *range; bool in; } cases[] = {
        {"1.4.2", "*", true}, {"1.4.2", "1", true}, {"2.0.0", "1", false}, {"1.4.2", "1.4", true}, {"1.5.0", "1.4", false}, {"1.4.2", "1.4.2", true}, {"1.4.3", "1.4.2", false},
        {"1.9.0", "^1.4.2", true}, {"1.4.1", "^1.4.2", false}, {"2.0.0", "^1.4.2", false}, {"0.2.9", "^0.2.4", true}, {"0.3.0", "^0.2.4", false}, {"0.0.4", "^0.0.3", false},
        {"1.4.9", "~1.4.2", true}, {"1.5.0", "~1.4.2", false}, {"1.9.0", "~1", true}, {"7.0.0", ">=1.2", true}, {"1.1.9", ">=1.2", false}, {"0.9.0", "^0", true}, {"1.0.0", "^0", false}};
    for (const auto& c : cases) need(runtime::inRange(c.version, c.range) == c.in, std::string(c.version) + " in " + c.range);
    for (const char* wrong : {"", "x", "1.", "^", "1.2.3.4", "1.2-beta", "> 1", "latest"}) need(!runtime::isRange(wrong), std::string("a range: ") + wrong);
}

void resolving() {
    const Bench b;
    b.put(b.engine, "base", "1.3.0");
    b.put(b.engine, "left", "1.0.0", R"(, "dependencies": {"base": "^1.0"})");
    b.put(b.engine, "right", "1.0.0", R"(, "dependencies": {"base": "1.2", "left": "*"})");
    b.put(b.engine, "maker", "1.0.0", R"(, "dependencies": {"base": "*"})", "build");
    b.put(b.engine, "leaning", "1.0.0", R"(, "dependencies": {"maker": "*"})");
    b.put(b.engine, "one", "1.0.0", R"(, "dependencies": {"two": "*"})");
    b.put(b.engine, "two", "1.0.0", R"(, "dependencies": {"three": "*"})");
    b.put(b.engine, "three", "1.0.0", R"(, "dependencies": {"one": "*"})");
    b.put(b.engine, "old", "1.0.0", R"(, "library": "old", "abi": 1)");
    b.put(b.engine, "typo", "1.0.0", R"(, "librarys": "x")");
    need(b.names({}).empty(), "a project without packages has some");
    need(b.names({{"left", "1"}}) == "base=1.3.0 left=1.0.0 ", "what a package needs comes first: " + b.names({{"left", "1"}}));
    need(b.names({{"maker", "*"}, {"left", "*"}}) == "base=1.3.0 left=1.0.0 maker=1.0.0 ", "shared packages come once");
    b.refuses({{"left", "1"}, {"right", "1"}}, {"packages.base", "is 1.3.0 in ", "left 1.0.0 wants ^1.0", "right 1.0.0 wants 1.2"});
    b.refuses({{"base", "^2"}}, {"packages.base", "project.haniya wants ^2"});
    b.refuses({{"one", "*"}}, {"in a circle: one -> two -> three -> one"});
    b.refuses({{"leaning", "*"}}, {"depends on maker, which only builds have"});
    b.refuses({{"nobody", "*"}}, {"there is no such package, which project.haniya wants", "base, "});
    b.refuses({{"old", "*"}}, {"abi: is 1, but this engine has "});
    b.refuses({{"typo", "*"}}, {"librarys", "unknown setting"});
    // The project's own copy is used instead of the engine's.
    b.put(b.root / "game/Packages", "base", "1.2.7");
    need(b.names({{"left", "1"}, {"right", "1"}}) == "base=1.2.7 left=1.0.0 right=1.0.0 ", "the copy of the project does not count");
}

void broken() {
    const Bench b;
    const auto refused = [&](const std::string& text, const char* says) {
        const auto folder = b.engine / "it";
        fs::create_directories(folder / "src");
        std::ofstream(folder / "src/index.ts") << "\n";
        std::ofstream(folder / "LICENSE") << "x\n";
        std::ofstream(folder / "package.haniya") << text;
        const auto all = runtime::packagesIn(b.engine);
        const auto* error = std::get_if<base::Error>(&all.begin()->second);
        need(error && (error->path + ": " + error->message).find(says) != std::string::npos, std::string("expected ") + says + ": " + (error ? error->path + ": " + error->message : "no error"));
    };
    const std::string head = R"({"format": 1, "name": "it", "version": "1.0.0", "summary": "s", "license": "MIT")", rest = R"(, "entry": "src/index.ts", "licenses": ["LICENSE"]})";
    refused("{", "no JSON object");
    refused(head + R"(, "use": "sometimes")" + rest, "use: expected \"runtime\"");
    refused(head + R"(, "use": "build", "licenses": ["LICENSE"]})", "neither a library nor an entry");
    refused(head + R"(, "use": "build", "entry": "src/index.ts"})", "name at least one file");
    refused(head + R"(, "use": "build", "entry": "src/index.ts", "licenses": ["../LICENSE"]})", "below the folder");
    refused(head + R"(, "use": "build", "entry": "src/none.ts", "licenses": ["LICENSE"]})", "src/none.ts does not exist");
    refused(head + R"(, "use": "build", "library": "it")" + rest, "abi: a library needs");
    refused(head + R"(, "use": "build", "dependencies": {"x": "newest"})" + rest, "dependencies.x");
    refused(R"({"format": 1, "name": "My Kit", "version": "1.0.0", "summary": "s", "license": "MIT", "use": "build")" + rest, "name: expected small letters");
}
}  // namespace

int main() {
    try {
        versions();
        resolving();
        broken();
        std::cout << "package rules ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
