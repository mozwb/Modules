#pragma once

#include "Memory/Memory.h"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace X_Y
{
    class StreamClient;
    class StreamConnection;

    // 一次 CONNECT 的目标：域名或 IPv4 字符串 + 端口。
    struct Target
    {
        std::string host;
        std::uint16_t port = 0;
    };

    // 协议错误：报文非法、序列化输入非法。
    class HttpError : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    // ── 方法 ──
    // 必须 enum class：winnt.h 里有 #define DELETE，裸枚举值会被宏替换掉。
    enum class HttpMethod
    {
        Get,
        Post,
        Head,
        Put,
        Delete,
        Options,
        Trace,
        Connect,
        Invalid
    };

    // 解析失败返回 Invalid，绝不回退成某个合法方法。
    HttpMethod MethodFromString(std::string_view text) noexcept;
    const char *MethodToString(HttpMethod method) noexcept;

    // ── 头 ──
    // 有序、允许重名（Cookie / Set-Cookie 需要多条）
    using Headers = std::vector<std::pair<std::string, std::string>>;

    // 全部大小写不敏感
    const std::string *FindHeader(const Headers &headers, std::string_view name);
    void AddHeader(Headers &headers, const std::string &name, const std::string &value);
    void SetHeader(Headers &headers, const std::string &name, const std::string &value);
    bool RemoveHeader(Headers &headers, std::string_view name);

    // ── 两个容器 ──
    struct Request
    {
        HttpMethod method = HttpMethod::Invalid;
        std::string target;          // "/messages?since=3"
        std::string version = "1.1"; // 当前仅支持1.0 /1.1
        Headers headers;
        Buffer body;
    };

    struct Response
    {
        int status = 200;
        Headers headers;
        Buffer body;
    };

    // 文本 body + Content-Type，省掉每次手写两行
    void SetText(Response &response, std::string_view text,
                 std::string_view contentType = "text/plain; charset=utf-8");
    void SetText(Request &request, std::string_view text,
                 std::string_view contentType = "text/plain; charset=utf-8");

    // ── 收：解析 ──
    // 三态而不是 bool：数据不够不是错误，协议不对才是错误。
    enum class HttpParseStatus
    {
        NeedMore,
        Complete,
        Error
    };

    // 一个状态机，两个方向。TCP 是流：Feed 可以喂半个消息；响应支持 Content-Length、
    // chunked body，以及以连接关闭作为结束标记的 body。
    // 一次只处理一个消息，Complete 之后多来的字节不解析（不做 keep-alive）。
    class HttpParser
    {
    public:
        enum class Kind
        {
            Request,
            Response
        };

        static constexpr std::size_t MaxHeaderBytes = 16 * 1024;
        static constexpr std::uint64_t MaxBodyBytes = 1024ull * 1024;

        explicit HttpParser(Kind kind = Kind::Request) : kind(kind) {}

        HttpParseStatus Feed(const void *data, std::size_t size);
        HttpParseStatus Feed(const Buffer &buffer);
        // Call when the peer closes the stream; completes close-delimited responses.
        HttpParseStatus EndOfInput();

        // Set before parsing a response to a HEAD request; Reset clears this flag.
        void SetResponseToHead(bool value = true) noexcept { responseToHead = value; }

        const Request &GetRequest() const noexcept { return request; }    // Kind::Request
        const Response &GetResponse() const noexcept { return response; } // Kind::Response
        const std::string &GetError() const noexcept { return error; }

        void Reset();

    private:
            enum class Phase
        {
            StartLine,
            Headers,
            Body,
            CloseDelimitedBody,
            ChunkSize,
            ChunkData,
            ChunkDataCrlf,
            Trailers,
            Done,
            Failed
        };

        HttpParseStatus Decode();
        bool Fail(const std::string &why);
        bool ParseStartLine(const std::string &line);
        bool ParseHeaderLine(const std::string &line);
        bool BeginBody();

        Kind kind;
        Phase phase = Phase::StartLine;
        std::string pending; // 还没消费的字节
        std::string error;
        Request request;
        Response response;
        Buffer body;
        std::size_t headerBytes = 0;
        std::uint64_t bodyRemaining = 0;
        bool responseToHead = false;
    };

    // ── 发：序列化 ──
    // Content-Length 由这里按 body 字节数算，调用方写的一律丢掉。
    // 不自动加 Connection：服务器里自己设 "Connection: close"。
    // 头名/头值含 CR 或 LF 会抛 HttpError（防响应拆分）。
    std::string ToBytes(const Request &request);
    std::string ToBytes(const Response &response);

    // HTTP CONNECT 控制协议：客户端与服务端在一条流上协商“要连哪个 host:port”。
    // 收到 200 之后，这条流就交给调用方当普通字节管道使用。
    class HttpConnect
    {
    public:
        static std::string Authority(const Target &target);
        static std::optional<Target> ParseAuthority(
            std::string_view authority, std::string &error);

        static void SendRequest(StreamClient &stream, const Target &target);

        // 读 CONNECT 请求；失败时 error 里有原因。网络异常会在函数内部捕获。
        static std::optional<Target> ReadRequest(
            StreamConnection &stream, std::string &error);

        // 200 成功；其它状态码时 body 作为诊断信息发出。
        static void SendResponse(
            StreamConnection &stream, int status, std::string_view body = {});

        // 读响应并确认是 200；其它情况抛 std::runtime_error。
        static void ReadResponse(StreamClient &stream);
    };
}
