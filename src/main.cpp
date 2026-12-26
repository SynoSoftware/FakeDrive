// fakedrive: drives that hold no data. See README.md.

#include "drive.h"
#include "profile.h"
#include "report.h"
#include "view.h"

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

enum Exit { ALL_RIGHT = 0, WRONG_FILES = 1, WRONG_USAGE = 2, NOT_STARTED = 3 };

constexpr const wchar_t* HELP = LR"(Fake drives: files whose bytes are calculated, and a check of all that is written.

  fakedrive disk [speed] <drive> [files] [<drive> [files]] [disk ...]
  fakedrive @settings.txt

A drive is a free letter such as S:, or a share such as \\fake\share. All
drives after one "disk" are on that disk and share its speed. A settings file
holds the same words, on as many lines as you like; # starts a comment.
With \\.\S: the Mount Manager of Windows gives the letter. That needs an
administrator, and gives the drive a volume name, as a real drive has.

A whole drive of a usual kind, after "disk":
  profile=usb-stick the speed, file system, size and label of an nvme, ssd, hdd,
                    portable-hdd, portable-ssd, usb-stick, sd-card, nas or
                    remote-share; the settings after it change them

Speed, after "disk". Without it, a disk is as fast as the PC:
  type=ssd          the usual speed of an ssd (SATA), nvme, usb, hdd or network;
                    the settings after it change it
  bandwidth=500M    bytes per second, or read=500M and write=300M apart
  iops=90000        requests per second, when it is given at_once of them
  at_once=8         how many requests it works on at the same time, 1 to 256;
                    more can wait
  seek=yes          only a request that does not go on where the last one ended
                    counts for iops, as on a hard disk
  open=1ms          the time of each open and of each part of a folder's list
  change=500us      the time of each create, rename and delete
  changes=850       creates, renames and deletes per second, which it makes one
                    after another, as a server does for one PC
  line=yes          opens, creates and the like wait behind the bytes that are on
                    their way, as on one network connection
  cache=yes         Windows keeps the files in memory, as for a real disk

Files, after a drive:
  files=3000000     offer this many files to copy
  size=4K           the size of each, or a range such as 1K-64K
  folders=1000      spread them over this many folders

The drive itself, after its name:
  format=fat32      its file system: ntfs, fat32 or exfat. It decides the largest
                    file, how exact the dates are and the size of a cluster
  capacity=1T       the size of the drive
  label=BACKUP      its name in Windows
  protected=yes     it refuses every change, as a card with its lock switch set
  file_index=no     it gives every file the number 0, as some drives made by
                    programs do, so a program cannot tell two files apart by it

For a program that brings two drives in step, after a drive:
  like=S:           it holds the files of S: already, as after an earlier copy
  missing=5%        of those files, this share is not there
  outdated=5%       and this share is an older version, with the same name

Sizes take K, M, G or T. Example: 100000 files on an SSD with two drives, and a
USB stick:

  fakedrive disk type=ssd S: files=100000 size=1K-64K T: disk type=usb U:

While it runs, it shows once a second what each disk does. Enter prints what
each drive received. Type quit to end; the exit code is then 0 when every file
is right, and 1 when one is wrong or missing.

  away T:     T: is gone, as when its cable is pulled, and every call fails
  hang T:     T: does not answer, and every call waits
  back T:     T: works again, with the files it had
)";

bool is_drive(std::wstring_view text)
{
    return (text.size() == 2 && iswalpha(text[0]) && text[1] == L':') || text.starts_with(L"\\\\");
}

// A whole number with an optional K, M, G or T.
std::optional<std::uint64_t> parse_number(std::wstring_view text)
{
    std::uint64_t unit = 1;
    if (!text.empty()) {
        const std::size_t power = std::wstring_view(L"KMGT").find(towupper(text.back()));
        if (power != std::wstring_view::npos) {
            unit = std::uint64_t{1} << (10 * (power + 1));
            text.remove_suffix(1);
        }
    }
    if (text.empty()) {
        return std::nullopt;
    }
    constexpr std::uint64_t largest = std::uint64_t{1} << 62;
    std::uint64_t value = 0;
    for (const wchar_t digit : text) {
        if (digit < L'0' || digit > L'9' || value > largest / 10) {
            return std::nullopt;
        }
        value = value * 10 + (digit - L'0');
    }
    return value <= largest / unit ? std::optional(value * unit) : std::nullopt;
}

