#pragma once
// Events that TypeScript, C++ systems and native extensions exchange. All three see the same channel and the same
// checked fields: defineEvent in TS, registerEvent<E> in C++ and register_event in an extension.
#include <haniya/script/Types.hpp>

namespace haniya::script {
// The fields of an event, sorted by name; `kind` and `fallback` as in components.
using EventRow = std::vector<FieldValue>;

// How code that learns event types at run time reaches a channel.
class EventRows {
public:
    virtual ~EventRows() = default;
    const std::vector<FieldDesc>& fields() const noexcept { return fields_; }
    virtual void emitRow(EventRow row) = 0;  // One value per field, of its kind.
    virtual std::vector<EventRow> readRows() = 0;

protected:
    explicit EventRows(std::vector<FieldDesc> fields);
    std::vector<FieldDesc> fields_;
};

// Makes the event known to the simulation. An event that exists already must have the same fields.
[[nodiscard]] Status declareEvent(Simulation& simulation, const std::string& name, std::vector<FieldDesc> fields);
// The event for a system that declared it in reads or writes.
Result<EventRows*> openEvent(world::StepContext& step, std::string_view name, bool write);
std::uint64_t hashRows(const std::vector<EventRow>& a, const std::vector<EventRow>& b);

namespace detail {
template<class T> constexpr FieldKind kindOf() {
    if constexpr (std::is_same_v<T, float>) return FieldKind::F32;
    else if constexpr (std::is_same_v<T, double>) return FieldKind::F64;
    else if constexpr (std::is_same_v<T, std::int32_t>) return FieldKind::I32;
    else if constexpr (std::is_same_v<T, bool>) return FieldKind::Bool;
    else if constexpr (std::is_same_v<T, std::array<float, 2>>) return FieldKind::Vec2;
    else if constexpr (std::is_same_v<T, std::array<float, 3>>) return FieldKind::Vec3;
    else if constexpr (std::is_same_v<T, std::array<float, 4>>) return FieldKind::Vec4;
    else if constexpr (std::is_same_v<T, std::uint64_t>) return FieldKind::Entity;  // As ctx.spawn returns it.
    else if constexpr (std::is_same_v<T, std::string>) return FieldKind::String;
    else static_assert(!sizeof(T), "an event field is float, double, int32_t, bool, array<float, 2..4>, an entity id or a string");
}
}  // namespace detail

template<class E> struct EventField {
    FieldDesc desc;
    std::function<FieldValue(const E&)> get;
    std::function<void(E&, FieldValue&&)> set;
};
template<class E, class T> EventField<E> eventField(std::string name, T E::*member) {
    return {{std::move(name), detail::kindOf<T>(), E{}.*member}, [member](const E& e) { return FieldValue(e.*member); },
            [member](E& e, FieldValue&& v) { e.*member = std::get<T>(std::move(v)); }};
}

// A channel of C++ events that scripts can use too. C++ keeps using step.emit(E{...}) and step.events<E>().
template<class E> class SharedChannel final : public world::detail::Channel<E>, public EventRows {
public:
    SharedChannel(std::string name, std::vector<EventField<E>> fields)
        : world::detail::Channel<E>(std::move(name), false), EventRows(descriptions(sort(fields))), members_(std::move(fields)) {}
    void emitRow(EventRow row) override {
        E event{};
        for (std::size_t i = 0; i < members_.size(); ++i) members_[i].set(event, std::move(row[i]));
        this->emit(std::move(event));
    }
    std::vector<EventRow> readRows() override {
        const auto events = this->read();
        return rows({events.begin(), events.end()});
    }
    std::uint64_t fingerprint() const override { return hashRows(rows(this->current_), rows(this->next_)); }

private:
    static std::vector<EventField<E>>& sort(std::vector<EventField<E>>& fields) {
        std::sort(fields.begin(), fields.end(), [](const auto& a, const auto& b) { return a.desc.name < b.desc.name; });
        return fields;
    }
    static std::vector<FieldDesc> descriptions(const std::vector<EventField<E>>& fields) {
        std::vector<FieldDesc> out;
        for (const auto& f : fields) out.push_back(f.desc);
        return out;
    }
    std::vector<EventRow> rows(const std::vector<E>& events) const {
        std::vector<EventRow> out;
        out.reserve(events.size());
        for (const auto& event : events) {
            auto& row = out.emplace_back();
            for (const auto& member : members_) row.push_back(member.get(event));
        }
        return out;
    }
    std::vector<EventField<E>> members_;
};

template<class E>
[[nodiscard]] Status registerEvent(Simulation& simulation, std::string name, std::vector<EventField<E>> fields) {
    return simulation.addChannel<E>(std::unique_ptr<world::detail::Channel<E>>(
        std::make_unique<SharedChannel<E>>(std::move(name), std::move(fields))));
}
}  // namespace haniya::script
