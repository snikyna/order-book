#pragma once
// Reference implementation: std::map of price levels, std::list queues.
// Written to be obviously correct. FastBook is tested against it.
#include <algorithm>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "ob/types.hpp"

namespace ob {

class MapBook {
public:
    explicit MapBook(PriceRange range, std::size_t expected_orders = 0) : range_(range) {
        index_.reserve(expected_orders);
    }

    // on_trade(const Trade&) is called once per fill. It must not modify the book.
    template <class OnTrade>
    Result submit(const Order& o, OnTrade&& on_trade) {
        if (o.qty == 0) return {Reject::BadQty};
        if (o.type != Type::Market && !range_.contains(o.price)) return {Reject::BadPrice};
        if (index_.contains(o.id)) return {Reject::DuplicateId};

        const Price limit = o.type != Type::Market ? o.price
                            : o.side == Side::Buy  ? range_.max
                                                   : range_.min;
        if (o.type == Type::PostOnly && crosses(o.side, limit)) return {Reject::WouldTrade};
        if (o.type == Type::Fok && available(o.side, limit) < o.qty) return {Reject::CannotFill};

        Qty left = o.qty;
        while (left > 0 && crosses(o.side, limit)) {
            auto& book = levels(opposite(o.side));
            auto level = best_level(opposite(o.side));
            Resting& maker = level->second.front();
            const Qty fill = std::min(left, maker.qty);
            on_trade(Trade{maker.id, o.id, level->first, fill});
            left -= fill;
            maker.qty -= fill;
            if (maker.qty == 0) {
                index_.erase(maker.id);
                level->second.pop_front();
                if (level->second.empty()) book.erase(level);
            }
        }

        Result r{Reject::None, o.qty - left, 0};
        if (left > 0 && (o.type == Type::Limit || o.type == Type::PostOnly)) {
            auto& queue = levels(o.side)[o.price];
            queue.push_back({o.id, left});
            index_[o.id] = {o.side, o.price, std::prev(queue.end())};
            r.resting = left;
        }
        return r;
    }

    Result cancel(OrderId id) {
        auto it = index_.find(id);
        if (it == index_.end()) return {Reject::UnknownId};
        const Location loc = it->second;
        auto& book = levels(loc.side);
        auto level = book.find(loc.price);
        level->second.erase(loc.where);
        if (level->second.empty()) book.erase(level);
        index_.erase(it);
        return {};
    }

    // Reducing size at the same price keeps queue priority. Any other change
    // is a cancel followed by a new limit order, which may trade.
    template <class OnTrade>
    Result modify(OrderId id, Price price, Qty qty, OnTrade&& on_trade) {
        if (qty == 0) return {Reject::BadQty};
        if (!range_.contains(price)) return {Reject::BadPrice};
        auto it = index_.find(id);
        if (it == index_.end()) return {Reject::UnknownId};
        const Location loc = it->second;
        if (price == loc.price && qty <= loc.where->qty) {
            loc.where->qty = qty;
            return {Reject::None, 0, qty};
        }
        cancel(id);
        return submit({id, loc.side, Type::Limit, price, qty}, on_trade);
    }

    std::optional<Price> best(Side s) const {
        const auto& book = levels_[static_cast<int>(s)];
        if (book.empty()) return std::nullopt;
        return s == Side::Buy ? book.rbegin()->first : book.begin()->first;
    }

    std::size_t order_count() const { return index_.size(); }
    bool contains(OrderId id) const { return index_.contains(id); }

    // Up to n levels, best price first.
    std::vector<LevelView> depth(Side s, std::size_t n) const {
        std::vector<LevelView> out;
        auto add = [&](const auto& level) {
            std::uint64_t total = 0;
            for (const Resting& r : level.second) total += r.qty;
            out.push_back({level.first, total});
        };
        const auto& book = levels_[static_cast<int>(s)];
        if (s == Side::Buy) {
            for (auto it = book.rbegin(); it != book.rend() && out.size() < n; ++it) add(*it);
        } else {
            for (auto it = book.begin(); it != book.end() && out.size() < n; ++it) add(*it);
        }
        return out;
    }

private:
    struct Resting {
        OrderId id;
        Qty qty;
    };
    using Queue = std::list<Resting>;
    using Levels = std::map<Price, Queue>;
    struct Location {
        Side side;
        Price price;
        Queue::iterator where;
    };

    Levels& levels(Side s) { return levels_[static_cast<int>(s)]; }

    Levels::iterator best_level(Side s) {
        return s == Side::Buy ? std::prev(levels(s).end()) : levels(s).begin();
    }

    bool crosses(Side taker, Price limit) const {
        const auto b = best(opposite(taker));
        return b && (taker == Side::Buy ? *b <= limit : *b >= limit);
    }

    std::uint64_t available(Side taker, Price limit) const {
        std::uint64_t total = 0;
        for (const auto& [price, queue] : levels_[static_cast<int>(opposite(taker))]) {
            if (taker == Side::Buy ? price > limit : price < limit) continue;
            for (const Resting& r : queue) total += r.qty;
        }
        return total;
    }

    PriceRange range_;
    Levels levels_[2];
    std::unordered_map<OrderId, Location> index_;
};

}  // namespace ob
