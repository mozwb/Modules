#include "Network/LocalAddresses.h"

#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// FirstGatewayAddress 需要 Vista 以上的头
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

namespace
{
    std::string ToUtf8(const wchar_t *text)
    {
        if (text == nullptr)
            return {};

        const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (size <= 1)
            return {};

        std::string out(static_cast<std::size_t>(size - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
        return out;
    }

    std::string MacToString(const BYTE *data, ULONG length)
    {
        if (data == nullptr || length == 0)
            return {};

        static const char *hex = "0123456789ABCDEF";
        std::string out;
        for (ULONG i = 0; i < length; ++i)
        {
            if (i > 0)
                out += ':';
            out += hex[(data[i] >> 4) & 0x0F];
            out += hex[data[i] & 0x0F];
        }
        return out;
    }

    std::string SockaddrToIPv4(const sockaddr *address)
    {
        if (address == nullptr || address->sa_family != AF_INET)
            return {};

        const sockaddr_in *v4 = reinterpret_cast<const sockaddr_in *>(address);
        char buf[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &v4->sin_addr, buf, sizeof(buf)) == nullptr)
            return {};
        return buf;
    }

    void FillIP(X_Y::SocketAddr &target, const sockaddr *address)
    {
        if (address == nullptr || address->sa_family != AF_INET)
            return;

        const sockaddr_in *v4 = reinterpret_cast<const sockaddr_in *>(address);
        target.family = X_Y::AddressFamily::IPv4;
        target.port = 0;
        std::memcpy(target.ipBytes, &v4->sin_addr, 4);
    }
} // namespace

namespace X_Y
{
    std::vector<LocalInterface> LocalInterfaces()
    {
        std::vector<LocalInterface> result;

        const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS |
                            GAA_FLAG_SKIP_ANYCAST |
                            GAA_FLAG_SKIP_MULTICAST |
                            GAA_FLAG_SKIP_DNS_SERVER;

        ULONG size = 16 * 1024;
        std::vector<BYTE> buffer(size);

        ULONG status = ERROR_BUFFER_OVERFLOW;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            status = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                          reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data()), &size);
            if (status == NO_ERROR)
                break;
            if (status != ERROR_BUFFER_OVERFLOW)
                return result; // 其它错误：返回空，不抛
            buffer.resize(size);
        }
        if (status != NO_ERROR)
            return result;

        for (auto *entry = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
             entry != nullptr;
             entry = entry->Next)
        {
            LocalInterface item;
            item.device = ToUtf8(entry->FriendlyName);
            item.description = ToUtf8(entry->Description);
            item.mtu = entry->Mtu;
            item.up = entry->OperStatus == IfOperStatusUp;
            item.loopback = entry->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
            item.mac = MacToString(entry->PhysicalAddress, entry->PhysicalAddressLength);

            for (auto *unicast = entry->FirstUnicastAddress;
                 unicast != nullptr;
                 unicast = unicast->Next)
            {
                LocalAddress address;
                FillIP(address.address, unicast->Address.lpSockaddr);
                if (address.address.family != AddressFamily::IPv4)
                    continue;

                address.loopback = item.loopback;
                item.addresses.push_back(address);
            }

            if (entry->FirstGatewayAddress != nullptr)
                item.gateway = SockaddrToIPv4(entry->FirstGatewayAddress->Address.lpSockaddr);

            result.push_back(std::move(item));
        }

        return result;
    }
}

#else // ── Linux / POSIX ───────────────────────────────────────────────────

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <sys/socket.h>

