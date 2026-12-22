#include "PassGraph.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <set>
#include <unordered_map>

namespace haniya::renderer::detail {
using base::Error;
using base::ErrorCode;

namespace {
bool isTexWrite(GraphAccess a) noexcept {
    return a == GraphAccess::ColorWrite || a == GraphAccess::DepthWrite ||
           a == GraphAccess::StorageWrite || a == GraphAccess::StorageReadWrite;
}
bool isTexRead(GraphAccess a) noexcept {
    return a == GraphAccess::Sampled || a == GraphAccess::DepthRead ||
           a == GraphAccess::StorageRead || a == GraphAccess::StorageReadWrite;
}
bool isTexStorage(GraphAccess a) noexcept {
    return a == GraphAccess::StorageRead || a == GraphAccess::StorageWrite || a == GraphAccess::StorageReadWrite;
}
bool isBufWrite(GraphAccess a) noexcept {
    return a == GraphAccess::BufferWrite || a == GraphAccess::BufferReadWrite;
}
bool isBufRead(GraphAccess a) noexcept {
    return a == GraphAccess::BufferRead || a == GraphAccess::BufferReadWrite;
}

std::string findCycle(const std::vector<std::vector<std::size_t>>& adj, const std::vector<PassNode>& passes,
                      const std::vector<bool>& active) {
    std::vector<std::uint8_t> color(passes.size(), 0);
    std::vector<std::size_t> stack;
    std::string found;
    std::function<bool(std::size_t)> dfs = [&](std::size_t u) -> bool {
        color[u] = 1;
        stack.push_back(u);
        for (std::size_t v : adj[u]) {
            if (!active[v]) continue;
            if (color[v] == 1) {
                auto it = std::find(stack.begin(), stack.end(), v);
                for (; it != stack.end(); ++it) {
                    if (!found.empty()) found += " -> ";
                    found += passes[*it].name;
                }
                found += " -> " + passes[v].name;
                return true;
            }
            if (color[v] == 0 && dfs(v)) return true;
        }
        stack.pop_back();
        color[u] = 2;
        return false;
    };
    for (std::size_t i = 0; i < passes.size(); ++i)
        if (active[i] && color[i] == 0 && dfs(i))
            return found;
    return "unknown";
}
}  // namespace

base::Result<std::pair<std::uint32_t, std::uint32_t>> resolveTargetExtent(
    std::uint32_t mainWidth, std::uint32_t mainHeight, std::uint32_t width, std::uint32_t height,
    float scale, std::string_view path) {
    if (scale != 0.0f) {
        if (!std::isfinite(scale) || scale <= 0.0f || scale > 16.0f)
            return Error{ErrorCode::OutOfRange, std::string(path), "target scale must be finite in (0, 16]"};
        if (width != 0 || height != 0)
            return Error{ErrorCode::InvalidValue, std::string(path), "target cannot specify both scale and fixed width/height"};
        const long w = std::lround(static_cast<double>(mainWidth) * scale);
        const long h = std::lround(static_cast<double>(mainHeight) * scale);
        const auto cw = static_cast<std::uint32_t>(std::clamp<long>(w, 1, 16384));
        const auto ch = static_cast<std::uint32_t>(std::clamp<long>(h, 1, 16384));
        return std::pair{cw, ch};
    }
    if (width == 0 || height == 0 || width > 16384 || height > 16384)
        return Error{ErrorCode::OutOfRange, std::string(path), "target dimensions must be 1..16384"};
    return std::pair{width, height};
}

GraphTexture PassGraph::importTexture(gpu::TextureHandle texture, std::string name) {
    for (std::size_t i = 0; i < textures_.size(); ++i)
        if (textures_[i].imported && textures_[i].handle.index == texture.index &&
            textures_[i].handle.generation == texture.generation)
            return {static_cast<std::uint32_t>(i)};
    textures_.push_back({true, std::move(name), {}, texture});
    return {static_cast<std::uint32_t>(textures_.size() - 1)};
}

GraphBuffer PassGraph::importBuffer(gpu::BufferHandle buffer, std::string name) {
    for (std::size_t i = 0; i < buffers_.size(); ++i)
        if (buffers_[i].handle.index == buffer.index && buffers_[i].handle.generation == buffer.generation)
            return {static_cast<std::uint32_t>(i)};
    buffers_.push_back({std::move(name), buffer});
    return {static_cast<std::uint32_t>(buffers_.size() - 1)};
}

GraphTexture PassGraph::createTexture(std::string name, const gpu::TextureDesc& desc) {
    textures_.push_back({false, std::move(name), desc, {}});
    return {static_cast<std::uint32_t>(textures_.size() - 1)};
}

std::size_t PassGraph::addPass(PassNode pass) {
    passes_.push_back(std::move(pass));
    return passes_.size() - 1;
}

base::Result<std::vector<std::size_t>> PassGraph::compile() const {
    const std::size_t n = passes_.size();
    std::unordered_map<std::string, std::size_t> byName;
    byName.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p = passes_[i];
        if (p.name.empty())
            return Error{ErrorCode::InvalidValue, "graph.pass", "pass name cannot be empty"};
        if (!byName.emplace(p.name, i).second)
            return Error{ErrorCode::Conflict, "graph.pass." + p.name, "duplicate pass name '" + p.name + "'"};
    }

