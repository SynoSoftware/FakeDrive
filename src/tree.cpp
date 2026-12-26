#include "tree.h"

#include <algorithm>
#include <format>
#include <utility>

namespace {

bool less(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
               static_cast<int>(b.size()), TRUE)
        == CSTR_LESS_THAN;
}

// The folder part of `path` and the name in it.
std::pair<std::wstring_view, std::wstring_view> split(std::wstring_view path)
{
    const std::size_t at = path.rfind(L'\\');
    return {path.substr(0, at), path.substr(at + 1)};
}

} // namespace

bool ByName::operator()(const Node* a, const Node* b) const
{
    return less(a->name, b->name);
}

bool ByName::operator()(const Node* a, std::wstring_view b) const
{
    return less(a->name, b);
}

bool ByName::operator()(std::wstring_view a, const Node* b) const
{
    return less(a, b->name);
}

std::uint64_t now()
{
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    return std::uint64_t{time.dwHighDateTime} << 32 | time.dwLowDateTime;
}

Tree::Tree(std::uint64_t capacity, const Format& format, Security rights)
    : capacity_(capacity)
    , cluster_(format.cluster(capacity))
    , largest_file_(format.largest_file())
    , last_rights_(std::move(rights))
{
    root_ = new Node;
    root_->children = std::make_unique<Children>();
    root_->attributes = FILE_ATTRIBUTE_DIRECTORY;
    root_->security = last_rights_;
    root_->index = next_index_++;
    root_->created = root_->accessed = root_->written = root_->changed = now();
}

Node* Tree::add(Node* parent, std::wstring name, bool folder)
{
    Node* node = new Node;
    node->name = std::move(name);
    node->parent = parent;
    node->security = parent->security;
    node->index = next_index_++;
    node->created = node->accessed = node->written = node->changed = now();
    if (folder) {
        node->children = std::make_unique<Children>();
        node->attributes = FILE_ATTRIBUTE_DIRECTORY;
    } else {
        node->attributes = FILE_ATTRIBUTE_ARCHIVE;
    }
    // The names of a set come in order, so the end is nearly always right.
    parent->children->insert(parent->children->end(), node);
    return node;
}

std::vector<Node*> Tree::folders_of(const FileSet& files)
{
    std::vector<Node*> folders;
    for (std::uint32_t i = 0; i < files.folders; ++i) {
        std::wstring name = std::format(L"folder{:06}", i);
        const auto there = root_->children->find(name);
        const bool found = there != root_->children->end();
        folders.push_back(found ? *there : add(root_, std::move(name), true));
    }
    return folders;
}

void Tree::offer(const FileSet& files, std::uint32_t number, const std::vector<Node*>& folders)
{
    Node* parent = folders.empty() ? root_ : folders[files.folder(number)];
    Node* file = add(parent, files.name(number), false);
    file->size = files.size(number);
    file->number = number;
    file->right.add(0, file->size);
    file->created = file->accessed = file->written = file->changed = files.written(number);
    // An offered file takes its room whatever the capacity is.
    used_ = (std::min)(capacity_, used_ + allocated(file->size));
}

void Tree::offer(const FileSet& files)
{
    const std::vector<Node*> folders = folders_of(files);
    for (std::uint32_t i = 0; i < files.files; ++i) {
        offer(files, files.first + i, folders);
    }
}

void Tree::offer(const Copy& copy)
{
    const std::vector<Node*> folders = folders_of(copy.original);
    for (std::uint32_t i = 0; i < copy.original.files; ++i) {
        switch (copy.state(i)) {
        case Copy::SAME:
            offer(copy.original, copy.original.first + i, folders);
            break;
        case Copy::OUTDATED:
            offer(copy.older, copy.older.first + i, folders);
            break;
        case Copy::MISSING:
            break;
        }
    }
}

