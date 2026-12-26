// One fake drive, as Windows sees it: it answers every call that WinFsp passes
// on from the tree, calculates what a read returns, and checks what a write
// brings.
#pragma once

#include "catalog.h"
#include "disk.h"
#include "tree.h"

#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <vector>

struct DriveOptions {
    // A letter such as `T:`, or a share such as `\\fake\share`.
    std::wstring name;
    std::uint64_t capacity = std::uint64_t{1} << 40;
    // The files that it offers.
    FileSet files;

    bool is_share() const { return name.starts_with(L"\\\\"); }
};

// Bytes that belong to no file of the catalog, or not to that place.
struct Damage {
    std::wstring path;
    std::uint64_t offset;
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
    // Waits as long as the disk takes for the request, which came at `came`.
    void pace(Disk::Clock::time_point came, const FSP_FSCTL_TRANSACT_REQ& request,
        const FSP_FSCTL_TRANSACT_RSP& response);

    std::wstring name_;
    bool is_share_;
    const Catalog& catalog_;
    Disk& disk_;
    // Guards the tree and the damages.
    mutable std::mutex mutex_;
    Tree tree_;
    std::uint64_t damaged_writes_ = 0;
    std::vector<Damage> damages_;
    FSP_FILE_SYSTEM* file_system_ = nullptr;
};
