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

// The files of which no copy arrived, for each set of which some did.
Finding not_arrived(const Catalog& catalog, const std::vector<bool>& arrived)
{
    Finding missing(L"did not arrive");
    for (const FileSet& set : catalog.sets()) {
        const auto first = arrived.begin() + set.first;
        if (std::find(first, first + set.files, true) == first + set.files) {
            continue;
        }
        for (std::uint32_t i = 0; i < set.files; ++i) {
            const std::uint32_t number = set.first + i;
            // An empty file has no bytes that say which one it is.
            if (!arrived[number] && set.size(number) > 0) {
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
    const Format& format = drive.format();
    each_file(drive.tree().root(), [&](const Node& file) {
        if (!file.received) {
            return;
        }
        ++received;
        bytes += file.size;
        const FileSet* set = catalog.find(file.number);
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
    const Finding missing = not_arrived(catalog, arrived);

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
