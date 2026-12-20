#include "Network/Socks5.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace
{
    using namespace X_Y;

    bool ReadExact(StreamConnection &stream, void *data, std::size_t size)
    {
        auto *cursor = static_cast<unsigned char *>(data);
        while (size > 0)
        {
            const std::size_t got = stream.ReceiveSome(cursor, size);
            if (got == 0)
                return false;
            cursor += got;
            size -= got;
        }
        return true;
    }

    void SendBytes(StreamConnection &stream, const void *data, std::size_t size)
    {
        stream.SendAll(data, size);
    }
}

namespace X_Y
{
    std::optional<Target> Socks5::Handshake(
        StreamConnection &client, std::string &error)
    {
        // greeting: VER, NMETHODS, METHODS...
        std::array<unsigned char, 2> greeting{};
        if (!ReadExact(client, greeting.data(), greeting.size()))
        {
            error = "browser closed during SOCKS5 greeting";
            return std::nullopt;
        }
        if (greeting[0] != 0x05)
        {
            error = "not a SOCKS5 greeting";
            return std::nullopt;
        }
        if (greeting[1] == 0)
        {
            error = "SOCKS5 greeting has no methods";
            return std::nullopt;
        }

        std::vector<unsigned char> methods(greeting[1]);
        if (!ReadExact(client, methods.data(), methods.size()))
        {
            error = "browser closed during SOCKS5 methods";
            return std::nullopt;
        }
        if (std::find(methods.begin(), methods.end(), 0x00) == methods.end())
        {
            const std::array<unsigned char, 2> noMethod{0x05, 0xFF};
            SendBytes(client, noMethod.data(), noMethod.size());
            error = "browser does not offer SOCKS5 no-authentication";
            return std::nullopt;
        }
        const std::array<unsigned char, 2> chooseNoAuth{0x05, 0x00};
        SendBytes(client, chooseNoAuth.data(), chooseNoAuth.size());

        // request: VER, CMD, RSV, ATYP, DST.ADDR, DST.PORT
        std::array<unsigned char, 4> request{};
        if (!ReadExact(client, request.data(), request.size()))
        {
            error = "browser closed during SOCKS5 request";
            return std::nullopt;
        }
        if (request[0] != 0x05 || request[2] != 0x00)
        {
            error = "invalid SOCKS5 request header";
            return std::nullopt;
        }
        if (request[1] != 0x01)
        {
            SendReply(client, Reply::CommandNotSupported);
            error = "only SOCKS5 CONNECT is supported";
            return std::nullopt;
        }

        Target target;
        switch (request[3])
        {
        case 0x01:
        {
            std::array<unsigned char, 4> address{};
            if (!ReadExact(client, address.data(), address.size()))
            {
                error = "browser closed during IPv4 address";
                return std::nullopt;
            }
            target.host = std::to_string(address[0]) + "." +
                          std::to_string(address[1]) + "." +
                          std::to_string(address[2]) + "." +
                          std::to_string(address[3]);
            break;
        }
        case 0x03:
        {
            unsigned char length = 0;
            if (!ReadExact(client, &length, sizeof(length)))
            {
                error = "browser closed during domain length";
                return std::nullopt;
            }
            if (length == 0)
            {
                SendReply(client, Reply::GeneralFailure);
                error = "empty SOCKS5 domain";
                return std::nullopt;
            }
            target.host.resize(length);
            if (!ReadExact(client, target.host.data(), target.host.size()))
            {
                error = "browser closed during domain name";
                return std::nullopt;
            }
            for (unsigned char c : target.host)
            {
                if (c <= 0x20 || c == 0x7F)
                {
                    SendReply(client, Reply::GeneralFailure);
                    error = "SOCKS5 domain contains whitespace or control bytes";
                    return std::nullopt;
                }
            }
            break;
        }
        case 0x04:
        {
            // M0 只处理 IPv4 和域名；IPv6 目标留到后面。
            std::array<unsigned char, 16> ignored{};
            if (!ReadExact(client, ignored.data(), ignored.size()))
            {
                error = "browser closed during IPv6 address";
                return std::nullopt;
            }
            std::array<unsigned char, 2> port{};
            ReadExact(client, port.data(), port.size());
            SendReply(client, Reply::AddressTypeNotSupported);
            error = "IPv6 targets are not supported in M0";
            return std::nullopt;
        }
        default:
            SendReply(client, Reply::AddressTypeNotSupported);
            error = "unknown SOCKS5 address type";
            return std::nullopt;
        }

        std::array<unsigned char, 2> portBytes{};
        if (!ReadExact(client, portBytes.data(), portBytes.size()))
        {
            error = "browser closed during port";
            return std::nullopt;
        }
        target.port = static_cast<std::uint16_t>(
            (static_cast<unsigned>(portBytes[0]) << 8) | portBytes[1]);
        if (target.port == 0)
        {
            SendReply(client, Reply::GeneralFailure);
            error = "SOCKS5 target port is zero";
            return std::nullopt;
        }
        return target;
    }

    void Socks5::SendReply(StreamConnection &client, Reply reply)
    {
        // BND.ADDR 填 0.0.0.0，BND.PORT 填 0；M0 不需要真实绑定地址。
        const std::array<unsigned char, 10> message{
            0x05, static_cast<unsigned char>(reply), 0x00, 0x01,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        SendBytes(client, message.data(), message.size());
    }
}
