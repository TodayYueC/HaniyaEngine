// Writes what a build made as a folder the game runs from, and beside it, for developers only, the
// file that leads from there back to the TypeScript.
#include "Release.hpp"
#include "Files.hpp"
#include "Package.hpp"
#include "Zip.hpp"
#include <haniya/base/Digest.hpp>
#include <haniya/base/Paths.hpp>
#include <haniya/base/Sha256.hpp>
#include <haniya/content/Archive.hpp>
#include <haniya/content/Codec.hpp>
#include <haniya/runtime/Scene.hpp>
#include <haniya/script/Build.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <mutex>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;
constexpr const char* contentFile = "built/content.bin";
constexpr const char* shadersFile = "built/shaders.bin";
#if defined(_WIN32)
constexpr const char* scriptsFile = "built/scripts.dll";
#elif defined(__APPLE__)
constexpr const char* scriptsFile = "built/scripts.dylib";
#else
constexpr const char* scriptsFile = "built/scripts.so";
#endif
constexpr int mapFormat = 2;

std::span<const std::uint8_t> bytesOf(std::string_view text) { return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}; }
Status write(const fs::path& file, std::span<const std::uint8_t> bytes) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!out.flush()) return Error{ErrorCode::MissingInput, shown(file), "cannot be written"};
    return {};
}
std::string digestOf(std::string_view text) { return base::hex(base::Hasher{}.text(text).value()); }  // As Host::bindings.

class Release {
public:
    Release(Opened& project, const Hosting& hosting, const script::Program& program, const Stripped& stripped, const std::optional<NativeScripts>& scripts, Builder& builder, Sources& sources,
            const KnownNodes& before)
        : project_(project), hosting_(hosting), program_(program), stripped_(stripped), scripts_(scripts), builder_(builder), sources_(sources), before_(before) {}

