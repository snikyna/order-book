#include <cstdio>

#include "ob/fast_book.hpp"

using namespace ob;

int main() {
    FastBook book({1, 20000});
    auto print_trade = [](const Trade& t) {
        std::printf("  trade: %u @ %lld (maker %llu, taker %llu)\n", t.qty, static_cast<long long>(t.price),
                    static_cast<unsigned long long>(t.maker), static_cast<unsigned long long>(t.taker));
    };
    auto show = [&] {
        const auto asks = book.depth(Side::Sell, 5), bids = book.depth(Side::Buy, 5);
        for (auto it = asks.rbegin(); it != asks.rend(); ++it)
            std::printf("  ask %5lld  %llu\n", static_cast<long long>(it->price), static_cast<unsigned long long>(it->qty));
        std::printf("  ---------------\n");
        for (const auto& l : bids)
            std::printf("  bid %5lld  %llu\n", static_cast<long long>(l.price), static_cast<unsigned long long>(l.qty));
    };

    book.submit({1, Side::Buy, Type::Limit, 9999, 100}, print_trade);
    book.submit({2, Side::Buy, Type::Limit, 9998, 200}, print_trade);
    book.submit({3, Side::Sell, Type::Limit, 10001, 50}, print_trade);
    book.submit({4, Side::Sell, Type::Limit, 10001, 80}, print_trade);
    book.submit({5, Side::Sell, Type::Limit, 10002, 150}, print_trade);
    std::printf("Book:\n");
    show();

    std::printf("\nBuy 180, limit 10002 (sweeps two levels):\n");
    book.submit({6, Side::Buy, Type::Limit, 10002, 180}, print_trade);
    show();

    std::printf("\nCancel order 1:\n");
    book.cancel(1);
    show();
}
