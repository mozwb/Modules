#pragma once

#include "UI/DrawListRenderer.h"

namespace X_Y
{

    class Canvas;

    class CanvasDrawListRenderContext final : public DrawListRenderContext
    {
    public:
        CanvasDrawListRenderContext(Canvas &canvas, void *nativeWindow,
                                    int width, int height, float scale)
            : DrawListRenderContext(nativeWindow, width, height, scale),
              m_Canvas(canvas)
        {
        }

        Canvas &GetCanvas() const { return m_Canvas; }

    private:
        Canvas &m_Canvas;
    };

    class CanvasDrawListRenderer final : public DrawListRenderer
    {
    public:
        bool RequiresCanvas() const override { return true; }

        // Replays a complete list in logical coordinates and leaves the Canvas unclipped.
        // Non-empty font ids must be registered in FontLibrary for this backend.
        void Replay(const DrawList &drawList, Canvas &canvas) const;
        void Render(const DrawList &drawList,
                    const DrawListRenderContext &context) const override;
    };

} // namespace X_Y
