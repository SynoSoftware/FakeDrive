// A physical disk: how fast it answers, for all the drives on it together.
//
// It works on a number of requests at once. Each first waits, as a hard disk
// moves its head or a network carries the question, and those waits overlap.
// Then its bytes go one after another through the single channel, whose width
// is the bandwidth. So more requests at once help a program until either limit
// is reached, as on a real disk.
#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Speed {
    // Bytes per second; 0 is no limit.
    std::uint64_t read = 0;
    std::uint64_t write = 0;
    // Requests per second when the disk is given all it can work on at once;
    // 0 is no limit. One request takes `at_once / iops` seconds.
    std::uint64_t iops = 0;
    std::uint32_t at_once = 32;
    // Only a request that does not go on where the last one ended waits. One a
    // little further or back in the same file goes on too, because a disk sorts
    // the requests it has.
    bool seek = false;
    // The wait for each open and each page of a folder's list.
    std::chrono::microseconds open{};
    // The wait for each create, rename and delete.
    std::chrono::microseconds change{};
    // Creates, renames and deletes per second, which it makes one after
    // another, as a server does for one PC; 0 is no limit.
    std::uint64_t changes = 0;
    // Names wait behind the bytes that are on their way, as on one network
    // connection.
    bool line = false;
    // Windows keeps the files in memory, as it does for a real disk. A write
    // then reaches the disk after the program has gone on.
    bool cache = false;

    bool limited() const;
};

// The usual speed of `ssd`, `nvme`, `usb`, `hdd` or `network`.
std::optional<Speed> speed_of(std::wstring_view type);

// What a disk did up to a moment.
struct Work {
    std::uint64_t read = 0;
    std::uint64_t written = 0;
    // The reads and writes, and the opens, creates, renames and deletes.
    std::uint64_t transfers = 0;
    std::uint64_t names = 0;
    // How long bytes went through the channel.
    std::chrono::nanoseconds channel{};
    // How long requests waited before that, added up over all of them.
    std::chrono::nanoseconds waits{};
    // How long requests were with the disk, added up over all of them.
    std::chrono::nanoseconds given{};

    Work operator-(const Work& earlier) const;
};

class Disk {
public:
    using Clock = std::chrono::steady_clock;

    // `drives` names the drives on it.
    Disk(std::wstring drives, const Speed& speed);

    const std::wstring& drives() const { return drives_; }
    const Speed& speed() const { return speed_; }
    Work work() const;
    // From the first transfer to the answer of the last.
    Clock::duration active() const;

    // `offset` in the file `file`, which is any number that tells the files on
    // the disk apart.
    struct Place {
        std::uint64_t file = 0;
        std::uint64_t offset = 0;

        bool operator==(const Place&) const = default;
    };

    // Each of these returns when the disk would be done with a request that
    // came at `came`.
    void read(Clock::time_point came, Place from, std::uint64_t bytes);
    void write(Clock::time_point came, Place to, std::uint64_t bytes);
    void open(Clock::time_point came);
    void change(Clock::time_point came);

private:
    // Room for one request.
    struct Slot {
        // When the disk was, or will be, done with the last request here.
        Clock::time_point done{};
        // When the program got the answer, which is later, because Windows
        // wakes a thread late. Empty while it waits.
        std::optional<Clock::time_point> answered = Clock::time_point{};
    };

    // Each takes the lock and gives it up while it waits.
    void transfer(std::unique_lock<std::mutex> lock, Clock::time_point came, Place place,
        std::uint64_t bytes, std::uint64_t rate);
    void name(Clock::time_point came, Clock::duration wait, Clock::duration change);
    void serve(std::unique_lock<std::mutex> lock, Clock::time_point came, Clock::duration wait,
        Clock::duration transfer);
    // Waits until `done`, when `slot` is done with the request that came at `came`.
    void answer(std::unique_lock<std::mutex> lock, Slot& slot, Clock::time_point came,
        Clock::time_point done);
    // When `slot` starts on a request that came at `came`.
    static Clock::time_point start(const Slot& slot, Clock::time_point came);
    // The slot for a request that came now.
    Slot& pick();

    const std::wstring drives_;
    const Speed speed_;
    // Guards everything below.
    mutable std::mutex mutex_;
    Work work_;
    std::optional<Clock::time_point> first_;
    Clock::time_point last_{};
    std::vector<Slot> slots_;
    Clock::time_point channel_free_{};
    Clock::time_point changes_free_{};
    // Where the last transfer ended.
    Place end_;
};
