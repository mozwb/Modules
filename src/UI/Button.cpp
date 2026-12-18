#include "../Component/Button.h"
#include "Widget/FontLibrary.h"
#include <utility>

namespace X_Y
{

    Button::Button() = default;

    void Button::SetText(const char *text)
    {
        m_Text = text;
        MarkDirty(ComponentDirty::Paint);
    }

    const std::string &Button::GetText() const
    {
        return m_Text;
    }

    void Button::SetTextColor(uint32_t color)
    {
        m_TextColor = color;
        MarkDirty(ComponentDirty::Paint);
    }

    void Button::SetBgColor(uint32_t color)
    {
        m_BgColor = color;
        MarkDirty(ComponentDirty::Paint);
    }

    void Button::SetHoverColor(uint32_t color)
    {
        m_HoverColor = color;
        MarkDirty(ComponentDirty::Paint);
    }

    void Button::SetRounded(bool rounded)
    {
        m_Rounded = rounded;
        MarkDirty(ComponentDirty::Paint);
    }

    void Button::SetCloseable(bool closeable)
    {
        m_Closeable = closeable;
        MarkDirty(ComponentDirty::Paint);
    }

    void Button::SetOnClick(std::function<void()> callback)
    {
        Component::SetOnClick(
            [callback = std::move(callback)](const UIClickEvent &) {
                if (callback)
                    callback();
            });
    }

    void Button::SetOnClick(std::function<void(const UIClickEvent &)> callback)
    {
        Component::SetOnClick(std::move(callback));
    }

    void Button::SetOnClose(std::function<void()> callback)
    {
        m_OnClose = std::move(callback);
    }

    void Button::OnPaint(Canvas &canvas)
    {
        // 组件坐标一律【相对所属容器】(0,0 起画)；位置偏移由宿主压 canvas origin 处理。
        const int x = 0, y = 0, w = GetWidth(), h = GetHeight();

        uint32_t bg = IsHovered() ? m_HoverColor : m_BgColor;

        if (m_Rounded)
            canvas.FillRoundRect(x + 1, y + 2, w - 2, h - 4, 6, bg);
        else
            canvas.FillRect(x, y, w, h, bg);

        if (!m_Rounded)
        {
            canvas.FillRect(x, y, w, 1, 0xFFCCCCCC);
            canvas.FillRect(x, y + h - 1, w, 1, 0xFFCCCCCC);
            canvas.FillRect(x, y, 1, h, 0xFFCCCCCC);
            canvas.FillRect(x + w - 1, y, 1, h, 0xFFCCCCCC);
        }

        int textX = x + (w - (int)m_Text.size() * 8) / 2;
        if (m_Closeable)
            textX -= 8;
        int textY = y + (h - 14) / 2;
        auto &font = FontLibrary::Instance().GetDefault();
        canvas.DrawText(font, textX, textY, m_Text.c_str(), m_TextColor);
        if (m_Closeable)
            canvas.DrawText(font, x + w - 22, textY, "x", m_TextColor);
    }

    void Button::OnInput(UIInputEvent &e)
    {
        auto *me = dynamic_cast<UIMouseEvent *>(&e);
        if (!me)
            return;
        const int localX = e.x, localY = e.y;

        if (me->action == MouseAction::Move)
        {
            SetHovered(localX >= 0 && localX < GetWidth() &&
                       localY >= 0 && localY < GetHeight());
            return;
        }

        if (me->action == MouseAction::Press)
        {
            if (localX < 0 || localX >= GetWidth() || localY < 0 || localY >= GetHeight())
                return;
            if (m_Closeable && localX >= GetWidth() - 28)
            {
                RequestRepaint();
                if (m_OnClose)
                    m_OnClose();
            }
            return;
        }
    }

}
