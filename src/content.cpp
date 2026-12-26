#include "content.h"

#include <algorithm>
#include <cstring>
#include <type_traits>

namespace content {
namespace {

constexpr std::uint32_t MARK = 0x0BADF00D;

struct Unit {
    std::uint32_t number;
    std::uint32_t mark;
    std::uint64_t position;
};
static_assert(sizeof(Unit) == UNIT);

// The first bytes of a unit, which say its file.
constexpr std::size_t NAMED = offsetof(Unit, position);

// Calls `visit(at, expected, length)` for each piece of a unit that `size`
// bytes from `offset` on touch, until it returns false.
template <class Visit>
void each_piece(std::uint32_t number, std::uint64_t offset, std::size_t size, Visit visit)
{
    std::size_t at = 0;
    while (at < size) {
        const std::size_t skipped = (offset + at) % UNIT;
        const std::size_t length = (std::min)(UNIT - skipped, size - at);
        const Unit unit{number, MARK, offset + at - skipped};
        const auto* expected = reinterpret_cast<const std::byte*>(&unit) + skipped;
        // Nearly every piece is a whole unit. A length that the compiler knows
        // makes its copy and its comparison a few instructions.
        const bool goes_on = length == UNIT
            ? visit(at, expected, std::integral_constant<std::size_t, UNIT>{})
            : visit(at, expected, length);
        if (!goes_on) {
            return;
        }
        at += length;
    }
}

} // namespace

std::uint64_t round_up(std::uint64_t size)
{
    const std::uint64_t last = size % UNIT;
    return last > 0 && last < NAMED ? size - last + NAMED : size;
}

void fill(std::uint32_t number, std::uint64_t offset, std::span<std::byte> out)
{
    each_piece(number, offset, out.size(),
        [&](std::size_t at, const std::byte* expected, auto length) {
            std::memcpy(out.data() + at, expected, length);
            return true;
        });
}

std::optional<std::uint32_t> identify(std::uint64_t offset, std::span<const std::byte> data)
{
    const std::size_t at = (UNIT - offset % UNIT) % UNIT;
    if (data.size() < at + NAMED) {
        return std::nullopt;
    }
    Unit unit{};
    std::memcpy(&unit, data.data() + at, NAMED);
    return unit.mark == MARK ? std::optional(unit.number) : std::nullopt;
}

std::optional<std::size_t> first_difference(
    std::uint32_t number, std::uint64_t offset, std::span<const std::byte> data)
{
    std::optional<std::size_t> found;
    each_piece(number, offset, data.size(),
        [&](std::size_t at, const std::byte* expected, auto length) {
            const std::byte* actual = data.data() + at;
            if (std::memcmp(actual, expected, length) == 0) {
                return true;
            }
            found = at + (std::mismatch(actual, actual + length, expected).first - actual);
            return false;
        });
    return found;
}

} // namespace content
