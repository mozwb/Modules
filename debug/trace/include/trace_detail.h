#pragma once

// 模块内部用的东西：钩子写、trace.cpp 读。
// 不对外暴露，放进 include 路径只是为了两个 .cpp 共享。

#include <cstddef>
#include <cstdint>

namespace X_Y::Trace::Detail
{
    struct RawEvent
    {
        std::uintptr_t address = 0; // 被调用函数的地址
        std::uint64_t ticks = 0;    // steady_clock 计数
        bool enter = false;
    };

    // 由 __cyg_profile_func_* 调用
    void RecordEnter(void *function) noexcept;
    void RecordExit(void *function) noexcept;

    // 单调递增的总事件数（可能大于缓冲容量，旧的会被覆盖）
    std::size_t EventCount() noexcept;
    std::size_t Capacity() noexcept;
    bool Truncated() noexcept;

    // index 必须是 [EventCount()-Capacity(), EventCount()) 里的值
    RawEvent EventAt(std::size_t index) noexcept;
}
