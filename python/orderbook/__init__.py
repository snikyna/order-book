"""Python interface to the C++ matching engine. Build it first with ``make python``.

Prices are integer ticks and sizes are integer lots; convert before calling.
"""

from __future__ import annotations

import ctypes as C
from enum import IntEnum
from pathlib import Path
from typing import NamedTuple

__all__ = ["OrderBook", "Reject", "Result", "Side", "Trade", "Type"]


class Side(IntEnum):
    BUY = 0
    SELL = 1


class Type(IntEnum):
    LIMIT = 0
    MARKET = 1
    IOC = 2
    FOK = 3
    POST_ONLY = 4


class Reject(IntEnum):
    NONE = 0
    BAD_QTY = 1
    BAD_PRICE = 2
    DUPLICATE_ID = 3
    UNKNOWN_ID = 4
    WOULD_TRADE = 5
    CANNOT_FILL = 6


class Trade(NamedTuple):
    maker: int
    taker: int
    price: int
    qty: int


class Result(NamedTuple):
    reject: Reject
    filled: int
    resting: int
    trades: list[Trade]

    @property
    def ok(self) -> bool:
        return self.reject == Reject.NONE


class _Trade(C.Structure):
    _fields_ = [("maker", C.c_uint64), ("taker", C.c_uint64), ("price", C.c_int64), ("qty", C.c_uint32)]


class _Result(C.Structure):
    _fields_ = [("reject", C.c_uint32), ("filled", C.c_uint32), ("resting", C.c_uint32),
                ("trade_count", C.c_uint32), ("trades", C.POINTER(_Trade))]


class _Level(C.Structure):
    _fields_ = [("price", C.c_int64), ("qty", C.c_uint64)]


def _load() -> C.CDLL:
    path = Path(__file__).with_name("_ob.so")
    if not path.exists():
        raise ImportError(f"{path} not found; run `make python` in the order_book repo")
    lib = C.CDLL(str(path))
    handle, u8, u32, u64, i64 = C.c_void_p, C.c_uint8, C.c_uint32, C.c_uint64, C.c_int64
    for name, restype, argtypes in [
        ("ob_create", handle, [i64, i64, u64]),
        ("ob_destroy", None, [handle]),
        ("ob_submit", None, [handle, u64, u8, u8, i64, u32, C.POINTER(_Result)]),
        ("ob_modify", None, [handle, u64, i64, u32, C.POINTER(_Result)]),
        ("ob_cancel", C.c_bool, [handle, u64]),
        ("ob_contains", C.c_bool, [handle, u64]),
        ("ob_best", C.c_bool, [handle, u8, C.POINTER(i64)]),
        ("ob_order_count", u64, [handle]),
        ("ob_depth", u64, [handle, u8, u64, C.POINTER(_Level)]),
    ]:
        function = getattr(lib, name)
        function.restype, function.argtypes = restype, argtypes
    return lib


_lib = _load()
_REJECTS = tuple(Reject)
_MAX_LEVELS = 100_000_000


def _check(order_id: int, price: int = 0, qty: int = 0) -> None:
    # ctypes silently wraps out-of-range integers, which would corrupt orders.
    if not 0 <= order_id < 2**64:
        raise ValueError("order id must fit in an unsigned 64-bit integer")
    if not -(2**63) <= price < 2**63:
        raise ValueError("price must fit in a signed 64-bit integer")
    if not 0 <= qty < 2**32:
        raise ValueError("qty must fit in an unsigned 32-bit integer")


class OrderBook:
    """Limit order book with price-time priority. Not thread-safe."""

    def __init__(self, min_price: int, max_price: int, expected_orders: int = 1024) -> None:
        """Accept prices in ``[min_price, max_price]``. Memory grows with the width of that range."""
        self._handle = None
        _check(0, min_price)
        _check(0, max_price)
        if not 0 <= max_price - min_price < _MAX_LEVELS:
            raise ValueError(f"price range must hold between 1 and {_MAX_LEVELS} ticks")
        if not 0 <= expected_orders < 2**31:
            raise ValueError("expected_orders is out of range")
        self._result = _Result()
        self._result_ref = C.byref(self._result)
        self._handle = _lib.ob_create(min_price, max_price, expected_orders)
        if not self._handle:
            raise MemoryError("could not allocate the order book")

    def __del__(self) -> None:
        if getattr(self, "_handle", None):
            _lib.ob_destroy(self._handle)
            self._handle = None

    def submit(self, order_id: int, side: Side, price: int, qty: int, type: Type = Type.LIMIT) -> Result:
        """Match an order and rest any remainder its type allows. Market orders ignore ``price``."""
        _check(order_id, price, qty)
        _lib.ob_submit(self._handle, order_id, Side(side), Type(type), price, qty, self._result_ref)
        return self._take_result()

    def modify(self, order_id: int, price: int, qty: int) -> Result:
        """Reducing size at the same price keeps queue priority; any other change loses it."""
        _check(order_id, price, qty)
        _lib.ob_modify(self._handle, order_id, price, qty, self._result_ref)
        return self._take_result()

    def cancel(self, order_id: int) -> bool:
        """Return False if the order is not in the book."""
        _check(order_id)
        return _lib.ob_cancel(self._handle, order_id)

    def best(self, side: Side) -> int | None:
        price = C.c_int64()
        return price.value if _lib.ob_best(self._handle, Side(side), C.byref(price)) else None

    def depth(self, side: Side, levels: int = 10) -> list[tuple[int, int]]:
        """Up to ``levels`` (price, total size) pairs, best price first."""
        if levels < 0:
            raise ValueError("levels must not be negative")
        levels = min(levels, len(self))  # there are never more levels than orders
        out = (_Level * levels)()
        count = _lib.ob_depth(self._handle, Side(side), levels, out)
        return [(level.price, level.qty) for level in out[:count]]

    def __contains__(self, order_id: int) -> bool:
        _check(order_id)
        return _lib.ob_contains(self._handle, order_id)

    def __len__(self) -> int:
        return _lib.ob_order_count(self._handle)

    def _take_result(self) -> Result:
        r = self._result
        trades = [Trade(t.maker, t.taker, t.price, t.qty) for t in r.trades[:r.trade_count]] if r.trade_count else []
        return Result(_REJECTS[r.reject], r.filled, r.resting, trades)
