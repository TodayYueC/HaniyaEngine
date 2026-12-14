#include "Viewport.hpp"
#include "Frustum.hpp"

#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace haniya {
namespace {

constexpr Color accent{255, 207, 92, 255};
constexpr Color horizon{35, 46, 65, 255};
constexpr Color backdrop{15, 21, 32, 255};

Vector3 xyz(const Vec3& v) { return {v[0], v[1], v[2]}; }

Color parseColor(std::string_view text) {
    unsigned rgb = 0;
    if (text.size() == 7 && text.front() == '#') {
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data() + 1, end, rgb, 16);
        if (result.ec == std::errc{} && result.ptr == end) return GetColor((rgb << 8) | 255u);
    }
    return {155, 178, 211, 255};
}

bool solid(const Entity& e) {
    return e.size[0] > 0 && (e.kind == "sphere" ||
        (e.kind == "box" && e.size[1] > 0 && e.size[2] > 0));
}

bool overlay(const Entity& e) {
    return e.size[0] > 0 && (e.kind == "disc" || (e.kind == "rect" && e.size[1] > 0));
}

Rectangle bounds(const Entity& e) {
    return {e.position[0] - e.size[0]*0.5f, e.position[1] - e.size[1]*0.5f,
            e.size[0], e.size[1]};
}

void drawOverlay(const Entity& e, Color color, float margin) {
    if (e.kind == "disc") {
        DrawCircleSector({e.position[0], e.position[1]}, e.size[0]*0.5f + margin,
                         0, 360, 0, color);
    } else {
        auto r = bounds(e);
        DrawRectangleRec({r.x - margin, r.y - margin, r.width + 2*margin, r.height + 2*margin}, color);
    }
}

// Bake the fixed studio lighting into unit normals, not into per-entity meshes.
struct Sample {
    Vector3 normal;
    float gain;
    float highlight;
};

Sample light(Vector3 n) {
    const float key = std::max(0.0f, Vector3DotProduct(n, {-0.48f, 0.84f, 0.25f}));
    const float shine = std::max(0.0f, Vector3DotProduct(n, {-0.1f, 0.81f, 0.577f}));
    return {n, 0.55f + 0.12f*n.y + 0.54f*key, 5.0f + 44.0f*std::pow(shine, 28.0f)};
}

Color shade(Color base, const Sample& s) {
    auto channel = [&](unsigned char c) {
        return static_cast<unsigned char>(std::min(255.0f, c*s.gain + s.highlight));
    };
    return {channel(base.r), channel(base.g), channel(base.b), 255};
}

void vertex(Vector3 p, Color c) {
    rlColor4ub(c.r, c.g, c.b, c.a);
    rlVertex3f(p.x, p.y, p.z);
}

void box(Vector3 center, Vector3 half, Color base, bool unlit) {
    constexpr Vector3 axes[] = {{1,0,0}, {0,1,0}, {0,0,1}};
    for (int i = 0; i < 3; ++i) {
        for (float sign : {-1.0f, 1.0f}) {
            const auto n = Vector3Scale(axes[i], sign);
            const auto face = Vector3Add(center, Vector3Multiply(n, half));
            const auto u = Vector3Multiply(axes[(i + 1)%3], half);
            const auto v = Vector3Scale(Vector3Multiply(axes[(i + 2)%3], half), sign);
            const auto a = Vector3Subtract(Vector3Subtract(face, u), v);
            const auto b = Vector3Subtract(Vector3Add(face, u), v);
            const auto c = Vector3Add(Vector3Add(face, u), v);
            const auto d = Vector3Add(Vector3Subtract(face, u), v);
            const Color tint = unlit ? base : shade(base, light(n));
            vertex(a, tint); vertex(b, tint); vertex(c, tint);
            vertex(a, tint); vertex(c, tint); vertex(d, tint);
        }
    }
}

constexpr int slices = 40;
constexpr int stacks = 20;

const auto& sphereSamples() {
    static const auto samples = [] {
        std::array<std::array<Sample, slices>, stacks + 1> result{};
        for (int j = 0; j <= stacks; ++j) {
            const float lat = PI*(static_cast<float>(j)/stacks - 0.5f);
            const float r = (j == 0 || j == stacks) ? 0.0f : std::cos(lat);
            for (int i = 0; i < slices; ++i) {
                const float lon = 2*PI*i/slices;
                result[j][i] = light({r*std::cos(lon), std::sin(lat), r*std::sin(lon)});
            }
        }
        return result;
    }();
    return samples;
}