    // 1. Validate same-pass read/write conflicts.
    for (std::size_t i = 0; i < n; ++i) {
        const auto& p = passes_[i];
        const std::string where = "graph.pass." + p.name;
        std::unordered_map<std::uint32_t, std::vector<GraphAccess>> texUses;
        for (const auto& [t, a] : p.textures) {
            if (!t || t.id >= textures_.size())
                return Error{ErrorCode::InvalidValue, where, "invalid graph texture handle"};
            if (a == GraphAccess::BufferRead || a == GraphAccess::BufferWrite || a == GraphAccess::BufferReadWrite)
                return Error{ErrorCode::InvalidValue, where, "buffer access used on texture"};
            texUses[t.id].push_back(a);
        }
        for (const auto& [tid, list] : texUses) {
            const std::string tlabel = textures_[tid].name.empty() ? ("#" + std::to_string(tid)) : textures_[tid].name;
            bool hasRead = false, hasWrite = false, hasRW = false, hasStorage = false, hasNonStorage = false;
            std::size_t writes = 0;
            for (GraphAccess a : list) {
                (isTexStorage(a) ? hasStorage : hasNonStorage) = true;
                if (a == GraphAccess::StorageReadWrite) {
                    if (p.isGraphics)
                        return Error{ErrorCode::Conflict, where, "graphics pass '" + p.name + "' cannot use StorageReadWrite on '" + tlabel + "'"};
                    hasRW = true;
                    ++writes;
                } else {
                    if (isTexRead(a)) hasRead = true;
                    if (isTexWrite(a)) { hasWrite = true; ++writes; }
                }
            }
            if ((hasRW && list.size() > 1) || (hasRead && hasWrite) || writes > 1)
                return Error{ErrorCode::Conflict, where,
                             "pass '" + p.name + "' has conflicting read/write access on texture '" + tlabel + "'"};
            // Storage access needs the GENERAL layout for the whole pass; sampling needs a read-only one.
            if (hasStorage && hasNonStorage)
                return Error{ErrorCode::Conflict, where, "pass '" + p.name + "' uses texture '" + tlabel + "' as both a storage image and a sampled texture"};
        }
        std::unordered_map<std::uint32_t, std::vector<GraphAccess>> bufUses;
        for (const auto& [b, a] : p.buffers) {
            if (!b || b.id >= buffers_.size())
                return Error{ErrorCode::InvalidValue, where, "invalid graph buffer handle"};
            if (a != GraphAccess::BufferRead && a != GraphAccess::BufferWrite && a != GraphAccess::BufferReadWrite)
                return Error{ErrorCode::InvalidValue, where, "texture access used on buffer"};
            bufUses[b.id].push_back(a);
        }
        for (const auto& [bid, list] : bufUses) {
            const std::string blabel = buffers_[bid].name.empty() ? ("#" + std::to_string(bid)) : buffers_[bid].name;
            bool hasRead = false, hasWrite = false, hasRW = false;
            std::size_t writes = 0;
            for (GraphAccess a : list) {
                if (a == GraphAccess::BufferReadWrite) {
                    if (p.isGraphics)
                        return Error{ErrorCode::Conflict, where, "graphics pass '" + p.name + "' cannot use BufferReadWrite on '" + blabel + "'"};
                    hasRW = true;
                    ++writes;
                } else if (a == GraphAccess::BufferWrite) {
                    hasWrite = true;
                    ++writes;
                } else {
                    hasRead = true;
                }
            }
            if ((hasRW && list.size() > 1) || (hasRead && hasWrite) || writes > 1)
                return Error{ErrorCode::Conflict, where,
                             "pass '" + p.name + "' has conflicting read/write access on buffer '" + blabel + "'"};
        }
    }

