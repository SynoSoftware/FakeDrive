#include "drive.h"

#include "content.h"

#include <sddl.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <iterator>

namespace {

constexpr UINT16 SECTOR = 512;
constexpr UINT16 LONGEST_NAME = 255;
constexpr std::size_t LISTED_DAMAGES = 20;

// Full access for everyone: the drive holds nothing worth protecting.
Security open_to_all()
{
    PSECURITY_DESCRIPTOR rights = nullptr;
    ULONG size = 0;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:BAG:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;WD)", SDDL_REVISION_1, &rights, &size)) {
        return std::make_shared<std::vector<std::byte>>();
    }
    const auto* begin = static_cast<const std::byte*>(rights);
    auto copy = std::make_shared<std::vector<std::byte>>(begin, begin + size);
    LocalFree(rights);
    return copy;
}

NTSTATUS copy_rights(const Node* node, PSECURITY_DESCRIPTOR out, SIZE_T* size)
{
    const std::vector<std::byte>& rights = *node->security;
    const SIZE_T room = *size;
    *size = rights.size();
    if (rights.size() > room) {
        return STATUS_BUFFER_OVERFLOW;
    }
    if (out) {
        std::memcpy(out, rights.data(), rights.size());
    }
    return STATUS_SUCCESS;
}

} // namespace

void Drive::describe(const Node* node, FSP_FSCTL_FILE_INFO* info) const
{
    *info = {};
    info->FileAttributes = node->attributes;
    info->AllocationSize = tree_.allocated(node->size);
    info->FileSize = node->size;
    info->CreationTime = format_.created(node->created);
    info->LastAccessTime = format_.accessed(node->accessed);
    info->LastWriteTime = format_.written(node->written);
    // FAT32 and exFAT keep no time of the last change, so theirs is no more
    // exact than the date modified.
    info->ChangeTime = format_.written(node->changed);
    info->IndexNumber = file_index_ ? node->index : 0;
}

// Tells Windows the name as the drive holds it, which can differ from the
// asked one in its case.
void Drive::describe_opened(const Node* node, FSP_FSCTL_FILE_INFO* info) const
{
    describe(node, info);
    FSP_FSCTL_OPEN_FILE_INFO* opened = FspFileSystemGetOpenFileInfo(info);
    const std::wstring path = Tree::path(node);
    const std::size_t size = path.size() * sizeof(WCHAR);
    if (size <= opened->NormalizedNameSize) {
        std::memcpy(opened->NormalizedName, path.data(), size);
        opened->NormalizedNameSize = static_cast<UINT16>(size);
    }
}

// The calls of WinFsp. The file context of each is its node, which `Open` and
// `Create` keep alive until `Close`.
struct Drive::Calls {
    static Drive& drive(FSP_FILE_SYSTEM* system) { return *static_cast<Drive*>(system->UserContext); }
    static Node* node(PVOID context) { return static_cast<Node*>(context); }

    static bool list(const Drive& self, const Node* node, std::wstring_view name, PVOID buffer,
        ULONG length, PULONG used)
    {
        alignas(FSP_FSCTL_DIR_INFO)
            std::byte entry[sizeof(FSP_FSCTL_DIR_INFO) + LONGEST_NAME * sizeof(WCHAR)] = {};
        auto* info = reinterpret_cast<FSP_FSCTL_DIR_INFO*>(entry);
        const std::size_t size = name.size() * sizeof(WCHAR);
        info->Size = static_cast<UINT16>(sizeof(FSP_FSCTL_DIR_INFO) + size);
        self.describe(node, &info->FileInfo);
        std::memcpy(entry + sizeof(FSP_FSCTL_DIR_INFO), name.data(), size);
        return FspFileSystemAddDirInfo(info, buffer, length, used);
    }

