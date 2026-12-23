#include "UI/FretboardComponent.h"

#include <cmath>

namespace gl
{
    namespace
    {
        constexpr float kNameColumn = 34.0f;
        constexpr float kOpenColumn = 30.0f;
        constexpr float kNumberRow  = 18.0f;
        constexpr double kEndSlot   = kNumFrets + 0.6; // a little room after the last fret
    }

    FretboardComponent::FretboardComponent()
    {
        setInstrument (Instrument{});
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void FretboardComponent::setInstrument (const Instrument& i)
    {
        inst = i;
        if (hover && ! inst.isValid (*hover)) hover.reset();
        if (pressed && ! inst.isValid (*pressed)) pressed.reset();
        soundFrets.assign ((size_t) inst.numStrings(), -1);
        soundBends.assign ((size_t) inst.numStrings(), 0.0f);
        repaint();
    }

    void FretboardComponent::setMarks (std::vector<Mark> m)
    {
        marks = std::move (m);
        repaint();
    }

    void FretboardComponent::setPitchClassLayer (std::map<PitchClass, juce::Colour> pcs)
    {
        pcLayer = std::move (pcs);
        repaint();
    }

    void FretboardComponent::setSounding (const std::vector<int>& frets, const std::vector<float>& bends, const std::vector<float>& slides)
    {
        if (frets == soundFrets && bends == soundBends && slides == soundSlides)
            return;
        soundFrets = frets;
        soundBends = bends;
        soundSlides = slides;
        repaint();
    }

    // -----------------------------------------------------------------------
    void FretboardComponent::resized()
    {
        auto r = getLocalBounds().toFloat().reduced (4.0f, 4.0f);
        r.removeFromBottom (kNumberRow);
        r.removeFromLeft (kNameColumn + kOpenColumn);
        r.removeFromRight (4.0f);
        board = r;
    }

    float FretboardComponent::fretX (int fret) const
    {
        // Mix of real guitar spacing and equal spacing, so the high frets stay big enough to click.
        const double real  = (1.0 - std::pow (2.0, -fret / 12.0)) / (1.0 - std::pow (2.0, -kEndSlot / 12.0));
        const double equal = fret / kEndSlot;
        return board.getX() + (float) (0.55 * real + 0.45 * equal) * board.getWidth();
    }

    float FretboardComponent::gapY() const
    {
        return board.getHeight() / (float) std::max (1, inst.numStrings());
    }

    float FretboardComponent::stringY (int string) const
    {
        return board.getY() + gapY() * (string + 0.5f);
    }

    juce::Point<float> FretboardComponent::centreOf (FretPos p) const
    {
        const float x = p.fret == 0 ? board.getX() - kOpenColumn * 0.5f
                                    : (fretX (p.fret - 1) + fretX (p.fret)) * 0.5f;
        return { x, stringY (p.string) };
    }

    std::optional<FretPos> FretboardComponent::posAt (juce::Point<float> p) const
    {
        if (p.y < board.getY() || p.y >= board.getBottom())
            return std::nullopt;

        const int string = juce::jlimit (0, inst.numStrings() - 1, (int) ((p.y - board.getY()) / gapY()));

        if (p.x < board.getX())
            return p.x >= board.getX() - kOpenColumn ? std::optional<FretPos> (FretPos { string, 0 }) : std::nullopt;

        for (int f = 1; f <= kNumFrets; ++f)
            if (p.x < fretX (f))
                return FretPos { string, f };

        return std::nullopt;
    }

    // -----------------------------------------------------------------------
    void FretboardComponent::drawDot (juce::Graphics& g, juce::Point<float> c, float r, juce::Colour col,
                                      const juce::String& text, bool filled)
    {
        auto area = juce::Rectangle<float> (r * 2, r * 2).withCentre (c);
        if (filled)
        {
            g.setColour (col);
            g.fillEllipse (area);
            g.setColour (col.getPerceivedBrightness() > 0.6f ? juce::Colours::black : juce::Colours::white);
        }
        else
        {
            g.setColour (col);
            g.drawEllipse (area.reduced (1.0f), 2.0f);
        }

        if (text.isNotEmpty())
        {
            g.setFont (juce::FontOptions (juce::jmin (13.0f, r * 1.05f), juce::Font::bold));
            g.drawText (text, area, juce::Justification::centred, false);
        }
    }

    void FretboardComponent::paint (juce::Graphics& g)
    {
        g.fillAll (theme::background);

        const int strings = inst.numStrings();
        const float gap = gapY();

        // The neck: one flat dark board (the open-string column stays the page colour)
        g.setColour (theme::wood);
        g.fillRoundedRectangle (juce::Rectangle<float> (board.getX(), board.getY(), fretX (kNumFrets) - board.getX(), board.getHeight()), 6.0f);

        // Practice range
        if (rangeLo >= 0 && rangeHi >= rangeLo)
        {
            const float x0 = rangeLo == 0 ? board.getX() - kOpenColumn : fretX (rangeLo - 1);
            const float x1 = fretX (juce::jmax (rangeHi, 0));
            g.setColour (theme::accent.withAlpha (0.10f));
            g.fillRect (juce::Rectangle<float> (x0, board.getY(), x1 - x0, board.getHeight()));
        }

        // Inlays
        g.setColour (theme::inlay);
        for (int f : { 3, 5, 7, 9, 12, 15, 17, 19, 21, 24 })
        {
            const float x = (fretX (f - 1) + fretX (f)) * 0.5f;
            const float r = juce::jmin (6.0f, (fretX (f) - fretX (f - 1)) * 0.18f);
            if (f == 12 || f == 24)
            {
                g.fillEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre ({ x, board.getY() + board.getHeight() * 0.25f }));
                g.fillEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre ({ x, board.getY() + board.getHeight() * 0.75f }));
            }
            else
            {
                g.fillEllipse (juce::Rectangle<float> (r * 2, r * 2).withCentre ({ x, board.getCentreY() }));
            }
        }

