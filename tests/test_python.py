"""Checks that the Python layer passes values through correctly. Matching itself is tested in C++."""

import random
import unittest

from orderbook import OrderBook, Reject, Side, Trade, Type

BUY, SELL = Side.BUY, Side.SELL


class OrderBookTest(unittest.TestCase):
    def setUp(self):
        self.book = OrderBook(1, 1000, expected_orders=0)

    def test_match_and_depth(self):
        self.assertIsNone(self.book.best(BUY))
        self.assertEqual(self.book.depth(BUY), [])
        self.book.submit(1, SELL, 101, 5)
        self.book.submit(2, SELL, 100, 5)
        self.book.submit(3, BUY, 98, 7)
        r = self.book.submit(4, BUY, 101, 8)
        self.assertEqual(r, (Reject.NONE, 8, 0, [Trade(2, 4, 100, 5), Trade(1, 4, 101, 3)]))
        self.assertTrue(r.ok)
        self.assertEqual((self.book.best(BUY), self.book.best(SELL)), (98, 101))
        self.assertEqual(self.book.depth(SELL), [(101, 2)])
        self.assertEqual(len(self.book), 2)

    def test_every_type_and_reject(self):
        self.book.submit(1, SELL, 100, 5)
        submit = self.book.submit
        self.assertEqual(submit(2, BUY, 100, 1, Type.POST_ONLY).reject, Reject.WOULD_TRADE)
        self.assertEqual(submit(2, BUY, 100, 6, Type.FOK).reject, Reject.CANNOT_FILL)
        self.assertEqual(submit(1, BUY, 50, 1).reject, Reject.DUPLICATE_ID)
        self.assertEqual(submit(2, BUY, 50, 0).reject, Reject.BAD_QTY)
        self.assertEqual(submit(2, BUY, 1001, 1).reject, Reject.BAD_PRICE)
        self.assertEqual(self.book.modify(9, 100, 1).reject, Reject.UNKNOWN_ID)
        self.assertEqual(submit(3, BUY, 100, 2, Type.IOC)[1:3], (2, 0))
        self.assertEqual(submit(4, BUY, 0, 9, Type.MARKET)[1:3], (3, 0))
        self.assertEqual(len(self.book), 0)

    def test_cancel_and_modify(self):
        self.book.submit(1, BUY, 100, 5)
        self.book.submit(2, SELL, 105, 5)
        r = self.book.modify(1, 105, 7)
        self.assertEqual((r.filled, r.resting, r.trades), (5, 2, [Trade(2, 1, 105, 5)]))
        self.assertIn(1, self.book)
        self.assertTrue(self.book.cancel(1))
        self.assertFalse(self.book.cancel(1))
        self.assertNotIn(1, self.book)

    def test_out_of_range_values_raise_instead_of_wrapping(self):
        for order_id, price, qty in [(-1, 5, 1), (2**64, 5, 1), (1, 2**64 + 5, 1), (1, 5, 2**32 + 1), (1, 5, -1)]:
            with self.assertRaises(ValueError):
                self.book.submit(order_id, BUY, price, qty)
        with self.assertRaises(Exception):
            self.book.submit(1, BUY, 100.5, 1)
        with self.assertRaises(ValueError):
            self.book.submit(1, 2, 100, 1)
        self.assertEqual(len(self.book), 0)
        for lo, hi in [(10, 9), (0, 2**40)]:
            with self.assertRaises(ValueError):
                OrderBook(lo, hi)

    def test_large_values_survive_the_boundary(self):
        book = OrderBook(-5, 5)
        book.submit(2**64 - 1, SELL, -5, 2**32 - 1)
        r = book.submit(1, BUY, -5, 2**32 - 1)
        self.assertEqual(r.trades, [Trade(2**64 - 1, 1, -5, 2**32 - 1)])

    def test_quantity_is_conserved(self):
        rng = random.Random(1)
        added = removed = 0
        for order_id in range(20_000):
            qty = rng.randint(1, 50)
            r = self.book.submit(order_id, rng.choice((BUY, SELL)), rng.randint(490, 510), qty)
            self.assertEqual(sum(t.qty for t in r.trades), r.filled)
            self.assertEqual(r.filled + r.resting, qty)
            added += qty
            removed += 2 * r.filled
        resting = sum(q for side in Side for _, q in self.book.depth(side, 1000))
        self.assertEqual(added - removed, resting)


if __name__ == "__main__":
    unittest.main()
