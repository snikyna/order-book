// Every behaviour test runs on both books. The fuzz test then feeds both the
// same random orders and requires identical results, trades and depth.
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "ob/fast_book.hpp"
#include "ob/map_book.hpp"

using namespace ob;

static int checks = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        ++checks;                                                          \
        if (!(cond)) {                                                     \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            std::exit(1);                                                  \
        }                                                                  \
    } while (0)

using Trades = std::vector<Trade>;
constexpr Side B = Side::Buy, S = Side::Sell;
constexpr PriceRange kRange{1, 1000};

template <class Book>
struct Fixture {
    Book book{kRange, 4};  // small on purpose, so growth is exercised
    Trades trades;
    auto sink() {
        return [this](const Trade& t) { trades.push_back(t); };
    }
    Result add(OrderId id, Side s, Price p, Qty q, Type t = Type::Limit) {
        trades.clear();
        return book.submit({id, s, t, p, q}, sink());
    }
    Result modify(OrderId id, Price p, Qty q) {
        trades.clear();
        return book.modify(id, p, q, sink());
    }
};

template <class Book>
void behaviour() {
    {  // resting orders, best prices and aggregated depth
        Fixture<Book> f;
        CHECK(!f.book.best(B) && !f.book.best(S));
        CHECK((f.add(1, B, 99, 10) == Result{Reject::None, 0, 10}));
        f.add(2, B, 98, 5);
        f.add(3, B, 99, 7);
        f.add(4, S, 101, 3);
        CHECK(f.book.best(B) == 99 && f.book.best(S) == 101);
        CHECK((f.book.depth(B, 10) == std::vector<LevelView>{{99, 17}, {98, 5}}));
        CHECK(f.book.depth(B, 1).size() == 1);
    }
    {  // price priority, then time priority, at the maker's price
        Fixture<Book> f;
        f.add(1, S, 101, 5);
        f.add(2, S, 100, 5);
        f.add(3, S, 100, 5);
        CHECK((f.add(4, B, 101, 12) == Result{Reject::None, 12, 0}));
        CHECK((f.trades == Trades{{2, 4, 100, 5}, {3, 4, 100, 5}, {1, 4, 101, 2}}));
        CHECK((f.book.depth(S, 10) == std::vector<LevelView>{{101, 3}}));
    }
    {  // a partially filled limit order rests its remainder
        Fixture<Book> f;
        f.add(1, B, 100, 4);
        CHECK((f.add(2, S, 99, 10) == Result{Reject::None, 4, 6}));
        CHECK(!f.book.best(B) && f.book.best(S) == 99);
    }
    {  // market and IOC never rest
        Fixture<Book> f;
        CHECK((f.add(1, B, 0, 5, Type::Market) == Result{Reject::None, 0, 0}));
        f.add(2, S, 100, 5);
        f.add(3, S, 900, 5);
        CHECK((f.add(4, B, 100, 8, Type::Ioc) == Result{Reject::None, 5, 0}));
        CHECK((f.add(5, B, 0, 8, Type::Market) == Result{Reject::None, 5, 0}));
        CHECK(f.book.order_count() == 0);
    }
    {  // fill-or-kill is all or nothing
        Fixture<Book> f;
        f.add(1, S, 100, 5);
        f.add(2, S, 101, 5);
        f.add(3, S, 102, 5);
        CHECK(f.add(4, B, 101, 11, Type::Fok).reject == Reject::CannotFill);
        CHECK(f.trades.empty() && f.book.order_count() == 3);
        CHECK((f.add(5, B, 101, 10, Type::Fok) == Result{Reject::None, 10, 0}));
    }
    {  // post-only
        Fixture<Book> f;
        f.add(1, S, 100, 5);
        CHECK(f.add(2, B, 100, 5, Type::PostOnly).reject == Reject::WouldTrade);
        CHECK(f.add(3, B, 99, 5, Type::PostOnly).ok());
        CHECK(f.book.best(B) == 99);
    }
    {  // cancel from the middle of a queue
        Fixture<Book> f;
        for (OrderId id = 1; id <= 3; ++id) f.add(id, B, 100, 5);
        CHECK(f.book.cancel(2).ok());
        CHECK(f.book.cancel(2).reject == Reject::UnknownId);
        f.add(9, S, 100, 10);
        CHECK((f.trades == Trades{{1, 9, 100, 5}, {3, 9, 100, 5}}));
    }
    {  // modify: smaller keeps priority, larger loses it, new price can trade
        Fixture<Book> f;
        f.add(1, B, 100, 5);
        f.add(2, B, 100, 5);
        CHECK((f.modify(1, 100, 3) == Result{Reject::None, 0, 3}));
        f.add(3, S, 100, 1);
        CHECK((f.trades == Trades{{1, 3, 100, 1}}));
        CHECK(f.modify(1, 100, 9).ok());
        f.add(4, S, 100, 1);
        CHECK((f.trades == Trades{{2, 4, 100, 1}}));
        f.add(5, S, 105, 2);
        CHECK((f.modify(1, 105, 9) == Result{Reject::None, 2, 7}));
        CHECK((f.trades == Trades{{5, 1, 105, 2}}));
        CHECK(f.modify(1, 5000, 1).reject == Reject::BadPrice);
        CHECK(f.book.contains(1));  // a rejected modify leaves the order alone
    }
    {  // validation, and prices at the edges of the range
        Fixture<Book> f;
        CHECK(f.add(1, B, 100, 0).reject == Reject::BadQty);
        CHECK(f.add(1, B, 0, 1).reject == Reject::BadPrice);
        CHECK(f.add(1, B, 1001, 1).reject == Reject::BadPrice);
        CHECK(f.add(1, B, 1, 1).ok());
        CHECK(f.add(1, B, 2, 1).reject == Reject::DuplicateId);
        CHECK(f.add(2, S, 1000, 1).ok());
        CHECK(f.book.best(B) == 1 && f.book.best(S) == 1000);
        CHECK(f.modify(77, 5, 1).reject == Reject::UnknownId);
    }
}

