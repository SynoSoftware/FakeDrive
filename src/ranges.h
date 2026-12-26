// The parts of a file that hold the right bytes.
#pragma once

#include <cstdint>
#include <vector>

struct Range {
    std::uint64_t begin;
    std::uint64_t end;

    bool operator==(const Range&) const = default;
};

class Ranges {
public:
    void add(std::uint64_t begin, std::uint64_t end);
    void remove(std::uint64_t begin, std::uint64_t end);
    void clear() { ranges_.clear(); }

    bool covers(std::uint64_t begin, std::uint64_t end) const;

    // The parts of `begin` to `end` that are in the set, in their order.
    std::vector<Range> within(std::uint64_t begin, std::uint64_t end) const;

private:
    // In order, and no two touch. A copy writes a file mostly from its start
    // to its end, so there are few.
    std::vector<Range> ranges_;
};
