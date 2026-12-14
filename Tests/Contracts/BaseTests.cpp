#include <haniya/base/Version.hpp>
#include <haniya/base/Bytes.hpp>
#include <haniya/base/Id.hpp>
#include <concepts>
#include <map>
#include <stdexcept>

using namespace haniya::base;
template<class A, class B> concept Comparable = requires(A a,B b) { a == b; };
static_assert(!Comparable<ObjectId,AssetId> && !Comparable<ProjectId,SceneId>);
static_assert(!std::default_initializable<ObjectId>);
static_assert(sizeof(ObjectId)==16);
static_assert(!EntityHandle{}.valid());
static_assert(!EntityHandle{1,0,UINT32_MAX}.recycled());
static_assert(EntityHandle{1,0,1}.recycled()==EntityHandle{1,0,2});
static_assert(!Tick{UINT64_MAX}.next() && Tick{}.next()==Tick{1});

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while(false)

int main() {
    CHECK(contractVersion()==1);
    const std::string text="0123456789abcdef0123456789abcdef";
    CHECK(std::get<SceneId>(parseId<SceneId>(text,"scene")).text()==text);
    for (auto input : {std::string{},std::string(32,'0'),text+"0",text.substr(1),
                       std::string(32,'G'),std::string(32,'A')}) {
        const auto failure = parseId<ObjectId>(input,"object.id");
        std::map<std::string,std::string> fields;
        writeError(std::get<Error>(failure),[&](auto key,auto value){fields.emplace(key,value);});
        CHECK(fields.at("code")=="id.invalid");
        CHECK(fields.at("path")=="object.id" && !fields.at("message").empty());
    }
    std::array<std::byte,4> data{};
    CHECK(std::get<Bytes>(slice(data,1,2,"mesh")).data()==data.data()+1);
    CHECK(std::get<Bytes>(slice(data,4,0,"mesh")).empty());
    CHECK(std::get<Error>(slice(data,2,3,"mesh")).code==ErrorCode::OutOfRange);
    CHECK(std::holds_alternative<Error>(slice(data,SIZE_MAX,0,"mesh")));
    CHECK(std::holds_alternative<Error>(slice(data,1,SIZE_MAX,"mesh")));
}
