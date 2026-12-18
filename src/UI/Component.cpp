#include "UI/Component/Component.h"
#include "UI/DrawList.h"
#include <utility>

namespace X_Y
{

    ComponentDirty operator|(ComponentDirty left, ComponentDirty right)
    {
        return static_cast<ComponentDirty>(
            static_cast<uint8_t>(left) | static_cast<uint8_t>(right));
    }

    ComponentDirty operator&(ComponentDirty left, ComponentDirty right)
    {
        return static_cast<ComponentDirty>(
            static_cast<uint8_t>(left) & static_cast<uint8_t>(right));
    }

    ComponentDirty &operator|=(ComponentDirty &left, ComponentDirty right)
    {
        left = left | right;
        return left;
    }

    Component::Component()
        : m_PreferredW(100),
          m_PreferredH(30),
          m_X(0),
          m_Y(0),
          m_W(100),
          m_H(30),
          m_Visible(true),
          m_Enabled(true),
          m_Focusable(true),
          m_Focused(false),
          m_Hovered(false),
          m_Pressed(false),
          m_PointerPressed(false),
          m_PressedButton(Input::Mouse::ButtonLeft),
          m_Dirty(ComponentDirty::Layout | ComponentDirty::Paint |
                  ComponentDirty::HitTest | ComponentDirty::Semantics)
    {
    }

    Component::~Component() = default;

    void Component::SetId(std::string id)
    {
        if (m_Id == id)
            return;
        m_Id = std::move(id);
        MarkDirty(ComponentDirty::Semantics);
    }

    const std::string &Component::GetId() const
    {
        return m_Id;
    }

    void Component::SetAccessibleName(std::string name)
    {
        if (m_AccessibleName == name)
            return;
        m_AccessibleName = std::move(name);
        MarkDirty(ComponentDirty::Semantics);
    }

    const std::string &Component::GetAccessibleName() const
    {
        return m_AccessibleName;
    }

    void Component::SetCallbacks(ComponentCallbacks callbacks)
    {
        m_Callbacks = std::move(callbacks);
    }

    const ComponentCallbacks &Component::GetCallbacks() const
    {
        return m_Callbacks;
    }

    void Component::SetOnClick(std::function<void(const UIClickEvent &)> callback)
    {
        m_Callbacks.onClick = std::move(callback);
    }

    void Component::SetOnKey(std::function<void(UIKeyEvent &)> callback)
    {
        m_Callbacks.onKey = std::move(callback);
    }

    void Component::SetOnFocusChanged(std::function<void(bool)> callback)
    {
        m_Callbacks.onFocusChanged = std::move(callback);
    }

    void Component::SetOnPointerEnter(std::function<void()> callback)
    {
        m_Callbacks.onPointerEnter = std::move(callback);
    }

    void Component::SetOnPointerLeave(std::function<void()> callback)
    {
        m_Callbacks.onPointerLeave = std::move(callback);
    }

    void Component::NotifyPointerEnter() const
    {
        if (m_Callbacks.onPointerEnter)
            m_Callbacks.onPointerEnter();
    }

    void Component::NotifyPointerLeave() const
    {
        if (m_Callbacks.onPointerLeave)
            m_Callbacks.onPointerLeave();
    }

    void Component::ClearHoverState()
    {
        const bool wasHovered = IsHovered();
        SetHovered(false);
        if (wasHovered)
            NotifyPointerLeave();
    }

    void Component::SetPreferredSize(int width, int height)
    {
        if (m_PreferredW == width && m_PreferredH == height)
            return;
        m_PreferredW = width;
        m_PreferredH = height;
        MarkDirty(ComponentDirty::Layout | ComponentDirty::Paint |
                  ComponentDirty::HitTest);
    }

    void Component::SetPreferredWidth(int width)
    {
        SetPreferredSize(width, m_PreferredH);
    }

    void Component::SetPreferredHeight(int height)
    {
        SetPreferredSize(m_PreferredW, height);
    }

    int Component::GetPreferredWidth() const
    {
        return m_PreferredW;
    }

    int Component::GetPreferredHeight() const
    {
        return m_PreferredH;
    }

    void Component::SetLayoutRect(int x, int y, int w, int h)
    {
        if (m_X == x && m_Y == y && m_W == w && m_H == h)
            return;
        m_X = x;
        m_Y = y;
        m_W = w;
        m_H = h;
        MarkDirty(ComponentDirty::Paint | ComponentDirty::HitTest);
    }

    void Component::SetRect(int x, int y, int w, int h)
    {
        SetPreferredSize(w, h);
        SetLayoutRect(x, y, w, h);
    }

    int Component::GetX() const
    {
        return m_X;
    }

    int Component::GetY() const
    {
        return m_Y;
    }

    int Component::GetWidth() const
    {
        return m_W;
    }

    int Component::GetHeight() const
    {
        return m_H;
    }

    void Component::SetVisible(bool visible)
    {
        if (m_Visible == visible)
            return;
        m_Visible = visible;
        if (!visible)
        {
            ClearHoverState();
            CancelPointerInteraction();
            SetFocused(false);
        }
        MarkDirty(ComponentDirty::Paint | ComponentDirty::HitTest);
    }

