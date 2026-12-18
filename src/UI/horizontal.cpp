#include "UI/Component/horizontal.h"
#include "UI/DrawList.h"
#include "../UiCore/UINode.h"
#include <algorithm>
#include <utility>

namespace X_Y
{
    void Horizontal::AddComponent(Component *component)
    {
        if (!component)
            return;

        component->SetRepaintCallback([this]()
                                      { RequestRepaint(); });
        Components.push_back(component);
        LayoutComponents();
        RequestRepaint();
    }

    void Horizontal::AddComponents(std::initializer_list<Component *> components)
    {
        for (Component *component : components)
            AddComponent(component);
    }

    void Horizontal::RemoveComponent(Component *component)
    {
        auto it = std::find(Components.begin(), Components.end(), component);
        if (it == Components.end())
            return;

        const std::size_t removedIndex = static_cast<std::size_t>(it - Components.begin());
        if (component->IsFocused())
            component->SetFocused(false);
        if (HoveredComponent == component)
        {
            HoveredComponent = nullptr;
            component->ClearHoverState();
        }
        if (PressedComponent == component)
        {
            component->CancelPointerInteraction();
            PressedComponent = nullptr;
        }
        Components.erase(it);
        if (SelectedIndex == removedIndex)
            SelectedIndex = npos;
        else if (SelectedIndex != npos && SelectedIndex > removedIndex)
            --SelectedIndex;

        LayoutComponents();
        RequestRepaint();
    }

    void Horizontal::Clear()
    {
        for (Component *component : Components)
            if (component->IsFocused())
                component->SetFocused(false);
        Component *hovered = HoveredComponent;
        if (PressedComponent)
            PressedComponent->CancelPointerInteraction();
        HoveredComponent = nullptr;
        PressedComponent = nullptr;
        if (hovered)
            hovered->ClearHoverState();
        Components.clear();
        SelectedIndex = npos;
        RequestRepaint();
    }

    void Horizontal::SetGap(int gap)
    {
        Gap = std::max(0, gap);
        LayoutComponents();
        RequestRepaint();
    }

    Component *Horizontal::GetComponent(std::size_t index) const
    {
        return index < Components.size() ? Components[index] : nullptr;
    }

    void Horizontal::Select(std::size_t index)
    {
        if (index >= Components.size())
            return;

        SelectedIndex = index;
        for (std::size_t i = 0; i < Components.size(); ++i)
            Components[i]->SetFocused(i == SelectedIndex);

        if (OnSelected)
            OnSelected(index, Components[index]);
        RequestRepaint();
    }

    void Horizontal::LayoutComponents()
    {
        int x = 0;
        for (Component *component : Components)
        {
            const int width = component->GetPreferredWidth();
            component->SetLayoutRect(x, 0, width, GetHeight());
            component->ClearDirtyFlags(ComponentDirty::Layout);
            x += width + Gap;
        }
    }

    void Horizontal::ClearHoverState()
    {
        Component *hovered = HoveredComponent;
        HoveredComponent = nullptr;
        if (hovered)
            hovered->ClearHoverState();
        Component::ClearHoverState();
    }

    Component *Horizontal::HitTest(int x, int y, std::size_t &index) const
    {
        for (std::size_t i = 0; i < Components.size(); ++i)
        {
            Component *component = Components[i];
            if (component->IsVisible() && x >= component->GetX() &&
                x < component->GetX() + component->GetWidth() &&
                y >= component->GetY() && y < component->GetY() + component->GetHeight())
            {
                index = i;
                return component;
            }
        }
        index = npos;
        return nullptr;
    }

    void Horizontal::OnPaint(Canvas &canvas)
    {
        LayoutComponents();
        for (Component *component : Components)
        {
            if (!component->IsVisible())
                continue;

            // 子组件按自己的 (0,0) 起画：压入它在自身局部坐标系里的位置
            const UINodeView cv = View(*component);
            canvas.PushOrigin(cv.self.x, cv.self.y);
            canvas.SetClip(0, 0, cv.self.w, cv.self.h);
            component->OnPaint(canvas);
            canvas.ResetClip();
            canvas.PopOrigin();
        }
    }

    bool Horizontal::BuildDrawList(DrawList &drawList)
    {
        LayoutComponents();

        DrawList generated;
        generated.PushTransform(GetX(), GetY());
        generated.PushClip(Rect{0, 0, GetWidth(), GetHeight()});
        for (Component *component : Components)
        {
            if (!component->IsVisible())
                continue;

            const UINodeView view = View(*component);
            generated.PushClip(view.self);
            if (!component->BuildDrawList(generated))
                return false;
            generated.PopClip();
        }
        generated.PopClip();
        generated.PopTransform();
        generated.Validate();
        drawList.Append(std::move(generated));
        return true;
    }

    void Horizontal::OnInput(UIInputEvent &e)
    {
        LayoutComponents();

        // 键盘：转发给聚焦的子组件
        if (auto *ke = dynamic_cast<UIKeyEvent *>(&e))
        {
            for (Component *component : Components)
                if (component->IsVisible() && component->IsFocused())
                {
                    component->DispatchInput(e);
                    return;
                }
            return;
        }

        auto *me = dynamic_cast<UIMouseEvent *>(&e);
        if (!me)
            return;

        std::size_t index = npos;
        Component *hit = HitTest(e.x, e.y, index);
        if (hit != HoveredComponent)
        {
            Component *previous = HoveredComponent;
            HoveredComponent = nullptr;
            if (previous)
                previous->ClearHoverState();
            HoveredComponent = hit;
            if (HoveredComponent)
            {
                HoveredComponent->SetHovered(true);
                HoveredComponent->NotifyPointerEnter();
            }
        }

        if (me->action == MouseAction::Press)
            PressedComponent = hit;
        Component *component = PressedComponent ? PressedComponent : hit;
        if (!component)
            return;

        if (me->action == MouseAction::Press && hit)
            Select(index);

        if (me->action == MouseAction::Release)
            PressedComponent = nullptr;

        // 用共用原语下钻（与 OnPaint 的 PushOrigin 同源：都取 View(comp).self）
        const UINodeView cv = View(*component);
        ToLocal(cv, e.x, e.y);
        component->DispatchInput(e);
        ToParent(cv, e.x, e.y);
    }
}