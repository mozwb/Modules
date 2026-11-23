#include "Network/http.h"

#include "Core/Core.h"

namespace X_Y
{
    namespace
    {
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
                if (header.first.empty())
                    throw HttpError("empty header name");

                // 头里混进 CR/LF 能伪造出第二个响应（response splitting）
                if (header.first.find_first_of("\r\n") != std::string::npos ||
                    header.second.find_first_of("\r\n") != std::string::npos)
                    throw HttpError("header contains CR or LF: " + header.first);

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

            case Phase::Done:
                return HttpParseStatus::Complete;

            case Phase::Failed:
                return HttpParseStatus::Error;
            }
        }
    }

    bool HttpParser::ParseStartLine(const std::string &line)
    {
        const std::vector<std::string> parts = Utils::Split(line, " ");

        if (kind == Kind::Response)
        {
            // HTTP/1.1 200 OK
            if (parts.size() < 2)
                return Fail("bad status line: " + line);

            std::string version;
            if (!ParseVersion(parts[0], version))
                return Fail("bad HTTP version: " + parts[0]);

            std::uint32_t status = 0;
            if (!Utils::ParseUnsigned(parts[1], status) || status < 100 || status > 599)
                return Fail("bad status code: " + parts[1]);

            response.status = static_cast<int>(status);
            return true;
        }

        // METHOD target HTTP/1.1（Split 会保留空段，所以 "GET  / x" 这里就出局）
        if (parts.size() != 3)
            return Fail("bad request line: " + line);

        const HttpMethod method = MethodFromString(parts[0]);
        if (method == HttpMethod::Invalid)
            return Fail("unknown method: " + parts[0]);
        if (parts[1].empty() || parts[1].front() != '/')
            return Fail("bad target: " + parts[1]);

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
        if (colon == 0)
            return Fail("header line has empty name");

        const std::string name = line.substr(0, colon);
        if (name.find(' ') != std::string::npos || name.find('\t') != std::string::npos)
            return Fail("header name contains whitespace: " + name);

        const std::string value = Utils::Trim(line.substr(colon + 1));

        Headers &headers = (kind == Kind::Request) ? request.headers : response.headers;

        // chunked 不认：装作支持会静默丢数据
        if (Utils::equals_ignore_case(name, "Transfer-Encoding"))
            return Fail("Transfer-Encoding is not supported");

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
        if (const std::string *value = FindHeader(headers, "Content-Length"))
        {
            std::uint32_t declared = 0;
            if (!Utils::ParseUnsigned(Utils::Trim(*value), declared))
                return Fail("bad Content-Length");
            bodyRemaining = declared;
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