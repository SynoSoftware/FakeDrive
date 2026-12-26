#include "report.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {

// The files with one kind of difference, of which the first are listed.
class Finding {
public:
    explicit Finding(const wchar_t* title)
        : title_(title)
    {
    }

    void add(std::wstring line)
    {
        constexpr std::size_t listed = 20;
        ++count_;
        if (lines_.size() < listed) {
            lines_.push_back(std::move(line));
        }
    }

    bool empty() const { return count_ == 0; }

    void print() const
    {
        if (empty()) {
            return;
        }
        wprintf(L"  %llu %s\n", count_, title_);
        for (const std::wstring& line : lines_) {
            wprintf(L"      %s\n", line.c_str());
        }
        if (count_ > lines_.size()) {
            wprintf(L"      and %llu more\n", count_ - lines_.size());
        }
    }

private:
    const wchar_t* title_;
    unsigned long long count_ = 0;
    std::vector<std::wstring> lines_;
};

// The files that the drive does not hold, for each set of which some arrived,
// and for the set `expected`, when that has files.
Finding not_arrived(const Catalog& catalog, const std::vector<bool>& arrived,
    const std::vector<bool>& held, const FileSet& expected)
{
    Finding missing(L"did not arrive");
    for (const FileSet& set : catalog.sets()) {
        const auto first = arrived.begin() + set.first;
        const bool some_arrived = std::find(first, first + set.files, true) != first + set.files;
        // Of a set of older versions only the outdated files are on a drive,
        // so no drive has to hold all of its numbers.
        const bool is_expected = expected.files > 0 && set.first == expected.first;
        if (set.newer > 0 || (!some_arrived && !is_expected)) {
            continue;
        }
        for (std::uint32_t i = 0; i < set.files; ++i) {
            const std::uint32_t number = set.first + i;
            // An empty file has no bytes that say which one it is.
            if (!held[number] && set.size(number) > 0) {
                missing.add(set.name(number));
            }
        }
    }
    return missing;
}

} // namespace

bool report(const Drive& drive, const Catalog& catalog)
{
    Finding unknown(L"with bytes of no offered file");
    Finding wrong_size(L"with another size than their original");
    Finding incomplete(L"with missing or damaged bytes");
    Finding renamed(L"with another name than their original");
    Finding redated(L"with another date than their original");

    const auto guard = drive.lock();
    unsigned long long received = 0;
    unsigned long long right = 0;
    unsigned long long bytes = 0;
    std::vector<bool> arrived(catalog.end());
    // Also the files that it had from the start.
    std::vector<bool> held(catalog.end());
    const Format& format = drive.format();
    each_file(drive.tree().root(), [&](const Node& file) {
        const FileSet* set = catalog.find(file.number);
        if (set) {
            held[file.number] = true;
        }
        if (!file.received) {
            return;
        }
        ++received;
        bytes += file.size;
        if (!set) {
            if (file.size > 0) {
                unknown.add(Tree::path(&file));
            } else {
                ++right;
            }
            return;
        }
        arrived[file.number] = true;
        if (file.size != set->size(file.number)) {
            wrong_size.add(Tree::path(&file));
        } else if (!file.right.covers(0, file.size)) {
            incomplete.add(Tree::path(&file));
        } else {
            ++right;
        }
        if (file.name != set->name(file.number)) {
            renamed.add(Tree::path(&file) + L" is " + set->name(file.number));
        }
        // The date of the original, as this drive can keep it.
        if (format.written(file.written) != format.written(set->written(file.number))) {
            redated.add(Tree::path(&file));
        }
    });
    const Finding missing = not_arrived(catalog, arrived, held, drive.expected());

    wprintf(L"%s received %llu files, %llu bytes: %llu right\n", drive.name().c_str(), received,
        bytes, right);
    unknown.print();
    wrong_size.print();
    incomplete.print();
    missing.print();
    // A program can do these on purpose, so they are no faults.
    renamed.print();
    redated.print();
    if (drive.damaged_writes() > 0) {
        wprintf(L"  %llu writes brought wrong bytes, which a later write may have repaired\n",
            static_cast<unsigned long long>(drive.damaged_writes()));
        for (const Damage& damage : drive.damages()) {
            wprintf(L"      %s at byte %llu\n", damage.path.c_str(),
                static_cast<unsigned long long>(damage.offset));
        }
    }
    fflush(stdout);
    return unknown.empty() && wrong_size.empty() && incomplete.empty() && missing.empty();
}
