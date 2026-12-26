// The check of the bytes, without a drive. A check that misses damage would
// call a broken copy right.

#include "../src/content.h"
#include "../src/ranges.h"

#include <cstdio>
#include <vector>

namespace {

int failures = 0;

void expect(bool holds, const char* what)
{
    if (!holds) {
        printf("FAILED: %s\n", what);
        ++failures;
    }
}

std::vector<std::byte> piece(std::uint32_t number, std::uint64_t offset, std::size_t size)
{
    std::vector<std::byte> data(size);
    content::fill(number, offset, data);
    return data;
}

void the_check_sees_every_kind_of_damage()
{
    const std::vector<std::byte> good = piece(7, 100, 1000);
    expect(content::identify(100, good) == 7u, "a piece says its file");
    expect(!content::first_difference(7, 100, good), "a right piece is right at any offset");
    expect(content::first_difference(8, 100, good).has_value(), "a piece of another file");
    expect(content::first_difference(7, 116, good).has_value(), "a piece at another place");

    std::vector<std::byte> bad = good;
    bad[999] ^= std::byte{1};
    expect(content::first_difference(7, 100, bad) == 999u, "one wrong bit in the last byte");

    const std::vector<std::byte> hole(1000);
    expect(!content::identify(100, hole), "zeros say no file");
}

void the_last_piece_says_its_file()
{
    const std::uint64_t size = content::round_up(4097);
    expect(size == 4104, "the size is rounded up");
    expect(content::identify(4096, piece(7, 4096, 8)) == 7u, "the last 8 bytes");
}

void a_file_is_whole_only_without_a_gap()
{
    Ranges ranges;
    ranges.add(0, 10);
    ranges.add(20, 30);
    expect(!ranges.covers(0, 30), "a gap");
    ranges.add(10, 20);
    expect(ranges.covers(0, 30), "the gap is filled");
    ranges.remove(29, 30);
    expect(!ranges.covers(0, 30), "the last byte was damaged");
    expect(ranges.within(5, 40) == std::vector<Range>{{5, 29}}, "the right part of a read");
    ranges.remove(10, 12);
    expect(ranges.within(0, 40) == std::vector<Range>{{0, 10}, {12, 29}}, "damage in the middle");
}

} // namespace

int main()
{
    the_check_sees_every_kind_of_damage();
    the_last_piece_says_its_file();
    a_file_is_whole_only_without_a_gap();
    printf("%d checks failed\n", failures);
    return failures > 0 ? 1 : 0;
}
