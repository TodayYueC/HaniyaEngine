#include "Compile.hpp"
#include "Writer.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace haniya::script::native {
namespace {
// Functions are written once more for every combination of argument types they are called with, as long as that stays
// little code; further calls use the general entry. Long functions gain nothing from it and take long to compile.
constexpr std::size_t MostVariants = 6, MostInstructions = 800;
constexpr std::size_t FileSize = 200'000;  // C compilers use one processor per file.
constexpr int ModuleRoom = 128;

std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// Puts the final numbers where the code has those of the time when it was written.
void renumber(std::string& text, const std::string& marker, const std::vector<std::string>& names) {
    std::string done;
    std::size_t from = 0;
    for (std::size_t at = text.find(marker); at != std::string::npos; at = text.find(marker, from)) {
        const auto start = at + marker.size(), end = text.find(']', start);
        done.append(text, from, start - from);
        done += names[static_cast<std::size_t>(std::stoi(text.substr(start, end - start)))];
        from = end;
    }
    done.append(text, from);
    text = std::move(done);
}
}  // namespace

int Compiler::atom(int function, int pc) {
    const auto [it, fresh] = atoms_[function].try_emplace(pc, atomCount_);
    if (fresh) ++atomCount_, again = true;
    return it->second;
}
int Compiler::constant(int function, int index) {
    const auto [it, fresh] = constants_[function].try_emplace(index, constantCount_);
    if (fresh) ++constantCount_, again = true;
    return it->second;
}

Variant* Compiler::variant(int function, const std::vector<Rep>& parameters) {
    auto& all = variants_[function];
    for (const auto& v : all)
        if (!v->any && v->parameters == parameters) return v.get();
    if (all.size() > MostVariants || all.size() * program.functions[static_cast<std::size_t>(function)].code.size() > MostInstructions) return nullptr;
    again = true;
    return &create(function, false, parameters);
}

Variant& Compiler::create(int function, bool any, std::vector<Rep> parameters) {
    const auto& f = program.functions[static_cast<std::size_t>(function)];
    auto& all = variants_[function];
    auto v = std::make_unique<Variant>();
    v->function = function, v->number = static_cast<int>(all.size()), v->any = any, v->parameters = std::move(parameters);
    v->name = cat("m", f.module, "f", function - program.modules[static_cast<std::size_t>(f.module)].first);
    if (!any) v->name += cat("_", v->number);
    return *all.emplace_back(std::move(v));
}

