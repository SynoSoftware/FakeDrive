#include "help.h"

#include <algorithm>
#include <cwctype>
#include <span>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t LINE = 79;
// A longer command gets its description on the next line.
constexpr std::size_t WIDEST_USAGE = 38;

// What a piece of text means, which decides its color, so one meaning has one
// color on every screen. The colors are the standard ones of the console, so
// they follow its color scheme.
enum class Token { Strong, Muted, Program, Keyword, Value, Drive, Good, Bad };

void paint(std::wstring& out, Token token, std::wstring_view text, bool color)
{
    if (!color) {
        out += text;
        return;
    }
    switch (token) {
    case Token::Strong: out += L"\x1b[1m"; break;
    case Token::Muted: out += L"\x1b[90m"; break;
    case Token::Program: out += L"\x1b[1;94m"; break;
    case Token::Keyword: out += L"\x1b[36m"; break;
    case Token::Value: out += L"\x1b[33m"; break;
    case Token::Drive: out += L"\x1b[32m"; break;
    case Token::Good: out += L"\x1b[32m"; break;
    case Token::Bad: out += L"\x1b[31m"; break;
    }
    out += text;
    out += L"\x1b[0m";
}

// A drive, a settings file, or a word that stands for one.
bool names_drive(std::wstring_view word)
{
    return (word.size() == 2 && iswalpha(word[0]) && word[1] == L':') || word.starts_with(L"\\\\")
        || word.starts_with(L'@') || word == L"DRIVE";
}

bool is_keyword(std::wstring_view word)
{
    constexpr std::wstring_view keywords[] = {L"disk", L"Enter", L"quit", L"away", L"hang", L"back"};
    return word.starts_with(L'-') || word == L"/?" || std::ranges::find(keywords, word) != std::end(keywords);
}

// Adds one word of a command line in the colors of its parts.
void paint_word(std::wstring& out, std::wstring_view word, bool color)
{
    const std::size_t equals = word.find(L'=');
    if (word == L"fakedrive") {
        paint(out, Token::Program, word, color);
    } else if (names_drive(word)) {
        paint(out, Token::Drive, word, color);
    } else if (equals != std::wstring_view::npos) {
        const std::wstring_view value = word.substr(equals + 1);
        paint(out, Token::Keyword, word.substr(0, equals + 1), color);
        paint(out, names_drive(value) ? Token::Drive : Token::Value, value, color);
    } else if (is_keyword(word)) {
        paint(out, Token::Keyword, word, color);
    } else {
        out += word;
    }
}

// Adds a command line. The brackets around an optional part keep no color.
void paint_usage(std::wstring& out, std::wstring_view usage, bool color)
{
    while (!usage.empty()) {
        const std::size_t end = (std::min)(usage.find(L' '), usage.size());
        std::wstring_view word = usage.substr(0, end);
        const std::size_t opened = (std::min)(word.find_first_not_of(L'['), word.size());
        out += word.substr(0, opened);
        word.remove_prefix(opened);
        const std::size_t closed = word.find_last_not_of(L']') + 1;
        paint_word(out, word.substr(0, closed), color);
        out += word.substr(closed);
        out += usage.substr(end, 1);
        usage.remove_prefix((std::min)(end + 1, usage.size()));
    }
}

// `text` in lines of at most `width` characters, broken at spaces.
std::vector<std::wstring_view> wrap(std::wstring_view text, std::size_t width)
{
    std::vector<std::wstring_view> lines;
    while (text.size() > width) {
        std::size_t end = text.rfind(L' ', width);
        if (end == std::wstring_view::npos) {
            end = text.find(L' ');
        }
        if (end == std::wstring_view::npos) {
            break;
        }
        lines.push_back(text.substr(0, end));
        text.remove_prefix(end + 1);
    }
    lines.push_back(text);
    return lines;
}

// Adds `text` from the current place on, with its further lines at `indent`.
void add_text(std::wstring& out, std::wstring_view text, std::size_t indent)
{
    const std::vector<std::wstring_view> lines = wrap(text, LINE - indent);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            out.append(indent, L' ');
        }
        out += lines[i];
        out += L'\n';
    }
}

struct Entry {
    std::wstring_view usage;
    std::wstring_view text;
};

// Adds the entries as two columns: what to type, and what it does.
void add_entries(std::wstring& out, std::span<const Entry> entries, bool color)
{
    std::size_t longest = 0;
    for (const Entry& entry : entries) {
        if (entry.usage.size() <= WIDEST_USAGE) {
            longest = (std::max)(longest, entry.usage.size());
        }
    }
    const std::size_t column = 2 + longest + 2;
    for (const Entry& entry : entries) {
        out += L"  ";
        paint_usage(out, entry.usage, color);
        std::size_t at = 2 + entry.usage.size();
        for (const std::wstring_view line : wrap(entry.text, LINE - column)) {
            if (at + 2 > column) {
                out += L'\n';
                at = 0;
            }
            out.append(column - at, L' ');
            paint(out, Token::Muted, line, color);
            at = column;
        }
        out += L'\n';
    }
}