bool apply_size(std::wstring_view value, FileSet& files)
{
    const std::size_t dash = value.find(L'-');
    const auto smallest = parse_number(value.substr(0, dash));
    const auto largest
        = dash == std::wstring_view::npos ? smallest : parse_number(value.substr(dash + 1));
    if (!smallest || !largest || *smallest > *largest) {
        return false;
    }
    files.smallest = *smallest;
    files.largest = *largest;
    return true;
}

// A time such as `500us` or `2ms`.
std::optional<std::chrono::microseconds> parse_time(std::wstring_view text)
{
    std::uint64_t unit = 0;
    if (text.ends_with(L"us")) {
        unit = 1;
    } else if (text.ends_with(L"ms")) {
        unit = 1000;
    } else {
        return std::nullopt;
    }
    const auto count = parse_number(text.substr(0, text.size() - 2));
    constexpr std::uint64_t longest = 60'000;
    if (!count || *count > longest) {
        return std::nullopt;
    }
    return std::chrono::microseconds(*count * unit);
}

// Applies the setting `key` to `speed`. False when it is no speed setting, or
// when `value` is wrong.
bool apply_speed(std::wstring_view key, std::wstring_view value, Speed& speed)
{
    if (key == L"type") {
        const auto usual = speed_of(value);
        speed = usual.value_or(speed);
        return usual.has_value();
    }
    if (key == L"seek" || key == L"line" || key == L"cache") {
        bool& setting = key == L"seek" ? speed.seek : key == L"line" ? speed.line : speed.cache;
        setting = value == L"yes";
        return value == L"yes" || value == L"no";
    }
    if (key == L"open" || key == L"change") {
        const auto time = parse_time(value);
        std::chrono::microseconds& setting = key == L"open" ? speed.open : speed.change;
        setting = time.value_or(setting);
        return time.has_value();
    }
    const auto amount = parse_number(value);
    if (!amount || *amount == 0) {
        return false;
    }
    if (key == L"bandwidth") {
        speed.read = speed.write = *amount;
    } else if (key == L"read") {
        speed.read = *amount;
    } else if (key == L"write") {
        speed.write = *amount;
    } else if (key == L"iops") {
        speed.iops = *amount;
    } else if (key == L"changes") {
        speed.changes = *amount;
    } else if (key == L"at_once" && *amount <= 256) {
        speed.at_once = static_cast<std::uint32_t>(*amount);
    } else {
        return false;
    }
    return true;
}

// A share of 100, such as `5%`.
std::optional<std::uint32_t> parse_share(std::wstring_view text)
{
    if (!text.ends_with(L'%')) {
        return std::nullopt;
    }
    const auto share = parse_number(text.substr(0, text.size() - 1));
    return share && *share <= 100 ? std::optional(static_cast<std::uint32_t>(*share)) : std::nullopt;
}

// Applies the setting `key` to `drive`. False when it is no such setting, or
// when `value` is wrong.
bool apply_drive(std::wstring_view key, std::wstring_view value, DriveOptions& drive)
{
    if (key == L"size") {
        return apply_size(value, drive.files);
    }
    if (key == L"format") {
        const auto format = format_of(value);
        drive.format = format.value_or(drive.format);
        return format.has_value();
    }
    if (key == L"label") {
        drive.label = value;
        return !value.empty();
    }
    if (key == L"protected" || key == L"file_index") {
        bool& setting = key == L"protected" ? drive.write_protected : drive.file_index;
        setting = value == L"yes";
        return value == L"yes" || value == L"no";
    }
    if (key == L"like") {
        drive.like = value;
        return is_drive(value);
    }
    if (key == L"missing" || key == L"outdated") {
        const auto share = parse_share(value);
        std::uint32_t& setting = key == L"missing" ? drive.copy.missing : drive.copy.outdated;
        setting = share.value_or(setting);
        return share.has_value();
    }
    const auto amount = parse_number(value);
    constexpr std::uint64_t most_entries = 100'000'000;
    if (key == L"capacity" && amount) {
        drive.capacity = *amount;
    } else if (key == L"files" && amount && *amount <= most_entries) {
        drive.files.files = static_cast<std::uint32_t>(*amount);
    } else if (key == L"folders" && amount && *amount <= most_entries) {
        drive.files.folders = static_cast<std::uint32_t>(*amount);
    } else {
        return false;
    }
    return true;
}