Translation Compiler::run(const std::string& runtimeVersion) {
    Translation out;
    for (const auto& f : program.functions) {
        if (!f.refused.empty()) {
            ++out.interpreted;
            out.refused.push_back(cat(program.modules[static_cast<std::size_t>(f.module)].name, ":", f.view.line, " ", f.name.empty() ? "function" : f.name, ": ", f.refused));
            continue;
        }
        ++out.compiled;
        create(f.id, true, std::vector<Rep>(static_cast<std::size_t>(f.view.arguments), Rep::Any));
    }
    // What one function finds out about its types may change what others know.
    do {
        again = false;
        for (std::size_t f = 0; f < program.functions.size(); ++f)
            for (std::size_t n = 0; n < variants_[static_cast<int>(f)].size(); ++n) Writer(*this, *variants_[static_cast<int>(f)][n]).run();
    } while (again);

    // What a function uses of the tables that all share gets its place now: in order, so that atoms and constants of a
    // function follow each other, and with room behind every module. A small change of one leaves the C code of the
    // others as it was, and what was compiled of it can be used again.
    std::vector<std::string> cacheNames(static_cast<std::size_t>(caches)), atomNames(static_cast<std::size_t>(atomCount_)), constantNames(static_cast<std::size_t>(constantCount_));
    std::string atomPlaces, constantPlaces, functions, modules;
    int cacheAt = 0, atomAt = 0, constantAt = 0;
    const auto room = [](int& at, std::string* places) {
        for (; at % ModuleRoom; ++at)
            if (places) *places += "0, ";
    };
    std::map<std::string, std::string, std::less<>> declarations;
    std::vector<std::string> files;
    for (const auto& m : program.modules) {
        files.emplace_back();
        for (int id = m.first; id < m.first + m.count; ++id) {
            const int firstAtom = atomAt, firstConstant = constantAt;
            for (const auto& [pc, n] : atoms_[id]) atomNames[static_cast<std::size_t>(n)] = std::to_string(atomAt++), atomPlaces += cat(pc + 1, ", ");
            for (const auto& [index, n] : constants_[id]) constantNames[static_cast<std::size_t>(n)] = std::to_string(constantAt++), constantPlaces += cat(index, ", ");
            for (const auto& v : variants_[id]) {
                for (const auto& [pc, n] : v->caches) cacheNames[static_cast<std::size_t>(n)] = std::to_string(cacheAt++);
                declarations.emplace(v->name, v->text.substr(0, v->text.find(") {") + 1) + ";\n");
                if (files.back().size() > FileSize) files.emplace_back();
                files.back() += v->text;
            }
            const auto& f = program.functions[static_cast<std::size_t>(id)];
            functions += cat("    {", f.refused.empty() ? variants_[id].front()->name : "0", ", ", f.view.digest, "ull, ", firstAtom, ", ", atomAt - firstAtom, ", ", firstConstant, ", ", constantAt - firstConstant, "},\n");
        }
        room(cacheAt, nullptr), room(atomAt, &atomPlaces), room(constantAt, &constantPlaces);
        if (files.back().empty()) files.pop_back();
        modules += cat("    {", quoted(m.name), ", ", m.first, ", ", m.count, "},\n");
    }
    const std::string head = "/* Written by haniya build. */\n#include \"Inline.h\"\n";
    const auto declared = [&](const std::string& text) {
        std::set<std::string_view> used;
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        for (std::size_t at = 0; at < text.size();) {
            auto end = at;
            while (end < text.size() && word(text[end])) ++end;
            if (const std::string_view name(text.data() + at, end - at); name.starts_with('m') && declarations.contains(name)) used.insert(name);
            at = end + 1;
        }
        std::string all = head;
        for (const auto& name : used) all += declarations.find(name)->second;
        return all;
    };
    for (auto& text : files) {
        renumber(text, "U->ics[", cacheNames);
        renumber(text, "U->atoms[", atomNames);
        renumber(text, "U->constants[", constantNames);
        out.files.push_back(declared(text) + text);
    }
    std::string tables = cat("static const uint32_t atoms[] = {", atomPlaces, "0};\nstatic const uint32_t constants[] = {", constantPlaces, "0};\n");
    tables += cat("static const HnFunction functions[] = {\n", functions, "    {0, 0, 0, 0, 0, 0}};\nstatic const HnModule modules[] = {\n", modules, "    {0, 0, 0}};\n");
    tables += "#ifdef _WIN32\n__declspec(dllexport)\n#else\n__attribute__((visibility(\"default\")))\n#endif\n";
    tables += cat("const HnImage haniyaScripts = {HN_ABI, sizeof(HnApi), ", quoted(runtimeVersion), ", ", program.modules.size(), ", ", program.functions.size(), ", ", cacheAt, ", ",
                  atomAt, ", ", constantAt, ", modules, functions, atoms, constants};\n");
    out.files.push_back(declared(tables) + tables);
    return out;
}

std::vector<std::string> functionsAt(const std::string& source, const std::vector<int>& lines) {
    std::vector<std::string> out;
    std::istringstream text(source);
    std::string line, current;
    std::set<int> left(lines.begin(), lines.end());
    for (int n = 1; std::getline(text, line); ++n) {
        if (const auto at = line.rfind(") {  /* "); at != line.npos && !line.starts_with(' ')) current = line.substr(at + 8, line.size() - at - 11);
        if (left.erase(n)) {
            if (current.empty()) return {};
            if (std::ranges::find(out, current) == out.end()) out.push_back(current);
        }
    }
    return left.empty() ? out : std::vector<std::string>{};
}

Translation translate(const Program& program, const std::string& runtimeVersion) { return Compiler(program).run(runtimeVersion); }
}  // namespace haniya::script::native
