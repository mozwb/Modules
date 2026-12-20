#pragma once

#include "Network/Endpoints.h"

namespace X_Y
{
    // 在一条已接受的连接和一条主动连出去的流之间双向搬字节。
    // 任一方结束或出错时，两个方向都尽快退出；返回前关闭两边。
    void Relay(StreamConnection &incoming, StreamClient &outgoing);
}
