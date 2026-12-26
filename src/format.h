// The rules of a file system, for a drive that is formatted with it: how large
// a file can be, how exact its dates are, and how much room it takes.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

struct Format {
    // PLAIN is no real file system: it has no limits, and calls itself
    // FAKEDRIVE, so that no program reads the drive as an NTFS disk.
    enum Kind { PLAIN, NTFS, FAT32, EXFAT };

    Kind kind = PLAIN;

    // The name that Windows gives a program that asks for the file system.
    const wchar_t* name() const;
    std::uint64_t largest_file() const;
    bool keeps_rights() const { return kind == PLAIN || kind == NTFS; }
    // A delete or a rename that asks for POSIX semantics works. FAT32 answers
    // "invalid parameter" to it; exFAT is taken to answer the same.
    bool has_posix_delete() const { return kind == PLAIN || kind == NTFS; }
    // The bytes of one cluster, which Windows chooses by the size of the drive
    // when it formats it.
    std::uint32_t cluster(std::uint64_t capacity) const;

    // Each takes a time as a FILETIME and returns it as the file system keeps
    // it, which is less exact on FAT32 and exFAT.
    std::uint64_t created(std::uint64_t time) const;
    std::uint64_t accessed(std::uint64_t time) const;
    std::uint64_t written(std::uint64_t time) const;
};

// The format with the name `ntfs`, `fat32` or `exfat`.
std::optional<Format> format_of(std::wstring_view name);
