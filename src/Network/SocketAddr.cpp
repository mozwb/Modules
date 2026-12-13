#include "Network/SocketHandleImpl.h"

#include "Network/NetworkError.h"

#include <charconv>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#endif

namespace X_Y
{
    namespace
    {
#ifdef _WIN32
        /**
         * @brief Windows 平台 Winsock 运行时 RAII 封装
         *
         * Winsock 是 Windows 下套接字库，使用前必须调用 WSAStartup 初始化，
         * 不再使用时调用 WSACleanup 释放资源。
         *
         * 构造函数：执行 WSAStartup，请求 Winsock 2.2 版本。
         * 析构函数：执行 WSACleanup，释放 Winsock 库。
         *
         * 注意：
         * 1. WSAStartup 是引用计数机制，多次启动需要对应次数清理；
         * 2. 静态对象析构时机是进程退出阶段，存在析构顺序风险；
         * 3. 禁止拷贝、移动，该类型只用来管理全局一次性初始化。
         */
        class WinsockRuntime
        {
        public:
            WinsockRuntime()
            {
                WSADATA data{};
                const int error = WSAStartup(MAKEWORD(2, 2), &data);
                if (error != 0)
                    throw NetworkError("WSAStartup", error, "failed to initialize Winsock");
            }

            ~WinsockRuntime() { WSACleanup(); }

            WinsockRuntime(const WinsockRuntime &) = delete;
            WinsockRuntime &operator=(const WinsockRuntime &) = delete;
            WinsockRuntime(WinsockRuntime &&) = delete;
            WinsockRuntime &operator=(WinsockRuntime &&) = delete;
        };
#endif

        /**
         * @brief 保证套接字运行时环境已经初始化
         *
         * Windows：第一次调用时构造 static WinsockRuntime，完成 Winsock 初始化；
         *          静态局部变量保证线程安全、只初始化一次；进程退出自动清理。
         * Linux / 其他平台：该函数是空实现，不需要套接字库初始化。
         *
         * 使用方式：在创建 socket、发起网络操作之前先调用一次。
         */
        void EnsureSocketRuntime()
        {
#ifdef _WIN32
            static WinsockRuntime runtime;
            (void)runtime;
#endif
        }

        bool ParseUnsigned(std::string_view text, std::uint32_t &value)
        {
            if (text.empty())
                return false;

            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            return result.ec == std::errc{} && result.ptr == text.data() + text.size();
        }

        std::optional<std::uint16_t> ParsePort(std::string_view text)
        {
            std::uint32_t port = 0;
            if (!ParseUnsigned(text, port) || port > UINT16_MAX)
                return std::nullopt;
            return static_cast<std::uint16_t>(port);
        }

        std::optional<SocketAddr> ConvertAddress(const sockaddr *native)
        {
            if (native == nullptr)
                return std::nullopt;

            SocketAddr address{};
            if (native->sa_family == AF_INET)
            {
                const auto *ipv4 = reinterpret_cast<const sockaddr_in *>(native);
                address.family = AddressFamily::IPv4;
                address.port = ntohs(ipv4->sin_port);
                std::memcpy(address.ipBytes, &ipv4->sin_addr, 4);
                return address;
            }
            if (native->sa_family == AF_INET6)
            {
                const auto *ipv6 = reinterpret_cast<const sockaddr_in6 *>(native);
                address.family = AddressFamily::IPv6;
                address.port = ntohs(ipv6->sin6_port);
                address.scopeId = ipv6->sin6_scope_id;
                std::memcpy(address.ipBytes, &ipv6->sin6_addr, 16);
                return address;
            }
            return std::nullopt;
        }

    }