        // Heat map (trainer)
        if (heat)
        {
            for (int s = 0; s < strings; ++s)
                for (int f = 0; f <= kNumFrets; ++f)
                {
                    const double acc = heat ({ s, f });
                    if (acc < 0) continue;
                    const float x0 = f == 0 ? board.getX() - kOpenColumn : fretX (f - 1);
                    const float x1 = f == 0 ? board.getX() : fretX (f);
                    g.setColour (theme::bad.interpolatedWith (theme::good, (float) acc).withAlpha (0.38f));
                    g.fillRect (juce::Rectangle<float> (x0 + 1, board.getY() + gap * s + 1, x1 - x0 - 2, gap - 2));
                }
        }

        // Frets and nut
        g.setColour (juce::Colours::white);   // frets and strings: pure white (owner's wish)
        for (int f = 1; f < kNumFrets; ++f)
            g.fillRect (juce::Rectangle<float> (fretX (f) - 0.75f, board.getY(), 1.5f, board.getHeight()));
        g.setColour (theme::nut);
        g.fillRoundedRectangle (juce::Rectangle<float> (board.getX() - 2.0f, board.getY(), 3.0f, board.getHeight()), 1.0f);

        // Fret numbers
        for (int f = 0; f <= kNumFrets; ++f)
        {
            const bool octave = (f % 12 == 0);
            const bool marked = f == 3 || f == 5 || f == 7 || f == 9 || f == 15 || f == 17 || f == 19 || f == 21;
            g.setColour (octave ? theme::accent : marked ? theme::text.withAlpha (0.85f) : theme::textDim);
            g.setFont (juce::FontOptions (12.0f, octave ? juce::Font::bold : juce::Font::plain));
            const float cx = centreOf ({ 0, f }).x;
            g.drawText (juce::String (f), juce::Rectangle<float> (30.0f, kNumberRow).withCentre ({ cx, board.getBottom() + kNumberRow * 0.5f + 2 }),
                        juce::Justification::centred);
        }

        // Strings + names
        for (int s = 0; s < strings; ++s)
        {
            const float y = stringY (s);
            const float thick = 1.0f + 0.35f * s * (6.0f / (float) strings);
            g.setColour (juce::Colour (0xffe3c27a));   // strings: warm bronze, clear against the white frets
            g.fillRect (juce::Rectangle<float> (board.getX() - kOpenColumn, y - thick * 0.5f,
                                                fretX (kNumFrets) - board.getX() + kOpenColumn, thick));

            g.setColour (theme::textDim.brighter (0.2f));
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (juce::String (midiNoteName (inst.tuning()[(size_t) s], preferFlats)),
                        juce::Rectangle<float> (4.0f, y - 9.0f, kNameColumn - 4.0f, 18.0f), juce::Justification::centredLeft);
        }

        const float dotR = juce::jmin (gap * 0.38f, 13.0f);

