#pragma once
#include <cstddef>
#include <cstdint>

namespace ob {

using OrderId = std::uint64_t;
using Price = std::int64_t;  // integer ticks: no floating-point comparison issues
using Qty = std::uint32_t;

enum class Side : std::uint8_t { Buy = 0, Sell = 1 };

constexpr Side opposite(Side s) { return s == Side::Buy ? Side::Sell : Side::Buy; }

enum class Type : std::uint8_t {
    Limit,     // match what crosses, rest the remainder
    Market,    // match at any price, discard the remainder (price is ignored)
    Ioc,       // match what crosses, discard the remainder
    Fok,       // match completely or reject without trading
    PostOnly,  // rest, or reject if it would trade
};

struct Order {
    OrderId id;
    Side side;
    Type type;
    Price price;
    Qty qty;
};

// Trades always print at the maker's (resting) price.
struct Trade {
    OrderId maker;
    OrderId taker;
    Price price;
    Qty qty;
    bool operator==(const Trade&) const = default;
};

enum class Reject : std::uint8_t {
    None,
    BadQty,
    BadPrice,
    DuplicateId,
    UnknownId,
    WouldTrade,   // post-only
    CannotFill,   // fill-or-kill
};

struct Result {
    Reject reject = Reject::None;
    Qty filled = 0;
    Qty resting = 0;
    bool ok() const { return reject == Reject::None; }
    bool operator==(const Result&) const = default;
};

struct LevelView {
    Price price;
    std::uint64_t qty;
    bool operator==(const LevelView&) const = default;
};

// Inclusive range of prices the book accepts.
struct PriceRange {
    Price min;
    Price max;
    bool contains(Price p) const { return p >= min && p <= max; }
};

}  // namespace ob
