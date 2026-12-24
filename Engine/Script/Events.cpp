// defineEvent, ctx.emit and ctx.events, and the channels behind events that no C++ type describes.
#include "Events.hpp"
#include <algorithm>
#include <ostream>
#include <utility>

namespace haniya::script {
namespace {

std::string describe(const std::vector<FieldDesc>& fields) {
    std::string out = "{ ";
    for (const auto& f : fields) out += (out.size() > 2 ? ", " : "") + f.name + ": " + std::string(kindName(f.kind));
    return out + " }";
}

bool sameFields(const std::vector<FieldDesc>& a, const std::vector<FieldDesc>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const FieldDesc& x, const FieldDesc& y) { return x.name == y.name && x.kind == y.kind; });
}

class RowChannel final : public world::detail::ChannelBase, public EventRows {
public:
    RowChannel(std::string name, std::vector<FieldDesc> fields) : ChannelBase(std::move(name), false), EventRows(std::move(fields)) {}
    std::size_t flip() override {
        const auto expired = read_ ? 0 : current_.size();
        current_ = std::exchange(next_, {});
        read_ = false;
        return expired;
    }
    std::size_t queued() const noexcept override { return current_.size() + next_.size(); }
    std::uint64_t fingerprint() const override { return hashRows(current_, next_); }
    void emitRow(EventRow row) override { next_.push_back(std::move(row)); }
    std::vector<EventRow> readRows() override {
        read_ = true;
        return current_;
    }
    // Waiting events keep the fields that are still there.
    void migrate(const std::vector<FieldDesc>& fields) {
        for (auto* rows : {&current_, &next_})
            for (auto& row : *rows) {
                EventRow moved;
                for (const auto& f : fields) {
                    const auto old = std::find_if(fields_.begin(), fields_.end(),
                                                  [&](const FieldDesc& o) { return o.name == f.name && o.kind == f.kind; });
                    moved.push_back(old == fields_.end() ? f.fallback : std::move(row[std::size_t(old - fields_.begin())]));
                }
                row = std::move(moved);
            }
        fields_ = fields;
    }

private:
    std::vector<EventRow> current_, next_;
    bool read_{};
};

JSValue jsDefineEvent(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "defineEvent", "events must be defined at module load"});
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsObject(argv[1]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "defineEvent", "expected defineEvent(name, fields)"});
    const auto name = jsReadString(ctx, argv[0]);
    if (name.empty() || name.starts_with("core."))
        return throwError(ctx, Error{ErrorCode::InvalidValue, name, "invalid event name"});
    if (std::any_of(inst->events.begin(), inst->events.end(), [&](const ComponentDesc& e) { return e.name == name; }) ||
        inst->componentByName.contains(name))
        return throwError(ctx, Error{ErrorCode::DuplicateComponent, name, "name already defined"});
    auto fields = parseFields(ctx, *inst, name, argv[1]);
    if (auto* err = std::get_if<Error>(&fields)) return throwError(ctx, *err);
    inst->events.push_back({name, inst->currentModule, std::get<0>(std::move(fields))});
    if (inst->build) inst->build->declared(ctx, BuildRun::Kind::Event, name);
    return makeCompRef(ctx, name);
}

Result<EventRows*> eventOf(JSContext* ctx, Instance& inst, int argc, JSValueConst* argv, const char* op, bool write) {
    if (!inst.stepCtx) return Error{ErrorCode::Locked, op, "outside step"};
    const auto name = argc > 0 ? jsCompName(ctx, argv[0]) : std::string{};
    if (name.empty()) return Error{ErrorCode::InvalidValue, op, "expected what defineEvent returned"};
    return openEvent(*inst.stepCtx, name, write);
}

JSValue jsEmit(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto found = eventOf(ctx, inst, argc, argv, "emit", true);
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    auto& event = *std::get<EventRows*>(found);
    const auto name = jsCompName(ctx, argv[0]);
    EventRow row;
    std::size_t bytes = 0;
    for (const auto& f : event.fields()) row.push_back(f.fallback);
    if (argc > 1 && !JS_IsUndefined(argv[1])) {
        if (!JS_IsObject(argv[1])) return throwError(ctx, Error{ErrorCode::InvalidValue, name, "expected event data object"});
        if (auto err = parseFieldValues(ctx, argv[1], event.fields(), row, inst.host->simulation->world().id(), name, "event"))
            return throwError(ctx, *err);
    }
    for (const auto& value : row)
        if (const auto* text = std::get_if<std::string>(&value)) bytes += text->size();
    if (!chargeCommand(ctx, inst, bytes)) return JS_EXCEPTION;
    event.emitRow(std::move(row));
    return JS_UNDEFINED;
}

JSValue jsEvents(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto& inst = *static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto found = eventOf(ctx, inst, argc, argv, "events", false);
    if (auto* err = std::get_if<Error>(&found)) return throwError(ctx, *err);
    auto& event = *std::get<EventRows*>(found);
    JSValue out = JS_NewArray(ctx);
    std::uint32_t count = 0;
    for (const auto& row : event.readRows()) JS_SetPropertyUint32(ctx, out, count++, fieldsToJs(ctx, event.fields(), row));
    return out;
}

}  // namespace

