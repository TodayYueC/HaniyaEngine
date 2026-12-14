#include "Obj.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace haniya {
namespace {
using Text = std::string_view;
using Vector = std::array<double, 3>;
constexpr size_t maxVertices = 3'000'000;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Text token(Text& line) {
    const auto start = line.find_first_not_of(" \t\r");
    if (start == Text::npos) return {};
    line.remove_prefix(start);
    const auto word = line.substr(0, line.find_first_of(" \t\r"));
    line.remove_prefix(word.size());
    return word;
}

template<class T>
T number(Text word) {
    if (word.starts_with('+')) {
        word.remove_prefix(1);
        check(!word.starts_with('-'), "invalid sign");
    }
    check(!word.empty(), "missing number");
    T value{};
    const auto end = word.data() + word.size();
    const auto result = std::from_chars(word.data(), end, value);
    check(result.ec == std::errc{} && result.ptr == end && std::isfinite(double(value)), "invalid number");
    return value;
}

int indexOf(Text word, int count) {
    const int i = number<int>(word);
    check(i && i >= -count && i <= count, "index out of range");
    return i < 0 ? count + i : i - 1;
}

Vector cross(Vec3 a, Vec3 b, Vec3 c) {
    Vector u{}, v{};
    for (int i = 0; i < 3; ++i) {
        u[i] = double(b[i]) - a[i];
        v[i] = double(c[i]) - a[i];
    }
    return {u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]};
}

struct Point {
    double x, y;
    Vec3 position;
};

double turn(Point a, Point b, Point c) {
    return (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
}

bool intersects(Point a, Point b, Point c, Point d) {
    auto separate = [](double x, double y, double z, double w) {
        return std::max(x,y) < std::min(z,w) || std::max(z,w) < std::min(x,y);
    };
    return !separate(a.x,b.x,c.x,d.x) && !separate(a.y,b.y,c.y,d.y) &&
           turn(a,b,c)*turn(a,b,d) <= 0 && turn(c,d,a)*turn(c,d,b) <= 0;
}

void triangulate(const std::vector<Vec3>& face, Geometry& mesh, size_t& budget) {
    const size_t n = face.size();
    check(n >= 3, "incomplete face");
    check(3*(n-2) <= maxVertices - mesh.vertices.size(), "triangle limit exceeded");
    auto emit = [&](Vec3 a, Vec3 b, Vec3 c) {
        for (auto p : {a,b,c}) mesh.vertices.push_back({p, {}, {1,1,1}});
    };
    if (n == 3) return emit(face[0], face[1], face[2]);

    // Project along the dominant component of the signed area vector.
    Vector normal{};
    double span = 0;
    for (size_t i = 1; i < n; ++i) {
        const auto area = cross(face[0], face[i], face[(i+1)%n]);
        for (int j = 0; j < 3; ++j) {
            normal[j] += area[j];
            span = std::max(span, std::abs(double(face[i][j])-face[0][j]));
        }
    }
    int axis = 0;
    for (int i = 1; i < 3; ++i)
        if (std::abs(normal[i]) > std::abs(normal[axis])) axis = i;
    check(normal[axis] != 0, "zero area polygon");
    const int sign = normal[axis] > 0 ? 1 : -1;
    std::vector<Point> ring;
    for (auto p : face) {
        double dot = 0;
        for (int i = 0; i < 3; ++i) dot += normal[i]*(double(p[i])-face[0][i]);
        check(std::abs(dot) <= 1e-5*span*std::abs(normal[axis]), "non-planar polygon");
        ring.push_back({p[(axis+1)%3], p[(axis+2)%3], p});
    }
    auto charge = [&] {
        check(budget != 0, "polygon work limit exceeded");
        --budget;
    };
    for (size_t i = 0; i < n; ++i) {
        const auto a = ring[i], b = ring[(i+1)%n], c = ring[(i+2)%n];
        check(turn(a,b,c) != 0 || (b.x-a.x)*(c.x-b.x)+(b.y-a.y)*(c.y-b.y) > 0,
              "overlapping polygon edges");
        for (size_t j = i+2; j < n; ++j) {
            if (!i && j == n-1) continue;
            charge();
            check(!intersects(a,b,ring[j],ring[(j+1)%n]), "self-intersecting polygon");
        }
    }
    while (ring.size() > 3) {
        const auto count = ring.size();
        for (size_t i = 0; i < count; ++i) {
            charge();
            const auto prev = (i+count-1)%count, next = (i+1)%count;
            const auto a = ring[prev], b = ring[i], c = ring[next];
            if (sign*turn(a,b,c) <= 0) continue;
            bool ear = true;
            for (size_t j = 0; j < count; ++j) {
                charge();
                if (j == prev || j == i || j == next) continue;
                const auto p = ring[j];
                if (sign*turn(a,b,p)>=0 && sign*turn(b,c,p)>=0 && sign*turn(c,a,p)>=0) {
                    ear = false;
                    break;
                }
            }
            if (!ear) continue;
            emit(a.position,b.position,c.position);
            ring.erase(ring.begin()+i);
            break;
        }
        check(ring.size() < count, "cannot triangulate polygon");
    }
    check(sign*turn(ring[0],ring[1],ring[2]) > 0, "invalid final triangle");
    emit(ring[0].position,ring[1].position,ring[2].position);
}

void normalize(Geometry& mesh) {
    auto& v = mesh.vertices;
    check(!v.empty(), "no faces");
    for (int i = 0; i < 3; ++i) {
        double lo = v.front().position[i], hi = lo;
        for (const auto& vertex : v) {
            lo = std::min(lo, double(vertex.position[i]));
            hi = std::max(hi, double(vertex.position[i]));
        }
        check(hi-lo <= std::numeric_limits<float>::max(), "bounds overflow");
        mesh.sourceSize[i] = float(hi-lo);
        for (auto& vertex : v)
            vertex.position[i] = hi == lo ? 0 : float((vertex.position[i]-lo)/(hi-lo)-.5);
    }
    for (size_t i = 0; i < v.size(); i += 3) {
        const auto [x,y,z] = cross(v[i].position,v[i+1].position,v[i+2].position);
        const double length = std::sqrt(x*x+y*y+z*z);
        check(length > 0, "degenerate triangle");
        v[i].normal = v[i+1].normal = v[i+2].normal = Vec3{float(x/length),float(y/length),float(z/length)};
    }
}
} // namespace

