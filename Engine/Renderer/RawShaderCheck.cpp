// A raw shader reads its inputs after bindMaterial(), in each stage. One that forgets it compiles and draws wrong pictures.
#include "RawShaderCheck.hpp"
#include "SceneLibrary.hpp"
#include <algorithm>
#include <map>
#include <regex>
#include <set>

namespace haniya::renderer::detail {
namespace {
std::string withoutComments(std::string code) {  // Lines stay where they are.
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        if (code[i] != '/' || (code[i + 1] != '/' && code[i + 1] != '*')) continue;
        const bool line = code[i + 1] == '/';
        const auto end = std::min(line ? code.find('\n', i) : code.find("*/", i + 2), code.size());
        for (; i < end; ++i) if (code[i] != '\n') code[i] = ' ';
        if (!line && end < code.size()) code[end] = code[end + 1] = ' ';
    }
    return code;
}

struct Function {
    std::string text;  // With its parameters.
    std::size_t line;
};

// All that look like `name(...) {`; `if` and `for` among them are never asked for.
std::multimap<std::string, Function> functionsIn(const std::string& code) {
    static const std::regex head(R"((\w+)\s*\(([^;{}()]|\([^()]*\))*\)\s*(:\s*\w+\s*)?\{)");
    std::multimap<std::string, Function> out;
    for (std::sregex_iterator it(code.begin(), code.end(), head), none; it != none; ++it) {
        auto end = std::size_t(it->position() + it->length());
        for (int depth = 1; depth && end < code.size(); ++end) depth += code[end] == '{' ? 1 : code[end] == '}' ? -1 : 0;
        const auto from = std::size_t(it->position());
        out.insert({(*it)[1], {code.substr(from, end - from), std::size_t(1 + std::count(code.begin(), code.begin() + std::ptrdiff_t(from), '\n'))}});
    }
    return out;
}

// The names in the code by which a function reads what bindMaterial() finds. Those that are given a material need none.
std::vector<std::regex> readsOf(const ShaderSource& source) {
    std::vector<std::regex> out;
    for (const auto& u : source.uniforms) out.emplace_back("\\bu\\s*\\.\\s*" + u.name + "\\b");
    for (const auto& t : source.textures) out.emplace_back("\\btexture_" + t.name + "\\b|\\bsample_" + t.name + "\\s*\\(([^(),]|\\([^()]*\\))*\\)");
    for (const auto& b : source.buffers) out.emplace_back("\\bbuffer_" + b + "\\b");
    return out;
}
}

std::optional<base::Error> findUnbound(const ShaderSource& source, const std::map<std::string, std::string, std::less<>>& files) {
    auto functions = functionsIn(withoutComments(source.code));
    for (const auto& [name, code] : files)
        if (name != sceneLibraryName) functions.merge(functionsIn(withoutComments(code)));
    static const std::regex word(R"(\b(\w+)\s*\()"), ownU(R"(\w\s+u\s*[;=,)])");
    const auto reads = readsOf(source);
    for (const char* stage : {"vsMain", "fsMain"}) {
        std::set<std::string> seen{stage};
        std::vector<std::string> open{stage};
        std::string found;
        bool bound = false;
        while (!open.empty() && !bound) {
            const auto name = std::move(open.back());
            open.pop_back();
            for (auto [it, end] = functions.equal_range(name); it != end; ++it) {
                const auto& text = it->second.text;
                for (std::sregex_iterator call(text.begin(), text.end(), word), none; call != none; ++call) {
                    bound |= (*call)[1] == "bindMaterial";
                    if (seen.insert((*call)[1]).second) open.push_back((*call)[1]);
                }
                const bool shadowed = std::regex_search(text, ownU);
                for (std::size_t i = 0; i < reads.size() && found.empty(); ++i)
                    if (std::smatch m; !(shadowed && i < source.uniforms.size()) && std::regex_search(text, m, reads[i])) found = m.str();
            }
        }
        if (bound || found.empty()) continue;
        const auto entry = functions.find(stage);
        return base::Error{base::ErrorCode::Script, "shader." + source.name, "line " + std::to_string(entry->second.line) + ": " + stage + " reads " + found
            + " without bindMaterial(); each stage calls it first, with materialOf(instance), or with 0u in a pass without a scene"};
    }
    return {};
}
}
