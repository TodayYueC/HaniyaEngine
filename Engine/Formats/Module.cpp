// The module's side of FormatModule.hpp, compiled into every format module.
#include "Module.hpp"
#include "../Import/FormatModule.hpp"

#ifdef _WIN32
#define HANIYA_MODULE extern "C" __declspec(dllexport)
#else
#define HANIYA_MODULE extern "C" __attribute__((visibility("default")))
#endif

namespace haniya::formats {
template<class T> using Result = base::Result<T>;
namespace {
using importers::module::Call;
using importers::module::Problem;
using importers::module::Text;
using importers::module::text;

Error errorOf(const Problem& p) { return {ErrorCode(p.code), std::string(p.where.view()), std::string(p.what.view())}; }

// Images inside or beside a model are read by the engine, which knows every format.
class Images final : public Decoder {
public:
    explicit Images(const Call& call) : call_(call) {}
    std::string_view name() const noexcept override { return "image"; }
    std::uint32_t version() const noexcept override { return 1; }
    assets::Kind kind() const noexcept override { return assets::Kind::Image; }
    std::vector<std::string_view> extensions() const override { return {}; }
    bool matches(std::string_view) const override { return true; }
    Result<assets::Scan> scan(std::string_view) const override { return assets::Scan{}; }
    Result<Value> decode(const Source& source, const Settings& settings, std::vector<Loss>&) const override {
        Text encoded{};
        Problem problem{};
        if (!call_.image(call_.host, text(source.path), text(source.bytes), std::uint32_t(settings.usage), &encoded, &problem)) return errorOf(problem);
        return content::decodeValue({reinterpret_cast<const std::uint8_t*>(encoded.data), encoded.size}, std::string(source.path));
    }

private:
    const Call& call_;
};

template<class F> void run(const Call& call, F&& body) {
    const auto failed = [&](const Error& e) {
        const Problem problem{std::int32_t(e.code), text(e.path), text(e.message)};
        call.fail(call.host, &problem);
    };
    try {
        for (const auto& reader : readers)
            if (reader.format == call.format.view()) return body(reader);
        failed({ErrorCode::Unsupported, {}, "the module does not read this format"});
    } catch (const Error& e) {
        failed(e);
    } catch (const std::bad_alloc&) {
        failed({ErrorCode::Exhausted, {}, "out of memory"});
    } catch (const std::exception& e) {
        failed({ErrorCode::Corrupt, {}, e.what()});
    }
}
}

HANIYA_MODULE std::uint32_t haniya_format_version() { return importers::module::version; }

HANIYA_MODULE void haniya_format_decode(const Call* call) {
    run(*call, [&](const Reader& reader) {
        assets::Importers table;
        (void)table.add(std::make_unique<Images>(*call));
        const Source source{call->path.view(), call->bytes.view(),
                            [&](std::string_view path) -> Result<std::string_view> {
                                Text bytes{};
                                Problem problem{};
                                if (!call->file(call->host, text(path), &bytes, &problem)) return errorOf(problem);
                                return bytes.view();
                            },
                            &table};
        Settings settings;
        settings.scale = call->scale;
        settings.lightScale = call->lightScale;
        settings.size = call->size;
        settings.origin = call->origin.view();
        settings.layer = call->layer.view();
        settings.usage = Usage(call->usage);
        settings.face = call->face;
        settings.frames = Frames(call->frames);
        settings.strict = call->strict != 0;
        settings.lights = call->lights != 0;
        settings.cameras = call->cameras != 0;
        settings.skipMissing = call->skipMissing != 0;
        settings.limit.bytes = std::size_t(call->limit);
        std::vector<Loss> losses;
        const auto value = reader.decode(source, settings, losses);
        for (const auto& loss : losses) call->loss(call->host, text(loss.where), text(loss.what));
        const auto encoded = content::encode(value);
        call->value(call->host, {reinterpret_cast<const char*>(encoded.data()), encoded.size()});
    });
}

HANIYA_MODULE void haniya_format_scan(const Call* call) {
    run(*call, [&](const Reader& reader) {
        if (!reader.scan) return;
        for (const auto& r : reader.scan(call->bytes.view()).references) call->reference(call->host, text(r.field), text(r.uri), std::int32_t(r.kind));
    });
}
}
