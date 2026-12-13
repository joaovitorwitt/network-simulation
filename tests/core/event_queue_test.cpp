#include <netsim/event_queue.hpp>
#include <netsim/sim_time.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using netsim::clear;
using netsim::current_time;
using netsim::Event;
using netsim::EventQueue;
using netsim::next_time;
using netsim::pending_count;
using netsim::pop_next;
using netsim::schedule;
using netsim::SimTime;

namespace {

// Pops every waiting event and returns their payloads in the order they came out.
std::vector<int> drain(EventQueue<int>& queue) {
    std::vector<int> out;
    while (next_time(queue)) {
        out.push_back(pop_next(queue).payload);
    }
    return out;
}

} // namespace

TEST_CASE("Time units are exact nanosecond counts", "[sim_time]") {
    STATIC_REQUIRE(netsim::Microsecond == 1'000);
    STATIC_REQUIRE(netsim::Millisecond == 1'000'000);
    STATIC_REQUIRE(netsim::Second == 1'000'000'000);
    // One byte at 10 Mb/s takes 800 ns (ADR-0009).
    STATIC_REQUIRE(netsim::Second * 8 / 10'000'000 == 800 * netsim::Nanosecond);
}

TEST_CASE("An empty queue has no next time", "[event_queue]") {
    const EventQueue<int> queue;
    REQUIRE_FALSE(next_time(queue).has_value());
    REQUIRE(pending_count(queue) == 0);
    REQUIRE(current_time(queue) == 0);
}

TEST_CASE("Events come out in time order", "[event_queue]") {
    EventQueue<int> queue;
    schedule(queue, 30, 3);
    schedule(queue, 10, 1);
    schedule(queue, 20, 2);

    REQUIRE(pending_count(queue) == 3);
    REQUIRE(next_time(queue) == std::optional<SimTime>{10});

    const Event<int> first = pop_next(queue);
    REQUIRE(first.time == 10);
    REQUIRE(first.payload == 1);
    REQUIRE(current_time(queue) == 10);

    REQUIRE(drain(queue) == std::vector<int>{2, 3});
    REQUIRE(current_time(queue) == 30);
}

TEST_CASE("Events at the same time come out in insertion order", "[event_queue]") {
    EventQueue<int> queue;
    std::vector<int> expected;
    for (int i = 0; i < 1000; ++i) {
        schedule(queue, 5 * netsim::Microsecond, i);
        expected.push_back(i);
    }
    REQUIRE(drain(queue) == expected);
}

TEST_CASE("An event scheduled for now runs after the others waiting now", "[event_queue]") {
    EventQueue<int> queue;
    schedule(queue, 10, 1);
    schedule(queue, 10, 2);
    schedule(queue, 10, 3);
    schedule(queue, 11, 5);

    // Handling event 1 at time 10 schedules event 4, also at time 10.
    REQUIRE(pop_next(queue).payload == 1);
    schedule(queue, current_time(queue), 4);

    REQUIRE(drain(queue) == std::vector<int>{2, 3, 4, 5});
}

TEST_CASE("The queue orders like a stable sort by time", "[event_queue]") {
    // 10,000 times from simple integer arithmetic: deterministic, out of order,
    // and with many ties (only 1000 distinct values).
    constexpr int Count = 10'000;
    std::vector<std::pair<SimTime, int>> expected;
    EventQueue<int> queue;
    for (int i = 0; i < Count; ++i) {
        const SimTime time = (static_cast<SimTime>(i) * 7'919U) % 1'000U;
        schedule(queue, time, i);
        expected.emplace_back(time, i);
    }

    // stable_sort keeps equal times in their original (insertion) order. The
    // last argument (a "projection") sorts by each pair's time only.
    std::ranges::stable_sort(expected, std::ranges::less{}, &std::pair<SimTime, int>::first);

    for (const auto& [time, index] : expected) {
        const Event<int> event = pop_next(queue);
        REQUIRE(event.time == time);
        REQUIRE(event.payload == index);
    }
    REQUIRE_FALSE(next_time(queue).has_value());
}

TEST_CASE("Popping moves a move-only payload out", "[event_queue]") {
    EventQueue<std::unique_ptr<int>> queue;
    schedule(queue, 2, std::make_unique<int>(2));
    schedule(queue, 1, std::make_unique<int>(1));

    Event<std::unique_ptr<int>> event = pop_next(queue);
    REQUIRE(event.payload != nullptr);
    REQUIRE(*event.payload == 1);

    const std::unique_ptr<int> owned = std::move(pop_next(queue).payload);
    REQUIRE(*owned == 2);
}

TEST_CASE("Clearing returns the queue to the start of a run", "[event_queue]") {
    EventQueue<int> queue;
    schedule(queue, 10, 1);
    schedule(queue, 20, 2);
    REQUIRE(pop_next(queue).payload == 1);

    clear(queue);
    REQUIRE_FALSE(next_time(queue).has_value());
    REQUIRE(current_time(queue) == 0);

    // Time zero is allowed again, and sequences start over.
    schedule(queue, 0, 7);
    const Event<int> event = pop_next(queue);
    REQUIRE(event.time == 0);
    REQUIRE(event.sequence == 0);
}