struct DiskOptions {
    Speed speed;
    // What each of its drives is like before its own settings.
    DriveOptions usual;
    std::vector<DriveOptions> drives;

    std::wstring names() const
    {
        std::wstring text;
        for (const DriveOptions& drive : drives) {
            text += (text.empty() ? L"" : L" ") + drive.name;
        }
        return text;
    }
};

struct Setup {
    std::vector<DiskOptions> disks;
    Catalog catalog;
};

// Adds `word` to `setup`: a new disk, a drive on the last disk, or a setting
// of the last one of them.
bool add_word(std::wstring_view word, Setup& setup)
{
    if (word == L"disk") {
        setup.disks.emplace_back();
        return true;
    }
    if (setup.disks.empty()) {
        return false;
    }
    DiskOptions& disk = setup.disks.back();
    if (is_drive(word)) {
        disk.drives.emplace_back(disk.usual).name = word;
        return true;
    }
    const std::size_t equals = word.find(L'=');
    if (equals == std::wstring_view::npos) {
        return false;
    }
    const std::wstring_view key = word.substr(0, equals);
    const std::wstring_view value = word.substr(equals + 1);
    if (!disk.drives.empty()) {
        return apply_drive(key, value, disk.drives.back());
    }
    if (key == L"profile") {
        const auto profile = profile_of(value);
        if (profile) {
            disk.speed = profile->speed;
            disk.usual = profile->drive;
        }
        return profile.has_value();
    }
    return apply_speed(key, value, disk.speed);
}

// The words of a settings file. Empty when it cannot be read.
std::vector<std::wstring> read_words(const wchar_t* path)
{
    std::vector<std::wstring> words;
    std::ifstream file(path);
    if (!file) {
        fwprintf(stderr, L"fakedrive: cannot read %s\n", path);
    }
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream text(line.substr(0, line.find('#')));
        std::string word;
        while (text >> word) {
            words.emplace_back(word.begin(), word.end());
        }
    }
    return words;
}

// Makes `drive` hold the files of the drive that its `like` names. False when
// that cannot be, which it then says.
bool copy_files(Setup& setup, DriveOptions& drive)
{
    Copy& copy = drive.copy;
    if (drive.like.empty()) {
        if (copy.missing + copy.outdated > 0) {
            fwprintf(stderr, L"fakedrive: %s needs like= to say whose files are missing or outdated\n",
                drive.name.c_str());
        }
        return copy.missing + copy.outdated == 0;
    }
    const DriveOptions* other = nullptr;
    for (const DiskOptions& disk : setup.disks) {
        for (const DriveOptions& candidate : disk.drives) {
            if (&candidate != &drive && _wcsicmp(candidate.name.c_str(), drive.like.c_str()) == 0) {
                other = &candidate;
            }
        }
    }
    const wchar_t* fault = !other ? L"there is no such other drive"
        : other->files.files == 0 ? L"that drive offers no files, give it files="
        : copy.missing + copy.outdated > 100 ? L"missing and outdated are more than 100% together"
                                             : nullptr;
    if (fault) {
        fwprintf(stderr, L"fakedrive: %s cannot be like %s: %s\n", drive.name.c_str(),
            drive.like.c_str(), fault);
        return false;
    }
    copy.original = other->files;
    copy.older = copy.original;
    copy.older.newer = copy.original.first;
    copy.older.format = drive.format;
    copy.older = setup.catalog.add(copy.older);
    return true;
}

// Whether the file system of `drive` can hold the largest file of `files`.
// When not, it says so.
bool fits(const DriveOptions& drive, const FileSet& files)
{
    const std::uint64_t limit = drive.format.largest_file();
    if (files.files == 0 || files.largest <= limit) {
        return true;
    }
    fwprintf(stderr, L"fakedrive: a file on %s can have %llu bytes at most, because it is %s\n",
        drive.name.c_str(), static_cast<unsigned long long>(limit), drive.format.name());
    return false;
}

