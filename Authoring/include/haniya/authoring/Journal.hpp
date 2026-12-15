#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace haniya::authoring {
using Documents = std::map<std::string,std::string>;
using FaultHook = std::function<void(std::string_view)>;

// Existing v2 author files only. Keep the guard alive across reads.
// Recovery is explicit to avoid modifying files while inspecting a project.
class DocumentLock {
public:
    explicit DocumentLock(const std::filesystem::path& directory);
    ~DocumentLock();
    DocumentLock(const DocumentLock&)=delete;
    DocumentLock& operator=(const DocumentLock&)=delete;
    bool pending() const;
    void recover();
    void publish(const Documents& expected,const Documents& replacement,
                 const FaultHook& checkpoint={});
private:
    std::filesystem::path root_;
    struct Lock;
    Lock* lock_;
};
}