void add_section(std::wstring& out, std::wstring_view title, std::span<const Entry> entries, bool color)
{
    out += L'\n';
    paint(out, Token::Strong, title, color);
    out += L'\n';
    add_entries(out, entries, color);
}

constexpr std::wstring_view TAGLINE = L"Windows drives that hold no data, to test a copy program";

constexpr std::wstring_view INTRO
    = L"Each drive is a real letter or share in Windows that keeps no bytes. A drive with files= "
      L"offers files whose bytes are calculated. Every byte that a program writes to a drive is "
      L"checked against the file it came from. Copy, move, synchronize or delete with your own "
      L"program while fakedrive runs and shows what each disk does.";

constexpr Entry EXAMPLES[] = {
    {L"fakedrive disk S: files=1000 T:", L"S: offers 1000 files, T: checks copies"},
    {L"fakedrive disk type=hdd S: T:", L"Two drives on one hard disk"},
    {L"fakedrive disk profile=usb-stick T:", L"A FAT32 USB stick of 32 GB"},
    {L"fakedrive disk profile=nas \\\\nas\\a", L"A share on a NAS"},
    {L"fakedrive disk T: capacity=50M", L"A drive that is full after 50 MB"},
    {L"fakedrive disk T: protected=yes", L"A drive that refuses every change"},
    {L"fakedrive disk S: files=9 T: like=S:", L"T: starts with the files of S:"},
    {L"fakedrive @four-disks.txt", L"Read the settings from a file"},
    {L"fakedrive --help", L"Show every setting and exit code"},
};

constexpr Entry NAMES[] = {
    {L"disk", L"Starts a disk. The drives after it are on that disk and share its speed"},
    {L"S:", L"A drive on a free letter"},
    {L"\\\\fake\\share", L"A drive that is a share on the network"},
    {L"\\\\.\\S:",
        L"A letter that the Mount Manager of Windows gives, with a volume name as a real drive "
        L"has. Needs an administrator"},
    {L"@settings.txt",
        L"Reads the same words from a file, on as many lines as you like; # starts a comment"},
};

constexpr Entry PROFILE[] = {
    {L"profile=usb-stick",
        L"The speed, file system, size and label of an nvme, ssd, hdd, portable-hdd, "
        L"portable-ssd, usb-stick, sd-card, nas or remote-share. The settings after it change "
        L"them"},
};

constexpr Entry SPEED[] = {
    {L"type=ssd",
        L"The usual speed of an ssd (SATA), nvme, usb, hdd or network. The settings after it "
        L"change it"},
    {L"bandwidth=500M", L"Bytes per second, or read=500M and write=300M apart"},
    {L"iops=90000", L"Requests per second, when it is given at_once of them"},
    {L"at_once=8", L"How many requests it works on at the same time, 1 to 256; more can wait"},
    {L"seek=yes",
        L"Only a request that does not go on where the last one ended counts for iops, as on a "
        L"hard disk"},
    {L"open=1ms", L"The time of each open and of each part of a folder's list"},
    {L"change=500us", L"The time of each create, rename and delete"},
    {L"changes=850",
        L"Creates, renames and deletes per second, which it makes one after another, as a "
        L"server does for one PC"},
    {L"line=yes",
        L"Opens, creates and the like wait behind the bytes that are on their way, as on one "
        L"network connection"},
    {L"cache=yes", L"Windows keeps the files in memory, as for a real disk"},
};

constexpr Entry FILES[] = {
    {L"files=3000000", L"Offer this many files to copy"},
    {L"size=4K", L"The size of each, or a range such as 1K-64K"},
    {L"folders=1000", L"Spread them over this many folders"},
};

constexpr Entry DRIVE[] = {
    {L"format=fat32",
        L"Its file system: ntfs, fat32 or exfat. It decides the largest file, how exact the "
        L"dates are and the size of a cluster"},
    {L"capacity=1T", L"The size of the drive"},
    {L"label=BACKUP", L"Its name in Windows"},
    {L"protected=yes", L"It refuses every change, as a card with its lock switch set"},
    {L"file_index=no",
        L"It gives every file the number 0, as some drives made by programs do, so a program "
        L"cannot tell two files apart by it"},
};

constexpr Entry IN_STEP[] = {
    {L"like=S:", L"It holds the files of S: already, as after an earlier copy"},
    {L"missing=5%", L"Of those files, this share is not there"},
    {L"outdated=5%", L"And this share is an older version, with the same name"},
};

