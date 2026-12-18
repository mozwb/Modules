#include "UI/DrawList.h"

#include <iterator>
#include <stdexcept>
#include <utility>

namespace X_Y
{

    void DrawList::FillRect(Rect rect, uint32_t color)
    {
        m_Commands.emplace_back(FillRectCommand{rect, color});
    }

    void DrawList::DrawText(int x, int y, std::string text, uint32_t color,
                            std::string fontId)
    {
        m_Commands.emplace_back(
            DrawTextCommand{x, y, std::move(text), std::move(fontId), color});
    }

    void DrawList::PushClip(Rect rect)
    {
        m_Commands.emplace_back(PushClipCommand{rect});
        m_Scopes.push_back(Scope::Clip);
    }

    void DrawList::PopClip()
    {
        if (m_Scopes.empty() || m_Scopes.back() != Scope::Clip)
            throw std::logic_error("DrawList clip scopes must be popped in order");

        m_Commands.emplace_back(PopClipCommand{});
        m_Scopes.pop_back();
    }

    void DrawList::PushTransform(int x, int y)
    {
        m_Commands.emplace_back(PushTransformCommand{x, y});
        m_Scopes.push_back(Scope::Transform);
    }

    void DrawList::PopTransform()
    {
        if (m_Scopes.empty() || m_Scopes.back() != Scope::Transform)
            throw std::logic_error("DrawList transform scopes must be popped in order");

        m_Commands.emplace_back(PopTransformCommand{});
        m_Scopes.pop_back();
    }

    void DrawList::Append(DrawList &&other)
    {
        if (this == &other)
            throw std::invalid_argument("Cannot append a DrawList to itself");
        other.Validate();
        m_Commands.insert(m_Commands.end(),
                          std::make_move_iterator(other.m_Commands.begin()),
                          std::make_move_iterator(other.m_Commands.end()));
        other.Clear();
    }

    void DrawList::Clear()
    {
        m_Commands.clear();
        m_Scopes.clear();
    }

    void DrawList::Validate() const
    {
        if (!m_Scopes.empty())
            throw std::logic_error("DrawList has unclosed clip or transform scopes");
    }

} // namespace X_Y
