#include "Demand.hpp"
#include "Scenes.hpp"
#include <haniya/base/Digest.hpp>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace haniya::script {
namespace {
// One product, made once for all jobs that need it.
struct Part {
    bool done = false;
    Status failed;
    std::shared_ptr<const Demand::Made> made;
};
struct Job {
    std::uint64_t id{};
    std::string asset;
    std::vector<const content::Node*> nodes;        // What it is made of, needs first.
    std::map<std::string, content::Product> have;   // Those the game has already.
    std::optional<std::string> generator;           // The module of the function to call first, which says what the nodes are.
    std::vector<content::Node> own;                 // Those it returned.
    bool here = false;                              // On the thread of the game: an operator allows no other.
    std::vector<std::shared_ptr<Part>> held;         // So that others find them until the game has this one.
    std::atomic<bool> stop{};
    Demand::Outcome outcome;
};

struct Awaiting {
    std::atomic<int>& count;
    const int by;
    explicit Awaiting(std::atomic<int>& c, bool really = true) : count(c), by(really) { count += by; }
    ~Awaiting() { count -= by; }
};
}  // namespace

struct Demand::State {
    Host::Impl& host;
    const std::string scope;
    const content::ByteLimit limit;
    std::map<std::string, content::Product> all;  // For generators, whose nodes nobody knows before they ran.

    mutable std::mutex lock;
    std::condition_variable work, done;
    std::deque<std::shared_ptr<Job>> waiting;
    std::map<std::uint64_t, std::shared_ptr<Job>> jobs;  // All that were neither fetched nor cancelled.
    std::map<std::string, std::weak_ptr<Part>> parts;
    std::vector<std::uint64_t> fresh;
    std::set<std::uint64_t> over;
    std::size_t most{}, idle{};
    bool ending = false;
    std::atomic<int> awaited{};  // While the thread of the game waits for others, which then must not wait for it to draw.
    std::vector<std::thread> threads;

    State(Host::Impl& impl) : host(impl), scope(impl.active->entry), limit(contentLimit(*impl.active)) {}

    void thread() {
        std::unique_lock held(lock);
        for (;;) {
            ++idle;
            work.wait(held, [&] { return ending || !waiting.empty(); });
            --idle;
            if (ending) return;
            const auto job = std::move(waiting.front());
            waiting.pop_front();
            held.unlock();
            const bool ready = generate(*job);
            if (ready) carryOut(*job);
            if (ready) release(*job);
            held.lock();
            if (ready) finish(*job);
            else job->here = true, done.notify_all();
        }
    }
    static void release(Job& job) {  // The outcome may wait for a while.
        job.nodes = {}, job.own = {}, job.have = {};
    }
    void finish(const Job& job) {  // With the lock held.
        if (jobs.contains(job.id)) over.insert(job.id), fresh.push_back(job.id);
        done.notify_all();
    }

    bool anywhere(const content::Node& node) const {
        const auto packed = host.packedByKey.find(node.key);
        if (packed != host.packedByKey.end() && packed->second->made) return true;
        const auto op = host.registry.operators().find(node.op);
        return op == host.registry.operators().end() || op->second.anyThread;
    }

    // False when the rest is for the thread of the game.
    bool generate(Job& job) {
        if (!job.generator) return true;
        auto made = host.tasks->generate(job.id, *job.generator, job.asset);
        if (!made) return true;
        auto& out = job.outcome;
        out.log = std::move(made->log);
        if (!made->ok) out.failed = Error{ErrorCode::Script, {}, std::move(made->message)};
        job.own = std::move(made->nodes);
        for (const auto& node : job.own) job.nodes.push_back(&node);
        return std::all_of(job.own.begin(), job.own.end(), [&](const auto& node) { return job.have.contains(node.key) || anywhere(node); });
    }

    void carryOut(Job& job) {
        auto& out = job.outcome;
        auto& own = job.own;
        if (out.failed) return;
        content::Files files;
        std::map<std::string_view, std::shared_ptr<const Made>> made;
        for (const auto* node : job.nodes) {
            if (job.stop) return;
            if (job.have.contains(node->key)) continue;
            auto part = share(job, *node, made, files);
            if (!part) return;
            job.held.push_back(part);
            if (part->failed) {
                out.failed = part->failed;
                return;
            }
            made.emplace(node->key, part->made);
            if (!node->internal) out.parts.emplace_back(node->key, part->made);
        }
        if (own.empty()) return;
        // The game only has to know which other assets it stands on.
        auto root = std::move(own.back());
        std::vector<std::string> named;
        for (const auto* node : job.nodes) if (!node->internal && node != &own.back()) named.push_back(node->key);
        root.inputs = std::move(named);
        out.generated = std::move(root);
    }

