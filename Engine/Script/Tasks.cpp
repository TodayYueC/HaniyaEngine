#include "Demand.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace haniya::script {
namespace {
Instance& instance(JSContext* ctx) { return *static_cast<Instance*>(JS_GetContextOpaque(ctx)); }

// std::thread has no say in the size of the stack, which scripts get as much of here as on the main thread.
class Thread {
public:
    Thread(std::size_t stack, std::function<void()> body) : body_(std::move(body)) {
#if defined(_WIN32)
        handle_ = CreateThread(nullptr, stack, [](void* self) -> DWORD {
            static_cast<Thread*>(self)->body_();
            return 0;
        }, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        started_ = handle_ != nullptr;
#else
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, stack);
        started_ = pthread_create(&handle_, &attributes, [](void* self) -> void* {
            static_cast<Thread*>(self)->body_();
            return nullptr;
        }, this) == 0;
        pthread_attr_destroy(&attributes);
#endif
    }
    ~Thread() {
        if (!started_) return;
#if defined(_WIN32)
        WaitForSingleObject(handle_, INFINITE);
        CloseHandle(handle_);
#else
        pthread_join(handle_, nullptr);
#endif
    }
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;
    bool started() const { return started_; }

private:
    std::function<void()> body_;
#if defined(_WIN32)
    HANDLE handle_{};
#else
    pthread_t handle_{};
#endif
    bool started_ = false;
};

struct Job {
    std::uint64_t id;
    std::string module, name;
    Parcel input;
    bool generates = false;  // `name` is an asset and not a task.
    std::atomic<bool> stop{};
};
}  // namespace

struct Tasks::State {
    // What every thread makes its own heap from; not changed any more.
    Budget budget;
    std::vector<Source> sources;
    content::Registry registry;
    Services services;
    std::uint64_t sessionSeed{};
    std::size_t most{};

    std::mutex lock;
    std::condition_variable work, done;
    std::deque<std::shared_ptr<Job>> waiting;
    std::vector<std::shared_ptr<Job>> running;
    std::map<std::uint64_t, Outcome> results;
    std::vector<std::uint64_t> fresh;
    std::size_t idle{};
    bool ending = false;
    std::vector<std::unique_ptr<Thread>> threads;

    bool knows(std::uint64_t id) const {
        const auto is = [&](const auto& job) { return job->id == id; };
        return std::any_of(waiting.begin(), waiting.end(), is) || std::any_of(running.begin(), running.end(), is);
    }

    void thread() {
        Host::Impl host;
        host.budget = budget;
        host.registry = registry;
        host.services = services;
        host.sessionSeed = sessionSeed;
        std::unique_ptr<Instance> inst;
        std::unique_lock held(lock);
        for (;;) {
            ++idle;
            work.wait(held, [&] { return ending || !waiting.empty(); });
            --idle;
            if (ending) break;
            auto job = std::move(waiting.front());
            waiting.pop_front();
            running.push_back(job);
            held.unlock();
            auto outcome = carryOut(host, inst, *job);
            held.lock();
            std::erase(running, job);
            if (!job->stop) {
                results.emplace(job->id, std::move(outcome));
                if (!job->generates) fresh.push_back(job->id);
            }
            done.notify_all();
        }
        held.unlock();
        inst.reset();
    }

