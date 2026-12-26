// Whole drives of the usual kinds: the speed of the disk, and the file system,
// size and label that its drives get when no setting says otherwise.
#pragma once

#include "disk.h"
#include "drive.h"

#include <optional>
#include <string_view>

struct Profile {
    Speed speed;
    // Without a name and without files.
    DriveOptions drive;
};

// The profile with this name, such as `usb-stick`. README.md lists them.
std::optional<Profile> profile_of(std::wstring_view name);