        // All note names (faint)
        if (showAllNames)
        {
            g.setFont (juce::FontOptions (10.5f));
            for (int s = 0; s < strings; ++s)
                for (int f = 0; f <= kNumFrets; ++f)
                {
                    if (pcLayer.count (pitchClassOf (inst.noteAt ({ s, f })))) continue;
                    g.setColour (theme::text.withAlpha (0.45f));
                    g.drawText (juce::String (pitchClassName (pitchClassOf (inst.noteAt ({ s, f })), preferFlats)),
                                juce::Rectangle<float> (28.0f, 14.0f).withCentre (centreOf ({ s, f })), juce::Justification::centred);
                }
        }

        // Scale / chord layer
        for (int s = 0; s < strings; ++s)
            for (int f = 0; f <= kNumFrets; ++f)
            {
                const auto pc = pitchClassOf (inst.noteAt ({ s, f }));
                auto it = pcLayer.find (pc);
                if (it != pcLayer.end())
                    drawDot (g, centreOf ({ s, f }), dotR * 0.85f, it->second,
                             juce::String (pitchClassName (pc, preferFlats)), true);
            }

        // Marks
        for (const auto& m : marks)
        {
            if (! inst.isValid (m.pos)) continue;
            const auto text = m.label.isNotEmpty() ? m.label
                                                   : juce::String (pitchClassName (pitchClassOf (inst.noteAt (m.pos)), preferFlats));
            drawDot (g, centreOf (m.pos), dotR, m.colour, text, m.filled);
        }

        // Sounding notes: green dot, moved along the string by a slide (between frets on the way) and up by the bend
        // (one string gap = a whole step)
        for (int s = 0; ! quizActive && s < strings && s < (int) soundFrets.size(); ++s)
        {
            int f = soundFrets[(size_t) s];
            if (f < 0 || s == dragHint.string) continue;   // a dragged note is drawn by its hint below

            const float slide = (size_t) s < soundSlides.size() ? soundSlides[(size_t) s] : 0.0f;
            const double at = juce::jlimit (0.0, (double) kNumFrets, f + (double) slide);
            const int f0 = (int) std::floor (at), f1 = std::min (kNumFrets, f0 + 1);
            const auto a = centreOf ({ s, f0 }), b = centreOf ({ s, f1 });
            const auto base = a + (b - a) * (float) (at - f0);
            f = (int) std::lround (at);   // the fret under the finger now (its name on the dot)
            const float bend = ((size_t) s < soundBends.size() ? soundBends[(size_t) s] : 0.0f) - slide;
            const auto c = base.translated (0.0f, -bend * gap * 0.5f);

            if (std::abs (bend) > 0.05f)
            {
                g.setColour (theme::sounding.withAlpha (0.6f));
                g.drawLine (base.x, base.y, c.x, c.y, 3.0f);
            }

            g.setColour (theme::sounding.withAlpha (0.25f));
            g.fillEllipse (juce::Rectangle<float> (dotR * 3.0f, dotR * 3.0f).withCentre (c));
            drawDot (g, c, dotR, theme::sounding, juce::String (pitchClassName (pitchClassOf (inst.noteAt ({ s, f })), preferFlats)), true);
        }

        // The note being dragged: between frets for a slide, moved up by a bend, with what will be written.
        if (! quizActive && dragHint.string >= 0 && dragHint.string < strings)
        {
            const double v = juce::jlimit (0.0, (double) kNumFrets, dragHint.fret);
            const int f0 = (int) std::floor (v), f1 = std::min (kNumFrets, f0 + 1);
            const auto a = centreOf ({ dragHint.string, f0 }), b = centreOf ({ dragHint.string, f1 });
            const auto base = a + (b - a) * (float) (v - f0);
            const auto c = base.translated (0.0f, -dragHint.bend * gap * 0.5f);
            if (std::abs (dragHint.bend) > 0.05f)
            {
                g.setColour (theme::sounding.withAlpha (0.6f));
                g.drawLine (base.x, base.y, c.x, c.y, 3.0f);
            }
            g.setColour (theme::sounding.withAlpha (0.25f));
            g.fillEllipse (juce::Rectangle<float> (dotR * 3.0f, dotR * 3.0f).withCentre (c));
            const int note = inst.noteAt ({ dragHint.string, (int) std::lround (v) }) + (int) std::lround (dragHint.bend);
            drawDot (g, c, dotR, theme::sounding, juce::String (pitchClassName (pitchClassOf (note), preferFlats)), true);

            if (dragHint.label.isNotEmpty())
            {
                const juce::FontOptions font (13.0f, juce::Font::bold);
                const float w = juce::GlyphArrangement::getStringWidth (font, dragHint.label) + 12.0f;
                auto box = juce::Rectangle<float> (w, 20.0f).withCentre (c.translated (0.0f, -dotR - 14.0f));
                box = box.withX (juce::jlimit (0.0f, std::max (0.0f, getWidth() - w), box.getX())).withY (std::max (0.0f, box.getY()));
                g.setColour (theme::panel.withAlpha (0.92f));
                g.fillRoundedRectangle (box, 5.0f);
                g.setColour (theme::sounding);
                g.drawRoundedRectangle (box, 5.0f, 1.5f);
                g.setFont (font);
                g.setColour (theme::text);
                g.drawText (dragHint.label, box, juce::Justification::centred, false);
            }
        }

