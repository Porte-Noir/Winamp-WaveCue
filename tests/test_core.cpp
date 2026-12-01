#include "../src/core.hpp"
#include <cstdlib>
#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed: " #expr << " at line " << __LINE__ << '\n'; return EXIT_FAILURE; } } while (false)
#include <iostream>
int main() {
    using namespace wavecue;
    Cues c;
    CHECK(add_mark(c, 2000, 30000));
    CHECK(add_mark(c, 1000, 30000));
    CHECK(!add_mark(c, 1004, 30000));
    CHECK((c.marks == std::vector<int64_t>{1000, 2000}));
    CHECK(set_start(c, 1500, 30000));
    CHECK(set_end(c, 25000, 30000));
    CHECK(!set_start(c, 26000, 30000));
    CHECK(!set_end(c, 1000, 30000));
    CHECK(valid_range(c, 30000));
    CHECK(clamp_ms(40000, 30000) == 30000);
    CHECK(path_hash(L"C:\\Music\\TRACK.mp3") == path_hash(L"c:\\music\\track.mp3"));
    CHECK(!valid_range(c, 20000));
    CHECK(!set_end(c, 1500, 30000));
    CHECK(clamp_ms(-20, 30000) == 0);
    CHECK(!add_mark(c, -1, 30000));
    CHECK(!add_mark(c, 30001, 30000));
    c.marks = {2000, 1000, 2000};
    tidy(c);
    CHECK((c.marks == std::vector<int64_t>{1000, 2000}));
    std::cout << "Tests du noyau reussis.\n";
}
