// ctx.files and the way what scripts asked for comes back to them; see Lib/Outside.js.
#include "Demand.hpp"
#include "Scenes.hpp"
#include <haniya/base/Digest.hpp>
#include <array>
#include <cstring>
#include <ostream>

namespace haniya::script {
namespace {
Instance& instance(JSContext* ctx) { return *static_cast<Instance*>(JS_GetContextOpaque(ctx)); }

// The same rules everywhere, so that a folder can move to another computer. `folder`: may also be the whole one.
Status checkPath(const std::string& path, bool folder) {
    const auto wrong = [&](std::string why) { return Error{ErrorCode::InvalidValue, "files", "\"" + path + "\" " + why}; };
    if (path.empty()) return folder ? Status{} : Status{Error{ErrorCode::InvalidValue, "files", "expected a path such as \"saves/first.json\""}};
    if (path.find_first_of("\\:*?\"<>|") != path.npos || std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 0x20; }))
        return wrong("has a character that file names cannot have everywhere; use / between folders and none of \\ : * ? \" < > |");
    for (std::size_t at = 0; at <= path.size();) {
        const auto end = std::min(path.find('/', at), path.size());
        const auto part = path.substr(at, end - at);
        at = end + 1;
        if (part.empty() || part == "." || part == "..") return wrong("must lie below the folder of the player, without empty parts, \".\" or \"..\"");
        if (part.back() == '.' || part.back() == ' ') return wrong("has a part that ends with a dot or a space, which Windows drops");
        auto stem = part.substr(0, part.find('.'));
        for (char& c : stem) c = char(c >= 'a' && c <= 'z' ? c - 32 : c);
        const bool numbered = stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '0' && stem[3] <= '9';
        if (numbered || stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") return wrong("has the name of a device on Windows");
    }
    return {};
}

JSValue jsFile(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto& inst = instance(ctx);
    const auto kind = jsReadString(ctx, argv[0]);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "files." + kind, "outside step"});
    if (!inst.host->services.file) return throwError(ctx, Error{ErrorCode::Unsupported, "files." + kind, "files are not enabled"});
    FileRequest request;
    request.kind = kind == "read" ? FileRequest::Kind::Read : kind == "write" ? FileRequest::Kind::Write : kind == "list" ? FileRequest::Kind::List : FileRequest::Kind::Remove;
    request.path = jsReadString(ctx, argv[1]);
    if (auto err = checkPath(request.path, request.kind == FileRequest::Kind::List)) {
        err->path += "." + kind;
        return throwError(ctx, *err);
    }
    if (request.kind == FileRequest::Kind::Write) {
        if (argc > 2 && JS_IsString(argv[2])) {
            std::size_t size = 0;
            const char* text = JS_ToCStringLen(ctx, &size, argv[2]);
            if (!text) return JS_EXCEPTION;
            request.data.assign(text, text + size);
            JS_FreeCString(ctx, text);
        } else if (argc < 3 || !jsReadByteView(ctx, argv[2], request.data)) {
            return throwError(ctx, Error{ErrorCode::InvalidValue, "files.write", "expected text, a typed array or an ArrayBuffer to write; use JSON.stringify for objects"});
        }
    }
    request.id = inst.host->nextRequest++;
    const auto id = request.id;
    inst.host->services.file(std::move(request));
    return JS_NewInt64(ctx, std::int64_t(id));
}

JSValue jsCancel(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    std::int64_t id = 0;
    JS_ToInt64(ctx, &id, argv[0]);
    auto& host = *instance(ctx).host;
    if (host.demand && host.demand->knows(std::uint64_t(id))) return host.demand->cancel(std::uint64_t(id)), JS_UNDEFINED;
    if (host.tasks) host.tasks->cancel(std::uint64_t(id));
    if (host.services.cancel) host.services.cancel(std::uint64_t(id));
    return JS_UNDEFINED;
}

JSValue jsTextOf(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    std::size_t size = 0;
    const auto* bytes = JS_GetArrayBuffer(ctx, &size, argv[0]);
    if (!bytes && JS_HasException(ctx)) return JS_EXCEPTION;
    return JS_NewStringLen(ctx, reinterpret_cast<const char*>(bytes), size);
}

JSValue jsArrived(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    instance(ctx).arrived = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}
}  // namespace

void attachOutsideNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "file", JS_NewCFunction(ctx, jsFile, "file", 3));
    JS_SetPropertyStr(ctx, native, "cancel", JS_NewCFunction(ctx, jsCancel, "cancel", 1));
    JS_SetPropertyStr(ctx, native, "textOf", JS_NewCFunction(ctx, jsTextOf, "textOf", 1));
    JS_SetPropertyStr(ctx, native, "arrived", JS_NewCFunction(ctx, jsArrived, "arrived", 1));
}

