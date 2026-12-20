#pragma once

#include "Network/NetworkError.h"
#include "Network/SocketHandle.h"
#include "Network/IoContext.h"
#include "Memory/Memory.h"

#include <cstddef>
#include <cstdint>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// # 使用说明（Stream / Datagram 整套类）

// 这套是基于 Reactor + IoContext 的跨平台网络上层封装，底层由各类 `*Transport` 隔离平台 socket 差异，对外分为 TCP 字节流、UDP 报文两大分支，所有类默认非线程安全，不要多线程并发操作同一个对象。

// ## StreamConnection

// 代表一条已经建立成功的 TCP 字节流连接。它不负责发起连接，一般从 `StreamServer::Accept()` 拿到，也可以由 `StreamClient` 内部构造。它提供流式收发、注册事件、修改事件监听、超时、关闭、获取本地与对端地址。TCP 是字节流，没有自带消息边界；`SendSome`、`ReceiveSome` 只保证字节，不保证包边界；`Try` 开头是纯非阻塞版本，可以区分 `WouldBlock`；`SendAll` 会持续发送直到全部写完。调用 `Watch` 注册到 IoContext 之后才会进入 Reactor 事件回调；`Close` 会取消事件注册并关闭底层传输。

// ## StreamClient

// TCP 客户端，职责是主动发起连接，同时在连接成功之后，本身就可以作为一条 TCP 流进行读写。支持同步 `Connect`，也支持适配 Reactor 的非阻塞连接流程：`ConnectNonBlocking` 发起，等待可写事件就绪后调用 `FinishConnect` 捕获连接结果。它拥有和 `StreamConnection` 几乎一致的读写、Watch、超时接口。适合程序主动向外连接远程服务，比如客户端连接聊天室服务。

// ## StreamServer

// TCP 服务监听对象，负责绑定端口、监听、接受新客户端连接。它本身不是连接，调用 `Accept` / `TryAccept` 会返回 `StreamConnection`。支持 `Watch` 注册到 IoContext，在有新连接就绪时触发回调。`SetTimeout` 设置的是后续被 accept 出来的连接的超时，不是监听 socket 的超时。用于 TCP 服务端，例如你的 ChatWeb 服务。

// ## StreamSendQueue

// 辅助工具，不是 socket。固定容量的发送缓冲队列，用来配合 Reactor 异步发送：业务先把数据入队，队列满时入队失败；等收到可写就绪回调时调用 `Flush`，尽量往外发送，遇到 `WouldBlock` 就停止，剩余数据留在队列等待下一次可写。支持刷 `StreamConnection` 和 `StreamClient`，用来实现异步发送背压，避免业务自己维护发送缓冲区。

// ## DatagramClient

// UDP 端点。UDP 无连接，不存在握手流程。语义上偏向作为 UDP 通信发起方，也可以 `Bind` 绑定本地端口，使用 `SendTo` 发给任意对端、`ReceiveFrom` 接收报文，接收结果会附带发送方地址以及报文是否被缓冲区截断。支持注册到 IoContext 监听可读。适合 UDP 客户端、点对点 UDP 通信。

// ## DatagramServer

// UDP 绑定服务端点，接口和 DatagramClient 几乎一致，只是命名语义区分。一般用来固定绑定端口，接收任意客户端发来的 UDP 报文并回复。技术上 UDP 本身不分服务端和客户端，这个类只是用来规范意图；`IsBound()` 标识是否绑定成功。适合 UDP 游戏同步、UDP 心跳等服务。

// 通用规则：

// 1. `Watch` 把 socket 注册到 IoContext，`UpdateInterest` 动态修改监听事件（读、写）；
// 2. `TryXXX` 系列是非阻塞，返回结果区分阻塞、完成、错误；不带 Try 的版本通常是阻塞或者封装直到完成；
// 3. 移动语义全部支持，拷贝全部禁用；
// 4. `Close` 是 noexcept 安全关闭，同时取消事件注册；
// 5. 地址解析单独由 `ResolveAddresses / ResolveTcpAddresses / ResolveUdpAddresses` 完成，和这一组连接类分开。
namespace X_Y
{
    class StreamTransport
    {
    public:
        virtual ~StreamTransport() = default;

