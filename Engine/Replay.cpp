#include "Replay.hpp"
#include "Document.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace haniya {
namespace {
using Json = nlohmann::json;

// Non-cryptographic drift check over normalized authoring data and gameplay source.
std::string fingerprint(const Scene& scene) {
    std::uint64_t hash = 14695981039346656037ull;
    auto append = [&](std::string_view text) {
        for (unsigned char byte : text) {
            hash ^= byte;
            hash *= 1099511628211ull;
        }
    };
    append(serialize(scene).dump());
    if (scene.scriptSource) append(*scene.scriptSource);
    std::string result(16,'0');
    for (int i = 15; i >= 0; --i) {
        result[i] = "0123456789abcdef"[hash & 15u];
        hash >>= 4;
    }
    return result;
}

void checkAxes(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1 || std::abs(y) > 1)
        throw std::invalid_argument("replay axes must be in [-1,1]");
}
}

InputTape InputTape::parse(const Scene& initial, const Json& document) {
    const auto* sequence = &document;
    if (document.is_object()) {
        if (document.size() != 5 || !document.at("version").is_number_integer() ||
            document.at("version") != 1 || !document.at("tickHz").is_number_integer() ||
            document.at("tickHz") != 60)
            throw std::invalid_argument("expected recording version 1 at 60 Hz");
        if (!document.at("revision").is_number_integer() || document.at("revision") != initial.revision ||
            document.at("sceneHash") != fingerprint(initial))
            throw std::invalid_argument("recording does not match scene revision or content");
        sequence = &document.at("actions");
    }
    if (!sequence->is_array()) throw std::invalid_argument("expected replay array or recording");
    InputTape result;
    for (const auto& action : *sequence) {
        if (!action.is_object() || action.size() != 3 || !action.at("ticks").is_number_integer()
            || !action.at("right").is_number() || !action.at("forward").is_number())
            throw std::invalid_argument("expected ticks, right, forward");
        const auto x = action.at("right").get<double>(), y = action.at("forward").get<double>();
        checkAxes(x,y);
        const auto& count = action.at("ticks");
        if (count < 1 || count > limit - result.size())
            throw std::invalid_argument("invalid replay duration; maximum 36000 ticks");
        result.inputs_.insert(result.inputs_.end(), count.get<std::size_t>(), Input{float(x),float(y)});
    }
    return result;
}

InputTape InputTape::load(const Scene& initial, const std::filesystem::path& file) {
    return parse(initial,readDocument(file));
}

Json InputTape::encode(const Scene& initial) const {
    Json actions = Json::array();
    for (std::size_t i = 0; i < size();) {
        const auto input = inputs_[i];
        auto end = i+1;
        while (end < size() && inputs_[end] == input) ++end;
        actions.push_back({{"ticks",end-i},{"right",input.right},{"forward",input.forward}});
        i = end;
    }
    return {{"version",1},{"tickHz",60},{"revision",initial.revision},
            {"sceneHash",fingerprint(initial)},{"actions",std::move(actions)}};
}

void InputTape::save(const Scene& initial, const std::filesystem::path& file) const {
    createDocument(file,encode(initial));
}

void InputTape::record(Simulation& game, double elapsed, Input input, std::size_t stop) {
    checkAxes(input.right,input.forward);
    if (stop > limit || stop < size()) throw std::invalid_argument("invalid recording limit");
    if (game.ticks() != size()) throw std::logic_error("recording and simulation out of sync");
    if (inputs_.capacity() < stop) inputs_.reserve(stop);
    const auto count = std::min<std::size_t>(clock_.consume(elapsed),stop-size());
    for (std::size_t i = 0; i < count; ++i) {
        game.step(input);
        inputs_.push_back(input);
    }
}

void InputTape::play(Simulation& game, std::size_t steps) const {
    if (game.ticks() > size()) throw std::logic_error("simulation is past replay end");
    const auto count = std::min(steps,size() - std::size_t(game.ticks()));
    for (std::size_t i = 0; i < count; ++i) game.step(inputs_[std::size_t(game.ticks())]);
}

void InputTape::advance(Simulation& game, double elapsed) {
    play(game,clock_.consume(elapsed));
}
}
