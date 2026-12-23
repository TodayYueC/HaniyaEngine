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
    return a == GraphAccess::Sampled || a == GraphAccess::CopyRead || a == GraphAccess::DepthRead ||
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

template<class Handle> std::uint64_t handleKey(Handle h) noexcept { return std::uint64_t{h.generation} << 32 | h.index; }

// One pass's accesses grouped by resource, so that each run of equal ids is one resource's uses.
template<class Resource>
std::vector<std::pair<Resource, GraphAccess>> grouped(std::vector<std::pair<Resource, GraphAccess>> uses) {
    std::stable_sort(uses.begin(), uses.end(), [](const auto& a, const auto& b) { return a.first.id < b.first.id; });
    return uses;
}

// How one pass touches one resource.
struct PassUse {
    std::size_t pass;
    bool read = false, write = false;
};

// Every pass that touches each resource, in declaration order.
template<class Uses>
std::vector<std::vector<PassUse>> usesOf(std::size_t resources, const std::vector<PassNode>& passes, Uses PassNode::* member,
                                         bool (*reads)(GraphAccess), bool (*writes)(GraphAccess)) {
    std::vector<std::vector<PassUse>> out(resources);
    for (std::size_t i = 0; i < passes.size(); ++i)
        for (const auto& [resource, access] : passes[i].*member) {
            auto& uses = out[resource.id];
            if (uses.empty() || uses.back().pass != i) uses.push_back({i});
            uses.back().read |= reads(access);
            uses.back().write |= writes(access);
        }
    return out;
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
        if (!std::isfinite(scale) || scale <= 0.0f)
            return Error{ErrorCode::OutOfRange, std::string(path), "target scale must be positive"};
        if (width != 0 || height != 0)
            return Error{ErrorCode::InvalidValue, std::string(path), "target cannot specify both scale and fixed width/height"};
        const double w = std::round(mainWidth * double(scale)), h = std::round(mainHeight * double(scale));
        if (std::max(w, h) > double(UINT32_MAX)) return Error{ErrorCode::OutOfRange, std::string(path), "target scale makes it too large"};
        return std::pair{static_cast<std::uint32_t>(std::max(w, 1.)), static_cast<std::uint32_t>(std::max(h, 1.))};
    }
    // The upper bound is the device's and is checked when the target is created.
    if (width == 0 || height == 0)
        return Error{ErrorCode::OutOfRange, std::string(path), "target dimensions must be at least 1"};
    return std::pair{width, height};
}

GraphTexture PassGraph::importTexture(gpu::TextureHandle texture, std::string name) {
    const auto [it, inserted] = importedTextures_.try_emplace(handleKey(texture), static_cast<std::uint32_t>(textures_.size()));
    if (inserted) textures_.push_back({true, std::move(name), {}, texture});
    return {it->second};
}

GraphBuffer PassGraph::importBuffer(gpu::BufferHandle buffer, std::string name) {
    const auto [it, inserted] = importedBuffers_.try_emplace(handleKey(buffer), static_cast<std::uint32_t>(buffers_.size()));
    if (inserted) buffers_.push_back({std::move(name), buffer});
    return {it->second};
}

GraphTexture PassGraph::createTexture(std::string name, const gpu::TextureDesc& desc) {
    textures_.push_back({false, std::move(name), desc, {}});
    return {static_cast<std::uint32_t>(textures_.size() - 1)};
}