    Result<Released> run(const Destination& to) {
        const auto& [folder, map, package, stop] = to;
        const auto zip = package ? package->zip : fs::path{};
        out_.folder = folder;
        out_.map = map;
        std::error_code ec;
        const auto within = [&](const fs::path& file) {
            const auto inside = file.lexically_relative(folder);
            return !inside.empty() && *inside.begin() != "..";
        };
        if (within(map)) return Error{ErrorCode::InvalidValue, shown(map), "the map shows the source and must not be in the release; choose a place outside of " + shown(folder)};
        if (!zip.empty() && (within(zip) || zip == map)) return Error{ErrorCode::InvalidValue, shown(zip), "the ZIP file needs a place of its own outside of " + shown(folder)};
        Replacement place(folder, {map, zip});
        if (auto error = place.recover()) return *error;
        if (fs::exists(folder, ec) && !fs::is_empty(folder, ec)) {
            // Only what an earlier build wrote may go.
            auto before = runtime::loadProject(folder);
            const auto* manifest = std::get_if<runtime::ProjectManifest>(&before);
            if (!manifest || !manifest->built) return Error{ErrorCode::Conflict, shown(folder), "is not empty and holds no earlier release; choose another folder"};
        }
        if (!zip.empty() && fs::exists(zip, ec) && !zipHas(zip, {"project.haniya", packageList}))
            return Error{ErrorCode::Conflict, shown(zip), "exists and holds no earlier package; choose another name"};
        work_ = place.work();
        if (auto error = make()) return *error;
        (void)importers::takeUsedModules();  // By the build itself.
        if (auto error = verify()) return *error;
        if (auto error = shaders()) return *error;
        if (!project_.manifest.window.loading.image.empty())
            if (const auto image = runtime::loadingImage(project_.manifest); const auto* error = std::get_if<Error>(&image)) return *error;
        auto decoders = packDecoders(work_, project_.manifest.build.formats, importers::takeUsedModules());
        if (auto* error = std::get_if<Error>(&decoders)) return *error;
        out_.decoders = std::get<0>(std::move(decoders));
        if (auto error = write(place.work(map), bytesOf(mapJson().dump(1, ' ', false, Json::error_handler_t::replace)))) return *error;
        if (package) {
            const bool wide = std::ranges::any_of(originals_, [](const auto& module) { return hasWideText(module.second); }) || std::ranges::any_of(copied_, [&](const auto& name) {
                const auto* bytes = name.ends_with(".json") ? std::get_if<Bytes>(&sources_.read(name).bytes) : nullptr;
                return bytes && hasWideText({reinterpret_cast<const char*>(bytes->data()), bytes->size()});
            });
            auto packed = cook::package(work_, project_.manifest, place.work(zip), *package, {package->run, {project_.manifest.root, package->players}, stop}, wide);
            if (auto* error = std::get_if<Error>(&packed)) return *error;
            out_.package = std::get<0>(std::move(packed));
            out_.package->zip = zip;
        }
        if (stop && stop()) return Error{ErrorCode::Conflict, shown(folder), "was stopped"};
        if (auto error = place.commit()) return *error;
        for (const auto& entry : fs::recursive_directory_iterator(folder, ec))
            if (entry.is_regular_file(ec)) ++out_.files, out_.bytes += entry.file_size(ec);
        return std::move(out_);
    }

private:
    Status copy(const std::string& path) {
        if (!copied_.insert(path).second) return {};
        const auto& file = sources_.read(path).bytes;
        if (auto* error = std::get_if<Error>(&file)) return *error;
        return write(work_ / fs::path(std::u8string(path.begin(), path.end())), std::get<Bytes>(file));
    }
    Status copyFolder(const std::string& name) {
        std::error_code ec;
        const auto root = project_.manifest.root / fs::path(std::u8string(name.begin(), name.end()));
        if (fs::is_regular_file(root, ec)) return copy(name);
        std::vector<std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(root, ec))
            if (entry.is_regular_file(ec)) files.push_back(name + "/" + shown(fs::relative(entry.path(), root, ec)));
        for (const auto& file : files) if (auto error = copy(file)) return error;
        return {};
    }

    Status make() {
        const auto& manifest = project_.manifest;
        for (const auto& [path, text] : stripped_.modules)
            if (auto error = write(work_ / path, bytesOf(text))) return error;
        auto content = pack();
        if (auto* error = std::get_if<Error>(&content)) return *error;
        if (scripts_) {
            if (auto error = write(work_ / scriptsFile, *scripts_->library)) return error;
            out_.compiler = scripts_->compiler, out_.compiledFunctions = scripts_->functions, out_.interpreted = scripts_->interpreted, out_.scriptBytes = scripts_->library->size();
            out_.notes.insert(out_.notes.end(), scripts_->notes.begin(), scripts_->notes.end());
        }
        // The licenses of the npm packages that `haniya scripts` put there.
        const auto packages = manifest.modulesDir + "/npm/";
        if (std::any_of(stripped_.modules.begin(), stripped_.modules.end(), [&](const auto& m) { return m.first.starts_with(packages); })) {
            auto text = readerOf(project_)(packages + "licenses.txt");
            if (auto* error = std::get_if<Error>(&text)) return Error{error->code, packages + "licenses.txt", "the licenses of npm packages have to come with the game; run haniya scripts again"};
            if (auto error = write(work_ / "licenses/npm.txt", std::get<Bytes>(text))) return error;
        }
        for (const auto* files : {&manifest.sounds, &manifest.fonts})
            for (const auto& [name, path] : *files) if (auto error = copy(path)) return error;
        if (const auto& image = manifest.window.loading.image; !image.empty())
            if (auto error = copy(image)) return error;
        auto packed = releasePackages(project_, program_, stripped_, work_);
        if (auto* error = std::get_if<Error>(&packed)) return Error{error->code, sourceOf(error->path), error->message};
        packages_ = std::get<0>(std::move(packed));
        out_.packages = packages_.packages;
        out_.notes.insert(out_.notes.end(), packages_.notes.begin(), packages_.notes.end());
        for (const auto& extension : project_.extensions.loaded())
            if (extension.package.empty())
                if (auto error = copy(extension.file)) return error;
        for (const auto& path : manifest.build.include) {
            std::error_code ec;
            if (!fs::exists(manifest.root / fs::path(std::u8string(path.begin(), path.end())), ec)) return Error{ErrorCode::MissingInput, "build.include", path + " does not exist"};
            if (auto error = copyFolder(path)) return error;
        }
        if (std::error_code ec; fs::is_directory(manifest.root / "licenses", ec))  // Of what the author did not make.
            if (auto error = copyFolder("licenses")) return error;
        if (manifest.build.shaderCompiler)  // New shaders may include them.
            if (auto error = copyFolder(manifest.shadersDir)) return error;
        const auto start = std::find_if(manifest.scenes.begin(), manifest.scenes.end(), [&](const auto& s) { return s.id == manifest.startScene; });
        if (start != manifest.scenes.end())
            if (auto error = copy(start->path)) return error;
        manifest_ = manifestJson(std::get<0>(content));
        return writeManifest();
    }
    Status writeManifest() { return write(work_ / "project.haniya", bytesOf(manifest_.dump(2) + "\n")); }

    // After the first second of the game has shown which ones its scripts make.
    Status shaders() {
        auto library = shaderLibrary(project_, hosting_, asked_, builder_, sources_, before_, out_.shaders);
        if (auto* error = std::get_if<Error>(&library)) return *error;
        const bool compiler = project_.manifest.build.shaderCompiler;
        if (const auto& bytes = std::get<0>(library)) {
            if (auto error = write(work_ / shadersFile, *bytes)) return error;
            manifest_["built"]["shaders"] = {{"file", shadersFile}, {"sha256", base::sha256(std::span<const std::uint8_t>(*bytes))}};
        }
        if (compiler) manifest_["built"]["shaderCompiler"] = true;
        std::size_t calls = 0;
        for (const auto& [path, text] : stripped_.modules)
            for (auto at = text.find(".compileShader("); at != text.npos; at = text.find(".compileShader(", at + 1)) ++calls;
        if (calls && !compiler) {
            std::string seen;
            for (const auto& each : asked_) seen += (seen.empty() ? "" : ", ") + each.name;
            out_.notes.push_back("scripts call ctx.compileShader in " + std::to_string(calls) + " place(s), and players have no shader compiler. " +
                                 (seen.empty() ? "None was called" : "Compiled are those of the modules and of") + std::string(" the first second of the game") + (seen.empty() ? "" : ": " + seen) +
                                 ". Any other fails in the release; declare it with defineShader, or set build.shaderCompiler");
        }
        return writeManifest();
    }

    // Writes the static content, one product after the other, and returns what Archive::open checks.
    Result<std::string> pack() {
        std::error_code ec;
        fs::create_directories(work_ / "built", ec);
        content::ArchiveWriter out(work_ / contentFile);
        for (const auto& node : program_.nodes) {
            if (!stripped_.kept.contains(node.key) && !scene_.contains(node.key)) continue;
            auto n = node;
            n.location.clear();  // The map has it.
            std::optional<content::Value> made;
            const bool asset = node.op.starts_with("asset.");
            // Sounds are small as they are in their files, and long once decoded.
            if (node.op != "asset.sound") {
                auto bytes = builder_.product((asset ? "import:" : "content:") + node.key);
                if (auto* error = std::get_if<Error>(&bytes)) return *error;
                if (drawsLevels(project_, node)) {
                    auto drawn = builder_.product("levels:" + node.key);
                    if (auto* error = std::get_if<Error>(&drawn)) return *error;
                    if (!std::get<0>(drawn)->empty()) bytes = std::move(drawn);
                }
                auto value = content::decodeValue(*std::get<0>(bytes), node.key);
                if (auto* error = std::get_if<Error>(&value)) return *error;
                if (auto* scene = std::get_if<content::SceneAsset>(&std::get<0>(value)))
                    for (auto& object : scene->objects) object.location.clear();
                made = std::get<0>(std::move(value));
                if (!stripped_.copied.contains(node.key)) {  // Nobody asks how it was made.
                    n.inputs.clear(), n.rings.clear(), n.arrays.clear(), n.blobs.clear(), n.declaredFiles.clear();
                    if (!asset) n.params.clear(), n.options.clear();
                    // What is there only by its name has to be there.
                    if (const auto* scene = std::get_if<content::SceneAsset>(&*made)) n.inputs = scene->assets;
                    else if (const auto* surface = std::get_if<content::SurfaceAsset>(&*made))
                        for (const auto& t : surface->textures) n.inputs.push_back(t.image);
                }
            }
            ++out_.packed;
            const auto fingerprint = made ? std::visit([](const auto& v) { return content::digest(v); }, *made) : 0;
            out.add(std::move(n), fingerprint, made ? &*made : nullptr);
        }
        auto sha256 = out.finish();
        if (!sha256) return Error{ErrorCode::MissingInput, shown(work_ / contentFile), "cannot be written; the disk may be full"};
        out_.contentBytes = out.bytes();
        return *sha256;
    }

    Json manifestJson(const std::string& sha256) {
        const auto& m = project_.manifest;
        const auto& file = sources_.read(shown(m.manifestPath.filename())).bytes;
        const auto& bytes = std::get<Bytes>(file);
        auto doc = Json::parse(bytes.begin(), bytes.end());
        if (!doc.contains("format")) {  // What authoring tools wrote before; see Session.md.
            doc.erase("projectId");
            doc.erase("version");
            doc.erase("entry");
        }
        doc["format"] = 2;
        doc["id"] = m.id.text();
        doc["name"] = m.name;
        for (const char* key : {"source", "build", "scenes", "startScene", "assets", "assetsDir", "packages"}) doc.erase(key);
        // Those of packages first, as in the project.
        auto libraries = packages_.libraries;
        for (const auto& file : m.extensions) if (file.package.empty()) libraries.push_back(file.path);
        if (libraries.empty()) doc.erase("extensions");
        else doc["extensions"] = libraries;
        for (const auto& s : m.scenes) {
            if (s.id != *m.startScene) continue;
            doc["scenes"] = Json::array({{{"id", s.id.text()}, {"path", s.path}}});
            doc["assets"] = Json::array();
            for (const auto& a : m.assets) {
                if (!shown_.contains(a.id)) continue;
                Json entry{{"id", a.id.text()}};
                if (a.content.empty()) entry["path"] = a.path;
                else entry["content"] = a.content;
                if (!a.member.empty()) entry["member"] = a.member;
                doc["assets"].push_back(std::move(entry));
            }
        }
        Json modules = Json::array();
        for (const auto& [path, text] : originals_) {
            const auto it = stripped_.modules.find(path);
            modules.push_back({{"path", path}, {"original", digestOf(text)}, {"text", it == stripped_.modules.end() ? "" : digestOf(it->second)}});
        }
        doc["built"] = {{"content", contentFile}, {"sha256", sha256}, {"modules", std::move(modules)}};
        for (const auto& [name, version] : packages_.packages) doc["built"]["packages"].push_back({{"name", name}, {"version", version}});
        if (scripts_) doc["built"]["scripts"] = {{"file", scriptsFile}, {"sha256", base::sha256(std::span<const std::uint8_t>(*scripts_->library))}, {"platform", runtime::platformName()}};
        return doc;
    }

    // Loads the release as the game does. Files it asks for that are not there yet belong to it.
    Status verify() {
        auto callbacks = hosting_.session ? hosting_.session(project_.manifest) : runtime::HostCallbacks{};
        callbacks.compileShader = [this](const script::ShaderCompileRequest& request) -> Status {
            if (std::find(asked_.begin(), asked_.end(), request) == asked_.end()) asked_.push_back(request);
            return {};
        };
        runtime::seeNothing(callbacks);
        Status failed;
        std::mutex one;
        callbacks.readFile = [&](std::string_view path) -> Result<Bytes> {
            const std::lock_guard held(one);  // Assets that load on demand ask from other threads.
            auto bytes = runtime::readProjectFile(work_, path, project_.limit);
            if (!std::holds_alternative<Error>(bytes)) return bytes;
            const auto& file = sources_.read(std::string(path)).bytes;
            if (std::holds_alternative<Error>(file)) return bytes;
            if (auto error = copy(std::string(path)); error && !failed) failed = error;
            return file;
        };
        auto opened = runtime::Session::open(work_, 1, std::move(callbacks));
        if (failed) return failed;
        if (auto* error = std::get_if<Error>(&opened)) return Error{error->code, error->path, "the release does not load: " + error->message};
        auto& session = *std::get<0>(opened);
        out_.work = session.host().contentWork();
        out_.edits = session.edits();
        for (auto& edit : out_.edits) edit.location = placeOf(edit);
        const auto broken = session.host().tryOnDemand();
        if (failed) return failed;
        if (broken) return Error{broken->code, broken->path, "the release cannot load it: " + broken->message};
        auto standing = standingObjects(session);
        if (failed) return failed;
        // The build has no window or device, so a game may run where this does not.
        if (auto* error = std::get_if<Error>(&standing)) out_.notes.push_back("the first second of the game does not run in the build: " + error->path + ": " + error->message);
        else out_.standing = std::get<0>(std::move(standing));
        for (auto& each : out_.standing) each.location = sourceOf(each.location);
        return {};
    }

    // The TypeScript behind a place in the JavaScript, as far as there is a source map.
    std::string sourceOf(const std::string& text) {
        const auto place = Place::parse(text);
        const auto* map = std::get_if<Bytes>(&sources_.read(place.module + ".map").bytes);
        const auto found = map ? script::sourcePlace({reinterpret_cast<const char*>(map->data()), map->size()}, place.module, place.spot.line, place.spot.column) : std::string{};
        return found.empty() ? text : found;
    }
    std::string placeOf(const runtime::EditState& edit) const {
        const auto object = objects_.find(edit.object.text());
        const auto map = object == objects_.end() ? maps_.end() : maps_.find(object->second.value("asset", ""));
        if (map == maps_.end()) return {};
        for (auto member = edit.member;; member.resize(member.rfind('/'))) {
            if (const auto it = map->second.find(member); it != map->second.end()) return it->second;
            if (member.find('/') == member.npos) return {};
        }
    }

    Json mapJson() const {
        Json out{{"format", mapFormat}, {"project", project_.manifest.id.text()}, {"name", project_.manifest.name}, {"modules", Json::object()}, {"assets", Json::object()},
                 {"objects", Json::object()}, {"removedModules", stripped_.removed}};
        for (const auto& [path, text] : originals_) {
            const auto& map = sources_.read(path + ".map").bytes;
            Json entry{{"released", stripped_.modules.contains(path)}, {"lines", std::count(text.begin(), text.end(), '\n') + 1}};
            if (const auto* bytes = std::get_if<Bytes>(&map))
                if (auto parsed = Json::parse(bytes->begin(), bytes->end(), nullptr, false); parsed.is_object()) entry["map"] = std::move(parsed);
            out["modules"][path] = std::move(entry);
        }
        std::map<std::string, const script::Generator*> functions;
        for (const auto& g : program_.generators) functions.emplace(g.key, &g);
        for (std::size_t i = 0; i < program_.nodes.size(); ++i) {
            const auto& n = program_.nodes[i];
            Json entry{{"op", n.op}, {"lifetime", content::lifetimeName(n.lifetime)}, {"source", n.location}, {"member", n.memberPath}, {"inputs", n.inputs},
                       {"params", n.params}, {"options", n.options}, {"seed", std::to_string(n.seed)}, {"internal", n.internal}};
            if (i < program_.declared.size() && program_.declared[i].kind == script::Declared::Kind::Node) entry["javascript"] = program_.declared[i].code;
            if (const auto g = functions.find(n.key); g != functions.end()) entry["generator"] = g->second->function;
            out["assets"][n.key] = std::move(entry);
        }
        for (const auto& [id, about] : objects_) out["objects"][id] = about;
        out["maps"] = maps_;
        return out;
    }