    // The product of one node, by whichever job comes to it first. Null when this job is to stop.
    std::shared_ptr<Part> share(Job& job, const content::Node& node, const std::map<std::string_view, std::shared_ptr<const Made>>& made, content::Files& files) {
        auto part = std::make_shared<Part>();
        // Nodes without a name of a generator are known in the heap where it ran only.
        if (!(job.generator && node.internal)) {
            std::unique_lock held(lock);
            auto& known = parts[node.key];
            if (const auto other = known.lock()) {
                done.wait(held, [&] { return other->done || job.stop; });
                return other->done ? other : nullptr;
            }
            known = part;
        }
        auto result = make(job, node, made, files);
        const std::lock_guard held(lock);
        if (auto* err = std::get_if<Error>(&result)) part->failed = std::move(*err);
        else part->made = std::make_shared<const Made>(std::get<Made>(std::move(result)));
        part->done = true;
        done.notify_all();
        return part;
    }

    Result<Made> make(const Job& job, const content::Node& node, const std::map<std::string_view, std::shared_ptr<const Made>>& made, content::Files& files) {
        std::optional<content::Product> out;
        const auto packed = host.packedByKey.find(node.key);
        if (packed != host.packedByKey.end() && packed->second->made) {
            auto value = host.services.readPacked(*packed->second);
            if (auto* err = std::get_if<Error>(&value)) return *err;
            out = content::packedProduct(scope, node, packed->second->fingerprint, std::get<0>(std::move(value)));
        } else {
            std::vector<const content::Product*> inputs;
            for (const auto& input : node.inputs) {
                if (const auto it = made.find(input); it != made.end()) inputs.push_back(&it->second->product);
                else if (const auto had = job.have.find(input); had != job.have.end()) inputs.push_back(&had->second);
                else return Error{ErrorCode::Undeclared, node.location + " " + node.key, "missing input " + input};
            }
            const content::Making making{host.registry, scope, host.sessionSeed, {}, host.services.readFile};
            auto product = content::makeProduct(making, node, inputs, {}, files, limit);
            if (auto* err = std::get_if<Error>(&product)) return *err;
            out = std::get<0>(std::move(product));
            if (host.services.levels) content::addLevels(*out);
        }
        if (node.internal) return Made{std::move(*out), {}};
        auto ready = readyAsset(*out);
        if (auto* err = std::get_if<Error>(&ready)) return Error{err->code, node.key + ": " + err->path, err->message};
        auto& checked = std::get<0>(ready);
        if (host.services.prepareGpu) {
            Arriving what;
            for (const auto& mesh : checked.meshes) what.meshes.push_back(mesh.data);
            for (const auto& texture : checked.textures) what.textures.push_back(texture.data);
            if (const auto* model = std::get_if<content::ModelAsset>(out->shown().get()))
                for (const auto& material : model->materials) what.materials.push_back(material.data);
            else if (const auto* surface = std::get_if<content::SurfaceAsset>(out->value.get())) what.materials.push_back(surface->data);
            host.services.prepareGpu(what, [&] { return job.stop || awaited; });
        }
        return Made{std::move(*out), std::move(checked)};
    }

    void run(const std::shared_ptr<Job>& job, std::unique_lock<std::mutex>& held) {  // On the thread of the game.
        const Awaiting awaiting(awaited);
        held.unlock();
        carryOut(*job);
        release(*job);
        held.lock();
        finish(*job);
    }
    void runHere(std::unique_lock<std::mutex>& held) {
        for (;;) {
            const auto job = forHere();
            if (!job) return;
            run(job, held);
        }
    }
    std::shared_ptr<Job> forHere() const {
        const auto it = std::find_if(jobs.begin(), jobs.end(), [&](const auto& j) { return j.second->here && !over.contains(j.first); });
        return it == jobs.end() ? nullptr : it->second;
    }
};

Demand::Demand(Host::Impl& impl) : state_(std::make_unique<State>(impl)) {
    if (!impl.tasks) impl.tasks = std::make_unique<Tasks>(impl);
    const std::size_t cores = std::max(1u, std::thread::hardware_concurrency());
    state_->most = impl.budget.taskThreads ? impl.budget.taskThreads : std::max<std::size_t>(1, cores - 1);
}

Demand::~Demand() {
    auto& s = *state_;
    {
        const std::lock_guard held(s.lock);
        s.ending = true;
        for (const auto& [id, job] : s.jobs) {
            job->stop = true;
            s.host.tasks->cancel(id);
        }
    }
    s.work.notify_all();
    s.done.notify_all();
    for (auto& thread : s.threads) thread.join();
}