Geometry loadObj(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto bytes = input.tellg();
    check(bytes > 0 && bytes <= 64*1024*1024, "OBJ: unreadable, empty or larger than 64 MiB");
    std::string data(static_cast<size_t>(bytes), '\0');
    check(bool(input.seekg(0).read(data.data(), bytes)), "OBJ: read failed");
    check(data.find('\0') == Text::npos, "OBJ: embedded NUL");
    Text rest(data);
    if (rest.starts_with("\xef\xbb\xbf")) rest.remove_prefix(3);
    Geometry mesh{};
    std::vector<Vec3> positions, face;
    int uv = 0, normals = 0;
    size_t budget = 50'000'000, lineNumber = 0;
    try {
        while (!rest.empty()) {
            ++lineNumber;
            auto line = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(rest.size(), line.size()+1));
            check(line.size() <= 65536, "line too long");
            line = line.substr(0, line.find('#'));
            const auto op = token(line);
            if (op.empty() || op == "g") continue;
            if (op == "o") {
                check(!token(line).empty(), "missing object name");
                continue;
            }
            if (op == "s") {
                auto group = token(line);
                check(group == "off" || group == "on" || number<int>(group) >= 0, "invalid smoothing group");
            } else if (op == "v" || op == "vn") {
                Vec3 p{};
                for (auto& x : p) x = number<float>(token(line));
                if (op == "v") {
                    auto w = token(line);
                    check(w.empty() || number<float>(w) == 1, "unsupported vertex weight or color");
                    check(positions.size() < maxVertices, "position limit exceeded");
                    positions.push_back(p);
                } else {
                    check(p != Vec3{}, "zero normal");
                    check(++normals <= int(maxVertices), "normal limit exceeded");
                }
            } else if (op == "vt") {
                number<float>(token(line));
                for (int i = 0; i < 2; ++i) {
                    auto t = token(line);
                    if (!t.empty()) number<float>(t);
                }
                check(++uv <= int(maxVertices), "UV limit exceeded");
            } else if (op == "f") {
                face.clear();
                int format = -1;
                for (auto ref = token(line); !ref.empty(); ref = token(line)) {
                    check(face.size() < 4096, "face vertex limit exceeded");
                    const auto slash = ref.find('/');
                    face.push_back(positions[indexOf(ref.substr(0,slash), int(positions.size()))]);
                    int fields = 0;
                    if (slash != Text::npos) {
                        ref.remove_prefix(slash+1);
                        const auto second = ref.find('/');
                        if (second != 0) {
                            indexOf(ref.substr(0,second), uv);
                            fields |= 1;
                        }
                        if (second != Text::npos) {
                            indexOf(ref.substr(second+1), normals);
                            fields |= 2;
                        }
                    }
                    check(format == -1 || format == fields, "mixed face formats");
                    format = fields;
                }
                triangulate(face, mesh, budget);
            } else if (op == "mtllib" || op == "usemtl") {
                throw std::runtime_error("MTL materials unsupported");
            } else {
                throw std::runtime_error("unsupported directive: " + std::string(op.substr(0,64)));
            }
            check(token(line).empty(), "unexpected extra fields");
        }
    } catch (const std::runtime_error& error) {
        throw std::runtime_error("OBJ line " + std::to_string(lineNumber) + ": " + error.what());
    }
    normalize(mesh);
    return mesh;
}
} // namespace haniya