    std::optional<SocketAddr> SocketAddr::Parse(std::string_view str)
    {
        EnsureSocketRuntime();
        if (str.empty())
            return std::nullopt;

        SocketAddr result{};
        std::string address;
        std::string_view portText;

        if (str.front() == '[')
        {
            const std::size_t closeBracket = str.find(']');
            if (closeBracket == std::string_view::npos ||
                closeBracket + 1 >= str.size() ||
                str[closeBracket + 1] != ':')
                return std::nullopt;

            result.family = AddressFamily::IPv6;
            address.assign(str.substr(1, closeBracket - 1));
            portText = str.substr(closeBracket + 2);

            const std::size_t scopeDelimiter = address.find('%');
            if (scopeDelimiter != std::string::npos)
            {
                if (!ParseUnsigned(
                        std::string_view(address).substr(scopeDelimiter + 1),
                        result.scopeId))
                    return std::nullopt;
                address.resize(scopeDelimiter);
            }
        }
        else
        {
            const std::size_t colon = str.rfind(':');
            if (colon == std::string_view::npos ||
                str.find(':') != colon)
                return std::nullopt;

            result.family = AddressFamily::IPv4;
            address.assign(str.substr(0, colon));
            portText = str.substr(colon + 1);
        }

        const auto port = ParsePort(portText);
        if (!port)
            return std::nullopt;
        result.port = *port;

        const int nativeFamily =
            result.family == AddressFamily::IPv4 ? AF_INET : AF_INET6;
        if (inet_pton(nativeFamily, address.c_str(), result.ipBytes) != 1)
            return std::nullopt;
        return result;
    }

    std::string SocketAddr::ToString() const
    {
        EnsureSocketRuntime();

        char address[INET6_ADDRSTRLEN]{};
        const int nativeFamily =
            family == AddressFamily::IPv4 ? AF_INET : family == AddressFamily::IPv6 ? AF_INET6
                                                                                    : 0;
        if (nativeFamily == 0 ||
            inet_ntop(nativeFamily, ipBytes, address, sizeof(address)) == nullptr)
            throw std::invalid_argument("SocketAddr contains an invalid address family or IP");

        std::string result;
        if (family == AddressFamily::IPv6)
        {
            result.reserve(std::char_traits<char>::length(address) + 16);
            result.push_back('[');
            result += address;
            if (scopeId != 0)
            {
                result.push_back('%');
                char scopeBuffer[std::numeric_limits<std::uint32_t>::digits10 + 2]{};
                const auto conversion = std::to_chars(
                    scopeBuffer,
                    scopeBuffer + sizeof(scopeBuffer),
                    scopeId);
                result.append(scopeBuffer, conversion.ptr);
            }
            result += "]:";
        }
        else
        {
            result = address;
            result.push_back(':');
        }

        char portBuffer[std::numeric_limits<std::uint16_t>::digits10 + 2]{};
        const auto conversion = std::to_chars(
            portBuffer,
            portBuffer + sizeof(portBuffer),
            port);
        result.append(portBuffer, conversion.ptr);
        return result;
    }

    namespace
    {
        std::vector<SocketAddr> ResolveAddresses(
            const std::string &host,
            std::uint16_t port,
            int sockType,
            int protocol)
        {
            if (host.empty())
                throw std::invalid_argument("host must not be empty");
            if (port == 0)
                throw std::invalid_argument("port must not be zero");

            EnsureSocketRuntime();

            std::vector<SocketAddr> res;
            const std::string service = std::to_string(port);

            addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = sockType;
            hints.ai_protocol = protocol;

            addrinfo *rawAddresses = nullptr;
            const int resolveError =
                getaddrinfo(host.c_str(), service.c_str(), &hints, &rawAddresses);
            if (resolveError != 0)
            {
#ifdef _WIN32
                throw NetworkError("getaddrinfo", resolveError, gai_strerrorA(resolveError));
#else
                throw NetworkError("getaddrinfo", resolveError, gai_strerror(resolveError));
#endif
            }

            const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> addresses(
                rawAddresses,
                &freeaddrinfo);

            for (const addrinfo *entry = addresses.get();
                 entry != nullptr;
                 entry = entry->ai_next)
            {
                auto address = ConvertAddress(entry->ai_addr);
                if (!address)
                    continue;
                res.push_back(*address);
            }
            if (res.empty())
                throw NetworkError("getaddrinfo", 0, "no usable address was returned");
            return res;
        }
    }

    std::vector<SocketAddr> ResolveTcpAddresses(const std::string &host, std::uint16_t port)
    {
        return ResolveAddresses(host, port, SOCK_STREAM, IPPROTO_TCP);
    }

    std::vector<SocketAddr> ResolveUdpAddresses(const std::string &host, std::uint16_t port)
    {
        return ResolveAddresses(host, port, SOCK_DGRAM, IPPROTO_UDP);
    }
}