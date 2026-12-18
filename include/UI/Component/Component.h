#pragma once
#include "Widget/Canvas.h"
#include "../UiCore/UIEvent.h"
#include <cstdint>
#include <functional>
#include <string>

namespace X_Y
{

    class DrawList;

    enum class ComponentDirty : uint8_t
    {
        None = 0,
        Layout = 1U << 0,
        Paint = 1U << 1,
        HitTest = 1U << 2,
        Semantics = 1U << 3
    };

    ComponentDirty operator|(ComponentDirty left, ComponentDirty right);
    ComponentDirty operator&(ComponentDirty left, ComponentDirty right);
    ComponentDirty &operator|=(ComponentDirty &left, ComponentDirty right);

    struct ComponentCallbacks
    {
        std::function<void(const UIClickEvent &)> onClick;
        std::function<void(UIKeyEvent &)> onKey;
        std::function<void(bool)> onFocusChanged;
        std::function<void()> onPointerEnter;
        std::function<void()> onPointerLeave;
    };

    class Component
    {
    public:
        Component();
        virtual ~Component();

        void SetId(std::string id);
        const std::string &GetId() const;

        void SetAccessibleName(std::string name);
        const std::string &GetAccessibleName() const;

        void SetCallbacks(ComponentCallbacks callbacks);
        const ComponentCallbacks &GetCallbacks() const;
        void SetOnClick(std::function<void(const UIClickEvent &)> callback);
        void SetOnKey(std::function<void(UIKeyEvent &)> callback);
        void SetOnFocusChanged(std::function<void(bool)> callback);
        void SetOnPointerEnter(std::function<void()> callback);
        void SetOnPointerLeave(std::function<void()> callback);

        void NotifyPointerEnter() const;
        void NotifyPointerLeave() const;
        virtual void ClearHoverState();

        // A size request for the parent layout; GetWidth/Height remain the laid-out size.
        void SetPreferredSize(int width, int height);
        void SetPreferredWidth(int width);
        void SetPreferredHeight(int height);
        int GetPreferredWidth() const;
        int GetPreferredHeight() const;

        // The layout owner writes the final position and size here.
        void SetLayoutRect(int x, int y, int w, int h);
        // Compatibility API: sets both the preferred size and current layout rectangle.
        void SetRect(int x, int y, int w, int h);
        int GetX() const;
        int GetY() const;
        int GetWidth() const;
        int GetHeight() const;

        void SetVisible(bool visible);
        bool IsVisible() const;
        void SetEnabled(bool enabled);
        bool IsEnabled() const;
        void SetFocusable(bool focusable);
        bool IsFocusable() const;

        void SetFocused(bool focused);
        bool IsFocused() const;
        void SetHovered(bool hovered);
        bool IsHovered() const;
        void SetPressed(bool pressed);
        bool IsPressed() const;
        void CancelPointerInteraction();

        void MarkDirty(ComponentDirty flags);
        bool IsDirty(ComponentDirty flag) const;
        ComponentDirty GetDirtyFlags() const;
        void ClearDirtyFlags();
        void ClearDirtyFlags(ComponentDirty flags);

        virtual void OnInput(UIInputEvent &event);
        void DispatchInput(UIInputEvent &event);

        virtual int GetScrollStep() const;
        virtual void SetViewport(int scrollOffset, int viewHeight);

        void RequestRepaint();
        void SetRepaintCallback(std::function<void()> callback);

        virtual void OnPaint(Canvas &canvas) = 0;
        // Returns false when this component has not been migrated to DrawList output.
        virtual bool BuildDrawList(DrawList &drawList);

    private:
        bool ContainsLocal(int x, int y) const;

        std::string m_Id;
        std::string m_AccessibleName;
        ComponentCallbacks m_Callbacks;
        int m_PreferredW, m_PreferredH;
        int m_X, m_Y, m_W, m_H;
        bool m_Visible;
        bool m_Enabled;
        bool m_Focusable;
        bool m_Focused;
        bool m_Hovered;
        bool m_Pressed;
        bool m_PointerPressed;
        Input::MouseCode m_PressedButton;
        ComponentDirty m_Dirty;
        std::function<void()> m_RepaintCallback;
    };

}
