#include "Network/http.h"

#include "Network/Endpoints.h"
#include "Core/Core.h"

#include <charconv>

namespace X_Y
{
    namespace
    {
        bool IsTokenChar(unsigned char c) noexcept
        {
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                (c >= 'a' && c <= 'z'))
                return true;

            switch (c)
            {
            case '!':
            case '#':
            case '$':
            case '%':
            case '&':
            case '\'':
            case '*':
            case '+':
            case '-':
            case '.':
            case '^':
            case '_':
            case '`':
            case '|':
            case '~':
                return true;
            default:
                return false;
            }
        }

        bool IsValidFieldName(std::string_view name) noexcept
        {
            if (name.empty())
                return false;
            for (unsigned char c : name)
            {
                if (!IsTokenChar(c))
                    return false;
            }
            return true;
        }

        bool IsValidFieldValue(std::string_view value) noexcept
        {
            for (unsigned char c : value)
            {
                if ((c < 0x20 && c != '\t') || c == 0x7f)
                    return false;
            }
            return true;
        }

        std::string_view TrimOws(std::string_view value) noexcept
        {
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t'))
                value.remove_prefix(1);
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
                value.remove_suffix(1);
            return value;
        }

        bool IsBodyForbiddenStatus(int status) noexcept
        {
            return (status >= 100 && status < 200) ||
                   status == 204 || status == 205 || status == 304;
        }

        // "HTTP/1.1" -> "1.1"，只认 1.0 / 1.1
        bool ParseVersion(const std::string &text, std::string &out)
        {
            if (!Utils::starts_with(text, "HTTP/"))
                return false;

            const std::string digits = text.substr(5);
            if (digits != "1.0" && digits != "1.1")
                return false;

            out = digits;
            return true;
        }

        // HTTP 状态码的英文短语。只给序列化用，不对外暴露。
        const char *ReasonPhrase(int status) noexcept
        {
            switch (status)
            {
            case 200:
                return "OK";
            case 201:
                return "Created";
            case 204:
                return "No Content";
            case 301:
                return "Moved Permanently";
            case 302:
                return "Found";
            case 304:
                return "Not Modified";
            case 400:
                return "Bad Request";
            case 403:
                return "Forbidden";
            case 404:
                return "Not Found";
            case 405:
                return "Method Not Allowed";
            case 413:
                return "Payload Too Large";
            case 431:
                return "Request Header Fields Too Large";
            case 500:
                return "Internal Server Error";
            case 501:
                return "Not Implemented";
            default:
                return "Unknown";
            }
        }

        void AppendHeaders(std::string &out, const Headers &headers)
        {
            for (const auto &header : headers)
            {
                if (!IsValidFieldName(header.first))
                    throw HttpError("invalid header name: " + header.first);
                if (!IsValidFieldValue(header.second))
                    throw HttpError("invalid header value: " + header.first);

                // 长度只认 AppendBody 里算的那个
                if (Utils::equals_ignore_case(header.first, "Content-Length"))
                    continue;

                out += header.first;
                out += ": ";
                out += header.second;
                out += "\r\n";
            }
        }

