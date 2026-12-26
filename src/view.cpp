#include "view.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <limits>
#include <string>

using namespace std::chrono_literals;

namespace {

using Seconds = std::chrono::duration<double>;

constexpr double MB = 1e6;

std::wstring rate(std::uint64_t bytes)
{
    return bytes > 0 ? std::format(L"{:.0f} MB/s", bytes / MB) : L"no limit";
}

std::wstring describe(const Speed& speed)
{
    if (!speed.limited()) {
        return L"as fast as the PC";
    }
    std::wstring text = std::format(L"read {}, write {}", rate(speed.read), rate(speed.write));
    if (speed.iops > 0) {
        text += std::format(L", {} {} a second, {} at once", speed.iops,
            speed.seek ? L"jumps" : L"requests", speed.at_once);
    }
    if (speed.open > 0us) {
        text += std::format(L", open {} us", speed.open.count());
    }
    if (speed.change > 0us) {
        text += std::format(L", create or delete {} us", speed.change.count());
    }
    return text;
}

std::wstring percent(bool limited, Seconds used, Seconds of)
{
    return limited && of > 0s ? std::format(L"{:.0f} %", (std::min)(used / of, 1.0) * 100) : L"-";
}

void print_head()
{
    wprintf(L"%-4s  %-16s %10s %10s %10s %8s %8s %10s %6s\n", L"Disk", L"Drives", L"Read MB/s",
        L"Write MB/s", L"Requests/s", L"Names", L"At once", L"Bandwidth", L"IOPS");
}

// The work of a disk in `time`. The last two columns say how much of its two
// limits was used.
void print_row(std::size_t number, const Disk& disk, const Work& work, Seconds time)
{
    const Speed& speed = disk.speed();
    // A disk without a transfer has no time, and all its rates are 0.
    const double seconds = time > 0s ? time.count() : std::numeric_limits<double>::infinity();
    wprintf(L"%-4zu  %-16.16s %10.1f %10.1f %10.0f %8.0f %8.1f %10s %6s\n", number,
        disk.drives().c_str(), work.read / MB / seconds, work.written / MB / seconds,
        work.transfers / seconds, static_cast<double>(work.names), Seconds(work.given).count() / seconds,
        percent(speed.read > 0 || speed.write > 0, work.channel, time).c_str(),
        percent(speed.iops > 0, work.waits, time * speed.at_once).c_str());
}

bool can_draw()
{
    const HANDLE screen = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    return GetConsoleMode(screen, &mode)
        && SetConsoleMode(screen, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

} // namespace

View::View(const Disks& disks)
    : disks_(disks)
{
}

void View::print_settings() const
{
    for (std::size_t i = 0; i < disks_.size(); ++i) {
        const Disk& disk = *disks_[i];
        wprintf(L"Disk %zu  %-16s  %s\n", i + 1, disk.drives().c_str(),
            describe(disk.speed()).c_str());
    }
}

void View::print_averages() const
{
    wprintf(L"\nAverages, each from the first transfer to the last\n");
    print_head();
    for (std::size_t i = 0; i < disks_.size(); ++i) {
        print_row(i + 1, *disks_[i], disks_[i]->work(), disks_[i]->active());
    }
    for (std::size_t i = 0; i < disks_.size(); ++i) {
        wprintf(L"Disk %zu worked for %.2f s\n", i + 1, Seconds(disks_[i]->active()).count());
    }
    wprintf(L"\n");
}

void View::start()
{
    if (can_draw()) {
        thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
    }
}

std::unique_lock<std::mutex> View::hold()
{
    std::unique_lock lock(screen_);
    moved_ = true;
    return lock;
}

void View::run(std::stop_token stop)
{
    std::vector<Work> before;
    for (const auto& disk : disks_) {
        before.push_back(disk->work());
    }
    auto then = Disk::Clock::now();
    std::unique_lock lock(screen_);
    for (;;) {
        tick_.wait_for(lock, stop, 1s, [] { return false; });
        if (stop.stop_requested()) {
            return;
        }
        // Drawn above the line where the person types: save the cursor, go up,
        // and put it back at the end.
        const bool over = !moved_;
        if (over) {
            wprintf(L"\u001b7\u001b[%zuA\r", disks_.size() + 1);
        }
        const auto now = Disk::Clock::now();
        print_head();
        for (std::size_t i = 0; i < disks_.size(); ++i) {
            const Work work = disks_[i]->work();
            print_row(i + 1, *disks_[i], work - before[i], now - then);
            before[i] = work;
        }
        if (over) {
            wprintf(L"\u001b8");
        }
        moved_ = false;
        then = now;
        fflush(stdout);
    }
}