void Demand::load(std::uint64_t id, const std::string& asset) {
    auto& s = *state_;
    auto& inst = *s.host.active;
    auto job = std::make_shared<Job>();
    job->id = id;
    job->asset = job->outcome.asset = asset;
    const auto& products = inst.contentGraph->products();
    for (const auto i : madeOf(inst, {asset})) {
        const auto& node = inst.contentNodes[i];
        if (node.op.empty()) job->generator = node.key == asset ? inst.waiting.at(asset).module : inst.entry;
        if (const auto it = products.find(node.key); it != products.end()) job->have.emplace(node.key, it->second);
        else if (!s.anywhere(node)) job->here = true;
        job->nodes.push_back(&node);
    }
    if (job->generator) {
        job->here = false;
        job->nodes.clear();
        job->have.clear();
        for (const auto& [key, product] : products) if (!product.internal) job->have.emplace(key, product);
    }
    const std::lock_guard held(s.lock);
    s.jobs.emplace(id, job);
    if (job->here) return;
    s.waiting.push_back(std::move(job));
    if (s.waiting.size() > s.idle && s.threads.size() < s.most) s.threads.emplace_back([&s] { s.thread(); });
    s.work.notify_one();
}

void Demand::cancel(std::uint64_t id) {
    auto& s = *state_;
    const std::lock_guard held(s.lock);
    const auto job = s.jobs.find(id);
    if (job == s.jobs.end()) return;
    job->second->stop = true;
    s.host.tasks->cancel(id);
    std::erase(s.waiting, job->second);
    std::erase(s.fresh, id);
    s.over.erase(id);
    s.jobs.erase(job);
    s.done.notify_all();
}

bool Demand::knows(std::uint64_t id) const {
    const std::lock_guard held(state_->lock);
    return state_->jobs.contains(id);
}

std::vector<std::string> Demand::loading() const {
    const std::lock_guard held(state_->lock);
    std::vector<std::string> out;
    for (const auto& [id, job] : state_->jobs) out.push_back(job->asset);
    return out;
}

std::vector<std::uint64_t> Demand::finished(bool wait) {
    auto& s = *state_;
    std::unique_lock held(s.lock);
    s.runHere(held);
    const Awaiting awaiting(s.awaited, wait);
    while (wait && s.over.size() != s.jobs.size()) {
        s.done.wait(held, [&] { return s.over.size() == s.jobs.size() || s.forHere(); });
        s.runHere(held);
    }
    auto out = std::exchange(s.fresh, {});
    std::erase_if(s.parts, [](const auto& part) { return part.second.expired(); });
    if (wait) std::sort(out.begin(), out.end());
    return out;
}

std::optional<Demand::Outcome> Demand::result(std::uint64_t id) {
    auto& s = *state_;
    std::unique_lock held(s.lock);
    const auto job = s.jobs.find(id);
    if (job == s.jobs.end()) return {};
    const Awaiting awaiting(s.awaited);
    s.done.wait(held, [&] { return s.over.contains(id) || job->second->here; });
    if (!s.over.contains(id)) s.run(std::shared_ptr(job->second), held);
    std::erase(s.fresh, id);
    s.over.erase(id);
    return std::move(s.jobs.extract(job).mapped()->outcome);
}

Status adopt(Instance& inst, Demand::Outcome& outcome) {
    auto& host = *inst.host;
    std::vector<std::string> keys;
    std::vector<content::Product> products;
    std::vector<std::shared_ptr<const Demand::Made>> made;
    for (auto& [key, part] : outcome.parts) {
        if (inst.contentGraph->products().contains(key)) continue;  // Another request brought it in meanwhile.
        keys.push_back(key);
        products.push_back(part->product);
        made.push_back(std::move(part));
    }
    if (auto err = inst.contentGraph->add(products, keys)) return err;
    const auto undo = [&](Error err) {
        for (const auto& key : keys) inst.contentGraph->remove(key), inst.uploadedAssets.erase(key);
        return err;
    };
    std::vector<std::function<void()>> publish;
    std::optional<render::Resources::Transaction> tx;
    if (host.services.resources) tx.emplace(host.services.resources->begin());
    for (const bool surfaces : {false, true})
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto& value = *products[i].value;
            if (std::holds_alternative<content::SurfaceAsset>(value) != surfaces) continue;
            if (tx)
                if (auto err = uploadAsset(inst, *tx, keys[i], products[i], made[i]->ready, nullptr)) return undo(std::move(*err));
            if (const auto* font = std::get_if<content::FontAsset>(&value); font && host.services.prepareFont) {
                auto ready = prepareFont(host, keys[i], *font, products[i].fingerprint);
                if (auto* err = std::get_if<Error>(&ready)) return undo(std::move(*err));
                publish.push_back(std::get<0>(std::move(ready)));
            } else if (const auto* sound = std::get_if<content::SoundAsset>(&value); sound && host.services.addSound) {
                publish.push_back([&host, key = keys[i], held = std::shared_ptr<const content::SoundAsset>(products[i].value, sound)] { host.services.addSound(key, held); });
            }
        }
    if (tx) (void)tx->commit();
    for (const auto& each : publish) each();
    for (const auto& product : products) tellLosses(inst, product);
    if (outcome.generated) {
        // Its key may be read by other threads just now.
        auto& node = inst.contentNodes[inst.contentKeys.at(outcome.asset)];
        node.op = std::move(outcome.generated->op);
        node.inputs = std::move(outcome.generated->inputs);
    }
    ++host.contentTurn;
    return {};
}

