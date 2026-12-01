// scheduler.hpp - periodic tasks on a 1 ms tick (TTC3)
//
// A cyclic executive: every millisecond the tick interrupt runs the tasks
// that are due, one after the other. A task has a period in ticks (1, 10,
// 100 ms or any other) and an offset, so slow tasks can be spread over
// different ticks instead of all landing on the same one:
//
//     void current_loop(void *ctx) { ... }        // every 1 ms
//     void speed_loop(void *ctx) { ... }          // every 10 ms
//     void housekeeping(void *ctx) { ... }        // every 100 ms
//
//     int main()
//     {
//         uscope::EventLoop loop;
//         uscope::Scheduler sched;
//
//         sched.add_task(current_loop, 1, nullptr, 0, "current");
//         sched.add_task(speed_loop, 10, nullptr, 1, "speed");
//         sched.add_task(housekeeping, 100, nullptr, 5, "housekeeping");
//         sched.start();
//         loop.run();                             // background: IPI messages
//     }
//
// Tasks run in the tick interrupt, but in System mode with IRQs unmasked
// (irq_run_nested()), on the System stack: interrupts of a higher priority
// than the tick's preempt them. Everything due in one tick must finish within the tick, or the next one is
// late: the scheduler counts that as an overrun. It times every task, and
// every tick as a whole, with TTC3's free-running counter (10 ns per count).
//
// Tasks must not call printf (the log has a single writer, the background)
// and share the System stack with the background they interrupted.
//
// Tasks are registered before start(); there is no heap, the table is fixed.

#ifndef USCOPE_SCHEDULER_HPP
#define USCOPE_SCHEDULER_HPP

#include <cstddef>
#include <cstdint>

namespace uscope {

class Scheduler {
public:
    using Task = void (*)(void *ctx);

    static constexpr std::size_t max_tasks = 16;
    static constexpr std::uint32_t tick_us = 1000;

    // Durations in timestamp counts of 10 ns (ttc_counts_to_us() and
    // ttc_counts_to_ns() in ttc.h convert them)
    struct Stats {
        std::uint32_t runs;     // times it ran
        std::uint32_t last;     // duration of the last run
        std::uint32_t max;      // longest run since start or reset_stats()
    };

    Scheduler() = default;
    Scheduler(const Scheduler &) = delete;
    Scheduler &operator=(const Scheduler &) = delete;

    // Run `task(ctx)` every `period_ms` ticks, first at tick `offset_ms`
    // (0 to period_ms - 1). `name` is for reports, and must outlive the
    // scheduler. Before start() only. Returns false if the table is full or
    // the period or offset is invalid.
    bool add_task(Task task, std::uint32_t period_ms, void *ctx = nullptr,
                  std::uint32_t offset_ms = 0, const char *name = nullptr);

    // Start the tick. Needs nothing else first: it sets up the GIC itself.
    // The tasks run once IRQs are enabled, i.e. once EventLoop::run() has
    // started. Returns false if the timer could not be started.
    bool start(std::uint8_t priority = tick_priority);

    // Statistics, safe to read from the background
    std::size_t task_count() const { return n_tasks_; }
    const char *task_name(std::size_t i) const;
    Stats task_stats(std::size_t i) const;
    Stats tick_stats() const;               // all the tasks of one tick together
    std::uint32_t overruns() const;         // ticks that took a whole period or more
    void reset_stats();

    // Above the IPI interrupt (GIC_PRIO_DEFAULT), so a pending tick is
    // served first
    static constexpr std::uint8_t tick_priority = 0x80;

private:
    struct Entry {
        Task task;
        void *ctx;
        const char *name;
        std::uint32_t period;
        std::uint32_t countdown;    // ticks until it is due again
        Stats stats;
    };

    static void on_tick(void *self);
    static void run_tick(void *self);
    void tick();

    Entry tasks_[max_tasks] = {};
    std::size_t n_tasks_ = 0;
    Stats tick_stats_ = {};
    std::uint32_t overruns_ = 0;
    bool started_ = false;
};

} // namespace uscope

#endif // USCOPE_SCHEDULER_HPP
