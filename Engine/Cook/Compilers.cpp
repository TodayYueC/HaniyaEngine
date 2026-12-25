#include "Compilers.hpp"
#include "Files.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>

namespace haniya::cook {
namespace {
// Both are written in Go, whose runtime begins these lines; what they say about code never does.
bool isTrace(std::string_view line) { return line.starts_with("panic: ") || line.starts_with("fatal error: ") || line.starts_with("goroutine "); }

template<class F> void eachLine(std::string_view text, F use) {
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        if (!use(text.substr(0, end))) return;
        text.remove_prefix(std::min(end + 1, text.size()));
    }
}
bool brokeDown(const Compiler& compiler, const Ran& ran) {
    if (!ran.code || ran.stopped) return false;
    bool trace = false;
    eachLine(ran.output, [&](std::string_view line) { return !(trace = isTrace(line)); });
    return trace || ran.output.find(compiler.mistake) == std::string::npos;
}
std::string codeOf(const Ran& ran) {
    char text[32];
    std::snprintf(text, sizeof text, ran.code < 0 || ran.code > 0xffff ? "0x%x" : "%d", unsigned(ran.code));
    return text;
}
std::string firstLine(const Ran& ran) {
    std::string out;
    eachLine(ran.output, [&](std::string_view line) { return (out = line.substr(0, 160)).empty(); });
    return out.empty() ? "it said nothing" : out;
}
}  // namespace

Result<Ran> run(const Compiler& compiler, const Command& command, std::vector<std::string>& notes) {
    auto first = run(command);
    if (std::holds_alternative<Error>(first) || !brokeDown(compiler, std::get<0>(first))) return first;
    if (compiler.again) compiler.again();
    auto second = run(command);
    const auto* after = std::get_if<Ran>(&second);
    const bool twice = after && brokeDown(compiler, *after);

    std::error_code ec;
    std::filesystem::create_directories(compiler.log.parent_path(), ec);
    std::ofstream log(compiler.log, std::ios::binary);
    const auto keep = [&](const char* which, const Ran& ran) { log << which << " try, exit code " << codeOf(ran) << "\n" << ran.output << "\n"; };
    keep("first", std::get<0>(first));
    if (twice) keep("second", *after);
    const auto where = log.flush() ? "all it said is in " + shown(compiler.log) : "its log " + shown(compiler.log) + " cannot be written";

    if (twice)
        return Error{ErrorCode::Unknown, {}, compiler.name + " itself broke down twice, which is no mistake in your code; try again. Exit code " + codeOf(*after) + ", " + firstLine(*after) + "; " + where};
    if (after && !after->stopped) notes.push_back(compiler.name + " itself broke down (" + firstLine(std::get<0>(first)) + ") and was started again; " + where);
    return second;
}
}
