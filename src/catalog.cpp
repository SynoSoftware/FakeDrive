#include "catalog.h"

#include "content.h"

#include <format>

namespace {

// 2020-01-01 as a FILETIME.
constexpr std::uint64_t FIRST_DAY = 132'223'104'000'000'000;
constexpr std::uint64_t SECOND = 10'000'000;
constexpr std::uint64_t DAY = 86'400 * SECOND;

// Spreads sizes, dates and lots, always in the same way.
std::uint64_t scatter(std::uint64_t x)
{
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9;
    x = (x ^ (x >> 27)) * 0x94d049bb133111eb;
    return x ^ (x >> 31);
}

} // namespace

std::uint64_t FileSet::size(std::uint32_t number) const
{
    return content::round_up(smallest + scatter(number) % (largest - smallest + 1));
}

std::wstring FileSet::name(std::uint32_t number) const
{
    return std::format(L"file{:08}.bin", newer > 0 ? newer + (number - first) : number);
}

std::uint64_t FileSet::written(std::uint32_t number) const
{
    // A part of a second too, as the files of a real drive have, so that a
    // file system with less exact dates changes them.
    const auto time = [](std::uint32_t of) {
        return FIRST_DAY + of * SECOND + scatter(~std::uint64_t{of}) % SECOND;
    };
    return format.written(newer > 0 ? time(newer + (number - first)) - DAY : time(number));
}

Copy::State Copy::state(std::uint32_t index) const
{
    const std::uint64_t lot = scatter(std::uint64_t{index} << 32) % 100;
    if (lot < missing) {
        return MISSING;
    }
    return lot < missing + outdated ? OUTDATED : SAME;
}

const FileSet& Catalog::add(FileSet set)
{
    set.first = next_;
    next_ += set.files;
    return sets_.emplace_back(set);
}

const FileSet* Catalog::find(std::uint32_t number) const
{
    for (const FileSet& set : sets_) {
        if (set.holds(number)) {
            return &set;
        }
    }
    return nullptr;
}
