#pragma once
// For native systems that keep something of their own for every entity with a component, such as a body in a physics
// library: the whole component without a copy, and which rows are new, changed or gone since the last look.
#include <haniya/ext.hpp>
#include <memory>
#include <string>
#include <utility>

namespace haniya::ext {

// Thrown by what is below; caught() turns it into what a system returns.
struct Failure {
    int32_t code;
    std::string message;
};
[[noreturn]] inline void wrong(std::string message, int32_t code = HANIYA_EXT_INVALID_VALUE) { throw Failure{code, std::move(message)}; }
template<class Run> int32_t caught(HaniyaExtError* err, Run&& run) {
    try {
        run();
        return HANIYA_EXT_OK;
    } catch (const Failure& f) {
        return fail(err, static_cast<HaniyaExtStatus>(f.code), f.message);
    }
}
// Calls a function of the engine and throws what it reports: call([&](HaniyaExtError* err) { return ctx->poses(..., err); })
template<class Fn> void call(Fn&& fn) {
    char text[512]{};
    HaniyaExtError err{0, text, sizeof(text)};
    if (const auto code = fn(&err); code != HANIYA_EXT_OK) throw Failure{code, text};
}
inline std::string nameOf(const HaniyaSystemCtx* ctx, uint64_t entity) {
    HaniyaText text{};
    ctx->name(ctx->ctx, entity, &text);
    return {text.data, text.size};
}

// One T for an entity, found by its slot. A T has a member `entity`.
// Bytes as text (base64) and back, for what a package gives to ctx.capture: a WorldState has to survive JSON.
inline constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
inline std::string toText(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const auto left = bytes.size() - i < 3 ? bytes.size() - i : 3;
        uint32_t v = 0;
        for (std::size_t k = 0; k < 3; ++k) v = v << 8 | (k < left ? static_cast<uint8_t>(bytes[i + k]) : 0u);
        for (std::size_t k = 0; k < 4; ++k) out += k <= left ? kBase64[v >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}
inline std::string fromText(std::string_view text) {
    static const auto back = [] {
        std::string all(256, '\xff');
        for (int i = 0; i < 64; ++i) all[static_cast<uint8_t>(kBase64[i])] = static_cast<char>(i);
        return all;
    }();
    std::string out;
    uint32_t v = 0, bits = 0;
    for (const char c : text) {
        if (c == '=') break;
        const char one = back[static_cast<uint8_t>(c)];
        if (one == '\xff') wrong("saved text of a package is damaged", HANIYA_EXT_CORRUPT);
        v = v << 6 | static_cast<uint32_t>(one);
        if ((bits += 6) >= 8) out += static_cast<char>(v >> (bits -= 8) & 255);
    }
    return out;
}

template<class T> class ByEntity {
public:
    T* find(uint64_t entity) const noexcept {
        const auto slot = static_cast<uint32_t>(entity);
        return slot < all_.size() && all_[slot] && all_[slot]->entity == entity ? all_[slot].get() : nullptr;
    }
    // The one of an earlier entity in the same slot must have been taken.
    T& add(uint64_t entity) {
        const auto slot = static_cast<uint32_t>(entity);
        if (slot >= all_.size()) all_.resize(std::max<std::size_t>(slot + std::size_t{1}, all_.size() * 2));
        all_[slot] = std::make_unique<T>();
        all_[slot]->entity = entity;
        return *all_[slot];
    }
    std::unique_ptr<T> take(uint64_t entity) noexcept { return find(entity) ? std::move(all_[static_cast<uint32_t>(entity)]) : nullptr; }
    template<class Fn> void each(Fn&& fn) {
        for (auto& one : all_) if (one) fn(*one);
    }
    void clear() { all_.clear(); }

private:
    std::vector<std::unique_ptr<T>> all_;
};

enum class Row : uint8_t { Same, Changed, New };

struct Column {
    const char* name;
    HaniyaDType type = HANIYA_DTYPE_F32;
    uint32_t width = 1;    // Of a vector.
    bool write = false;    // Among the writes of the system.
    bool text = false;
};
constexpr Column textColumn(const char* name) { return {name, HANIYA_DTYPE_U8, 1, false, true}; }

class Table {
public:
    Table(const char* component, std::initializer_list<Column> columns) : component_(component) {
        for (const auto& c : columns) all_.push_back({c, {}, {}, nullptr, nullptr});
    }

    // Everything else is valid from here until the system returns. Throws Failure.
    void read(const HaniyaSystemCtx* ctx) {
        const uint64_t* list = nullptr;
        std::size_t count = 0;
        call([&](HaniyaExtError* err) { return ctx->entities(ctx->ctx, component_, &list, &count, err); });
        for (auto& c : all_) {
            if (c.is.text) {
                uint64_t version = 0;
                call([&](HaniyaExtError* err) { return ctx->text_version(ctx->ctx, component_, c.is.name, &version, err); });
                c.texts = nullptr;
                if (version == c.version) continue;
                std::size_t n = 0;
                call([&](HaniyaExtError* err) { return ctx->texts(ctx->ctx, component_, c.is.name, &c.texts, &n, err); });
                c.version = version;
                continue;
            }
            HaniyaMutBufferView view{};
            call([&](HaniyaExtError* err) { return ctx->query_column(ctx->ctx, component_, c.is.name, c.is.write, &view, err); });
            if (view.dtype != static_cast<uint32_t>(c.is.type) || view.count != count * c.is.width)
                wrong(std::string(component_) + "." + c.is.name + " has another type than the library expects");
            c.live = static_cast<uint8_t*>(view.data);
        }
        gone_.clear();
        states_.assign(count, Row::Same);
        fields_.assign(count, 0);
        if (count == entities_.size() && (!count || std::memcmp(list, entities_.data(), count * sizeof(*list)) == 0)) compare();
        else rebuild(list, count);
    }
    std::size_t size() const noexcept { return entities_.size(); }
    const std::vector<uint64_t>& entities() const noexcept { return entities_; }
    uint64_t entity(std::size_t row) const noexcept { return entities_[row]; }
    // The row of an entity, or -1.
    int64_t row(uint64_t entity) const noexcept {
        const auto slot = static_cast<uint32_t>(entity);
        if (slot >= rows_.size() || !rows_[slot]) return -1;
        const auto row = rows_[slot] - 1;
        return entities_[row] == entity ? static_cast<int64_t>(row) : -1;
    }
    Row state(std::size_t row) const noexcept { return states_[row]; }
    const std::vector<uint64_t>& gone() const noexcept { return gone_; }
    // Whether one of these fields is among what changed; only while state(row) is Changed.
    template<class... Columns> bool changed(std::size_t row, Columns... columns) const noexcept { return (fields_[row] & (bit(columns) | ...)) != 0; }

    template<class T> const T* at(std::size_t column, std::size_t row) const noexcept {
        return reinterpret_cast<const T*>(all_[column].live) + row * all_[column].is.width;
    }
    float number(std::size_t column, std::size_t row) const noexcept { return *at<float>(column, row); }
    bool flag(std::size_t column, std::size_t row) const noexcept { return *at<uint8_t>(column, row) != 0; }
    std::string_view text(std::size_t column, std::size_t row) const noexcept { return all_[column].kept[row]; }
    // Stores what the system computed; the next read does not take it for a change by the game.
    template<class T> void set(std::size_t column, std::size_t row, const T* values) noexcept {
        auto& c = all_[column];
        const auto bytes = c.is.width * sizeof(T);
        std::memcpy(c.live + row * bytes, values, bytes);
        std::memcpy(c.bytes.data() + row * bytes, values, bytes);
    }
    void set(std::size_t column, std::size_t row, float value) noexcept { set(column, row, &value); }
    void set(std::size_t column, std::size_t row, bool value) noexcept {
        const uint8_t byte = value;
        set(column, row, &byte);
    }
    // Every row is New at the next read.
    void forget() {
        entities_.clear(), rows_.clear(), states_.clear(), gone_.clear(), fields_.clear();
        for (auto& c : all_) c.bytes.clear(), c.kept.clear(), c.version = 0;
    }

    // All that this table knows, for a package that saves what it does: after load, the next read finds what the game changed since
    // it was saved, as the next read of the saved table would. put(entity) turns an entity into a number, which get turns back into the
    // entity that it is now, or 0.
    template<class Put> void save(std::string& to, Put&& put) const {
        const auto number = [&](uint64_t v) { to.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
        number(size());
        for (const auto entity : entities_) number(put(entity));
        for (const auto& c : all_) {
            if (c.is.text)
                for (const auto& text : c.kept) number(text.size()), to += text;
            else if (c.is.type == HANIYA_DTYPE_U64)
                for (std::size_t row = 0; row < size(); ++row) number(put(reinterpret_cast<const uint64_t*>(c.bytes.data())[row]));
            else to.append(reinterpret_cast<const char*>(c.bytes.data()), c.bytes.size());
        }
    }
    template<class Get> void load(std::string_view& from, Get&& get) {
        const auto take = [&](std::size_t bytes) {
            if (from.size() < bytes) wrong("a saved table of a package is damaged", HANIYA_EXT_CORRUPT);
            const auto out = from.substr(0, bytes);
            from.remove_prefix(bytes);
            return out;
        };
        const auto number = [&] {
            uint64_t v = 0;
            std::memcpy(&v, take(sizeof(v)).data(), sizeof(v));
            return v;
        };
        const auto count = static_cast<std::size_t>(number());
        std::vector<uint64_t> list;
        std::vector<std::size_t> rows;  // Of those that are still there.
        for (std::size_t row = 0; row < count; ++row)
            if (const auto entity = get(number())) list.push_back(entity), rows.push_back(row);
        forget();
        for (auto& c : all_) {
            if (c.is.text) {
                std::vector<std::string_view> all;
                for (std::size_t row = 0; row < count; ++row) all.push_back(take(static_cast<std::size_t>(number())));
                for (const auto row : rows) c.kept.emplace_back(all[row]);
                continue;
            }
            const auto each = stride(c);
            std::string pointers;
            auto all = take(count * each);
            if (c.is.type == HANIYA_DTYPE_U64) {
                for (std::size_t row = 0; row < count; ++row) {
                    uint64_t v = 0;
                    std::memcpy(&v, all.data() + row * each, each);
                    v = get(v);
                    pointers.append(reinterpret_cast<const char*>(&v), each);
                }
                all = pointers;
            }
            for (const auto row : rows) {
                const auto one = all.substr(row * each, each);
                c.bytes.insert(c.bytes.end(), one.begin(), one.end());
            }
        }
        entities_ = std::move(list);
        for (std::size_t row = 0; row < size(); ++row) {
            const auto slot = static_cast<uint32_t>(entities_[row]);
            if (slot >= rows_.size()) rows_.resize(std::max<std::size_t>(slot + std::size_t{1}, rows_.size() * 2));
            rows_[slot] = static_cast<uint32_t>(row + 1);
        }
    }

private:
    struct Kept {
        Column is;
        std::vector<uint8_t> bytes;
        std::vector<std::string> kept;
        uint8_t* live;
        const HaniyaText* texts;   // None when they are those that are kept.
        uint64_t version = 0;
    };
    static std::size_t stride(const Kept& c) noexcept {
        constexpr std::size_t sizes[]{4, 8, 4, 4, 1, 8};
        return sizes[c.is.type] * c.is.width;
    }
    void note(std::size_t row, std::size_t column) {
        if (states_[row] == Row::New) return;
        states_[row] = Row::Changed;
        fields_[row] |= bit(column);
    }
    static constexpr uint64_t bit(std::size_t column) noexcept { return uint64_t{1} << std::min<std::size_t>(column, 63); }  // Later ones share the last.
    void compare() {
        for (std::size_t i = 0; i < all_.size(); ++i) {
            auto& c = all_[i];
            if (c.is.text) {
                for (std::size_t row = 0; c.texts && row < size(); ++row) {
                    const std::string_view now{c.texts[row].data, c.texts[row].size};
                    if (c.kept[row] != now) c.kept[row] = now, note(row, i);
                }
                continue;
            }
            const auto each = stride(c);
            if (c.bytes.empty() || std::memcmp(c.bytes.data(), c.live, c.bytes.size()) == 0) continue;
            for (std::size_t row = 0; row < size(); ++row) {
                if (std::memcmp(&c.bytes[row * each], c.live + row * each, each) == 0) continue;
                std::memcpy(&c.bytes[row * each], c.live + row * each, each);
                note(row, i);
            }
        }
    }
    void rebuild(const uint64_t* list, std::size_t count) {
        const auto before = std::move(entities_);
        entities_.assign(list, list + count);
        std::vector<int64_t> from(count);
        for (std::size_t row = 0; row < count; ++row) {
            const auto slot = static_cast<uint32_t>(list[row]);
            from[row] = slot < rows_.size() && rows_[slot] && before[rows_[slot] - 1] == list[row] ? static_cast<int64_t>(rows_[slot]) - 1 : -1;
            if (from[row] < 0) states_[row] = Row::New;
        }
        for (const auto entity : before) rows_[static_cast<uint32_t>(entity)] = 0;
        for (std::size_t row = 0; row < count; ++row) {
            const auto slot = static_cast<uint32_t>(list[row]);
            if (slot >= rows_.size()) rows_.resize(std::max<std::size_t>(slot + std::size_t{1}, rows_.size() * 2));
            rows_[slot] = static_cast<uint32_t>(row + 1);
        }
        for (const auto entity : before)
            if (this->row(entity) < 0) gone_.push_back(entity);
        for (std::size_t i = 0; i < all_.size(); ++i) {
            auto& c = all_[i];
            if (c.is.text) {
                std::vector<std::string> fresh(count);
                for (std::size_t row = 0; row < count; ++row) {
                    fresh[row].assign(c.texts[row].data, c.texts[row].size);
                    if (from[row] >= 0 && fresh[row] != c.kept[static_cast<std::size_t>(from[row])]) note(row, i);
                }
                c.kept = std::move(fresh);
                continue;
            }
            const auto each = stride(c);
            for (std::size_t row = 0; row < count; ++row)
                if (from[row] >= 0 && std::memcmp(&c.bytes[static_cast<std::size_t>(from[row]) * each], c.live + row * each, each) != 0) note(row, i);
            c.bytes.assign(c.live, c.live + count * each);
        }
    }

    const char* component_;
    std::vector<Kept> all_;
    std::vector<uint64_t> entities_, gone_;
    std::vector<uint32_t> rows_;  // Slot of an entity -> row + 1.
    std::vector<Row> states_;
    std::vector<uint64_t> fields_;
};
}  // namespace haniya::ext
