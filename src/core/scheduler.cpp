// scheduler.cpp - periodic tasks on a 1 ms tick (TTC3)

#include "scheduler.hpp"

#include "gic.h"
#include "tcm.h"
#include "ttc.h"

namespace uscope {

namespace {

TCM_CODE void record(Scheduler::Stats &s, std::uint32_t duration)
{
    s.runs++;
    s.last = duration;
    if (duration > s.max)
        s.max = duration;
}

} // namespace

bool Scheduler::add_task(Task task, std::uint32_t period_ms, void *ctx,
                         std::uint32_t offset_ms, const char *name)
{
    if (started_ || !task || period_ms == 0 || offset_ms >= period_ms ||
        n_tasks_ == max_tasks)
        return false;

    tasks_[n_tasks_++] = {task, ctx, name, period_ms, offset_ms, {}};
    return true;
}

bool Scheduler::start(std::uint8_t priority)
{
    if (started_)
        return false;

    gic_init();
    if (ttc_tick_start(tick_us, on_tick, this, priority) != 0)
        return false;
    started_ = true;
    return true;
}

// The tick interrupt: run the tick with IRQs unmasked, so interrupts of a
// higher priority than the tick's preempt the tasks
TCM_CODE void Scheduler::on_tick(void *self)
{
    irq_run_nested(run_tick, self);
}

TCM_CODE void Scheduler::run_tick(void *self)
{
    static_cast<Scheduler *>(self)->tick();
}

// One tick: run what is due, time each task and the whole tick
TCM_CODE void Scheduler::tick()
{
    std::uint32_t start = ttc_now();
    std::uint32_t frame;

    for (std::size_t i = 0; i < n_tasks_; i++) {
        Entry &e = tasks_[i];

        if (e.countdown != 0) {
            e.countdown--;
            continue;
        }
        e.countdown = e.period - 1;

        std::uint32_t t0 = ttc_now();
        e.task(e.ctx);
        record(e.stats, ttc_now() - t0);
    }

    frame = ttc_now() - start;
    record(tick_stats_, frame);
    if (frame >= ttc_tick_period())
        overruns_++;
}

const char *Scheduler::task_name(std::size_t i) const
{
    return i < n_tasks_ ? tasks_[i].name : nullptr;
}

// The tick updates the statistics in an interrupt: copy them with IRQs
// masked, so the three fields belong to the same run

Scheduler::Stats Scheduler::task_stats(std::size_t i) const
{
    Stats s = {};

    if (i < n_tasks_) {
        irq_disable();
        s = tasks_[i].stats;
        irq_enable();
    }
    return s;
}

Scheduler::Stats Scheduler::tick_stats() const
{
    irq_disable();
    Stats s = tick_stats_;
    irq_enable();
    return s;
}

std::uint32_t Scheduler::overruns() const
{
    return overruns_;
}

void Scheduler::reset_stats()
{
    irq_disable();
    for (std::size_t i = 0; i < n_tasks_; i++)
        tasks_[i].stats = {};
    tick_stats_ = {};
    overruns_ = 0;
    irq_enable();
}

} // namespace uscope