Status Host::deliver(std::span<Arrival> arrivals) {
    auto& inst = *impl_->active;
    if (JS_IsUndefined(inst.arrived)) return {};  // No module uses the engine.
    auto* ctx = inst.ctx;
    for (auto& a : arrivals) {
        inst.resetInterrupt();
        JSValue data = JS_UNDEFINED;
        if (a.task && impl_->demand && impl_->demand->knows(a.id)) {
            auto outcome = impl_->demand->result(a.id);
            inst.appendLog(outcome->log, impl_->budget.log);
            if (!outcome->failed) outcome->failed = adopt(inst, *outcome);
            const auto& failed = outcome->failed;
            const auto asset = outcome->asset;
            a.kind = failed ? Arrival::Kind::Failed : Arrival::Kind::Done;
            a.code = failed ? "failed" : "";
            a.text = failed ? toSource(inst.maps, (failed->path.empty() ? "" : failed->path + ": ") + failed->message) : base::hex(inst.contentGraph->products().at(asset).fingerprint);
            if (sceneHears(*impl_, a.id, failed ? &a.text : nullptr)) continue;
            if (!failed) inst.asked.insert(asset);
        } else if (a.task) {
            auto outcome = impl_->tasks ? impl_->tasks->result(a.id) : std::nullopt;
            if (!outcome) continue;
            inst.appendLog(outcome->log, impl_->budget.log);
            a.kind = outcome->ok ? Arrival::Kind::Done : Arrival::Kind::Failed;
            a.code = outcome->ok ? "" : "failed";
            a.text = std::move(outcome->message);
            if (outcome->ok) data = unpack(ctx, std::move(outcome->value));
        } else if (a.data) {
            data = JS_NewArrayBufferCopy(ctx, a.data->data(), a.data->size());
        }
        JSValue args[]{JS_NewInt64(ctx, std::int64_t(a.id)), JS_NewInt32(ctx, int(a.kind)), JS_NewStringLen(ctx, a.code.data(), a.code.size()),
                       JS_NewStringLen(ctx, a.text.data(), a.text.size()), data};
        JSValue done = JS_IsException(args[4]) ? JS_EXCEPTION : JS_Call(ctx, inst.arrived, JS_UNDEFINED, int(std::size(args)), args);
        for (auto& arg : args) JS_FreeValue(ctx, arg);
        if (JS_IsException(done)) return formatException(ctx, inst, "arrivals");
        JS_FreeValue(ctx, done);
    }
    return {};
}

void emitOutsideDts(std::ostream& out) {
    out << R"(
  /**
   * Something that goes on outside the game: a file that is read, for example. Keep it and look at its state in later steps.
   * It changes only between steps and is part of recordings, so a replay sees the same.
   *   if (!this.save) this.save = ctx.files.readText("save.json");
   *   else if (this.save.state === "done") start(JSON.parse(this.save.value));
   *   else if (this.save.state === "failed" && this.save.error.code === "missing") startNew();
   */
  export type Pending<T, Code extends string = string> = { cancel(): void } & (
    | { readonly state: "waiting" }
    | { readonly state: "done"; readonly value: T }
    | { readonly state: "failed"; readonly error: { readonly code: Code | "cancelled"; readonly message: string } });
  /** missing: there is no such file. full: the disk is. denied: the system does not allow it. unavailable: this run keeps no files. */
  export type FileProblem = "missing" | "full" | "denied" | "unavailable" | "failed";
  export interface FileInfo { readonly name: string; readonly folder: boolean; /** Bytes. */ readonly size: number; /** Milliseconds since 1970, UTC. */ readonly modified: number; }
  /**
   * Files in the folder that belongs to the player: saves, settings, their own levels. Nothing outside it can be reached; files of the
   * project come from asset.*. Paths look like "saves/first.json"; folders are made as needed. Requests are carried out in the order they
   * were made, also those still waiting when the game ends.
   */
  export interface PlayerFiles {
    read(path: string): Pending<Uint8Array, FileProblem>;
    readText(path: string): Pending<string, FileProblem>;
    /** The new contents replace the old ones at once when all of them are on the disk; until then, and if it fails, the old file stays. */
    write(path: string, data: string | ArrayBufferView | ArrayBuffer): Pending<void, FileProblem>;
    /** What is directly in the folder, by name; the whole one without an argument. */
    list(folder?: string): Pending<FileInfo[], FileProblem>;
    /** A file, or a folder with all that is in it. */
    remove(path: string): Pending<void, FileProblem>;
  }

  /** What defineTask returns. */
  export interface Task<Input, Output> { readonly name: string; readonly __run?: (input: Input) => Output; }
  /**
   * A function for work that takes longer than a step may, such as making a piece of a map or searching a way. ctx.tasks.run runs it on
   * another processor core while the game goes on. Call this at the top of a module. The function has the modules it is made from to
   * itself: variables it changes stay there, and there is no ctx. Everything it needs is in its input. Numbers that have to be the same in a
   * replay come from new SeededRng(seed) or Math.random and not from the clock; a replay that gets another result says so.
   */
  export function defineTask<Input, Output>(name: string, run: (input: Input) => Output): Task<Input, Output>;
  /**
   * Returns the value, and has the typed arrays or ArrayBuffers in it moved instead of copied when it is sent to or from a task: they are empty
   * here afterwards. Worth it for large ones.   ctx.tasks.run(Carve, transfer({ heights }, [heights]))
   */
  export function transfer<T>(value: T, buffers: readonly (ArrayBufferView | ArrayBuffer)[]): T;
  export interface BackgroundTasks {
    /**
     * Input and output are plain values, which are copied: numbers, text, lists, objects, Map, Set, typed arrays. As many tasks run at once as
     * the computer has cores to spare (limits.taskThreads); the rest wait. What the task throws is the error, with its place in the code.
     */
    run<Input, Output>(task: Task<Input, Output>, input: Input): Pending<Output, "failed">;
  }
)";
}
}  // namespace haniya::script
