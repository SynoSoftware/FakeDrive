#include "disk.h"

#include <windows.h>

#include <algorithm>
#include <utility>

using namespace std::chrono_literals;

namespace {

constexpr std::uint64_t MB = 1'000'000;

void wait_until(std::chrono::steady_clock::time_point time)
{
    using Ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>;
    const auto left = std::chrono::duration_cast<Ticks>(time - std::chrono::steady_clock::now());
    if (left.count() <= 0) {
        return;
    }
    // `Sleep` can be 15 milliseconds late.
    thread_local const HANDLE timer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    // Windows takes a negative time as one from now.
    const LARGE_INTEGER due{.QuadPart = -left.count()};
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    WaitForSingleObject(timer, INFINITE);
}

} // namespace

bool Speed::limited() const
{
    return read > 0 || write > 0 || iops > 0 || open > 0us || change > 0us || changes > 0;
}

std::optional<Speed> speed_of(std::wstring_view type)
{
    if (type == L"ssd") {
        return Speed{.read = 550 * MB, .write = 500 * MB, .iops = 90'000, .at_once = 8};
    }
    if (type == L"nvme") {
        return Speed{.read = 3'000 * MB, .write = 1'050 * MB, .iops = 320'000, .at_once = 32};
    }
    if (type == L"usb") {
        return Speed{.read = 150 * MB, .write = 30 * MB, .iops = 1'500, .at_once = 1, .change = 5ms};
    }
    if (type == L"hdd") {
        return Speed{.read = 180 * MB, .write = 180 * MB, .iops = 100, .at_once = 1, .seek = true,
            .change = 1ms};
    }
    if (type == L"network") {
        return Speed{.read = 112 * MB, .write = 112 * MB, .at_once = 64, .open = 500us,
            .change = 500us, .changes = 850, .line = true};
    }
    return std::nullopt;
}

Work Work::operator-(const Work& earlier) const
{
    return {
        .read = read - earlier.read,
        .written = written - earlier.written,
        .transfers = transfers - earlier.transfers,
        .names = names - earlier.names,
        .channel = channel - earlier.channel,
        .waits = waits - earlier.waits,
        .given = given - earlier.given,
    };
}

Disk::Disk(std::wstring drives, const Speed& speed)
    : drives_(std::move(drives))
    , speed_(speed)
    , slots_(speed.at_once)
{
}

Work Disk::work() const
{
    const std::lock_guard guard(mutex_);
    return work_;
}

Disk::Clock::duration Disk::active() const
{
    const std::lock_guard guard(mutex_);
    return first_ ? last_ - *first_ : Clock::duration{};
}

void Disk::read(Clock::time_point came, Place from, std::uint64_t bytes)
{
    std::unique_lock lock(mutex_);
    work_.read += bytes;
    transfer(std::move(lock), came, from, bytes, speed_.read);
}

void Disk::write(Clock::time_point came, Place to, std::uint64_t bytes)
{
    std::unique_lock lock(mutex_);
    work_.written += bytes;
    transfer(std::move(lock), came, to, bytes, speed_.write);
}

void Disk::open(Clock::time_point came)
{
    name(came, speed_.open, {});
}

void Disk::change(Clock::time_point came)
{
    constexpr std::uint64_t second = std::chrono::nanoseconds(1s).count();
    name(came, speed_.change,
        std::chrono::nanoseconds(speed_.changes > 0 ? second / speed_.changes : 0));
}

void Disk::name(Clock::time_point came, Clock::duration wait, Clock::duration change)
{
    std::unique_lock lock(mutex_);
    ++work_.names;
    if (wait == 0ns && change == 0ns && !speed_.line) {
        return;
    }
    Slot& slot = pick();
    auto done = start(slot, came);
    if (speed_.line) {
        done = (std::max)(done, channel_free_);
    }
    done += wait;
    if (change > 0ns) {
        done = (std::max)(done, changes_free_) + change;
        changes_free_ = done;
    }
    work_.waits += wait;
    answer(std::move(lock), slot, came, done);
}

void Disk::transfer(std::unique_lock<std::mutex> lock, Clock::time_point came, Place place,
    std::uint64_t bytes, std::uint64_t rate)
{
    constexpr std::uint64_t second = std::chrono::nanoseconds(1s).count();
    ++work_.transfers;
    if (!first_) {
        first_ = came;
    }
    constexpr std::uint64_t reach = 4 * 1024 * 1024;
    const bool goes_on = place.file == end_.file
        && (std::max)(place.offset, end_.offset) - (std::min)(place.offset, end_.offset) <= reach;
    end_ = {place.file, place.offset + bytes};
    std::chrono::nanoseconds wait{};
    if (speed_.iops > 0 && !(speed_.seek && goes_on)) {
        wait = std::chrono::nanoseconds(speed_.at_once * second / speed_.iops);
    }
    serve(std::move(lock), came, wait, std::chrono::nanoseconds(rate > 0 ? bytes * second / rate : 0));
    const std::lock_guard guard(mutex_);
    last_ = Clock::now();
}

void Disk::serve(std::unique_lock<std::mutex> lock, Clock::time_point came, Clock::duration wait,
    Clock::duration transfer)
{
    Slot& slot = pick();
    auto done = start(slot, came) + wait;
    if (transfer > 0ns) {
        done = (std::max)(done, channel_free_) + transfer;
        channel_free_ = done;
    }
    work_.waits += wait;
    work_.channel += transfer;
    answer(std::move(lock), slot, came, done);
}

void Disk::answer(std::unique_lock<std::mutex> lock, Slot& slot, Clock::time_point came,
    Clock::time_point done)
{
    slot = {.done = done, .answered = std::nullopt};
    lock.unlock();
    wait_until(done);

    lock.lock();
    const auto now = Clock::now();
    work_.given += now - came;
    // Another request can have taken the slot already.
    if (slot.done == done) {
        slot.answered = (std::max)(now, done);
    }
}

Disk::Clock::time_point Disk::start(const Slot& slot, Clock::time_point came)
{
    // The time that Windows lost is not the program's, so the request counts
    // as come that much earlier. That keeps the speed right over many requests.
    const auto begin = slot.answered ? came - (*slot.answered - slot.done) : slot.done;
    return (std::max)(begin, slot.done);
}

Disk::Slot& Disk::pick()
{
    // The one that was answered last, so that a program with few requests at
    // once keeps to a few slots. When all wait, the one that is done first.
    const auto later = [](const Slot& a, const Slot& b) {
        if (a.answered && b.answered) {
            return *a.answered < *b.answered;
        }
        return a.answered || b.answered ? !a.answered : a.done > b.done;
    };
    return *std::ranges::max_element(slots_, later);
}
