#pragma once
// Open-addressing hash map from OrderId to a 32-bit pool index.
// Linear probing keeps lookups in one or two cache lines, and backward-shift
// deletion avoids tombstones, so heavy add/cancel traffic does not degrade it.
#include <bit>
#include <cstdint>
#include <vector>

#include "ob/types.hpp"

namespace ob {

class IdMap {
public:
    static constexpr std::uint32_t kMissing = UINT32_MAX;

    explicit IdMap(std::size_t expected) { reset(std::bit_ceil(expected * 2 + 16)); }

    std::uint32_t find(OrderId id) const {
        for (std::size_t i = home(id);; i = (i + 1) & mask_) {
            if (slots_[i].value == kMissing) return kMissing;
            if (slots_[i].id == id) return slots_[i].value;
        }
    }

    // Precondition: id is not present.
    void insert(OrderId id, std::uint32_t value) {
        if ((size_ + 1) * 2 > slots_.size()) grow();
        place(id, value);
        ++size_;
    }

    // Precondition: id is present.
    void erase(OrderId id) {
        std::size_t hole = home(id);
        while (slots_[hole].id != id || slots_[hole].value == kMissing) hole = (hole + 1) & mask_;
        for (std::size_t j = (hole + 1) & mask_; slots_[j].value != kMissing; j = (j + 1) & mask_) {
            // Move j back only if the hole lies on its probe path.
            if (((j - home(slots_[j].id)) & mask_) >= ((j - hole) & mask_)) {
                slots_[hole] = slots_[j];
                hole = j;
            }
        }
        slots_[hole].value = kMissing;
        --size_;
    }

    std::size_t size() const { return size_; }

private:
    struct Slot {
        OrderId id = 0;
        std::uint32_t value = kMissing;
    };

    std::size_t home(OrderId id) const { return (id * 0x9E3779B97F4A7C15ull) >> shift_; }

    void place(OrderId id, std::uint32_t value) {
        std::size_t i = home(id);
        while (slots_[i].value != kMissing) i = (i + 1) & mask_;
        slots_[i] = {id, value};
    }

    void reset(std::size_t capacity) {
        slots_.assign(capacity, Slot{});
        mask_ = capacity - 1;
        shift_ = 64 - std::countr_zero(capacity);
    }

    void grow() {
        std::vector<Slot> old = std::move(slots_);
        reset(old.size() * 2);
        for (const Slot& s : old)
            if (s.value != kMissing) place(s.id, s.value);
    }

    std::vector<Slot> slots_;
    std::size_t mask_ = 0;
    int shift_ = 0;
    std::size_t size_ = 0;
};

}  // namespace ob
