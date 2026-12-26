#include "ranges.h"

#include <algorithm>

void Ranges::add(std::uint64_t begin, std::uint64_t end)
{
    if (begin >= end) {
        return;
    }
    // The ranges that overlap or touch the new one become part of it.
    const auto first = std::ranges::lower_bound(ranges_, begin, {}, &Range::end);
    auto last = first;
    while (last != ranges_.end() && last->begin <= end) {
        begin = (std::min)(begin, last->begin);
        end = (std::max)(end, last->end);
        ++last;
    }
    ranges_.insert(ranges_.erase(first, last), Range{begin, end});
}

void Ranges::remove(std::uint64_t begin, std::uint64_t end)
{
    if (begin >= end) {
        return;
    }
    std::vector<Range> left;
    left.reserve(ranges_.size() + 1);
    for (const Range& range : ranges_) {
        if (range.begin < (std::min)(range.end, begin)) {
            left.push_back({range.begin, (std::min)(range.end, begin)});
        }
        if ((std::max)(range.begin, end) < range.end) {
            left.push_back({(std::max)(range.begin, end), range.end});
        }
    }
    ranges_ = std::move(left);
}

bool Ranges::covers(std::uint64_t begin, std::uint64_t end) const
{
    const std::vector<Range> found = within(begin, end);
    return begin >= end || (found.size() == 1 && found.front() == Range{begin, end});
}

std::vector<Range> Ranges::within(std::uint64_t begin, std::uint64_t end) const
{
    std::vector<Range> found;
    auto range = std::ranges::upper_bound(ranges_, begin, {}, &Range::end);
    for (; range != ranges_.end() && range->begin < end; ++range) {
        found.push_back({(std::max)(range->begin, begin), (std::min)(range->end, end)});
    }
    return found;
}
