#include <haniya/authoring/Journal.hpp>
#include <nlohmann/json.hpp>
#include <fstream>
#include <cstdint>
#include <cstdio>
#include <random>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace haniya::authoring {
namespace fs=std::filesystem;
using Json=nlohmann::json;

struct DocumentLock::Lock {
#ifdef _WIN32
    HANDLE file;
    explicit Lock(const fs::path& path) {
        file=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file==INVALID_HANDLE_VALUE) throw std::runtime_error("project lock unavailable");
    }
    ~Lock() { CloseHandle(file); }
#else
    int fd;
    explicit Lock(const fs::path& path) {
        fd=::open(path.c_str(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
        if (fd<0) throw std::runtime_error("cannot open project lock");
        if (flock(fd,LOCK_EX|LOCK_NB)!=0) {
            close(fd);
            throw std::runtime_error("project lock unavailable");
        }
    }
    ~Lock() { close(fd); }
#endif
};

namespace {
constexpr auto journal=".haniya-author.pending";

fs::path target(const fs::path& root,const std::string& name) {
    // A scene may have any name below the project, as for the game. Journals can come from anywhere, so not beyond it.
    const fs::path path(std::u8string(name.begin(),name.end()));
    if (name!="project.haniya" &&
        (!name.ends_with(".json") || name.find('\\')!=std::string::npos || path.is_absolute() || path.has_root_path() ||
         path.lexically_normal()!=path || *path.begin()==".."))
        throw std::invalid_argument("unexpected author path: "+name);
    const auto file=root/fs::path(path).make_preferred();
    if (fs::canonical(file)!=file || !fs::is_regular_file(file) || fs::hard_link_count(file)!=1)
        throw std::runtime_error("not an independent project file: "+name);
    return file;
}

std::string read(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    in.exceptions(std::ios::badbit|std::ios::failbit);
    std::string bytes(fs::file_size(file),'\0');
    in.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    return bytes;
}

void replace(const fs::path& path,const std::string& bytes) {
    auto temp=path;
    temp += ".tmp."+std::to_string(std::random_device{}());
#ifdef _WIN32
    std::FILE* stream=nullptr;
    _wfopen_s(&stream,temp.c_str(),L"wbx");
#else
    auto* stream=std::fopen(temp.c_str(),"wbx");
#endif
    if (!stream) throw std::runtime_error("cannot stage author file");
    const bool ok=std::fwrite(bytes.data(),1,bytes.size(),stream)==bytes.size() &&
                  std::fflush(stream)==0;
    const bool closed=std::fclose(stream)==0;
    try {
        if (!ok || !closed) throw std::runtime_error("failed staging author file");
#ifdef _WIN32
        if (!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("failed replacing author file");
#else
        fs::rename(temp,path);
#endif
    } catch (...) {
        std::error_code ec;
        fs::remove(temp,ec);
        throw;
    }
}

void checkPair(const std::string& name,const std::string& before,const std::string& after) {
    const auto a=Json::parse(before),b=Json::parse(after);
    // A manifest that games read too says "format" where the earlier form said "version".
    const bool shared=name=="project.haniya" && a.contains("format");
    const auto key=name!="project.haniya" ? "sceneId" : shared ? "id" : "projectId";
    const auto version=shared ? "format" : "version";
    if (a.at(version)!=2 || b.at(version)!=2 || !a.at(key).is_string() ||
        a.at(key)!=b.at(key)) throw std::invalid_argument("document identity changed");
    if (name!="project.haniya") {
        if (!a.at("revision").is_number_unsigned() ||
            !b.at("revision").is_number_unsigned() ||
            a.at("revision").get<std::uint64_t>()==UINT64_MAX ||
            b.at("revision")!=a.at("revision").get<std::uint64_t>()+1)
            throw std::invalid_argument("invalid scene revision");
    }
}
}

DocumentLock::DocumentLock(const fs::path& directory)
    :root_(fs::canonical(directory)),lock_(new Lock(root_/".haniya-author.lock")) {}
DocumentLock::~DocumentLock() { delete lock_; }
bool DocumentLock::pending() const { return fs::exists(root_/journal); }

void DocumentLock::recover() {
    if (!pending()) return;
    const auto file=root_/journal;
    if (fs::canonical(file)!=file) throw std::runtime_error("invalid journal location");
    const auto record=Json::parse(read(file));
    const auto before=record.at("before").get<Documents>();
    const auto after=record.at("after").get<Documents>();
    if (record.at("format")!=1 || before.size()!=after.size() || before.empty())
        throw std::runtime_error("invalid project journal");
    const auto& desired=record.at("committed").get<bool>() ? after : before;
    // A foreign edit on any path stops recovery before the first replacement.
    auto verify=[&](const std::string& name) {
        auto bytes=read(target(root_,name));
        if (bytes!=before.at(name) && bytes!=after.at(name))
            throw std::runtime_error("external edit during recovery: "+name);
        return bytes;
    };
    for (const auto& [name,bytes]:before) {
        checkPair(name,bytes,after.at(name));
        verify(name);
    }
    for (const auto& [name,bytes]:desired)
        if (verify(name)!=bytes) replace(target(root_,name),bytes);
    fs::remove(file);
}

void DocumentLock::publish(const Documents& expected,const Documents& replacement,
                           const FaultHook& checkpoint) {
    if (pending()) throw std::runtime_error("recovery required");
    if (expected.empty() || expected.size()!=replacement.size())
        throw std::invalid_argument("invalid document set");
    for (const auto& [name,bytes]:expected) {
        if (read(target(root_,name))!=bytes) throw std::runtime_error("revision.conflict: "+name);
        checkPair(name,bytes,replacement.at(name));
    }
    const auto file=root_/journal;
    Json record={{"format",1},{"before",expected},{"after",replacement},{"committed",false}};
    replace(file,record.dump());
    if (checkpoint) checkpoint("prepared");
    for (const auto& [name,bytes]:replacement) {
        auto path=target(root_,name);
        if (read(path)!=expected.at(name)) throw std::runtime_error("input.changed: "+name);
        replace(path,bytes);
        if (checkpoint) checkpoint(name);
    }
    for (const auto& [name,bytes]:replacement)
        if (read(target(root_,name))!=bytes) throw std::runtime_error("input.changed: "+name);
    record["committed"]=true;
    replace(file,record.dump());
    if (checkpoint) checkpoint("committed");
    std::error_code ignored;
    fs::remove(file,ignored);
}
}
