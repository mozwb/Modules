#include "Network/http.h"

namespace X_Y
{
    class Spider
    {
    public:
        Spider() = default;
        ~Spider() = default;

        Response Get(std::string_view url);
        Response Send(std::string host, std::uint16_t port, std::string request);
        inline Response Send(std::string host, std::uint16_t port, Request request)
        {
            return Send(host, port, ToBytes(request));
        }
    };

}