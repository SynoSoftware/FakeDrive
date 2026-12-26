// One fake drive, as Windows sees it: it answers every call that WinFsp passes
// on from the tree, calculates what a read returns, and checks what a write
// brings.
#pragma once

#include "catalog.h"
#include "disk.h"
#include "tree.h"

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

struct DriveOptions {
    // A letter such as `T:`, a share such as `\\fake\share`, or `\\.\T:` for a
    // letter that the Mount Manager of Windows gives.
    std::wstring name;
    std::uint64_t capacity = std::uint64_t{1} << 40;
    Format format;
    std::wstring label = L"Fake drive";
    // It refuses every change, as a card with its lock switch set does.
    bool write_protected = false;
    // Each file has a number of its own on the drive. Without it every file
    // has the number 0, as on some drives that programs make.
    bool file_index = true;
    // The files that it offers.
    FileSet files;
    // The drive whose files it holds from the start, and how; empty for none.
    std::wstring like;
    Copy copy;

    bool is_share() const { return name.starts_with(L"\\\\") && !name.starts_with(L"\\\\.\\"); }
};

// Bytes that belong to no file of the catalog, or not to that place.
struct Damage {
    std::wstring path;
    std::uint64_t offset;
};

// How a drive answers, as when its cable is pulled.
enum class Link {
    Works,
    // Every call waits until the link is another one.
    Hangs,
    // Every call fails as Windows makes it fail.
    Away,
};

class Drive {
public:
    // `catalog` and `disk` must outlive it.
    Drive(const DriveOptions& options, const Catalog& catalog, Disk& disk);
    ~Drive();
    Drive(const Drive&) = delete;
    Drive& operator=(const Drive&) = delete;

    NTSTATUS start();

    const std::wstring& name() const { return name_; }
    const Format& format() const { return format_; }
    // The files of another drive that it is to hold in the end. Without files
    // when it was not set up as a copy.
    const FileSet& expected() const { return expected_; }

    // It keeps its files whatever the link.
    void set_link(Link link);

    // Makes Windows write what it still keeps in memory for the drive, so that
    // the report sees every byte that a program wrote.
    void flush();

    // What it holds now, for the report. Hold `lock` while you read the tree.
    std::unique_lock<std::mutex> lock() const { return std::unique_lock(mutex_); }
    const Tree& tree() const { return tree_; }
    // Every write with wrong bytes, also one that a later write repaired.
    std::uint64_t damaged_writes() const { return damaged_writes_; }
    // The first of them.
    const std::vector<Damage>& damages() const { return damages_; }

private:
    struct Calls;

    void read(const Node* node, std::uint64_t offset, std::span<std::byte> out);
    void check(Node* node, std::uint64_t offset, std::span<const std::byte> data);
    // Waits while the drive hangs. Then whether it answers this request.
    NTSTATUS reach(const FSP_FSCTL_TRANSACT_REQ& request);
    // Waits as long as the disk takes for the request, which came at `came`.
    void pace(Disk::Clock::time_point came, const FSP_FSCTL_TRANSACT_REQ& request,
        const FSP_FSCTL_TRANSACT_RSP& response);
    // Whether the request would change a drive that is write-protected.
    bool refuses(const FSP_FSCTL_TRANSACT_REQ& request) const;
    // What Windows gets to know of `node`, as the file system keeps it.
    void describe(const Node* node, FSP_FSCTL_FILE_INFO* info) const;
    void describe_opened(const Node* node, FSP_FSCTL_FILE_INFO* info) const;

    std::wstring name_;
    bool is_share_;
    const Format format_;
    const std::wstring label_;
    const bool write_protected_;
    const bool file_index_;
    const FileSet expected_;
    const Catalog& catalog_;
    Disk& disk_;
    // Guards the link.
    std::mutex link_mutex_;
    std::condition_variable link_changed_;
    Link link_ = Link::Works;
    // Guards the tree and the damages.
    mutable std::mutex mutex_;
    Tree tree_;
    std::uint64_t damaged_writes_ = 0;
    std::vector<Damage> damages_;
    FSP_FILE_SYSTEM* file_system_ = nullptr;
};
