#pragma once

// The event queue that drives the simulation (ADR-0009).
//
// The simulation is a loop: take the earliest event, handle it (which may
// schedule more events), repeat. The clock jumps straight from one event to the
// next; nothing happens between events.
//
// An event is data, not a callback: a time, an insertion number and a payload
// that the caller defines (for example, "frame F arrives at port P"). The queue
// knows nothing about networks.
//
//     EventQueue<MyEvent> queue;
//     schedule(queue, 10 * Microsecond, MyEvent{...});
//     while (next_time(queue)) {
//         Event<MyEvent> event = pop_next(queue);
//         handle(event.payload);            // may call schedule()
//     }
//
// Order: events come out by time; events at the same time come out in the
// order they were scheduled (the insertion number breaks ties). This is a total
// order that depends only on the calls made, never on pointers, hash tables or
// the wall clock, so every platform runs the same events in the same order
// (ADR-0003).
//
// Events cannot be cancelled in version 1. A timer that is no longer wanted
// stays in the queue; whoever handles it checks that it still matters (for
// example, with a generation number in the payload) and ignores it otherwise.

#include <netsim/assert.hpp>
#include <netsim/sim_time.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace netsim {

template <typename Payload>
struct Event {
    SimTime time = 0;
    // How many events were scheduled before this one in the same queue.
    std::uint64_t sequence = 0;
    Payload payload;
};

// Use only through the functions below: they keep `events` a valid heap.
template <typename Payload>
struct EventQueue {
    // A binary heap (std::push_heap, std::pop_heap) whose front is the next
    // event. A heap alone does not keep ties in order; the sequence does.
    std::vector<Event<Payload>> events;
    // The sequence given to the next scheduled event.
    std::uint64_t next_sequence = 0;
    // The time of the last event popped: the simulation's "now".
    SimTime now = 0;
};

namespace detail {

// std::push_heap keeps the *largest* element at the front, according to the
// comparison it is given. Saying that a later event is "less" than an earlier
// one turns it into a min-heap: the earliest event ends up at the front.
template <typename Payload>
[[nodiscard]] bool runs_after(const Event<Payload>& a, const Event<Payload>& b) {
    if (a.time != b.time) {
        return a.time > b.time;
    }
    return a.sequence > b.sequence;
}

} // namespace detail

// Adds an event at `time`. Scheduling before the current time is a bug in our
// code: the simulation cannot go back in time. Scheduling at the current time
// is fine; the event runs after every event already waiting at that time.
template <typename Payload>
void schedule(EventQueue<Payload>& queue, SimTime time, Payload payload) {
    NETSIM_CORE_ASSERT(time >= queue.now, "event scheduled in the past");
    queue.events.push_back(Event<Payload>{time, queue.next_sequence, std::move(payload)});
    ++queue.next_sequence;
    std::push_heap(queue.events.begin(), queue.events.end(), detail::runs_after<Payload>);
}

// The time of the next event, or an empty optional when no event is waiting.
template <typename Payload>
[[nodiscard]] std::optional<SimTime> next_time(const EventQueue<Payload>& queue) {
    if (queue.events.empty()) {
        return std::nullopt;
    }
    return queue.events.front().time;
}

// Removes the next event and returns it, moving the payload out (so payloads
// that cannot be copied work too). The current time becomes the event's time.
// Calling it on an empty queue is a bug: check next_time() first.
template <typename Payload>
[[nodiscard]] Event<Payload> pop_next(EventQueue<Payload>& queue) {
    NETSIM_CORE_ASSERT(!queue.events.empty(), "pop_next called on an empty event queue");
    // pop_heap moves the front (the next event) to the back and restores the
    // heap in the rest, so the event can be moved out of the back.
    std::pop_heap(queue.events.begin(), queue.events.end(), detail::runs_after<Payload>);
    Event<Payload> event = std::move(queue.events.back());
    queue.events.pop_back();
    queue.now = event.time;
    return event;
}

// The time of the last event popped (zero before the first one).
template <typename Payload>
[[nodiscard]] SimTime current_time(const EventQueue<Payload>& queue) {
    return queue.now;
}

// Moves the current time forward to `time` without popping an event, as when a
// simulation is advanced to a moment where nothing happens. Moving past a
// waiting event, or back in time, is a bug.
template <typename Payload>
void advance_to(EventQueue<Payload>& queue, SimTime time) {
    NETSIM_CORE_ASSERT(time >= queue.now, "advance_to cannot go back in time");
    NETSIM_CORE_ASSERT(queue.events.empty() || queue.events.front().time >= time,
                       "advance_to would skip a waiting event");
    queue.now = time;
}

// How many events are waiting.
template <typename Payload>
[[nodiscard]] std::size_t pending_count(const EventQueue<Payload>& queue) {
    return queue.events.size();
}

// Drops every waiting event and returns to time zero, as at the start of a new
// run (ADR-0009: every run starts from time zero).
template <typename Payload>
void clear(EventQueue<Payload>& queue) {
    queue.events.clear();
    queue.next_sequence = 0;
    queue.now = 0;
}

} // namespace netsim