void fuzz(unsigned seed, int steps, Price lo, Price hi) {
    std::mt19937_64 rng(seed);
    auto pick = [&](std::uint64_t a, std::uint64_t b) { return a + rng() % (b - a + 1); };
    Fixture<MapBook> ref;
    Fixture<FastBook> fast;
    std::uint64_t submitted = 0;
    for (int i = 0; i < steps; ++i) {
        // A small id space forces duplicates, reuse and unknown ids.
        const OrderId id = pick(1, 600);
        const Price price = static_cast<Price>(pick(lo, hi));
        const Qty qty = static_cast<Qty>(pick(0, 50));
        const Side side = static_cast<Side>(pick(0, 1));
        const auto op = pick(0, 9);
        Result a, b;
        if (op < 6) {
            const Type type = pick(0, 2) ? Type::Limit : static_cast<Type>(pick(0, 4));
            a = ref.add(id, side, price, qty, type);
            b = fast.add(id, side, price, qty, type);
            submitted += a.ok();
            std::uint64_t traded = 0;
            for (const Trade& t : ref.trades) traded += t.qty;
            CHECK(traded == a.filled);
        } else if (op < 9) {
            ref.trades.clear();
            fast.trades.clear();
            a = ref.book.cancel(id);
            b = fast.book.cancel(id);
        } else {
            a = ref.modify(id, price, qty);
            b = fast.modify(id, price, qty);
        }
        CHECK(a == b);
        CHECK(ref.trades == fast.trades);
        CHECK(ref.book.best(B) == fast.book.best(B));
        CHECK(ref.book.best(S) == fast.book.best(S));
        CHECK(ref.book.order_count() == fast.book.order_count());
        if (ref.book.best(B) && ref.book.best(S)) CHECK(*ref.book.best(B) < *ref.book.best(S));
        if (i % 50 == 0) {
            CHECK(ref.book.depth(B, 2000) == fast.book.depth(B, 2000));
            CHECK(ref.book.depth(S, 2000) == fast.book.depth(S, 2000));
        }
    }
    CHECK(submitted > 0);
}

int main() {
    behaviour<MapBook>();
    behaviour<FastBook>();
    for (unsigned seed = 1; seed <= 20; ++seed) {
        fuzz(seed, 20000, 490, 510);  // dense: long queues, constant trading
        fuzz(seed, 20000, 0, 1001);   // sparse: level gaps, range edges, bad prices
    }
    std::printf("all tests passed (%d checks)\n", checks);
}