    static NTSTATUS GetVolumeInfo(FSP_FILE_SYSTEM* system, FSP_FSCTL_VOLUME_INFO* info)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        info->TotalSize = self.tree_.capacity();
        info->FreeSize = self.tree_.free();
        const std::size_t length = (std::min)(self.label_.size(), std::size(info->VolumeLabel));
        info->VolumeLabelLength = static_cast<UINT16>(length * sizeof(WCHAR));
        std::memcpy(info->VolumeLabel, self.label_.data(), info->VolumeLabelLength);
        return STATUS_SUCCESS;
    }

    static NTSTATUS GetSecurityByName(FSP_FILE_SYSTEM* system, PWSTR name, PUINT32 attributes,
        PSECURITY_DESCRIPTOR rights, SIZE_T* size)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* found = nullptr;
        if (const NTSTATUS result = self.tree_.find(name, found); !NT_SUCCESS(result)) {
            return result;
        }
        if (attributes) {
            *attributes = found->attributes;
        }
        return size ? copy_rights(found, rights, size) : STATUS_SUCCESS;
    }

    static NTSTATUS Create(FSP_FILE_SYSTEM* system, PWSTR name, UINT32 options, UINT32,
        UINT32 attributes, PSECURITY_DESCRIPTOR rights, UINT64 allocation, PVOID* context,
        FSP_FSCTL_FILE_INFO* info)
    {
        Drive& self = drive(system);
        const bool folder = (options & FILE_DIRECTORY_FILE) != 0;
        if (self.write_protected_) {
            return STATUS_MEDIA_WRITE_PROTECTED;
        }
        const std::lock_guard guard(self.mutex_);
        // FAT32 answers so to a new file that is to be larger than it allows.
        if (!folder && allocation > self.tree_.largest_file()) {
            return STATUS_INVALID_PARAMETER;
        }
        if (!folder && allocation > self.tree_.free()) {
            return STATUS_DISK_FULL;
        }
        Node* created = nullptr;
        if (const NTSTATUS result = self.tree_.create(name, folder, created); !NT_SUCCESS(result)) {
            return result;
        }
        created->attributes |= attributes & ~UINT32{FILE_ATTRIBUTE_NORMAL};
        if (rights) {
            created->security = self.tree_.share(rights);
        }
        self.tree_.open(created);
        *context = created;
        self.describe_opened(created, info);
        return STATUS_SUCCESS;
    }

    static NTSTATUS Open(FSP_FILE_SYSTEM* system, PWSTR name, UINT32, UINT32, PVOID* context,
        FSP_FSCTL_FILE_INFO* info)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* found = nullptr;
        if (const NTSTATUS result = self.tree_.find(name, found); !NT_SUCCESS(result)) {
            return result;
        }
        self.tree_.open(found);
        *context = found;
        self.describe_opened(found, info);
        return STATUS_SUCCESS;
    }

    static NTSTATUS Overwrite(FSP_FILE_SYSTEM* system, PVOID context, UINT32 attributes,
        BOOLEAN replace, UINT64 allocation, FSP_FSCTL_FILE_INFO* info)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* file = node(context);
        self.tree_.resize(file, 0);
        if (allocation > self.tree_.free()) {
            return STATUS_DISK_FULL;
        }
        attributes = (attributes & ~UINT32{FILE_ATTRIBUTE_NORMAL}) | FILE_ATTRIBUTE_ARCHIVE;
        file->attributes = replace ? attributes : file->attributes | attributes;
        file->received = true;
        file->accessed = file->written = file->changed = now();
        self.describe(file, info);
        return STATUS_SUCCESS;
    }

    static VOID Cleanup(FSP_FILE_SYSTEM* system, PVOID context, PWSTR, ULONG flags)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* entry = node(context);
        if ((flags & FspCleanupSetArchiveBit) && !entry->is_folder()) {
            entry->attributes |= FILE_ATTRIBUTE_ARCHIVE;
        }
        const std::uint64_t time = now();
        if (flags & FspCleanupSetLastAccessTime) {
            entry->accessed = time;
        }
        if (flags & FspCleanupSetLastWriteTime) {
            entry->written = time;
        }
        if (flags & FspCleanupSetChangeTime) {
            entry->changed = time;
        }
        const bool holds_entries = entry->is_folder() && !entry->children->empty();
        if ((flags & FspCleanupDelete) && entry->parent && !holds_entries) {
            self.tree_.remove(entry);
        }
    }

    static VOID Close(FSP_FILE_SYSTEM* system, PVOID context)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        self.tree_.close(node(context));
    }

    static NTSTATUS Read(FSP_FILE_SYSTEM* system, PVOID context, PVOID buffer, UINT64 offset,
        ULONG length, PULONG read)
    {
        Drive& self = drive(system);
        const Node* file = node(context);
        std::uint64_t size = 0;
        {
            const std::lock_guard guard(self.mutex_);
            size = file->size;
        }
        if (offset >= size) {
            return STATUS_END_OF_FILE;
        }
        *read = static_cast<ULONG>((std::min)(std::uint64_t{length}, size - offset));
        self.read(file, offset, {static_cast<std::byte*>(buffer), *read});
        return STATUS_SUCCESS;
    }

    static NTSTATUS Write(FSP_FILE_SYSTEM* system, PVOID context, PVOID buffer, UINT64 offset,
        ULONG length, BOOLEAN to_end, BOOLEAN constrained, PULONG written,
        FSP_FSCTL_FILE_INFO* info)
    {
        Drive& self = drive(system);
        Node* file = node(context);
        {
            const std::lock_guard guard(self.mutex_);
            if (constrained) {
                // A write of the cache, which must not make the file longer.
                if (offset >= file->size) {
                    self.describe(file, info);
                    return STATUS_SUCCESS;
                }
                length = static_cast<ULONG>((std::min)(std::uint64_t{length}, file->size - offset));
            } else {
                if (to_end) {
                    offset = file->size;
                }
                if (offset + length > file->size && !self.tree_.resize(file, offset + length)) {
                    return STATUS_DISK_FULL;
                }
            }
        }
        self.check(file, offset, {static_cast<const std::byte*>(buffer), length});
        *written = length;
        const std::lock_guard guard(self.mutex_);
        self.describe(file, info);
        return STATUS_SUCCESS;
    }

    static NTSTATUS Flush(FSP_FILE_SYSTEM* system, PVOID context, FSP_FSCTL_FILE_INFO* info)
    {
        // Without a file, Windows flushes the whole drive.
        return context ? GetFileInfo(system, context, info) : STATUS_SUCCESS;
    }

    static NTSTATUS GetFileInfo(FSP_FILE_SYSTEM* system, PVOID context, FSP_FSCTL_FILE_INFO* info)
    {
        const Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        self.describe(node(context), info);
        return STATUS_SUCCESS;
    }

    static NTSTATUS SetBasicInfo(FSP_FILE_SYSTEM* system, PVOID context, UINT32 attributes,
        UINT64 created, UINT64 accessed, UINT64 written, UINT64 changed, FSP_FSCTL_FILE_INFO* info)
    {
        const Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* entry = node(context);
        if (attributes != INVALID_FILE_ATTRIBUTES) {
            entry->attributes = attributes;
        }
        // 0 leaves a time as it is.
        entry->created = created ? created : entry->created;
        entry->accessed = accessed ? accessed : entry->accessed;
        entry->written = written ? written : entry->written;
        entry->changed = changed ? changed : entry->changed;
        self.describe(entry, info);
        return STATUS_SUCCESS;
    }

    static NTSTATUS SetFileSize(FSP_FILE_SYSTEM* system, PVOID context, UINT64 size,
        BOOLEAN allocation, FSP_FSCTL_FILE_INFO* info)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* file = node(context);
        // The room set aside for a file is only checked, not kept for it, so
        // it changes a file only when it cuts it.
        if (allocation && size >= file->size) {
            const std::uint64_t more
                = self.tree_.allocated(size) - self.tree_.allocated(file->size);
            if (size > self.tree_.largest_file() || more > self.tree_.free()) {
                return STATUS_DISK_FULL;
            }
        } else if (!self.tree_.resize(file, size)) {
            return STATUS_DISK_FULL;
        }
        self.describe(file, info);
        return STATUS_SUCCESS;
    }

    static NTSTATUS CanDelete(FSP_FILE_SYSTEM* system, PVOID context, PWSTR)
    {
        const std::lock_guard guard(drive(system).mutex_);
        const Node* entry = node(context);
        return entry->is_folder() && !entry->children->empty() ? STATUS_DIRECTORY_NOT_EMPTY
                                                               : STATUS_SUCCESS;
    }

    static NTSTATUS Rename(
        FSP_FILE_SYSTEM* system, PVOID context, PWSTR, PWSTR new_name, BOOLEAN replace)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        return self.tree_.rename(node(context), new_name, replace);
    }

    static NTSTATUS GetSecurity(
        FSP_FILE_SYSTEM* system, PVOID context, PSECURITY_DESCRIPTOR rights, SIZE_T* size)
    {
        const std::lock_guard guard(drive(system).mutex_);
        return copy_rights(node(context), rights, size);
    }

    static NTSTATUS SetSecurity(FSP_FILE_SYSTEM* system, PVOID context,
        SECURITY_INFORMATION which, PSECURITY_DESCRIPTOR change)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        Node* entry = node(context);
        std::vector<std::byte> now_there = *entry->security;
        PSECURITY_DESCRIPTOR changed = nullptr;
        const NTSTATUS result
            = FspSetSecurityDescriptor(now_there.data(), which, change, &changed);
        if (!NT_SUCCESS(result)) {
            return result;
        }
        entry->security = self.tree_.share(changed);
        FspDeleteSecurityDescriptor(
            changed, reinterpret_cast<NTSTATUS (*)()>(FspSetSecurityDescriptor));
        return STATUS_SUCCESS;
    }

    static NTSTATUS ReadDirectory(FSP_FILE_SYSTEM* system, PVOID context, PWSTR, PWSTR marker,
        PVOID buffer, ULONG length, PULONG used)
    {
        Drive& self = drive(system);
        const std::lock_guard guard(self.mutex_);
        const Node* folder = node(context);
        if (!folder->is_folder()) {
            return STATUS_NOT_A_DIRECTORY;
        }
        // `marker` is the last name of the page before. A full page returns
        // success, and Windows asks for the next one.
        std::wstring_view after = marker ? marker : L"";
        if (folder->parent) {
            if (after.empty() && !list(self, folder, L".", buffer, length, used)) {
                return STATUS_SUCCESS;
            }
            if (after.empty() || after == L".") {
                if (!list(self, folder->parent, L"..", buffer, length, used)) {
                    return STATUS_SUCCESS;
                }
                after = {};
            } else if (after == L"..") {
                after = {};
            }
        }
        const Children& children = *folder->children;
        auto child = after.empty() ? children.begin() : children.upper_bound(after);
        for (; child != children.end(); ++child) {
            if (!list(self, *child, (*child)->name, buffer, length, used)) {
                return STATUS_SUCCESS;
            }
        }
        FspFileSystemAddDirInfo(nullptr, buffer, length, used);
        return STATUS_SUCCESS;
    }

    // WinFsp calls this before an operation, on the thread that then does it.
    static NTSTATUS Enter(FSP_FILE_SYSTEM* system, FSP_FSCTL_TRANSACT_REQ* request,
        FSP_FSCTL_TRANSACT_RSP* response)
    {
        if (const NTSTATUS result = drive(system).reach(*request); !NT_SUCCESS(result)) {
            return result;
        }
        if (drive(system).refuses(*request)) {
            return STATUS_MEDIA_WRITE_PROTECTED;
        }
        came = Disk::Clock::now();
        return FspFileSystemOpEnter(system, request, response);
    }

    // WinFsp calls this after an operation, before Windows gets the answer. It
    // has given up its lock by then, so the wait holds up no other request.
    static NTSTATUS Leave(FSP_FILE_SYSTEM* system, FSP_FSCTL_TRANSACT_REQ* request,
        FSP_FSCTL_TRANSACT_RSP* response)
    {
        const NTSTATUS result = FspFileSystemOpLeave(system, request, response);
        drive(system).pace(came, *request, *response);
        return result;
    }

    // When the request that this thread works on came.
    static thread_local Disk::Clock::time_point came;

    static const FSP_FILE_SYSTEM_INTERFACE table;
};

