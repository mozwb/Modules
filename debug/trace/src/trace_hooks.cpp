// 编译器插桩的落点。
//
// 铁律：本文件必须用 -fno-instrument-functions 编译。
// 否则钩子里调用的任何函数（printf、memcpy…）都会被再插桩，
// 变成 钩子 → printf → 钩子 → … 无限递归，直接栈溢出。

#include "trace_detail.h"

#include <chrono>

// 运行时需要一个"已知符号"来算 ASLR 偏移：
//   base = 运行时地址 - symbols.txt 里的静态地址
extern "C" __attribute__((no_instrument_function, used))
void xy_trace_anchor() {}

namespace
{
    constexpr std::size_t kCapacity = 1u << 16; // 65536 条

    X_Y::Trace::Detail::RawEvent g_Events[kCapacity] = {};
    std::size_t g_Count = 0; // 总写入数，单调递增
    bool g_Truncated = false;

    std::uint64_t NowTicks() noexcept
    {
        return static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
    }

    void Push(std::uintptr_t address, bool enter) noexcept
    {
        if (g_Count >= kCapacity)
            g_Truncated = true;

        g_Events[g_Count % kCapacity] = X_Y::Trace::Detail::RawEvent{address, NowTicks(), enter};
        ++g_Count;
    }
} // namespace

namespace X_Y::Trace::Detail
{
    void RecordEnter(void *function) noexcept
    {
        Push(reinterpret_cast<std::uintptr_t>(function), true);
    }

    void RecordExit(void *function) noexcept
    {
        Push(reinterpret_cast<std::uintptr_t>(function), false);
    }

    std::size_t EventCount() noexcept { return g_Count; }
    std::size_t Capacity() noexcept { return kCapacity; }
    bool Truncated() noexcept { return g_Truncated; }

    RawEvent EventAt(std::size_t index) noexcept
    {
        return g_Events[index % kCapacity];
    }
}

// ── GCC / Clang 的钩子 ─────────────────────────────────────────
// 这两个必须和 GCC 期望的签名完全一致。
extern "C" __attribute__((no_instrument_function))
void __cyg_profile_func_enter(void *function, void * /*caller*/)
{
    X_Y::Trace::Detail::RecordEnter(function);
}

extern "C" __attribute__((no_instrument_function))
void __cyg_profile_func_exit(void *function, void * /*caller*/)
{
    X_Y::Trace::Detail::RecordExit(function);
}
