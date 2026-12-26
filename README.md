# FakeDrive

Windows drives that hold no data, to test a program that copies, moves or
deletes files. A test with 3 million files or with 10 TB then writes nothing to
a real drive.

- **Reading:** the bytes of each file are calculated.
- **Writing:** each byte is checked and thrown away. A drive keeps only the
  names, sizes and dates, and which parts of a file are right.

## Use

Install [WinFsp](https://winfsp.dev) with its **Core** and **Developer** parts.
Visual Studio must have the C++ compiler.

```powershell
pwsh ./build.ps1
pwsh ./check.ps1
```

`check.ps1` copies between two fake drives with robocopy, breaks the copy in
three ways, and expects each to be seen. Then it measures the speeds it set, and
checks a FAT32 drive, a write-protected one and a pair to bring in step.

```powershell
build\fakedrive.exe '@four-disks.txt'
```

This starts the four disks that [four-disks.txt](four-disks.txt) describes. Copy
between their drives with any program. Once a second, the window shows for each
disk:

| Column | Meaning |
| --- | --- |
| Read, Write | megabytes per second |
| Requests/s | reads and writes per second |
| Names | how many opens, creates, renames and deletes |
| At once | how many requests the programs gave the disk at the same time |
| Bandwidth | how much of the disk's bandwidth they used |
| IOPS | how much of its requests per second they used |

A copy that fills a disk brings one of the last two near 100 %.

Enter prints the averages and what each drive received. `quit` ends the program,
with exit code 0 when every file is right, and 1 when one is wrong or missing.
Without arguments it prints all settings.

Three commands break the way to a drive while a program works with it:

| Command | The drive |
| --- | --- |
| `away T:` | is gone, as when its cable is pulled: every call fails at once |
| `hang T:` | does not answer: every call waits for the next command |
| `back T:` | works again, with the files that it had |

A letter that is away answers "the device is not connected". A share answers
"the network path was not found" to an open, and "the network name is no longer
available" to every other call. Windows cannot cancel a call to a drive that
hangs, so a program that tries to waits too.

## Speed

Each `disk` has a speed, which all drives on it share, as two partitions do. It
is as fast as the PC, unless a setting makes it slower:

```powershell
build\fakedrive.exe disk type=ssd S: files=100000 T: disk type=usb write=10M U:
```

| `type=` | read | write | `iops` | `at_once` | `seek` | `open` | `change` | `changes` | `line` |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `ssd` | 550 MB/s | 500 MB/s | 90000 | 8 | no | 0 | 0 | no limit | no |
| `nvme` | 3000 MB/s | 1050 MB/s | 320000 | 32 | no | 0 | 0 | no limit | no |
| `usb` | 150 MB/s | 30 MB/s | 1500 | 1 | no | 0 | 5 ms | no limit | no |
| `hdd` | 180 MB/s | 180 MB/s | 100 | 1 | yes | 0 | 1 ms | no limit | no |
| `network` | 112 MB/s | 112 MB/s | no limit | 64 | no | 0.5 ms | 0.5 ms | 850 | yes |

These are round numbers for a usual disk of each kind, not measurements of one,
except `network`, which follows a NAS with hard disks behind 1 Gbit/s (below).
Settings after `type` change them. `ssd` is a SATA drive. `nvme` has the rated
bandwidth of a Toshiba XG5 with 512 GB, and the requests per second of the XG5-P,
because Toshiba gives none for the XG5.

A program can give a disk any number of requests. The disk works on `at_once` of
them at the same time, and the others wait. Each takes
`at_once / iops` seconds, and its bytes then share the bandwidth with the other
requests. So a program that sends one request at a time gets only a part of the
`iops`, as on a real disk. With 8 at once, `ssd` answers 11,250 requests a second
one after another and 90,000 with 8 or more, where Samsung rates its 870 EVO at
13,000 with 1 waiting and 98,000 with 32.

WinFsp gives a drive the writes to one file one after another. It does the same
with the reads of a file that a program, such as a virus scanner, has mapped into
memory. So `at_once` counts for work on several files, and a single large file is
copied as if by a program that sends one request at a time.

`changes` is how many files a second a server creates, renames and deletes, one
after another. With `line=yes`, an open or a create waits behind the bytes that
are on their way, as on one network connection.

`cache=yes` lets Windows keep the files in memory, as it does for a real disk.
Without it, a copy through Windows' own functions can look up to twice as slow
as on a real hard disk. A program can then end while Windows still keeps its
bytes in memory. So before fakedrive prints what arrived, it makes Windows write
them to the drive, and that takes the time that the disk needs for them.

When another program, such as a virus scanner, reads files on these drives, the
table counts its requests with the others.

What this leaves out: the write cache of a disk, a USB stick that slows down
when it gets hot or full, and a network that sends and receives at the same time.
The PC must also calculate and check each byte, so it cannot act as a disk that
is faster than its own processor allows. To compare numbers of threads for a very
fast SSD, make it slower in proportion: a tenth of its bandwidth and `iops`.

### Against real drives

Measured on 2026-12-25 with the same files and the same copy program.

| 4,000 files of 1 to 3 KB to a NAS | real | `type=network cache=yes` |
| --- | ---: | ---: |
| 4 at once | 432 files/s | 448 |
| 8 at once | 597 to 651 | 722 |
| 16 at once | 805 to 818 | 800 |
| 64 at once | 851 to 868 | 797 |
| 16 at once, beside a large file with 256 KB on its way | 588, and 78 MB/s | 763, and 88 MB/s |
| 64 at once, beside a large file with 512 KB on its way | 734, and 83 MB/s | 731, and 96 MB/s |

- **What it does not show:** Windows sends a real server many pieces of one file
  at once, and small files beside it then drop to about 50 a second. WinFsp takes
  the writes to one file one after another, so here they keep most of their speed.
- **An SSD:** 2,000 such files, NTFS to a real NVMe SSD, 4, 8 and 16 at once: 8
  was fastest on both. The fake one copied about 2,000 files a second and the real
  one 3,200, because WinFsp costs the processor more than NTFS does. Compare two
  programs on it, but do not read its files a second as an SSD's.

- **Large files on an SSD:** the rated write speed holds only while the drive's own
  fast cache has room. The nearly full NVMe SSD of the laptop above copied a file
  of 1,600 MiB onto itself at about 370 MB/s, so `type=nvme write=350M` is closer
  to it than `type=nvme`.

## Profiles

A profile is a whole drive of a usual kind: the speed of its disk, and the file
system, size and label of its drives.

```powershell
build\fakedrive.exe disk profile=nvme S: files=100000 disk profile=usb-stick T: disk profile=nas \\nas\media
```

| `profile=` | speed | file system | size | label |
| --- | --- | --- | ---: | --- |
| `nvme` | as `type=nvme` | NTFS | 512 GB | System |
| `ssd` | as `type=ssd` | NTFS | 1 TB | Data |
| `hdd` | as `type=hdd` | NTFS | 4 TB | Archive |
| `portable-hdd` | 120 MB/s, 80 jumps a second, 1 at once, `change` 2 ms | NTFS | 2 TB | Backup |
| `portable-ssd` | read 1000 MB/s, write 900 MB/s, `iops` 40000, 8 at once | exFAT | 1 TB | Portable |
| `usb-stick` | as `type=usb` | FAT32 | 32 GB | USB |
| `sd-card` | read 90 MB/s, write 60 MB/s, `iops` 500, 1 at once, `change` 5 ms | exFAT | 128 GB | SD |
| `nas` | as `type=network` | NTFS | 8 TB | NAS |
| `remote-share` | 2.5 MB/s, `open` and `change` 30 ms, `changes` 30, 64 at once, `line` | NTFS | 2 TB | Office |

These too are round numbers for a usual drive of each kind, not measurements of
one. `remote-share` is a server behind a line of 20 Mbit/s. Settings after the
profile change it, for the disk or for one drive:

```powershell
build\fakedrive.exe disk profile=usb-stick write=8M T: format=exfat capacity=64G
```

Give `nas` and `remote-share` a share name such as `\\nas\media`. With a letter
they have the speed of a network, but Windows calls them a local drive.

## File system

`format=` after a drive gives it the rules of that file system, as Windows
keeps them. A drive without it has no such rules and calls itself `FAKEDRIVE`.

| | `ntfs` | `fat32` | `exfat` |
| --- | --- | --- | --- |
| Largest file | no limit | 4 GiB less 1 byte | no limit |
| Date modified | exact | rounded up to 2 s | cut to 10 ms |
| Date created | exact | cut to 10 ms | cut to 10 ms |
| Date accessed | exact | the day | cut to 2 s |
| Cluster | 4 KB | 4 KB up to 8 GB, then 8 KB, 16 KB, and 32 KB above 32 GB | 4 KB up to 256 MB, 32 KB up to 32 GB, 128 KB above |
| Access rights | kept | none | none |
| Delete or rename with POSIX semantics | works | error 87 | error 87 |

- **The largest file:** a file that grows past it gets "disk full", which is what
  FAT32 answers on Windows. A program that does not ask for the file system first
  sees that error after 4 GiB of work.
- **Dates:** the offered files have a part of a second in their dates, as real
  files have. So a copy to `fat32` gets a date up to 2 seconds later than its
  original, and a program that compares dates exactly takes it for another file.
- **Clusters:** a file takes whole clusters, so 1,000 files of 1 KB take about
  130 MB of a large exFAT card.
- **POSIX semantics:** a program that deletes with `FileDispositionInfoEx` gets
  "invalid parameter" and must delete the older way, which refuses a read-only
  file. For FAT32 that is what the source of Microsoft's driver does. For exFAT
  it is taken to be the same, and is not checked.
- **Not kept:** FAT32 keeps its dates in local time, so they move by an hour with
  daylight saving time. The fake one does not do that.

`protected=yes` makes a drive refuse every change with "the media is write
protected", as an SD card with its lock switch set. `label=` sets its name.

`file_index=no` makes a drive give every file and folder the file index 0. Some
drives that programs make do that, and a program that tells two files apart by
their index must then find another way.

## Two drives to bring in step

A program that synchronizes needs two drives that hold nearly the same files.

```powershell
build\fakedrive.exe disk profile=nvme S: files=10000 folders=100 disk profile=usb-stick T: like=S: missing=5% outdated=5% files=200
```

- **`like=S:`** T: holds the files of S: from the start, as after an earlier
  copy.
- **`missing=5%`** Of those files, 5 in 100 are not there.
- **`outdated=5%`** Another 5 in 100 are older versions: the same name, other
  bytes, and a date one day earlier.
- **`files=200`** Its own files are ones that S: does not have. They lie in the
  same folders.

Such a drive is right, and the exit code 0, only when it holds every file of
the other drive. The report says how many files arrived, so it shows a program
that copied more than the missing and outdated ones. With 40 files, robocopy
copied the 8 that it had to, and the drive was right.

To test the other direction, where the target holds the newer files, bring S:
in step with T:. The exit code is then 1 whatever the program does, because T:
still lacks files of S:. Read the line of S: in the report: it says how many
older versions the program wrote over the newer files.

## How the check works

Each 16 bytes of a file hold its number, the mark `0BADF00D` and their position
in the file. So the drive that receives them sees bytes that are damaged, that
belong to another file, or that are at the wrong place. What is missing or wrong
reads back as zeros, so a program that compares the two files sees it too.

The last piece of a file must be long enough to say which file it is. So a size
can be up to 7 bytes larger than asked: 4097 becomes 4104.

A file with another name or date than its original is listed but is no fault,
because a program can do that on purpose. A date is the same when the file
system of the drive cannot keep it more exactly.

## What it does not do yet

- Lock a file on command. A full drive works already: give it a small
  `capacity`.
- Links, sparse files and alternate data streams.

## What Windows and programs see

A fake drive acts as its profile says, but a program cannot ask it everything
that it can ask a real drive. Measured on 2026-12-25:

| A program asks | A fake letter answers | A fake share answers |
| --- | --- | --- |
| The kind of drive | a local, fixed drive | a network drive |
| The file system, label, size and cluster | as set | as set |
| Which disk it is on, and whether that is an SSD, a USB drive or a hard disk | error 1005 | not asked |
| The volume name of a file (`\\?\Volume{...}`) | error 1005 | error 3 |
| The path of a file with its letter or server | error 1005 | `\\?\UNC\server\share\...` |
| The 128-bit number of a file | error 87, as FAT32 and exFAT | error 87 |
| The streams of a file | error 87 | error 87 |

- **The kind of disk:** no setting can change that answer, so a program cannot
  choose its plan for a USB stick or a hard disk by it. Gozler takes a letter
  for a disk of an unknown kind and of its own: 16 files at once, and a search
  for the best number. It takes the shares of one server, such as `\\disk1\a`
  and `\\disk1\b`, for one disk on the network. pSyCo takes a volume that does
  not answer for a hard disk: 1 file at once.
- **The volume name:** a program that needs it cannot work with a fake letter.
  A drive named `\\.\S:` gets its letter from the Mount Manager of Windows, which
  gives a volume name. That needs a window that runs as administrator, and is
  not tested yet.
- **NTFS:** a drive with `format=ntfs` calls itself NTFS, but has no file table
  and no journal for a program that reads those.

## Licence

WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos,
<https://github.com/winfsp/winfsp>. It is under the GPLv3, with an exception for
open source programs. FakeDrive is for use on our own PCs; to publish it, first
give it an open source licence.
