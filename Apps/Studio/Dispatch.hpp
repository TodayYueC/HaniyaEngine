#pragma once
#include <filesystem>
#include <future>
#include <stop_token>
#include <string>

namespace haniya::studio {
class Dispatch {
public:
    Dispatch();
    ~Dispatch();
    static std::filesystem::path detect();
    void start(const std::filesystem::path& executable, const std::filesystem::path& taskDir);
    bool busy() const;
    std::string poll();
private:
    std::stop_source cancel;
    std::future<std::string> result;
};
}
