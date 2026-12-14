#include "Apps/Studio/Dispatch.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <random>
#include <thread>

using namespace std::chrono_literals;
using haniya::studio::Dispatch;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

static int fake(int argc,char** argv) {
    std::string output;
    for (int i=2;i+1<argc;++i)
        if (std::string(argv[i])=="--output-last-message") output=argv[i+1];
    if (output.empty() || !fs::exists("request.json")) return 9;
    std::string mode;
    std::ifstream("mode") >> mode;
    if (mode=="fail") return 17;
    if (mode=="race") std::ofstream("proposal.json") << "external";
    std::this_thread::sleep_for(100ms);
    std::ofstream(output) << (mode=="bad" ? "not JSON" : R"({"revision":4,"actions":[{"op":"inspect"}]})");
    return 0;
}

int main(int argc,char** argv) try {
    if (argc>1 && std::string(argv[1])=="exec") return fake(argc,argv);
    auto dir=fs::temp_directory_path()/("dispatch test "+std::to_string(std::random_device{}()));
    CHECK(fs::create_directory(dir));
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path,ec); }
    } cleanup{dir};
    std::ofstream(dir/"request.json") << R"({"revision":4})";
    for (auto file : {"before.scene.json","annotated.png","crop.png"}) std::ofstream(dir/file) << "{}";
    Dispatch dispatch;
    auto invoke=[&](std::string mode) {
        std::ofstream(dir/"mode") << mode;
        dispatch.start(fs::absolute(argv[0]),dir);
        auto deadline=std::chrono::steady_clock::now()+10s;
        std::string result;
        while ((result=dispatch.poll()).empty()) {
            CHECK(std::chrono::steady_clock::now()<deadline);
            std::this_thread::sleep_for(10ms);
        }
        CHECK(!dispatch.busy() && dispatch.poll().empty());
        return result;
    };
    auto proposal=dir/"proposal.json";
    CHECK(invoke("fail").find("17")!=std::string::npos);
    CHECK(invoke("bad")!="ready" && !fs::exists(proposal));
    CHECK(invoke("race")!="ready");
    CHECK(invoke("success")!="ready");
    std::string contents;
    std::ifstream(proposal) >> contents;
    CHECK(contents=="external");
    fs::remove(proposal);
    CHECK(invoke("success")=="ready");
    std::ifstream(proposal) >> contents;
    CHECK(contents.find("inspect")!=std::string::npos);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
