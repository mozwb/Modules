#pragma once

#include "Network/IoContext.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

// IoContext（对外给业务用的总机）
//     ↓ 持有
// IoContextState（IoContext内部状态，注册表、定时器堆、任务队列）
//     ↓ 持有
// ReactorPoller *poller;  // 这个抽象接口
//     ↓ 实现类（运行时才确定）
//     EpollPoller（Linux） / IocpPoller（Windows） / KqueuePoller（macOS）

namespace X_Y::detail
{
    struct PollerEvent
    {
        std::uint64_t id = 0;
        IoReady ready = IoReady::Error;
    };

    class ReactorPoller
    {
    public:
        virtual ~ReactorPoller() = default;

        virtual void Add(
            std::uint64_t id,
            std::uintptr_t nativeSocket,
            IoInterest interest) = 0;
        virtual bool Update(std::uint64_t id, IoInterest interest) = 0;
        virtual void Remove(std::uint64_t id) noexcept = 0;
        virtual std::vector<PollerEvent> Wait(std::chrono::milliseconds timeout) = 0;
        virtual void Wake() = 0;
    };

    std::unique_ptr<ReactorPoller> CreateReactorPoller();
}