    // 2. Build directed dependency graph (explicit + resource hazards).
    std::vector<std::vector<std::size_t>> adj(n);
    std::vector<std::set<std::size_t>> edgeSet(n);
    std::vector<std::size_t> indeg(n, 0);
    auto addEdge = [&](std::size_t u, std::size_t v) {
        if (edgeSet[u].insert(v).second) {
            adj[u].push_back(v);
            ++indeg[v];
        }
    };
    for (std::size_t i = 0; i < n; ++i) {
        for (const auto& dep : passes_[i].after) {
            auto it = byName.find(dep);
            if (it == byName.end())
                return Error{ErrorCode::MissingInput, "graph.pass." + passes_[i].name, "unknown 'after' pass '" + dep + "'"};
            if (it->second == i)
                return Error{ErrorCode::Cycle, "graph", "render graph cycle: " + dep + " -> " + dep};
            addEdge(it->second, i);
        }
        for (const auto& next : passes_[i].before) {
            auto it = byName.find(next);
            if (it == byName.end())
                return Error{ErrorCode::MissingInput, "graph.pass." + passes_[i].name, "unknown 'before' pass '" + next + "'"};
            if (it->second == i)
                return Error{ErrorCode::Cycle, "graph", "render graph cycle: " + next + " -> " + next};
            addEdge(i, it->second);
        }
    }

    // Implicit texture edges: single-writer transients link writer -> every reader regardless of
    // declaration order (so A reads t1 writes t2, B reads t2 writes t1 forms a cycle); multi-writer
    // transients and imported textures follow declaration order.
    std::vector<std::vector<std::size_t>> texWriters(textures_.size()), texReaders(textures_.size());
    for (std::size_t i = 0; i < n; ++i)
        for (const auto& [t, a] : passes_[i].textures) {
            if (isTexWrite(a)) texWriters[t.id].push_back(i);
            if (isTexRead(a)) texReaders[t.id].push_back(i);
        }
    for (std::size_t tid = 0; tid < textures_.size(); ++tid) {
        if (!textures_[tid].imported && texWriters[tid].size() == 1) {
            const std::size_t w = texWriters[tid][0];
            for (std::size_t r : texReaders[tid])
                if (r != w) addEdge(w, r);
            continue;
        }
        std::size_t lastWriter = SIZE_MAX;
        std::vector<std::size_t> readers;
        for (std::size_t i = 0; i < n; ++i) {
            bool r = false, w = false;
            for (const auto& [t, a] : passes_[i].textures)
                if (t.id == tid) { r |= isTexRead(a); w |= isTexWrite(a); }
            if (!r && !w) continue;
            if (lastWriter != SIZE_MAX && lastWriter != i) addEdge(lastWriter, i);
            if (w) {
                for (std::size_t prevR : readers)
                    if (prevR != i) addEdge(prevR, i);
                readers.clear();
                lastWriter = i;
            }
            if (r) readers.push_back(i);
        }
    }
    for (std::size_t bid = 0; bid < buffers_.size(); ++bid) {
        std::size_t lastWriter = SIZE_MAX;
        std::vector<std::size_t> readers;
        for (std::size_t i = 0; i < n; ++i) {
            bool r = false, w = false;
            for (const auto& [b, a] : passes_[i].buffers)
                if (b.id == bid) { r |= isBufRead(a); w |= isBufWrite(a); }
            if (!r && !w) continue;
            if (lastWriter != SIZE_MAX && lastWriter != i) addEdge(lastWriter, i);
            if (w) {
                for (std::size_t prevR : readers)
                    if (prevR != i) addEdge(prevR, i);
                readers.clear();
                lastWriter = i;
            }
            if (r) readers.push_back(i);
        }
    }

    // 3. Deterministic Kahn topological sort (min-heap on declaration index).
    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<std::size_t>> ready;
    for (std::size_t i = 0; i < n; ++i)
        if (indeg[i] == 0) ready.push(i);
    std::vector<std::size_t> ordered;
    ordered.reserve(n);
    while (!ready.empty()) {
        const std::size_t u = ready.top();
        ready.pop();
        ordered.push_back(u);
        for (std::size_t v : adj[u])
            if (--indeg[v] == 0) ready.push(v);
    }
    if (ordered.size() < n) {
        std::vector<bool> inCycle(n, true);
        for (std::size_t u : ordered) inCycle[u] = false;
        return Error{ErrorCode::Cycle, "graph", "render graph cycle: " + findCycle(adj, passes_, inCycle)};
    }

