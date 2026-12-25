#pragma once
// What the library knows: pictures packed into pages, clips of them, and the maps of the world. The names that scripts use lead here.
#include <haniya/ext_table.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace kit {
using Entity = std::uint64_t;
using Json = nlohmann::json;
using haniya::ext::ByEntity;
using haniya::ext::call;
using haniya::ext::Row;
using haniya::ext::Table;
using haniya::ext::textColumn;
using haniya::ext::wrong;

struct V2 {
    float x = 0, y = 0;
    bool operator==(const V2&) const = default;
};
inline V2 operator+(V2 a, V2 b) noexcept { return {a.x + b.x, a.y + b.y}; }
inline V2 operator-(V2 a, V2 b) noexcept { return {a.x - b.x, a.y - b.y}; }
inline V2 operator*(V2 a, float s) noexcept { return {a.x * s, a.y * s}; }
inline float cross(V2 a, V2 b) noexcept { return a.x * b.y - a.y * b.x; }
inline float dot(V2 a, V2 b) noexcept { return a.x * b.x + a.y * b.y; }

// As the shader reads it.
struct Frame {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;  // In the page, texels, y down.
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // Where that is around the pivot, texels, y up.
    float page = 0, unit = 1;              // Units of the world in a texel.
    float width = 0, height = 0;           // Of the whole picture, before empty edges were cut away.
    float left = 0, top = 0, right = 0, bottom = 0;  // What keeps its size when the picture is stretched.
    float pivotX = 0, pivotY = 0;          // Texels from the lower left corner of the whole picture.
    float tile = 0, spare = 0;             // Whether it goes on beyond its edges.
};
static_assert(sizeof(Frame) == 80);

struct Atlas {
    std::string key;  // Its frames are the data of <key>.frames.
    std::uint64_t version = 0;
    std::vector<Frame> frames;
    std::vector<std::string> names;
    std::uint32_t pageWidth = 0, pageHeight = 0, pages = 0;
    float reach = 0;                  // How far the largest frame goes from its pivot, in units.
    std::uint32_t changes = 0;        // Of `frames` since they were loaded, by tiles that move.
};

struct Spot { std::uint32_t atlas = 0, frame = 0; };  // Atlases count from 0.

struct Clip {
    std::string name;
    std::vector<std::string> images;
    std::vector<float> ends;          // When each picture ends, in seconds.
    std::vector<std::pair<std::uint32_t, std::string>> cues;
    bool loops = true;
    std::vector<Spot> spots;          // Of the images, once they are there.
};

struct Hash {
    std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
    using is_transparent = void;
};
template<class T> using ByName = std::unordered_map<std::string, T, Hash, std::equal_to<>>;

class Maps;
class Lights;

class Kit {
public:
    explicit Kit(const HaniyaHostApi* api);
    ~Kit();

    haniya::ext::Host host;
    // Told at the top level of files.
    void atlas(const std::string& key);
    void clip(const std::string& name, const std::string& what);
    void material(std::uint32_t atlas, const std::string& look, std::uint64_t handle) { materials[std::to_string(atlas) + "/" + look] = handle; }
    // What a name stands for. `who` is for the message.
    const Spot& spot(std::string_view image) const;
    const Spot* findSpot(std::string_view image) const;

    // Systems.
    void load(const HaniyaSystemCtx* ctx);      // What was loaded or made anew.
    void animate(const HaniyaSystemCtx* ctx);   // Clips go on, and sprites show what they should.

    std::vector<std::unique_ptr<Atlas>> atlases;
    ByName<Spot> spots;
    ByName<Clip> clips;
    ByName<std::uint64_t> materials;            // "<atlas>/<look>"
    std::uint64_t quad = 0;                     // The mesh of all sprites.
    std::unique_ptr<Maps> maps;
    std::unique_ptr<Lights> lights;

    // Sprites without a MeshInstance, which the script adds: what it takes.
    struct Bare { Entity entity; std::uint32_t atlas; std::string look; float params[4], color[4]; std::uint32_t layers; };
    std::vector<Bare> bare;
    std::vector<std::pair<Entity, std::string>> followed;  // Animations that ended, and the clip that comes next.
    std::int32_t lit = 1;                       // Layers that lamps light; what is in none of them looks as if there was no night.
    float reach = 0;                            // Of anything that is drawn larger than it is, in units.
    double milliseconds = 0;
    std::uint32_t frame(Entity entity, std::string& clip, float& time) const;  // Of a sprite; for questions.
    void forget();

    Table sprites, animations;
    struct Answers { std::string text; std::vector<float> numbers; std::vector<double> counts; std::vector<std::uint32_t> whole; std::vector<std::int32_t> cells; std::vector<std::uint64_t> entities; } answers;

private:
    void advance(const HaniyaSystemCtx* ctx);
    void read(const HaniyaSystemCtx* ctx, Atlas& a, std::uint32_t index);
    struct Shown { Entity entity = 0; Spot spot; bool dressed = false; };
    ByEntity<Shown> shown_;
    std::uint64_t structure_ = ~0ull;
    std::int32_t litBefore_ = 1;
    bool renewed_ = false;                      // Names may stand for something else.
};

namespace SpriteColumn { enum : std::size_t { Image, Look, FlipX, FlipY, Size, Fill, Color, Layers, Glow }; }
namespace AnimationColumn { enum : std::size_t { Clip, Time, Speed, Playing, Then }; }

std::int32_t registerAtlas(const haniya::ext::Host& host, HaniyaExtError* err);
std::int32_t registerMapFunctions(Kit& kit, HaniyaExtError* err);

// As caught, for what reads JSON.
template<class Run> std::int32_t safely(HaniyaExtError* err, Run&& run) {
    return haniya::ext::caught(err, [&] {
        try {
            run();
        } catch (const Json::exception& e) {
            wrong(e.what(), HANIYA_EXT_CORRUPT);
        }
    });
}

// Arguments of functions that scripts call; src/ is the only caller, so what is wrong here is a mistake of the package.
struct Args {
    const HaniyaValue* all;
    std::uint32_t count;
    const HaniyaValue& at(std::uint32_t i) const {
        if (i >= count) wrong("an argument is missing");
        return all[i];
    }
    double number(std::uint32_t i) const {
        if (at(i).kind == HANIYA_ARG_BOOL) return at(i).as.b;
        if (at(i).kind != HANIYA_ARG_F64) wrong("expected a number");
        return at(i).as.f64;
    }
    std::int32_t whole(std::uint32_t i) const { return std::int32_t(number(i)); }
    std::string text(std::uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_STRING) wrong("expected text");
        return {at(i).as.str.ptr, at(i).as.str.len};
    }
    std::uint64_t entity(std::uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_U64) wrong("expected an entity");
        return at(i).as.u64;
    }
    template<class T> std::span<const T> span(std::uint32_t i) const {
        std::span<const T> out;
        if (!haniya::ext::asSpan(at(i), out)) wrong("expected a TypedArray of another type");
        return out;
    }
};
using Fn = void (*)(Kit&, const Args&, HaniyaValue& out);
template<Fn fn> std::int32_t run(void* user, const HaniyaValue* args, std::uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return safely(err, [&] { fn(*static_cast<Kit*>(user), {args, count}, *out); });
}
struct Entry { const char *name, *signature; HaniyaTsNativeFn fn; };
inline std::int32_t registerAll(Kit& kit, std::span<const Entry> all, HaniyaExtError* err) {
    for (const auto& f : all)
        if (const auto code = kit.host.registerFunction(f.name, f.signature, f.fn, &kit, err)) return code;
    return HANIYA_EXT_OK;
}
}