        void AppendBody(std::string &out, const Buffer &body)
        {
            out += "Content-Length: ";
            out += std::to_string(body.Size);
            out += "\r\n\r\n";

            if (body.Size > 0 && body.Data != nullptr)
                out.append(reinterpret_cast<const char *>(body.Data),
                           static_cast<std::size_t>(body.Size));
        }
    } // namespace

    // ── 方法 ─────────────────────────────────────────────────────────────

    HttpMethod MethodFromString(std::string_view text) noexcept
    {
        if (text == "GET")
            return HttpMethod::Get;
        if (text == "POST")
            return HttpMethod::Post;
        if (text == "HEAD")
            return HttpMethod::Head;
        if (text == "PUT")
            return HttpMethod::Put;
        if (text == "DELETE")
            return HttpMethod::Delete;
        if (text == "OPTIONS")
            return HttpMethod::Options;
        if (text == "TRACE")
            return HttpMethod::Trace;
        if (text == "CONNECT")
            return HttpMethod::Connect;
        return HttpMethod::Invalid;
    }

    const char *MethodToString(HttpMethod method) noexcept
    {
        switch (method)
        {
        case HttpMethod::Get:
            return "GET";
        case HttpMethod::Post:
            return "POST";
        case HttpMethod::Head:
            return "HEAD";
        case HttpMethod::Put:
            return "PUT";
        case HttpMethod::Delete:
            return "DELETE";
        case HttpMethod::Options:
            return "OPTIONS";
        case HttpMethod::Trace:
            return "TRACE";
        case HttpMethod::Connect:
            return "CONNECT";
        case HttpMethod::Invalid:
        default:
            return "INVALID";
        }
    }

    // ── 头 ───────────────────────────────────────────────────────────────

    const std::string *FindHeader(const Headers &headers, std::string_view name)
    {
        const std::string target(name);
        for (const auto &header : headers)
        {
            if (Utils::equals_ignore_case(header.first, target))
                return &header.second;
        }
        return nullptr;
    }

    void AddHeader(Headers &headers, const std::string &name, const std::string &value)
    {
        headers.emplace_back(name, value);
    }

    void SetHeader(Headers &headers, const std::string &name, const std::string &value)
    {
        for (auto &header : headers)
        {
            if (Utils::equals_ignore_case(header.first, name))
            {
                header.second = value;
                return;
            }
        }
        headers.emplace_back(name, value);
    }

    bool RemoveHeader(Headers &headers, std::string_view name)
    {
        const std::string target(name);
        bool removed = false;
        for (auto it = headers.begin(); it != headers.end();)
        {
            if (Utils::equals_ignore_case(it->first, target))
            {
                it = headers.erase(it);
                removed = true;
            }
            else
            {
                ++it;
            }
        }
        return removed;
    }

    // ── 容器 ─────────────────────────────────────────────────────────────

    namespace
    {
        void SetTextBody(Headers &headers, Buffer &body, std::string_view text,
                         std::string_view contentType)
        {
            SetHeader(headers, "Content-Type", std::string(contentType));
            body.Overwrite(text.data(), text.size());
        }
    }

    void SetText(Response &response, std::string_view text, std::string_view contentType)
    {
        SetTextBody(response.headers, response.body, text, contentType);
    }

    void SetText(Request &request, std::string_view text, std::string_view contentType)
    {
        SetTextBody(request.headers, request.body, text, contentType);
    }

    // ── 解析 ─────────────────────────────────────────────────────────────

    void HttpParser::Reset()
    {
        phase = Phase::StartLine;
        pending.clear();
        error.clear();
        request = Request{};
        response = Response{};
        body = Buffer{};
        headerBytes = 0;
        bodyRemaining = 0;
        responseToHead = false;
    }

    bool HttpParser::Fail(const std::string &why)
    {
        phase = Phase::Failed;
        error = why;
        return false;
    }

    HttpParseStatus HttpParser::Feed(const void *data, std::size_t size)
    {
        if (phase == Phase::Failed)
            return HttpParseStatus::Error;

        // 一次只处理一个消息：Complete 之后多来的字节不解析
        if (phase == Phase::Done)
            return HttpParseStatus::Complete;

        if (data != nullptr && size > 0)
            pending.append(static_cast<const char *>(data), size);

        return Decode();
    }

    HttpParseStatus HttpParser::Feed(const Buffer &buffer)
    {
        return Feed(buffer.Data, static_cast<std::size_t>(buffer.Size));
    }

    HttpParseStatus HttpParser::EndOfInput()
    {
        const HttpParseStatus status = Decode();
        if (status != HttpParseStatus::NeedMore)
            return status;

        if (phase != Phase::CloseDelimitedBody)
        {
            Fail("connection closed before HTTP message was complete");
            return HttpParseStatus::Error;
        }

        if (kind == Kind::Response)
            response.body = std::move(body);
        else
            request.body = std::move(body);

        phase = Phase::Done;
        return HttpParseStatus::Complete;
    }

    HttpParseStatus HttpParser::Decode()
    {
        while (true)
        {
            switch (phase)
            {
            case Phase::StartLine:
            case Phase::Headers:
            {
                const std::size_t end = pending.find("\r\n");
                if (end == std::string::npos)
                {
                    // 一行都没凑齐：此时 pending 全是头字节
                    if (pending.size() > MaxHeaderBytes)
                    {
                        Fail("header block too large");
                        return HttpParseStatus::Error;
                    }
                    return HttpParseStatus::NeedMore;
                }

                const std::string line = pending.substr(0, end);
                pending.erase(0, end + 2);

                headerBytes += line.size() + 2;
                if (headerBytes > MaxHeaderBytes)
                {
                    Fail("header block too large");
                    return HttpParseStatus::Error;
                }

                if (phase == Phase::StartLine)
                {
                    if (!ParseStartLine(line))
                        return HttpParseStatus::Error;
                    phase = Phase::Headers;
                }
                else if (line.empty())
                {
                    if (!BeginBody())
                        return HttpParseStatus::Error;
                }
                else if (!ParseHeaderLine(line))
                {
                    return HttpParseStatus::Error;
                }
                break;
            }

            case Phase::Body:
            {
                if (pending.size() < bodyRemaining)
                    return HttpParseStatus::NeedMore;

                const std::size_t take = static_cast<std::size_t>(bodyRemaining);
                body.Append(pending.data(), take);
                pending.erase(0, take);
                bodyRemaining = 0;

                if (kind == Kind::Request)
                    request.body = std::move(body);
                else
                    response.body = std::move(body);

                phase = Phase::Done;
                return HttpParseStatus::Complete;
            }

            case Phase::CloseDelimitedBody:
            {
                if (pending.size() > MaxBodyBytes - body.Size)
                {
                    Fail("payload too large");
                    return HttpParseStatus::Error;
                }

                if (!pending.empty())
                {
                    body.Append(pending.data(), pending.size());
                    pending.clear();
                }
                return HttpParseStatus::NeedMore;
            }

            case Phase::ChunkSize:
            {
                const std::size_t end = pending.find("\r\n");
                if (end == std::string::npos)
                {
                    if (pending.size() > MaxHeaderBytes)
                    {
                        Fail("chunk size line too large");
                        return HttpParseStatus::Error;
                    }
                    return HttpParseStatus::NeedMore;
                }

                const std::string line = pending.substr(0, end);
                pending.erase(0, end + 2);

                const std::size_t extension = line.find(';');
                const std::size_t sizeEnd = extension == std::string::npos ? line.size() : extension;
                if (sizeEnd == 0)
                {
                    Fail("empty chunk size");
                    return HttpParseStatus::Error;
                }
                if (extension != std::string::npos &&
                    (extension + 1 == line.size() ||
                     !IsValidFieldValue(std::string_view(line).substr(extension + 1))))
                {
                    Fail("bad chunk extension");
                    return HttpParseStatus::Error;
                }

                std::uint64_t chunkSize = 0;
                for (std::size_t i = 0; i < sizeEnd; ++i)
                {
                    const char c = line[i];
                    std::uint64_t digit = 0;
                    if (c >= '0' && c <= '9')
                        digit = static_cast<std::uint64_t>(c - '0');
                    else if (c >= 'a' && c <= 'f')
                        digit = static_cast<std::uint64_t>(c - 'a' + 10);
                    else if (c >= 'A' && c <= 'F')
                        digit = static_cast<std::uint64_t>(c - 'A' + 10);
                    else
                    {
                        Fail("bad chunk size: " + line);
                        return HttpParseStatus::Error;
                    }

                    if (chunkSize > (MaxBodyBytes - digit) / 16)
                    {
                        Fail("payload too large");
                        return HttpParseStatus::Error;
                    }
                    chunkSize = chunkSize * 16 + digit;
                }

                if (chunkSize > MaxBodyBytes - body.Size)
                {
                    Fail("payload too large");
                    return HttpParseStatus::Error;
                }

                bodyRemaining = chunkSize;
                phase = bodyRemaining == 0 ? Phase::Trailers : Phase::ChunkData;
                break;
            }

            case Phase::ChunkData:
            {
                if (pending.empty())
                    return HttpParseStatus::NeedMore;

                std::size_t take = pending.size();
                if (bodyRemaining < take)
                    take = static_cast<std::size_t>(bodyRemaining);

                body.Append(pending.data(), take);
                pending.erase(0, take);
                bodyRemaining -= take;
                if (bodyRemaining == 0)
                    phase = Phase::ChunkDataCrlf;
                else
                    return HttpParseStatus::NeedMore;
                break;
            }

            case Phase::ChunkDataCrlf:
            {
                if (pending.size() < 2)
                    return HttpParseStatus::NeedMore;
                if (pending.compare(0, 2, "\r\n") != 0)
                {
                    Fail("chunk data is not followed by CRLF");
                    return HttpParseStatus::Error;
                }

                pending.erase(0, 2);
                phase = Phase::ChunkSize;
                break;
            }

            case Phase::Trailers:
            {
                const std::size_t end = pending.find("\r\n");
                if (end == std::string::npos)
                {
                    if (pending.size() > MaxHeaderBytes)
                    {
                        Fail("trailer section too large");
                        return HttpParseStatus::Error;
                    }
                    return HttpParseStatus::NeedMore;
                }

                const std::string line = pending.substr(0, end);
                pending.erase(0, end + 2);
                headerBytes += line.size() + 2;
                if (headerBytes > MaxHeaderBytes)
                {
                    Fail("trailer section too large");
                    return HttpParseStatus::Error;
                }

                if (line.empty())
                {
                    if (kind == Kind::Request)
                        request.body = std::move(body);
                    else
                        response.body = std::move(body);

                    phase = Phase::Done;
                    return HttpParseStatus::Complete;
                }

                if (line.front() == ' ' || line.front() == '\t')
                {
                    Fail("obsolete trailer folding is not supported");
                    return HttpParseStatus::Error;
                }

                const std::size_t colon = line.find(':');
                if (colon == std::string::npos || colon == 0)
                {
                    Fail("bad trailer field");
                    return HttpParseStatus::Error;
                }

                const std::string name = line.substr(0, colon);
                const std::string_view rawValue(line.data() + colon + 1, line.size() - colon - 1);
                if (!IsValidFieldName(name) || !IsValidFieldValue(rawValue) ||
                    Utils::equals_ignore_case(name, "Content-Length") ||
                    Utils::equals_ignore_case(name, "Transfer-Encoding"))
                {
                    Fail("invalid trailer field: " + name);
                    return HttpParseStatus::Error;
                }
                break;
            }

            case Phase::Done:
                return HttpParseStatus::Complete;

            case Phase::Failed:
                return HttpParseStatus::Error;
            }
        }
    }

    bool HttpParser::ParseStartLine(const std::string &line)
    {
        if (kind == Kind::Response)
        {
            // HTTP/1.1 200 OK
            const std::size_t firstSpace = line.find(' ');
            if (firstSpace == std::string::npos || firstSpace == 0)
                return Fail("bad status line: " + line);

            std::string version;
            const std::string versionText = line.substr(0, firstSpace);
            if (!ParseVersion(versionText, version))
                return Fail("bad HTTP version: " + versionText);

            const std::size_t statusStart = firstSpace + 1;
            const std::size_t secondSpace = line.find(' ', statusStart);
            const std::size_t statusEnd = secondSpace == std::string::npos ? line.size() : secondSpace;
            if (statusEnd - statusStart != 3)
                return Fail("bad status code in status line: " + line);

            const std::string_view statusText(line.data() + statusStart, statusEnd - statusStart);
            for (unsigned char c : statusText)
            {
                if (c < '0' || c > '9')
                    return Fail("bad status code in status line: " + line);
            }

            if (secondSpace != std::string::npos &&
                !IsValidFieldValue(std::string_view(line).substr(secondSpace + 1)))
                return Fail("invalid reason phrase");

            const int status = (statusText[0] - '0') * 100 +
                               (statusText[1] - '0') * 10 +
                               (statusText[2] - '0');
            if (status < 100 || status > 599)
                return Fail("bad status code: " + std::string(statusText));

            response.status = status;
            return true;
        }

        const std::vector<std::string> parts = Utils::Split(line, " ");

        // METHOD target HTTP/1.1（Split 会保留空段，所以 "GET  / x" 这里就出局）
        if (parts.size() != 3)
            return Fail("bad request line: " + line);

        const HttpMethod method = MethodFromString(parts[0]);
        if (method == HttpMethod::Invalid)
            return Fail("unknown method: " + parts[0]);
        if (parts[1].empty())
            return Fail("bad target: " + parts[1]);
        for (unsigned char c : parts[1])
        {
            if (c <= 0x20 || c == 0x7f || c == '#')
                return Fail("invalid character in target");
        }
        // CONNECT 用 authority-form（host:port），它是 HTTP 代理建立隧道的标准形式。
        if (!(parts[1].front() == '/' ||
              (method == HttpMethod::Options && parts[1] == "*") ||
              method == HttpMethod::Connect))
            return Fail("unsupported request-target form: " + parts[1]);

        std::string version;
        if (!ParseVersion(parts[2], version))
            return Fail("bad HTTP version: " + parts[2]);

        request.method = method;
        request.target = parts[1];
        request.version = version;
        return true;
    }

    bool HttpParser::ParseHeaderLine(const std::string &line)
    {
        // 行首空格/tab 是折行（obs-fold），老规范允许，现在是安全隐患
        if (line.front() == ' ' || line.front() == '\t')
            return Fail("obsolete header folding is not supported");

        // 注意：不能按 ':' 切串，Host 的值里就有 ':'（127.0.0.1:8080）
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos)
            return Fail("header line has no colon");

        const std::string name = line.substr(0, colon);
        const std::string_view rawValue(line.data() + colon + 1, line.size() - colon - 1);
        if (!IsValidFieldName(name))
            return Fail("invalid header name: " + name);
        if (!IsValidFieldValue(rawValue))
            return Fail("invalid header value: " + name);

        const std::string value(TrimOws(rawValue));

        Headers &headers = (kind == Kind::Request) ? request.headers : response.headers;

        if (Utils::equals_ignore_case(name, "Transfer-Encoding"))
        {
            if (!Utils::equals_ignore_case(value, "chunked"))
                return Fail("unsupported Transfer-Encoding: " + value);
            if (FindHeader(headers, "Transfer-Encoding") != nullptr)
                return Fail("duplicate Transfer-Encoding");
        }

        if (Utils::equals_ignore_case(name, "Content-Length"))
        {
            std::uint32_t declared = 0;
            if (!Utils::ParseUnsigned(value, declared))
                return Fail("bad Content-Length: " + value);

            // 两个不同的 Content-Length 是请求走私的经典手法
            if (const std::string *existing = FindHeader(headers, "Content-Length"))
            {
                std::uint32_t other = 0;
                if (!Utils::ParseUnsigned(*existing, other) || other != declared)
                    return Fail("conflicting Content-Length");
            }
        }

        AddHeader(headers, name, value);
        return true;
    }

    bool HttpParser::BeginBody()
    {
        const Headers &headers = (kind == Kind::Request) ? request.headers : response.headers;

        bodyRemaining = 0;
        const bool hasTransferEncoding = FindHeader(headers, "Transfer-Encoding") != nullptr;
        const bool hasContentLength = FindHeader(headers, "Content-Length") != nullptr;
        if (hasTransferEncoding && hasContentLength)
            return Fail("Transfer-Encoding with Content-Length is not supported");

        if (kind == Kind::Response &&
            (responseToHead || IsBodyForbiddenStatus(response.status)))
        {
            phase = Phase::Done;
            return true;
        }

        if (FindHeader(headers, "Transfer-Encoding") != nullptr)
        {
            phase = Phase::ChunkSize;
            return true;
        }

        if (const std::string *value = FindHeader(headers, "Content-Length"))
        {
            std::uint32_t declared = 0;
            if (!Utils::ParseUnsigned(Utils::Trim(*value), declared))
                return Fail("bad Content-Length");
            bodyRemaining = declared;
        }

        if (kind == Kind::Response && !hasContentLength)
        {
            phase = Phase::CloseDelimitedBody;
            return true;
        }

        if (bodyRemaining > MaxBodyBytes)
            return Fail("payload too large");

        phase = bodyRemaining == 0 ? Phase::Done : Phase::Body;
        return true;
    }

    // ── 序列化 ───────────────────────────────────────────────────────────

    std::string ToBytes(const Request &request)
    {
        std::string out;
        out.reserve(256 + static_cast<std::size_t>(request.body.Size));

        out += MethodToString(request.method);
        out += ' ';
        out += request.target;
        out += " HTTP/";
        out += request.version;
        out += "\r\n";

        AppendHeaders(out, request.headers);
        AppendBody(out, request.body);
        return out;
    }

    std::string ToBytes(const Response &response)
    {
        if (response.status < 100 || response.status > 599)
            throw HttpError("invalid status code: " + std::to_string(response.status));

        std::string out;
        out.reserve(256 + static_cast<std::size_t>(response.body.Size));

        out += "HTTP/1.1 ";
        out += std::to_string(response.status);
        out += ' ';
        out += ReasonPhrase(response.status);
        out += "\r\n";

        AppendHeaders(out, response.headers);
        AppendBody(out, response.body);
        return out;
    }
}

