#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace gl
{
    // Tooltip window that always waits until the mouse has rested on the same control (and the same tip text)
    // for a while. JUCE's own window shows the next tip at once when one was open a moment ago, and keeps it
    // open over places with a tip of their own. Here every new place starts with "no tip", so the old tip
    // closes as soon as the mouse moves on, and the new one appears only after the wait.
    class DelayedTooltipWindow : public juce::TooltipWindow
    {
    public:
        explicit DelayedTooltipWindow (juce::Component* parent, int waitMs = 1000)
            : juce::TooltipWindow (parent, 0), wait (waitMs) {}

        juce::String getTipFor (juce::Component& c) override
        {
            const auto tip = juce::TooltipWindow::getTipFor (c);
            const auto now = juce::Time::getMillisecondCounter();
            if (&c != restingOn.getComponent() || tip != restingTip)
            {
                restingOn = &c;
                restingTip = tip;
                restingSince = now;
            }
            return now - restingSince >= (juce::uint32) wait ? tip : juce::String();
        }

        void moved() override   { keepOutside(); }
        void resized() override { keepOutside(); }

    private:
        // The tip of an area that must stay in view (property "tipOutside", e.g. the Play & Write tab view) goes
        // below it, or above it when there is more room there, never over it.
        void keepOutside()
        {
            auto* parent = getParentComponent();
            if (placing || parent == nullptr) return;
            for (auto* c = restingOn.getComponent(); c != nullptr; c = c->getParentComponent())
                if (c->getProperties().contains ("tipOutside"))
                {
                    const auto area = parent->getLocalArea (c, c->getLocalBounds());
                    auto b = getBounds();
                    if (! b.intersects (area)) return;
                    const int below = parent->getHeight() - area.getBottom(), above = area.getY();
                    b.setY (below >= b.getHeight() || below >= above ? area.getBottom() + 4 : area.getY() - 4 - b.getHeight());
                    const juce::ScopedValueSetter<bool> once (placing, true);
                    setBounds (b.constrainedWithin (parent->getLocalBounds()));
                    return;
                }
        }

        bool placing = false;
        int wait;
        juce::Component::SafePointer<juce::Component> restingOn;
        juce::String restingTip;
        juce::uint32 restingSince = 0;
    };
}