void sphere(Vector3 center, float radius, Color base, bool unlit) {
    struct Point { Vector3 p; Color color; };
    std::array<Point, slices> rings[2];
    auto emit = [](const Point& v) { vertex(v.p, v.color); };
    for (int j = 0; j <= stacks; ++j) {
        auto& row = rings[j%2];
        const auto& prev = rings[1 - j%2];
        const auto& samples = sphereSamples()[j];
        for (int i = 0; i < slices; ++i) {
            const auto& s = samples[i];
            row[i] = {Vector3Add(center, Vector3Scale(s.normal, radius)), unlit ? base : shade(base, s)};
        }
        if (j == 0) continue;
        for (int i = 0; i < slices; ++i) {
            const int k = (i + 1)%slices;
            if (j != 1) { emit(prev[i]); emit(row[i]); emit(prev[k]); }
            if (j != stacks) { emit(prev[k]); emit(row[i]); emit(row[k]); }
        }
    }
}

// Decorative grid and soft contact shadows never occlude selectable geometry.
void ground(const Scene& scene, const Frustum* frustum, DrawStats& stats) {
    rlDisableDepthTest();
    rlBegin(RL_LINES);
    for (int i = -15; i <= 15; ++i) {
        const float p = static_cast<float>(i);
        const Color grid{149, 176, 201, static_cast<unsigned char>(i%5 == 0 ? 56 : 27)};
        const Color x = i == 0 ? Color{238, 121, 120, 125} : grid;
        const Color z = i == 0 ? Color{95, 167, 248, 135} : grid;
        for (float end : {-16.0f, 16.0f}) {
            vertex({0, 0, p}, x); vertex({end, 0, p}, ColorAlpha(x, 0));
            vertex({p, 0, 0}, z); vertex({p, 0, end}, ColorAlpha(z, 0));
        }
    }
    rlEnd();
    rlBegin(RL_TRIANGLES);
    const auto& circle = sphereSamples()[stacks/2];
    for (const auto& e : scene.entities) {
        if (!solid(e)) continue;
        const bool round = e.kind == "sphere";
        const float height = round ? e.size[0] : e.size[1];
        const float gap = std::max(0.0f, e.position[1] - height*0.5f);
        const Vector3 center{e.position[0], 0, e.position[2]};
        const Vector3 scale{0.83f*e.size[0], 0, 0.83f*(round ? e.size[0] : e.size[2])};
        // A shadow can remain on-screen when its caster is above the viewport.
        if (frustum && !frustum->intersects(center, scale)) continue;
        ++stats.shadows;
        const Color shadow{3, 7, 15, static_cast<unsigned char>(155/(1 + gap))};
        for (int i = 0; i < slices; ++i) {
            vertex(center, shadow);
            vertex(Vector3Add(center, Vector3Multiply(scale, circle[(i + 1)%slices].normal)), BLANK);
            vertex(Vector3Add(center, Vector3Multiply(scale, circle[i].normal)), BLANK);
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

// Parameter t is forward depth, so clipping works for off-axis pixels too.
Ray pixelRay(Camera3D camera, int width, int height, Vector2 pixel) {
    const auto forward = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    const auto right = Vector3Normalize(Vector3CrossProduct(forward, camera.up));
    const auto up = Vector3CrossProduct(right, forward);
    const bool ortho = camera.projection == CAMERA_ORTHOGRAPHIC;
    const float extent = ortho ? camera.fovy*0.5f : std::tan(camera.fovy*DEG2RAD*0.5f);
    const auto offset = Vector3Add(Vector3Scale(right, (2*pixel.x - width)*extent/height),
                                   Vector3Scale(up, (height - 2*pixel.y)*extent/height));
    if (ortho) return {Vector3Add(camera.position, offset), forward};
    return {camera.position, Vector3Add(forward, offset)};
}

constexpr double miss = std::numeric_limits<double>::infinity();

double hitDepth(const Entity& e, Ray ray) {
    const auto delta = Vector3Subtract(ray.position, xyz(e.position));
    if (e.kind == "sphere") {
        const auto d = ray.direction;
        const double radius = e.size[0]*0.5;
        const auto dot = [](Vector3 a, Vector3 b) {
            return double(a.x)*b.x + double(a.y)*b.y + double(a.z)*b.z;
        };
        const double a = dot(d, d), b = dot(delta, d);
        const double disc = b*b - a*(dot(delta, delta) - radius*radius);
        return disc < 0 ? miss : (-b - std::sqrt(disc))/a;
    }

    const Vec3 origin{delta.x, delta.y, delta.z};
    const Vec3 dir{ray.direction.x, ray.direction.y, ray.direction.z};
    double enter = -miss, leave = miss;
    for (int i = 0; i < 3; ++i) {
        const double h = e.size[i]*0.5;
        if (dir[i] == 0) {
            if (std::abs(origin[i]) > h) return miss;
            continue;
        }
        const double a = (-h - origin[i])/dir[i], b = (h - origin[i])/dir[i];
        enter = std::max(enter, std::min(a, b));
        leave = std::min(leave, std::max(a, b));
        if (enter > leave) return miss;
    }
    return enter;
}

} // namespace

Camera3D viewCamera(const CameraRig& rig) {
    const auto position = xyz(rig.position), target = xyz(rig.target);
    const auto forward = Vector3Normalize(Vector3Subtract(target, position));
    const auto up = std::abs(forward.y) > .99999f ? Vector3{0,0,-1} : Vector3{0,1,0};
    return {position, target, up, rig.orthographic ? rig.span : rig.fov,
            rig.orthographic ? CAMERA_ORTHOGRAPHIC : CAMERA_PERSPECTIVE};
}

constexpr unsigned multiplier = 0x9e3779u;

Color objectColor(std::size_t index) {
    // Odd multiplication permutes 24-bit IDs without collisions; adjacent IDs look distinct.
    const auto rgb = (static_cast<unsigned>(index) + 1u) * multiplier;
    return GetColor((rgb << 8) | 255u);
}

unsigned objectCode(Color color) {
    // Newton iteration doubles the number of valid low bits of the modular inverse.
    constexpr unsigned inverse = [] {
        unsigned x = 1;
        for (int i = 0; i < 5; ++i) x *= 2u - multiplier*x;
        return x;
    }();
    static_assert(multiplier * inverse == 1u);
    const unsigned rgb = (unsigned(color.r) << 16) | (unsigned(color.g) << 8) | color.b;
    return (rgb * inverse) & 0xffffffu;
}

static void renderSolids(const Scene& scene, const RenderAssets& assets, Camera3D camera,
                         std::string_view selected, bool ids, bool cull, DrawStats& stats) {
    BeginMode3D(camera);
    const Frustum frustum(MatrixMultiply(rlGetMatrixModelview(),rlGetMatrixProjection()));
    if (!ids) ground(scene, cull ? &frustum : nullptr, stats);
    bool batching = false;
    for (std::size_t i = 0; i < scene.entities.size(); ++i) {
        const auto& e = scene.entities[i];
        if (!solid(e)) continue;
        const bool round = e.kind == "sphere";
        const auto half = round ? Vector3Scale({1,1,1}, e.size[0]*.5f) : Vector3Scale(xyz(e.size),.5f);
        if (cull && !frustum.intersects(xyz(e.position), half)) {
            ++stats.culled3D;
            continue;
        }
        ++stats.submitted3D;
        Color base = ids ? objectColor(i) : parseColor(e.color);
        if (!selected.empty() && selected == e.id) base = ColorLerp(base, accent, 0.32f);
        if (!e.model.empty()) {
            if (batching) {
                rlEnd();
                rlDrawRenderBatchActive();
                batching = false;
            }
            stats.triangles3D += assets.drawModel(e, base);
            ++stats.modelDraws;
            continue;
        }
        if (!batching) {
            rlBegin(RL_TRIANGLES);
            batching = true;
        }
        if (round) sphere(xyz(e.position), half.x, base, ids);
        else box(xyz(e.position), half, base, ids);
        stats.triangles3D += round ? 2*slices*(stacks-1) : 12;
    }
    if (batching) rlEnd();
    if (!selected.empty()) {
        for (const auto& e : scene.entities) {
            if (e.id != selected || !solid(e)) continue;
            const auto p = xyz(e.position);
            if (e.kind == "sphere") {
                for (Vector3 axis : {Vector3{1,0,0}, Vector3{0,1,0}, Vector3{0,0,1}})
                    DrawCircle3D(p, e.size[0]*0.51f, axis, axis.z ? 0.0f : 90.0f, accent);
            } else {
                DrawCubeWiresV(p, Vector3Scale(xyz(e.size), 1.01f), accent);
            }
        }
    }
    EndMode3D();
}

static DrawStats render(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height,
                        std::string_view selected, bool ids, bool cull) {
    DrawStats stats;
    ClearBackground(ids ? BLACK : backdrop);
    if (width <= 0 || height <= 0) return stats;
    if (!ids) DrawRectangleGradientV(0, 0, width, height, horizon, backdrop);
    if (std::any_of(scene.entities.begin(),scene.entities.end(),solid))
        renderSolids(scene, assets, camera, selected, ids, cull, stats);
    for (std::size_t i = 0; i < scene.entities.size(); ++i) {
        const auto& e = scene.entities[i];
        if (!overlay(e)) continue;
        const float dx = e.size[0]*.5f;
        const float dy = e.kind == "disc" ? dx : e.size[1]*.5f;
        if (cull && selected != e.id &&
            (e.position[0]+dx < 0 || e.position[0]-dx > width ||
             e.position[1]+dy < 0 || e.position[1]-dy > height)) {
            ++stats.culled2D;
            continue;
        }
        ++stats.submitted2D;
        const auto tint = ids ? objectColor(i) : parseColor(e.color);
        if (!e.texture.empty()) {
            const auto texture = assets.sprites.get(e);
            const Rectangle source{0,0,float(texture.width),float(texture.height)};
            DrawTexturePro(texture, source, bounds(e), {}, 0, tint);
            if (selected == e.id) DrawRectangleLinesEx(bounds(e), 2, accent);
            continue;
        }
        if (!selected.empty() && selected == e.id) {
            drawOverlay(e, backdrop, 4);
            drawOverlay(e, accent, 3);
        }
        drawOverlay(e, tint, 0);
    }
    return stats;
}

DrawStats drawScene(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height,
                    std::string_view selected, bool cull) {
    return render(scene, assets, camera, width, height, selected, false, cull);
}

DrawStats drawObjectIds(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height, bool cull) {
    if (scene.entities.size() > 0xffffffu) throw std::length_error("object ID pass exceeds RGB24 capacity");
    return render(scene, assets, camera, width, height, {}, true, cull);
}

std::string pick(const Scene& scene, const RenderAssets& assets, Camera3D camera, int width, int height, Vector2 pixel) {
    if (pixel.x < 0 || pixel.y < 0 || pixel.x >= width || pixel.y >= height) return {};
    for (auto it = scene.entities.rbegin(); it != scene.entities.rend(); ++it) {
        const auto& e = *it;
        if (!overlay(e)) continue;
        if (!e.texture.empty()) {
            const auto r = bounds(e);
            if (assets.sprites.hit(e, (std::floor(pixel.x)+.5f-r.x)/r.width,
                                (std::floor(pixel.y)+.5f-r.y)/r.height)) return e.id;
            continue;
        }
        if (e.kind == "disc" ? CheckCollisionPointCircle(pixel, {e.position[0], e.position[1]}, e.size[0]*0.5f)
                             : CheckCollisionPointRec(pixel, bounds(e))) return e.id;
    }

    const Ray ray = pixelRay(camera, width, height, pixel);
    const Entity* best = nullptr;
    double depth = rlGetCullDistanceFar();
    const double nearPlane = rlGetCullDistanceNear();
    for (const auto& e : scene.entities) {
        if (!solid(e)) continue;
        double t = hitDepth(e, ray);
        if (!e.model.empty() && t <= depth) t = assets.hitDepth(e, ray);
        // Only front faces are drawn; equal depths pass raylib's LEQUAL test.
        if (t >= nearPlane && t <= depth) {
            best = &e;
            depth = t;
        }
    }
    return best ? best->id : std::string{};
}

} // namespace haniya
