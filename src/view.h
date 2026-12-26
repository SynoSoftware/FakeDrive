// The disks on the screen: how they are set, how much they do now, and how
// much of their speed the programs used.
#pragma once

#include "disk.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class View {
public:
    using Disks = std::vector<std::unique_ptr<Disk>>;

    // `disks` must outlive it.
    explicit View(const Disks& disks);

    void print_settings() const;
    // Averages from the first transfer of each disk to its last.
    void print_averages() const;

    // Shows what the disks do, once a second, when the output is a window.
    void start();
    // Keeps the view still while the caller prints.
    std::unique_lock<std::mutex> hold();

private:
    void run(std::stop_token stop);

    const Disks& disks_;
    std::mutex screen_;
    std::condition_variable_any tick_;
    // Something was printed below the last table, so the next one starts anew.
    bool moved_ = true;
    // Last, so that it ends before what it uses.
    std::jthread thread_;
};
