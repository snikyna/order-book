# Order book and matching engine

A limit order book with price-time priority matching, in header-only C++20 with
no dependencies. It contains two implementations with the same behaviour:

- **`MapBook`**: `std::map` of prices with `std::list` queues. Simple, and used as the reference.
- **`FastBook`**: flat price array, pooled orders and bitmaps. Optimized.

A fuzz test feeds both the same random orders and requires identical results.

## Run it

Needs a C++20 compiler and `make` (on macOS: `xcode-select --install`).

```bash
make test    # unit + fuzz tests, with address and UB sanitizers
make demo    # small walkthrough of a book
make bench   # throughput and latency of both books
make python  # Python bindings (see below)
```

## Features

- Order types: limit, market, immediate-or-cancel, fill-or-kill, post-only
- Cancel by id, and modify (reducing size keeps queue priority; anything else loses it)
- Trades print at the resting order's price, reported through a callback
- Integer tick prices, so no floating-point comparisons

```cpp
#include "ob/fast_book.hpp"

ob::FastBook book({1, 20000});  // accepted price range, in ticks
auto on_trade = [](const ob::Trade& t) { /* ... */ };
book.submit({1, ob::Side::Sell, ob::Type::Limit, 101, 50}, on_trade);
book.submit({2, ob::Side::Buy, ob::Type::Limit, 101, 20}, on_trade);  // trades 20 @ 101
```

## Use it from Python

The bindings use the standard library's `ctypes`, so there is nothing to install.

```bash
make python        # build
make test-python   # test
PYTHONPATH=python python3 examples/market_maker.py
```

```python
from orderbook import OrderBook, Side, Type

book = OrderBook(1, 20_000)  # accepted price range, in ticks
book.submit(1, Side.SELL, 101, 50)
result = book.submit(2, Side.BUY, 101, 20)
result.filled, result.trades  # 20, [Trade(maker=1, taker=2, price=101, qty=20)]
book.best(Side.SELL), book.depth(Side.SELL)  # 101, [(101, 30)]
```

Prices are integer ticks and sizes integer lots, so convert float prices first:
`round(price / tick)`.

Crossing into Python costs far more than matching: on an Apple M1, adding an
order takes about 2 µs from Python and a cancel about 0.6 µs, against roughly
23 ns per event in C++. For heavy workloads, keep the event loop in C++.

## What makes FastBook fast

| Operation | MapBook | FastBook |
|---|---|---|
| Find a price level | tree walk, O(log levels) | array index, O(1) |
| Add an order | allocates tree, list and hash nodes | reuses a pool slot |
| Find an order by id | `std::unordered_map` (chained) | open addressing, linear probing |
| Next best price | tree neighbour | bitmap scan, 64 ticks per step |

The cost is a fixed price range and memory proportional to its width.

## Results

Apple M1, Apple clang 17, `-O3`, 2 million synthetic events (about half cancels).
Throughput is the median of 7 runs.

| Order prices within | Book | ns/event | Million events/s | p50 | p99 | p99.9 |
|---|---|---|---|---|---|---|
| 50 ticks of mid | MapBook | 99.1 | 10.1 | 84 ns | 208 ns | 292 ns |
| 50 ticks of mid | FastBook | **23.1** | **43.3** | 42 ns | 208 ns | 333 ns |
| 1000 ticks of mid | MapBook | 126.7 | 7.9 | 125 ns | 209 ns | 250 ns |
| 1000 ticks of mid | FastBook | **21.7** | **46.0** | 41 ns | 166 ns | 250 ns |

How to read these:

- FastBook has 4 to 6 times the throughput, but **tail latency (p99.9) did not improve**.
- The clock on this machine advances in steps of about 41 ns and reading it adds
  overhead, so the percentiles are coarse. ns/event is the reliable number.
- The order flow is synthetic, not calibrated to a real market, and the numbers
  cover the book only: no networking, parsing or persistence.

## Limitations

Single instrument, single-threaded, and no self-trade prevention.

## Next steps

- Replay real exchange data (e.g. NASDAQ ITCH) instead of synthetic flow
- Profile the tail latency
