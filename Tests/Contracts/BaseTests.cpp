#include <haniya/base/Version.hpp>

int main() {
    return haniya::base::contractVersion() == 1 ? 0 : 1;
}
