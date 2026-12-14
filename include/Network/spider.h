#include "Network/http.h"

namespace X_Y
{
    class Spider
    {
    public:
        Spider() = default;
        ~Spider() = default;
        Response Send(std::string host, std::uint16_t port, std::string request);
        inline Response Send(std::string host, std::uint16_t port, Request request)
        {
            return Send(host, port, ToBytes(request));
        }
    };

}