EventRows::EventRows(std::vector<FieldDesc> fields) : fields_(std::move(fields)) {}

std::uint64_t hashRows(const std::vector<EventRow>& a, const std::vector<EventRow>& b) {
    base::Hasher h;
    for (const auto* rows : {&a, &b}) {
        h.u64(rows->size());
        for (const auto& row : *rows)
            for (const auto& value : row)
                std::visit([&](const auto& v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, float>) h.f32(v);
                    else if constexpr (std::is_same_v<T, double>) h.f64(v);
                    else if constexpr (std::is_same_v<T, std::int32_t>) h.i64(v);
                    else if constexpr (std::is_same_v<T, bool>) h.boolean(v);
                    else if constexpr (std::is_same_v<T, std::uint64_t>) h.u64(v);
                    else if constexpr (std::is_same_v<T, std::string>) h.text(v);
                    else for (const float x : v) h.f32(x);
                }, value);
    }
    return h.value();
}

Status declareEvent(Simulation& simulation, const std::string& name, std::vector<FieldDesc> fields) {
    std::sort(fields.begin(), fields.end(), [](const FieldDesc& a, const FieldDesc& b) { return a.name < b.name; });
    if (auto* channel = simulation.channelNamed(name)) {
        const auto* known = dynamic_cast<const EventRows*>(channel);
        if (!known) return Error{ErrorCode::Conflict, name, "is an event of the engine that scripts and extensions cannot use"};
        if (!sameFields(known->fields(), fields))
            return Error{ErrorCode::Conflict, name, "this event has the fields " + describe(known->fields()) + ", not " + describe(fields)};
        return {};
    }
    return simulation.addChannel(std::make_unique<RowChannel>(name, std::move(fields)));
}

Result<EventRows*> openEvent(world::StepContext& step, std::string_view name, bool write) {
    if (write && step.lookingOnly()) return Error{ErrorCode::Locked, std::string(name), "a test can look at the world but not change it"};
    if (!step.declared(name, write))
        return Error{ErrorCode::Undeclared, std::string(name),
                     write ? "add this event to the system's writes to emit it" : "add this event to the system's reads"};
    auto* channel = step.channelNamed(name, write);
    if (!channel) return *step.violation();
    auto* rows = dynamic_cast<EventRows*>(channel);
    if (!rows) return Error{ErrorCode::Unsupported, std::string(name), "is an event of the engine that scripts and extensions cannot use"};
    return rows;
}

Result<EventChanges> prepareEvents(Simulation& simulation, const std::vector<ComponentDesc>& next, const std::set<std::string>& own) {
    EventChanges out;
    for (const auto& event : next) {
        out.names.insert(event.name);
        auto* channel = simulation.channelNamed(event.name);
        if (auto* mine = own.contains(event.name) ? dynamic_cast<RowChannel*>(channel) : nullptr) {
            if (mine->fields() != event.fields) out.migrate.push_back(event);
            out.own.insert(event.name);
            continue;
        }
        if (auto err = declareEvent(simulation, event.name, event.fields)) {
            undoEvents(simulation, out);
            return *err;
        }
        if (!channel) {
            out.added.insert(event.name);
            out.own.insert(event.name);
        }
    }
    for (const auto& name : own)
        if (!out.names.contains(name)) out.removed.insert(name);
    return out;
}

void undoEvents(Simulation& simulation, const EventChanges& changes) {
    for (const auto& name : changes.added) simulation.removeChannel(name);
}

void applyEvents(Simulation& simulation, const EventChanges& changes) {
    for (const auto& event : changes.migrate) dynamic_cast<RowChannel&>(*simulation.channelNamed(event.name)).migrate(event.fields);
    for (const auto& name : changes.removed) simulation.removeChannel(name);
}

void registerEventExports(JSContext* ctx, JSModuleDef* mod) { JS_AddModuleExport(ctx, mod, "defineEvent"); }
void attachEventModule(JSContext* ctx, JSModuleDef* mod) {
    JS_SetModuleExport(ctx, mod, "defineEvent", JS_NewCFunction(ctx, jsDefineEvent, "defineEvent", 2));
}
void attachEvents(JSContext* ctx, JSValue obj) {
    JS_SetPropertyStr(ctx, obj, "emit", JS_NewCFunction(ctx, jsEmit, "emit", 2));
    JS_SetPropertyStr(ctx, obj, "events", JS_NewCFunction(ctx, jsEvents, "events", 1));
}

void emitEventsDts(std::ostream& out) {
    out << R"(  export interface EventRef<N extends string = string, S extends ComponentSchema = ComponentSchema> {
    readonly name: N; readonly __kind: "event"; readonly __schema?: S;
  }
  /** A message between systems, with the same field builders as components. Name it in the writes of systems that emit
      it and the reads of those that receive it. C++ systems and extensions that register an event of this name share
      it; the fields must be the same. */
  export function defineEvent<const N extends string, const S extends ComponentSchema>(name: N, schema: S): EventRef<N, S>;

)";
}

}  // namespace haniya::script