    Outcome carryOut(Host::Impl& host, std::unique_ptr<Instance>& inst, Job& job) {
        Outcome out;
        const auto failed = [&](const Error& e) {
            const auto text = (e.path.empty() ? "" : e.path + ": ") + e.message;
            out.message = inst ? toSource(inst->maps, text) : text;
            if (inst) out.log = std::exchange(inst->log, {});
            return std::move(out);
        };
        if (!inst) {
            auto made = prepareInstance(host, sources, job.module);
            if (auto* err = std::get_if<Error>(&made)) return failed(*err);
            inst = std::get<0>(std::move(made));
            inst->defers = true;
        }
        inst->stop = &job.stop;
        const auto defined = [&] { return job.generates ? inst->contentKeys.contains(job.name) : inst->tasks.contains(job.name); };
        if (!defined()) {
            inst->registering = true;
            const auto err = evalModule(*inst, job.module);
            inst->registering = false;
            if (err) {
                auto result = failed(*err);
                inst.reset();  // Half a module is of no use to the next one.
                return result;
            }
            releaseClocks(*inst);
        }
        if (job.generates) return generated(*inst, job);
        const auto task = inst->tasks.find(job.name);
        if (task == inst->tasks.end()) return failed(Error{ErrorCode::MissingInput, job.module, "defines the task \"" + job.name + "\" only sometimes; call defineTask at the top of the module"});
        auto* ctx = inst->ctx;
        inst->resetInterrupt();
        JSValue input = unpack(ctx, std::move(job.input));
        JSValue result = JS_IsException(input) ? JS_EXCEPTION : JS_Call(ctx, task->second.run, JS_UNDEFINED, 1, &input);
        JS_FreeValue(ctx, input);
        if (JS_IsException(result)) return failed(formatException(ctx, *inst, job.module));
        if (JS_IsPromise(result)) {
            JS_FreeValue(ctx, result);
            return failed(Error{ErrorCode::Unsupported, {}, "the task \"" + job.name + "\" returns a promise; nothing in it can wait, so make it an ordinary function"});
        }
        auto packed = pack(ctx, result, "the result of \"" + job.name + "\"");
        JS_FreeValue(ctx, result);
        if (auto* err = std::get_if<Error>(&packed)) return failed(*err);
        out.ok = true;
        out.value = std::get<Parcel>(std::move(packed));
        out.message = out.value.digest();
        out.log = std::exchange(inst->log, {});
        return out;
    }

    // The heap is as it was afterwards, for the next asset.
    static Outcome generated(Instance& inst, const Job& job) {
        const auto before = inst.contentNodes;
        inst.resetInterrupt();
        auto failed = runWaiting(inst, {job.name});
        if (!failed) failed = findBakedShaders(inst);
        Outcome out;
        out.ok = !failed;
        if (failed) out.message = toSource(inst.maps, (failed->path.empty() ? "" : failed->path + ": ") + failed->message);
        else for (const auto i : madeOf(inst, {job.name})) out.nodes.push_back(std::move(inst.contentNodes[i]));
        std::erase_if(inst.contentKeys, [&](const auto& key) { return key.second >= before.size(); });
        inst.contentNodes = before;
        out.log = std::exchange(inst.log, {});
        return out;
    }
};

Tasks::Tasks(const Host::Impl& impl) : state_(std::make_unique<State>()) {
    auto& s = *state_;
    s.budget = impl.budget;
    s.budget.interrupts = UINT32_MAX;  // It keeps nobody waiting, and the game can cancel it.
    s.sources = impl.active->sources;
    s.registry = impl.registry;
    s.services.packed = impl.services.packed;
    s.services.readFile = impl.services.readFile;
    s.services.shaderFolder = impl.services.shaderFolder;
    s.sessionSeed = impl.sessionSeed;
    s.services.compiled = impl.services.compiled;
    s.services.gpuOperators = impl.services.gpuOperators;
    s.services.actions = impl.services.actions;
    // Extensions are written for one thread.
    for (const auto& fn : impl.services.nativeFunctions) {
        s.services.nativeFunctions.push_back(fn);
        s.services.nativeFunctions.back().invoke = [name = fn.name](const auto&) -> Result<NativeValue> {
            return Error{ErrorCode::Unsupported, "ext." + name, "functions of extensions cannot run in a task; call it in a system and send the result"};
        };
    }
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    s.most = s.budget.taskThreads ? s.budget.taskThreads : std::max<std::size_t>(1, cores - 1);
}

Tasks::~Tasks() {
    {
        const std::lock_guard held(state_->lock);
        state_->ending = true;
        for (const auto& job : state_->running) job->stop = true;
    }
    state_->work.notify_all();
    state_->threads.clear();
}

void Tasks::run(std::uint64_t id, std::string module, std::string name, Parcel input) { start(id, std::move(module), std::move(name), std::move(input), false); }

std::optional<Tasks::Outcome> Tasks::generate(std::uint64_t id, std::string module, std::string asset) {
    start(id, std::move(module), std::move(asset), {}, true);
    return result(id);
}

void Tasks::start(std::uint64_t id, std::string module, std::string name, Parcel input, bool generates) {
    auto& s = *state_;
    auto job = std::make_shared<Job>();
    job->id = id;
    job->module = std::move(module);
    job->name = std::move(name);
    job->input = std::move(input);
    job->generates = generates;
    const std::lock_guard held(s.lock);
    s.waiting.push_back(std::move(job));
    if (s.waiting.size() > s.idle && s.threads.size() < s.most) {
        auto thread = std::make_unique<Thread>(s.budget.maxStack + (1u << 20), [&s] { s.thread(); });
        if (thread->started()) s.threads.push_back(std::move(thread));
        else if (s.threads.empty()) {
            s.waiting.pop_back();
            s.results.emplace(id, Outcome{false, {}, "the system has no thread left for it", {}});
            if (!generates) s.fresh.push_back(id);
        }
    }
    s.work.notify_one();
}