        virtual void Connect(const std::string &host, std::uint16_t port) = 0;
        virtual SocketConnectStatus ConnectNonBlocking(const SocketAddr &)
        {
            throw std::logic_error(
                "Stream transport does not support non-blocking connect");
        }
        virtual SocketConnectStatus FinishConnect()
        {
            throw std::logic_error(
                "Stream transport does not support non-blocking connect");
        }
        virtual bool IsConnecting() const noexcept { return false; }
        virtual bool SetTimeout(
            SocketTimeoutDirection,
            std::chrono::milliseconds)
        {
            // Injected transports may opt out; callers receive false.
            return false;
        }
        virtual std::size_t SendSome(const void *data, std::size_t size) = 0;
        virtual std::size_t ReceiveSome(void *data, std::size_t capacity) = 0;
        virtual SocketIoResult<std::size_t> TrySendSome(const void *, std::size_t)
        {
            throw std::logic_error("Stream transport does not support non-blocking send");
        }
        virtual SocketIoResult<std::size_t> TryReceiveSome(void *, std::size_t)
        {
            throw std::logic_error("Stream transport does not support non-blocking receive");
        }
        virtual IoContext::Registration Watch(
            IoContext &,
            IoInterest,
            IoContext::Handler)
        {
            throw std::logic_error("Stream transport does not support Reactor registration");
        }
        virtual void Close() noexcept = 0;
        virtual bool IsConnected() const noexcept = 0;
        virtual std::optional<SocketAddr> GetLocalAddr() const = 0;
        virtual std::optional<SocketAddr> GetPeerAddr() const = 0;
    };

    class StreamServerTransport
    {
    public:
        virtual ~StreamServerTransport() = default;

        virtual bool Listen(const SocketAddr &address, int backlog) = 0;
        virtual bool SetTimeout(
            SocketTimeoutDirection,
            std::chrono::milliseconds)
        {
            return false;
        }
        virtual std::unique_ptr<StreamTransport> Accept() = 0;
        virtual SocketIoResult<std::unique_ptr<StreamTransport>> TryAccept()
        {
            throw std::logic_error("Stream server transport does not support non-blocking accept");
        }
        virtual IoContext::Registration Watch(
            IoContext &,
            IoInterest,
            IoContext::Handler)
        {
            throw std::logic_error(
                "Stream server transport does not support Reactor registration");
        }
        virtual void Close() noexcept = 0;
        virtual bool IsListening() const noexcept = 0;
        virtual std::optional<SocketAddr> GetLocalAddr() const = 0;
    };

    class DatagramTransport
    {
    public:
        virtual ~DatagramTransport() = default;

        virtual bool Bind(const SocketAddr &address) = 0;
        virtual bool SetTimeout(
            SocketTimeoutDirection,
            std::chrono::milliseconds)
        {
            return false;
        }
        virtual std::size_t SendTo(
            const SocketAddr &peer,
            const void *data,
            std::size_t size) = 0;
        virtual DatagramReceiveResult ReceiveFrom(void *data, std::size_t capacity) = 0;
        virtual SocketIoResult<std::size_t> TrySendTo(
            const SocketAddr &,
            const void *,
            std::size_t)
        {
            throw std::logic_error("Datagram transport does not support non-blocking send");
        }
        virtual SocketIoResult<DatagramReceiveResult> TryReceiveFrom(void *, std::size_t)
        {
            throw std::logic_error("Datagram transport does not support non-blocking receive");
        }
        virtual IoContext::Registration Watch(
            IoContext &,
            IoInterest,
            IoContext::Handler)
        {
            throw std::logic_error("Datagram transport does not support Reactor registration");
        }
        virtual void Close() noexcept = 0;
        virtual bool IsValid() const noexcept = 0;
        virtual bool IsBound() const noexcept = 0;
        virtual std::optional<SocketAddr> GetLocalAddr() const = 0;
    };