bool PassGraph::written(GraphTexture t) const {
    return textures_[t.id].imported || std::ranges::any_of(passes_, [&](const PassNode& p) {
        return std::ranges::any_of(p.textures, [&](const auto& use) { return use.first == t && isTexWrite(use.second); });
    });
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
        for (const auto& [t, a] : p.textures) {
            if (!t || t.id >= textures_.size())
                return Error{ErrorCode::InvalidValue, where, "invalid graph texture handle"};
            if (a == GraphAccess::BufferRead || a == GraphAccess::BufferWrite || a == GraphAccess::BufferReadWrite)
                return Error{ErrorCode::InvalidValue, where, "buffer access used on texture"};
        }
        const auto texUses = grouped(p.textures);
        for (std::size_t at = 0, end = 0; at < texUses.size(); at = end) {
            const auto tid = texUses[at].first.id;
            while (end < texUses.size() && texUses[end].first.id == tid) ++end;
            if (end - at == 1 && texUses[at].second != GraphAccess::StorageReadWrite) continue;
            const std::string tlabel = textures_[tid].name.empty() ? ("#" + std::to_string(tid)) : textures_[tid].name;
            bool hasRead = false, hasWrite = false, hasRW = false, hasStorage = false, hasNonStorage = false;
            std::size_t writes = 0;
            for (std::size_t k = at; k < end; ++k) {
                const GraphAccess a = texUses[k].second;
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
            if ((hasRW && end - at > 1) || (hasRead && hasWrite) || writes > 1)
                return Error{ErrorCode::Conflict, where,
                             "pass '" + p.name + "' has conflicting read/write access on texture '" + tlabel + "'"};
            // Storage access needs the GENERAL layout for the whole pass; sampling needs a read-only one.
            if (hasStorage && hasNonStorage)
                return Error{ErrorCode::Conflict, where, "pass '" + p.name + "' uses texture '" + tlabel + "' as both a storage image and a sampled texture"};
        }
        for (const auto& [b, a] : p.buffers) {
            if (!b || b.id >= buffers_.size())
                return Error{ErrorCode::InvalidValue, where, "invalid graph buffer handle"};
            if (a != GraphAccess::BufferRead && a != GraphAccess::BufferWrite && a != GraphAccess::BufferReadWrite)
                return Error{ErrorCode::InvalidValue, where, "texture access used on buffer"};
        }
        const auto bufUses = grouped(p.buffers);
        for (std::size_t at = 0, end = 0; at < bufUses.size(); at = end) {
            const auto bid = bufUses[at].first.id;
            while (end < bufUses.size() && bufUses[end].first.id == bid) ++end;
            const std::string blabel = buffers_[bid].name.empty() ? ("#" + std::to_string(bid)) : buffers_[bid].name;
            bool hasRead = false, hasWrite = false, hasRW = false;
            std::size_t writes = 0;
            for (std::size_t k = at; k < end; ++k) {
                const GraphAccess a = bufUses[k].second;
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
            if ((hasRW && end - at > 1) || (hasRead && hasWrite) || writes > 1)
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

    // Implicit edges: single-writer transients link writer -> every reader regardless of declaration
    // order (so A reads t1 writes t2, B reads t2 writes t1 forms a cycle); everything else follows
    // declaration order.
    auto followDeclarations = [&](const std::vector<PassUse>& uses) {
        std::size_t lastWriter = SIZE_MAX;
        std::vector<std::size_t> readers;
        for (const auto& use : uses) {
            if (lastWriter != SIZE_MAX) addEdge(lastWriter, use.pass);
            if (use.write) {
                for (std::size_t reader : readers) addEdge(reader, use.pass);
                readers.clear();
                lastWriter = use.pass;
            }
            if (use.read) readers.push_back(use.pass);
        }
    };
    const auto texUses = usesOf(textures_.size(), passes_, &PassNode::textures, isTexRead, isTexWrite);
    const auto bufUses = usesOf(buffers_.size(), passes_, &PassNode::buffers, isBufRead, isBufWrite);
    const auto writes = [](const PassUse& use) { return use.write; };
    for (std::size_t t = 0; t < textures_.size(); ++t) {
        const auto& uses = texUses[t];
        if (textures_[t].imported || std::count_if(uses.begin(), uses.end(), writes) != 1) {
            followDeclarations(uses);
            continue;
        }
        const std::size_t writer = std::find_if(uses.begin(), uses.end(), writes)->pass;
        for (const auto& use : uses)
            if (use.read && use.pass != writer) addEdge(writer, use.pass);
    }
    for (const auto& uses : bufUses) followDeclarations(uses);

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
            if (isTexRead(a) && !textures_[t.id].imported && std::none_of(texUses[t.id].begin(), texUses[t.id].end(), writes))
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
    std::set<std::uint32_t> sampledImages;  // handle indices; transients share images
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
            else if (a == GraphAccess::Sampled || a == GraphAccess::DepthRead) {
                list.use(textures_[t.id].handle);
                sampledImages.insert(textures_[t.id].handle.index);
            }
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
        // An image that was sampled, drawn here and is sampled again needs more than its layout transition on
        // Intel UHD 770, which kept sampling the old picture: a persistent texture showed the previous frame's,
        // a transient that reuses an earlier one's image showed that one's.
        bool sampledLater = false;
        for (const auto& [t, a] : p.textures) {
            if (!isTexWrite(a)) continue;
            textures_[t.id].written = true;
            sampledLater |= a == GraphAccess::ColorWrite && lastRead[t.id] > step &&
                            (textures_[t.id].imported || sampledImages.contains(textures_[t.id].handle.index));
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
