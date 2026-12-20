#pragma once

#include "Network/Endpoints.h"
#include "Network/http.h"

#include <optional>
#include <string>

namespace X_Y
{
    /**
     * @brief SOCKS5 本地代理握手模块（M0）
     *
     * 用途：本地浏览器 -> X_Y 代理 -> 远端 TCP 服务，实现应用层 TCP 隧道。
     * 仅作为本机调试代理，建议监听 127.0.0.1，不适合公网开放。
     *
     * 支持：
     *   - 认证方式：NO AUTH (0x00)
     *   - 命令：CONNECT (0x01)
     *   - 目标地址：IPv4、域名
     *
     * 限制：
     *   - 不支持账号密码认证、GSSAPI
     *   - 不支持 BIND、UDP ASSOCIATE
     *   - 不支持 IPv6 目标
     *   - 成功应答 BND 固定 0.0.0.0:0，部分严格客户端可能异常
     *   - ReadExact 适合阻塞流；直接接入非阻塞 Reactor 需要改成状态机
     *   - 无握手超时、完善域名校验、发送失败检测
     *   - 部分错误分支不返回标准 SOCKS5 reply
     *
     * 调用：
     *   auto target = Handshake(client, error);
     *   成功后，上层建立到 target 的上游连接并双向转发流量。
     */
    class Socks5
    {
    public:
        enum class Reply : unsigned char
        {
            Succeeded = 0x00,
            GeneralFailure = 0x01,
            NotAllowed = 0x02,
            NetworkUnreachable = 0x03,
            HostUnreachable = 0x04,
            ConnectionRefused = 0x05,
            TtlExpired = 0x06,
            CommandNotSupported = 0x07,
            AddressTypeNotSupported = 0x08
        };

        // 完成 greeting 和 CONNECT 请求的读取。成功后浏览器还在等回复，
        // 调用方要等隧道真正建好后再调用 SendReply(Succeeded)。
        static std::optional<Target> Handshake(
            StreamConnection &client, std::string &error);

        static void SendReply(StreamConnection &client, Reply reply);
    };
}