    // Default stream transport uses TCP; applications may inject another stream transport.
    std::unique_ptr<StreamTransport> CreateDefaultStreamTransport();
    std::unique_ptr<StreamServerTransport> CreateDefaultStreamServerTransport();
    // Default datagram transport uses UDP; applications may inject another datagram transport.
    std::unique_ptr<DatagramTransport> CreateDefaultDatagramTransport(AddressFamily family);

    class StreamConnection
    {
    public:
        // Stream operations preserve byte-stream semantics; calls do not define messages.
        StreamConnection(StreamConnection &&) noexcept = default;
        StreamConnection &operator=(StreamConnection &&other) noexcept
        {
            if (this != &other)
            {
                m_Registration.Reset();
                m_Transport = std::move(other.m_Transport);
                m_Registration = std::move(other.m_Registration);
                m_ReactorMode = other.m_ReactorMode;
            }
            return *this;
        }

        std::size_t SendSome(const void *data, std::size_t size);
        std::size_t ReceiveSome(void *data, std::size_t capacity);
        SocketIoResult<std::size_t> TrySendSome(const void *data, std::size_t size);
        SocketIoResult<std::size_t> TryReceiveSome(void *data, std::size_t capacity);
        void Watch(IoContext &context, IoInterest interest, IoContext::Handler handler);
        // Change interest after Watch(), for example to stop monitoring writes when a queue drains.
        bool UpdateInterest(IoInterest interest);
        bool SetTimeout(
            SocketTimeoutDirection direction,
            std::chrono::milliseconds timeout);
        void SendAll(const void *data, std::size_t size);
        void SendAll(const Buffer &buffer);
        std::uint64_t ReceiveSome(Buffer &buffer);

        void Close() noexcept
        {
            m_Registration.Reset();
            if (m_Transport)
                m_Transport->Close();
        }
        bool IsConnected() const noexcept
        {
            return m_Transport && m_Transport->IsConnected();
        }
        // 本端地址
        std::optional<SocketAddr> GetLocalAddr() const
        {
            return m_Transport ? m_Transport->GetLocalAddr() : std::nullopt;
        }
        // 对端地址
        std::optional<SocketAddr> GetPeerAddr() const
        {
            return m_Transport ? m_Transport->GetPeerAddr() : std::nullopt;
        }

    private:
        friend class StreamClient;
        friend class StreamServer;

        explicit StreamConnection(std::unique_ptr<StreamTransport> transport)
            : m_Transport(std::move(transport)) {}

        std::unique_ptr<StreamTransport> m_Transport;
        IoContext::Registration m_Registration;
        bool m_ReactorMode = false;
    };

    class StreamClient
    {
    public:
        // Inject a custom stream transport, or use the default TCP transport.
        StreamClient();
        explicit StreamClient(std::unique_ptr<StreamTransport> transport);
        StreamClient(const StreamClient &) = delete;
        StreamClient &operator=(const StreamClient &) = delete;
        StreamClient(StreamClient &&) noexcept = default;
        StreamClient &operator=(StreamClient &&other) noexcept
        {
            if (this != &other)
            {
                m_Registration.Reset();
                m_Transport = std::move(other.m_Transport);
                m_Registration = std::move(other.m_Registration);
                m_ReactorMode = other.m_ReactorMode;
            }
            return *this;
        }