namespace
{
    using namespace X_Y;

    template <typename Stream>
    HttpParseStatus ReadHttpMessage(Stream &stream, HttpParser &parser)
    {
        char buffer[4096];
        for (;;)
        {
            const std::size_t got = stream.ReceiveSome(buffer, sizeof(buffer));
            if (got == 0)
            {
                const HttpParseStatus atEof = parser.EndOfInput();
                if (atEof == HttpParseStatus::Complete)
                    return atEof;
                throw std::runtime_error("connection closed before HTTP message completed");
            }
            const HttpParseStatus status = parser.Feed(buffer, got);
            if (status != HttpParseStatus::NeedMore)
                return status;
        }
    }
}

namespace X_Y
{
    // 以下实现需要 StreamClient / StreamConnection 的完整定义，因此放在 .cpp 里。
    // 声明在 http.h 的末尾，和 HttpParser / ToBytes 放在一起。
    std::string HttpConnect::Authority(const Target &target)
    {
        return target.host + ":" + std::to_string(target.port);
    }

    std::optional<Target> HttpConnect::ParseAuthority(
        std::string_view authority, std::string &error)
    {
        const std::size_t colon = authority.rfind(':');
        if (colon == std::string_view::npos || colon == 0 || colon + 1 == authority.size())
        {
            error = "CONNECT target must be host:port";
            return std::nullopt;
        }

        const std::string_view host = authority.substr(0, colon);
        if (host.find_first_of(" \t\r\n/") != std::string_view::npos)
        {
            error = "CONNECT host contains an invalid character";
            return std::nullopt;
        }

        const std::string_view portText = authority.substr(colon + 1);
        unsigned int port = 0;
        const auto result = std::from_chars(
            portText.data(), portText.data() + portText.size(), port);
        if (result.ec != std::errc() ||
            result.ptr != portText.data() + portText.size() ||
            port == 0 || port > 65535)
        {
            error = "CONNECT port is invalid";
            return std::nullopt;
        }

        return Target{std::string(host), static_cast<std::uint16_t>(port)};
    }

