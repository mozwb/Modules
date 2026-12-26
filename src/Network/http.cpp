#include "Network/http.h"

#include "Network/Endpoints.h"
#include "Core/Core.h"

#include <boost/asio/buffer.hpp>
#include <boost/beast/http.hpp>
#include <algorithm>
#include <charconv>
#include <sstream>
#include <variant>

namespace X_Y
{
    namespace
    {
        namespace asio = boost::asio;
        namespace beast_http = boost::beast::http;

        using BeastRequestParser = beast_http::request_parser<beast_http::string_body>;
        using BeastResponseParser = beast_http::response_parser<beast_http::string_body>;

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

        bool IsValidRequestTarget(HttpMethod method, std::string_view target)
        {
            if (target.empty())
                return false;

            for (unsigned char c : target)
            {
                if (c <= 0x20 || c == 0x7f || c == '#')
                    return false;
            }

            return target.front() == '/' ||
                   (method == HttpMethod::Options && target == "*") ||
                   method == HttpMethod::Connect;
        }

        template <typename Message>
        bool ValidateParsedFraming(const Message &message, std::string &error)
        {
            bool hasTransferEncoding = false;
            bool hasContentLength = false;
            for (const auto &field : message.base())
            {
                if (field.name() == beast_http::field::transfer_encoding)
                {
                    if (hasTransferEncoding)
                    {
                        error = "duplicate Transfer-Encoding";
                        return false;
                    }

                    const std::string value(field.value().data(), field.value().size());
                    if (!Utils::equals_ignore_case(std::string(TrimOws(value)), "chunked"))
                    {
                        error = "unsupported Transfer-Encoding: " + value;
                        return false;
                    }
                    hasTransferEncoding = true;
                }
                else if (field.name() == beast_http::field::content_length)
                {
                    hasContentLength = true;
                }
            }

            if (hasTransferEncoding && hasContentLength)
            {
                error = "Transfer-Encoding with Content-Length is not supported";
                return false;
            }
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

    struct HttpParser::Impl
    {
        using Parser = std::variant<BeastRequestParser, BeastResponseParser>;

        explicit Impl(Kind kind)
            : parser(kind == Kind::Request
                         ? Parser(std::in_place_type<BeastRequestParser>)
                         : Parser(std::in_place_type<BeastResponseParser>))
        {
            std::visit(
                [](auto &value)
                {
                    value.header_limit(static_cast<std::uint32_t>(HttpParser::MaxHeaderBytes));
                    value.body_limit(HttpParser::MaxBodyBytes);
                },
                parser);
        }

        Parser parser;
        std::string pendingHeader;
        bool headerParsed = false;
        bool done = false;
        bool failed = false;
    };

    HttpParser::HttpParser(Kind kind)
        : kind(kind), impl(std::make_unique<Impl>(kind))
    {
    }

    HttpParser::~HttpParser() = default;
    HttpParser::HttpParser(HttpParser &&) noexcept = default;
    HttpParser &HttpParser::operator=(HttpParser &&) noexcept = default;

    void HttpParser::Reset()
    {
        impl = std::make_unique<Impl>(kind);
        error.clear();
        request = Request{};
        response = Response{};
        responseToHead = false;
    }

    bool HttpParser::Fail(const std::string &why)
    {
        impl->failed = true;
        error = why;
        return false;
    }

    void HttpParser::Commit()
    {
        if (kind == Kind::Request)
        {
            const auto &message = std::get<BeastRequestParser>(impl->parser).get();
            request.method = MethodFromString(std::string_view(
                message.method_string().data(), message.method_string().size()));
            request.target.assign(message.target().data(), message.target().size());
            request.version = message.version() == 10 ? "1.0" : "1.1";
            for (const auto &field : message.base())
                AddHeader(request.headers,
                          std::string(field.name_string().data(), field.name_string().size()),
                          std::string(field.value().data(), field.value().size()));
            if (!message.body().empty())
                request.body.Overwrite(message.body().data(), message.body().size());
        }
        else
        {
            const auto &message = std::get<BeastResponseParser>(impl->parser).get();
            response.status = message.result_int();
            for (const auto &field : message.base())
                AddHeader(response.headers,
                          std::string(field.name_string().data(), field.name_string().size()),
                          std::string(field.value().data(), field.value().size()));
            if (!message.body().empty())
                response.body.Overwrite(message.body().data(), message.body().size());
        }
        impl->done = true;
    }

    HttpParseStatus HttpParser::Feed(const void *data, std::size_t size)
    {
        if (!impl)
            Reset();
        return Decode(data, size);
    }

    HttpParseStatus HttpParser::Feed(const Buffer &buffer)
    {
        return Feed(buffer.Data, static_cast<std::size_t>(buffer.Size));
    }

    HttpParseStatus HttpParser::EndOfInput()
    {
        if (!impl)
            Reset();
        if (impl->failed)
            return HttpParseStatus::Error;
        if (impl->done)
            return HttpParseStatus::Complete;
        if (!impl->headerParsed)
        {
            Fail("connection closed before HTTP message was complete");
            return HttpParseStatus::Error;
        }

        boost::system::error_code ec;
        std::visit([&ec](auto &parser) { parser.put_eof(ec); }, impl->parser);
        if (ec)
        {
            Fail(ec.message());
            return HttpParseStatus::Error;
        }

        if (!std::visit([](const auto &parser) { return parser.is_done(); }, impl->parser))
        {
            Fail("connection closed before HTTP message was complete");
            return HttpParseStatus::Error;
        }

        Commit();
        return HttpParseStatus::Complete;
    }

    HttpParseStatus HttpParser::Decode(const void *data, std::size_t size)
    {
        if (impl->failed)
            return HttpParseStatus::Error;
        if (impl->done)
            return HttpParseStatus::Complete;
        if (size > 0 && data == nullptr)
        {
            Fail("null input buffer");
            return HttpParseStatus::Error;
        }

        const auto parserDone = [this]()
        {
            return std::visit([](const auto &parser) { return parser.is_done(); }, impl->parser);
        };

        const auto feedBody = [this, &parserDone](
                                  const char *bodyData, std::size_t bodySize)
        {
            if (bodySize > 0)
            {
                boost::system::error_code ec;
                std::visit(
                    [&](auto &parser)
                    {
                        parser.put(asio::buffer(bodyData, bodySize), ec);
                    },
                    impl->parser);
                if (ec == beast_http::error::need_more)
                    ec.clear();
                if (ec)
                {
                    Fail(ec.message());
                    return HttpParseStatus::Error;
                }
            }

            if (parserDone())
            {
                Commit();
                return HttpParseStatus::Complete;
            }
            return HttpParseStatus::NeedMore;
        };

        const char *input = static_cast<const char *>(data);
        if (!impl->headerParsed)
        {
            constexpr std::size_t MaxBufferedHeaderBytes = MaxHeaderBytes + 4;
            if (impl->pendingHeader.size() > MaxBufferedHeaderBytes)
            {
                Fail("header block too large");
                return HttpParseStatus::Error;
            }

            const std::size_t oldHeaderSize = impl->pendingHeader.size();
            const std::size_t appendLimit = MaxBufferedHeaderBytes - oldHeaderSize;
            const std::size_t appendSize = std::min(size, appendLimit);
            if (appendSize > 0)
                impl->pendingHeader.append(input, appendSize);

            const std::size_t headerEnd = impl->pendingHeader.find("\r\n\r\n");
            if (headerEnd == std::string::npos)
            {
                if (impl->pendingHeader.size() >= MaxBufferedHeaderBytes)
                {
                    Fail("header block too large");
                    return HttpParseStatus::Error;
                }
                return HttpParseStatus::NeedMore;
            }

            const std::size_t headerSize = headerEnd + 4;
            if (headerSize > MaxHeaderBytes)
            {
                Fail("header block too large");
                return HttpParseStatus::Error;
            }

            boost::system::error_code ec;
            std::size_t consumed = 0;
            if (kind == Kind::Response && responseToHead)
                std::get<BeastResponseParser>(impl->parser).skip(true);
            std::visit(
                [&](auto &parser)
                {
                    consumed = parser.put(asio::buffer(impl->pendingHeader.data(), headerSize), ec);
                },
                impl->parser);
            if (ec == beast_http::error::need_more)
                ec.clear();
            if (ec)
            {
                Fail(ec.message());
                return HttpParseStatus::Error;
            }
            if (consumed != headerSize ||
                !std::visit([](const auto &parser) { return parser.is_header_done(); }, impl->parser))
            {
                Fail("invalid HTTP header block");
                return HttpParseStatus::Error;
            }

            std::string framingError;
            const bool validFraming = std::visit(
                [&](const auto &parser) { return ValidateParsedFraming(parser.get(), framingError); },
                impl->parser);
            if (!validFraming)
            {
                Fail(framingError);
                return HttpParseStatus::Error;
            }

            if (kind == Kind::Request)
            {
                const auto &message = std::get<BeastRequestParser>(impl->parser).get();
                const HttpMethod method = MethodFromString(std::string_view(
                    message.method_string().data(), message.method_string().size()));
                if (method == HttpMethod::Invalid)
                {
                    Fail("unknown method: " + std::string(
                             message.method_string().data(), message.method_string().size()));
                    return HttpParseStatus::Error;
                }
                if (message.version() != 10 && message.version() != 11)
                {
                    Fail("unsupported HTTP version");
                    return HttpParseStatus::Error;
                }
                const std::string_view target(message.target().data(), message.target().size());
                if (!IsValidRequestTarget(method, target))
                {
                    Fail("unsupported or invalid request target: " + std::string(target));
                    return HttpParseStatus::Error;
                }
            }
            else
            {
                const auto &message = std::get<BeastResponseParser>(impl->parser).get();
                if (message.version() != 10 && message.version() != 11)
                {
                    Fail("unsupported HTTP version");
                    return HttpParseStatus::Error;
                }
                if (message.result_int() < 100 || message.result_int() > 599)
                {
                    Fail("bad status code");
                    return HttpParseStatus::Error;
                }
                if (responseToHead || IsBodyForbiddenStatus(message.result_int()))
                {
                    impl->headerParsed = true;
                    Commit();
                    return HttpParseStatus::Complete;
                }
            }

            impl->headerParsed = true;
            const std::size_t consumedFromInput = headerSize - oldHeaderSize;
            impl->pendingHeader.clear();
            if (parserDone())
            {
                Commit();
                return HttpParseStatus::Complete;
            }
            if (consumedFromInput > size)
            {
                Fail("invalid HTTP parser state");
                return HttpParseStatus::Error;
            }
            return feedBody(input ? input + consumedFromInput : nullptr,
                            size - consumedFromInput);
        }

        return feedBody(input, size);
    }

    // ── 序列化 ───────────────────────────────────────────────────────────

    namespace
    {
        std::string BufferToString(const Buffer &buffer)
        {
            if (buffer.Size > 0 && buffer.Data == nullptr)
                throw HttpError("non-empty HTTP body has a null data pointer");
            return buffer.Size == 0
                       ? std::string{}
                       : std::string(reinterpret_cast<const char *>(buffer.Data),
                                     static_cast<std::size_t>(buffer.Size));
        }

        template <typename Message>
        bool AddHeadersAndSetFraming(Message &message, const Headers &headers,
                                     std::string_view body, bool bodyAllowed = true)
        {
            bool chunked = false;
            for (const auto &header : headers)
            {
                if (!IsValidFieldName(header.first))
                    throw HttpError("invalid header name: " + header.first);
                if (!IsValidFieldValue(header.second))
                    throw HttpError("invalid header value: " + header.first);

                if (Utils::equals_ignore_case(header.first, "Content-Length"))
                    continue;
                if (Utils::equals_ignore_case(header.first, "Transfer-Encoding"))
                {
                    if (chunked ||
                        !Utils::equals_ignore_case(std::string(TrimOws(header.second)), "chunked"))
                        throw HttpError("unsupported or duplicate Transfer-Encoding");
                    chunked = true;
                    continue;
                }

                message.insert(header.first, header.second);
            }

            if (!bodyAllowed)
            {
                if (!body.empty() || chunked)
                    throw HttpError("this HTTP response status cannot carry a body");
                return false;
            }

            if (chunked)
                message.chunked(true);
            else
                message.content_length(body.size());
            return chunked;
        }

        template <typename Message>
        std::string SerializeBeastMessage(const Message &message)
        {
            std::ostringstream output;
            output << message;
            if (!output)
                throw HttpError("failed to serialize HTTP message");
            return output.str();
        }
    }

    std::string ToBytes(const Request &request)
    {
        if (request.method == HttpMethod::Invalid)
            throw HttpError("invalid HTTP request method");
        if (request.version != "1.0" && request.version != "1.1")
            throw HttpError("unsupported HTTP version: " + request.version);
        if (!IsValidRequestTarget(request.method, request.target))
            throw HttpError("invalid HTTP request target: " + request.target);

        beast_http::request<beast_http::string_body> message;
        message.method_string(MethodToString(request.method));
        message.target(request.target);
        message.version(request.version == "1.0" ? 10 : 11);
        message.body() = BufferToString(request.body);
        AddHeadersAndSetFraming(message, request.headers, message.body());
        return SerializeBeastMessage(message);
    }

    std::string ToBytes(const Response &response)
    {
        if (response.status < 100 || response.status > 599)
            throw HttpError("invalid status code: " + std::to_string(response.status));

        beast_http::response<beast_http::string_body> message;
        message.version(11);
        message.result(static_cast<beast_http::status>(response.status));
        message.reason(ReasonPhrase(response.status));
        message.body() = BufferToString(response.body);
        AddHeadersAndSetFraming(message, response.headers, message.body(),
                                !IsBodyForbiddenStatus(response.status));
        return SerializeBeastMessage(message);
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