        void Connect(const std::string &host, std::uint16_t port);
        // Starts an IP-address connection without blocking; finish it after writable readiness.
        SocketConnectStatus ConnectNonBlocking(const SocketAddr &address);
        // Call after writable readiness; connection errors are reported as NetworkError.
        SocketConnectStatus FinishConnect();
        bool SetTimeout(
            SocketTimeoutDirection direction,
            std::chrono::milliseconds timeout);
        std::size_t SendSome(const void *data, std::size_t size);
        std::size_t ReceiveSome(void *data, std::size_t capacity);
        SocketIoResult<std::size_t> TrySendSome(const void *data, std::size_t size);
        SocketIoResult<std::size_t> TryReceiveSome(void *data, std::size_t capacity);
        void Watch(IoContext &context, IoInterest interest, IoContext::Handler handler);
        // Change interest after Watch(), for example to stop monitoring writes when a queue drains.
        bool UpdateInterest(IoInterest interest);
        void SendAll(const void *data, std::size_t size);
        void SendAll(const Buffer &buffer);
        std::uint64_t ReceiveSome(Buffer &buffer);

        void Close() noexcept;
        bool IsConnected() const noexcept;
        std::optional<SocketAddr> GetLocalAddr() const;
        std::optional<SocketAddr> GetPeerAddr() const;

    private:
        std::unique_ptr<StreamTransport> m_Transport;
        IoContext::Registration m_Registration;
        bool m_ReactorMode = false;
    };

    class StreamServer
    {
    public:
        // Inject a custom stream server transport, or use the default TCP transport.
        StreamServer();
        explicit StreamServer(std::unique_ptr<StreamServerTransport> transport);
        StreamServer(const StreamServer &) = delete;
        StreamServer &operator=(const StreamServer &) = delete;
        StreamServer(StreamServer &&) noexcept = default;
        StreamServer &operator=(StreamServer &&other) noexcept
        {
            if (this != &other)
            {
                m_Registration.Reset();
                m_Transport = std::move(other.m_Transport);
                m_Registration = std::move(other.m_Registration);
                m_ReactorMode = other.m_ReactorMode;
            }
            return *this;
        }

        bool Listen(const SocketAddr &address, int backlog = 128);
        // Applies to accepted connections, not to the blocking Accept operation.
        bool SetTimeout(
            SocketTimeoutDirection direction,
            std::chrono::milliseconds timeout);
        std::optional<StreamConnection> Accept();
        SocketIoResult<StreamConnection> TryAccept();
        void Watch(IoContext &context, IoInterest interest, IoContext::Handler handler);
        void Close() noexcept;
        bool IsListening() const noexcept;
        std::optional<SocketAddr> GetLocalAddr() const;

    private:
        std::unique_ptr<StreamServerTransport> m_Transport;
        IoContext::Registration m_Registration;
        bool m_ReactorMode = false;
    };

    struct StreamSendQueueFlushResult
    {
        SocketIoStatus status = SocketIoStatus::Completed;
        std::size_t bytesSent = 0;
        std::size_t pendingBytes = 0;
    };

    class StreamSendQueue
    {
    public:
        // Not thread-safe. Capacity is fixed; enqueue accepts all bytes or leaves the queue unchanged.
        explicit StreamSendQueue(std::size_t capacityBytes);

        bool Enqueue(const void *data, std::size_t size);
        // Flushes at most byteBudget bytes; pending data remains queued on WouldBlock.
        StreamSendQueueFlushResult Flush(
            StreamConnection &connection,
            std::size_t byteBudget = 64 * 1024);
        StreamSendQueueFlushResult Flush(
            StreamClient &client,
            std::size_t byteBudget = 64 * 1024);

        std::size_t CapacityBytes() const noexcept { return m_CapacityBytes; }
        std::size_t PendingBytes() const noexcept { return m_PendingBytes; }
        bool Empty() const noexcept { return m_PendingBytes == 0; }

    private:
        using SendOperation =
            std::function<SocketIoResult<std::size_t>(const void *, std::size_t)>;

        StreamSendQueueFlushResult FlushWith(
            const SendOperation &send,
            std::size_t byteBudget);

        std::size_t m_CapacityBytes;
        std::size_t m_PendingBytes = 0;
        std::deque<std::vector<std::byte>> m_Chunks;
        std::size_t m_FrontOffset = 0;
    };

