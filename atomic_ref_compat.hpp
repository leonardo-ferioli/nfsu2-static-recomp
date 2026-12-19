// nfsu2::atomic_ref: std::atomic_ref where the C++ library has it (C++20, __cpp_lib_atomic_ref), and the same operations on the compiler's __atomic
// builtins where it does not (the libc++ of Android NDK r28 has no atomic_ref). Only what the port uses: load, store, exchange, compare_exchange_strong.
#pragma once
#include <atomic>
#include <type_traits>

namespace nfsu2 {

#if defined(__cpp_lib_atomic_ref)
template <class T> using atomic_ref = std::atomic_ref<T>;
#else
template <class T>
class atomic_ref {
    static_assert(std::is_trivially_copyable_v<T> && (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8), "lock-free sizes only");

public:
    explicit atomic_ref(T& object) noexcept : p_(&object) {}
    T load(std::memory_order order = std::memory_order_seq_cst) const noexcept { return __atomic_load_n(p_, to_builtin(order)); }
    void store(T value, std::memory_order order = std::memory_order_seq_cst) const noexcept { __atomic_store_n(p_, value, to_builtin(order)); }
    T exchange(T value, std::memory_order order = std::memory_order_seq_cst) const noexcept { return __atomic_exchange_n(p_, value, to_builtin(order)); }
    bool compare_exchange_strong(T& expected, T desired, std::memory_order order = std::memory_order_seq_cst) const noexcept {
        return __atomic_compare_exchange_n(p_, &expected, desired, false, to_builtin(order), failure_order(order));
    }

private:
    static constexpr int to_builtin(std::memory_order order) noexcept {
        switch (order) {
            case std::memory_order_relaxed: return __ATOMIC_RELAXED;
            case std::memory_order_consume: return __ATOMIC_CONSUME;
            case std::memory_order_acquire: return __ATOMIC_ACQUIRE;
            case std::memory_order_release: return __ATOMIC_RELEASE;
            case std::memory_order_acq_rel: return __ATOMIC_ACQ_REL;
            default: return __ATOMIC_SEQ_CST;
        }
    }
    // The failure order of a compare-exchange may not be release or acq_rel (the standard's rule for the one-order form).
    static constexpr int failure_order(std::memory_order order) noexcept {
        return order == std::memory_order_acq_rel ? __ATOMIC_ACQUIRE : order == std::memory_order_release ? __ATOMIC_RELAXED : to_builtin(order);
    }
    T* p_;
};
#endif

}  // namespace nfsu2
