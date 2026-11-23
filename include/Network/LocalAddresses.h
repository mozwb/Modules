#pragma once

#include "Network/SocketHandle.h"

#include <cstdint>
#include <string>
#include <vector>

namespace X_Y
{
    // 一个网卡上的一个 IPv4 地址（目前只收 IPv4，port 恒为 0）
    struct LocalAddress
    {
        SocketAddr address{};
        bool loopback = false;
    };

    // 一块网卡
    struct LocalInterface
    {
        std::string device;      // Windows: 友好名（"WLAN" / "以太网"）；Linux: "eth0"
        std::string description; // Windows: 网卡描述；Linux: 空
        std::string mac;         // "AA:BB:CC:DD:EE:FF"，拿不到为空
        std::uint32_t mtu = 0;   // 拿不到为 0
        std::string gateway;     // IPv4 默认网关，拿不到为空
        bool up = true;
        bool loopback = false;
        std::vector<LocalAddress> addresses;
    };

    // 枚举本机网络接口。
    // Windows: GetAdaptersAddresses；Linux: getifaddrs + /proc/net/route + /sys/class/net。
    // 出错时返回空数组，不抛异常。
    std::vector<LocalInterface> LocalInterfaces();

    // 本机默认出口的 IPv4（用 UDP connect 选路，不发任何包）。失败返回空串。
    std::string PrimaryLocalIPv4();
}
