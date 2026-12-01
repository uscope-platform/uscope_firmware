// R5_0 application: the periodic tasks. Entry point, called from xil-crt0.S
// once the CPU, MPU, caches and C runtime are set up.
//
// The scheduler runs the tasks from TTC3's 1 ms tick, in interrupt context;
// the event loop is the background, serving Linux's messages in between. The
// loop kicks the LPD watchdog every time the tick (or anything else) wakes
// it: if it stops going round for watchdog_ms, the firmware panics. It also
// watches R5_1's heartbeat, and tells Linux when R5_1 stalls for
// r5_1_timeout_ms.
//
// For now the tasks are a test load: three tasks that each busy-wait a set
// time, so the scheduler's timing can be checked from Linux (shm_echo stats,
// reset, load):
//
//   type 0x100  SCHED_STATS  no data. Reply: data[0] task count, data[1]
//                            overruns, data[2..4] whole tick runs, last ns,
//                            max ns, then per task runs, last ns, max ns and
//                            its name, 16 bytes NUL-padded (7 words a task)
//   type 0x101  SCHED_RESET  no data: clear the statistics. Reply: no data
//   type 0x102  SCHED_LOAD   data[0] task index, data[1] busy time in us: how
//                            long that task now runs. Reply: no data; a bad
//                            index is ignored
//
// and a watchdog test (shm_echo hang):
//
//   type 0x103  HANG         data[0] 0: this handler spins forever, starving
//                            the event loop; no reply. data[0] 1: task
//                            data[1] spins forever from its next run. Reply:
//                            no data; a bad index is ignored. Either way the
//                            watchdog expires watchdog_ms later.

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "event_loop.hpp"
#include "scheduler.hpp"
#include "tcm.h"
#include "ttc.h"

namespace {

constexpr std::uint32_t MSG_SCHED_STATS = 0x100;
constexpr std::uint32_t MSG_SCHED_RESET = 0x101;
constexpr std::uint32_t MSG_SCHED_LOAD = 0x102;
constexpr std::uint32_t MSG_HANG = 0x103;

constexpr std::uint32_t HANG_LOOP = 0;      // HANG data[0]: in the event loop
constexpr std::uint32_t HANG_TASK = 1;      // in a scheduler task

// Watchdog timeout: the event loop must go round at least this often
constexpr std::uint32_t watchdog_ms = 100;

// R5_1 stalls when its event loop does not go round for this long
constexpr std::uint32_t r5_1_timeout_ms = 100;

constexpr std::size_t name_bytes = 16;      // task name in a stats reply
constexpr std::size_t words_per_task = 3 + name_bytes / 4;

// A test task: busy-waits `busy_us` every time it runs, or forever once
// `hang` is set
struct Load {
    volatile std::uint32_t busy_us;
    volatile bool hang;
};

Load loads[] = {{100, false}, {300, false}, {500, false}};

constexpr std::size_t n_loads = sizeof(loads) / sizeof(loads[0]);

// Spin until the watchdog stops the core
[[noreturn]] void spin_forever()
{
    for (;;)
        __asm__ volatile("" ::: "memory");
}

TCM_CODE void busy_task(void *ctx)
{
    Load &load = *static_cast<Load *>(ctx);
    const std::uint32_t counts = load.busy_us * (TTC_CLK_HZ / 1'000'000);
    const std::uint32_t start = ttc_now();

    if (load.hang)
        spin_forever();
    while (ttc_now() - start < counts)
        ;
}

uscope::Scheduler sched;

void put_stats(volatile std::uint32_t *out, const uscope::Scheduler::Stats &s)
{
    out[0] = s.runs;
    out[1] = ttc_counts_to_ns(s.last);
    out[2] = ttc_counts_to_ns(s.max);
}

// SCHED_STATS: everything the scheduler measured
void sched_stats(volatile ipc_message &msg, std::size_t capacity, void *)
{
    const std::size_t n = sched.task_count();
    const std::size_t words = 5 + n * words_per_task;
    volatile std::uint32_t *out = msg.message_data;

    if (words * 4 > capacity) {
        msg.message_size = 0;
        return;
    }

    out[0] = n;
    out[1] = sched.overruns();
    put_stats(&out[2], sched.tick_stats());

    for (std::size_t i = 0; i < n; i++) {
        volatile std::uint32_t *task = &out[5 + i * words_per_task];
        char name[name_bytes] = {};
        const char *src = sched.task_name(i);

        put_stats(task, sched.task_stats(i));
        if (src)
            std::strncpy(name, src, name_bytes - 1);
        for (std::size_t w = 0; w < name_bytes / 4; w++) {
            std::uint32_t word;
            std::memcpy(&word, &name[w * 4], 4);
            task[3 + w] = word;
        }
    }
    msg.message_size = words * 4;
}

// SCHED_RESET: clear the statistics
void sched_reset(volatile ipc_message &msg, std::size_t, void *)
{
    sched.reset_stats();
    msg.message_size = 0;
}

// SCHED_LOAD: change how long a test task busy-waits
void sched_load(volatile ipc_message &msg, std::size_t, void *)
{
    const std::uint32_t index = msg.message_data[0];

    if (msg.message_size >= 8 && index < n_loads)
        loads[index].busy_us = msg.message_data[1];
    msg.message_size = 0;
}

// HANG: make the event loop or a task hang, for the watchdog to catch
void hang(volatile ipc_message &msg, std::size_t, void *)
{
    const std::uint32_t where = msg.message_size >= 4 ? msg.message_data[0] : HANG_LOOP;

    if (where == HANG_LOOP)
        spin_forever();

    const std::uint32_t index = msg.message_data[1];

    if (where == HANG_TASK && msg.message_size >= 8 && index < n_loads)
        loads[index].hang = true;
    msg.message_size = 0;
}

} // namespace

int main()
{
    uscope::EventLoop loop;

    // Optional: what a version request (type 0, IPC_MSG_VERSION) answers.
    // Without it, the loop answers with the git commit of this build.
    //   loop.set_version("my application 1.0");

    // Test load: 1 ms, 10 ms and 100 ms tasks, the slow ones on ticks of
    // their own (offsets 1 and 5)
    sched.add_task(busy_task, 1, &loads[0], 0, "fast 1ms");
    sched.add_task(busy_task, 10, &loads[1], 1, "medium 10ms");
    sched.add_task(busy_task, 100, &loads[2], 5, "slow 100ms");

    loop.on_message(MSG_SCHED_STATS, sched_stats);
    loop.on_message(MSG_SCHED_RESET, sched_reset);
    loop.on_message(MSG_SCHED_LOAD, sched_load);
    loop.on_message(MSG_HANG, hang);

    // On expiry: panic, with a crash record (WDT_ACTION_IRQ, the default),
    // or WDT_ACTION_RESET for the PMU's reset, which also catches code stuck
    // with IRQs masked
    loop.set_watchdog(watchdog_ms, WDT_ACTION_IRQ);

    // Watch R5_1 (supervisor.hpp). When it stalls, the supervisor tells
    // Linux, which reports R5_1 to remoteproc as crashed. A handler to run
    // first, on R5_0, e.g. to put the PL in a safe state:
    //   loop.supervise_r5_1(r5_1_timeout_ms, on_r5_1_stall, &state);
    loop.supervise_r5_1(r5_1_timeout_ms);

    sched.start();
    loop.run();
}
