#include "catalog.h"

#include "content.h"

#include <format>

namespace {

// 2020-01-01 as a FILETIME.
constexpr std::uint64_t FIRST_DAY = 132'223'104'000'000'000;
constexpr std::uint64_t SECOND = 10'000'000;

// Spreads sizes and dates, always in the same way.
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
    return std::format(L"file{:08}.bin", number);
}

std::uint64_t FileSet::written(std::uint32_t number) const
{
    // A part of a second too, as the files of a real drive have, so that a
    // file system with less exact dates changes them.
    return format.written(
        FIRST_DAY + number * SECOND + scatter(~std::uint64_t{number}) % SECOND);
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