#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace
{
    std::string MacToString(const unsigned char *data, unsigned int length)
    {
        if (data == nullptr || length == 0)
            return {};

        static const char *hex = "0123456789ABCDEF";
        std::string out;
        for (unsigned int i = 0; i < length; ++i)
        {
            if (i > 0)
                out += ':';
            out += hex[(data[i] >> 4) & 0x0F];
            out += hex[data[i] & 0x0F];
        }
        return out;
    }

    std::uint32_t ReadMtu(const std::string &device)
    {
        std::ifstream file("/sys/class/net/" + device + "/mtu");
        std::uint32_t value = 0;
        if (file >> value)
            return value;
        return 0;
    }

    // /proc/net/route 里 Destination=00000000 且带 RTF_GATEWAY 的是默认路由。
    // Gateway 字段是 32 位小端十六进制。
    std::map<std::string, std::string> ReadGateways()
    {
        std::map<std::string, std::string> result;

        std::ifstream routes("/proc/net/route");
        std::string line;
        std::getline(routes, line); // 表头

        while (std::getline(routes, line))
        {
            std::istringstream row(line);
            std::string device;
            std::string destination;
            std::string gateway;
            std::string flags;
            if (!(row >> device >> destination >> gateway >> flags))
                continue;

            if (destination != "00000000")
                continue;

            const unsigned long flagValue = std::strtoul(flags.c_str(), nullptr, 16);
            if ((flagValue & 0x0002) == 0) // RTF_GATEWAY
                continue;

            const unsigned long raw = std::strtoul(gateway.c_str(), nullptr, 16);
            in_addr address{};
            address.s_addr = static_cast<uint32_t>(raw);

            char buf[INET_ADDRSTRLEN] = {};
            if (inet_ntop(AF_INET, &address, buf, sizeof(buf)) != nullptr)
                result.emplace(device, buf);
        }

        return result;
    }
} // namespace

namespace X_Y
{
    std::vector<LocalInterface> LocalInterfaces()
    {
        std::vector<LocalInterface> result;
        std::map<std::string, std::size_t> indexes;

        const std::map<std::string, std::string> gateways = ReadGateways();

        ifaddrs *list = nullptr;
        if (getifaddrs(&list) != 0)
            return result;

        for (ifaddrs *entry = list; entry != nullptr; entry = entry->ifa_next)
        {
            if (entry->ifa_name == nullptr)
                continue;

            const std::string device = entry->ifa_name;

            auto found = indexes.find(device);
            if (found == indexes.end())
            {
                LocalInterface item;
                item.device = device;
                item.up = (entry->ifa_flags & IFF_UP) != 0;
                item.loopback = (entry->ifa_flags & IFF_LOOPBACK) != 0;
                item.mtu = ReadMtu(device);

                const auto gateway = gateways.find(device);
                if (gateway != gateways.end())
                    item.gateway = gateway->second;

                indexes.emplace(device, result.size());
                result.push_back(std::move(item));
                found = indexes.find(device);
            }

            LocalInterface &item = result[found->second];

            if (entry->ifa_addr == nullptr)
                continue;

            if (entry->ifa_addr->sa_family == AF_INET)
            {
                const sockaddr_in *v4 = reinterpret_cast<const sockaddr_in *>(entry->ifa_addr);

                LocalAddress address;
                address.address.family = AddressFamily::IPv4;
                address.address.port = 0;
                std::memcpy(address.address.ipBytes, &v4->sin_addr, 4);
                address.loopback = item.loopback;
                item.addresses.push_back(address);
            }
            else if (entry->ifa_addr->sa_family == AF_PACKET && item.mac.empty())
            {
                const sockaddr_ll *link = reinterpret_cast<const sockaddr_ll *>(entry->ifa_addr);
                item.mac = MacToString(link->sll_addr, link->sll_halen);
            }
        }

        freeifaddrs(list);
        return result;
    }
}

#endif

namespace X_Y
{
    std::string PrimaryLocalIPv4()
    {
        // UDP connect 只让内核查路由表并把 socket 绑到出口网卡，不发任何包。
        try
        {
            SocketHandle probe(AddressFamily::IPv4, SocketType::Datagram);

            const auto target = SocketAddr::Parse("8.8.8.8:53");
            if (!target)
                return {};

            probe.Connect(*target);

            const auto local = probe.GetLocalAddr();
            if (!local)
                return {};

            const std::string text = local->ToString(); // "10.58.194.223:64963"
            const std::size_t colon = text.rfind(':');
            return colon == std::string::npos ? text : text.substr(0, colon);
        }
        catch (...)
        {
            return {};
        }
    }
}