    void HttpConnect::SendRequest(StreamClient &stream, const Target &target)
    {
        Request request;
        request.method = HttpMethod::Connect;
        request.target = Authority(target);
        request.version = "1.1";
        SetHeader(request.headers, "Host", request.target);
        SetHeader(request.headers, "User-Agent", "XYTunnel/0.1");

        // ToBytes 会自动补上 Content-Length: 0。
        const std::string bytes = ToBytes(request);
        stream.SendAll(bytes.data(), bytes.size());
    }

    std::optional<Target> HttpConnect::ReadRequest(
        StreamConnection &stream, std::string &error)
    {
        try
        {
            HttpParser parser(HttpParser::Kind::Request);
            const HttpParseStatus status = ReadHttpMessage(stream, parser);
            if (status == HttpParseStatus::Error)
            {
                error = "bad HTTP CONNECT request: " + parser.GetError();
                return std::nullopt;
            }

            const Request &request = parser.GetRequest();
            if (request.method != HttpMethod::Connect)
            {
                error = "only HTTP CONNECT is supported";
                return std::nullopt;
            }
            return ParseAuthority(request.target, error);
        }
        catch (const std::exception &exception)
        {
            error = exception.what();
            return std::nullopt;
        }
    }

    void HttpConnect::SendResponse(
        StreamConnection &stream, int status, std::string_view body)
    {
        Response response;
        response.status = status;
        if (body.empty())
        {
            SetHeader(response.headers, "Proxy-Agent", "XYTunnel/0.1");
        }
        else
        {
            SetText(response, body);
        }

        // ToBytes 按 body 大小写 Content-Length；200 响应因此是 0，parser 能立刻结束。
        const std::string bytes = ToBytes(response);
        stream.SendAll(bytes.data(), bytes.size());
    }

    void HttpConnect::ReadResponse(StreamClient &stream)
    {
        HttpParser parser(HttpParser::Kind::Response);
        const HttpParseStatus status = ReadHttpMessage(stream, parser);
        if (status == HttpParseStatus::Error)
            throw std::runtime_error("bad HTTP CONNECT response: " + parser.GetError());

        const Response &response = parser.GetResponse();
        if (response.status != 200)
        {
            throw std::runtime_error(
                "tunnel server answered HTTP " + std::to_string(response.status));
        }
    }
}
