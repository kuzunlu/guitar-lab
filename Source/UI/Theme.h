#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace gl::theme
{
    // "Studio Dark": a near-black page, slightly lighter cards, one warm accent.
    inline const juce::Colour background  { 0xff0e0f12 }; // the page
    inline const juce::Colour panel       { 0xff14161a }; // cards and strips on the page
    inline const juce::Colour panelLight  { 0xff1d2027 }; // buttons, boxes and text fields
    inline const juce::Colour text        { 0xffe9eaee };
    inline const juce::Colour textDim     { 0xff8d93a0 };

    // The neck: flat and dark (no wood), thin frets, calm strings.
    inline const juce::Colour wood        { 0xff15171b };
    inline const juce::Colour woodDark    { 0xff15171b };
    inline const juce::Colour fretWire    { 0xff3a3f4a };
    inline const juce::Colour nut         { 0xff8a8f9c };
    inline const juce::Colour stringCol   { 0xff9ba1ad };
    inline const juce::Colour inlay       { 0xff5a6070 };

    inline const juce::Colour root        { 0xffff8a3d }; // orange: root notes
    inline const juce::Colour chordTone   { 0xff4aa3ff }; // blue: chord tones
    inline const juce::Colour scaleTone   { 0xff5f6676 }; // dark grey (light text): other scale notes
    inline const juce::Colour sounding    { 0xff5dff9a }; // green: notes playing right now
    inline const juce::Colour good        { 0xff3ecf6e };
    inline const juce::Colour bad         { 0xffff4d5e };
    inline const juce::Colour accent      { 0xfff5b84b };
    inline const juce::Colour timeSig     { 0xff36e2c8 }; // teal: time signatures in the tab view's ruler
    inline const juce::Colour rhythmMark  { 0xffff7eb6 }; // pink: where the rhythm starts under the tab (Rhythm switch)
    inline const juce::Colour noteBar     { 0xff8a6fd6 }; // violet: how long each note lasts in the tab view
    inline const juce::Colour onAccent    { 0xff1a1407 }; // text on an accent-coloured button
    inline const juce::Colour outline     { 0xff262a33 }; // thin edge of buttons, boxes and text fields

    // The main action of a tab (Calibrate, Play, Reharmonize...): filled with the accent colour, dark text.
    // Use it on one or two buttons per tab, so the eye finds them first.
    inline void primary (juce::Button& b)
    {
        b.setColour (juce::TextButton::buttonColourId, accent);
        b.setColour (juce::TextButton::textColourOffId, onAccent);
        b.setColour (juce::TextButton::textColourOnId, onAccent);
    }

    // A place between two notes where a paste goes in: a line with a small marker at both ends.
    inline void insertMark (juce::Graphics& g, float x, float top, float bottom)
    {
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRect (juce::Rectangle<float> (x - 2.5f, top, 5.0f, bottom - top));
        g.setColour (juce::Colours::white);
        g.fillRect (juce::Rectangle<float> (x - 1.0f, top, 2.0f, bottom - top));
        juce::Path tips;
        tips.addTriangle (x - 5.0f, top, x + 5.0f, top, x, top + 6.0f);
        tips.addTriangle (x - 5.0f, bottom, x + 5.0f, bottom, x, bottom - 6.0f);
        g.fillPath (tips);
    }

    // Applies the dark colours to standard JUCE widgets.
    class LookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel()
        {
            setColourScheme ({ panel, background, panelLight, textDim, text, accent, juce::Colours::black, accent, text });
            setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xff181a20));
            setColour (juce::TooltipWindow::textColourId, text);
            setColour (juce::TooltipWindow::outlineColourId, juce::Colour (0xff343844));
            setColour (juce::TabbedButtonBar::tabOutlineColourId, panelLight);
            setColour (juce::TabbedComponent::backgroundColourId, panel);
            setColour (juce::TabbedComponent::outlineColourId, juce::Colours::transparentBlack);
            setColour (juce::Slider::backgroundColourId, juce::Colour (0xff2e323c)); // the empty part of the track stays visible
            setColour (juce::Slider::trackColourId, accent);
            setColour (juce::Slider::thumbColourId, accent);
            setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff2e323c));
            setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff181a20));
            setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff2a2e38));
            setColour (juce::PopupMenu::highlightedTextColourId, text);
            setColour (juce::PopupMenu::textColourId, text);
            setColour (juce::TextButton::buttonColourId, panelLight);
            setColour (juce::ComboBox::backgroundColourId, panelLight);
            setColour (juce::ComboBox::outlineColourId, outline);
            setColour (juce::ComboBox::arrowColourId, textDim);
            setColour (juce::TextEditor::backgroundColourId, panelLight);
            setColour (juce::TextEditor::outlineColourId, outline);
            setColour (juce::TextEditor::focusedOutlineColourId, accent);
            setColour (juce::Slider::textBoxOutlineColourId, outline);
            setColour (juce::Slider::textBoxBackgroundColourId, panelLight);
        }

        // Buttons: rounded, flat, a thin edge; lighter when the mouse is over them, darker while pressed.
        // A button with the property look = "round" is a round icon button (Play / Stop, Record guitar): see drawButtonText.
        void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& colour,
                                   bool highlighted, bool down) override
        {
            const auto r = button.getLocalBounds().toFloat().reduced (0.5f);
            if (button.getProperties()["icon"].toString() == "menu")   // the symbol is the whole button
                return;
            auto fill = colour.withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.45f);
            if (down)             fill = fill.darker (0.25f);
            else if (highlighted) fill = fill.brighter (fill.getPerceivedBrightness() > 0.5f ? 0.08f : 0.25f);
            if (isRound (button))
            {
                const auto c = juce::Rectangle<float> (juce::jmin (r.getWidth(), r.getHeight()),
                                                       juce::jmin (r.getWidth(), r.getHeight())).withCentre (r.getCentre());
                g.setColour (fill);
                g.fillEllipse (c);
                if (colour == panelLight)
                {
                    g.setColour (button.hasKeyboardFocus (false) ? accent.withAlpha (0.7f) : juce::Colour (0xff2e323c));
                    g.drawEllipse (c.reduced (0.5f), 1.0f);
                }
                return;
            }
            g.setColour (fill);
            g.fillRoundedRectangle (r, 7.0f);
            if (colour == panelLight) // plain buttons get an edge; coloured ones stand out by their fill
            {
                g.setColour (button.hasKeyboardFocus (false) ? accent.withAlpha (0.7f) : outline);
                g.drawRoundedRectangle (r, 7.0f, 1.0f);
            }
        }

        // Round buttons draw an icon instead of their text: "Play" = a triangle, "Stop" = a square,
        // a button that records = a red dot (a square while it records). The text stays the tooltip's subject.
        void drawButtonText (juce::Graphics& g, juce::TextButton& button, bool highlighted, bool down) override
        {
            if (button.getProperties()["icon"].toString() == "menu")
            {
                // The menu symbol: a small square with three lines. Amber when on (the settings are hidden: click to
                // bring them back), grey when off (they are open). Brighter under the mouse.
                // "turn" (0 .. 1, set by the owner while it animates): at 0 (open) it stands turned 90 degrees and grey, at
                // 1 (hidden) it lies flat and amber.
                const auto c = button.getLocalBounds().toFloat().getCentre();
                const float turn = juce::jlimit (0.0f, 1.0f, (float) (double) button.getProperties().getWithDefault ("turn", button.getToggleState() ? 1.0 : 0.0));
                const auto fill = juce::Colour (0xff3a3f4a).interpolatedWith (accent, turn);
                juce::Graphics::ScopedSaveState keep (g);
                g.addTransform (juce::AffineTransform::rotation ((1.0f - turn) * juce::MathConstants<float>::halfPi, c.x, c.y));
                const auto mark = juce::Rectangle<float> (22.0f, 22.0f).withCentre (c);
                g.setColour ((highlighted || down ? fill.brighter (0.15f) : fill).withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.4f));
                g.fillRoundedRectangle (mark, 6.0f);
                g.setColour (textDim.brighter (0.3f).interpolatedWith (onAccent, turn));
                for (int i = 0; i < 3; ++i)
                    g.fillRect (juce::Rectangle<float> (mark.getX() + 5.0f, mark.getY() + 6.5f + 4.0f * (float) i, 12.0f, 1.6f));
                return;
            }
            if (button.getProperties()["look"].toString() == "icon")
            {
                drawIcon (g, button.getProperties()["icon"].toString(), button.getLocalBounds().toFloat().getCentre(),
                          text.withAlpha (button.isEnabled() ? (highlighted ? 1.0f : 0.8f) : 0.35f));
                return;
            }
            if (! isRound (button))
            {
                juce::LookAndFeel_V4::drawButtonText (g, button, highlighted, down);
                return;
            }
            const auto c = button.getLocalBounds().toFloat().getCentre();
            const float alpha = button.isEnabled() ? 1.0f : 0.45f;
            const auto ink = button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId
                                                                        : juce::TextButton::textColourOffId).withMultipliedAlpha (alpha);
            const bool records = button.getProperties()["icon"].toString() == "record";
            if (records && ! button.getToggleState())
            {
                g.setColour (bad.withMultipliedAlpha (alpha));
                g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (c));
            }
            else if (records || button.getButtonText() == "Stop")
            {
                g.setColour (ink);
                g.fillRoundedRectangle (juce::Rectangle<float> (11.0f, 11.0f).withCentre (c), 2.0f);
            }
            else
            {
                juce::Path tri;
                tri.addTriangle (c.x - 4.0f, c.y - 6.5f, c.x - 4.0f, c.y + 6.5f, c.x + 7.0f, c.y);
                g.setColour (ink);
                g.fillPath (tri);
            }
        }

        // On/off controls. Normally a switch (a small track with a knob) and the text after it.
        // With the property look = "pill": a rounded pill that is outlined in the accent colour when on (the transport bar).
        void drawToggleButton (juce::Graphics& g, juce::ToggleButton& button, bool highlighted, bool down) override
        {
            juce::ignoreUnused (down);
            const float alpha = button.isEnabled() ? 1.0f : 0.4f;
            const bool on = button.getToggleState();
            const float p = toggleAnimation (button);   // 0 = off .. 1 = on, eased while it changes
            const auto b = button.getLocalBounds().toFloat();
            if (button.getProperties()["look"].toString() == "pill")
            {
                const auto r = b.reduced (0.5f);
                const float rad = r.getHeight() * 0.5f;
                g.setColour (accent.withAlpha (0.12f * p).withMultipliedAlpha (alpha));
                g.fillRoundedRectangle (r, rad);
                g.setColour ((highlighted ? juce::Colour (0xff3a3f4a) : outline).interpolatedWith (accent, p).withMultipliedAlpha (alpha));
                g.drawRoundedRectangle (r, rad, 1.0f);
                g.setColour ((highlighted ? text : textDim.brighter (0.15f)).interpolatedWith (accent, p).withMultipliedAlpha (alpha));
                g.setFont (juce::FontOptions (13.0f));
                g.drawText (button.getButtonText(), b.reduced (8.0f, 0.0f), juce::Justification::centred, true);
                return;
            }

            const float tw = 28.0f, th = 16.0f;
            const auto track = juce::Rectangle<float> (2.0f, (b.getHeight() - th) * 0.5f, tw, th);
            juce::ignoreUnused (on);
            g.setColour (juce::Colour (highlighted ? 0xff353a45 : 0xff2b2f38).interpolatedWith (accent, p).withMultipliedAlpha (alpha));
            g.fillRoundedRectangle (track, th * 0.5f);
            const float k = th - 6.0f;
            const float offX = track.getX() + th * 0.5f, onX = track.getRight() - th * 0.5f;
            const auto knob = juce::Rectangle<float> (k, k).withCentre ({ offX + (onX - offX) * p, track.getCentreY() });
            g.setColour (textDim.interpolatedWith (onAccent, p).withMultipliedAlpha (alpha));
            g.fillEllipse (knob);
            if (button.hasKeyboardFocus (false))
            {
                g.setColour (accent.withAlpha (0.7f));
                g.drawRoundedRectangle (track.expanded (1.5f), th * 0.5f + 1.5f, 1.0f);
            }

            g.setColour (button.findColour (juce::ToggleButton::textColourId).withMultipliedAlpha (alpha));
            g.setFont (juce::FontOptions (juce::jmin (13.5f, b.getHeight() * 0.7f)));
            g.drawFittedText (button.getButtonText(), button.getLocalBounds().withTrimmedLeft ((int) tw + 9).withTrimmedRight (2),
                              juce::Justification::centredLeft, 10);
        }

        // A toggle's position from off (0) to on (1). When its state changes, it moves there in 160 ms with an ease in
        // and out; the animator repaints it until it arrives. The first drawing shows the state at once.
        static float toggleAnimation (juce::Button& button)
        {
            auto& props = button.getProperties();
            const double target = button.getToggleState() ? 1.0 : 0.0;
            const double now = juce::Time::getMillisecondCounterHiRes();
            constexpr double duration = 160.0;
            if (! props.contains ("animTo"))
            {
                props.set ("animFrom", target);
                props.set ("animTo", target);
                props.set ("animStart", 0.0);
                return (float) target;
            }
            auto position = [&]
            {
                const double from = props["animFrom"], to = props["animTo"], start = props["animStart"];
                const double t = juce::jlimit (0.0, 1.0, (now - start) / duration);
                const double e = t < 0.5 ? 2.0 * t * t : 1.0 - std::pow (-2.0 * t + 2.0, 2.0) * 0.5;
                return from + (to - from) * e;
            };
            if ((double) props["animTo"] != target)
            {
                props.set ("animFrom", position());
                props.set ("animTo", target);
                props.set ("animStart", now);
            }
            const double start = props["animStart"];
            if (now - start < duration) ToggleAnimator::get().keepGoing (button);
            return (float) position();
        }

        // Repaints the toggles that are moving, about 60 times a second, and stops when none moves.
        struct ToggleAnimator : private juce::Timer
        {
            static ToggleAnimator& get() { static ToggleAnimator a; return a; }
            void keepGoing (juce::Component& c)
            {
                for (auto& m : moving) if (m.getComponent() == &c) return;
                moving.push_back (&c);
                if (! isTimerRunning()) startTimerHz (60);
            }
        private:
            void timerCallback() override
            {
                auto now = std::move (moving);
                moving.clear();
                for (auto& m : now) if (m != nullptr) m->repaint();   // drawing adds it again while it still moves
                if (moving.empty() && now.empty()) stopTimer();
            }
            std::vector<juce::Component::SafePointer<juce::Component>> moving;
        };

        // Check boxes: a rounded box with an accent-coloured tick and edge when on (calm, so the main buttons stay the brightest).
        void drawTickBox (juce::Graphics& g, juce::Component&, float x, float y, float w, float h,
                          bool ticked, bool enabled, bool highlighted, bool) override
        {
            const auto r = juce::Rectangle<float> (x, y, w, h).reduced (1.0f);
            const float alpha = enabled ? 1.0f : 0.4f;
            if (ticked)
            {
                g.setColour (accent.withAlpha (0.15f * alpha));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour (accent.withMultipliedAlpha (0.8f * alpha));
                g.drawRoundedRectangle (r, 4.0f, 1.2f);
                auto tick = getTickShape (0.75f);
                g.setColour (accent.withMultipliedAlpha (alpha));
                g.fillPath (tick, tick.getTransformToScaleToFit (r.reduced (3.0f, 3.5f), false));
            }
            else
            {
                g.setColour (background.withMultipliedAlpha (alpha));
                g.fillRoundedRectangle (r, 4.0f);
                g.setColour ((highlighted ? textDim.brighter (0.3f) : textDim).withMultipliedAlpha (alpha));
                g.drawRoundedRectangle (r, 4.0f, 1.2f);
            }
        }

        // Drop-down boxes: same shape as the buttons, with a small arrow.
        void drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
        {
            const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
            auto fill = box.findColour (juce::ComboBox::backgroundColourId);
            if (box.isMouseOver (true) && box.isEnabled()) fill = fill.brighter (0.25f);
            g.setColour (fill.withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.45f));
            g.fillRoundedRectangle (r, 7.0f);
            g.setColour (box.hasKeyboardFocus (true) ? accent.withAlpha (0.7f) : box.findColour (juce::ComboBox::outlineColourId));
            g.drawRoundedRectangle (r, 7.0f, 1.0f);

            const float cx = (float) width - 15.0f, cy = (float) height * 0.5f;
            juce::Path arrow;
            arrow.startNewSubPath (cx - 4.5f, cy - 2.0f);
            arrow.lineTo (cx, cy + 2.5f);
            arrow.lineTo (cx + 4.5f, cy - 2.0f);
            g.setColour (box.findColour (juce::ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 1.0f : 0.3f));
            g.strokePath (arrow, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Tabs: one dark pill holding all tabs; the open tab is a lighter rounded block with bright bold text.
        int getTabButtonBestWidth (juce::TabBarButton& button, int tabDepth) override
        {
            const auto font = getTabButtonFont (button, (float) tabDepth);
            return juce::GlyphArrangement::getStringWidthInt (font, button.getButtonText().trim()) + 30;
        }

        int getTabButtonOverlap (int) override { return -2; } // a small gap between tabs

        juce::Font getTabButtonFont (juce::TabBarButton&, float) override
        {
            return juce::Font (juce::FontOptions (14.5f, juce::Font::bold));
        }

        void drawTabButton (juce::TabBarButton& button, juce::Graphics& g, bool over, bool) override
        {
            const auto r = button.getActiveArea().toFloat().reduced (0.0f, 3.0f);
            // The open tab sits on the amber block (drawn by the bar, so it can slide): the text turns dark as much as
            // the block covers the tab.
            const auto bounds = button.getBounds().toFloat();
            const float cover = juce::jlimit (0.0f, 1.0f, tabPill (button.getTabbedButtonBar()).getIntersection (bounds).getWidth()
                                                          / std::max (1.0f, bounds.getWidth()));
            // Hover: a soft grey block, never on the open tab (while the amber block slides in under the mouse, a grey
            // block on top of it would show as dark edges round the tab).
            if (over && ! button.isFrontTab() && cover <= 0.0f)
            {
                g.setColour (juce::Colour (0xff2a2e37));
                g.fillRoundedRectangle (r, 7.0f);
            }
            g.setColour ((over ? text : juce::Colour (0xffc4c8d0)).interpolatedWith (onAccent, cover));
            g.setFont (getTabButtonFont (button, r.getHeight()));
            g.drawText (button.getButtonText().trim(), button.getTextArea(), juce::Justification::centred, false);
        }

        void drawTabbedButtonBarBackground (juce::TabbedButtonBar& bar, juce::Graphics& g) override
        {
            g.setColour (background);
            g.fillRect (bar.getLocalBounds());
            juce::Rectangle<int> all;
            for (int i = 0; i < bar.getNumTabs(); ++i)
                if (auto* b = bar.getTabButton (i)) all = all.isEmpty() ? b->getBounds() : all.getUnion (b->getBounds());
            g.setColour (juce::Colour (0xff1b1e24));
            g.fillRoundedRectangle (all.toFloat().expanded (3.0f, 0.0f), 9.0f);
            g.setColour (outline);
            g.drawRoundedRectangle (all.toFloat().expanded (3.0f, 0.0f).reduced (0.5f), 9.0f, 1.0f);
            g.setColour (accent);
            g.fillRoundedRectangle (tabPill (bar), 7.0f);
        }

        // Where the amber block of the open tab is: under it, or (while it slides to a new tab) where the bar says.
        static juce::Rectangle<float> tabPill (juce::TabbedButtonBar& bar)
        {
            auto& p = bar.getProperties();
            if (p.contains ("pillW"))
                return { (float) p["pillX"], (float) p["pillY"], (float) p["pillW"], (float) p["pillH"] };
            if (auto* b = bar.getTabButton (bar.getCurrentTabIndex())) return b->getBounds().toFloat().reduced (0.0f, 3.0f);
            return {};
        }

        void drawTabAreaBehindFrontButton (juce::TabbedButtonBar&, juce::Graphics&, int, int) override {}

        // Sliders: a small stop at each end of the track (taller than the knob), so it is clear where the range starts and ends.
        void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos, float minSliderPos,
                               float maxSliderPos, juce::Slider::SliderStyle style, juce::Slider& slider) override
        {
            if (! slider.isBar() && slider.isHorizontal())
            {
                const float mid = (float) y + (float) height * 0.5f;
                const float h = juce::jmin ((float) height * 0.8f, 18.0f);
                g.setColour (juce::Colour (0xff4a505c));
                g.fillRoundedRectangle ((float) x - 1.0f, mid - h * 0.5f, 2.0f, h, 1.0f);
                g.fillRoundedRectangle ((float) (x + width) - 1.0f, mid - h * 0.5f, 2.0f, h, 1.0f);
            }
            juce::LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
        }

        // Tooltips: wider and left-aligned so long help texts are easy to read.
        juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                               juce::Rectangle<int> parentArea) override
        {
            const auto layout = makeTooltipLayout (tipText);
            const int w = (int) layout.getWidth() + 24;
            const int h = (int) layout.getHeight() + 16;
            return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                         screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6)  : screenPos.y + 6,
                                         w, h).constrainedWithin (parentArea);
        }

        void drawTooltip (juce::Graphics& g, const juce::String& tipText, int width, int height) override
        {
            g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
            g.fillRoundedRectangle (0, 0, (float) width, (float) height, 8.0f);
            g.setColour (findColour (juce::TooltipWindow::outlineColourId));
            g.drawRoundedRectangle (0.5f, 0.5f, width - 1.0f, height - 1.0f, 8.0f, 1.0f);
            makeTooltipLayout (tipText).draw (g, { 12.0f, 8.0f, width - 24.0f, height - 16.0f });
        }

    private:
        static bool isRound (const juce::Button& b) { return b.getProperties()["look"].toString() == "round"; }

        // Small line icons (16 x 16) for icon buttons: "manual" = an open book, "settings" = three sliders.
        static void drawIcon (juce::Graphics& g, const juce::String& name, juce::Point<float> c, juce::Colour ink)
        {
            juce::Path p;
            const float x = c.x - 8.0f, y = c.y - 8.0f;
            if (name == "manual")
            {
                p.startNewSubPath (x + 8.0f, y + 4.5f);
                p.quadraticTo (x + 5.0f, y + 2.5f, x + 1.5f, y + 3.0f);
                p.lineTo (x + 1.5f, y + 13.0f);
                p.quadraticTo (x + 5.0f, y + 12.5f, x + 8.0f, y + 14.0f);
                p.quadraticTo (x + 11.0f, y + 12.5f, x + 14.5f, y + 13.0f);
                p.lineTo (x + 14.5f, y + 3.0f);
                p.quadraticTo (x + 11.0f, y + 2.5f, x + 8.0f, y + 4.5f);
                p.lineTo (x + 8.0f, y + 14.0f);
            }
            else if (name == "snapshot")
            {
                // A tray with an arrow going out of it (share).
                p.startNewSubPath (x + 2.0f, y + 9.0f);
                p.lineTo (x + 2.0f, y + 14.0f);
                p.lineTo (x + 14.0f, y + 14.0f);
                p.lineTo (x + 14.0f, y + 9.0f);
                p.startNewSubPath (x + 8.0f, y + 10.5f);
                p.lineTo (x + 8.0f, y + 1.5f);
                p.startNewSubPath (x + 4.5f, y + 5.0f);
                p.lineTo (x + 8.0f, y + 1.5f);
                p.lineTo (x + 11.5f, y + 5.0f);
            }
            else
            {
                for (int i = 0; i < 3; ++i)
                {
                    const float lx = x + 3.0f + 5.0f * (float) i, ky = y + (i == 1 ? 5.0f : (i == 0 ? 10.0f : 8.5f));
                    p.startNewSubPath (lx, y + 1.5f);
                    p.lineTo (lx, ky - 2.0f);
                    p.startNewSubPath (lx, ky + 2.0f);
                    p.lineTo (lx, y + 14.5f);
                    p.addEllipse (lx - 2.0f, ky - 2.0f, 4.0f, 4.0f);
                }
            }
            g.setColour (ink);
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        static juce::TextLayout makeTooltipLayout (const juce::String& tip)
        {
            // First line = bold title, rest = normal text.
            const auto title = tip.upToFirstOccurrenceOf ("\n", false, false);
            const auto body  = tip.fromFirstOccurrenceOf ("\n", false, false);

            juce::AttributedString s;
            s.setJustification (juce::Justification::topLeft);
            s.append (title, juce::Font (juce::FontOptions (14.5f, juce::Font::bold)), accent);
            if (body.isNotEmpty())
                s.append ("\n" + body, juce::Font (juce::FontOptions (13.5f)), text);

            juce::TextLayout layout;
            layout.createLayout (s, 420.0f);
            return layout;
        }
    };
}
