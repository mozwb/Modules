#include "Network/Endpoints.h"
#include "Network/Relay.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <thread>
#include <utility>

namespace
{
    using namespace X_Y;

    void Require(bool condition, const char *message)
    {
        if (!condition)
        {
            std::cerr << "Network relay test failed: " << message << '\n';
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

    void TestRelayEcho()
    {
        // 终点服务器：收到什么就发回什么。
        StreamServer echoServer;
        Require(echoServer.Listen(Loopback(0)), "echo server should listen");
        const auto echoAddress = echoServer.GetLocalAddr();
        Require(echoAddress.has_value(), "echo server should report its address");

        std::thread echoThread([&echoServer]
        {
            auto accepted = echoServer.Accept();
            if (!accepted)
                return;

            auto &connection = *accepted;
            std::array<char, 4096> buffer{};
            try
            {
                for (;;)
                {
                    const std::size_t got = connection.ReceiveSome(buffer.data(), buffer.size());
                    if (got == 0)
                        break;
                    connection.SendAll(buffer.data(), got);
                }
            }
            catch (const std::exception &)
            {
            }
        });

        // 入口服务器：Accept 之后，把连接通过 Relay 交给 echoServer。
        StreamServer ingressServer;
        Require(ingressServer.Listen(Loopback(0)), "ingress server should listen");
        const auto ingressAddress = ingressServer.GetLocalAddr();
        Require(ingressAddress.has_value(), "ingress server should report its address");

        const std::uint16_t echoPort = echoAddress->port;
        std::thread relayThread([&ingressServer, echoPort]
        {
            auto accepted = ingressServer.Accept();
            if (!accepted)
                return;
            try
            {
                StreamClient outgoing;
                outgoing.Connect("127.0.0.1", echoPort);
                Relay(*accepted, outgoing);
            }
            catch (const std::exception &exception)
            {
                std::cerr << "relay thread: " << exception.what() << '\n';
            }
        });

        StreamClient client;
        client.Connect("127.0.0.1", ingressAddress->port);
        client.SetTimeout(
            SocketTimeoutDirection::Receive, std::chrono::seconds(5));

        std::string payload;
        payload.reserve(128 * 1024);
        for (std::size_t i = 0; i < 128 * 1024; ++i)
            payload.push_back(static_cast<char>('a' + (i % 26)));

        client.SendAll(payload.data(), payload.size());

        std::string echoed(payload.size(), '\0');
        std::size_t total = 0;
        try
        {
            while (total < echoed.size())
            {
                const std::size_t got = client.ReceiveSome(
                    echoed.data() + total, echoed.size() - total);
                if (got == 0)
                    break;
                total += got;
            }
        }
        catch (const std::exception &)
        {
            Require(false, "client should receive the relayed bytes without an error");
        }

        Require(total == payload.size(), "relay should return all bytes");
        Require(echoed == payload, "relayed payload should be identical");

        client.Close();
        relayThread.join();
        echoThread.join();
    }
}

int main()
{
    TestRelayEcho();
    return 0;
}
