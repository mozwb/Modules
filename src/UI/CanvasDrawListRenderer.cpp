#include "UI/CanvasDrawListRenderer.h"

#include "UI/DrawList.h"
#include "Widget/Canvas.h"
#include "Widget/FontLibrary.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace X_Y
{
    namespace
    {

        const Font &ResolveFont(const std::string &fontId)
        {
            FontLibrary &fonts = FontLibrary::Instance();
            if (fontId.empty())
                return fonts.GetDefault();

            const Font *font = fonts.GetByName(fontId);
            if (!font)
                throw std::invalid_argument("Unknown DrawList font id: " + fontId);
            return *font;
        }

        Rect Intersect(const Rect &left, const Rect &right)
        {
            const int x = std::max(left.x, right.x);
            const int y = std::max(left.y, right.y);
            const int rightEdge = std::min(left.x + left.w, right.x + right.w);
            const int bottomEdge = std::min(left.y + left.h, right.y + right.h);
            return Rect{x, y, std::max(0, rightEdge - x),
                        std::max(0, bottomEdge - y)};
        }

    } // namespace

    void CanvasDrawListRenderer::Replay(const DrawList &drawList,
                                        Canvas &canvas) const
    {
        drawList.Validate();

        for (const DrawCommand &command : drawList.Commands())
        {
            if (const auto *text = std::get_if<DrawTextCommand>(&command))
                (void)ResolveFont(text->fontId);
        }

        std::vector<Rect> clips;
        std::vector<std::pair<int, int>> origins;
        int originX = 0;
        int originY = 0;
        canvas.ResetClip();
        for (const DrawCommand &command : drawList.Commands())
        {
            if (const auto *fill = std::get_if<FillRectCommand>(&command))
            {
                canvas.FillRect(fill->rect.x, fill->rect.y, fill->rect.w,
                                fill->rect.h, fill->color);
            }
            else if (const auto *text = std::get_if<DrawTextCommand>(&command))
            {
                canvas.DrawText(ResolveFont(text->fontId), text->x, text->y,
                                text->text.c_str(), text->color);
            }
            else if (const auto *push = std::get_if<PushClipCommand>(&command))
            {
                Rect clip = push->rect;
                clip.x += originX;
                clip.y += originY;
                if (!clips.empty())
                    clip = Intersect(clips.back(), clip);
                clips.push_back(clip);
                canvas.SetClip(clip.x - originX, clip.y - originY,
                               clip.w, clip.h);
            }
            else if (std::holds_alternative<PopClipCommand>(command))
            {
                clips.pop_back();
                if (clips.empty())
                    canvas.ResetClip();
                else
                    canvas.SetClip(clips.back().x - originX,
                                   clips.back().y - originY,
                                   clips.back().w, clips.back().h);
            }
            else if (const auto *push =
                         std::get_if<PushTransformCommand>(&command))
            {
                origins.emplace_back(originX, originY);
                originX += push->x;
                originY += push->y;
                canvas.PushOrigin(push->x, push->y);
            }
            else if (std::holds_alternative<PopTransformCommand>(command))
            {
                const auto previous = origins.back();
                origins.pop_back();
                canvas.PopOrigin();
                originX = previous.first;
                originY = previous.second;
            }
            else
            {
                throw std::logic_error("Unsupported DrawList command");
            }
        }
        canvas.ResetClip();
    }

    void CanvasDrawListRenderer::Render(
        const DrawList &drawList,
        const DrawListRenderContext &context) const
    {
        const auto *canvasContext =
            dynamic_cast<const CanvasDrawListRenderContext *>(&context);
        if (!canvasContext)
            throw std::invalid_argument(
                "CanvasDrawListRenderer requires a Canvas render context");
        Replay(drawList, canvasContext->GetCanvas());
    }

} // namespace X_Y
