// Replays one pre-generated order stream through both books.
// Usage: bench [events] [levels_from_mid]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "ob/fast_book.hpp"
#include "ob/map_book.hpp"

using namespace ob;
using Clock = std::chrono::steady_clock;

constexpr PriceRange kRange{1, 20000};
constexpr std::size_t kExpected = 1 << 17;

struct Event {
    bool cancel;
    Order order;
};

// Roughly half cancels, with ~8% of new orders aggressive, around a mid price
// that follows a random walk. Synthetic flow, not calibrated to a real market.
std::vector<Event> generate(std::size_t n, int width) {
    std::mt19937_64 rng(42);
    MapBook book(kRange);
    std::vector<OrderId> live;
    std::vector<Event> events;
    events.reserve(n);
    Price mid = 10000;
    OrderId next = 1;
    auto ignore = [](const Trade&) {};
    while (events.size() < n) {
        if (rng() % 100 == 0) mid = std::clamp<Price>(mid + (rng() % 2 ? 1 : -1), 5000, 15000);
        if (live.size() > 20000 || (!live.empty() && rng() % 100 < 48)) {
            const std::size_t k = rng() % live.size();
            const OrderId id = live[k];
            live[k] = live.back();
            live.pop_back();
            if (!book.cancel(id).ok()) continue;  // already filled
            events.push_back({true, {id, Side::Buy, Type::Limit, 0, 0}});
        } else {
            const Side side = static_cast<Side>(rng() % 2);
            const Price sign = side == Side::Buy ? -1 : 1;
            const bool aggressive = rng() % 100 < 8;
            const Price offset = aggressive ? -3 : 1 + static_cast<Price>(rng() % width);
            const Order o{next++, side, aggressive ? Type::Ioc : Type::Limit, mid + sign * offset,
                          static_cast<Qty>(1 + rng() % 100)};
            if (book.submit(o, ignore).resting > 0) live.push_back(o.id);
            events.push_back({false, o});
        }
    }
    return events;
}

template <class Book>
inline void apply(Book& book, const Event& e, std::uint64_t& traded) {
    if (e.cancel)
        book.cancel(e.order.id);
    else
        book.submit(e.order, [&](const Trade& t) { traded += t.qty; });
}

template <class Book>
std::uint64_t run(const char* name, const std::vector<Event>& events) {
    std::uint64_t traded = 0;
    std::vector<double> ns_per_op;
    for (int rep = 0; rep < 7; ++rep) {
        Book book(kRange, kExpected);
        traded = 0;
        const auto t0 = Clock::now();
        for (const Event& e : events) apply(book, e, traded);
        const std::chrono::duration<double, std::nano> dt = Clock::now() - t0;
        ns_per_op.push_back(dt.count() / events.size());
    }
    std::sort(ns_per_op.begin(), ns_per_op.end());
    const double median = ns_per_op[ns_per_op.size() / 2];

    // Separate pass, because reading the clock per event slows the loop.
    std::vector<std::int64_t> lat;
    lat.reserve(events.size());
    Book book(kRange, kExpected);
    std::uint64_t unused = 0;
    for (const Event& e : events) {
        const auto t0 = Clock::now();
        apply(book, e, unused);
        lat.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
    }
    std::sort(lat.begin(), lat.end());
    auto pct = [&](double p) { return static_cast<long long>(lat[static_cast<std::size_t>(p * (lat.size() - 1))]); };
    std::printf("%-9s %8.1f %10.1f %8lld %8lld %8lld\n", name, median, 1000.0 / median, pct(.5),
                pct(.99), pct(.999));
    return traded;
}

int main(int argc, char** argv) {
    const std::size_t n = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 2'000'000;
    const int width = argc > 2 ? std::atoi(argv[2]) : 50;
    if (n == 0 || width < 1 || width > 4000) {
        std::fprintf(stderr, "usage: bench [events > 0] [levels_from_mid 1..4000]\n");
        return 2;
    }
    const auto events = generate(n, width);

    std::int64_t tick = INT64_MAX;
    for (int i = 0; i < 100000; ++i) {
        const auto a = Clock::now(), b = Clock::now();
        const auto d = std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count();
        if (d > 0) tick = std::min<std::int64_t>(tick, d);
    }
    std::printf("%zu events, %d levels from mid, clock step ~%lld ns\n", n, width, static_cast<long long>(tick));
    std::printf("%-9s %8s %10s %8s %8s %8s\n", "book", "ns/op", "Mops/s", "p50 ns", "p99 ns", "p99.9");
    const auto a = run<MapBook>("MapBook", events);
    const auto b = run<FastBook>("FastBook", events);
    if (a != b) {
        std::printf("ERROR: books disagree on traded volume\n");
        return 1;
    }
}