constexpr Entry COMMANDS[] = {
    {L"Enter", L"Print what each drive received"},
    {L"quit", L"Print it and end"},
    {L"away T:", L"T: is gone, as when its cable is pulled, and every call fails"},
    {L"hang T:", L"T: does not answer, and every call waits"},
    {L"back T:", L"T: works again, with the files it had"},
};

constexpr Entry OPTIONS[] = {
    {L"-h", L"Show the examples"},
    {L"/?", L"Same as -h"},
    {L"--help", L"Show this reference"},
};

constexpr std::wstring_view NOTES[] = {
    L"Sizes take K, M, G or T: 64K is 65536 bytes.",
    L"A drive without files= starts empty, to take the copies.",
    L"The verdict names each received file with wrong or missing bytes, with another size, or "
    L"with bytes of no offered file, and each file that did not arrive although others of "
    L"its drive did. A file with another name or date is listed, but is no fault.",
    L"With cache=yes Windows can still keep written bytes in memory when a program ends. "
    L"Before the verdict, fakedrive makes Windows write them to the drive.",
    L"NO_COLOR turns the colors of this help off. A file or a pipe gets none.",
};

struct ExitCode {
    std::wstring_view code;
    Token token;
    std::wstring_view text;
};

constexpr ExitCode EXIT_CODES[] = {
    {L"0", Token::Good, L"Every file that arrived is right"},
    {L"1", Token::Bad, L"A file is wrong or missing"},
    {L"2", Token::Bad, L"A setting is wrong, or no drive is given"},
    {L"3", Token::Bad, L"A drive did not start, or WinFsp is not installed"},
};

void add_usage(std::wstring& out, bool color)
{
    out += L"Usage: ";
    paint_usage(out, L"fakedrive disk [speed] DRIVE [settings] [DRIVE ...] [disk ...]", color);
    out += L"\n       ";
    paint_usage(out, L"fakedrive @settings.txt", color);
    out += L'\n';
}

void add_quick(std::wstring& out, bool color)
{
    paint(out, Token::Strong, L"fakedrive", color);
    out += L" - ";
    out += TAGLINE;
    out += L'\n';
    add_usage(out, color);
    out += L'\n';
    add_entries(out, EXAMPLES, color);
    out += L"\nCopy between the drives with your own program. ";
    paint(out, Token::Keyword, L"Enter", color);
    out += L" prints what arrived.\n";
    paint(out, Token::Keyword, L"quit", color);
    out += L" ends: the exit code is ";
    paint(out, Token::Good, L"0", color);
    out += L" when every file is right, and ";
    paint(out, Token::Bad, L"1", color);
    out += L" when one is wrong\nor missing. For every setting, command and exit code, run ";
    paint_usage(out, L"fakedrive --help", color);
    out += L".\n";
}

void add_full(std::wstring& out, bool color)
{
    paint(out, Token::Strong, L"fakedrive", color);
    out += L'\n';
    out += TAGLINE;
    out += L'\n';
    add_usage(out, color);
    out += L"\n  ";
    add_text(out, INTRO, 2);
    add_section(out, L"Examples:", EXAMPLES, color);
    add_section(out, L"Disks and drives:", NAMES, color);
    add_section(out, L"A usual drive, after disk:", PROFILE, color);
    add_section(out, L"Speed, after disk (without it, a disk is as fast as the PC):", SPEED, color);
    add_section(out, L"Files, after a drive:", FILES, color);
    add_section(out, L"The drive itself, after its name:", DRIVE, color);
    add_section(out, L"Two drives to bring in step, after a drive:", IN_STEP, color);
    add_section(out, L"While it runs, type:", COMMANDS, color);
    add_section(out, L"Other options:", OPTIONS, color);

    out += L'\n';
    paint(out, Token::Strong, L"Notes:", color);
    out += L'\n';
    for (const std::wstring_view note : NOTES) {
        out += L"  - ";
        add_text(out, note, 4);
    }

    out += L'\n';
    paint(out, Token::Strong, L"Exit codes:", color);
    out += L'\n';
    for (const ExitCode& exit : EXIT_CODES) {
        out += L"  ";
        paint(out, exit.token, exit.code, color);
        out += L"  ";
        paint(out, Token::Muted, exit.text, color);
        out += L'\n';
    }

    // The licence of WinFsp asks for this notice where the person sees it.
    out += L"\nThe drives are made with WinFsp - Windows File System Proxy,\n"
           L"Copyright (C) Bill Zissimopoulos, https://github.com/winfsp/winfsp\n";
}

} // namespace

std::wstring help(Help screen, bool color)
{
    std::wstring out;
    if (screen == Help::Quick) {
        add_quick(out, color);
    } else {
        add_full(out, color);
    }
    // A blank line before the next prompt of the shell.
    out += L'\n';
    return out;
}