Status Host::tryOnDemand() {
    auto& impl = *impl_;
    std::vector<std::string> assets;
    for (const auto& node : impl.active->contentNodes) if (node.onDemand && !node.internal) assets.push_back(node.key);
    if (assets.empty()) return {};
    Demand demand(impl);
    constexpr std::size_t ahead = 16;  // All at once would need the memory for all.
    for (std::size_t i = 0; i < assets.size() + ahead; ++i) {
        if (i < assets.size()) demand.load(i, assets[i]);
        if (i < ahead || i - ahead >= assets.size()) continue;
        auto outcome = demand.result(i - ahead);
        if (outcome->failed) return Error{outcome->failed->code, assets[i - ahead], toSource(impl.active->maps, (outcome->failed->path.empty() ? "" : outcome->failed->path + ": ") + outcome->failed->message)};
    }
    return {};
}

Status Host::loadNow(const std::string& asset) {
    Demand demand(*impl_);
    demand.load(0, asset);
    auto outcome = demand.result(0);
    if (!outcome->failed) outcome->failed = adopt(*impl_->active, *outcome);
    if (outcome->failed) return outcome->failed;
    impl_->active->asked.insert(asset);
    return {};
}
void Host::unload(const std::string& asset) {
    impl_->active->asked.erase(asset);
    letGo(*impl_->active, {asset});
}

namespace {
// The keys of what `roots` are made of. What a generator named itself is known by the inputs of its asset only.
std::set<std::string> namesOf(const Instance& inst, const std::vector<std::string>& roots) {
    std::set<std::string> out;
    for (const auto i : madeOf(inst, roots)) {
        const auto& node = inst.contentNodes[i];
        out.insert(node.key);
        out.insert(node.inputs.begin(), node.inputs.end());
    }
    return out;
}
}  // namespace

void letGo(Instance& inst, const std::vector<std::string>& assets) {
    auto& host = *inst.host;
    ++host.contentTurn;
    auto roots = startRoots(inst);
    roots.insert(roots.end(), inst.asked.begin(), inst.asked.end());
    for (auto& scene : sceneRoots(host, true)) roots.push_back(std::move(scene));
    if (host.demand)
        for (auto& asset : host.demand->loading()) roots.push_back(std::move(asset));
    const auto stays = namesOf(inst, roots);
    std::optional<render::Resources::Transaction> tx;
    if (host.services.resources) tx.emplace(host.services.resources->begin());
    for (const auto& key : namesOf(inst, assets)) {
        const auto product = inst.contentGraph->products().find(key);
        if (stays.contains(key) || product == inst.contentGraph->products().end()) continue;
        if (std::holds_alternative<content::SoundAsset>(*product->second.value) && host.services.addSound && !product->second.internal) host.services.addSound(key, nullptr);
        if (const auto uploaded = inst.uploadedAssets.extract(key); uploaded && tx) {
            for (const auto h : uploaded.mapped().meshes) (void)tx->release(h);
            for (const auto h : uploaded.mapped().materials) (void)tx->release(h);
            for (const auto h : uploaded.mapped().textures) (void)tx->release(h);
        }
        inst.contentGraph->remove(key);
        if (inst.waiting.contains(key)) {  // The generator runs again the next time.
            auto& node = inst.contentNodes[inst.contentKeys.at(key)];
            node.op.clear(), node.inputs.clear();
        }
    }
    if (tx) (void)tx->commit();
}
}  // namespace haniya::script
