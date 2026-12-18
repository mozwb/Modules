#pragma once

namespace X_Y
{

    class Canvas;
    class DrawList;

    // Backend-specific contexts can derive from this frame/window information.
    struct DrawListRenderContext
    {
        DrawListRenderContext(void *nativeWindow, int width, int height,
                              float scale)
            : nativeWindow(nativeWindow), width(width), height(height),
              scale(scale)
        {
        }

        virtual ~DrawListRenderContext() = default;

        void *nativeWindow; // Opaque platform window handle.
        int width;
        int height;
        float scale; // Logical-to-physical scale.
    };

    class DrawListRenderer
    {
    public:
        virtual ~DrawListRenderer() = default;
        // True when rendering uses the host Canvas and needs the host to flush it.
        virtual bool RequiresCanvas() const = 0;
        virtual void Render(const DrawList &drawList,
                            const DrawListRenderContext &context) const = 0;
    };

} // namespace X_Y
