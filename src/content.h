// What the files hold. Each 16 bytes name their file and their position in it,
// so a drive needs to store no data: it can calculate what a read returns, and
// see from written bytes alone whether they are missing, swapped, shifted or
// damaged.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace content {

inline constexpr std::size_t UNIT = 16;

// The nearest size from `size` up at which the last piece of a file is long
// enough to say its file. That piece can be the first to arrive.
std::uint64_t round_up(std::uint64_t size);

// The bytes of file `number` from `offset` on.
void fill(std::uint32_t number, std::uint64_t offset, std::span<std::byte> out);

// The number of the file that `data`, written at `offset`, says it is from.
// Empty for other data, and for a piece too short to say it.
std::optional<std::uint32_t> identify(std::uint64_t offset, std::span<const std::byte> data);

// Where `data` first differs from file `number` at `offset`.
std::optional<std::size_t> first_difference(
    std::uint32_t number, std::uint64_t offset, std::span<const std::byte> data);

} // namespace content