thread_local Disk::Clock::time_point Drive::Calls::came;

const FSP_FILE_SYSTEM_INTERFACE Drive::Calls::table = {
    .GetVolumeInfo = GetVolumeInfo,
    .GetSecurityByName = GetSecurityByName,
    .Create = Create,
    .Open = Open,
    .Overwrite = Overwrite,
    .Cleanup = Cleanup,
    .Close = Close,
    .Read = Read,
    .Write = Write,
    .Flush = Flush,
    .GetFileInfo = GetFileInfo,
    .SetBasicInfo = SetBasicInfo,
    .SetFileSize = SetFileSize,
    .CanDelete = CanDelete,
    .Rename = Rename,
    .GetSecurity = GetSecurity,
    .SetSecurity = SetSecurity,
    .ReadDirectory = ReadDirectory,
};

Drive::Drive(const DriveOptions& options, const Catalog& catalog, Disk& disk)
    : name_(options.name)
    , is_share_(options.is_share())
    , format_(options.format)
    , label_(options.label)
    , write_protected_(options.write_protected)
    , file_index_(options.file_index)
    , expected_(options.copy.original)
    , catalog_(catalog)
    , disk_(disk)
    , tree_(options.capacity, options.format, open_to_all())
{
    tree_.offer(options.copy);
    tree_.offer(options.files);
}