    class DatagramClient
    {
    public:
        // Inject a custom datagram transport, or use the default UDP transport.
        explicit DatagramClient(AddressFamily family = AddressFamily::IPv4)
            : m_Transport(CreateDefaultDatagramTransport(family)) {}
        explicit DatagramClient(std::unique_ptr<DatagramTransport> transport);
        DatagramClient(const DatagramClient &) = delete;
        DatagramClient &operator=(const DatagramClient &) = delete;
        DatagramClient(DatagramClient &&) noexcept = default;
        DatagramClient &operator=(DatagramClient &&other) noexcept
        {
            if (this != &other)
            {
                m_Registration.Reset();
                m_Transport = std::move(other.m_Transport);
                m_Registration = std::move(other.m_Registration);
                m_ReactorMode = other.m_ReactorMode;
            }
            return *this;
        }

        bool Bind(const SocketAddr &address);
        bool SetTimeout(
            SocketTimeoutDirection direction,
            std::chrono::milliseconds timeout);
        // Sends exactly one datagram; the returned size is the number of bytes sent.
        std::size_t SendTo(const SocketAddr &peer, const void *data, std::size_t size);
        SocketIoResult<std::size_t> TrySendTo(
            const SocketAddr &peer,
            const void *data,
            std::size_t size);
        void Watch(IoContext &context, IoInterest interest, IoContext::Handler handler);
        // Reports the sender and whether the supplied buffer truncated the datagram.
        DatagramReceiveResult ReceiveFrom(void *data, std::size_t capacity);
        SocketIoResult<DatagramReceiveResult> TryReceiveFrom(
            void *data,
            std::size_t capacity);
        void Close() noexcept;
        bool IsValid() const noexcept;
        std::optional<SocketAddr> GetLocalAddr() const;

    private:
        std::unique_ptr<DatagramTransport> m_Transport;
        IoContext::Registration m_Registration;
        bool m_ReactorMode = false;
    };

    class DatagramServer
    {
    public:
        // Inject a custom datagram transport, or use the default UDP transport.
        explicit DatagramServer(AddressFamily family = AddressFamily::IPv4)
            : m_Transport(CreateDefaultDatagramTransport(family)) {}
        explicit DatagramServer(std::unique_ptr<DatagramTransport> transport);
        DatagramServer(const DatagramServer &) = delete;
        DatagramServer &operator=(const DatagramServer &) = delete;
        DatagramServer(DatagramServer &&) noexcept = default;
        DatagramServer &operator=(DatagramServer &&other) noexcept
        {
            if (this != &other)
            {
                m_Registration.Reset();
                m_Transport = std::move(other.m_Transport);
                m_Registration = std::move(other.m_Registration);
                m_ReactorMode = other.m_ReactorMode;
            }
            return *this;
        }

        bool Bind(const SocketAddr &address);
        bool SetTimeout(
            SocketTimeoutDirection direction,
            std::chrono::milliseconds timeout);
        // Sends exactly one datagram; the returned size is the number of bytes sent.
        std::size_t SendTo(const SocketAddr &peer, const void *data, std::size_t size);
        SocketIoResult<std::size_t> TrySendTo(
            const SocketAddr &peer,
            const void *data,
            std::size_t size);
        void Watch(IoContext &context, IoInterest interest, IoContext::Handler handler);
        // Reports the sender and whether the supplied buffer truncated the datagram.
        DatagramReceiveResult ReceiveFrom(void *data, std::size_t capacity);
        SocketIoResult<DatagramReceiveResult> TryReceiveFrom(
            void *data,
            std::size_t capacity);
        void Close() noexcept;
        bool IsBound() const noexcept;
        std::optional<SocketAddr> GetLocalAddr() const;

    private:
        std::unique_ptr<DatagramTransport> m_Transport;
        IoContext::Registration m_Registration;
        bool m_ReactorMode = false;
    };
}
