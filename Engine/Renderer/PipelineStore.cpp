#include "PipelineStore.hpp"
#include <haniya/base/Digest.hpp>

#include <algorithm>
#include <array>
#include <string_view>
#include <type_traits>
#include <cstring>

namespace haniya::renderer::detail {

struct PipelineStore::Made {
    enum class State { Asked, Waiting, Making, Done };
    gpu::Device* device{};
    std::string key;
    std::optional<Desc> desc;                  // Until it is made; its code is here, since shaders may change meanwhile.
    std::array<std::vector<std::uint32_t>, 2> code;
    std::atomic<State> state = State::Asked;   // Changes with the lock held.
    std::optional<base::Error> error;
    gpu::PipelineHandle handle;
    ~Made() {
        if (handle) device->destroy(handle);
    }
};

namespace {
class Key {
public:
    template<class T> Key& add(const T& value) requires std::is_arithmetic_v<T> || std::is_enum_v<T> {
        text.append(reinterpret_cast<const char*>(&value), sizeof value);
        return *this;
    }
    Key& add(const gpu::BlendPart& p) { return add(p.src).add(p.dst).add(p.op); }
    Key& add(const gpu::ColorState& s) { return add(s.color).add(s.alpha).add(s.channels); }
    Key& add(const gpu::ShaderStage& s) {
        add(s.entry.size()).text += s.entry;
        const std::string_view code(reinterpret_cast<const char*>(s.spirv.data()), s.spirv.size_bytes());
        add(code.size()).add(base::Hasher{}.text(code).value()).add(base::Hasher{}.u64(1).text(code).value());
        add(s.constants.size());
        for (const auto& [id, value] : s.constants) add(id).add(value);
        return *this;
    }
    Key& add(const gpu::VertexBinding& b) { return add(b.binding).add(b.stride).add(b.perInstance); }
    Key& add(const gpu::VertexAttribute& a) { return add(a.location).add(a.binding).add(a.format).add(a.offset); }
    template<class T> Key& add(const std::vector<T>& list) {
        add(list.size());
        for (const auto& each : list) add(each);
        return *this;
    }
    std::string text;
};
}  // namespace

PipelineStore::~PipelineStore() {
    {
        const std::lock_guard held(lock_);
        ending_ = true;
    }
    more_.notify_all();
    for (auto& thread : threads_) thread.join();
}

Pipe PipelineStore::want(gpu::GraphicsPipelineDesc d) {
    Key key;
    key.add('g').add(d.vertex).add(d.fragment).add(d.bindings).add(d.attributes).add(d.colors).add(d.colorStates).add(d.depth.has_value()).add(d.depth.value_or(gpu::Format{}));
    key.add(d.topology).add(d.cull).add(d.blend).add(d.stencil.has_value());
    if (const auto& s = d.stencil) key.add(s->compare).add(s->reference).add(s->readMask).add(s->writeMask).add(s->fail).add(s->depthFail).add(s->pass);
    key.add(d.depthWrite).add(d.depthCompare).add(d.depthBias).add(d.depthBiasSlope).add(d.pushConstantBytes).add(d.samples).add(d.alphaToCoverage);
    return want(std::move(key.text), std::move(d));
}

Pipe PipelineStore::want(gpu::ComputePipelineDesc d) {
    Key key;
    key.add('c').add(d.compute).add(d.pushConstantBytes);
    return want(std::move(key.text), std::move(d));
}

Pipe PipelineStore::want(std::string key, Desc desc) {
    auto& pipe = known_[key];
    if (pipe) return pipe;
    pipe = std::make_shared<Made>();
    pipe->device = device_;
    pipe->key = std::move(key);
    const auto keep = [&](gpu::ShaderStage& stage, std::size_t i) {
        pipe->code[i].assign(stage.spirv.begin(), stage.spirv.end());
        stage.spirv = pipe->code[i];
    };
    if (auto* graphics = std::get_if<gpu::GraphicsPipelineDesc>(&desc)) keep(graphics->vertex, 0), keep(graphics->fragment, 1);
    else keep(std::get<gpu::ComputePipelineDesc>(desc).compute, 0);
    pipe->desc = std::move(desc);
    return pipe;
}

void PipelineStore::forget(const Pipe& pipe) {
    if (const auto it = known_.find(pipe->key); it != known_.end() && it->second == pipe) known_.erase(it);
}

void PipelineStore::make(Made& made) {
    auto result = std::visit([&](const auto& desc) { return device_->createPipeline(desc); }, *made.desc);
    if (auto* error = std::get_if<base::Error>(&result)) made.error = std::move(*error);
    else made.handle = std::get<gpu::PipelineHandle>(result);
    made.desc.reset();
    made.code = {};
    {
        const std::lock_guard held(lock_);
        made.state = Made::State::Done;
    }
    made_.notify_all();
}

void PipelineStore::work() {
    std::unique_lock held(lock_);
    for (;;) {
        ++idle_;
        more_.wait(held, [&] { return ending_ || !waiting_.empty(); });
        --idle_;
        if (ending_) return;
        const auto pipe = std::move(waiting_.front());
        waiting_.pop_front();
        if (pipe->state != Made::State::Waiting) continue;  // Somebody could not wait.
        pipe->state = Made::State::Making;
        held.unlock();
        make(*pipe);
        held.lock();
    }
}

void PipelineStore::begin(const Pipe& pipe) {
    const std::lock_guard held(lock_);
    if (pipe->state != Made::State::Asked) return;
    pipe->state = Made::State::Waiting;
    waiting_.push_back(pipe);
    // The others are left to the game, whose frames go on.
    const std::size_t most = std::max(1u, std::thread::hardware_concurrency() / 2);
    if (waiting_.size() > idle_ && threads_.size() < most) threads_.emplace_back([this] { work(); });
    more_.notify_one();
}

bool PipelineStore::done(const Pipe& pipe) { return pipe->state == Made::State::Done; }

base::Result<gpu::PipelineHandle> PipelineStore::finish(const Pipe& pipe) {
    if (!done(pipe)) {
        std::unique_lock held(lock_);
        if (pipe->state == Made::State::Asked || pipe->state == Made::State::Waiting) {
            pipe->state = Made::State::Making;
            held.unlock();
            make(*pipe);
        } else {
            made_.wait(held, [&] { return done(pipe); });
        }
    }
    if (pipe->error) return *pipe->error;
    return pipe->handle;
}

base::Result<gpu::PipelineHandle> Pipelines::handle(const Pipe& pipe, bool patient) {
    if ((patient && !rehearsing) || PipelineStore::done(pipe)) return store->finish(pipe);
    store->begin(pipe);
    if (rehearsing) missing.push_back(pipe);
    return gpu::PipelineHandle{};
}

}  // namespace haniya::renderer::detail