        // Hover
        if (hover)
        {
            g.setColour (theme::text.withAlpha (0.7f));
            g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (centreOf (*hover)), 1.5f);
        }
    }

    // -----------------------------------------------------------------------
    void FretboardComponent::mouseDown (const juce::MouseEvent& e)
    {
        pressed = posAt (e.position);
        pressPoint = e.position;
        if (pressed && onPress)
            onPress (*pressed, e.mods);
    }

    void FretboardComponent::mouseDrag (const juce::MouseEvent& e)
    {
        if (! pressed || ! onDrag)
            return;

        // Both at once, so one drag can chain them (slide to 9, then bend): up / down = a bend (up = the pitch goes up,
        // down = like releasing a pre-bent string), along the string = a slide, from the press point. A small wobble
        // is no move (a bend's hand drifting sideways, a slide's up and down).
        auto fretUnder = [this] (float x)   // fractional fret under x, so slides glide smoothly (centre of fret f = f)
        {
            if (x < board.getX()) return 0.0;
            for (int f = 1; f <= kNumFrets; ++f)
                if (x < fretX (f))
                {
                    const float lo = fretX (f - 1), hi = fretX (f);
                    return (f - 0.5) + (x - lo) / (hi - lo);
                }
            return (double) kNumFrets;
        };
        auto deadZone = [] (double v, double zone) { return std::abs (v) <= zone ? 0.0 : v - std::copysign (zone, v); };
        const double bend = deadZone (-(e.position.y - pressPoint.y) / gapY() * 2.0, 0.3);
        // A slide follows the mouse exactly once past its small wobble zone (no lag behind the mouse).
        const double slideRaw = fretUnder (e.position.x) - fretUnder (pressPoint.x);
        const double slide = std::abs (slideRaw) <= 0.25 ? 0.0 : slideRaw;

        onDrag (*pressed, bend, slide);
    }

    void FretboardComponent::mouseUp (const juce::MouseEvent&)
    {
        if (pressed && onRelease)
            onRelease (*pressed);
        pressed.reset();
    }

    void FretboardComponent::mouseMove (const juce::MouseEvent& e)
    {
        auto p = posAt (e.position);
        if (p != hover)
        {
            hover = p;
            repaint();
        }
    }

    void FretboardComponent::mouseExit (const juce::MouseEvent&)
    {
        hover.reset();
        repaint();
    }

    juce::String FretboardComponent::getTooltip()
    {
        if (quizActive)
            return hover ? "String " + juce::String (hover->string + 1) + ", fret " + juce::String (hover->fret)
                           + "\nNote names return after you answer."
                         : juce::String ("Trainer\nNote names return after you answer.");
        if (! hover)
            return "Fretboard (24 frets)\n"
                   "Top line = highest string, like guitar tab.\n"
                   "Click a spot to play it. While holding the mouse:\n"
                   "  - drag up to BEND the note up, down to bend it down (one string gap = one whole step),\n"
                   "  - drag left or right to SLIDE along the string.\n"
                   "Green dots = notes sounding now. Coloured dots = the scale or chord you picked.";

        const auto note = inst.noteAt (*hover);
        const int stringNumber = hover->string + 1;
        return juce::String ("String ") + juce::String (stringNumber) + " (" + juce::String (midiNoteName (inst.tuning()[(size_t) hover->string], preferFlats))
             + "), fret " + juce::String (hover->fret) + "\n"
             + "Note: " + juce::String (midiNoteName (note, preferFlats)) + "   MIDI number: " + juce::String (note) + "\n"
             + "Click to play. Hold and drag up / down to bend up / down, left / right to slide.";
    }
}
