// The software canvas: exact areas, winding rules, strokes, gradients, pictures and clipping.
#include <haniya/content/Canvas.hpp>
#include <chrono>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace v = haniya::content::canvas;
#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error(#__VA_ARGS__ " at " + std::to_string(__LINE__)); } while(false)
constexpr double pi = std::numbers::pi;

struct Image {
    std::uint32_t width, height;
    std::vector<std::uint8_t> pixels = std::vector<std::uint8_t>(std::size_t(width) * height * 4);
    v::Surface surface() { return {pixels, width, height, {}, 1}; }
    const std::uint8_t* at(int x, int y) const { return &pixels[(std::size_t(y) * width + std::size_t(x)) * 4]; }
    double covered() const {
        double sum = 0;
        for (std::size_t i = 3; i < pixels.size(); i += 4) sum += pixels[i] / 255.;
        return sum;
    }
};
v::Path path(std::vector<double> commands, double scale = 100) {
    auto r = v::flatten(commands, scale);
    if (auto* e = std::get_if<haniya::base::Error>(&r)) throw std::runtime_error(e->message);
    return std::get<v::Path>(r);
}
v::Path rect(double x, double y, double w, double h) { return {{{{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, true}}; }
v::Path disc(double x, double y, double r, int n = 720) {
    v::Line line{{}, true};
    for (int i = 0; i < n; ++i) line.points.push_back({x + r * std::cos(2 * pi * i / n), y + r * std::sin(2 * pi * i / n)});
    return {line};
}
double area(const v::Path& p, bool evenOdd = false, std::uint32_t size = 100) {
    Image image{size, size};
    v::fill(image.surface(), p, {}, evenOdd);
    return image.covered();
}
bool near(double a, double b, double tolerance) { return std::abs(a - b) <= tolerance; }

void coverage() {
    CHECK(near(area(rect(10, 10, 20, 30)), 600, 1e-6));
    CHECK(near(area(rect(10.25, 10.5, 20.5, 30.25)), 20.5 * 30.25, .5));
    CHECK(near(area(disc(50, 50, 30)), pi * 900, 1.5));
    // Whatever lies outside does not matter, however far away.
    CHECK(near(area(rect(-1e6, -1e6, 1e6 + 40, 1e6 + 20)), 800, 1e-6));
    CHECK(near(area({{{{-50, 50}, {50, -50}, {150, 50}, {50, 150}}, true}}), 10000, 1e-6));
    CHECK(near(area({{{{-20, 0}, {60, 0}, {60, 100}}, true}}), 80 * 100 / 2. - 20 * 25 / 2., .5));  // A tip is cut off at x = 0.
    CHECK(area(rect(200, 10, 20, 20)) == 0 && area(rect(-50, -50, 20, 20)) == 0);
    // Overlap: nonzero keeps it, even-odd removes it, opposite winding cuts a hole.
    auto two = rect(10, 10, 40, 40);
    two.push_back(rect(30, 30, 40, 40)[0]);
    CHECK(near(area(two), 2800, 1e-6) && near(area(two, true), 2400, 1e-6));
    auto holed = rect(10, 10, 40, 40);
    holed.push_back({{{20, 20}, {20, 30}, {30, 30}, {30, 20}}, true});
    CHECK(near(area(holed), 1500, 1e-6));
    // A quadratic encloses two thirds of its triangle; four cubics make a disc.
    CHECK(near(area(path({0, 10, 80, 2, 50, 0, 90, 80, 4})), 2. / 3 * 80 * 80 / 2, 4));
    const double k = 4. / 3 * (std::sqrt(2.) - 1) * 30;
    CHECK(near(area(path({0, 80, 50, 3, 80, 50 + k, 50 + k, 80, 50, 80, 3, 50 - k, 80, 20, 50 + k, 20, 50,
                          3, 20, 50 - k, 50 - k, 20, 50, 20, 3, 50 + k, 20, 80, 50 - k, 80, 50, 4})), pi * 900, 3));
}

double stroked(const v::Path& p, v::Stroke s, v::Matrix m = {}) { return area(v::outline(p, s, m)); }

void strokes() {
    const v::Path line{{{{20, 50}, {80, 50}}, false}};
    CHECK(near(stroked(line, {10}), 600, 1e-3));
    CHECK(near(stroked(line, {10, 10, v::Cap::Square}), 700, 1e-3));
    CHECK(near(stroked(line, {10, 10, v::Cap::Round}), 600 + pi * 25, 2.5));
    const v::Path corner{{{{20, 80}, {20, 20}, {80, 20}}, false}};
    CHECK(near(stroked(corner, {10}), 1200, .5));  // Miter: two bars and the full corner square.
    CHECK(near(stroked(corner, {10, 10, v::Cap::Butt, v::Join::Bevel}), 1200 - 12.5, .5));
    CHECK(near(stroked(corner, {10, 10, v::Cap::Butt, v::Join::Round}), 1200 - 25 + pi * 25 / 4, 1));
    CHECK(near(stroked(corner, {10, 1.1}), 1200 - 12.5, .5));  // Beyond the miter limit.
    CHECK(near(stroked(rect(20, 20, 60, 60), {10}), 70. * 70 - 50. * 50, .5));
    for (const int sides : {36, 180, 720})
        CHECK(near(stroked(disc(50, 50, 30, sides), {4}), pi * (32. * 32 - 28. * 28), sides == 36 ? 5 : 3));
    CHECK(near(stroked({{{{50, 50}, {50, 50}}, false}}, {10, 10, v::Cap::Round}), pi * 25, 2.5));
    // The pen is transformed with the path, mirrored or not.
    CHECK(near(stroked(line, {10}, {.5, 0, 0, 2, 0, -50}), 600, 1e-3));
    CHECK(near(stroked(corner, {10}, {-1, 0, 0, 1, 100, 0}), 1200, .5));
}

void paints() {
    Image image{100, 10};
    v::Paint linear;
    linear.kind = v::Paint::Kind::Linear;
    linear.from = {0, 0};
    linear.to = {100, 0};
    linear.stops = {{0, {0, 0, 0, 1}}, {1, {1, 1, 1, 1}}};
    v::fill(image.surface(), rect(0, 0, 100, 10), linear);
    CHECK(near(image.at(50, 5)[0], 128.8, 1) && near(image.at(0, 0)[1], 1.3, 1) && image.at(99, 9)[3] == 255);

    Image round{100, 100};
    v::Paint radial = linear;
    radial.kind = v::Paint::Kind::Radial;
    radial.from = radial.to = {50, 50};
    radial.toRadius = 50;
    v::fill(round.surface(), rect(0, 0, 100, 100), radial);
    CHECK(near(round.at(75, 50)[0], 130, 2) && round.at(50, 50)[0] < 6 && round.at(0, 0)[0] == 255);

    // Half transparent red over blue, and over nothing.
    Image mix{4, 1};
    v::Paint blue, red;
    blue.color = {0, 0, 1, 1};
    red.color = {1, 0, 0, .5f};
    v::fill(mix.surface(), rect(0, 0, 2, 1), blue);
    v::fill(mix.surface(), rect(0, 0, 4, 1), red);
    CHECK(near(mix.at(0, 0)[0], 128, 1) && near(mix.at(0, 0)[2], 128, 1) && mix.at(0, 0)[3] == 255);
    CHECK(mix.at(3, 0)[0] == 255 && near(mix.at(3, 0)[3], 128, 1));
    v::Paint erase;
    erase.kind = v::Paint::Kind::Erase;
    v::fill(mix.surface(), rect(0, 0, 1, 1), erase);
    CHECK(mix.at(0, 0)[3] == 0 && mix.at(1, 0)[3] == 255);

    // A 2 x 1 picture drawn over 8 x 4 pixels.
    const std::uint8_t texels[8]{255, 0, 0, 255, 0, 255, 0, 255};
    Image picture{10, 6};
    v::Paint pattern;
    pattern.kind = v::Paint::Kind::Picture;
    pattern.picture = {texels, 2, 1};
    pattern.matrix = {8, 0, 0, 4, 1, 1};
    v::fill(picture.surface(), rect(1, 1, 8, 4), pattern);
    CHECK(picture.at(1, 1)[0] == 255 && picture.at(8, 4)[1] == 255 && picture.at(0, 0)[3] == 0 && picture.at(9, 5)[3] == 0);
    CHECK(near(picture.at(4, 2)[0], 159, 2));

    // Clipping to a disc and then to its left half.
    Image clipped{100, 100};
    auto cover = v::mask(100, 100, disc(50, 50, 40), false, {});
    cover = v::mask(100, 100, rect(0, 0, 50, 100), false, cover);
    auto surface = clipped.surface();
    surface.clip = cover;
    v::fill(surface, rect(0, 0, 100, 100), {});
    CHECK(near(clipped.covered(), pi * 800, 4) && clipped.at(51, 50)[3] == 0);
}

void errors() {
    const auto bad = [](std::vector<double> commands) { return std::holds_alternative<haniya::base::Error>(v::flatten(commands, 1)); };
    CHECK(bad({7, 1, 1}) && bad({1, 5}) && bad({0, 1, NAN}) && bad({.5}) && !bad({}) && !bad({4}));
    v::fill(Image{4, 4}.surface(), {}, {});
    v::Paint flat;
    flat.kind = v::Paint::Kind::Linear;
    flat.stops = {{0, {1, 1, 1, 1}}};
    Image image{4, 4};
    v::fill(image.surface(), rect(0, 0, 4, 4), flat);  // A gradient of no length paints nothing.
    CHECK(image.covered() == 0);
}

int main() try {
    coverage();
    strokes();
    paints();
    errors();
    Image large{4096, 4096};
    const auto from = std::chrono::steady_clock::now();
    v::fill(large.surface(), rect(0, 0, 4096, 4096), {});
    std::cout << "canvas tests passed; filling 4096 x 4096 took "
              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() << " ms\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