public:
    Status prepare() {
        auto listed = runtime::Session::loadSources(project_.manifest);
        if (auto* error = std::get_if<Error>(&listed)) return *error;
        if (!project_.manifest.entry.empty()) for (auto& s : std::get<0>(listed)) originals_.emplace(s.path, std::move(s.text));
        for (const auto& node : program_.nodes) {
            if (node.op != "scene.map" || node.internal) continue;
            auto value = content::decodeValue(node.blobs.at("value"), node.key);
            if (auto* error = std::get_if<Error>(&value)) return *error;
            auto& members = maps_[node.key];
            for (const auto& object : std::get<content::SceneAsset>(std::get<0>(value)).objects) members.emplace(object.key, object.location);
            objects_.emplace(runtime::mapObject(node.key).text(), Json{{"scene", ""}, {"name", node.key}, {"asset", node.key}});
        }
        auto scene = runtime::startScene(project_.manifest);
        if (auto* error = std::get_if<Error>(&scene)) return *error;
        const auto& start = std::get<0>(scene);
        if (!start) return {};
        auto nodes = runtime::sceneContent(project_.manifest, *start, *project_.importers);
        if (auto* error = std::get_if<Error>(&nodes)) return *error;
        for (const auto& node : std::get<0>(nodes)) if (!node.internal) scene_.insert(node.key);
        for (const auto& object : start->objects) {
            Json about{{"scene", start->path}, {"name", object.name}};
            if (object.asset) {
                shown_.insert(*object.asset);
                auto shows = runtime::shownAsset(project_.manifest, *object.asset);
                if (const auto* asset = std::get_if<runtime::ShownAsset>(&shows)) about["asset"] = asset->content, about["part"] = asset->member;
            }
            objects_.insert_or_assign(object.id.text(), std::move(about));
        }
        return {};
    }

