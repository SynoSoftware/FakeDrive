// The files that the drives offer to be copied. Everything about a file
// follows from its number, so millions of them need no list.
#pragma once

#include "format.h"

#include <cstdint>
#include <string>
#include <vector>

struct FileSet {
    // The numbers of its files, from `first` on.
    std::uint32_t first = 0;
    std::uint32_t files = 0;
    // The files are spread over this many folders; with 0 they lie in the
    // root.
    std::uint32_t folders = 0;
    std::uint64_t smallest = 4096;
    std::uint64_t largest = 4096;
    // The file system of the drive that offers it.
    Format format;

    bool holds(std::uint32_t number) const { return number - first < files; }
    std::uint64_t size(std::uint32_t number) const;
    std::wstring name(std::uint32_t number) const;
    // Its date modified, as a FILETIME, as its drive keeps it.
    std::uint64_t written(std::uint32_t number) const;
    // The index of the folder that holds it. Only with `folders`.
    std::uint32_t folder(std::uint32_t number) const { return (number - first) % folders; }
};

class Catalog {
public:
    // Gives `set` the next free numbers.
    const FileSet& add(FileSet set);
    const FileSet* find(std::uint32_t number) const;
    const std::vector<FileSet>& sets() const { return sets_; }
    // One more than the highest number.
    std::uint32_t end() const { return next_; }

private:
    std::vector<FileSet> sets_;
    // 0 stands for no file.
    std::uint32_t next_ = 1;
};
