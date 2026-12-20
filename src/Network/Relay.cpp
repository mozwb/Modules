#include "Network/Relay.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <thread>

namespace
{
    constexpr std::size_t kRelayBufferBytes = 16 * 1024;
    constexpr auto kReceivePoll = std::chrono::milliseconds(250);
    constexpr auto kSendTimeout = std::chrono::seconds(30);

    template <typename From, typename To>
    void Pump(From &from, To &to, std::atomic<bool> &finished)
    {
        std::array<char, kRelayBufferBytes> buffer{};
        try
        {
            while (!finished.load(std::memory_order_relaxed))
            {
                std::size_t got = 0;
                try
                {
                    got = from.ReceiveSome(buffer.data(), buffer.size());
                }
                catch (const X_Y::NetworkTimeoutError &)
                {
                    // 接收超时只是可以重新检查 finished 的机会。
                    continue;
                }

                if (got == 0)
                    break;

                // SendAll 的部分发送/超时不能重试整段，所以让它抛到外层结束本方向。
                to.SendAll(buffer.data(), got);
            }
        }
        catch (...)
        {
            // 对端断开、超时或连接被关闭时，安静地结束这个方向。
        }
        finished.store(true, std::memory_order_relaxed);
    }
}

namespace X_Y
{
    void Relay(StreamConnection &incoming, StreamClient &outgoing)
    {
        using SocketTimeoutDirection::Receive;
        using SocketTimeoutDirection::Send;

        incoming.SetTimeout(Receive, kReceivePoll);
        outgoing.SetTimeout(Receive, kReceivePoll);
        incoming.SetTimeout(Send, kSendTimeout);
        outgoing.SetTimeout(Send, kSendTimeout);

        std::atomic<bool> finished{false};
        std::thread toOutgoing([&incoming, &outgoing, &finished]
        {
            Pump(incoming, outgoing, finished);
        });
        std::thread toIncoming([&incoming, &outgoing, &finished]
        {
            Pump(outgoing, incoming, finished);
        });

        toOutgoing.join();
        toIncoming.join();

        incoming.Close();
        outgoing.Close();
    }
}
