#include <haniya/authoring/Journal.hpp>
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <iostream>

using namespace haniya::authoring;
int main(int argc,char** argv) try {
    if (argc!=3) return 2;
    int stop=std::stoi(argv[2]);
    auto request=nlohmann::json::parse(std::cin);
    auto before=request.at("before").get<Documents>();
    auto after=request.at("after").get<Documents>();
    DocumentLock lock(argv[1]);
    int n=0;
    lock.publish(before,after,[&](std::string_view) {
        if (++n==stop) std::_Exit(77);
    });
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