    // 4. Dead-pass culling (imported textures and imported buffers are observable outputs).
    std::vector<bool> needed(n, false), wantedTex(textures_.size(), false), wantedBuf(buffers_.size(), true);
    for (std::size_t t = 0; t < textures_.size(); ++t)
        wantedTex[t] = textures_[t].imported;
    for (std::size_t k = ordered.size(); k-- > 0;) {
        const std::size_t idx = ordered[k];
        const auto& p = passes_[idx];
        bool keep = p.hasSideEffects;
        for (const auto& [t, a] : p.textures)
            if (isTexWrite(a) && wantedTex[t.id]) keep = true;
        for (const auto& [b, a] : p.buffers)
            if (isBufWrite(a) && wantedBuf[b.id]) keep = true;
        needed[idx] = keep;
        if (keep) {
            for (const auto& [t, a] : p.textures)
                if (isTexRead(a)) wantedTex[t.id] = true;
            for (const auto& [b, a] : p.buffers)
                if (isBufRead(a)) wantedBuf[b.id] = true;
        }
    }
    std::vector<std::size_t> live;
    for (std::size_t idx : ordered)
        if (needed[idx]) live.push_back(idx);
    for (std::size_t idx : live)
        for (const auto& [t, a] : passes_[idx].textures)
            if (isTexRead(a) && !textures_[t.id].imported && texWriters[t.id].empty())
                return Error{ErrorCode::MissingInput, "graph.pass." + passes_[idx].name,
                             "reads transient texture '" + textures_[t.id].name + "' that no pass writes"};
    return live;
}

base::Result<std::vector<std::string>> PassGraph::execute(gpu::CommandList& list, TexturePool& pool) {
    auto compiled = compile();
    if (auto* err = std::get_if<Error>(&compiled))
        return *err;
    const auto& live = std::get<std::vector<std::size_t>>(compiled);

    std::vector<std::size_t> first(textures_.size(), SIZE_MAX), last(textures_.size(), 0), lastRead(textures_.size(), 0);
    for (std::size_t step = 0; step < live.size(); ++step) {
        const auto& p = passes_[live[step]];
        for (const auto& [t, a] : p.textures) {
            first[t.id] = std::min(first[t.id], step);
            last[t.id] = std::max(last[t.id], step);
            if (isTexRead(a)) lastRead[t.id] = step;
        }
    }

    std::vector<std::string> ran;
    std::vector<gpu::TextureHandle> held;
    std::set<std::uint32_t> dirtyBuffers, readBuffers;
    auto cleanup = [&] {
        for (auto h : held) pool.release(h);
    };

    for (std::size_t step = 0; step < live.size(); ++step) {
        const auto& p = passes_[live[step]];
        for (std::size_t t = 0; t < textures_.size(); ++t) {
            if (!textures_[t].imported && first[t] == step) {
                auto h = pool.acquire(textures_[t].desc);
                if (auto* err = std::get_if<Error>(&h)) {
                    cleanup();
                    return *err;
                }
                textures_[t].handle = std::get<gpu::TextureHandle>(h);
                held.push_back(textures_[t].handle);
            }
        }

        bool needBarrier = false;
        for (const auto& [b, a] : p.buffers) {
            if (dirtyBuffers.contains(b.id) || (isBufWrite(a) && readBuffers.contains(b.id))) {
                needBarrier = true;
                break;
            }
        }
        if (needBarrier) {
            list.barrier();
            dirtyBuffers.clear();
            readBuffers.clear();
        }

        for (const auto& [t, a] : p.textures) {
            if (isTexStorage(a))
                list.useStorage(textures_[t.id].handle);
            else if (a == GraphAccess::Sampled || a == GraphAccess::DepthRead)
                list.use(textures_[t.id].handle);
        }
        for (const auto& [b, a] : p.buffers) {
            (void)a;
            list.use(buffers_[b.id].handle);
        }
        if (p.run) {
            if (auto err = p.run(list)) {
                cleanup();
                return *err;
            }
        }
        // A persistent texture drawn here and sampled later in the same list needs more than its layout
        // transition on Intel UHD 770: materials there kept sampling the previous frame's image.
        bool sampledLater = false;
        for (const auto& [t, a] : p.textures) {
            if (!isTexWrite(a)) continue;
            textures_[t.id].written = true;
            sampledLater |= textures_[t.id].imported && a == GraphAccess::ColorWrite && lastRead[t.id] > step;
        }
        if (sampledLater) list.barrier();
        for (const auto& [b, a] : p.buffers) {
            if (isBufWrite(a)) dirtyBuffers.insert(b.id);
            if (isBufRead(a)) readBuffers.insert(b.id);
        }
        list.timestamp(p.name);
        ran.push_back(p.name);

        for (std::size_t t = 0; t < textures_.size(); ++t)
            if (!textures_[t].imported && first[t] != SIZE_MAX && last[t] == step)
                pool.release(textures_[t].handle);
    }
    return ran;
}

}  // namespace haniya::renderer::detail
