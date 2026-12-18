#include "Network/spider.h"
#include "Network/Endpoints.h"
#include "Core/Core.h"

#include <charconv>
#include <stdexcept>

namespace X_Y
{
    namespace
    {
        struct ParsedHttpUrl
        {
            std::string host;
            std::string hostHeader;
            std::string target;
            std::uint16_t port = 80;
        };

        std::uint16_t ParsePort(std::string_view text)
        {
            unsigned int port = 0;
            const auto result =
                std::from_chars(text.data(), text.data() + text.size(), port);
            if (text.empty() || result.ec != std::errc{} ||
                result.ptr != text.data() + text.size() ||
                port == 0 || port > UINT16_MAX)
                throw std::invalid_argument("Invalid HTTP URL port");
            return static_cast<std::uint16_t>(port);
        }

        ParsedHttpUrl ParseHttpUrl(std::string_view url)
        {
            if (Utils::starts_with_ignore_case(url, "https://"))
                throw std::invalid_argument("HTTPS is not supported yet");
            if (!Utils::starts_with_ignore_case(url, "http://"))
                throw std::invalid_argument("URL must use the http:// scheme");

            url.remove_prefix(7);
            const std::size_t authorityEnd = url.find_first_of("/?#");
            const std::string_view authority =
                authorityEnd == std::string_view::npos ? url : url.substr(0, authorityEnd);
            std::string_view pathAndQuery =
                authorityEnd == std::string_view::npos ? std::string_view{} : url.substr(authorityEnd);

            if (authority.empty() || authority.find('@') != std::string_view::npos)
                throw std::invalid_argument("Invalid HTTP URL authority");
            for (unsigned char c : authority)
            {
                if (c <= 0x20 || c == 0x7f || c == '\\')
                    throw std::invalid_argument("Invalid character in HTTP URL authority");
            }

            ParsedHttpUrl parsed;
            bool explicitPort = false;
            if (authority.front() == '[')
            {
                const std::size_t closeBracket = authority.find(']');
                if (closeBracket == std::string_view::npos || closeBracket == 1)
                    throw std::invalid_argument("Invalid IPv6 URL host");

                parsed.host.assign(authority.substr(1, closeBracket - 1));
                parsed.hostHeader.assign(authority.substr(0, closeBracket + 1));

                const std::string_view suffix = authority.substr(closeBracket + 1);
                if (!suffix.empty())
                {
                    if (suffix.front() != ':')
                        throw std::invalid_argument("Invalid HTTP URL authority");
                    parsed.port = ParsePort(suffix.substr(1));
                    explicitPort = true;
                }
            }
            else
            {
                const std::size_t colon = authority.find(':');
                if (colon != std::string_view::npos)
                {
                    if (authority.find(':', colon + 1) != std::string_view::npos)
                        throw std::invalid_argument("IPv6 URL hosts must use brackets");
                    parsed.host.assign(authority.substr(0, colon));
                    parsed.port = ParsePort(authority.substr(colon + 1));
                    explicitPort = true;
                }
                else
                {
                    parsed.host.assign(authority);
                }
                parsed.hostHeader.assign(authority);
            }

            if (parsed.host.empty())
                throw std::invalid_argument("HTTP URL host must not be empty");

            if (explicitPort && authority.front() == '[')
                parsed.hostHeader += ":" + std::to_string(parsed.port);

            const std::size_t fragment = pathAndQuery.find('#');
            if (fragment != std::string_view::npos)
                pathAndQuery = pathAndQuery.substr(0, fragment);

            if (pathAndQuery.empty())
                parsed.target = "/";
            else if (pathAndQuery.front() == '?')
                parsed.target = "/" + std::string(pathAndQuery);
            else if (pathAndQuery.front() == '/')
                parsed.target.assign(pathAndQuery);
            else
                parsed.target = "/";

            for (unsigned char c : parsed.target)
            {
                if (c <= 0x20 || c == 0x7f)
                    throw std::invalid_argument("HTTP URL path contains an invalid character");
            }

            return parsed;
        }
    } // namespace

    Response Spider::Send(std::string host, std::uint16_t port, std::string request)
    {
        StreamClient client;
        client.Connect(host, port);
        if (!client.IsConnected())
            throw std::runtime_error("Failed to connect to " + host + ":" + std::to_string(port));
        client.SendAll(request.data(), request.size());

        HttpParser parser(HttpParser::Kind::Response);
        HttpParseStatus status = HttpParseStatus::NeedMore;
        char buffer[4096];

        while (status == HttpParseStatus::NeedMore)
        {
            const std::size_t n = client.ReceiveSome(buffer, sizeof(buffer));

            if (n == 0)
            {
                status = parser.EndOfInput();
                if (status == HttpParseStatus::Error)
                    throw HttpError(parser.GetError());
                break;
            }

            status = parser.Feed(buffer, n);

            if (status == HttpParseStatus::Error)
                throw HttpError(parser.GetError());
        }

        Response response = parser.GetResponse();
        return response;
    }
    Response Spider::Get(std::string_view url)
    {
        const ParsedHttpUrl parsed = ParseHttpUrl(url);

        Request request;
        request.method = HttpMethod::Get;
        request.target = parsed.target;
        SetHeader(request.headers, "Host", parsed.hostHeader);
        SetHeader(request.headers, "Connection", "close");

        return Send(parsed.host, parsed.port, request);
    }
}