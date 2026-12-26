#include "profile.h"

using namespace std::chrono_literals;

namespace {

constexpr std::uint64_t MB = 1'000'000;
constexpr std::uint64_t GB = std::uint64_t{1} << 30;
constexpr std::uint64_t TB = GB << 10;

Profile profile(const Speed& speed, Format::Kind format, std::uint64_t capacity, const wchar_t* label)
{
    Profile made{.speed = speed};
    made.drive.format = {format};
    made.drive.capacity = capacity;
    made.drive.label = label;
    return made;
}

Speed usual(std::wstring_view type)
{
    return speed_of(type).value_or(Speed{});
}

} // namespace

std::optional<Profile> profile_of(std::wstring_view name)
{
    if (name == L"nvme") {
        return profile(usual(L"nvme"), Format::NTFS, 512 * GB, L"System");
    }
    if (name == L"ssd") {
        return profile(usual(L"ssd"), Format::NTFS, TB, L"Data");
    }
    if (name == L"hdd") {
        return profile(usual(L"hdd"), Format::NTFS, 4 * TB, L"Archive");
    }
    if (name == L"portable-hdd") {
        // A 2.5 inch disk with 5400 turns a minute, behind USB 3.
        return profile({.read = 120 * MB, .write = 120 * MB, .iops = 80, .at_once = 1, .seek = true,
                           .change = 2ms},
            Format::NTFS, 2 * TB, L"Backup");
    }
    if (name == L"portable-ssd") {
        // USB 3.2 with 10 Gbit/s.
        return profile({.read = 1'000 * MB, .write = 900 * MB, .iops = 40'000, .at_once = 8},
            Format::EXFAT, TB, L"Portable");
    }
    if (name == L"usb-stick") {
        return profile(usual(L"usb"), Format::FAT32, 32 * GB, L"USB");
    }
    if (name == L"sd-card") {
        // Speed class V30 and application class A1 promise 30 MB/s and 500
        // writes a second; the usual card reads and writes more bytes.
        return profile({.read = 90 * MB, .write = 60 * MB, .iops = 500, .at_once = 1, .change = 5ms},
            Format::EXFAT, 128 * GB, L"SD");
    }
    if (name == L"nas") {
        return profile(usual(L"network"), Format::NTFS, 8 * TB, L"NAS");
    }
    if (name == L"remote-share") {
        // A server behind a line of 20 Mbit/s, where each question takes 30 ms
        // to come back.
        return profile({.read = 5 * MB / 2, .write = 5 * MB / 2, .at_once = 64, .open = 30ms,
                           .change = 30ms, .changes = 30, .line = true},
            Format::NTFS, 2 * TB, L"Office");
    }
    return std::nullopt;
}
