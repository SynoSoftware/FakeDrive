#include "format.h"

#include <limits>

namespace {

// A FILETIME counts tenths of a microsecond.
constexpr std::uint64_t MILLISECOND = 10'000;
constexpr std::uint64_t SECOND = 1000 * MILLISECOND;
constexpr std::uint64_t DAY = 86'400 * SECOND;

constexpr std::uint32_t KB = 1024;
constexpr std::uint64_t MB = 1024 * KB;
constexpr std::uint64_t GB = 1024 * MB;

std::uint64_t down(std::uint64_t time, std::uint64_t unit)
{
    return time - time % unit;
}

std::uint64_t up(std::uint64_t time, std::uint64_t unit)
{
    return down(time + unit - 1, unit);
}

} // namespace

const wchar_t* Format::name() const
{
    switch (kind) {
    case NTFS:
        return L"NTFS";
    case FAT32:
        return L"FAT32";
    case EXFAT:
        return L"exFAT";
    default:
        return L"FAKEDRIVE";
    }
}

std::uint64_t Format::largest_file() const
{
    // FAT32 keeps the size of a file in 32 bits.
    return kind == FAT32 ? std::numeric_limits<std::uint32_t>::max()
                         : std::numeric_limits<std::uint64_t>::max();
}

std::uint32_t Format::cluster(std::uint64_t capacity) const
{
    switch (kind) {
    case FAT32:
        if (capacity <= 8 * GB) {
            return 4 * KB;
        }
        if (capacity <= 16 * GB) {
            return 8 * KB;
        }
        return capacity <= 32 * GB ? 16 * KB : 32 * KB;
    case EXFAT:
        if (capacity <= 256 * MB) {
            return 4 * KB;
        }
        return capacity <= 32 * GB ? 32 * KB : 128 * KB;
    default:
        return 4 * KB;
    }
}

std::uint64_t Format::created(std::uint64_t time) const
{
    return kind == FAT32 || kind == EXFAT ? down(time, 10 * MILLISECOND) : time;
}

std::uint64_t Format::accessed(std::uint64_t time) const
{
    switch (kind) {
    case FAT32:
        return down(time, DAY);
    case EXFAT:
        return down(time, 2 * SECOND);
    default:
        return time;
    }
}

std::uint64_t Format::written(std::uint64_t time) const
{
    switch (kind) {
    case FAT32:
        // Windows rounds this one up, so a copy is never older than its
        // original.
        return up(time, 2 * SECOND);
    case EXFAT:
        return down(time, 10 * MILLISECOND);
    default:
        return time;
    }
}

std::optional<Format> format_of(std::wstring_view name)
{
    if (name == L"ntfs") {
        return Format{Format::NTFS};
    }
    if (name == L"fat32") {
        return Format{Format::FAT32};
    }
    if (name == L"exfat") {
        return Format{Format::EXFAT};
    }
    return std::nullopt;
}
