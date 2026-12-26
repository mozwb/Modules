#include "Network/http.h"
#include "Network/Endpoints.h"
#include "Network/SocketHandle.h"
#include "Network/spider.h"
#include "Core/Core.h"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

namespace
{
    using namespace X_Y;

    void Require(bool condition, std::string_view message)
    {
        if (!condition)
        {
            std::cerr << "Network HTTP test failed: " << message << '\n';
            std::exit(EXIT_FAILURE);
        }
    }

    HttpParseStatus Feed(HttpParser &parser, std::string_view input)
    {
        return parser.Feed(input.data(), input.size());
    }

    void TestContentLengthAndReset()
    {
        HttpParser parser(HttpParser::Kind::Response);
        Require(Feed(parser, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhe") ==
                    HttpParseStatus::NeedMore,
                "partial Content-Length response should need more data");
        Require(Feed(parser, "llo") == HttpParseStatus::Complete,
                "complete Content-Length response should parse");

        const Buffer &body = parser.GetResponse().body;
        Require(body.Size == 5 &&
                    std::string(reinterpret_cast<const char *>(body.Data), body.Size) == "hello",
                "Content-Length body mismatch");

        parser.Reset();
        Require(Feed(parser, "HTTP/1.1 204 No Content\r\n\r\n") == HttpParseStatus::Complete,
                "parser should work after reset");
    }

    void TestChunkedResponse()
    {
        HttpParser parser(HttpParser::Kind::Response);
        const std::string first =
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: ChUnKeD\r\n\r\n4\r\nWi";
        const std::string second =
            "ki\r\n5;ext=x\r\npedia\r\n0\r\nX-Checksum: yes\r\n\r\n";

        Require(Feed(parser, first) == HttpParseStatus::NeedMore,
                "partial chunk should need more data");
        Require(Feed(parser, second) == HttpParseStatus::Complete,
                "chunked response should parse");

        const Buffer &body = parser.GetResponse().body;
        Require(body.Size == 9 &&
                    std::string(reinterpret_cast<const char *>(body.Data), body.Size) == "Wikipedia",
                "decoded chunked body mismatch");
    }

    void TestRequestParsingAndSerialization()
    {
        HttpParser parser(HttpParser::Kind::Request);
        Require(Feed(parser, "POST /submit HTTP/1.1\r\nHost: example.com\r\n"
                             "Transfer-Encoding: chunked\r\n\r\n4\r\nte") ==
                    HttpParseStatus::NeedMore,
                "partial chunked request should need more data");
        Require(Feed(parser, "st\r\n0\r\n\r\n") == HttpParseStatus::Complete,
                "chunked request should parse");

        const Request &parsed = parser.GetRequest();
        Require(parsed.method == HttpMethod::Post && parsed.target == "/submit",
                "parsed request line should preserve method and target");
        Require(parsed.body.Size == 4 &&
                    std::string(reinterpret_cast<const char *>(parsed.body.Data),
                                parsed.body.Size) == "test",
                "chunked request body should be decoded");

        Request request;
        request.method = HttpMethod::Post;
        request.target = "/submit";
        AddHeader(request.headers, "Host", "example.com");
        AddHeader(request.headers, "Transfer-Encoding", "chunked");
        SetText(request, "test");
        const std::string serialized = ToBytes(request);
        Require(serialized.find("Transfer-Encoding: chunked\r\n") != std::string::npos,
                "request serializer should preserve supported chunked framing");
        Require(serialized.find("4\r\ntest\r\n0\r\n\r\n") != std::string::npos,
                "request serializer should encode the body as a chunk");
    }

    void TestCloseDelimitedResponse()
    {
        HttpParser parser(HttpParser::Kind::Response);
        Require(Feed(parser, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\nhel") ==
                    HttpParseStatus::NeedMore,
                "close-delimited response should wait for EOF");
        Require(Feed(parser, "lo") == HttpParseStatus::NeedMore,
                "close-delimited response should accumulate subsequent data");
        Require(parser.EndOfInput() == HttpParseStatus::Complete,
                "EOF should complete a close-delimited response");

        const Buffer &body = parser.GetResponse().body;
        Require(body.Size == 5 &&
                    std::string(reinterpret_cast<const char *>(body.Data), body.Size) == "hello",
                "close-delimited response body mismatch");
    }

    void TestMalformedMessages()
    {
        const std::string invalidMessages[] = {
            "GET / HTTP/1.1\r\nBad Name: value\r\n\r\n",
            "GET / HTTP/1.1\r\nBad@: value\r\n\r\n",
            "GET /bad#fragment HTTP/1.1\r\n\r\n",
            "GET / HTTP/1.1\r\nX-Test: bad\vvalue\r\n\r\n",
            "HTTP/1.1 20 OK\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: +1\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 1048577\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n100001\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\naXX"};

        for (const std::string &message : invalidMessages)
        {
            const bool isResponse = message.rfind("HTTP/", 0) == 0;
            HttpParser parser(isResponse ? HttpParser::Kind::Response : HttpParser::Kind::Request);
            Require(Feed(parser, message) == HttpParseStatus::Error,
                    "malformed HTTP message should be rejected");
        }

        HttpParser oversizedHeaders(HttpParser::Kind::Request);
        const std::string oversized =
            "GET / HTTP/1.1\r\nX:" + std::string(HttpParser::MaxHeaderBytes, 'a');
        Require(Feed(oversizedHeaders, oversized) == HttpParseStatus::Error,
                "oversized header section should be rejected");

        HttpParser truncatedLength(HttpParser::Kind::Response);
        Require(Feed(truncatedLength, "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nabc") ==
                    HttpParseStatus::NeedMore,
                "truncated Content-Length response should need more data");
        Require(truncatedLength.EndOfInput() == HttpParseStatus::Error,
                "EOF should reject a truncated Content-Length response");

        HttpParser truncatedChunk(HttpParser::Kind::Response);
        Require(Feed(truncatedChunk, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\na") ==
                    HttpParseStatus::NeedMore,
                "truncated chunk should need more data");
        Require(truncatedChunk.EndOfInput() == HttpParseStatus::Error,
                "EOF should reject a truncated chunked response");
    }

    void TestResponsesWithoutBody()
    {
        const int noBodyStatuses[] = {100, 204, 205, 304};
        for (int status : noBodyStatuses)
        {
            HttpParser parser(HttpParser::Kind::Response);
            const std::string message =
                "HTTP/1.1 " + std::to_string(status) + " Status\r\nContent-Length: 8\r\n\r\nignored";
            Require(Feed(parser, message) == HttpParseStatus::Complete,
                    "body-forbidden status should complete after headers");
            Require(parser.GetResponse().body.Size == 0,
                    "body-forbidden status must not consume a response body");
        }

        HttpParser headParser(HttpParser::Kind::Response);
        headParser.SetResponseToHead();
        Require(Feed(headParser, "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n\r\nignored") ==
                    HttpParseStatus::Complete,
                "HEAD response should complete after headers");
        Require(headParser.GetResponse().body.Size == 0,
                "HEAD response must not consume a response body");

        headParser.Reset();
        Require(Feed(headParser, "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nx") ==
                    HttpParseStatus::Complete,
                "Reset should clear HEAD response context");
        Require(headParser.GetResponse().body.Size == 1,
                "normal response body should parse after resetting HEAD context");
    }

    void TestSerializerRejectsInvalidHeaders()
    {
        Response response;
        AddHeader(response.headers, "Bad Name", "value");
        bool rejectedName = false;
        try
        {
            (void)ToBytes(response);
        }
        catch (const HttpError &)
        {
            rejectedName = true;
        }
        Require(rejectedName, "serializer should reject invalid header names");

        response.headers.clear();
        AddHeader(response.headers, "X-Test", "bad\vvalue");
        bool rejectedValue = false;
        try
        {
            (void)ToBytes(response);
        }
        catch (const HttpError &)
        {
            rejectedValue = true;
        }
        Require(rejectedValue, "serializer should reject control characters in header values");
    }

    void TestConnectAuthorityForm()
    {
        HttpParser parser(HttpParser::Kind::Request);
        const std::string connect =
            "CONNECT example.com:443 HTTP/1.1\r\nHost: example.com:443\r\n\r\n";
        Require(Feed(parser, connect) == HttpParseStatus::Complete,
                "CONNECT with authority-form target should parse");
        Require(parser.GetRequest().method == HttpMethod::Connect,
                "CONNECT method should be recognised");
        Require(parser.GetRequest().target == "example.com:443",
                "CONNECT authority-form target should be preserved");

        HttpParser getParser(HttpParser::Kind::Request);
        Require(Feed(getParser, "GET example.com:443 HTTP/1.1\r\n\r\n") == HttpParseStatus::Error,
                "non-CONNECT methods must still reject authority-form targets");
    }

    void TestTcpAddressResolution()
    {
        const std::vector<SocketAddr> addresses = ResolveTcpAddresses("127.0.0.1", 8080);
        Require(!addresses.empty(), "resolver should return an address for an IPv4 literal");
        Require(addresses.front().family == AddressFamily::IPv4 &&
                    addresses.front().port == 8080,
                "resolver should preserve address family and requested port");
    }

    void TestUdpAddressResolution()
    {
        const std::vector<SocketAddr> addresses = ResolveUdpAddresses("127.0.0.1", 5353);
        Require(!addresses.empty(), "UDP resolver should return an address for an IPv4 literal");
        Require(addresses.front().family == AddressFamily::IPv4 &&
                    addresses.front().port == 5353,
                "UDP resolver should preserve address family and requested port");
    }

    void TestStartsWithIgnoreCase()
    {
        Require(Utils::starts_with_ignore_case("HTTP://example.com", "http://"),
                "case-insensitive prefix comparison should ignore ASCII case");
        Require(!Utils::starts_with_ignore_case("http:/example.com", "http://"),
                "case-insensitive prefix comparison should reject a shorter prefix");
        Require(Utils::starts_with_ignore_case("anything", ""),
                "an empty prefix should match");
    }

    void TestSpiderGetBuildsRequestFromUrl()
    {
        StreamServer server;
        const auto bindAddress = SocketAddr::Parse("127.0.0.1:0");
        Require(bindAddress.has_value(), "test server address should parse");
        Require(server.Listen(*bindAddress), "test server should listen");

        const auto localAddress = server.GetLocalAddr();
        Require(localAddress.has_value(), "test server should expose its bound address");

        std::string receivedRequest;
        std::exception_ptr serverError;
        std::thread serverThread([&]
        {
            try
            {
                auto connection = server.Accept();
                Require(connection.has_value(), "test server should accept the Spider connection");

                char buffer[1024];
                while (receivedRequest.find("\r\n\r\n") == std::string::npos)
                {
                    const std::size_t count = connection->ReceiveSome(buffer, sizeof(buffer));
                    if (count == 0)
                        break;
                    receivedRequest.append(buffer, count);
                }

                const std::string wireResponse =
                    "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok";
                connection->SendAll(wireResponse.data(), wireResponse.size());
            }
            catch (...)
            {
                serverError = std::current_exception();
            }
        });

        Response response;
        try
        {
            Spider spider;
            const std::string url =
                "http://127.0.0.1:" + std::to_string(localAddress->port) +
                "/page?q=1#section";
            response = spider.Get(url);
        }
        catch (...)
        {
            server.Close();
            serverThread.join();
            throw;
        }
        serverThread.join();

        if (serverError)
            std::rethrow_exception(serverError);

        Require(response.status == 200 && response.body.Size == 2,
                "Spider should parse the local test response");
        Require(receivedRequest.rfind("GET /page?q=1 HTTP/1.1\r\n", 0) == 0,
                "Spider should send only the URL path and query, not the fragment");
        Require(receivedRequest.find("Host: 127.0.0.1:" +
                                         std::to_string(localAddress->port) +
                                         "\r\n") != std::string::npos,
                "Spider should set the Host header including an explicit port");
        Require(receivedRequest.find("Connection: close\r\n") != std::string::npos,
                "Spider should request connection close");
    }

    void TestSpiderRejectsUnsupportedUrls()
    {
        Spider spider;
        const std::string_view urls[] = {
            "https://example.com/",
            "ftp://example.com/file",
            "http://example.com:0/",
            "http://example.com:65536/",
            "http://example.com:not-a-port/",
            "http:///missing-host"};

        for (std::string_view url : urls)
        {
            bool rejected = false;
            try
            {
                (void)spider.Get(url);
            }
            catch (const std::invalid_argument &)
            {
                rejected = true;
            }
            Require(rejected, "Spider should reject unsupported or malformed URLs");
        }
    }
}

int main()
{
    TestContentLengthAndReset();
    TestChunkedResponse();
    TestRequestParsingAndSerialization();
    TestMalformedMessages();
    TestResponsesWithoutBody();
    TestSerializerRejectsInvalidHeaders();
    TestConnectAuthorityForm();
    TestTcpAddressResolution();
    TestUdpAddressResolution();
    TestStartsWithIgnoreCase();
    TestSpiderGetBuildsRequestFromUrl();
    TestSpiderRejectsUnsupportedUrls();
    return 0;
}
