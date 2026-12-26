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
three ways, and expects each to be seen. Then it measures the speeds it set.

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

## How the check works

Each 16 bytes of a file hold its number, the mark `0BADF00D` and their position
in the file. So the drive that receives them sees bytes that are damaged, that
belong to another file, or that are at the wrong place. What is missing or wrong
reads back as zeros, so a program that compares the two files sees it too.

The last piece of a file must be long enough to say which file it is. So a size
can be up to 7 bytes larger than asked: 4097 becomes 4104.

A file with another name or date than its original is listed but is no fault,
because a program can do that on purpose.

## What it does not do yet

- Lock a file on command. A full drive works already: give it a small
  `capacity`.
- Links, sparse files and alternate data streams.

Windows cannot ask a WinFsp drive which disk it is on and of which kind. So
Gozler takes each letter for a hard disk of its own. It takes the shares of one
server, such as `\\disk1\a` and `\\disk1\b`, for one disk on the network.

## Licence

WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos,
<https://github.com/winfsp/winfsp>. It is under the GPLv3, with an exception for
open source programs. FakeDrive is for use on our own PCs; to publish it, first
give it an open source licence.