NTSTATUS Tree::find(std::wstring_view path, Node*& found) const
{
    Node* node = root_;
    while (!path.empty()) {
        path.remove_prefix(1);
        if (path.empty()) {
            break;
        }
        if (!node->is_folder()) {
            return STATUS_NOT_A_DIRECTORY;
        }
        const std::size_t end = (std::min)(path.find(L'\\'), path.size());
        const auto child = node->children->find(path.substr(0, end));
        path.remove_prefix(end);
        if (child == node->children->end()) {
            return path.empty() ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_OBJECT_PATH_NOT_FOUND;
        }
        node = *child;
    }
    found = node;
    return STATUS_SUCCESS;
}

NTSTATUS Tree::create(std::wstring_view path, bool folder, Node*& created)
{
    const auto [above, name] = split(path);
    Node* parent = nullptr;
    const NTSTATUS result = find(above, parent);
    if (result == STATUS_OBJECT_NAME_NOT_FOUND) {
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    if (!NT_SUCCESS(result)) {
        return result;
    }
    if (!parent->is_folder()) {
        return STATUS_NOT_A_DIRECTORY;
    }
    if (parent->children->contains(name)) {
        return STATUS_OBJECT_NAME_COLLISION;
    }
    created = add(parent, std::wstring(name), folder);
    created->received = true;
    return STATUS_SUCCESS;
}

NTSTATUS Tree::rename(Node* node, std::wstring_view path, bool replace)
{
    // The root, or an entry that was deleted while open.
    if (!node->parent) {
        return STATUS_ACCESS_DENIED;
    }
    const auto [above, name] = split(path);
    Node* parent = nullptr;
    const NTSTATUS result = find(above, parent);
    if (!NT_SUCCESS(result)) {
        return result;
    }
    if (!parent->is_folder()) {
        return STATUS_NOT_A_DIRECTORY;
    }
    for (const Node* folder = parent; folder; folder = folder->parent) {
        if (folder == node) {
            return STATUS_INVALID_PARAMETER;
        }
    }
    const auto there = parent->children->find(name);
    if (there != parent->children->end() && *there != node) {
        if (!replace) {
            return STATUS_OBJECT_NAME_COLLISION;
        }
        if ((*there)->is_folder()) {
            return STATUS_ACCESS_DENIED;
        }
        remove(*there);
    }
    node->parent->children->erase(node);
    node->name = name;
    node->parent = parent;
    parent->children->insert(node);
    return STATUS_SUCCESS;
}

void Tree::remove(Node* node)
{
    node->parent->children->erase(node);
    node->parent = nullptr;
    used_ -= (std::min)(used_, allocated(node->size));
    close(node);
}

bool Tree::resize(Node* node, std::uint64_t size)
{
    if (size > largest_file_) {
        return false;
    }
    const std::uint64_t before = allocated(node->size);
    const std::uint64_t after = allocated(size);
    // A deleted file that is still open no longer counts.
    if (node->parent) {
        if (after > before && after - before > free()) {
            return false;
        }
        used_ = after > before ? used_ + (after - before) : used_ - (std::min)(used_, before - after);
    }
    if (size < node->size) {
        node->right.remove(size, node->size);
    }
    node->size = size;
    if (size == 0) {
        node->number = 0;
    }
    return true;
}

void Tree::close(Node* node)
{
    if (--node->references == 0) {
        delete node;
    }
}

Security Tree::share(PSECURITY_DESCRIPTOR rights)
{
    const auto* begin = static_cast<const std::byte*>(rights);
    const std::size_t size = GetSecurityDescriptorLength(rights);
    if (!std::equal(begin, begin + size, last_rights_->begin(), last_rights_->end())) {
        last_rights_ = std::make_shared<std::vector<std::byte>>(begin, begin + size);
    }
    return last_rights_;
}

std::wstring Tree::path(const Node* node)
{
    std::wstring path;
    for (; node->parent; node = node->parent) {
        path.insert(0, L"\\" + node->name);
    }
    return path.empty() ? L"\\" : path;
}

std::uint64_t Tree::allocated(std::uint64_t size) const
{
    return (size + cluster_ - 1) / cluster_ * cluster_;
}

void each_file(const Node* folder, const std::function<void(const Node&)>& visit)
{
    for (const Node* child : *folder->children) {
        if (child->is_folder()) {
            each_file(child, visit);
        } else {
            visit(*child);
        }
    }
}
