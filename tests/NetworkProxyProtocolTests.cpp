#include "Network/Endpoints.h"
#include "Network/http.h"
#include "Network/Socks5.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace
{
    using namespace X_Y;

    void Require(bool condition, const char *message)
    {
        if (!condition)
        {
            std::cerr << "Network proxy protocol test failed: " << message << '\n';
            std::exit(EXIT_FAILURE);
        }
    }

    SocketAddr Loopback(std::uint16_t port)
    {
        SocketAddr address{};
        address.family = AddressFamily::IPv4;
        address.ipBytes[0] = 127;
        address.ipBytes[3] = 1;
        address.port = port;
        return address;
    }

    void ReadExactly(StreamClient &client, void *data, std::size_t size)
    {
        auto *cursor = static_cast<unsigned char *>(data);
        while (size > 0)
        {
            const std::size_t got = client.ReceiveSome(cursor, size);
            Require(got != 0, "connection closed while reading a test reply");
            cursor += got;
            size -= got;
        }
    }

    void TestAuthorityParsing()
    {
        std::string error;
        const auto parsed = HttpConnect::ParseAuthority("example.com:443", error);
        Require(parsed.has_value(), "valid authority should parse");
        Require(parsed->host == "example.com" && parsed->port == 443,
                "parsed authority should preserve host and port");

        Require(!HttpConnect::ParseAuthority("example.com", error).has_value(),
                "authority without a port should be rejected");
        Require(!HttpConnect::ParseAuthority("example.com:0", error).has_value(),
                "port zero should be rejected");
        Require(!HttpConnect::ParseAuthority("example.com:70000", error).has_value(),
                "out-of-range port should be rejected");
        Require(!HttpConnect::ParseAuthority("example.com:abc", error).has_value(),
                "non-numeric port should be rejected");
    }

    void TestHttpConnectLoopback()
    {
        StreamServer listener;
        Require(listener.Listen(Loopback(0)), "HTTP CONNECT test server should listen");
        const auto address = listener.GetLocalAddr();
        Require(address.has_value(), "HTTP CONNECT test server should report its address");

        std::thread serverThread([&listener]
        {
            try
            {
                auto accepted = listener.Accept();
                Require(accepted.has_value(), "HTTP CONNECT test server should accept");
                std::string error;
                const auto target = HttpConnect::ReadRequest(*accepted, error);
                Require(target.has_value(), "server should parse the CONNECT request");
                Require(target->host == "example.com" && target->port == 443,
                        "server should recover the requested target");
                HttpConnect::SendResponse(*accepted, 200);
            }
            catch (const std::exception &)
            {
                Require(false, "HTTP CONNECT server thread threw");
            }
        });

        StreamClient client;
        client.Connect("127.0.0.1", address->port);
        client.SetTimeout(SocketTimeoutDirection::Receive, std::chrono::seconds(5));
        try
        {
            HttpConnect::SendRequest(client, Target{"example.com", 443});
            HttpConnect::ReadResponse(client);
        }
        catch (const std::exception &)
        {
            Require(false, "client should complete the CONNECT round-trip");
        }

        client.Close();
        serverThread.join();
    }

    void TestSocks5Handshake()
    {
        StreamServer listener;
        Require(listener.Listen(Loopback(0)), "SOCKS5 test server should listen");
        const auto address = listener.GetLocalAddr();
        Require(address.has_value(), "SOCKS5 test server should report its address");

        std::thread serverThread([&listener]
        {
            try
            {
                auto accepted = listener.Accept();
                Require(accepted.has_value(), "SOCKS5 test server should accept");
                std::string error;
                const auto target = Socks5::Handshake(*accepted, error);
                Require(target.has_value(), "server should complete the SOCKS5 handshake");
                Require(target->host == "example.com" && target->port == 443,
                        "server should recover the SOCKS5 target");
                Socks5::SendReply(*accepted, Socks5::Reply::Succeeded);
            }
            catch (const std::exception &)
            {
                Require(false, "SOCKS5 server thread threw");
            }
        });

        StreamClient client;
        client.Connect("127.0.0.1", address->port);
        client.SetTimeout(SocketTimeoutDirection::Receive, std::chrono::seconds(5));

        const std::array<unsigned char, 3> greeting{0x05, 0x01, 0x00};
        client.SendAll(greeting.data(), greeting.size());
        std::array<unsigned char, 2> method{};
        ReadExactly(client, method.data(), method.size());
        Require(method[0] == 0x05 && method[1] == 0x00,
                "server should choose SOCKS5 no-authentication");

        const std::string host = "example.com";
        std::vector<unsigned char> request{0x05, 0x01, 0x00, 0x03,
                                           static_cast<unsigned char>(host.size())};
        request.insert(request.end(), host.begin(), host.end());
        request.push_back(0x01);
        request.push_back(0xBB);
        client.SendAll(request.data(), request.size());

        std::array<unsigned char, 10> reply{};
        ReadExactly(client, reply.data(), reply.size());
        Require(reply[0] == 0x05 && reply[1] == 0x00,
                "server should send SOCKS5 success reply");

        client.Close();
        serverThread.join();
    }

    void TestSocks5RejectsMissingNoAuth()
    {
        StreamServer listener;
        Require(listener.Listen(Loopback(0)), "SOCKS5 rejection test server should listen");
        const auto address = listener.GetLocalAddr();
        Require(address.has_value(), "SOCKS5 rejection test server should report its address");

        std::thread serverThread([&listener]
        {
            try
            {
                auto accepted = listener.Accept();
                Require(accepted.has_value(), "SOCKS5 rejection test server should accept");
                std::string error;
                const auto target = Socks5::Handshake(*accepted, error);
                Require(!target.has_value(), "client without no-auth should be rejected");
                Require(!error.empty(), "rejected handshake should report an error");
            }
            catch (const std::exception &)
            {
                Require(false, "SOCKS5 rejection server thread threw");
            }
        });

        StreamClient client;
        client.Connect("127.0.0.1", address->port);
        client.SetTimeout(SocketTimeoutDirection::Receive, std::chrono::seconds(5));
        const std::array<unsigned char, 3> greeting{0x05, 0x01, 0x02};
        client.SendAll(greeting.data(), greeting.size());
        std::array<unsigned char, 2> method{};
        ReadExactly(client, method.data(), method.size());
        Require(method[0] == 0x05 && method[1] == 0xFF,
                "server should answer 05 FF when no-auth is not offered");

        client.Close();
        serverThread.join();
    }
}

int main()
{
    TestAuthorityParsing();
    TestHttpConnectLoopback();
    TestSocks5Handshake();
    TestSocks5RejectsMissingNoAuth();
    return 0;
}