private:
    Opened& project_;
    const Hosting& hosting_;
    const script::Program& program_;
    const Stripped& stripped_;
    const std::optional<NativeScripts>& scripts_;
    Builder& builder_;
    Sources& sources_;
    const KnownNodes& before_;
    std::vector<script::ShaderCompileRequest> asked_;
    Json manifest_;
    ReleasedPackages packages_;
    fs::path work_;
    std::set<std::string> copied_, scene_;
    std::set<base::AssetId> shown_;
    std::map<std::string, std::string> originals_;
    std::map<std::string, Json> objects_;
    std::map<std::string, std::map<std::string, std::string>> maps_;  // Where the objects of scenes in modules are written.
    Released out_;
};
}  // namespace

Result<Released> writeRelease(Opened& project, const Hosting& hosting, const script::Program& program, const Stripped& stripped, const std::optional<NativeScripts>& scripts, Builder& builder,
                              Sources& sources, const KnownNodes& before, const Destination& to) {
    Release release(project, hosting, program, stripped, scripts, builder, sources, before);
    if (auto error = release.prepare()) return *error;
    auto out = release.run(to);
    if (auto* made = std::get_if<Released>(&out)) made->removedModules = stripped.removed, made->notes.insert(made->notes.begin(), stripped.notes.begin(), stripped.notes.end());
    return out;
}

