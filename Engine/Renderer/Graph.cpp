#include "Graph.hpp"

#include <algorithm>
#include <set>

namespace haniya::renderer::detail {
using base::Error;
using base::ErrorCode;

namespace {
bool same(const gpu::TextureDesc& a, const gpu::TextureDesc& b) {
    return a.width == b.width && a.height == b.height && a.format == b.format && a.usage == b.usage && a.mips == b.mips &&
           a.dimension == b.dimension && a.layers == b.layers && a.samples == b.samples;
}
}

TexturePool::~TexturePool() {
    for (auto& e : entries_)
        device_->destroy(e.texture);
}

base::Result<gpu::TextureHandle> TexturePool::acquire(const gpu::TextureDesc& desc) {
    for (auto& e : entries_)
        if (!e.busy && same(e.desc, desc)) {
            e.busy = true;
            e.idle = 0;
            return e.texture;
        }
    auto created = device_->createTexture(desc);
    if (auto* error = std::get_if<Error>(&created))
        return *error;
    entries_.push_back({desc, std::get<gpu::TextureHandle>(created), true, 0});
    return entries_.back().texture;
}

void TexturePool::release(gpu::TextureHandle texture) {
    for (auto& e : entries_)
        if (e.texture.index == texture.index && e.texture.generation == texture.generation)
            e.busy = false;
}

void TexturePool::endFrame() {
    for (auto it = entries_.begin(); it != entries_.end();) {
        it->busy = false;
        if (++it->idle > keepFrames) {
            device_->destroy(it->texture);
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

GraphTexture Graph::import(gpu::TextureHandle texture) {
    textures_.push_back({true, {}, texture});
    return {static_cast<std::uint32_t>(textures_.size() - 1)};
}

GraphTexture Graph::create(const gpu::TextureDesc& desc) {
    textures_.push_back({false, desc, {}});
    return {static_cast<std::uint32_t>(textures_.size() - 1)};
}

void Graph::pass(std::string name, std::vector<GraphTexture> reads, std::vector<GraphTexture> writes, Run run) {
    passes_.push_back({std::move(name), std::move(reads), std::move(writes), std::move(run)});
}

base::Result<std::vector<std::string>> Graph::execute(gpu::CommandList& list, TexturePool& pool) {
    // Needed passes, walking back: a pass is needed if it writes an imported texture or a texture
    // that a later needed pass reads.
    std::vector<bool> needed(passes_.size()), wanted(textures_.size());
    for (std::size_t t = 0; t < textures_.size(); ++t)
        wanted[t] = textures_[t].imported;
    for (std::size_t p = passes_.size(); p-- > 0;) {
        const auto& pass = passes_[p];
        needed[p] = std::any_of(pass.writes.begin(), pass.writes.end(), [&](GraphTexture t) { return wanted[t.id]; });
        if (needed[p])
            for (auto t : pass.reads)
                wanted[t.id] = true;
    }
    // Lifetimes of transients over needed passes, so that pooled textures can be shared.
    std::vector<std::size_t> first(textures_.size(), SIZE_MAX), last(textures_.size(), 0), lastRead(textures_.size(), 0);
    for (std::size_t p = 0; p < passes_.size(); ++p) {
        if (!needed[p])
            continue;
        auto touch = [&](GraphTexture t) {
            first[t.id] = std::min(first[t.id], p);
            last[t.id] = std::max(last[t.id], p);
        };
        std::for_each(passes_[p].reads.begin(), passes_[p].reads.end(), touch);
        std::for_each(passes_[p].writes.begin(), passes_[p].writes.end(), touch);
        for (auto t : passes_[p].reads) lastRead[t.id] = p;
    }
    std::set<std::uint32_t> sampledImages;  // handle indices; transients share images
    std::vector<std::string> ran;
    std::vector<gpu::TextureHandle> held;
    auto cleanup = [&] {
        for (auto h : held)
            pool.release(h);
    };
    for (std::size_t p = 0; p < passes_.size(); ++p) {
        if (!needed[p])
            continue;
        for (std::size_t t = 0; t < textures_.size(); ++t)
            if (!textures_[t].imported && first[t] == p) {
                auto h = pool.acquire(textures_[t].desc);
                if (auto* error = std::get_if<Error>(&h)) {
                    cleanup();
                    return *error;
                }
                textures_[t].handle = std::get<gpu::TextureHandle>(h);
                held.push_back(textures_[t].handle);
            }
        for (auto t : passes_[p].reads) {
            list.use(textures_[t.id].handle);
            sampledImages.insert(textures_[t.id].handle.index);
        }
        if (auto error = passes_[p].run(list)) {
            cleanup();
            return *error;
        }
        // Sampled, drawn and sampled again: see PassGraph::execute.
        if (std::any_of(passes_[p].writes.begin(), passes_[p].writes.end(), [&](GraphTexture t) {
                return lastRead[t.id] > p && sampledImages.contains(textures_[t.id].handle.index);
            }))
            list.barrier();
        list.timestamp(passes_[p].name);
        ran.push_back(passes_[p].name);
        // Transients whose last use was this pass go back for later passes.
        for (std::size_t t = 0; t < textures_.size(); ++t)
            if (!textures_[t].imported && first[t] != SIZE_MAX && last[t] == p)
                pool.release(textures_[t].handle);
    }
    return ran;
}
}
