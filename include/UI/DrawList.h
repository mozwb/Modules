#pragma once

#include "UI/UiCore/Rect.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace X_Y
{

    // Draw commands use logical UI coordinates and ARGB colors.
    struct FillRectCommand
    {
        Rect rect;
        uint32_t color = 0;
    };

    struct DrawTextCommand
    {
        int x = 0;
        int y = 0;
        std::string text;
        std::string fontId; // Empty selects the backend's default font.
        uint32_t color = 0;
    };

    struct PushClipCommand
    {
        Rect rect;
    };

    struct PopClipCommand
    {
    };

    struct PushTransformCommand
    {
        int x = 0;
        int y = 0;
    };

    struct PopTransformCommand
    {
    };

    using DrawCommand = std::variant<FillRectCommand, DrawTextCommand,
                                     PushClipCommand, PopClipCommand,
                                     PushTransformCommand, PopTransformCommand>;

    class DrawList
    {
    public:
        void FillRect(Rect rect, uint32_t color);
        void DrawText(int x, int y, std::string text, uint32_t color,
                      std::string fontId = {});
        void PushClip(Rect rect);
        void PopClip();
        void PushTransform(int x, int y);
        void PopTransform();
        // Appends a balanced list without changing this list's open scopes.
        void Append(DrawList &&other);
        void Clear();
        void Validate() const;

        const std::vector<DrawCommand> &Commands() const { return m_Commands; }

    private:
        enum class Scope
        {
            Clip,
            Transform
        };

        std::vector<DrawCommand> m_Commands;
        std::vector<Scope> m_Scopes;
    };

} // namespace X_Y