// Empty when a word is wrong, which it then names.
std::optional<Setup> parse(const std::vector<std::wstring>& words)
{
    Setup setup;
    for (const std::wstring& word : words) {
        if (!add_word(word, setup)) {
            fwprintf(stderr, L"fakedrive: \"%s\" is wrong here\n", word.c_str());
            return std::nullopt;
        }
    }
    for (DiskOptions& disk : setup.disks) {
        if (disk.drives.empty()) {
            fwprintf(stderr, L"fakedrive: a disk needs a drive, such as S:\n");
            return std::nullopt;
        }
        for (DriveOptions& drive : disk.drives) {
            drive.files.format = drive.format;
            drive.files = setup.catalog.add(drive.files);
        }
    }
    // Only now has every drive its files, which another one can be like.
    for (DiskOptions& disk : setup.disks) {
        for (DriveOptions& drive : disk.drives) {
            if (!copy_files(setup, drive) || !fits(drive, drive.files)
                || !fits(drive, drive.copy.original)) {
                return std::nullopt;
            }
        }
    }
    return setup;
}

// Does a line such as `away T:`. False when it is no such line.
bool set_link(const std::string& line, const std::vector<std::unique_ptr<Drive>>& drives)
{
    std::istringstream text(line);
    std::string word;
    std::string name;
    text >> word >> name;
    const std::wstring wide(name.begin(), name.end());
    const auto drive = std::ranges::find_if(
        drives, [&](const auto& drive) { return _wcsicmp(drive->name().c_str(), wide.c_str()) == 0; });
    if (drive == drives.end() || (word != "away" && word != "hang" && word != "back")) {
        return false;
    }
    (*drive)->set_link(word == "away" ? Link::Away : word == "hang" ? Link::Hangs : Link::Works);
    return true;
}

} // namespace

int wmain(int count, wchar_t** arguments)
{
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);
    const bool from_file = count == 2 && arguments[1][0] == L'@';
    const std::optional<Setup> setup = parse(from_file
            ? read_words(arguments[1] + 1)
            : std::vector<std::wstring>(arguments + 1, arguments + count));
    if (!setup) {
        return WRONG_USAGE;
    }
    if (setup->disks.empty()) {
        wprintf(L"%s", HELP);
        return WRONG_USAGE;
    }
    if (!NT_SUCCESS(FspLoad(nullptr))) {
        fwprintf(stderr, L"fakedrive: WinFsp is not installed. Get it from https://winfsp.dev\n");
        return NOT_STARTED;
    }

    // A real disk answers on time also when the processor is busy.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);

    View::Disks disks;
    std::vector<std::unique_ptr<Drive>> drives;
    for (const DiskOptions& options : setup->disks) {
        disks.push_back(std::make_unique<Disk>(options.names(), options.speed));
        for (const DriveOptions& drive : options.drives) {
            drives.push_back(std::make_unique<Drive>(drive, setup->catalog, *disks.back()));
            if (const NTSTATUS result = drives.back()->start(); !NT_SUCCESS(result)) {
                fwprintf(stderr,
                    result == STATUS_ACCESS_DENIED
                        ? L"fakedrive: Windows does not allow %s. A name such as \\\\.\\S: needs "
                          L"a window that runs as administrator. Error %08x\n"
                        : L"fakedrive: cannot start %s, is its name in use? Error %08x\n",
                    drive.name.c_str(), static_cast<unsigned>(result));
                return NOT_STARTED;
            }
        }
    }
    View view(disks);
    view.print_settings();
    for (const DiskOptions& options : setup->disks) {
        for (const DriveOptions& drive : options.drives) {
            const bool in_mb = drive.capacity < (std::uint64_t{1} << 30);
            wprintf(L"%-16s  %s, %llu %s, \"%s\"%s%s\n", drive.name.c_str(), drive.format.name(),
                static_cast<unsigned long long>(drive.capacity >> (in_mb ? 20 : 30)),
                in_mb ? L"MB" : L"GB", drive.label.c_str(),
                drive.write_protected ? L", write-protected" : L"",
                drive.file_index ? L"" : L", no file index");
        }
    }
    wprintf(L"Ready. Enter shows what arrived, quit ends.\n\n");
    fflush(stdout);
    view.start();

    // Prints what arrived, and says whether all of it is right.
    const auto print_all = [&] {
        for (const auto& drive : drives) {
            drive->flush();
        }
        const auto still = view.hold();
        view.print_averages();
        bool right = true;
        for (const auto& drive : drives) {
            right = report(*drive, setup->catalog) && right;
        }
        wprintf(L"\n");
        fflush(stdout);
        return right;
    };
    std::string line;
    while (std::getline(std::cin, line) && !line.starts_with("quit")) {
        if (!set_link(line, drives)) {
            print_all();
        }
    }
    return print_all() ? ALL_RIGHT : WRONG_FILES;
}
