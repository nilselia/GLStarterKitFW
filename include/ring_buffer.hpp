#pragma once

#include <array>
#include <cstddef>

namespace smartbin {

// Fixed-size circular buffer with chronological unroll (oldest -> newest).
template <typename T, std::size_t Capacity>
class RingBuffer {
public:
    static constexpr std::size_t capacity = Capacity;

    void clear() noexcept
    {
        head_ = 0U;
        count_ = 0U;
    }

    void push(const T& item) noexcept
    {
        storage_[head_] = item;
        head_ = (head_ + 1U) % Capacity;
        if (count_ < Capacity) {
            ++count_;
        }
    }

    std::size_t size() const noexcept { return count_; }
    bool full() const noexcept { return count_ == Capacity; }

    // Copies up to Capacity items in chronological order (oldest first).
    // If fewer than Capacity items exist, leading slots are zero-initialized.
    void copy_chronological(T (&dst)[Capacity]) const noexcept
    {
        const std::size_t pad = Capacity - count_;
        for (std::size_t i = 0U; i < pad; ++i) {
            dst[i] = T{};
        }
        const std::size_t start = (count_ == Capacity) ? head_ : 0U;
        for (std::size_t i = 0U; i < count_; ++i) {
            dst[pad + i] = storage_[(start + i) % Capacity];
        }
    }

private:
    std::array<T, Capacity> storage_{};
    std::size_t head_ = 0U;
    std::size_t count_ = 0U;
};

} // namespace smartbin
