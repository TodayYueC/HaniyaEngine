#pragma once
// The pipelines of a renderer, by what they are made from. A graphics driver may take a quarter of a second for one,
// so they are made on other cores wherever somebody can do without them for a moment.
#include <haniya/gpu/Gpu.hpp>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace haniya::renderer::detail {

class PipelineStore {
public:
    struct Made;  // One pipeline, from when it was asked for.
    using Pipe = std::shared_ptr<Made>;

    explicit PipelineStore(gpu::Device& device) : device_(&device) {}
    ~PipelineStore();
    PipelineStore(const PipelineStore&) = delete;

    // The same description gives the same pipeline. Nothing is made yet.
    Pipe want(gpu::GraphicsPipelineDesc desc);
    Pipe want(gpu::ComputePipelineDesc desc);
    // For shaders that were compiled anew: the next one who wants it gets another. It lives as long as somebody has it.
    void forget(const Pipe& pipe);

    void begin(const Pipe& pipe);  // On another core, if nobody has begun yet.
    static bool done(const Pipe& pipe);
    // Makes it here if nobody has begun, and waits otherwise.
    base::Result<gpu::PipelineHandle> finish(const Pipe& pipe);

private:
    using Desc = std::variant<gpu::GraphicsPipelineDesc, gpu::ComputePipelineDesc>;
    Pipe want(std::string key, Desc desc);
    void work();
    void make(Made& made);

    gpu::Device* device_;
    std::map<std::string, Pipe> known_;  // Only for the thread that draws.
    std::mutex lock_;
    std::condition_variable more_, made_;
    std::deque<Pipe> waiting_;
    std::vector<std::thread> threads_;
    std::size_t idle_ = 0;
    bool ending_ = false;
};
using Pipe = PipelineStore::Pipe;

// How one renderer uses the store.
struct Pipelines {
    std::shared_ptr<PipelineStore> store;
    // A rehearsal goes through a whole frame for the sake of what it asks for here; its commands are thrown away.
    bool rehearsing = false;
    std::vector<Pipe> missing;  // Of the rehearsal, begun but not done.

    // A null handle where the pipeline is not there yet: always in a rehearsal, and for those who are not patient.
    base::Result<gpu::PipelineHandle> handle(const Pipe& pipe, bool patient = true);
};

}  // namespace haniya::renderer::detail