    bool Component::IsVisible() const
    {
        return m_Visible;
    }

    void Component::SetEnabled(bool enabled)
    {
        if (m_Enabled == enabled)
            return;
        m_Enabled = enabled;
        if (!enabled)
        {
            ClearHoverState();
            CancelPointerInteraction();
            SetFocused(false);
        }
        MarkDirty(ComponentDirty::Paint | ComponentDirty::HitTest |
                  ComponentDirty::Semantics);
    }

    bool Component::IsEnabled() const
    {
        return m_Enabled;
    }

    void Component::SetFocusable(bool focusable)
    {
        if (m_Focusable == focusable)
            return;
        m_Focusable = focusable;
        if (!focusable)
            SetFocused(false);
        MarkDirty(ComponentDirty::Semantics);
    }

    bool Component::IsFocusable() const
    {
        return m_Focusable;
    }

    void Component::SetFocused(bool focused)
    {
        focused = focused && m_Enabled && m_Focusable && m_Visible;
        if (m_Focused == focused)
            return;
        m_Focused = focused;
        MarkDirty(ComponentDirty::Paint | ComponentDirty::Semantics);
        if (m_Callbacks.onFocusChanged)
            m_Callbacks.onFocusChanged(focused);
    }

    bool Component::IsFocused() const
    {
        return m_Focused;
    }

    void Component::SetHovered(bool hovered)
    {
        if (m_Hovered == hovered)
            return;
        m_Hovered = hovered;
        MarkDirty(ComponentDirty::Paint);
    }

    bool Component::IsHovered() const
    {
        return m_Hovered;
    }

    void Component::SetPressed(bool pressed)
    {
        if (m_Pressed == pressed)
            return;
        m_Pressed = pressed;
        MarkDirty(ComponentDirty::Paint);
    }

    bool Component::IsPressed() const
    {
        return m_Pressed;
    }

    void Component::CancelPointerInteraction()
    {
        m_PointerPressed = false;
        m_PressedButton = Input::Mouse::ButtonLeft;
        SetPressed(false);
    }

    void Component::MarkDirty(ComponentDirty flags)
    {
        if (flags == ComponentDirty::None)
            return;
        m_Dirty |= flags;
        if (m_RepaintCallback)
            m_RepaintCallback();
    }

    bool Component::IsDirty(ComponentDirty flag) const
    {
        return (m_Dirty & flag) != ComponentDirty::None;
    }

    ComponentDirty Component::GetDirtyFlags() const
    {
        return m_Dirty;
    }

    void Component::ClearDirtyFlags()
    {
        m_Dirty = ComponentDirty::None;
    }

    void Component::ClearDirtyFlags(ComponentDirty flags)
    {
        m_Dirty = static_cast<ComponentDirty>(
            static_cast<uint8_t>(m_Dirty) & ~static_cast<uint8_t>(flags));
    }

    void Component::OnInput(UIInputEvent &event)
    {
        (void)event;
    }

    bool Component::BuildDrawList(DrawList &)
    {
        return false;
    }

    void Component::DispatchInput(UIInputEvent &event)
    {
        if (!m_Visible || !m_Enabled)
            return;

        if (auto *mouse = dynamic_cast<UIMouseEvent *>(&event))
        {
            const bool inside = ContainsLocal(event.x, event.y);
            if (mouse->action == MouseAction::Press)
            {
                m_PointerPressed = inside;
                m_PressedButton = mouse->button;
                SetPressed(inside);
            }
            else if (mouse->action == MouseAction::Move && m_PointerPressed)
            {
                SetPressed(inside);
            }

            const bool shouldClick =
                mouse->action == MouseAction::Release && m_PointerPressed && inside &&
                mouse->button == m_PressedButton;
            const ComponentCallbacks callbacks = m_Callbacks;
            if (mouse->action == MouseAction::Release)
            {
                m_PointerPressed = false;
                m_PressedButton = Input::Mouse::ButtonLeft;
                SetPressed(false);
            }

            OnInput(event);

            if (!event.Handled && shouldClick && callbacks.onClick)
            {
                const UIClickEvent click{event.x, event.y, mouse->button};
                callbacks.onClick(click);
            }
            return;
        }

        if (auto *key = dynamic_cast<UIKeyEvent *>(&event))
        {
            const auto onKey = m_Callbacks.onKey;
            OnInput(event);
            if (!event.Handled && onKey)
                onKey(*key);
            return;
        }

        OnInput(event);
    }

    int Component::GetScrollStep() const
    {
        return 1;
    }

    void Component::SetViewport(int scrollOffset, int viewHeight)
    {
        (void)scrollOffset;
        (void)viewHeight;
    }

    void Component::RequestRepaint()
    {
        MarkDirty(ComponentDirty::Paint);
    }

    void Component::SetRepaintCallback(std::function<void()> callback)
    {
        m_RepaintCallback = std::move(callback);
    }

    bool Component::ContainsLocal(int x, int y) const
    {
        return x >= 0 && x < m_W && y >= 0 && y < m_H;
    }

}