Drive::~Drive()
{
    set_link(Link::Works);
    if (file_system_) {
        FspFileSystemStopDispatcher(file_system_);
        FspFileSystemDelete(file_system_);
    }
}

NTSTATUS Drive::start()
{
    FSP_FSCTL_VOLUME_PARAMS volume = {};
    volume.Version = sizeof volume;
    volume.SectorSize = SECTOR;
    volume.SectorsPerAllocationUnit = static_cast<UINT16>(tree_.cluster() / SECTOR);
    volume.MaxComponentLength = LONGEST_NAME;
    volume.VolumeCreationTime = now();
    // Two drives must differ, because programs tell volumes apart by it.
    volume.VolumeSerialNumber = static_cast<UINT32>(std::hash<std::wstring>{}(name_));
    // Only without an end does WinFsp let Windows keep the files in memory.
    volume.FileInfoTimeout = disk_.speed().cache ? static_cast<UINT32>(-1) : 1000;
    volume.CasePreservedNames = 1;
    volume.UnicodeOnDisk = 1;
    volume.PersistentAcls = format_.keeps_rights();
    volume.ReadOnlyVolume = write_protected_;
    volume.PostCleanupWhenModifiedOnly = 1;
    // A write-protected drive must get every delete, to refuse it.
    volume.PostDispositionWhenNecessaryOnly = !write_protected_;
    volume.SupportsPosixUnlinkRename = format_.has_posix_delete();
    wcscpy_s(volume.FileSystemName, format_.name());
    if (is_share_) {
        // WinFsp wants the name with one backslash in front.
        if (name_.size() > std::size(volume.Prefix)) {
            return STATUS_OBJECT_NAME_INVALID;
        }
        wcscpy_s(volume.Prefix, name_.c_str() + 1);
    }

    wchar_t disk[] = L"" FSP_FSCTL_DISK_DEVICE_NAME;
    wchar_t net[] = L"" FSP_FSCTL_NET_DEVICE_NAME;
    NTSTATUS result
        = FspFileSystemCreate(is_share_ ? net : disk, &volume, &Calls::table, &file_system_);
    if (!NT_SUCCESS(result)) {
        file_system_ = nullptr;
        return result;
    }
    file_system_->UserContext = this;
    FspFileSystemSetOperationGuard(file_system_, Calls::Enter, Calls::Leave);
    if (!is_share_) {
        result = FspFileSystemSetMountPoint(file_system_, name_.data());
        if (!NT_SUCCESS(result)) {
            return result;
        }
    }
    // Some more threads than the disk works on requests, so that the next ones
    // are ready when one is done. 0 leaves the number to WinFsp.
    const Speed& speed = disk_.speed();
    return FspFileSystemStartDispatcher(file_system_, speed.limited() ? speed.at_once + 16 : 0);
}