Result<std::string> trace(std::string_view map, const std::string& what) {
    const auto doc = Json::parse(map, nullptr, false);
    if (!doc.is_object() || doc.value("format", 0) != mapFormat) return Error{ErrorCode::Corrupt, {}, "not a map that haniya build --out wrote"};
    const auto unknown = [&](const std::string& why) { return Error{ErrorCode::MissingInput, what, why}; };
    const auto source = [&](const std::string& text) -> std::string {  // TypeScript when there is a source map.
        const auto place = Place::parse(text);
        const auto it = doc.at("modules").find(place.module);
        if (it == doc.at("modules").end() || !it->contains("map")) return text;
        auto found = script::sourcePlace(it->at("map").dump(), place.module, place.spot.line, place.spot.column);
        return found.empty() ? text : found;
    };
    Json out{{"asked", what}};
    if (const auto place = Place::parse(what); place.spot.line && doc.at("modules").contains(place.module)) {
        const auto& m = doc.at("modules").at(place.module);
        if (place.spot.line > m.at("lines").get<std::uint32_t>()) return unknown("the build added this line; it holds results of static content");
        out["source"] = source(what);
        out["mapped"] = m.contains("map");
        return out.dump(2);
    }
    // "<object id>" or "<object id>/<member>" is what a pick says about things a scene placed.
    auto name = what;
    const auto slash = what.find('/');
    if (const auto object = doc.at("objects").find(what.substr(0, slash)); object != doc.at("objects").end()) {
        out["object"] = object.key();
        out["scene"] = object->at("scene");
        out["name"] = object->at("name");
        if (!object->contains("asset")) return out.dump(2);
        name = object->at("asset").get<std::string>();
        const auto part = object->value("part", "");
        if (!part.empty()) name += "/" + part;
        if (slash != what.npos) name += what.substr(slash);
    }
    // The longest key that the name starts with; what follows is the part of the model.
    const auto& assets = doc.at("assets");
    for (auto key = name;;) {
        if (const auto it = assets.find(key); it != assets.end()) {
            std::vector<std::string> member = it->at("member").get<std::vector<std::string>>();
            for (std::size_t at = key.size(); at < name.size();) {
                const auto end = std::min(name.find('/', at + 1), name.size());
                member.push_back(name.substr(at + 1, end - at - 1));
                at = end;
            }
            out["asset"] = key;
            out["memberRef"] = member;
            out["source"] = it->at("source");
            if (const auto placed = doc.at("maps").find(key); placed != doc.at("maps").end())
                for (auto object = name.size() > key.size() ? name.substr(key.size() + 1) : std::string{}; !object.empty(); object.resize(object.rfind('/') == object.npos ? 0 : object.rfind('/')))
                    if (const auto at = placed->find(object); at != placed->end()) {
                        out["source"] = *at;
                        out["placed"] = object;
                        break;
                    }
            for (const char* field : {"op", "lifetime", "params", "options", "inputs", "seed"}) out[field] = it->at(field);
            if (it->contains("generator")) out["generator"] = source(it->at("generator").get<std::string>());
            return out.dump(2);
        }
        const auto cut = key.rfind('/');
        if (cut == key.npos) break;
        key.resize(cut);
    }
    return unknown("neither a place in a module, an asset nor an object of this release");
}
}
