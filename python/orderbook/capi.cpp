// Plain C interface to FastBook, loaded from Python with ctypes.
// Struct layouts here must match the ctypes definitions in __init__.py.
// Functions are noexcept: running out of memory mid-match would leave a
// half-updated book, so the process stops instead of continuing with it.
#include <algorithm>
#include <vector>

#include "ob/fast_book.hpp"

#define OB_API extern "C" __attribute__((visibility("default")))

struct Handle {
    ob::FastBook book;
    std::vector<ob::Trade> trades;  // from the latest submit or modify
};

struct CResult {
    std::uint32_t reject;
    std::uint32_t filled;
    std::uint32_t resting;
    std::uint32_t trade_count;
    const ob::Trade* trades;  // valid until the next call on this book
};

static_assert(sizeof(ob::Trade) == 32 && sizeof(CResult) == 24 && sizeof(ob::LevelView) == 16);

static void fill(CResult* out, const ob::Result& r, const std::vector<ob::Trade>& trades) {
    *out = {static_cast<std::uint32_t>(r.reject), r.filled, r.resting,
            static_cast<std::uint32_t>(trades.size()), trades.data()};
}

OB_API Handle* ob_create(std::int64_t min, std::int64_t max, std::uint64_t expected) noexcept {
    try {
        return new Handle{ob::FastBook({min, max}, expected), {}};
    } catch (...) {
        return nullptr;
    }
}

OB_API void ob_destroy(Handle* h) noexcept { delete h; }

OB_API void ob_submit(Handle* h, std::uint64_t id, std::uint8_t side, std::uint8_t type,
                      std::int64_t price, std::uint32_t qty, CResult* out) noexcept {
    h->trades.clear();
    const auto r = h->book.submit({id, static_cast<ob::Side>(side), static_cast<ob::Type>(type), price, qty},
                                  [h](const ob::Trade& t) { h->trades.push_back(t); });
    fill(out, r, h->trades);
}

OB_API void ob_modify(Handle* h, std::uint64_t id, std::int64_t price, std::uint32_t qty,
                      CResult* out) noexcept {
    h->trades.clear();
    const auto r = h->book.modify(id, price, qty, [h](const ob::Trade& t) { h->trades.push_back(t); });
    fill(out, r, h->trades);
}

OB_API bool ob_cancel(Handle* h, std::uint64_t id) noexcept { return h->book.cancel(id).ok(); }

OB_API bool ob_contains(const Handle* h, std::uint64_t id) noexcept { return h->book.contains(id); }

OB_API bool ob_best(const Handle* h, std::uint8_t side, std::int64_t* price) noexcept {
    const auto b = h->book.best(static_cast<ob::Side>(side));
    if (b) *price = *b;
    return b.has_value();
}

OB_API std::uint64_t ob_order_count(const Handle* h) noexcept { return h->book.order_count(); }

OB_API std::uint64_t ob_depth(const Handle* h, std::uint8_t side, std::uint64_t n, ob::LevelView* out) noexcept {
    const auto levels = h->book.depth(static_cast<ob::Side>(side), n);
    std::copy(levels.begin(), levels.end(), out);
    return levels.size();
}