void Drive::set_link(Link link)
{
    {
        const std::lock_guard guard(link_mutex_);
        link_ = link;
    }
    link_changed_.notify_all();
}

void Drive::flush()
{
    {
        const std::lock_guard guard(link_mutex_);
        // A drive that hangs would keep this call waiting, and the commands
        // that end the hang come from the thread that waits here.
        if (!disk_.speed().cache || link_ != Link::Works) {
            return;
        }
    }
    // WinFsp takes a flush of the root folder as one of the whole drive.
    const std::wstring root = name_ + L'\\';
    const HANDLE folder = CreateFileW(root.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (folder != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(folder);
        CloseHandle(folder);
    }
}

NTSTATUS Drive::reach(const FSP_FSCTL_TRANSACT_REQ& request)
{
    std::unique_lock lock(link_mutex_);
    link_changed_.wait(lock, [this] { return link_ != Link::Hangs; });
    // A server closes the files of a PC that it lost.
    if (link_ == Link::Works || request.Kind == FspFsctlTransactCloseKind) {
        return STATUS_SUCCESS;
    }
    if (!is_share_) {
        return STATUS_DEVICE_NOT_CONNECTED;
    }
    return request.Kind == FspFsctlTransactCreateKind ? STATUS_BAD_NETWORK_PATH
                                                      : STATUS_NETWORK_NAME_DELETED;
}

bool Drive::refuses(const FSP_FSCTL_TRANSACT_REQ& request) const
{
    if (!write_protected_) {
        return false;
    }
    switch (request.Kind) {
    case FspFsctlTransactCreateKind:
        // `Create` refuses a new file, which only it can tell from an open.
        return (request.Req.Create.CreateOptions & FILE_DELETE_ON_CLOSE) != 0;
    case FspFsctlTransactOverwriteKind:
    case FspFsctlTransactWriteKind:
    case FspFsctlTransactSetInformationKind:
    case FspFsctlTransactSetEaKind:
    case FspFsctlTransactSetVolumeInformationKind:
    case FspFsctlTransactSetSecurityKind:
        return true;
    default:
        return false;
    }
}

void Drive::pace(Disk::Clock::time_point came, const FSP_FSCTL_TRANSACT_REQ& request,
    const FSP_FSCTL_TRANSACT_RSP& response)
{
    const std::uint64_t result = response.IoStatus.Information;
    switch (request.Kind) {
    case FspFsctlTransactReadKind:
        if (result > 0) {
            disk_.read(came, {request.Req.Read.UserContext, request.Req.Read.Offset}, result);
        }
        break;
    case FspFsctlTransactWriteKind:
        if (result > 0) {
            disk_.write(came, {request.Req.Write.UserContext, request.Req.Write.Offset}, result);
        }
        break;
    case FspFsctlTransactCreateKind:
        // Also a file that was not found costs an open.
        if (NT_SUCCESS(static_cast<NTSTATUS>(response.IoStatus.Status)) && result == FILE_CREATED) {
            disk_.change(came);
        } else {
            disk_.open(came);
        }
        break;
    case FspFsctlTransactQueryDirectoryKind:
        disk_.open(came);
        break;
    case FspFsctlTransactOverwriteKind:
        disk_.change(came);
        break;
    case FspFsctlTransactCleanupKind:
        if (request.Req.Cleanup.Delete) {
            disk_.change(came);
        }
        break;
    case FspFsctlTransactSetInformationKind: {
        constexpr UINT32 rename = 10;
        constexpr UINT32 rename_ex = 65;
        const UINT32 kind = request.Req.SetInformation.FileInformationClass;
        if (kind == rename || kind == rename_ex) {
            disk_.change(came);
        }
        break;
    }
    default:
        break;
    }
}

void Drive::read(const Node* node, std::uint64_t offset, std::span<std::byte> out)
{
    std::uint32_t number = 0;
    std::vector<Range> right;
    {
        const std::lock_guard guard(mutex_);
        number = node->number;
        right = node->right.within(offset, offset + out.size());
    }
    // What was never written, or written wrong, reads as zeros, which no file
    // of the catalog holds. So a program that compares sees the damage.
    std::ranges::fill(out, std::byte{0});
    for (const Range& range : right) {
        content::fill(number, range.begin,
            out.subspan(range.begin - offset, range.end - range.begin));
    }
}

void Drive::check(Node* node, std::uint64_t offset, std::span<const std::byte> data)
{
    if (data.empty()) {
        return;
    }
    std::uint32_t before = 0;
    {
        const std::lock_guard guard(mutex_);
        before = node->number;
    }
    // A piece too short to say its file is taken for more of the same one.
    const std::uint32_t number = content::identify(offset, data).value_or(before);
    const FileSet* set = catalog_.find(number);
    std::optional<std::size_t> wrong = 0;
    if (set) {
        // An unbuffered write ends at a whole sector and the file is cut
        // later, so bytes past the end of the original are no damage. When
        // they stay, the report sees the wrong size.
        const std::uint64_t size = set->size(number);
        const std::uint64_t left = size - (std::min)(size, offset);
        data = data.first(static_cast<std::size_t>((std::min)(left, std::uint64_t{data.size()})));
        wrong = content::first_difference(number, offset, data);
    }

    const std::lock_guard guard(mutex_);
    node->received = true;
    if (set && number != node->number) {
        // The bytes of another file replace those there, so what is left of
        // the earlier file is wrong.
        node->right.clear();
        node->number = number;
    }
    const std::uint64_t right = offset + wrong.value_or(data.size());
    node->right.add(offset, right);
    if (wrong) {
        node->right.remove(right, offset + data.size());
        ++damaged_writes_;
        if (damages_.size() < LISTED_DAMAGES) {
            damages_.push_back({Tree::path(node), right});
        }
    }
}
