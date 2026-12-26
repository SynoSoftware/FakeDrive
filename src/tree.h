// The files and folders of one drive: their names, sizes, dates and rights,
// and which parts of each file hold the right bytes. Never the bytes.
//
// Nothing here locks; the drive holds its lock around each call. The entries
// are not freed at the end, because the program ends with its drives.
#pragma once

#include "catalog.h"
#include "ranges.h"

#include <winfsp/winfsp.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct Node;

// Names compare without their case, as Windows compares them.
struct ByName {
    using is_transparent = void;
    bool operator()(const Node* a, const Node* b) const;
    bool operator()(const Node* a, std::wstring_view b) const;
    bool operator()(std::wstring_view a, const Node* b) const;
};

using Children = std::set<Node*, ByName>;
// Files that got the same rights share them.
using Security = std::shared_ptr<const std::vector<std::byte>>;

struct Node {
    std::wstring name;
    // Empty for the root, and for an entry that was deleted while open.
    Node* parent = nullptr;
    // Set for a folder only.
    std::unique_ptr<Children> children;
    Security security;
    std::uint32_t attributes = 0;
    std::uint64_t index = 0;
    std::uint64_t created = 0;
    std::uint64_t accessed = 0;
    std::uint64_t written = 0;
    std::uint64_t changed = 0;
    std::uint64_t size = 0;
    // The file of the catalog whose bytes it holds; 0 when it holds none.
    std::uint32_t number = 0;
    // One for its place in the tree and one for each open handle.
    std::uint32_t references = 1;
    // It was written here, and is not one that the drive offers.
    bool received = false;
    // Where it holds the bytes of `number`.
    Ranges right;

    bool is_folder() const { return children != nullptr; }
};

class Tree {
public:
    Tree(std::uint64_t capacity, const Format& format, Security rights);
    Tree(const Tree&) = delete;
    Tree& operator=(const Tree&) = delete;

    // Each puts files on the drive before it starts. All of them share the
    // folders.
    void offer(const FileSet& files);
    void offer(const Copy& copy);

    Node* root() { return root_; }
    const Node* root() const { return root_; }
    std::uint64_t capacity() const { return capacity_; }
    std::uint64_t free() const { return capacity_ - used_; }
    std::uint32_t cluster() const { return cluster_; }
    std::uint64_t largest_file() const { return largest_file_; }

    // The entry at `path`, which starts with a backslash.
    NTSTATUS find(std::wstring_view path, Node*& found) const;
    NTSTATUS create(std::wstring_view path, bool folder, Node*& created);
    NTSTATUS rename(Node* node, std::wstring_view path, bool replace);
    // Takes `node` out of the tree. It lives on while it is open.
    void remove(Node* node);

    // Sets the size of a file. False when the drive is full, or the size is
    // more than its file system allows: Windows calls both a full disk.
    bool resize(Node* node, std::uint64_t size);

    void open(Node* node) { ++node->references; }
    void close(Node* node);

    Security share(PSECURITY_DESCRIPTOR rights);

    static std::wstring path(const Node* node);
    // The room that a file of `size` bytes takes.
    std::uint64_t allocated(std::uint64_t size) const;

private:
    Node* add(Node* parent, std::wstring name, bool folder);
    // The folders of `files`, in the order of their indexes.
    std::vector<Node*> folders_of(const FileSet& files);
    void offer(const FileSet& files, std::uint32_t number, const std::vector<Node*>& folders);

    Node* root_;
    std::uint64_t capacity_;
    std::uint32_t cluster_;
    std::uint64_t largest_file_;
    std::uint64_t used_ = 0;
    std::uint64_t next_index_ = 1;
    Security last_rights_;
};

std::uint64_t now();

// Calls `visit` for each file below `folder`.
void each_file(const Node* folder, const std::function<void(const Node&)>& visit);
