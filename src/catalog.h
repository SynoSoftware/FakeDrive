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
    // Set when its files are older versions of the files of another set, whose
    // first number this is. Each has the name of its file there, other bytes,
    // and a date one day earlier.
    std::uint32_t newer = 0;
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

// The files of another drive that a drive holds from the start, as after an
// earlier copy of them. A program that brings the two in step has to copy the
// missing and the outdated ones, and no others.
struct Copy {
    enum State { SAME, OUTDATED, MISSING };

    FileSet original;
    // The older versions that it holds of the outdated files.
    FileSet older;
    // Of each 100 files, how many are missing and how many are outdated.
    std::uint32_t missing = 0;
    std::uint32_t outdated = 0;

    // How the drive holds the file of `original` with this index.
    State state(std::uint32_t index) const;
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
