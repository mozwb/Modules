#include "Network/spider.h"
#include "Network/Endpoints.h"
namespace X_Y
{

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
}