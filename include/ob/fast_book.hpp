#pragma once
// Optimized implementation, same behaviour as MapBook:
//   - price levels in a flat array indexed by tick, so finding a level is O(1)
//   - orders in a pooled array, linked by 32-bit indices (intrusive FIFO queues)
//   - one bitmap per side to find the next non-empty level 64 ticks at a time
//   - no allocation after construction while within expected_orders
#include <algorithm>
#include <bit>
#include <optional>
#include <vector>

#include "ob/id_map.hpp"
#include "ob/types.hpp"

namespace ob {

class FastBook {
public:
    explicit FastBook(PriceRange range, std::size_t expected_orders = 1024)
        : range_(range),
          levels_(static_cast<std::size_t>(range.max - range.min + 1)),
          ids_(expected_orders) {
        for (auto& b : bits_) b.assign(levels_.size() / 64 + 1, 0);
        pool_.reserve(expected_orders);
    }

    // on_trade(const Trade&) is called once per fill. It must not modify the book.
    template <class OnTrade>
    Result submit(const Order& o, OnTrade&& on_trade) {
        if (o.qty == 0) return {Reject::BadQty};
        if (o.type != Type::Market && !range_.contains(o.price)) return {Reject::BadPrice};
        if (ids_.find(o.id) != IdMap::kMissing) return {Reject::DuplicateId};

        const Index limit = o.type != Type::Market ? static_cast<Index>(o.price - range_.min)
                            : o.side == Side::Buy  ? static_cast<Index>(levels_.size() - 1)
                                                   : 0;
        if (o.type == Type::PostOnly && crosses(o.side, limit)) return {Reject::WouldTrade};
        if (o.type == Type::Fok && !can_fill(o.side, limit, o.qty)) return {Reject::CannotFill};

        Qty left = o.qty;
        while (left > 0 && crosses(o.side, limit)) {
            const Index at = best_[static_cast<int>(opposite(o.side))];
            const Index n = levels_[at].head;
            Node& maker = pool_[n];
            const Qty fill = std::min(left, maker.qty);
            on_trade(Trade{maker.id, o.id, range_.min + at, fill});
            left -= fill;
            maker.qty -= fill;
            levels_[at].total -= fill;
            if (maker.qty == 0) remove(n);
        }

        Result r{Reject::None, o.qty - left, 0};
        if (left > 0 && (o.type == Type::Limit || o.type == Type::PostOnly)) {
            rest(o.id, o.side, limit, left);
            r.resting = left;
        }
        return r;
    }

    Result cancel(OrderId id) {
        const Index n = ids_.find(id);
        if (n == IdMap::kMissing) return {Reject::UnknownId};
        remove(n);
        return {};
    }

    // Reducing size at the same price keeps queue priority. Any other change
    // is a cancel followed by a new limit order, which may trade.
    template <class OnTrade>
    Result modify(OrderId id, Price price, Qty qty, OnTrade&& on_trade) {
        if (qty == 0) return {Reject::BadQty};
        if (!range_.contains(price)) return {Reject::BadPrice};
        const Index n = ids_.find(id);
        if (n == IdMap::kMissing) return {Reject::UnknownId};
        Node& node = pool_[n];
        if (price == range_.min + node.level && qty <= node.qty) {
            levels_[node.level].total -= node.qty - qty;
            node.qty = qty;
            return {Reject::None, 0, qty};
        }
        const Side side = node.side;
        remove(n);
        return submit({id, side, Type::Limit, price, qty}, on_trade);
    }

    std::optional<Price> best(Side s) const {
        const Index b = best_[static_cast<int>(s)];
        if (b == kNil) return std::nullopt;
        return range_.min + b;
    }

    std::size_t order_count() const { return ids_.size(); }
    bool contains(OrderId id) const { return ids_.find(id) != IdMap::kMissing; }

    // Up to n levels, best price first.
    std::vector<LevelView> depth(Side s, std::size_t n) const {
        std::vector<LevelView> out;
        for (Index i = best_[static_cast<int>(s)]; i != kNil && out.size() < n; i = next_level(s, i))
            out.push_back({range_.min + i, levels_[i].total});
        return out;
    }

private:
    using Index = std::uint32_t;
    static constexpr Index kNil = UINT32_MAX;

    struct Node {
        OrderId id;
        Qty qty;
        Index prev;
        Index next;  // doubles as the free-list link
        Index level;
        Side side;
    };

    // One array serves both sides: the book is never crossed, so a price
    // holds either bids or asks, not both.
    struct Level {
        std::uint64_t total = 0;
        Index head = kNil;
        Index tail = kNil;
    };

    bool crosses(Side taker, Index limit) const {
        const Index b = best_[static_cast<int>(opposite(taker))];
        return b != kNil && (taker == Side::Buy ? b <= limit : b >= limit);
    }

    bool can_fill(Side taker, Index limit, Qty want) const {
        const Side maker = opposite(taker);
        std::uint64_t total = 0;
        for (Index i = best_[static_cast<int>(maker)];
             i != kNil && (taker == Side::Buy ? i <= limit : i >= limit); i = next_level(maker, i)) {
            total += levels_[i].total;
            if (total >= want) return true;
        }
        return false;
    }

    // Next non-empty level behind `from`: lower for bids, higher for asks.
    Index next_level(Side s, Index from) const {
        const auto& bits = bits_[static_cast<int>(s)];
        std::size_t w = from / 64;
        const unsigned bit = from % 64;
        if (s == Side::Buy) {
            std::uint64_t word = bits[w] & ((1ull << bit) - 1);
            while (word == 0) {
                if (w == 0) return kNil;
                word = bits[--w];
            }
            return static_cast<Index>(w * 64 + 63 - std::countl_zero(word));
        }
        std::uint64_t word = bits[w] & ~((2ull << bit) - 1);
        while (word == 0) {
            if (++w == bits.size()) return kNil;
            word = bits[w];
        }
        return static_cast<Index>(w * 64 + std::countr_zero(word));
    }

    void rest(OrderId id, Side side, Index at, Qty qty) {
        Index n = free_;
        if (n != kNil) {
            free_ = pool_[n].next;
        } else {
            n = static_cast<Index>(pool_.size());
            pool_.emplace_back();
        }
        Level& level = levels_[at];
        pool_[n] = {id, qty, level.tail, kNil, at, side};
        if (level.tail != kNil) {
            pool_[level.tail].next = n;
        } else {
            level.head = n;
            bits_[static_cast<int>(side)][at / 64] |= 1ull << (at % 64);
            Index& best = best_[static_cast<int>(side)];
            if (best == kNil || (side == Side::Buy ? at > best : at < best)) best = at;
        }
        level.tail = n;
        level.total += qty;
        ids_.insert(id, n);
    }

    void remove(Index n) {
        Node& node = pool_[n];
        Level& level = levels_[node.level];
        level.total -= node.qty;
        (node.prev != kNil ? pool_[node.prev].next : level.head) = node.next;
        (node.next != kNil ? pool_[node.next].prev : level.tail) = node.prev;
        if (level.head == kNil) {
            const int s = static_cast<int>(node.side);
            bits_[s][node.level / 64] &= ~(1ull << (node.level % 64));
            if (best_[s] == node.level) best_[s] = next_level(node.side, node.level);
        }
        ids_.erase(node.id);
        node.next = free_;
        free_ = n;
    }

    PriceRange range_;
    std::vector<Level> levels_;
    std::vector<std::uint64_t> bits_[2];
    Index best_[2] = {kNil, kNil};
    std::vector<Node> pool_;
    Index free_ = kNil;
    IdMap ids_;
};

}  // namespace ob