void Tasks::cancel(std::uint64_t id) {
    auto& s = *state_;
    const std::lock_guard held(s.lock);
    std::erase_if(s.waiting, [&](const auto& job) { return job->id == id; });
    for (const auto& job : s.running)
        if (job->id == id) job->stop = true;
    s.results.erase(id);
    std::erase(s.fresh, id);
    s.done.notify_all();  // Whoever waits for it.
}

std::vector<std::uint64_t> Tasks::finished(bool wait) {
    auto& s = *state_;
    std::unique_lock held(s.lock);
    if (wait) s.done.wait(held, [&] { return s.waiting.empty() && s.running.empty(); });
    auto out = std::exchange(s.fresh, {});
    if (wait) std::sort(out.begin(), out.end());
    return out;
}

std::optional<Tasks::Outcome> Tasks::result(std::uint64_t id) {
    auto& s = *state_;
    std::unique_lock held(s.lock);
    s.done.wait(held, [&] { return !s.knows(id); });
    std::erase(s.fresh, id);
    auto found = s.results.extract(id);
    if (found.empty()) return {};
    return std::move(found.mapped());
}

namespace {
JSValue jsDefineTask(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (!inst.registering) return throwError(ctx, Error{ErrorCode::Locked, "defineTask", "tasks are defined while modules load"});
    const auto name = jsReadString(ctx, argv[0]);
    const auto place = callerLocation(ctx);
    // "dist/main.js:3:9"
    const auto module = place.substr(0, place.rfind(':', place.rfind(':') - 1));
    if (!inst.tasks.emplace(name, Instance::TaskEntry{module, JS_DupValue(ctx, argv[1])}).second) {
        JS_FreeValue(ctx, argv[1]);
        return throwError(ctx, Error{ErrorCode::Conflict, "defineTask", "there are two tasks named \"" + name + "\""});
    }
    return JS_UNDEFINED;
}

JSValue jsStart(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (!inst.stepCtx) return throwError(ctx, Error{ErrorCode::Locked, "tasks.run", "outside step"});
    const auto name = jsReadString(ctx, argv[0]);
    auto input = pack(ctx, argv[1], "the input of \"" + name + "\"");
    if (auto* err = std::get_if<Error>(&input)) return throwError(ctx, *err);
    auto& host = *inst.host;
    if (!host.tasks) host.tasks = std::make_unique<Tasks>(host);
    const auto id = host.nextRequest++;
    host.tasks->run(id, inst.tasks.at(name).module, name, std::get<Parcel>(std::move(input)));
    return JS_NewInt64(ctx, std::int64_t(id));
}

JSValue jsMove(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (JS_IsArrayBuffer(argv[0])) inst.moving.push_back(JS_DupValue(ctx, argv[0]));
    else if (JS_GetTypedArrayType(argv[0]) >= 0) inst.moving.push_back(JS_GetTypedArrayBuffer(ctx, argv[0], nullptr, nullptr, nullptr));
    else return throwError(ctx, Error{ErrorCode::InvalidValue, "transfer", "expected a list of typed arrays or ArrayBuffers that the value holds"});
    return JS_UNDEFINED;
}
}  // namespace

void attachTaskNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "defineTask", JS_NewCFunction(ctx, jsDefineTask, "defineTask", 2));
    JS_SetPropertyStr(ctx, native, "startTask", JS_NewCFunction(ctx, jsStart, "startTask", 2));
    JS_SetPropertyStr(ctx, native, "move", JS_NewCFunction(ctx, jsMove, "move", 1));
}

std::vector<Arrival> Host::finishedTasks(bool wait) {
    std::vector<Arrival> out;
    if (impl_->tasks)
        for (const auto id : impl_->tasks->finished(wait)) out.push_back({id, {}, {}, {}, {}, true});
    if (impl_->demand)
        for (const auto id : impl_->demand->finished(wait)) out.push_back({id, {}, {}, {}, {}, true});
    return out;
}
}  // namespace haniya::script
