"""A market maker quoting against random order flow, matched by the C++ engine.

Shows how to drive the engine from Python. The flow is random and carries no
information, so there is no adverse selection and the profit means nothing.
"""

import random
import time

from orderbook import OrderBook, Side, Type

EVENTS = 200_000
HALF_SPREAD, SIZE, MAX_POSITION = 2, 10, 200

rng = random.Random(7)
book = OrderBook(1, 20_000)
fair = 10_000
position = cash = volume = 0
mine: dict[int, Side] = {}
next_id = 0


def send(side: Side, price: int, qty: int, type: Type) -> int:
    """Send an order, book any fills of our own quotes, and return the order's id."""
    global next_id, position, cash, volume
    next_id += 1
    for trade in book.submit(next_id, side, price, qty, type).trades:
        if trade.maker in mine:
            sign = 1 if mine[trade.maker] == Side.BUY else -1
            position += sign * trade.qty
            cash -= sign * trade.qty * trade.price
            volume += trade.qty
    return next_id


start = time.perf_counter()
for step in range(EVENTS):
    if step % 10 == 0:  # requote around fair value, leaning against our position
        for order_id in mine:
            book.cancel(order_id)
        mine.clear()
        centre = fair - round(position / 50)
        if position < MAX_POSITION:
            mine[send(Side.BUY, centre - HALF_SPREAD, SIZE, Type.POST_ONLY)] = Side.BUY
        if position > -MAX_POSITION:
            mine[send(Side.SELL, centre + HALF_SPREAD, SIZE, Type.POST_ONLY)] = Side.SELL
    side = rng.choice((Side.BUY, Side.SELL))
    send(side, fair + (3 if side == Side.BUY else -3), rng.randint(1, 5), Type.IOC)
    if rng.random() < 0.02:
        fair += rng.choice((-1, 1))
elapsed = time.perf_counter() - start

print(f"{EVENTS:,} events in {elapsed:.2f} s ({EVENTS / elapsed:,.0f}/s)")
print(f"volume {volume:,}  position {position}  profit {cash + position * fair:,} ticks x lots")
