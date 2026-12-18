#pragma once
#include "Component.h"
#include <functional>
#include <string>

namespace X_Y
{

    class Button : public Component
    {
    public:
        Button();

        void SetText(const char *text);
        const std::string &GetText() const;

        void SetTextColor(uint32_t c);
        void SetBgColor(uint32_t c);
        void SetHoverColor(uint32_t c);
        void SetRounded(bool rounded);
        void SetCloseable(bool closeable);

        // Keeps the existing callback signature; activation is now release-based.
        void SetOnClick(std::function<void()> callback);
        void SetOnClick(std::function<void(const UIClickEvent &)> callback);
        void SetOnClose(std::function<void()> callback);

        void OnPaint(Canvas &canvas) override;
        void OnInput(UIInputEvent &e) override;

    private:
        std::string m_Text;
        uint32_t m_TextColor = 0xFF000000;
        uint32_t m_BgColor = 0xFFF0F0F0;
        uint32_t m_HoverColor = 0xFFE0E0E0;
        bool m_Rounded = false;
        bool m_Closeable = false;
        std::function<void()> m_OnClose;
    };

}
