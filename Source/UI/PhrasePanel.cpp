#include "UI/PhrasePanel.h"

#include <cmath>
#include <map>

namespace gl
{
    namespace
    {
        constexpr float kPxPerBeat = 52.0f;
        constexpr float kTabLeft   = 6.0f;
        constexpr float kRulerH    = 16.0f;   // bar numbers (drag here to loop a section)
        constexpr float kTabTop    = 34.0f;   // ruler + the chord names row

        const double kStepBeats[] = { 0.25, 0.5, 1.0 / 3.0, 1.0, 2.0, 4.0, 0.125, 0.0625, 1.0 / 6.0, 2.0 / 3.0 };   // by Step box id (7 = 1/32, 8 = 1/64, 9 = 1/16T, 10 = 1/4T)

        // Vibrato speed box (id = index + 1): Hz (the slider), or waves a beat in time with the tempo.
        const char*  kVibSyncNames[] = { "Hz", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
        const double kVibPerBeat[]   = { 0.0, 1.0, 2.0, 3.0, 4.0, 6.0, 8.0 };
        // Tremolo picking box (id = index + 1): picks a beat.
        const char* kTremoloNames[] = { "Off", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/64" };
        const int   kTremoloPicks[] = { 0, 2, 3, 4, 6, 8, 16 };

        juce::String bendAmountText (double semitones);   // "1/4", "1/2", "full", "1 1/2" (below)

        // Time signatures of the Time box (id = index + 1).
        const int kTimes[][2] = { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 4 }, { 2, 2 },
                                  { 3, 8 }, { 6, 8 }, { 9, 8 }, { 12, 8 }, { 5, 8 }, { 7, 8 } };

        // Keys of the Key box: id 1 = auto (guessed), 2..14 = major with 6 flats .. 6 sharps, 15..27 = minor.
        const char* kMajorNames[13] = { "Gb", "Db", "Ab", "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#" };
        const char* kMinorNames[13] = { "Eb", "Bb", "F", "C", "G", "D", "A", "E", "B", "F#", "C#", "G#", "D#" };

        juce::String keyChoiceName (const KeyChange& k)
        {
            if (k.automatic) return "auto";
            const int i = juce::jlimit (0, 12, k.fifths + 6);
            return juce::String ((k.minor ? kMinorNames : kMajorNames)[i]) + (k.minor ? " minor" : " major");
        }

        int keyChoiceId (const KeyChange& k)
        {
            return k.automatic ? 1 : (k.minor ? 15 : 2) + juce::jlimit (0, 12, k.fifths + 6);
        }

        bool sameKey (const KeyChange& a, const KeyChange& b)
        {
            return a.automatic == b.automatic && (a.automatic || (a.fifths == b.fifths && a.minor == b.minor));
        }
    }

    // =======================================================================
    // TabView
    // =======================================================================
    float TabView::beatToX (double beat) const { return kTabLeft + (float) beat * pxPerBeat; }

    double TabView::lineStep() const
    {
        for (double s : { 0.0625, 0.125, 0.25, 0.5, 1.0 })   // 1/64 .. 1/4
            if (s * pxPerBeat >= 24.0f) return s;   // finer lines only once they are well apart
        return pxPerBeat >= 5.0f ? 1.0 : proc.phrase.barBeats();
    }

    double TabView::lineNext (double beat, int dir, double lineGap) const
    {
        // The grid line after (dir +1) or before (-1) this beat; lines count from each bar start (7/8: 0, 1, 2, 3, 3.5).
        const double bar = proc.phrase.barBeats(), step = lineGap > 0.0 ? lineGap : lineStep();
        double start = std::floor (beat / bar + 1.0e-9) * bar, rel = beat - start;
        if (dir > 0)
            return std::min (start + (std::floor (rel / step + 1.0e-6) + 1.0) * step, start + bar);
        if (rel < 1.0e-6) { start -= bar; rel = bar; }
        return start + std::max (0.0, std::ceil (rel / step - 1.0e-6) - 1.0) * step;
    }

    double TabView::snap (double beat) const
    {
        // The nearest grid line, counted from the bar start (bars of 7/8 are 3.5 beats), or a place of a written tuplet
        // (when its places are as far apart as the lines).
        const double bar = proc.phrase.barBeats(), step = lineStep();
        const double start = std::floor (beat / bar + 1.0e-9) * bar;
        double best = start + std::min (bar, std::round ((beat - start) / step) * step);
        for (const auto& n : proc.phrase.notes)
            if (n.tuplet >= 2 && n.tupletSpan / n.tuplet * pxPerBeat >= 24.0f
                && beat >= n.tupletFrom - step && beat <= n.tupletFrom + n.tupletSpan + step)
                for (int k = 0; k <= n.tuplet; ++k)
                    if (const double place = n.tupletFrom + k * n.tupletSpan / n.tuplet; std::abs (place - beat) < std::abs (best - beat))
                        best = place;
        return std::max (0.0, best);
    }
    double TabView::xToBeat (float x) const    { return (x - kTabLeft) / pxPerBeat; }

    int TabView::noteAt (juce::Point<float> p) const
    {
        const auto& notes = proc.phrase.notes;
        const float rowH = (getHeight() - kTabTop) / (float) proc.instrument.numStrings();

        for (int i = (int) notes.size() - 1; i >= 0; --i)
        {
            const auto& n = notes[(size_t) i];
            const float x = beatToX (n.start);
            const float y = kTabTop + rowH * n.string;
            const float w = std::max (22.0f, (float) n.length * pxPerBeat);
            if (juce::Rectangle<float> (x, y, w, rowH).contains (p))
                return i;
        }
        return -1;
    }

    void TabView::paint (juce::Graphics& g)
    {
        g.fillAll (theme::panel);

        const int strings = proc.instrument.numStrings();
        const float rowH = (getHeight() - kTabTop) / (float) strings;
        const double length = proc.phrase.lengthBeats;
        const auto clip = g.getClipBounds();
        const double fromBeat = std::max (0.0, xToBeat ((float) clip.getX()) - 4.0);
        const double toBeat = std::min (length, xToBeat ((float) clip.getRight()) + 4.0);

        // Loop section: shaded, with a gold strip in the ruler
        const double ls = proc.loopStart.load(), le = proc.loopEnd.load();
        if (le > ls + 1e-6)
        {
            g.setColour (theme::accent.withAlpha (0.07f));
            g.fillRect (beatToX (ls), kTabTop, beatToX (le) - beatToX (ls), (float) getHeight() - kTabTop);
            g.setColour (theme::accent.withAlpha (0.45f));
            g.fillRect (beatToX (ls), 0.0f, beatToX (le) - beatToX (ls), kRulerH);
        }

        // Grid: by the zoom (finer lines as you zoom in); bar lines by the time signature
        const double barLen = proc.phrase.barBeats();
        const double step = lineStep();
        const int labelEvery = std::max (1, (int) std::ceil (44.0 / (barLen * pxPerBeat)));
        auto onGrid = [] (double b, double unit) { return std::abs (b / unit - std::round (b / unit)) < 1e-6; };
        for (double b = std::floor (fromBeat / step) * step; b <= toBeat + 1e-9; b += step)
        {
            const bool bar = onGrid (b, barLen);
            const bool beat = onGrid (b, 1.0);
            g.setColour (bar ? theme::textDim.withAlpha (0.7f) : theme::textDim.withAlpha (beat ? 0.25f : 0.1f));
            g.drawVerticalLine ((int) beatToX (b), kTabTop, (float) getHeight());

            const int barNo = (int) std::lround (b / barLen);
            if (bar && b < length && barNo % labelEvery == 0)
            {
                g.setColour (theme::textDim);
                g.setFont (juce::FontOptions (11.0f));
                g.drawText ((labelEvery == 1 ? "Bar " : "") + juce::String (barNo + 1),
                            juce::Rectangle<float> (beatToX (b) + 3, 0, 60, kRulerH), juce::Justification::centredLeft);
            }
        }

        // Keys set for the sheet music: "Key: G" (or "Key: auto") at the bar where each part starts
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.setColour (theme::accent);
        for (const auto& k : proc.phrase.keys)
        {
            const double b = k.bar * barLen;
            if (b < fromBeat - barLen || b > toBeat) continue;
            g.drawText ("Key: " + juce::String (keyChoiceName (k)), juce::Rectangle<float> (beatToX (b) + 48, 0, 110, kRulerH),
                        juce::Justification::centredLeft);
        }

        // Chord names (chord timeline)
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        for (const auto& c : chords)
        {
            if (c.end < fromBeat || c.start > toBeat) continue;
            const float x0 = beatToX (c.start), x1 = beatToX (c.end);
            g.setColour (theme::accent.withAlpha (0.18f));
            g.fillRoundedRectangle (x0 + 1.0f, kRulerH + 1.0f, std::max (2.0f, x1 - x0 - 2.0f), kTabTop - kRulerH - 3.0f, 3.0f);
            g.setColour (theme::accent);
            g.drawText (juce::String (c.name), juce::Rectangle<float> (x0 + 4.0f, kRulerH, std::max (20.0f, x1 - x0 - 4.0f), kTabTop - kRulerH - 1.0f),
                        juce::Justification::centredLeft, true);
        }

        // String lines
        for (int s = 0; s < strings; ++s)
        {
            g.setColour (theme::stringCol.withAlpha (0.35f));
            g.drawHorizontalLine ((int) (kTabTop + rowH * (s + 0.5f)), beatToX (0), beatToX (length));
        }

        // Notes (zoomed far out: bars only, no text)
        const bool showText = pxPerBeat >= 14.0f;
        const auto& notes = proc.phrase.notes;
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& n = notes[(size_t) i];
            if (n.string >= strings || n.start + n.length < fromBeat || n.start > toBeat) continue;

            const float x = beatToX (n.start);
            const float y = kTabTop + rowH * n.string;
            const float w = (float) n.length * pxPerBeat;
            const bool marked = i == selected || isSelected (i);

            g.setColour ((marked ? theme::accent : theme::chordTone).withAlpha (marked ? 0.45f : 0.25f));
            g.fillRoundedRectangle (x, y + rowH * 0.3f, std::max (3.0f, w - 2.0f), rowH * 0.4f, 3.0f);
            // Tremolo picking: a small slash on the bar for every pick.
            if (n.tremolo > 0 && pxPerBeat / (float) n.tremolo >= 3.0f)
            {
                g.setColour ((marked ? theme::accent : theme::text).withAlpha (0.7f));
                for (double t = 0.0; t < n.length - 1.0e-9; t += 1.0 / n.tremolo)
                {
                    const float tx = x + (float) t * pxPerBeat + 2.0f;
                    g.drawLine (tx - 1.5f, y + rowH * 0.68f, tx + 1.5f, y + rowH * 0.32f, 1.2f);
                }
            }
            if (! showText) continue;

            const auto text = juce::String (noteTabText (n, slideTargetFollows (proc.phrase, n)));
            const juce::FontOptions font (juce::jmin (14.0f, rowH * 0.8f), juce::Font::bold);
            const float tw = juce::GlyphArrangement::getStringWidth (font, text) + 6.0f;

            g.setColour (theme::panel);
            g.fillRect (x, y + 2, tw, rowH - 4);
            g.setColour (marked ? theme::accent : theme::text);
            g.setFont (font);
            g.drawText (text, juce::Rectangle<float> (x, y, tw, rowH), juce::Justification::centred, false);

            // Pick stroke, small, right after the fret: an open box (down) or a V (up), like the sheet music.
            if (n.pick == 1 || n.pick == 2)
            {
                const float s = juce::jmin (8.0f, rowH * 0.45f);
                const float px = x + tw + 1.0f, py = y + (rowH - s) * 0.5f;
                juce::Path mark;
                if (n.pick == 1)
                {
                    mark.startNewSubPath (px, py + s);
                    mark.lineTo (px, py);
                    mark.lineTo (px + s, py);
                    mark.lineTo (px + s, py + s);
                }
                else
                {
                    mark.startNewSubPath (px, py);
                    mark.lineTo (px + s * 0.5f, py + s);
                    mark.lineTo (px + s, py);
                }
                g.strokePath (mark, juce::PathStrokeType (1.6f));
            }
        }

        // Box selection
        if (boxSelecting)
        {
            const auto box = juce::Rectangle<float> (boxStart, boxEnd);
            g.setColour (theme::accent.withAlpha (0.12f));
            g.fillRect (box);
            g.setColour (theme::accent);
            g.drawRect (box, 1.0f);
        }

        // Cursor and playhead; the cursor's string (a typed fret number goes there) as a small box on its row
        g.setColour (theme::accent);
        g.fillRect (beatToX (cursor) - 1.0f, 0.0f, 2.0f, (float) getHeight());
        if (cursorString >= 0 && cursorString < strings)
            g.drawRoundedRectangle (beatToX (cursor) - 1.0f, kTabTop + rowH * cursorString + 2.0f, 16.0f, rowH - 4.0f, 3.0f, 1.5f);

        const double play = proc.playheadBeat.load();
        if (play >= 0)
        {
            g.setColour (theme::sounding);
            g.fillRect (beatToX (play) - 1.0f, 0.0f, 2.0f, (float) getHeight());
        }
    }

    void TabView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        dragged = false;

        // The ruler (bar numbers): drag to mark a section to loop.
        if (e.position.y < kRulerH && ! e.mods.isPopupMenu())
        {
            loopDragging = true;
            loopAnchor = snap (xToBeat (e.position.x));
            return;
        }

        const int hit = noteAt (e.position);
        if (e.mods.isPopupMenu())
        {
            // Right button: a drag moves the view left / right; a click (no drag) on a note deletes it (on release).
            panning = true;
            panHit = hit;
            panStartScreenX = e.getScreenX();
            if (onPan) onPan (0, true);
            return;
        }

        if (hit >= 0)
        {
            if (e.mods.isCommandDown() || e.mods.isCtrlDown())
            {
                // Ctrl + click: add to / take out of the selection
                if (isSelected (hit)) selection.erase (std::remove (selection.begin(), selection.end(), hit), selection.end());
                else                  selection.push_back (hit);
                selected = isSelected (hit) ? hit : (selection.empty() ? -1 : selection.back());
            }
            else if (isSelected (hit) && selection.size() > 1)
            {
                // A note of a selection (box drag, Ctrl + A): dragging moves the whole selection; a click selects only it.
                selected = hit;
                moveDragging = true;
                moveHit = hit;
                pressPoint = e.position;
                moveFirst = 1.0e9;   // the earliest selected note: it lands on the grid lines
                for (int i : selection)
                    if (i >= 0 && i < (int) proc.phrase.notes.size()) moveFirst = std::min (moveFirst, proc.phrase.notes[(size_t) i].start);
                if (onMoveDrag) onMoveDrag (0.0, 0, 0);
            }
            else
            {
                // A plain click selects just this note (also inside a box selection); dragging it changes its length.
                selection = { hit };
                selected = hit;
                lengthDragging = true;
                lengthSteps = 0;
                lengthChanged = false;
                pressPoint = e.position;
                // By the grid lines you see (finer when zoomed in); a tuplet note by its own unit, so it stays on its places.
                const auto& n = proc.phrase.notes[(size_t) hit];
                lengthTuplet = n.tuplet >= 2 && n.tupletSpan > 0.0;
                lengthStep = lengthTuplet ? n.tupletSpan / n.tuplet : lineStep();
                lengthFromEnd = n.start + n.length;
                lengthString = n.string;
                lengthStart = n.start;
            }
            if (onSelect) onSelect (selected);
            if (onSelectionChanged) onSelectionChanged();
        }
        else
        {
            // Empty place: a click moves the cursor, a drag selects with a box.
            boxStart = boxEnd = e.position;
            boxSelecting = true;
        }
        repaint();
    }

    void TabView::mouseDrag (const juce::MouseEvent& e)
    {
        if (e.getDistanceFromDragStart() > 3) dragged = true;
        if (panning)
        {
            // Screen position: this view itself moves while the view scrolls.
            if (dragged && onPan)
            {
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
                onPan (e.getScreenX() - panStartScreenX, false);
            }
            return;
        }
        if (loopDragging)
        {
            if (! dragged) return;
            const double at = snap (xToBeat (e.position.x));
            proc.loopStart = std::min (loopAnchor, at);
            proc.loopEnd = std::max (std::min (loopAnchor, at) + lineStep(), std::max (loopAnchor, at));
            if (onLoopChanged) onLoopChanged();
            repaint();
        }
        else if (boxSelecting)
        {
            boxEnd = e.position;
            repaint();
        }
        else if (lengthDragging && dragged && onLengthDrag)
        {
            // Right or up = longer, left or down = shorter: the end follows the mouse across (in units), or one unit per 6 px up/down.
            const float stepPx = std::max (2.0f, (float) lengthStep * pxPerBeat);
            const int steps = (int) std::lround ((e.position.x - pressPoint.x) / stepPx - (e.position.y - pressPoint.y) / 6.0f);
            const auto pressed = std::find_if (proc.phrase.notes.begin(), proc.phrase.notes.end(), [this] (const NoteEvent& m)
                                               { return m.string == lengthString && std::abs (m.start - lengthStart) < 1.0e-9; });
            if (steps != lengthSteps && pressed != proc.phrase.notes.end())
            {
                // The end jumps from grid line to grid line (a 16th with 8th lines: 1/16 -> 1/8 -> 1/4), from where it
                // was at the press; a tuplet note by its own unit. Measured from the note's real end, so a clamp (the
                // next note, the shortest length) never pushes it off the lines.
                double target = lengthFromEnd;
                if (lengthTuplet) target += steps * lengthStep;
                else for (int k = 0; k < std::abs (steps); ++k) target = lineNext (target, steps > 0 ? 1 : -1);
                if (const double delta = target - (pressed->start + pressed->length); std::abs (delta) > 1.0e-9)
                {
                    onLengthDrag (delta, ! lengthChanged);
                    lengthChanged = true;
                }
                lengthSteps = steps;
            }
        }
        else if (moveDragging && dragged && onMoveDrag)
        {
            // Across = grid steps in time (by the zoom), up / down = to other strings (same frets).
            const float rowH = (getHeight() - kTabTop) / (float) proc.instrument.numStrings();
            const double beats = snap (moveFirst + (e.position.x - pressPoint.x) / pxPerBeat) - moveFirst;
            onMoveDrag (beats, (int) std::lround ((e.position.y - pressPoint.y) / rowH), 1);
        }
    }

    void TabView::mouseUp (const juce::MouseEvent& e)
    {
        lengthDragging = false;
        if (moveDragging)
        {
            moveDragging = false;
            if (dragged)
            {
                if (onMoveDrag) onMoveDrag (0.0, 0, 2);
            }
            else if (moveHit >= 0 && moveHit < (int) proc.phrase.notes.size())
            {
                selection = { moveHit };
                selected = moveHit;
                if (onSelect) onSelect (selected);
                if (onSelectionChanged) onSelectionChanged();
            }
            repaint();
            return;
        }
        if (panning)
        {
            panning = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (! dragged && panHit >= 0 && onDelete) onDelete (panHit);
            return;
        }
        if (loopDragging)
        {
            loopDragging = false;
            if (! dragged)
            {
                // A click on the ruler (no drag) ends the loop.
                proc.loopStart = 0.0;
                proc.loopEnd = 0.0;
                if (onLoopChanged) onLoopChanged();
            }
            repaint();
            return;
        }
        if (! boxSelecting) return;
        boxSelecting = false;

        if (! dragged)
        {
            selection.clear();
            selected = -1;
            if (onSelect) onSelect (-1);
            if (onSelectionChanged) onSelectionChanged();
            // Alt + click: exactly there, no snapping.
            const double at = xToBeat (e.position.x);
            cursor = juce::jlimit (0.0, std::max (0.0, proc.phrase.lengthBeats - 1.0 / 64.0), e.mods.isAltDown() ? at : snap (at));
            // The string row clicked: a fret number typed now is written there.
            const float rowH = (getHeight() - kTabTop) / (float) proc.instrument.numStrings();
            cursorString = e.position.y >= kTabTop ? juce::jlimit (0, proc.instrument.numStrings() - 1, (int) ((e.position.y - kTabTop) / rowH)) : -1;
            if (onCursorMoved) onCursorMoved();
            repaint();
            return;
        }

        // Every note touched by the box
        const auto box = juce::Rectangle<float> (boxStart, boxEnd);
        const float rowH = (getHeight() - kTabTop) / (float) proc.instrument.numStrings();
        if (! (e.mods.isCommandDown() || e.mods.isCtrlDown())) selection.clear();
        for (int i = 0; i < (int) proc.phrase.notes.size(); ++i)
        {
            const auto& n = proc.phrase.notes[(size_t) i];
            const juce::Rectangle<float> r (beatToX (n.start), kTabTop + rowH * n.string, std::max (8.0f, (float) n.length * pxPerBeat), rowH);
            if (r.intersects (box) && ! isSelected (i)) selection.push_back (i);
        }
        selected = selection.empty() ? -1 : selection.front();
        if (onSelect) onSelect (selected);
        if (onSelectionChanged) onSelectionChanged();
        repaint();
    }

    void TabView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        // Ctrl + wheel = zoom; otherwise let the viewport scroll.
        if ((e.mods.isCommandDown() || e.mods.isCtrlDown()) && onZoom)
            onZoom (w.deltaY > 0 ? 1.25f : 0.8f, std::max (0.0, xToBeat (e.position.x)), e.position.x);
        else
            Component::mouseWheelMove (e, w);
    }

    juce::String TabView::getTooltip()
    {
        const auto mouse = getMouseXYRelative().toFloat();
        if (mouse.y >= kRulerH && mouse.y < kTabTop)
        {
            const double beat = xToBeat (mouse.x);
            for (const auto& c : chords)
                if (beat >= c.start && beat < c.end)
                    return "Chord: " + juce::String (c.name) + "\n" + juce::String (c.meaning)
                         + "\n\nThe chord names are found from the notes (strummed chords, and arpeggios over 3+ strings). "
                           "'To Reharm Lab' sends them there, to try other chords.";
            return "Chords\nThe chords of the phrase, found from its notes. Single-note melodies have no chord name.";
        }
        if (mouse.y < kRulerH)
            return "Ruler\nDrag here to mark a section (gold). With 'Loop section' on, Play repeats only that section, "
                   "so you can practise one part again and again. Click the ruler once to end the loop.";

        const int hit = noteAt (mouse);
        if (hit >= 0)
        {
            const auto& n = proc.phrase.notes[(size_t) hit];
            return "Note: string " + juce::String (n.string + 1) + ", fret " + juce::String (n.fret)
                 + " (" + juce::String (midiNoteName (soundingNote (n, proc.instrument))) + ")\n"
                 + "Starts at beat " + juce::String (n.start + 1.0, 2) + ", length " + juce::String (n.length, 2) + " beats\n"
                 + "Technique: " + juce::String (techniqueName (n.technique)) + "   Velocity: " + juce::String (n.velocity)
                 + (n.pick == 1 ? "   Pick: down stroke" : n.pick == 2 ? "   Pick: up stroke" : "")
                 + (n.tremolo > 0 ? "   Tremolo picking: " + juce::String (n.tremolo) + " picks a beat" : juce::String()) + "\n"
                 + "Click to select just this note: the controls above show its settings, so you can change them, and the "
                   "notes you write next use them too. Press and drag right or up = longer, left or down = shorter (by the "
                   "grid lines you see: zoom in for finer steps, down to a 64th; a tuplet note by one of its tuplet notes). When it is part of a selection (box drag, Ctrl + A), press and drag moves the whole "
                   "selection: across = in time (by the grid lines you see), up / down = to other strings (same fret numbers); the notes it "
                   "lands on are cut or removed, one Ctrl + Z takes it all back. Ctrl + click adds it to the selection. "
                   "Right-click to delete it (right-click and drag moves the view instead).";
        }

        return "Phrase (tab view)\n"
               "Each row is a string, highest string on top, exactly like guitar tab. Time goes to the right.\n"
               "Yellow line = write cursor (new notes go here). Green line = playback position. Gold = loop section.\n"
               "Click an empty place to move the cursor: it snaps to the grid lines you see (zoom in for finer ones, down to "
               "1/64; written tuplets have their own places); Alt + click = exactly there, no snapping. "
               "Click a note to select and edit it; Ctrl + click to select more; "
               "drag on an empty place to select every note in a box. Right-click a note to delete it.\n"
               "Right-click and drag: moves the view left and right. Ctrl + mouse wheel: zoom (mouse in the left half: the "
               "left edge stays; in the right half: the right edge stays).\n"
               "Keys: Delete = delete, Ctrl+C / Ctrl+X / Ctrl+V = copy / cut / paste (at the cursor), Ctrl+A = select all, "
               "Left / Right = move to the next grid line you see (Shift: 64ths, Alt: 16ths), Ctrl + Left / Right = shorter / "
               "longer to the next grid line (zoom in for finer steps), Up / Down = one half step higher / lower, "
               "Shift + Up / Down = same pitch on the next string, Ctrl+Z = undo. Ctrl + mouse wheel = zoom.\n"
               "Type a fret number with notes selected (click, box, Ctrl + A): they all go to that fret on their own string (two "
               "digits typed quickly = frets 10 to 24). With nothing selected: click an empty place on a string's row (a small box "
               "marks it), then type a fret number: a note is written there and the cursor moves on one Step (also with Write mode off).\n"
               "Symbols: h = hammer-on, p = pull-off, t = tap, PM = palm mute, x = dead note, <12> = natural harmonic, "
               "PH = pinch harmonic, b2 = bend 2 semitones, pb = pre-bend, r = release, / and \\ = slides, ~ = vibrato.";
    }

    // =======================================================================
    // DragMidiArea
    // =======================================================================
    void DragMidiArea::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (theme::panelLight);
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (theme::accent);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("Drag MIDI to DAW", r, juce::Justification::centred);
    }

    void DragMidiArea::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragging || e.getDistanceFromDragStart() < 6 || ! makeFile)
            return;

        dragging = true;
        const auto file = makeFile();
        if (file.existsAsFile())
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
    }

    // =======================================================================
    // PhrasePanel
    // =======================================================================
    PhrasePanel::PhrasePanel (GuitarLabProcessor& p, FretboardComponent& b)
        : proc (p), board (b), tab (p)
    {
        auto label = [this] (juce::Label& l, const juce::String& text, const juce::String& tip)
        {
            l.setText (text, juce::dontSendNotification);
            l.setTooltip (tip);
            l.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (l);
        };

        auto slider = [this] (juce::Slider& s, double lo, double hi, double step, double value, const juce::String& suffix, const juce::String& tip)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
            s.setRange (lo, hi, step);
            s.setValue (value, juce::dontSendNotification);
            s.setTextValueSuffix (suffix);
            s.setTooltip (tip);
            s.onValueChange = [this] { applyControlsToSelected(); };
            addAndMakeVisible (s);
        };

        // --- Write mode ---
        writeToggle.setTooltip ("Write mode\n"
            "Off: clicking the fretboard only plays the note (and sends it to MIDI out right away).\n"
            "On: each click ALSO writes the note into the phrase at the yellow cursor, using the technique and vibrato "
            "settings below (Bend up / down, Slide up / down: press them before the next note). Notes you play on the real guitar are written the same way (while this tab is "
            "open and Record guitar is off). Meanwhile Poly tracking listens like Mono: the notes come one at a time, "
            "and Mono does not take a note's overtones for extra notes. It goes back to Poly by itself.\n"
            "A click always writes one note and moves the cursor on one Step.\n"
            "Press and DRAG on the neck: up = a bend (the neck shows how much: 1/2, full, 1 1/2...; drag back toward the start "
            "for a release); down = the pitch goes down (written as a pre-bend released: fretted lower, starting at the "
            "pitch you clicked); sideways to another fret = a slide to that fret. It is written when you let go.\n"
            "Shift + click only collects notes (blue rings); Add chord then writes them all at once and moves the cursor one Step.\n"
            "Guitar: melody / chord (next to Add chord) chooses whether the cursor moves on after each note from the real guitar.\n"
            "Backspace or Delete: with notes you selected in the tab view (click, box drag, Ctrl + A), deletes them. Otherwise "
            "removes the notes in the step before the cursor (all strings), shortens notes that ring "
            "into it (taking back a bend written there) and moves the cursor back one Step.\n"
            "Replace and insert: click a written note in the tab view, then play: your note replaces it (same spot and "
            "length). The notes you play after it are inserted: everything after them, on all strings, moves to the right "
            "(Enter inserts a rest). Click an empty place in the tab view to stop inserting.");
        writeToggle.onClick = [this] { insertMode = false; };
        addAndMakeVisible (writeToggle);

        directionBox.addItem ("Guitar: melody", 1);
        directionBox.addItem ("Guitar: chord", 2);
        directionBox.setSelectedId (1, juce::dontSendNotification);
        directionBox.setTooltip ("Guitar notes (Write mode)\n"
            "For notes you play on the REAL guitar. Fretboard clicks always move the cursor (use Shift + click and "
            "Add chord for a chord there).\n"
            "Melody: each guitar note is written at the cursor, then the cursor moves on one Step.\n"
            "Chord: the guitar notes stay on the cursor's beat and stack into one chord, so you can play a chord one "
            "note at a time. A new note never replaces another: a note whose string is already used on that beat goes "
            "to another string with the same pitch. Press Enter or 'Next step' when the chord is complete.");
        addAndMakeVisible (directionBox);

        nextStepButton.setTooltip ("Next step (Enter)\n"
            "Moves the cursor on by one step. Use it after a chord played on the guitar with 'Guitar: chord', or to "
            "leave a rest.");
        nextStepButton.onClick = [this] { nextStep(); };
        addAndMakeVisible (nextStepButton);

        // --- Step ---
        label (stepLabel, "Step", "Step length\nHow long each written note is, and how far the cursor moves after each note "
                                  "(the next note starts where this one ends). Also the size of Longer / Shorter, < > and Backspace.\n"
                                  "1/8 = half a beat. 1/32 and 1/64 = very fast runs and trills. 1 bar = a whole bar of the time signature.\n"
                                  "Triplets, 5s, 7s ...: use the Tuplet box (it sets the length while it is on).\n"
                                  "With notes selected in the tab view (box drag, Ctrl + click, Ctrl + A): changing the Step "
                                  "changes them too, by new Step / old Step. 1/8 to 1/16 = the part plays in half the time (twice "
                                  "as fast), 1/8 to 1/4 = twice as slow; the notes after it move along. One Ctrl + Z takes it back.");
        for (auto [name, id] : { std::pair { "1/64", 8 }, { "1/32", 7 }, { "1/16", 1 }, { "1/8", 2 }, { "1/4", 4 }, { "1/2", 5 }, { "1 bar", 6 } })
            stepBox.addItem (name, id);
        stepBox.setSelectedId (2, juce::dontSendNotification);
        stepBox.setTooltip (stepLabel.getTooltip());
        stepBox.onChange = [this]
        {
            // With notes selected by hand (a box, Ctrl + click, Ctrl + A): they play new Step / old Step as long.
            auto beatsOf = [this] (int id) { id = juce::jlimit (1, 10, id); return id == 6 ? proc.phrase.barBeats() : kStepBeats[id - 1]; };
            const int before = stepIdBefore;
            stepIdBefore = stepBox.getSelectedId();
            if (before > 0 && before != stepIdBefore && selectionByHand && tab.selection.size() >= 2)
                scaleSelection (beatsOf (stepIdBefore) / beatsOf (before));
            tab.repaint();
        };
        addAndMakeVisible (stepBox);

        // --- Tuplet ---
        label (tupletLabel, "Tuplet", "Tuplet: N notes in x beats\n"
            "The notes you write next are tuplet notes: N even notes in the time of x beats of the time signature (quarters "
            "in 4/4, eighths in 6/8). Each is x / N beats long, and the cursor moves by that.\n"
            "3 in 1 beat = 8th-note triplets; 6 in 1 = 16th-note sextuplets; 3 in 2 = quarter-note triplets; 5 in 1 = "
            "quintuplets; 7 in 2 = seven 8ths in the time of four; 5 in 3 = five quarters in the time of three; 2 in 3 = "
            "a duplet.\n"
            "The group starts where you write its first note and holds N notes; write rests with Enter / Next step. It "
            "should fit in the bar. The sheet music writes it with a bracket and its number (5:3 when the ratio is not "
            "the usual one).\n"
            "None = normal notes (the Step box). Not possible: N notes that are just plain notes (4 in 1 beat = 16ths), "
            "or notes shorter than a 64th.");
        tupletBox.addItem ("None", 1);
        for (int n = 2; n <= 31; ++n) tupletBox.addItem (juce::String (n), n);
        tupletBox.setSelectedId (1, juce::dontSendNotification);
        tupletBox.setTooltip (tupletLabel.getTooltip());
        for (int x = 1; x <= 8; ++x) tupletSpanBox.addItem ("in " + juce::String (x) + (x == 1 ? " beat" : " beats"), x);
        tupletSpanBox.setSelectedId (1, juce::dontSendNotification);
        tupletSpanBox.setTooltip (tupletLabel.getTooltip());
        auto tupletChanged = [this]
        {
            const int n = tupletBox.getSelectedId(), x = tupletSpanBox.getSelectedId();
            if (n < 2)
                statusLabel.setText ("Tuplet off: notes are " + stepBox.getText() + " (the Step box).", juce::dontSendNotification);
            else if (! tupletOn())
                statusLabel.setText (juce::String (n) + " in " + juce::String (x) + " is not a tuplet that can be written (plain notes, "
                                     "shorter than a 64th, or longer than the bar). Notes use the Step box.", juce::dontSendNotification);
            else
                statusLabel.setText ("Tuplet: " + juce::String (n) + " in " + juce::String (x) + (x == 1 ? " beat" : " beats") + " = "
                                     + juce::String (n) + " notes in the time of " + juce::String (tupletNormal (n, x))
                                     + ". Each note is " + juce::String (tupletSpanBeats() / n, 3) + " beats.",
                                     juce::dontSendNotification);
        };
        tupletBox.onChange = tupletChanged;
        tupletSpanBox.onChange = tupletChanged;
        addAndMakeVisible (tupletBox);
        addAndMakeVisible (tupletSpanBox);

        // --- Bars ---
        label (barsLabel, "Length", "Phrase length\nHow many bars (of the time signature) the phrase has. The phrase loops over this length "
                                    "when it plays in the DAW. Notes past the end are not played.\n"
                                    "Up to 512 bars (about 17 minutes at 120 BPM). Recording your guitar makes it longer by itself "
                                    "when the take needs it.");
        for (int bars : { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512 })
            barsBox.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);
        barsBox.setTooltip (barsLabel.getTooltip());
        barsBox.onChange = [this]
        {
            if (loadingControls) return;
            pushUndo();
            proc.phrase.lengthBeats = barsBox.getSelectedId() * proc.phrase.barBeats();
            commit();
        };
        addAndMakeVisible (barsBox);

        // --- Time signature (the phrase) ---
        label (timeLabel, "Time", "Time signature\nThe phrase's beats per bar: 4/4, 3/4 (waltz), 6/8 (two groups of three 8ths), "
                                  "7/8 (2 + 2 + 3) ...\nIt sets the bar lines here, the metronome and count-in, 'Chord: next bar', "
                                  "and every export (sheet music, tab, MusicXML, Guitar Pro, MIDI).\n"
                                  "Notes keep their place in time; the number of bars stays the same.");
        for (int i = 0; i < (int) std::size (kTimes); ++i)
            timeBox.addItem (juce::String (kTimes[i][0]) + "/" + juce::String (kTimes[i][1]), i + 1);
        timeBox.setTooltip (timeLabel.getTooltip());
        timeBox.onChange = [this]
        {
            if (loadingControls) return;
            const int id = juce::jlimit (1, (int) std::size (kTimes), timeBox.getSelectedId());
            const int bars = (int) std::ceil (proc.phrase.lengthBeats / proc.phrase.barBeats() - 1.0e-9);
            pushUndo();
            proc.phrase.beatsPerBar = kTimes[id - 1][0];
            proc.phrase.beatUnit = kTimes[id - 1][1];
            proc.phrase.lengthBeats = juce::jlimit (1, 512, bars) * proc.phrase.barBeats();
            commit();
        };
        addAndMakeVisible (timeBox);

        // --- Key (for the sheet music, from the cursor's bar on) ---
        label (keyLabel, "Key", "Key for the sheet music\nThe key signature from the bar at the cursor on.\n"
                                "Auto (the start): guessed from the notes and chords of that part.\n"
                                "Pick a key to set it by hand, for example when the guess is wrong, or when the song changes key "
                                "in the middle: put the cursor in the first bar of the new part and pick its key. "
                                "The sheet music then shows a double bar line and the new key signature there.\n"
                                "Picking the key of the part before (or Auto at bar 1) removes the change. 'Key: ...' in the ruler "
                                "shows where each part starts.");
        keyBox.addItem ("Auto (guessed)", 1);
        keyBox.addSectionHeading ("Major");
        for (int i = 0; i < 13; ++i) keyBox.addItem (juce::String (kMajorNames[i]) + " major", 2 + i);
        keyBox.addSectionHeading ("Minor");
        for (int i = 0; i < 13; ++i) keyBox.addItem (juce::String (kMinorNames[i]) + " minor", 15 + i);
        keyBox.setTooltip (keyLabel.getTooltip());
        keyBox.onChange = [this] { setKeyAtCursor(); };
        addAndMakeVisible (keyBox);

        // --- Technique ---
        label (techniqueLabel, "Technique", "Technique\nHow the note is played. This changes the MIDI:\n"
            "Hammer-on / Pull-off: softer note that overlaps the one before (legato).\n"
            "Tap: legato, but full strength.\n"
            "Palm mute: shorter and a bit softer (plus a keyswitch/CC if set in MIDI settings).\n"
            "Dead note: very short and quiet 'chk'.\n"
            "Natural harmonic: the bell-like note of the harmonic at frets 12, 7, 19, 5, 24, 4, 9, 16, 3.\n"
            "Pinch harmonic: the fretted note plus an octave and a fifth (the 'squeal').\n"
            "Shortcut in Write mode: hold A while clicking the neck = hammer-on, hold D = pull-off (just for those notes).");
        for (int t = 0; t < (int) Technique::NumTechniques; ++t)
            techniqueBox.addItem (juce::String (techniqueName ((Technique) t)), t + 1);
        techniqueBox.setSelectedId (1, juce::dontSendNotification);
        techniqueBox.setTooltip (techniqueLabel.getTooltip());
        techniqueBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (techniqueBox);

        // --- Pick stroke (shown in the sheet music) ---
        label (pickLabel, "Pick", "Pick stroke\nShown over the note in the sheet music (and in MusicXML):\n"
                                  "Down: the open square sign. Up: the V sign.\n"
                                  "None (the start): no sign. Mark only the notes where the stroke matters, like a strumming "
                                  "pattern or alternate picking that is not obvious. It does not change the sound.");
        pickBox.addItem ("None", 1);
        pickBox.addItem ("Down", 2);
        pickBox.addItem ("Up", 3);
        pickBox.setSelectedId (1, juce::dontSendNotification);
        pickBox.setTooltip (pickLabel.getTooltip());
        pickBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (pickBox);

        // --- Velocity ---
        label (velLabel, "Velocity", "Velocity\nHow hard the note is picked: 1 = softest, 127 = hardest.\n"
                                     "In a chord, each later string is slightly softer, like a real strum.");
        slider (velocity, 1, 127, 1, 100, "", velLabel.getTooltip());

        // --- Bend and slide: buttons for the next note you write ---
        const juce::String bendTip ("\nFor the NEXT fret you click (or play on the guitar) in Write mode. The fret is the pitch "
            "you want to hear:\n"
            "  - Bend up after a note on the same string (e.g. you wrote 7), click a higher fret up to 4 above it (9 = a whole "
            "step): the 7 bends up to that pitch. No new note is written: the 7 rings one Step longer, the cursor moves on.\n"
            "  - Bend down after a bent note: click a lower pitch (e.g. 7 again): it comes back down (release). It cannot go "
            "below its own fret.\n"
            "  - no note before it that can do this: the clicked note bends on its own. Bend up + 9 = a 7 bent up into the 9; "
            "Bend down + 7 = the 7 starts bent a whole step and comes down.\n"
            "Press again for a slower bend: fast, medium, slow, slowest. A 5th press turns it off.\n"
            "Keys in Write mode: B = Bend up, Shift + B = Bend down. With Write mode off: removes the bend of the selected note.\n"
            "Bends are pitch bend on the string's own channel (up to 2 steps), so other strings stay in tune.");
        bendUpButton.setTooltip ("Bend up" + bendTip);
        bendUpButton.onClick = [this] { armBend (1); };
        addAndMakeVisible (bendUpButton);
        bendDownButton.setTooltip ("Bend down" + bendTip);
        bendDownButton.onClick = [this] { armBend (-1); };
        addAndMakeVisible (bendDownButton);
        bendQuarterButton.setTooltip ("Bend 1/4 (key Q)\n"
            "The note you just wrote (or the selected one) bends a quarter step further, picked once: click = up, Shift + click "
            "(Shift + Q) = a quarter step back down. In Write mode it rings one Step longer and the cursor moves on, so you can "
            "chain moves: write 7, Bend up + 9 (a whole step), Bend down + 8 (back to a half step), Bend 1/4 (a quarter "
            "more): one pick, four moves. Quarter steps are not on the neck (frets are half steps), so they are here.");
        bendQuarterButton.onClick = [this] { quarterBend (juce::ModifierKeys::currentModifiers.isShiftDown() ? -1 : 1); };
        addAndMakeVisible (bendQuarterButton);

        const juce::String slideTip ("\nFor the NEXT note you write (a click, or a guitar note in Write mode):\n"
            "  - a note on the same string ends right where it starts (e.g. you wrote 10): that note slides into the new one "
            "(10/12 or 12\10). Its tab shows the slide sign, the new note its fret.\n"
            "  - no note just before it on that string: the new note slides in from nowhere, from 3 frets away.\n"
            "  - press Enter / Next step instead of a note: the note ending at the cursor slides out.\n"
            "Press again for a slower slide: fast, medium, slow, slowest (the glide takes more of the note). "
            "A 5th press turns it off. Keys in Write mode: / and \.\n"
            "With Write mode off: changes the slide INTO the selected note (each press slower, the 5th removes it).");
        slideUpButton.setTooltip ("Slide up" + slideTip);
        slideUpButton.onClick = [this] { armSlide (1); };
        addAndMakeVisible (slideUpButton);
        slideDownButton.setTooltip ("Slide down" + slideTip);
        slideDownButton.onClick = [this] { armSlide (-1); };
        addAndMakeVisible (slideDownButton);

        slidePickToggle.setTooltip ("Re-pick\n"
            "Slides: off (the usual way) = a slide rings on into its target note, picked only once (a legato slide; slide "
            "line with a slur). On = the target note is picked again when the slide arrives (a 'shift slide': the line "
            "without a slur). For the slides you write from now on (buttons, / and \\ keys, dragging sideways on the neck), "
            "and a slide you change with Write mode off.\n"
            "Bend up / Bend down buttons: off = the note before bends and rings on (one pick). On = bend, then pick the "
            "string again while it is still bent: Bend up + a higher fret = the note bends up, and a new note is picked at "
            "that pitch and held; Bend down + a lower fret = a new note is picked at the bent pitch and comes down.\n"
            "Dragging up on the neck and back down: on = bend, pick again while bent, release (two notes).\n"
            "Switching it with a slide selected (the sliding note or its target) changes that slide too.");
        slidePickToggle.onClick = [this]
        {
            // The selected slide (the sliding note, or the note a slide goes into) takes the new setting.
            if (tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size()) return;
            auto& sel = proc.phrase.notes[(size_t) tab.selected];
            NoteEvent* slide = sel.slide == SlideType::SlideTo ? &sel : noteEndingAt (sel.string, sel.start);
            if (slide == nullptr || slide->slide != SlideType::SlideTo) return;
            pushUndo();
            slide->slidePicked = slidePickToggle.getToggleState();
            commit();
            statusLabel.setText (slide->slidePicked ? "The slide's target note is picked again." : "The slide rings on into its target note (one pick).",
                                 juce::dontSendNotification);
        };
        addAndMakeVisible (slidePickToggle);

        // --- Vibrato ---
        vibratoToggle.setTooltip ("Vibrato\nShakes the pitch up and down while the note rings. It starts after a short delay, "
                                  "like a real player. Sent as pitch bend on the string's channel.");
        vibratoToggle.onClick = [this] { applyControlsToSelected(); };
        addAndMakeVisible (vibratoToggle);

        for (auto [name, id] : { std::pair { "Up", 1 }, { "Around", 2 }, { "Down", 3 } })
            vibShapeBox.addItem (name, id);
        vibShapeBox.setSelectedId (1, juce::dontSendNotification);
        vibShapeBox.setTooltip ("Vibrato direction\n"
            "Up (the usual one): the pitch goes from the note up and back, again and again. A guitar without a whammy bar can "
            "only push the string higher, so this is how a hand vibrato sounds.\n"
            "Around: as far above the note as below it (a whammy bar, or a violin-like vibrato).\n"
            "Down: from the note down and back (a whammy bar pushed down).");
        vibShapeBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (vibShapeBox);

        slider (vibDepth, 0.1, 3.0, 0.05, 0.5, "", "Vibrato width\nHow far the pitch moves, from its lowest to its highest point, "
            "in half steps (st). Quarter step (0.5) = a normal hand vibrato; half step (1) = wide; whole step (2) = very wide, "
            "like a bend going up and down; up to 1 1/2 steps (3). Type a number or a name (quarter, half, whole).");
        vibDepth.setTextBoxStyle (juce::Slider::TextBoxRight, false, 74, 20);
        vibDepth.textFromValueFunction = [] (double v)
        {
            for (auto [value, name] : { std::pair { 0.5, "quarter step" }, { 1.0, "half step" }, { 1.5, "3/4 step" },
                                        { 2.0, "whole step" }, { 3.0, "1 1/2 steps" } })
                if (std::abs (v - value) < 1.0e-6) return juce::String (name);
            return juce::String (v, 2) + " st";
        };
        vibDepth.valueFromTextFunction = [] (const juce::String& t)
        {
            const auto s = t.toLowerCase();
            if (s.contains ("quarter")) return 0.5;
            if (s.contains ("3/4")) return 1.5;
            if (s.contains ("1 1/2") || s.contains ("1.5 step")) return 3.0;
            if (s.contains ("half")) return 1.0;
            if (s.contains ("whole")) return 2.0;
            return s.getDoubleValue();
        };
        vibDepth.updateText();

        slider (vibRate, 1.0, 12.0, 0.1, 5.5, " Hz", "Vibrato speed\nShakes per second (Hz). 5-6 Hz is normal; 3-4 Hz = slow and "
            "wide (blues), 7-9 Hz = fast and nervous, up to 12 Hz. Greyed out when the box next to it plays the vibrato in "
            "time with the tempo. It always ends on the note's own pitch: the speed moves a tiny bit so whole waves fit the note.");
        for (int i = 0; i < (int) std::size (kVibSyncNames); ++i) vibSyncBox.addItem (kVibSyncNames[i], i + 1);
        vibSyncBox.setSelectedId (1, juce::dontSendNotification);
        vibSyncBox.setTooltip ("Vibrato speed: free or in time\n"
            "Hz = the speed slider (shakes per second, the same at any tempo).\n"
            "1/4 .. 1/32 = in time with the tempo: one shake per quarter, 8th, 8th triplet, 16th, 16th triplet or 32nd note. "
            "At 120 BPM, 1/8 = 4 shakes a second, 1/16 = 8.");
        vibSyncBox.onChange = [this]
        {
            vibRate.setEnabled (vibSyncBox.getSelectedId() <= 1);
            applyControlsToSelected();
        };
        addAndMakeVisible (vibSyncBox);

        label (tremoloLabel, "Tremolo", "Tremolo picking\n"
            "The note is picked again and again, as fast as the note value you choose, for as long as it rings (down and up "
            "strokes; the up strokes a little softer). One long note instead of many short ones.\n"
            "1/8 = 2 picks a beat, 1/8T = 3, 1/16 = 4 (the common one), 1/16T = 6, 1/32 = 8, 1/64 = 16 (as fast as you can).\n"
            "Sheet music: slashes on the stem. The tab view shows a small slash for every pick.");
        for (int i = 0; i < (int) std::size (kTremoloNames); ++i) tremoloBox.addItem (kTremoloNames[i], i + 1);
        tremoloBox.setSelectedId (1, juce::dontSendNotification);
        tremoloBox.setTooltip (tremoloLabel.getTooltip());
        tremoloBox.onChange = [this] { applyControlsToSelected(); };
        addAndMakeVisible (tremoloBox);

        letRingToggle.setTooltip ("Let ring\nThe note keeps sounding until the next note on the same string, "
                                  "no matter how long it is written. Good for arpeggios and open chords.");
        letRingToggle.onClick = [this] { applyControlsToSelected(); };
        addAndMakeVisible (letRingToggle);

        // --- Chord / strum ---
        strumDownToggle.setToggleState (true, juce::dontSendNotification);
        strumDownToggle.setTooltip ("Strum direction\nOn = down strum (low string first). Off = up strum (high string first).");
        addAndMakeVisible (strumDownToggle);

        label (strumLabel, "Strum", "Strum time\nHow long the pick takes to cross all the strings, in milliseconds.\n"
                                    "0 = all notes at once (like a piano). 10-30 ms = normal strum. 80+ ms = slow, harp-like rake.");
        slider (strumMs, 0, 200, 1, 18, " ms", strumLabel.getTooltip());

        chordButton.setTooltip ("Add chord\nWrites the notes you collected with Shift + click (blue rings) at the cursor, all at once "
                                "(one note or many), one Step long. Then the cursor moves on one Step, like a normal click.\n"
                                "Uses the strum direction, strum time, velocity and technique settings.\n"
                                "Tip: in the Reharm Lab tab you can send a whole voiced progression to the phrase at once.");
        chordButton.onClick = [this] { addChordFromBuilder (true); };
        addAndMakeVisible (chordButton);

        deleteButton.setTooltip ("Delete\nRemoves the selected notes (also: the Delete key, or right-click a note in the tab view).\n"
                                 "In Write mode, when nothing is selected by hand (the note just written does not count), the Delete and "
                                 "Backspace keys work like Backspace in text: they remove every note in the step before the "
                                 "cursor (all strings) and move the cursor back one Step.");
        deleteButton.onClick = [this] { deleteSelection(); };
        addAndMakeVisible (deleteButton);

        undoButton.setTooltip ("Undo\nGoes back one change in the phrase (up to 100 steps).");
        undoButton.onClick = [this] { undo(); };
        addAndMakeVisible (undoButton);

        clearButton.setTooltip ("Clear phrase\nRemoves every note. You can get them back with Undo.");
        clearButton.onClick = [this] { pushUndo(); proc.phrase.clear(); tab.selected = -1; tab.cursor = 0; commit(); };
        addAndMakeVisible (clearButton);

        theme::primary (playButton);
        playButton.setTooltip ("Play / Stop\nPlays the phrase in a loop with Guitar Lab's own clock, at the internal tempo "
                               "(set in MIDI / Sound settings).\nWhen 'Sync to host' is on, the phrase ALSO plays whenever the DAW plays.");
        playButton.onClick = [this] { proc.setInternalPlaying (! proc.isInternalPlaying(), playFromCursorToggle.getToggleState() ? tab.cursor : 0.0); };
        addAndMakeVisible (playButton);
        playFromCursorToggle.setTooltip ("Play from the cursor\nOn: Play starts at the yellow cursor. Off: from the beginning.\n"
                                         "With a loop section marked, Play stays inside it.");
        addAndMakeVisible (playFromCursorToggle);
        tapButton.setTooltip ("Tap tempo (key T)\nTap in time, at least twice: the tempo becomes the average of your last taps, "
                              "rounded to a whole number (40 to 300 BPM). A pause of 2 seconds starts a new count.\n"
                              "It sets the internal tempo (also in MIDI / Sound settings), used by Play, the metronome and "
                              "strums when the DAW does not set the tempo.");
        tapButton.onClick = [this] { tapTempo(); };
        addAndMakeVisible (tapButton);
        tempoBox.setTooltip ("Tempo (BPM)\nClick and type the tempo, then Enter: a whole number from 40 to 300. Or tap it with Tap.\n"
                             "The same internal tempo as in MIDI / Sound settings.");
        tempoBox.setEditable (true);
        tempoBox.setJustificationType (juce::Justification::centred);
        tempoBox.setColour (juce::Label::outlineColourId, theme::outline);
        tempoBox.onEditorShow = [this] { if (auto* ed = tempoBox.getCurrentTextEditor()) ed->setInputRestrictions (3, "0123456789"); };
        tempoBox.onTextChange = [this] { if (const int v = tempoBox.getText().getIntValue(); v > 0) setTempo (v); };
        addAndMakeVisible (tempoBox);

        exportButton.setTooltip ("Export\nSaves the phrase as a file:\n"
                                 "  - MIDI (.mid): every pitch bend, slide, vibrato and keyswitch, for your DAW.\n"
                                 "  - Text tab (.txt): classic e|--3--5--| tab to paste in a message, forum or notes.\n"
                                 "  - PDF tab: a printable tab page, with title, tempo, tuning, bar numbers and all symbols.\n"
                                 "  - Sheet music (PDF): standard notation like a guitar book, with the tab under it or alone. Key signature, "
                                 "rhythm written by the beat, triplets, a second voice for a held bass, bends, slides, H / P, vibrato, "
                                 "palm mute, let ring, harmonics, 8va for very high notes.\n"
                                 "  - MusicXML: opens in MuseScore, Guitar Pro, Sibelius and Finale, as notation and tab.\n"
                                 "  - Guitar Pro 3 (.gp3): opens directly in Guitar Pro (3 to 8), TuxGuitar and Songsterr. Up to 7 strings; "
                                 "GP3 has no palm mute. New: if a file does not open, use MusicXML and tell us.\n"
                                 "Tip: record your guitar, fix the tab by hand, then export.");
        exportButton.onClick = [this] { showExportMenu(); };
        addAndMakeVisible (exportButton);

        dragArea.setTooltip ("Drag MIDI to DAW\nPress here and drag onto a track in your DAW. The phrase is dropped in as a MIDI clip, "
                             "with all bends and slides.\nTip: put the clip on a track with an MPE-capable synth, or a guitar library "
                             "set to one channel per string.");
        dragArea.makeFile = [this] { return writeTempMidi(); };
        addAndMakeVisible (dragArea);

        toReharmButton.setTooltip ("To Reharm Lab\nSends the chords of the phrase (the gold names under the bar numbers) to the Reharm Lab "
                                   "as a progression, one chord per bar, and opens it - to try substitutions and other voicings.\n"
                                   "Tip: record yourself strumming a song, then press this.");
        toReharmButton.onClick = [this]
        {
            const auto text = juce::String (chordsForReharm (tab.chords));
            if (text.isEmpty()) { statusLabel.setText ("No chords found in the phrase yet.", juce::dontSendNotification); return; }
            if (onSendChords) onSendChords (text);
        };
        addAndMakeVisible (toReharmButton);

        theme::primary (recommendButton);
        recommendButton.setTooltip ("Recommend\nSuggests chords that could come next at the cursor, from the chords written before it "
                                    "(the gold names under the bar numbers), each with the reason. The key they suggest and the scales "
                                    "for soloing show below the tab.\n"
                                    "Write a chord with Shift + click and Add chord, or play it on the guitar in Write mode with 'Guitar: chord'.");
        recommendButton.onClick = [this] { ideaRound = 0; recommend(); };
        addAndMakeVisible (recommendButton);

        shuffleButton.setTooltip ("Shuffle\nDon't like these? Shows other chords that fit too. Press it again for more; "
                                  "now and then the best ones come back.\nSpice (next to it) sets how colourful they are.");

        shuffleButton.onClick = [this] { ++ideaRound; recommend(); };
        addAndMakeVisible (shuffleButton);

        spiceLabel.setText ("Spice", juce::dontSendNotification);
        spiceLabel.setTooltip (spiceTooltip());
        addAndMakeVisible (spiceLabel);
        spice.setRange (0, 100, 1);
        spice.setValue (25, juce::dontSendNotification);
        spice.setTextValueSuffix (" %");
        spice.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20);
        spice.setTooltip (spiceTooltip());
        spice.onValueChange = [this]
        {
            tonnetz.spice = spice.getValue() / 100.0;
            tonnetz.repaint();
            if (ideaRound > 0 && ! ideas.empty()) recommend();
        };
        addAndMakeVisible (spice);
        memory.remember (spice, "spice");

        prevShapeButton.setTooltip ("Other shape (back)\nThe chosen chord (click an idea first) in another fingering. The first shape "
                                    "is the one your hand reaches most easily from the chord before the cursor; the others come in "
                                    "order of how far the hand moves.\nClicking the chosen idea again also shows the next shape.");
        prevShapeButton.onClick = [this] { showShape (shapeIndex - 1); };
        addAndMakeVisible (prevShapeButton);
        nextShapeButton.setTooltip ("Other shape (next)\nThe chosen chord (click an idea first) in another fingering: the next one "
                                    "in order of how far the hand moves from the chord before the cursor.\n"
                                    "Clicking the chosen idea again does the same. Double-click (or Add chord) writes the shape shown.");
        nextShapeButton.onClick = [this] { showShape (shapeIndex + 1); };
        addAndMakeVisible (nextShapeButton);
        prevShapeButton.setEnabled (false);
        nextShapeButton.setEnabled (false);

        chordStepBox.addItem ("Chord: half bar", 5);
        chordStepBox.addItem ("Chord: next bar", 1);
        chordStepBox.addItem ("Chord: 2 bars", 3);
        chordStepBox.addItem ("Chord: 4 bars", 4);
        chordStepBox.addItem ("Chord: one step", 2);
        chordStepBox.setSelectedId (1, juce::dontSendNotification);
        chordStepBox.setTooltip ("How long a chord lasts\nFor the Recommend ideas you write (Add chord always uses one Step). The chord rings until "
                                 "then, and the cursor jumps there for the next chord.\n"
                                 "Half bar: to the next half bar (two chords a bar).\n"
                                 "Next bar: to the end of its bar (one chord a bar, the usual way to sketch a progression).\n"
                                 "2 bars / 4 bars: to the end of its bar, then 1 or 3 bars more (slow songs, long pads).\n"
                                 "One step: one Step, the cursor moves on one Step (for rhythm parts).\n"
                                 "To change a chord already written: select one of its notes, then Shorter / Longer.");
        addAndMakeVisible (chordStepBox);
        memory.remember (chordStepBox, "chordStep");

        tonnetzToggle.setToggleState (true, juce::dontSendNotification);
        tonnetzToggle.setTooltip ("Tonnetz\nShows the Tonnetz under the tab: your chords before the cursor as a path over the grid of "
                                  "chords, the ideas outlined in blue, and how smooth or spicy every move from the last chord is. "
                                  "Click a triangle to hear it, double-click to write it at the cursor.\nOff: more room for the tab.");
        tonnetzToggle.onClick = [this]
        {
            resized();
            if (onHeightChanged) onHeightChanged();
        };
        addAndMakeVisible (tonnetzToggle);
        memory.remember (tonnetzToggle, "tonnetz");

        tonnetz.onClick = [this] (const Chord& c) { ideaStrip.selected = -1; ideaStrip.repaint(); chooseChord (c); };
        tonnetz.onDoubleClick = [this] (const Chord& c) { chooseChord (c); writeChosen(); };
        addChildComponent (tonnetz);

        ideaStrip.ideaCards = true;
        ideaStrip.onClick = [this] (int i)
        {
            if (i >= 0 && i == ideaStrip.selected && ! shapes.empty()) showShape (shapeIndex + 1);   // again: the next shape
            else selectIdea (i);
        };
        ideaStrip.onDoubleClick = [this] (int i) { writeIdea (i); };
        ideaStrip.chords = ideas;
        ideaStrip.key = ideaKey;
        ideaStrip.title = ideas.empty() ? "Next chord ideas: press Recommend"
                                        : "Next chord ideas in " + juce::String (ideaKey.name()) + "  -  click to hear, double-click to write it at the cursor";
        addAndMakeVisible (ideaStrip);

        statusLabel.setColour (juce::Label::textColourId, theme::textDim);
        addAndMakeVisible (statusLabel);

        // --- Record the real guitar ---
        recordButton.setClickingTogglesState (true);
        recordButton.setColour (juce::TextButton::buttonOnColourId, theme::bad);
        recordButton.setTooltip ("Record guitar\n"
            "Writes what you play on your REAL guitar into this phrase, as tab you can edit.\n"
            "Needs guitar tracking: turn it on (and calibrate) in the Guitar -> MIDI tab first.\n"
            "Recording starts with your first note and goes to the yellow cursor. If the DAW (or Play) is running, "
            "notes keep their place in the bar instead.\n"
            "Press again to stop. The notes then appear in the tab view: hammer-ons (h), pull-offs (p), bends, slides, "
            "vibrato (~) and chords are recognised. One Undo removes the whole take.");
        recordButton.onClick = [this]
        {
            if (recordButton.getToggleState()) startRecording();
            else if (proc.isCountingIn())
            {
                // Stopped during the count-in: nothing was recorded yet.
                proc.cancelCountIn();
                recordButton.setToggleState (false, juce::dontSendNotification);
                statusLabel.setText ("Count-in stopped.", juce::dontSendNotification);
            }
            else stopRecording();
        };
        addAndMakeVisible (recordButton);

        snapLabel.setText ("Snap", juce::dontSendNotification);
        snapLabel.setJustificationType (juce::Justification::centredRight);
        snapLabel.setTooltip ("Snap recorded notes\n"
            "Moves the start and end of each recorded note to the nearest grid line.\n"
            "Off = keep your exact timing (good for feel). 1/16 or 1/8 = tidy tab that lines up with the beat.\n"
            "Bends, slides and vibrato are not changed by snapping.");
        addAndMakeVisible (snapLabel);
        for (auto [name, id] : { std::pair { "Off", 1 }, { "1/16", 2 }, { "1/8", 3 }, { "1/8T", 4 }, { "1/4", 5 } })
            snapBox.addItem (name, id);
        snapBox.setSelectedId (2, juce::dontSendNotification);
        snapBox.setTooltip (snapLabel.getTooltip());
        addAndMakeVisible (snapBox);

        // --- Practice tools ---
        loopToggle.setTooltip ("Loop section\nPlay repeats only the gold section of the tab, so you can practise one part.\n"
                               "Drag in the ruler (bar numbers above the tab) to mark the section. Turning this on with no "
                               "section marked loops the bar where the yellow cursor is. Turn it off to play everything again.\n"
                               "Works with Guitar Lab's own Play button (the DAW has its own loop).");
        loopToggle.onClick = [this]
        {
            if (loopToggle.getToggleState())
            {
                if (proc.loopEnd.load() <= proc.loopStart.load())
                {
                    const double bar = std::floor (tab.cursor / proc.phrase.barBeats()) * proc.phrase.barBeats();
                    proc.loopStart = bar;
                    proc.loopEnd = std::min (proc.phrase.lengthBeats, bar + proc.phrase.barBeats());
                }
            }
            else
            {
                proc.loopStart = 0.0;
                proc.loopEnd = 0.0;
            }
            tab.repaint();
        };
        addAndMakeVisible (loopToggle);

        metronomeToggle.setTooltip ("Metronome\nA click on every beat (higher on the first beat of each bar) while the phrase plays, "
                                    "with Guitar Lab's Play button or with the DAW. Only in Guitar Lab's audio output, never in the MIDI.");
        addAndMakeVisible (metronomeToggle);
        metronomeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.params, ParamIDs::metronome, metronomeToggle);

        countInToggle.setTooltip ("Count-in\nWhen you press Record guitar and nothing is playing: one bar of clicks (1 2 3 4) first, "
                                  "then Play and the recording start together at the bar of the yellow cursor. So your notes land "
                                  "in time with the bars. Turn on the Metronome too to keep hearing the beat.");
        countInToggle.setToggleState (true, juce::dontSendNotification);
        addAndMakeVisible (countInToggle);

        zoomLabel.setText ("Zoom", juce::dontSendNotification);
        zoomLabel.setJustificationType (juce::Justification::centredRight);
        zoomLabel.setTooltip ("Zoom\nMake the tab view wider (+) or narrower (-). Fit shows the whole phrase. Also: Ctrl + mouse wheel.");
        addAndMakeVisible (zoomLabel);
        zoomOutButton.setTooltip ("Zoom out\nSee more bars at once.");
        zoomInButton.setTooltip ("Zoom in\nWider notes, easier to read and click.");
        zoomFitButton.setTooltip ("Fit\nShow the whole phrase in the window.");
        zoomOutButton.onClick = [this] { setZoom (zoom / 1.5f); };
        zoomInButton.onClick  = [this] { setZoom (zoom * 1.5f); };
        zoomFitButton.onClick = [this] { setZoom (0.0f); };
        for (auto* zb : { &zoomOutButton, &zoomInButton, &zoomFitButton }) addAndMakeVisible (zb);

        editLabel.setText ("Selection", juce::dontSendNotification);
        editLabel.setJustificationType (juce::Justification::centredRight);
        editLabel.setTooltip ("Selected notes\nSelect notes in the tab view: click one, Ctrl + click more, or drag a box on an empty "
                              "place. Then copy, cut, paste or move them. Ctrl + A selects everything.");
        addAndMakeVisible (editLabel);
        copyButton.setTooltip ("Copy (Ctrl + C)\nRemembers the selected notes, so you can paste them somewhere else.");
        cutButton.setTooltip ("Cut (Ctrl + X)\nCopies the selected notes and removes them.");
        pasteButton.setTooltip ("Paste (Ctrl + V)\nWrites the copied notes at the yellow cursor (the first copied note lands on the cursor). "
                                "Paste again to repeat them.\n"
                                "With notes selected in the tab view (box drag, Ctrl + click, Ctrl + A): those notes go, and the paste "
                                "starts where the first of them started (one Ctrl + Z takes it all back).\n"
                                "Pasted notes replace what is there: a note on the same string that would still ring ends where the "
                                "pasted note starts, and a note that starts inside a pasted one is removed (one note per string).");
        earlierButton.setTooltip ("Move earlier (Left key)\nMoves the selected notes to the grid line before (the lines you see: zoom in for finer steps). With Shift: by 64ths; with Alt: by 16ths.\n"
                                  "The notes just before them (all strings) get shorter: they end where the selection now starts.");
        laterButton.setTooltip ("Move later (Right key)\nMoves the selected notes to the next grid line (the lines you see: zoom in for finer steps). With Shift: by 64ths; with Alt: by 16ths.");
        pitchUpButton.setTooltip ("One half step higher (Up key)\nMoves the selected notes one fret up, on the same string.\n"
                                  "Shift + Up: the same pitch on the next higher string (another fingering).");
        pitchDownButton.setTooltip ("One half step lower (Down key)\nMoves the selected notes one fret down, on the same string.\n"
                                    "Shift + Down: the same pitch on the next lower string.");
        copyButton.onClick      = [this] { copySelection(); };
        cutButton.onClick       = [this] { copySelection(); deleteSelection(); };
        pasteButton.onClick     = [this] { pasteClipboard(); };
        earlierButton.onClick   = [this] { nudgeSelection (-1, juce::ModifierKeys::currentModifiers); };
        laterButton.onClick     = [this] { nudgeSelection (1, juce::ModifierKeys::currentModifiers); };
        pitchUpButton.onClick   = [this] { transposeSelection (1); };
        pitchDownButton.onClick = [this] { transposeSelection (-1); };
        shorterButton.setTooltip ("Shorter (Ctrl + Left)\nThe selected notes end one grid line earlier (the lines you see: zoom in for finer steps; a tuplet note: one of its notes). Each note of a chord has its "
                                  "own length: drag a box over the chord to change all of it.");
        longerButton.setTooltip ("Longer (Ctrl + Right)\nThe selected notes end one grid line later (the lines you see: zoom out for bigger "
                                 "steps). Each note of a chord has its own length: drag a box over the chord to change all of it. A note that grows into the next note on its string pushes it "
                                 "and everything after it (all strings) to the right. Past the end, the "
                                 "phrase grows.");
        shorterButton.onClick   = [this] { stepLength (-1); };
        longerButton.onClick    = [this] { stepLength (1); };
        for (auto* eb : { &copyButton, &cutButton, &pasteButton, &earlierButton, &laterButton, &pitchUpButton, &pitchDownButton,
                          &shorterButton, &longerButton })
            addAndMakeVisible (eb);

        // --- Tab view ---
        tab.onKey = [this] (const juce::KeyPress& k) { return handleKey (k); };
        tab.onLengthDrag = [this] (double beats, bool first) { lengthenSelection (beats, first); };
        tab.onMoveDrag = [this] (double beats, int strings, int phase)
        {
            // One undo step for the whole drag; the notes under the moved ones change only on release.
            if (phase == 0) { moveDrag = {}; return; }
            if (phase == 2) { if (moveDrag.changed) movedNotesWin(); return; }
            if (std::abs (beats - moveDrag.beats) > 1.0e-9)
                if (const double moved = moveSelection (beats - moveDrag.beats, ! moveDrag.changed); std::abs (moved) > 1.0e-9)
                {
                    moveDrag.beats += moved;
                    moveDrag.changed = true;
                }
            while (strings > moveDrag.strings && moveSelectionString (1, ! moveDrag.changed, false))  { ++moveDrag.strings; moveDrag.changed = true; }
            while (strings < moveDrag.strings && moveSelectionString (-1, ! moveDrag.changed, false)) { --moveDrag.strings; moveDrag.changed = true; }
        };
        tab.onPan = [this] (int moved, bool press)
        {
            // Right-button drag: the tab follows the mouse (drag right = see what is further left).
            if (press) panStartX = tabViewport.getViewPositionX();
            else       tabViewport.setViewPosition (std::max (0, panStartX - moved), 0);
        };
        tab.onZoom = [this] (float f, double beat, float x)
        {
            // Zoom towards the mouse: the beat under it stays under it.
            setZoom ((autoFit ? 1.0f : zoom) * f, beat, (int) x - tabViewport.getViewPositionX());
        };
        tab.onLoopChanged = [this] { updateLoopButton(); };
        tab.onSelectionChanged = [this] { selectionByHand = true; insertMode = false; board.setMarks (marks()); };
        tab.onSelect = [this] (int i)
        {
            if (i >= 0 && i < (int) proc.phrase.notes.size())
                loadControlsFrom (proc.phrase.notes[(size_t) i]);
            board.repaint();
            if (auto* parent = getParentComponent()) parent->repaint();
        };
        tab.onDelete = [this] (int i)
        {
            if (! tab.isSelected (i)) { tab.selection = { i }; tab.selected = i; }
            deleteSelection();
        };
        tab.onCursorMoved = [this] { insertMode = false; refresh(); };
        tabViewport.setViewedComponent (&tab, false);
        tabViewport.setScrollBarsShown (false, true);
        addAndMakeVisible (tabViewport);

        memory.remember (writeToggle, "write");
        memory.remember (playFromCursorToggle, "playFromCursor");
        memory.remember (directionBox, "direction");
        memory.remember (stepBox, "step");
        memory.remember (tupletBox, "tuplet");
        memory.remember (tupletSpanBox, "tupletSpan");
        memory.remember (techniqueBox, "technique");
        memory.remember (pickBox, "pick");
        memory.remember (velocity, "velocity");
        memory.remember (vibDepth, "vibratoDepth");
        memory.remember (vibRate, "vibratoRate");
        memory.remember (vibShapeBox, "vibratoShape");
        memory.remember (vibSyncBox, "vibratoSync");
        memory.remember (tremoloBox, "tremolo");
        memory.remember (strumMs, "strumMs");
        memory.remember (vibratoToggle, "vibrato");
        memory.remember (letRingToggle, "letRing");
        memory.remember (strumDownToggle, "strumDown");
        memory.remember (slidePickToggle, "slidePick");
        memory.remember (countInToggle, "countIn");
        memory.remember (snapBox, "snap");

        // Cursor, selection, zoom and scroll position come back from the last time the window was open.
        const auto& w = proc.work;
        tab.cursor = juce::jlimit (0.0, proc.phrase.lengthBeats, w.phraseCursor);
        for (int i : w.phraseSelection)
            if (i >= 0 && i < (int) proc.phrase.notes.size()) tab.selection.push_back (i);
        tab.selected = w.phraseSelected < (int) proc.phrase.notes.size() ? w.phraseSelected : -1;
        zoom = w.phraseZoom;
        autoFit = w.phraseAutoFit;
        restoreViewX = w.phraseViewX;
        updateLoopButton();
        refresh();
    }

    void PhrasePanel::restoreUi()
    {
        memory.restoreAll();
        refresh();
    }

    PhrasePanel::~PhrasePanel()
    {
        // The host can destroy the editor mid-take. Keep the notes and the usual single Undo.
        if (recordButton.getToggleState())
        {
            proc.cancelCountIn();
            stopRecording();
        }
        if (proc.stepInputMono.exchange (false))
            proc.rebuildTracker();

        auto& w = proc.work;
        w.phraseCursor = tab.cursor;
        w.phraseSelected = tab.selected;
        w.phraseSelection = tab.selection;
        w.phraseZoom = zoom;
        w.phraseAutoFit = autoFit;
        w.phraseViewX = tabViewport.getViewPositionX();
    }

    // -----------------------------------------------------------------------
    // Recording the real guitar
    // -----------------------------------------------------------------------
    void PhrasePanel::startRecording()
    {
        if ((int) proc.params.getRawParameterValue (ParamIDs::trackMode)->load() == 0)
        {
            recordButton.setToggleState (false, juce::dontSendNotification);
            statusLabel.setText ("Turn on guitar tracking first (Guitar -> MIDI tab).", juce::dontSendNotification);
            return;
        }

        static const double snapBeats[] = { 0.0, 0.25, 0.5, 1.0 / 3.0, 1.0 };
        PhraseRecorder::Settings s;
        s.firstChannel = proc.midiSettings.firstChannel;
        s.bendRange    = proc.midiSettings.bendRange;
        s.bpm          = proc.currentBpm();
        s.snapBeats    = snapBeats[juce::jlimit (1, 5, snapBox.getSelectedId()) - 1];
        s.startAt      = tab.cursor;
        s.barBeats     = proc.phrase.barBeats();
        recorder.start (proc.instrument, s);

        // Throw away anything left from before, then start.
        while (proc.popRecordEvents (recordBuffer.data(), (int) recordBuffer.size()) > 0) {}
        recordStarted = false;
        lastRecordBeat = 0.0;
        playbackForRecording = false;

        // Count-in: only when nothing plays. One bar of clicks, then Play and the recording start at the cursor's bar.
        if (countInToggle.getToggleState() && ! proc.isInternalPlaying() && proc.playheadBeat.load() < 0)
        {
            playbackForRecording = true;
            proc.startCountIn (std::floor (tab.cursor / proc.phrase.barBeats()) * proc.phrase.barBeats(), true);
            statusLabel.setText ("Count-in: get ready...", juce::dontSendNotification);
            return;
        }
        proc.recordingGuitar = true;
        statusLabel.setText ("Recording... play your guitar. Press the red button to stop.", juce::dontSendNotification);
    }

    void PhrasePanel::drainRecording()
    {
        int n = 0;
        while ((n = proc.popRecordEvents (recordBuffer.data(), (int) recordBuffer.size())) > 0)
            for (int i = 0; i < n; ++i)
            {
                const auto& e = recordBuffer[(size_t) i];
                if (! recordStarted)
                {
                    recordStarted = true;
                    recorder.setAlignToBars (e.aligned);
                }
                recorder.add (e.beat, e.status, e.data1, e.data2);
                lastRecordBeat = std::max (lastRecordBeat, e.beat);
            }
    }

    void PhrasePanel::stopRecording()
    {
        proc.recordingGuitar = false;
        drainRecording();
        recordButton.setToggleState (false, juce::dontSendNotification);
        if (playbackForRecording)
        {
            proc.setInternalPlaying (false); // Play was started by the count-in
            playbackForRecording = false;
        }

        auto notes = recorder.finish (lastRecordBeat + 0.25); // notes still ringing end here
        if (notes.empty())
        {
            statusLabel.setText ("Nothing was recorded. Is the guitar tracked (green notes on the fretboard)?", juce::dontSendNotification);
            return;
        }

        pushUndo();

        // Chord groups from the recorder start at 0: move them after the phrase's own groups.
        int groups = 0;
        double end = 0.0;
        for (auto& n : notes)
        {
            if (n.group >= 0) { groups = std::max (groups, n.group + 1); n.group += proc.phrase.nextGroup; }
            end = std::max (end, n.start + n.length);
            proc.phrase.notes.push_back (n);
        }
        proc.phrase.nextGroup += groups;

        // Make the phrase long enough (1, 2, 4 ... 512 bars, as in the Length box).
        for (int bars : { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512 })
            if (bars * proc.phrase.barBeats() >= end || bars == 512)
            {
                proc.phrase.lengthBeats = std::max (proc.phrase.lengthBeats, bars * proc.phrase.barBeats());
                break;
            }

        tab.cursor = std::min (end, proc.phrase.lengthBeats - stepBeats());
        tab.selected = -1;
        commit();
        statusLabel.setText ("Recorded " + juce::String ((int) notes.size()) + " notes. Undo removes the whole take.",
                             juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::setTempo (int bpm)
    {
        bpm = juce::jlimit (40, 300, bpm);
        if (auto* p = proc.params.getParameter (ParamIDs::internalBpm))
            p->setValueNotifyingHost (p->convertTo0to1 ((float) bpm));
        tempoBox.setText (juce::String (bpm), juce::dontSendNotification);
    }

    void PhrasePanel::tapTempo()
    {
        // The average of the last (up to 8) taps, as a whole number of BPM; a 2 s pause starts again.
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        if (taps.size() < 2)
        {
            statusLabel.setText ("Tap tempo: keep tapping in time.", juce::dontSendNotification);
            return;
        }
        const double each = (taps.back() - taps.front()) / (double) (taps.size() - 1);
        const int bpm = juce::jlimit (40, 300, (int) std::lround (60000.0 / each));
        setTempo (bpm);
        statusLabel.setText ("Tempo " + juce::String (bpm) + " BPM (from " + juce::String ((int) taps.size()) + " taps).", juce::dontSendNotification);
    }

    void PhrasePanel::nudgeSelection (int direction, const juce::ModifierKeys& mods)
    {
        // Left / Right, < >: the first selected note goes to the next grid line (the others keep their distance to it):
        // the grid you see (by the zoom); Shift = 64ths, Alt = 16ths.
        const auto idx = selectedIndices();
        if (idx.empty()) return;
        const double step = mods.isShiftDown() ? 1.0 / 16.0 : mods.isAltDown() ? 0.25 : tab.lineStep();
        double first = 1.0e9;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        moveSelection (tab.lineNext (first, direction, step) - first);
    }

    void PhrasePanel::stepLength (int direction)
    {
        // Shorter / Longer: the note's end goes to the previous / next grid line you see (a tuplet note: one of its
        // own notes); the other selected notes change as much.
        const auto idx = selectedIndices();
        if (idx.empty())
        {
            statusLabel.setText ("Select a note first (click it; drag a box over a chord to change all its notes).", juce::dontSendNotification);
            return;
        }
        const int shownIndex = tab.selected >= 0 && std::find (idx.begin(), idx.end(), tab.selected) != idx.end() ? tab.selected : idx.front();
        const auto& n = proc.phrase.notes[(size_t) shownIndex];
        const double end = n.start + n.length;
        const double target = n.tuplet >= 2 && n.tupletSpan > 0.0 ? end + direction * n.tupletSpan / n.tuplet : tab.lineNext (end, direction);
        lengthenSelection (target - end);
    }

    double PhrasePanel::stepBeats() const
    {
        if (tupletOn()) return tupletSpanBeats() / tupletBox.getSelectedId();   // one tuplet note
        const int id = juce::jlimit (1, 10, stepBox.getSelectedId());
        return id == 6 ? proc.phrase.barBeats() : kStepBeats[id - 1];   // 1 bar: by the time signature
    }

    void PhrasePanel::pushUndo()
    {
        undoStack.push_back (phraseToText (proc.phrase));
        if (undoStack.size() > 100)
            undoStack.erase (undoStack.begin());
    }

    void PhrasePanel::undo()
    {
        if (undoStack.empty()) return;
        proc.phrase = phraseFromText (undoStack.back());
        undoStack.pop_back();
        tab.selected = -1;
        tab.selection.clear();
        insertMode = false;
        commit();
    }

    void PhrasePanel::commit()
    {
        proc.phrase.sort();
        proc.phraseChanged();
        refresh();
    }

    NoteEvent PhrasePanel::noteFromControls (FretPos pos) const
    {
        NoteEvent n;
        n.string    = pos.string;
        n.fret      = pos.fret;
        n.start     = tab.cursor;
        n.length    = stepBeats();
        n.velocity  = (int) velocity.getValue();
        n.technique = (Technique) (techniqueBox.getSelectedId() - 1);
        n.pick      = juce::jlimit (0, 2, pickBox.getSelectedId() - 1);
        // Bends and slides come from the Bend / Slide buttons (applyArmedBend / applyArmedSlide), not from here.
        n.vibrato       = vibratoToggle.getToggleState();
        n.vibratoDepth  = vibDepth.getValue();
        n.vibratoRateHz = vibRate.getValue();
        n.vibratoShape  = juce::jlimit (1, 3, vibShapeBox.getSelectedId()) - 1;
        n.vibratoPerBeat = kVibPerBeat[(size_t) juce::jlimit (1, (int) std::size (kVibPerBeat), vibSyncBox.getSelectedId()) - 1];
        n.tremolo       = kTremoloPicks[(size_t) juce::jlimit (1, (int) std::size (kTremoloPicks), tremoloBox.getSelectedId()) - 1];
        n.letRing       = letRingToggle.getToggleState();
        return n;
    }

    void PhrasePanel::loadControlsFrom (const NoteEvent& n)
    {
        loadingControls = true;
        techniqueBox.setSelectedId ((int) n.technique + 1, juce::dontSendNotification);
        pickBox.setSelectedId (n.pick + 1, juce::dontSendNotification);
        velocity.setValue (n.velocity, juce::dontSendNotification);

        vibratoToggle.setToggleState (n.vibrato, juce::dontSendNotification);
        vibDepth.setValue (n.vibratoDepth, juce::dontSendNotification);
        vibRate.setValue (n.vibratoRateHz, juce::dontSendNotification);
        vibShapeBox.setSelectedId (n.vibratoShape + 1, juce::dontSendNotification);
        int sync = 1, trem = 1;
        for (int i = 0; i < (int) std::size (kVibPerBeat); ++i) if (std::abs (kVibPerBeat[i] - n.vibratoPerBeat) < 1.0e-9) sync = i + 1;
        for (int i = 0; i < (int) std::size (kTremoloPicks); ++i) if (kTremoloPicks[i] == n.tremolo) trem = i + 1;
        vibSyncBox.setSelectedId (sync, juce::dontSendNotification);
        vibRate.setEnabled (sync == 1);
        tremoloBox.setSelectedId (trem, juce::dontSendNotification);
        letRingToggle.setToggleState (n.letRing, juce::dontSendNotification);
        loadingControls = false;
    }

    void PhrasePanel::setKeyAtCursor()
    {
        if (loadingControls) return;
        const int bar = (int) (tab.cursor / proc.phrase.barBeats() + 1.0e-9);
        const int id = keyBox.getSelectedId();
        KeyChange k;
        k.bar = bar;
        k.automatic = id <= 1;
        k.minor = id >= 15;
        k.fifths = k.automatic ? 0 : (k.minor ? id - 15 : id - 2) - 6;

        pushUndo();
        auto& keys = proc.phrase.keys;
        keys.erase (std::remove_if (keys.begin(), keys.end(), [bar] (const KeyChange& c) { return c.bar == bar; }), keys.end());
        keys.push_back (k);
        std::sort (keys.begin(), keys.end(), [] (const KeyChange& a, const KeyChange& b) { return a.bar < b.bar; });
        // A part with the same key as the part before is no change (and Auto at bar 1 is the start anyway).
        KeyChange before;
        std::vector<KeyChange> kept;
        for (const auto& c : keys)
        {
            if (! sameKey (c, before)) kept.push_back (c);
            before = c;
        }
        keys = kept;
        commit();
        statusLabel.setText ("Key from bar " + juce::String (bar + 1) + ": " + keyChoiceName (k)
                             + (k.automatic ? " (guessed from the notes of this part)." : "."), juce::dontSendNotification);
    }

    void PhrasePanel::applyControlsToSelected()
    {
        if (loadingControls || tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size())
            return;

        // The controls show the selected note: what differs from it now is what was just changed. Only that goes to
        // every selected note (each keeps its other settings; bends and slides are not in the controls).
        const auto shown = proc.phrase.notes[(size_t) tab.selected];
        const auto c = noteFromControls ({ shown.string, shown.fret });
        const bool technique = c.technique != shown.technique, pick = c.pick != shown.pick, velocity = c.velocity != shown.velocity,
                   vibrato = c.vibrato != shown.vibrato, depth = c.vibratoDepth != shown.vibratoDepth,
                   rate = c.vibratoRateHz != shown.vibratoRateHz, ring = c.letRing != shown.letRing,
                   shape = c.vibratoShape != shown.vibratoShape, sync = c.vibratoPerBeat != shown.vibratoPerBeat,
                   tremolo = c.tremolo != shown.tremolo;
        if (! (technique || pick || velocity || vibrato || depth || rate || ring || shape || sync || tremolo))
            return;

        pushUndo();
        for (int i : selectedIndices())
        {
            auto& n = proc.phrase.notes[(size_t) i];
            if (technique) n.technique = c.technique;
            if (pick)      n.pick = c.pick;
            if (velocity)  n.velocity = c.velocity;
            if (vibrato)   n.vibrato = c.vibrato;
            if (depth)     n.vibratoDepth = c.vibratoDepth;
            if (rate)      n.vibratoRateHz = c.vibratoRateHz;
            if (ring)      n.letRing = c.letRing;
            if (shape)     n.vibratoShape = c.vibratoShape;
            if (sync)      n.vibratoPerBeat = c.vibratoPerBeat;
            if (tremolo)   n.tremolo = c.tremolo;
        }
        proc.phraseChanged();
        tab.repaint();
    }

    void PhrasePanel::writeNote (FretPos pos, double at, bool stack)
    {
        const bool rewrite = at >= 0.0; // a guitar note moved to another string: put it back where it was written
        auto& notes = proc.phrase.notes;
        // One written note clicked in the tab view: this note replaces it (same spot and length); the next ones insert.
        std::optional<NoteEvent> replacing;
        if (! rewrite && writeToggle.getToggleState() && selectionByHand && tab.selection.size() == 1
            && tab.selected >= 0 && tab.selected < (int) notes.size())
        {
            replacing = notes[(size_t) tab.selected];
            tab.cursor = replacing->start;
        }

        auto n = noteFromControls (pos);
        // A or D held down: a hammer-on / pull-off, whatever the Technique box says.
        if (juce::KeyPress::isKeyCurrentlyDown ('A'))      n.technique = Technique::HammerOn;
        else if (juce::KeyPress::isKeyCurrentlyDown ('D')) n.technique = Technique::PullOff;
        if (rewrite) n.start = at;
        if (replacing) n.length = replacing->length;
        markTuplet (n, n.start);

        if (replacing)
        {
            pushUndo();
            notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const NoteEvent& m)
                         { return m.string == replacing->string && m.fret == replacing->fret && std::abs (m.start - replacing->start) < 1e-9; }),
                         notes.end());
            insertMode = true;
            roomMadeAt = replacing->start;
        }
        else if (insertMode && ! rewrite && std::abs (tab.cursor - roomMadeAt) > 1.0e-9)
        {
            pushUndo();
            makeRoom (tab.cursor, stepBeats());
            roomMadeAt = tab.cursor;
        }
        else
        {
            if (std::any_of (notes.begin(), notes.end(), [&] (const NoteEvent& m)
                             { return m.string == n.string && m.fret == n.fret && std::abs (m.start - n.start) < 1e-9; }))
                return; // already there (the same click twice)
            pushUndo();
        }
        // Bend: the note before may bend to this pitch instead (then no new note). Slide: the note before slides into it.
        std::optional<NoteEvent> bent;
        if (bendArmed != 0 && ! rewrite)
            bent = applyArmedBend (n);
        else if (slideArmed != 0 && ! rewrite)
            applyArmedSlide (n);
        if (! bent)
        {
            notes.push_back (n);
            loadControlsFrom (n);    // the controls show the new (selected) note
        }
        proc.phrase.sort();

        // Select the new note (or the bent one) so it can be edited right away.
        const auto& chosen = bent ? *bent : n;
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& m = notes[(size_t) i];
            if (m.string == chosen.string && m.fret == chosen.fret && std::abs (m.start - chosen.start) < 1e-9)
                tab.selected = i;
        }

        tab.selection = { tab.selected };
        selectionByHand = false;   // Backspace now goes one step back, not "delete the selection"
        // Guitar: chord: the cursor stays, so guitar notes stack into one chord (until Enter / Next step). Clicks always move.
        if (! stack && ! rewrite)
        {
            tab.cursor = replacing ? replacing->start + replacing->length : tab.cursor + stepBeats();
            if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
            {
                if (proc.phrase.lengthBeats < 512 * proc.phrase.barBeats()) proc.phrase.lengthBeats += proc.phrase.barBeats();   // past the end: one more bar
                else tab.cursor = 0.0;
            }
        }
        commit();
        if (replacing)
            statusLabel.setText ("Replaced. Insert is on: the next notes push everything after them to the right (all strings). "
                                 "Click an empty place in the tab view to stop.", juce::dontSendNotification);
    }

    void PhrasePanel::makeRoom (double at, double beats)
    {
        // Every note from "at" on (all strings) moves right; the phrase grows (whole bars, up to 512) to hold them.
        double end = 0.0;
        for (auto& m : proc.phrase.notes)
        {
            if (m.start >= at - 1.0e-9)
            {
                m.start += beats;
                if (m.tuplet >= 2) m.tupletFrom += beats;
            }
            end = std::max (end, m.start + m.length);
        }
        const double bar = proc.phrase.barBeats();
        if (end > proc.phrase.lengthBeats)
            proc.phrase.lengthBeats = std::min (512 * bar, std::ceil (end / bar - 1.0e-9) * bar);
    }

    void PhrasePanel::nextStep()
    {
        // An armed slide with no note: the notes ending at the cursor slide out.
        if (slideArmed != 0)
        {
            std::vector<NoteEvent*> ending;
            for (auto& m : proc.phrase.notes)
                if (m.start < tab.cursor - 1e-9 && std::abs (m.start + m.length - tab.cursor) < 1.0e-3)
                    ending.push_back (&m);
            if (! ending.empty())
            {
                pushUndo();
                for (auto* m : ending)
                {
                    m->slide = slideArmed > 0 ? SlideType::SlideOutUp : SlideType::SlideOutDown;
                    m->slideDistance = 3;
                    m->slideStart = 1.0 - 0.25 * std::abs (slideArmed);   // slower = the glide starts earlier
                }
                slideArmed = 0;
                updateArmedButtons();
                proc.phraseChanged();
            }
        }

        if (insertMode && std::abs (tab.cursor - roomMadeAt) > 1.0e-9)   // Insert: a rest pushes the rest to the right too
        {
            pushUndo();
            makeRoom (tab.cursor, stepBeats());
            roomMadeAt = tab.cursor;   // the rest's spot (the next note, after it, makes room again)
            proc.phraseChanged();
        }
        tab.cursor += stepBeats();
        if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
        {
            if (proc.phrase.lengthBeats < 512 * proc.phrase.barBeats()) proc.phrase.lengthBeats += proc.phrase.barBeats();   // past the end: one more bar
            else tab.cursor = 0.0;
            proc.phraseChanged();
        }
        refresh();
    }

    bool PhrasePanel::tupletOn() const
    {
        const int n = tupletBox.getSelectedId(), x = tupletSpanBox.getSelectedId();
        if (n < 2 || x < 1) return false;
        const double span = tupletSpanBeats();
        const int m = tupletNormal (n, x);
        return m != n && span / m >= 1.0 / 16.0 - 1.0e-9 && span <= proc.phrase.barBeats() + 1.0e-9;
    }

    double PhrasePanel::tupletSpanBeats() const
    {
        return std::max (1, tupletSpanBox.getSelectedId()) * 4.0 / proc.phrase.beatUnit;   // beats of the time signature
    }

    void PhrasePanel::markTuplet (NoteEvent& n, double anchor) const
    {
        // It joins the group of the same kind that holds this place, else it starts a new group here.
        if (! tupletOn()) return;
        const int count = tupletBox.getSelectedId();
        const double span = tupletSpanBeats();
        double from = anchor;
        for (const auto& m : proc.phrase.notes)
            if (m.tuplet == count && std::abs (m.tupletSpan - span) < 1.0e-9
                && anchor >= m.tupletFrom - 1.0e-9 && anchor < m.tupletFrom + span - 1.0e-9)
            {
                from = m.tupletFrom;
                break;
            }
        n.tuplet = count;
        n.tupletSpan = span;
        n.tupletFrom = from;
    }


    void PhrasePanel::deleteStepBack()
    {
        // Like Backspace in text: every note (all strings) that starts in the step before the cursor goes, notes that
        // ring into it end where it starts, then the cursor moves back one step. Later notes stay where they are.
        const double from = std::max (0.0, tab.cursor - stepBeats());
        auto& notes = proc.phrase.notes;
        auto inStep = [&] (const NoteEvent& n) { return n.start >= from - 1e-9 && n.start < tab.cursor - 1e-9; };
        auto ringsInto = [&] (const NoteEvent& n) { return n.start < from - 1e-9 && n.start + n.length > from + 1.0e-3; };
        if (std::any_of (notes.begin(), notes.end(), [&] (const NoteEvent& n) { return inStep (n) || ringsInto (n); }))
        {
            pushUndo();
            // A note that slid into a deleted one stops sliding (the slide goes with its target).
            for (auto& m : notes)
                if (m.slide == SlideType::SlideTo && ! inStep (m))
                    for (const auto& gone : notes)
                        if (inStep (gone) && gone.string == m.string && gone.fret == m.slideToFret
                            && std::abs (m.start + m.length - gone.start) < 1.0e-3)
                            m.slide = SlideType::None;
            for (auto& m : notes)
                if (ringsInto (m))
                    cutNote (m, from - m.start);
            notes.erase (std::remove_if (notes.begin(), notes.end(), inStep), notes.end());
        }
        tab.cursor = from;
        tab.selection.clear();
        tab.selected = -1;
        commit();
    }

    void PhrasePanel::cutNote (NoteEvent& m, double keep)
    {
        // The note ends after "keep" beats. A bend move that was added for the cut part (Bend button: it ends where the
        // cut starts and holds to the end) is taken back, so Backspace undoes a written bend.
        if (! m.bend.empty())
        {
            std::vector<BendPoint> beats;   // positions in beats
            for (const auto& b : m.bend) beats.push_back ({ b.position * m.length, b.semitones });
            if (beats.back().position > keep + 1.0e-3)
            {
                size_t k = beats.size();
                const double last = beats.back().semitones;
                while (k > 0 && std::abs (beats[k - 1].semitones - last) < 1.0e-6) --k;   // the hold at the end value
                if (k > 0 && beats[k].position >= keep - 1.0e-3)                        // its move ends at the cut
                    beats.resize (k);
            }
            std::vector<BendPoint> kept;
            for (size_t i = 0; i < beats.size(); ++i)
            {
                if (beats[i].position <= keep + 1.0e-6) { kept.push_back (beats[i]); continue; }
                const auto& a = beats[i - (i > 0 ? 1 : 0)];
                const double t = beats[i].position > a.position ? (keep - a.position) / (beats[i].position - a.position) : 1.0;
                kept.push_back ({ keep, a.semitones + (beats[i].semitones - a.semitones) * std::clamp (t, 0.0, 1.0) });
                break;
            }
            const bool flat = std::all_of (kept.begin(), kept.end(), [] (const BendPoint& b) { return std::abs (b.semitones) < 1.0e-6; });
            m.bend.clear();
            if (! flat)
                for (const auto& b : kept) m.bend.push_back ({ b.position / keep, b.semitones });
        }
        m.length = keep;
    }

    NoteEvent* PhrasePanel::noteEndingAt (int string, double beat)
    {
        NoteEvent* found = nullptr;
        for (auto& m : proc.phrase.notes)
            if (m.string == string && m.start < beat - 1e-9 && std::abs (m.start + m.length - beat) < 1.0e-3
                && (found == nullptr || m.start > found->start))
                found = &m;
        return found;
    }

    void PhrasePanel::armSlide (int direction)
    {
        if (! writeToggle.getToggleState())
        {
            editSelectedSlide (direction);
            return;
        }
        if (slideArmed != 0 && (slideArmed > 0) == (direction > 0))
            slideArmed = std::abs (slideArmed) >= 4 ? 0 : slideArmed + direction;   // again = slower, after the slowest = off
        else
            slideArmed = direction;
        bendArmed = 0;
        updateArmedButtons();
    }

    void PhrasePanel::armBend (int direction)
    {
        if (! writeToggle.getToggleState())
        {
            // Write mode off: take the bend off the selected note.
            if (tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size() || proc.phrase.notes[(size_t) tab.selected].bend.empty())
            {
                statusLabel.setText ("Bends are written in Write mode. With Write mode off, Bend removes the bend of the "
                                     "selected note.", juce::dontSendNotification);
                return;
            }
            pushUndo();
            proc.phrase.notes[(size_t) tab.selected].bend.clear();
            commit();
            statusLabel.setText ("Bend removed.", juce::dontSendNotification);
            return;
        }
        if (bendArmed != 0 && (bendArmed > 0) == (direction > 0))
            bendArmed = std::abs (bendArmed) >= 4 ? 0 : bendArmed + direction;   // again = slower, after the slowest = off
        else
            bendArmed = direction;
        slideArmed = 0;
        updateArmedButtons();
    }

    void PhrasePanel::updateArmedButtons()
    {
        static const char* speeds[] = { "fast", "medium", "slow", "slowest" };
        const int level = std::abs (slideArmed);
        const juce::String speed = level > 0 ? speeds[level - 1] : "";
        slideUpButton.setButtonText (slideArmed > 0 ? "Up: " + speed : juce::String ("Slide up"));
        slideDownButton.setButtonText (slideArmed < 0 ? "Down: " + speed : juce::String ("Slide down"));
        slideUpButton.setToggleState (slideArmed > 0, juce::dontSendNotification);
        slideDownButton.setToggleState (slideArmed < 0, juce::dontSendNotification);
        const juce::String bendSpeed = bendArmed != 0 ? speeds[std::abs (bendArmed) - 1] : "";
        bendUpButton.setButtonText (bendArmed > 0 ? "Bend: " + bendSpeed : juce::String ("Bend up"));
        bendDownButton.setButtonText (bendArmed < 0 ? "Release: " + bendSpeed : juce::String ("Bend down"));
        bendUpButton.setToggleState (bendArmed > 0, juce::dontSendNotification);
        bendDownButton.setToggleState (bendArmed < 0, juce::dontSendNotification);

        if (bendArmed > 0)
            statusLabel.setText ("Bend up (" + bendSpeed + "): click the pitch the note before should bend up to. No note "
                                 "before: the clicked pitch is played a whole step lower and bent up into. Press again = slower.",
                                 juce::dontSendNotification);
        else if (bendArmed < 0)
            statusLabel.setText ("Bend down (" + bendSpeed + "): click the pitch the bent note before should come back down to. "
                                 "No bent note before: the clicked note starts bent a whole step and comes down. Press again = slower.",
                                 juce::dontSendNotification);
        else if (slideArmed != 0)
            statusLabel.setText ("The next note you write slides " + juce::String (slideArmed > 0 ? "up" : "down") + " (" + speed
                                 + "): from the note just before it on the same string, else in from "
                                 + (slideArmed > 0 ? "below" : "above") + ". Enter instead of a note = the note before slides out. "
                                 "Press again = slower.", juce::dontSendNotification);
        else
            statusLabel.setText ("No bend or slide for the next note.", juce::dontSendNotification);
    }

    void PhrasePanel::applyArmedSlide (NoteEvent& n)
    {
        // The note on the same string that ends where n starts slides into it (n is its own note: "10/12");
        // with none, n slides in from nowhere. More presses = a longer glide.
        const int level = std::abs (slideArmed);
        if (auto* before = noteEndingAt (n.string, n.start); before != nullptr && before->fret != n.fret)
        {
            before->slide = SlideType::SlideTo;
            before->slideToFret = n.fret;
            before->slideStart = 1.0 - 0.25 * level;   // fast: the last quarter of the note glides; slowest: all of it
            before->slidePicked = slidePickToggle.getToggleState();
        }
        else
        {
            n.slide = slideArmed > 0 ? SlideType::SlideInBelow : SlideType::SlideInAbove;
            n.slideDistance = 3;
            n.slideInLength = 0.2 * level;             // share of the note the glide takes
        }
        slideArmed = 0;
        updateArmedButtons();
    }

    void PhrasePanel::editSelectedSlide (int direction)
    {
        // Write mode off: the slide INTO the selected note (from the note just before it, else in from nowhere).
        // Each press is slower; after the slowest it is removed.
        if (tab.selected < 0 || tab.selected >= (int) proc.phrase.notes.size())
        {
            statusLabel.setText ("Select a note first (or turn on Write mode to slide into the next note you write).",
                                 juce::dontSendNotification);
            return;
        }
        static const char* speeds[] = { "fast", "medium", "slow", "slowest" };
        pushUndo();
        auto& n = proc.phrase.notes[(size_t) tab.selected];
        juce::String what;
        if (auto* before = noteEndingAt (n.string, n.start); before != nullptr && before->fret != n.fret)
        {
            int level = before->slide == SlideType::SlideTo && before->slideToFret == n.fret
                      ? juce::jlimit (1, 4, (int) std::lround ((1.0 - before->slideStart) / 0.25)) : 0;
            level = level >= 4 ? 0 : level + 1;
            before->slide = level > 0 ? SlideType::SlideTo : SlideType::None;
            before->slideToFret = n.fret;
            before->slideStart = 1.0 - 0.25 * level;
            before->slidePicked = slidePickToggle.getToggleState();
            what = level > 0 ? "The note before slides into it (" + juce::String (speeds[level - 1]) + ")" : juce::String ("No slide into it");
        }
        else
        {
            const auto type = direction > 0 ? SlideType::SlideInBelow : SlideType::SlideInAbove;
            int level = n.slide == type ? juce::jlimit (1, 4, (int) std::lround (n.slideInLength / 0.2)) : 0;
            level = level >= 4 ? 0 : level + 1;
            n.slide = level > 0 ? type : SlideType::None;
            n.slideDistance = 3;
            n.slideInLength = 0.2 * level;
            what = level > 0 ? "It slides in from " + juce::String (direction > 0 ? "below" : "above") + " (" + speeds[level - 1] + ")"
                             : juce::String ("No slide in");
        }
        commit();
        statusLabel.setText (what + ". Press again = slower; after the slowest it is removed.", juce::dontSendNotification);
    }

    std::optional<NoteEvent> PhrasePanel::applyArmedBend (NoteEvent& n)
    {
        // The note before (same string, ends at the cursor) bends up to n's pitch (Bend up), or comes back down to it
        // (Bend down): it rings one Step longer and n is not written. When the note before cannot (none, or the pitch
        // is the wrong way), n bends on its own: up = fretted a whole step lower and bent up into it; down = starts
        // bent a whole step and comes down to it.
        const bool up = bendArmed > 0;
        const int level = std::abs (bendArmed);
        bendArmed = 0;
        updateArmedButtons();
        auto* before = noteEndingAt (n.string, n.start);
        const double now = before == nullptr || before->bend.empty() ? 0.0 : before->bend.back().semitones;
        const double target = before == nullptr ? 0.0 : n.fret - before->fret;
        if (before == nullptr || ! (up ? target > now + 0.25 && target <= 4.0 : target < now - 0.25 && target >= 0.0))
        {
            if (up && n.fret < 2)
            {
                statusLabel.setText ("No bend: on its own, Bend up plays the note 2 frets lower and bends it up, so it needs "
                                     "fret 2 or higher. The note was written as it is.", juce::dontSendNotification);
                return std::nullopt;
            }
            if (up) n.fret -= 2;
            n.bend = up ? std::vector<BendPoint> { { 0.0, 0.0 }, { 0.2 * level, 2.0 }, { 1.0, 2.0 } }
                        : std::vector<BendPoint> { { 0.0, 2.0 }, { 0.2 * level, 0.0 }, { 1.0, 0.0 } };
            return std::nullopt;
        }

        // Re-pick: the string is picked again while bent (a new note on the same fret, starting at the bent pitch).
        // Up: the note before bends up by its end, the new note is held there. Down: the new note comes back down.
        if (slidePickToggle.getToggleState())
        {
            if (up)
            {
                const double len = before->length;
                std::vector<BendPoint> beats;
                if (before->bend.empty()) beats.push_back ({ 0.0, 0.0 });
                for (const auto& b : before->bend) beats.push_back ({ b.position * len, b.semitones });
                if (beats.size() >= 2 && std::abs (beats.back().semitones - beats[beats.size() - 2].semitones) < 1.0e-6)
                    beats.pop_back();
                const double last = beats.back().position;
                const double moveStart = last + (len - last) * (1.0 - 0.25 * level);
                if (moveStart > last + 1.0e-6) beats.push_back ({ moveStart, now });
                beats.push_back ({ len, target });
                before->bend.clear();
                for (const auto& b : beats) before->bend.push_back ({ b.position / len, b.semitones });
                n.bend = { { 0.0, target }, { 1.0, target } };
            }
            else
                n.bend = { { 0.0, now }, { 0.2 * level, target }, { 1.0, target } };
            n.fret = before->fret;
            if (std::all_of (n.bend.begin(), n.bend.end(), [] (const BendPoint& b) { return std::abs (b.semitones) < 1.0e-6; }))
                n.bend.clear();   // released all the way: a plain note
            return std::nullopt;
        }

        addBendMove (*before, target, n.length, level);
        return *before;
    }

    void PhrasePanel::addBendMove (NoteEvent& note, double target, double extra, int level)
    {
        // In beats: the bend so far (without its hold at the end), then a hold, then the move to "target", arriving
        // where the note ended; then the new pitch rings "extra" beats more. Slower (level 1..4) = the move starts earlier.
        const double now = note.bend.empty() ? 0.0 : note.bend.back().semitones;
        const double oldLength = note.length, total = oldLength + extra;
        std::vector<BendPoint> beats;
        if (note.bend.empty()) beats.push_back ({ 0.0, 0.0 });
        for (const auto& b : note.bend) beats.push_back ({ b.position * oldLength, b.semitones });
        if (beats.size() >= 2 && std::abs (beats.back().semitones - beats[beats.size() - 2].semitones) < 1.0e-6)
            beats.pop_back();
        const double last = beats.back().position;
        const double moveStart = last + (oldLength - last) * (1.0 - 0.25 * level);
        if (moveStart > last + 1.0e-6) beats.push_back ({ moveStart, now });
        beats.push_back ({ oldLength, target });
        if (extra > 1.0e-9) beats.push_back ({ total, target });

        note.bend.clear();
        for (const auto& b : beats) note.bend.push_back ({ b.position / total, b.semitones });
        note.length = total;
    }

    void PhrasePanel::quarterBend (int direction)
    {
        // The note just written (or selected) bends a quarter step further up / down from where its bend is now, picked
        // once; in Write mode it rings one Step longer and the cursor moves on, like the Bend buttons.
        auto& notes = proc.phrase.notes;
        if (tab.selected < 0 || tab.selected >= (int) notes.size())
        {
            statusLabel.setText ("Write or select a note first: Bend 1/4 bends it a quarter step further.", juce::dontSendNotification);
            return;
        }
        auto& note = notes[(size_t) tab.selected];
        const double now = note.bend.empty() ? 0.0 : note.bend.back().semitones;
        const double target = now + 0.5 * direction;
        if (target < -1.0e-9 || target > 4.0 + 1.0e-9)
        {
            statusLabel.setText (target < 0.0 ? "It is not bent up: a string can only be pushed higher (write it lower and bend it)."
                                              : "No more: bends go up to 2 whole steps.", juce::dontSendNotification);
            return;
        }
        pushUndo();
        const bool write = writeToggle.getToggleState() && std::abs (note.start + note.length - tab.cursor) < 1.0e-6;
        addBendMove (note, target, write ? stepBeats() : 0.0, 1);
        if (write)
        {
            tab.cursor = note.start + note.length;
            if (tab.cursor >= proc.phrase.lengthBeats - 1e-9 && proc.phrase.lengthBeats < 512 * proc.phrase.barBeats())
                proc.phrase.lengthBeats += proc.phrase.barBeats();
        }
        const auto changed = note;
        commit();
        selectMatching ({ changed });
        statusLabel.setText ("Bent to " + bendAmountText (target) + " (" + juce::String (target, 1) + " half steps). Shift + click "
                             "= a quarter step back down.", juce::dontSendNotification);
    }

    FretPos PhrasePanel::freeSpot (FretPos pos, double beat) const
    {
        // A string that already has a note on this beat: the same pitch on another free string (the nearest fret).
        // The tracker only guesses the string, and the same note can be played on several strings.
        auto used = [&] (int string)
        {
            return std::any_of (proc.phrase.notes.begin(), proc.phrase.notes.end(), [&] (const NoteEvent& m)
                                { return m.string == string && std::abs (m.start - beat) < 1e-9; });
        };
        if (! used (pos.string)) return pos;
        FretPos best = pos;
        int bestDistance = 1000;
        for (auto spot : proc.instrument.positionsOf (proc.instrument.tuning()[(size_t) pos.string] + pos.fret))
            if (! used (spot.string) && std::abs (spot.fret - pos.fret) < bestDistance)
            {
                best = spot;
                bestDistance = std::abs (spot.fret - pos.fret);
            }
        return best; // no free string: it stays on its own string (never replaces a note)
    }

    void PhrasePanel::guitarNote (int string, int fret, double seconds, int movedFrom)
    {
        if (! writeToggle.getToggleState() || proc.recordingGuitar.load() || string < 0 || string >= proc.instrument.numStrings()
            || fret < 0 || fret > kNumFrets)
            return;
        const int pitch = proc.instrument.tuning()[(size_t) string] + fret;

        // Poly moved a note to another string (it ended the old one at the same moment): move the written note too.
        // A real unison on two strings keeps both notes ringing, so it never comes here.
        if (movedFrom >= 0)
            for (auto it = recentGuitar.rbegin(); it != recentGuitar.rend(); ++it)
                if (it->pitch == pitch && it->trackerString == movedFrom && seconds - it->seconds < 0.3)
                {
                    auto& notes = proc.phrase.notes;
                    const auto old = it->spot;
                    const double start = it->start;
                    notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const NoteEvent& m)
                                 { return m.string == old.string && m.fret == old.fret && std::abs (m.start - start) < 1e-9; }),
                                 notes.end());
                    const auto spot = stacking() ? freeSpot ({ string, fret }, start) : FretPos { string, fret };
                    *it = { pitch, string, spot, start, seconds };
                    writeNote (spot, start);
                    return;
                }

        const auto spot = stacking() ? freeSpot ({ string, fret }, tab.cursor) : FretPos { string, fret };
        recentGuitar.push_back ({ pitch, string, spot, tab.cursor, seconds });
        if (recentGuitar.size() > 16) recentGuitar.erase (recentGuitar.begin());
        writeNote (spot, -1.0, stacking());
    }

    void PhrasePanel::addChordFromBuilder (bool oneStep)
    {
        if (chordBuilder.empty())
        {
            statusLabel.setText ("Shift + click notes on the fretboard first.", juce::dontSendNotification);
            return;
        }

        pushUndo();
        Voicing v { std::vector<int> ((size_t) proc.instrument.numStrings(), kMuted) };
        for (auto p : chordBuilder)
            if (p.string < proc.instrument.numStrings())
                v.frets[(size_t) p.string] = p.fret;

        // The chord rings to the next half bar / the end of its bar (4 beats a bar), plus 1 or 3 bars for 2 / 4 bars;
        // the cursor goes there.
        const int choice = chordStepBox.getSelectedId();
        const double bar = proc.phrase.barBeats();
        const double grid = choice == 5 ? bar / 2 : bar;
        const double extra = choice == 3 ? bar : choice == 4 ? 3 * bar : 0.0;
        const double length = oneStep || choice == 2 ? stepBeats() : (std::floor (tab.cursor / grid + 1.0e-9) + 1.0) * grid + extra - tab.cursor;
        if (insertMode && std::abs (tab.cursor - roomMadeAt) > 1.0e-9)   // Insert: the chord pushes the rest to the right
        {
            makeRoom (tab.cursor, length);
            roomMadeAt = tab.cursor;
        }
        const double bpm = proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();
        proc.phrase.addChord (v, tab.cursor, length, (int) velocity.getValue(), strumDownToggle.getToggleState(),
                              strumMs.getValue(), bpm, (Technique) (techniqueBox.getSelectedId() - 1));
        if (oneStep)   // Add chord while a Tuplet is on: the chord is one tuplet note
            for (auto& m : proc.phrase.notes)
                if (m.group == proc.phrase.nextGroup - 1) markTuplet (m, tab.cursor);

        tab.cursor += length;
        if (tab.cursor >= proc.phrase.lengthBeats - 1e-9)
        {
            if (proc.phrase.lengthBeats < 512 * bar)   // past the end: the phrase grows to hold the chord and one more bar
                proc.phrase.lengthBeats = std::min (512 * bar, (std::floor (tab.cursor / bar + 1.0e-9) + 1.0) * bar);
            else tab.cursor = 0.0;
        }

        chordBuilder.clear();
        shapes.clear();
        prevShapeButton.setEnabled (false);
        nextShapeButton.setEnabled (false);
        commit();
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::recommend()
    {
        // The chords before the cursor (all of them when the cursor is at the start).
        std::vector<ChordSpan> before;
        for (const auto& s : tab.chords)
            if (s.start < tab.cursor - 1.0e-9 || tab.cursor <= 1.0e-9)
                before.push_back (s);
        std::vector<Chord> chords;
        for (const auto& tc : parseTimedProgression (chordsForReharm (before), Key {}))
            chords.push_back (tc.chord);

        ideas.clear();
        if (chords.empty())
        {
            ideaStrip.chords.clear();
            ideaStrip.title = "Next chord ideas: press Recommend";
            ideaStrip.repaint();
            statusLabel.setText ("Write a chord or two first (Shift + click and Add chord, or the guitar in Write mode with 'Guitar: chord'), "
                                 "then press Recommend.", juce::dontSendNotification);
            return;
        }

        const auto keys = guessKeys (chords);
        ideaKey = keys.front().key;
        for (auto& idea : pickIdeas (nextChordIdeas (chords, ideaKey), 4, ideaRound, spice.getValue() / 100.0))
            ideas.push_back ({ idea.chord, 4.0, true, idea.reason, {} });

        ideaStrip.chords = ideas;
        ideaStrip.key = ideaKey;
        ideaStrip.selected = -1;
        ideaKeyText = "key " + juce::String (ideaKey.name())
                    + (keys[1].score >= keys[0].score - 1.0 ? " (or " + juce::String (keys[1].key.name()) + ")" : juce::String())
                    + ", solo with " + scaleText (scalesForKey (ideaKey).back());
        ideaStrip.title = "After " + juce::String (chordNameInKey (chords.back(), ideaKey)) + ":  " + ideaKeyText
                        + "  -  click to hear (again = other shape), double-click to write it at the cursor";
        ideaStrip.repaint();
        updateTonnetz();
    }

    void PhrasePanel::selectIdea (int index)
    {
        if (index < 0 || index >= (int) ideas.size())
            return;
        ideaStrip.selected = index;
        ideaStrip.repaint();
        chooseChord (ideas[(size_t) index].chord);
    }

    Voicing PhrasePanel::chordBefore() const
    {
        // The last note before the cursor, and the notes of its chord (same group, or the same start).
        Voicing v { std::vector<int> ((size_t) proc.instrument.numStrings(), kMuted) };
        const NoteEvent* last = nullptr;
        for (const auto& n : proc.phrase.notes)
            if (n.start < tab.cursor - 1.0e-9)
                last = &n;   // notes are sorted by start: this ends with the last one before the cursor
        if (last == nullptr)
            return v;
        for (const auto& n : proc.phrase.notes)
            if (n.string >= 0 && n.string < (int) v.frets.size()
                && (last->group >= 0 ? n.group == last->group : std::abs (n.start - last->start) < 1.0e-6))
                v.frets[(size_t) n.string] = n.fret;
        return v;
    }

    void PhrasePanel::chooseChord (const Chord& chord)
    {
        // Every shape, the one the hand reaches most easily from the chord before the cursor first.
        shapes = voicingsFrom (chord, chordBefore(), proc.instrument, VoicingOptions {});
        const Key key = ideas.empty() ? Key {} : ideaKey;
        shapeTitle = juce::String (chordNameInKey (chord, key)) + ":  ";
        if (const auto scales = scalesForChord (chord, key); ! scales.empty())
            shapeTitle << "solo over it with " << scaleText (scales.front()) << "  -  ";
        if (! ideas.empty()) shapeTitle << ideaKeyText << "  -  ";
        showShape (0);
    }

    void PhrasePanel::showShape (int which)
    {
        prevShapeButton.setEnabled (shapes.size() > 1);
        nextShapeButton.setEnabled (shapes.size() > 1);
        if (shapes.empty())
        {
            chordBuilder.clear();   // no shape for this chord: the one before must not stay on the neck
            board.setMarks (marks());
            return;
        }
        shapeIndex =(which % (int) shapes.size() + (int) shapes.size()) % (int) shapes.size();
        chordBuilder = shapes[(size_t) shapeIndex].positions();
        board.setMarks (marks());
        ideaStrip.title = shapeTitle + "shape " + juce::String (shapeIndex + 1) + " of " + juce::String ((int) shapes.size())
                        + (shapeIndex == 0 ? " (the smoothest move)" : "") + "  -  double-click to write it";
        ideaStrip.repaint();

        // Hear it.
        proc.allLiveNotesOff();
        for (auto p : chordBuilder)
            proc.liveNoteOn (p.string, p.fret);
        const int token = ++ideaToken;
        juce::Component::SafePointer<PhrasePanel> safe (this);
        const int strings = proc.instrument.numStrings();
        juce::Timer::callAfterDelay (1400, [safe, token, strings]
        {
            if (safe == nullptr || safe->ideaToken != token) return;
            for (int s = 0; s < strings; ++s)
                safe->proc.liveNoteOff (s);
        });
    }

    void PhrasePanel::writeIdea (int index)
    {
        // The shape shown stays (the player may have picked another one); a new idea starts with the smoothest.
        if (index != ideaStrip.selected || shapes.empty())
            selectIdea (index);
        writeChosen();
    }

    void PhrasePanel::writeChosen()
    {
        if (chordBuilder.empty())
            return;
        addChordFromBuilder();
        ideaRound = 0;
        recommend();   // ideas for the chord after it
    }

    void PhrasePanel::updateTonnetz()
    {
        // The same chords Recommend looks at: the ones before the cursor (all of them when it is at the start).
        std::vector<ChordSpan> before;
        for (const auto& s : tab.chords)
            if (s.start < tab.cursor - 1.0e-9 || tab.cursor <= 1.0e-9)
                before.push_back (s);
        tonnetz.path.clear();
        for (const auto& tc : parseTimedProgression (chordsForReharm (before), Key {}))
            tonnetz.path.push_back (tc.chord);
        tonnetz.ideas.clear();
        for (const auto& tc : ideas) tonnetz.ideas.push_back (tc.chord);
        tonnetz.key = ! ideas.empty() ? ideaKey : tonnetz.path.empty() ? Key {} : guessKeys (tonnetz.path).front().key;
        tonnetz.spice = spice.getValue() / 100.0;
        tonnetz.repaint();
    }

    void PhrasePanel::writeChords (const std::vector<std::pair<Voicing, double>>& chords, bool replace)
    {
        if (chords.empty())
            return;
        pushUndo();
        if (replace)
        {
            proc.phrase.clear();
            tab.cursor = 0.0;
        }
        const double bpm = proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();
        double beat = tab.cursor;
        for (const auto& [v, beats] : chords)
        {
            proc.phrase.addChord (v, beat, beats, 96, true, 20.0, bpm);
            beat += beats;
        }
        if (replace)
            proc.phrase.lengthBeats = std::max (proc.phrase.barBeats(), std::ceil (beat / proc.phrase.barBeats() - 1.0e-9) * proc.phrase.barBeats());
        else
        {
            // The cursor goes after the chords; the phrase grows so the cursor stays inside it (up to 512 bars).
            tab.cursor = beat;
            proc.phrase.lengthBeats = std::min (512 * proc.phrase.barBeats(), std::max (proc.phrase.lengthBeats, (std::floor (beat / proc.phrase.barBeats() + 1.0e-9) + 1.0) * proc.phrase.barBeats()));
            tab.cursor = std::min (tab.cursor, proc.phrase.lengthBeats - stepBeats());
        }
        commit();
        statusLabel.setText (juce::String ((int) chords.size()) + (replace ? " chords written (the phrase was replaced; Undo brings it back)"
                                                                            : " chords added at the cursor"), juce::dontSendNotification);
    }

    int PhrasePanel::heightFor() const
    {
        return 520 + (tonnetzToggle.getToggleState() ? kTonnetzHeight + 4 : 0);
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::fretPressed (FretPos pos, const juce::ModifierKeys& mods)
    {
        if (mods.isShiftDown())
        {
            // Toggle in the chord builder (one note per string).
            auto same = std::find (chordBuilder.begin(), chordBuilder.end(), pos);
            if (same != chordBuilder.end())
                chordBuilder.erase (same);
            else
            {
                chordBuilder.erase (std::remove_if (chordBuilder.begin(), chordBuilder.end(),
                                                    [&] (FretPos p) { return p.string == pos.string; }), chordBuilder.end());
                chordBuilder.push_back (pos);
            }
            board.setMarks (marks());
        }
        dragWrite = {};
        if (! mods.isShiftDown() && writeToggle.getToggleState())
        {
            const size_t before = proc.phrase.notes.size();
            writeNote (pos);
            // A drag from here bends it or slides it to another fret (on release). Not when a Bend button changed it.
            if (tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size())
                if (const auto& n = proc.phrase.notes[(size_t) tab.selected];
                    n.string == pos.string && n.fret == pos.fret && n.bend.empty() && proc.phrase.notes.size() >= before)
                    dragWrite = { pos.string, pos.fret, n.start };
        }

        proc.liveNoteOn (pos.string, pos.fret);
        liveString = pos.string;
        tab.grabKeyboardFocus();   // Backspace, Enter, / and \ keep working after a click on the neck
    }

    namespace
    {
        // A bend in tab words, to the nearest quarter step: "1/4", "1/2", "full", "1 1/2", "2".
        juce::String bendAmountText (double semitones)
        {
            const int quarters = (int) std::lround (semitones * 2.0);   // quarter steps (a half step = 2)
            const int whole = quarters / 4, rest = quarters % 4;
            if (rest == 0) return whole == 1 ? juce::String ("full") : juce::String (whole);
            const char* parts[] = { "", "1/4", "1/2", "3/4" };
            return (whole > 0 ? juce::String (whole) + " " : juce::String()) + parts[rest];
        }
    }

    std::vector<int> PhrasePanel::Turns::path() const
    {
        // A move starts half a step / fret away from the press; it turns when the drag comes back by 0.6.
        std::vector<double> points;
        double extreme = 0.0;
        int dir = 0;
        for (double v : samples)
        {
            if (dir == 0) { if (std::abs (v) >= 0.5) { dir = v > 0.0 ? 1 : -1; extreme = v; } }
            else if ((v - extreme) * dir > 0.0) extreme = v;
            else if ((extreme - v) * dir > 0.6) { points.push_back (extreme); dir = -dir; extreme = v; }
        }
        if (dir != 0) points.push_back (extreme);

        std::vector<int> out { 0 };
        for (double v : points)
            if (const int r = (int) std::lround (v); r != out.back()) out.push_back (r);
        return out;
    }

    bool PhrasePanel::dragSlides (const DragWrite& d)
    {
        // The kind of move the drag made; when it made both (a shaky hand), the one it did last.
        const bool slid = d.slide.path().size() > 1, bent = d.bend.path().size() > 1;
        return slid && (! bent || d.sliding);
    }

    void PhrasePanel::fretDragged (FretPos start, double bend, double slide)
    {
        proc.liveBend (start.string, bend + slide);

        // Show what a release would write: every move of the drag (up and down = a bend in half steps, picked once;
        // left and right = slides from fret to fret).
        FretboardComponent::DragHint hint { start.string, start.fret + slide, (float) bend, {} };
        // Back at the press point both are 0: the drag keeps its kind.
        if (std::abs (bend) > 1.0e-9) dragWrite.sliding = false;
        else if (std::abs (slide) > 1.0e-9) dragWrite.sliding = true;
        if (dragWrite.sliding) dragWrite.slide.add (slide);
        else                   dragWrite.bend.add (bend);

        if (dragSlides (dragWrite))
        {
            const auto path = dragWrite.slide.path();
            for (size_t k = 1; k < path.size(); ++k)
                hint.label += (k == 1 ? "slide to " : ", to ") + juce::String (juce::jlimit (0, kNumFrets, start.fret + path[k]));
        }
        else
        {
            auto name = [] (int v) { return v == 0 ? juce::String ("the note") : v > 0 ? bendAmountText (v) : bendAmountText (-v) + " below"; };
            const auto path = dragWrite.bend.path();
            for (size_t k = 1; k < path.size(); ++k)
            {
                const int v = juce::jlimit (-4, 4, path[k]), before = path[k - 1];
                const auto move = k == 1 ? (v > 0 ? "bend " + name (v) : "down to " + name (v))
                                         : v > before ? "up to " + name (v) : v == 0 ? juce::String ("release") : "back to " + name (v);
                hint.label += (k == 1 ? "" : ", ") + move;
            }
            if (start.fret == 0 && path.size() > 1 && *std::min_element (path.begin(), path.end()) < 0)
                hint.label = "an open string cannot bend down";
        }
        board.setDragHint (hint);
    }

    void PhrasePanel::fretReleased (FretPos)
    {
        proc.liveNoteOff (liveString);
        liveString = -1;
        board.setDragHint ({});

        // Write mode: the drag becomes the written note's bend moves, or slides from fret to fret (one Step each).
        const auto d = dragWrite;
        dragWrite = {};
        if (d.string < 0 || ! writeToggle.getToggleState())
            return;
        if (dragSlides (d))
        {
            // 10 -> 12 -> 10: the note slides to 12 and back, picked once (unless Re-pick is on).
            const auto path = d.slide.path();
            for (size_t k = 1; k < path.size(); ++k)
            {
                const int from = juce::jlimit (0, kNumFrets, d.fret + path[k - 1]), to = juce::jlimit (0, kNumFrets, d.fret + path[k]);
                if (to == from) continue;
                slideArmed = to > from ? 2 : -2;   // medium speed
                bendArmed = 0;
                writeNote ({ d.string, to });
            }
            return;
        }

        auto path = d.bend.path();
        for (auto& v : path) v = juce::jlimit (-std::min (4, d.fret), 4, v);   // not below the open string
        path.erase (std::unique (path.begin(), path.end()), path.end());
        if (path.size() < 2)
            return;
        // Below the pressed pitch: the note is fretted that much lower and starts bent up to it (a pre-bend).
        const int low = -*std::min_element (path.begin(), path.end());
        for (auto& v : path) v += low;
        const double step = stepBeats();
        const int moves = (int) path.size() - 1;
        // Moves k .. k + count - 1 as a bend curve: each takes the start of its Step, then the pitch holds.
        auto curve = [&] (int from, int count)
        {
            std::vector<BendPoint> beats { { 0.0, (double) path[(size_t) from] } };
            for (int k = 0; k < count; ++k)
            {
                if (k > 0) beats.push_back ({ k * step, (double) path[(size_t) (from + k)] });
                beats.push_back ({ (k + 0.35) * step, (double) path[(size_t) (from + k + 1)] });
            }
            beats.push_back ({ count * step, (double) path[(size_t) (from + count)] });
            std::vector<BendPoint> out;
            for (const auto& b : beats) out.push_back ({ b.position / (count * step), b.semitones });
            if (std::all_of (out.begin(), out.end(), [] (const BendPoint& b) { return b.semitones == 0.0; })) out.clear();
            return out;
        };

        std::vector<NoteEvent> extra;
        for (auto& n : proc.phrase.notes)
            if (n.string == d.string && n.fret == d.fret && std::abs (n.start - d.start) < 1e-9)
            {
                // Part of the note's own undo step (written on press). Re-pick: each move after the first is picked again.
                n.fret -= low;
                const bool repick = slidePickToggle.getToggleState();
                n.length = (repick ? 1 : moves) * step;
                n.bend = curve (0, repick ? 1 : moves);
                for (int k = 1; repick && k < moves; ++k)
                {
                    NoteEvent again = n;
                    again.start = n.start + k * step;
                    again.technique = Technique::Normal;
                    again.bend = curve (k, 1);
                    extra.push_back (again);
                }
                tab.cursor = n.start + moves * step;
                while (tab.cursor >= proc.phrase.lengthBeats - 1e-9 && proc.phrase.lengthBeats < 512 * proc.phrase.barBeats())
                    proc.phrase.lengthBeats += proc.phrase.barBeats();
                break;
            }
        proc.phrase.notes.insert (proc.phrase.notes.end(), extra.begin(), extra.end());
        commit();
    }

    std::vector<FretboardComponent::Mark> PhrasePanel::marks() const
    {
        std::vector<FretboardComponent::Mark> m;
        for (auto p : chordBuilder)
            m.push_back ({ p, theme::chordTone, {}, false });

        if (tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size())
        {
            // The selected note's dot, unless that spot is collected for a chord (its ring would be hidden under it).
            const auto& n = proc.phrase.notes[(size_t) tab.selected];
            const FretPos at { n.string, n.fret };
            if (std::find (chordBuilder.begin(), chordBuilder.end(), at) == chordBuilder.end())
                m.push_back ({ at, theme::accent, {}, true });
        }
        return m;
    }

    void PhrasePanel::refresh()
    {
        loadingControls = true;
        barsBox.setSelectedId (juce::jlimit (1, 512, (int) std::ceil (proc.phrase.lengthBeats / proc.phrase.barBeats() - 1.0e-9)), juce::dontSendNotification);
        for (int i = 0; i < (int) std::size (kTimes); ++i)
            if (kTimes[i][0] == proc.phrase.beatsPerBar && kTimes[i][1] == proc.phrase.beatUnit)
                timeBox.setSelectedId (i + 1, juce::dontSendNotification);
        keyBox.setSelectedId (keyChoiceId (proc.phrase.keyAt ((int) (tab.cursor / proc.phrase.barBeats() + 1.0e-9))), juce::dontSendNotification);
        loadingControls = false;

        stepIdBefore = stepBox.getSelectedId();
        vibRate.setEnabled (vibSyncBox.getSelectedId() <= 1);
        tab.chords = chordTimeline (proc.phrase, proc.instrument);
        updateTonnetz();
        // Zoom. "Auto" (the start): short phrases fill the width, long ones scroll.
        const float fit = (tabViewport.getWidth() - kTabLeft * 2) / (float) std::max (1.0, proc.phrase.lengthBeats);
        tab.pxPerBeat = autoFit ? std::max (kPxPerBeat, fit) : juce::jlimit (1.0f, 2100.0f, kPxPerBeat * zoom);   // up to ~130 px for a 64th
        tab.setSize ((int) (kTabLeft * 2 + proc.phrase.lengthBeats * tab.pxPerBeat), juce::jmax (60, tabViewport.getHeight() - 12));
        tab.repaint();

        statusLabel.setText (juce::String ((int) proc.phrase.notes.size()) + " notes   cursor: bar "
                             + juce::String ((int) (tab.cursor / proc.phrase.barBeats() + 1.0e-9) + 1) + ", beat " + juce::String (std::fmod (tab.cursor + 1.0e-9, proc.phrase.barBeats()) + 1.0, 2),
                             juce::dontSendNotification);

        board.setMarks (marks());
    }

    bool PhrasePanel::wantsOneAtATime() const
    {
        return isShowing() && writeToggle.getToggleState() && ! proc.recordingGuitar.load();
    }

    void PhrasePanel::timerTick()
    {
        playButton.setButtonText (proc.isInternalPlaying() ? "Stop" : "Play");
        if (! tempoBox.isBeingEdited())
            tempoBox.setText (juce::String ((int) std::lround (proc.params.getRawParameterValue (ParamIDs::internalBpm)->load())),
                              juce::dontSendNotification);

        if (proc.isCountingIn())
        {
            juce::String counts;
            for (int i = 1; i <= proc.countInBeat.load(); ++i) counts << (i > 1 ? "  " : "") << i;
            statusLabel.setText ("Count-in:  " + counts + "  ...",
                                 juce::dontSendNotification);
        }
        else if (proc.recordingGuitar.load())
        {
            drainRecording();
            statusLabel.setText (recordStarted ? "Recording... " + juce::String (recorder.notesSoFar()) + " notes so far."
                                               : "Recording... waiting for your first note.", juce::dontSendNotification);
        }
        if (proc.playheadBeat.load() >= 0)
            tab.repaint();
    }

    // -----------------------------------------------------------------------
    juce::MidiFile PhrasePanel::buildMidiFile()
    {
        constexpr int ppq = 960;
        const double bpm = proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();

        juce::MidiMessageSequence seq;
        seq.addEvent (juce::MidiMessage::tempoMetaEvent ((int) (60000000.0 / bpm)), 0);
        seq.addEvent (juce::MidiMessage::timeSignatureMetaEvent (proc.phrase.beatsPerBar, proc.phrase.beatUnit), 0);

        proc.syncSettings();
        for (const auto& e : setupMessages (proc.midiSettings, proc.instrument.numStrings()))
            seq.addEvent (juce::MidiMessage (e.data, e.size), 0);

        for (const auto& e : renderPhrase (proc.phrase, proc.instrument, proc.midiSettings, bpm))
            seq.addEvent (juce::MidiMessage (e.data, e.size), std::round (e.beat * ppq));

        seq.addEvent (juce::MidiMessage::endOfTrack(), proc.phrase.lengthBeats * ppq);
        seq.updateMatchedPairs();

        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);
        file.addTrack (seq);
        return file;
    }

    juce::File PhrasePanel::writeTempMidi()
    {
        auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("GuitarLab-phrase.mid");
        file.deleteFile();
        juce::FileOutputStream out (file);
        if (out.openedOk())
            buildMidiFile().writeTo (out);
        return file;
    }

    // -----------------------------------------------------------------------
    // Export
    // -----------------------------------------------------------------------
    TabExportInfo PhrasePanel::exportInfo (const juce::String& title) const
    {
        TabExportInfo info;
        info.title = title.toStdString();
        info.bpm = proc.currentBpm();
        return info;
    }

    void PhrasePanel::showExportMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "MIDI file (.mid) - for your DAW");
        m.addItem (2, "Text tab (.txt) - e|--3--5--|");
        m.addItem (3, "PDF tab (.pdf) - to print or share");
        m.addItem (7, "Sheet music + tab (.pdf) - notation with the tab under it");
        m.addItem (8, "Sheet music (.pdf) - notation only");
        m.addItem (4, "MusicXML (.musicxml) - MuseScore, Guitar Pro, Sibelius, Finale");
        m.addItem (6, "Guitar Pro 3 (.gp3) - Guitar Pro, TuxGuitar, Songsterr", proc.instrument.numStrings() <= 7);
        m.addSeparator();
        m.addItem (5, "Copy text tab to the clipboard");
        juce::Component::SafePointer<PhrasePanel> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&exportButton), [safe] (int kind)
        {
            if (safe == nullptr || kind == 0) return;
            if (kind == 5)
            {
                juce::SystemClipboard::copyTextToClipboard (juce::String (phraseToTextTab (safe->proc.phrase, safe->proc.instrument,
                                                                                         safe->exportInfo ("Guitar Lab phrase"))));
                safe->statusLabel.setText ("Text tab copied. Paste it anywhere with Ctrl + V.", juce::dontSendNotification);
                return;
            }
            safe->exportAs (kind);
        });
    }

    void PhrasePanel::exportAs (int kind)
    {
        static const char* extensions[] = { "", "mid", "txt", "pdf", "musicxml", "", "gp3", "pdf", "pdf" };
        static const char* what[] = { "", "a MIDI file", "text tab", "a PDF", "MusicXML", "", "a Guitar Pro 3 file", "sheet music", "sheet music" };
        const juce::String ext (extensions[kind]);
        chooser = std::make_unique<juce::FileChooser> ("Save the phrase as " + juce::String (what[kind]),
                                                       juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                           .getChildFile ("GuitarLab phrase." + ext),
                                                       "*." + ext);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, kind, ext] (const juce::FileChooser& fc)
        {
            auto file = fc.getResult();
            if (file == juce::File()) return;
            file = file.withFileExtension (ext);
            const auto info = exportInfo (file.getFileNameWithoutExtension());
            bool ok = false;
            file.deleteFile();
            if (kind == 1)
            {
                juce::FileOutputStream out (file);
                ok = out.openedOk() && buildMidiFile().writeTo (out);
            }
            else
            {
                const std::string data = kind == 2 ? phraseToTextTab (proc.phrase, proc.instrument, info)
                                       : kind == 3 ? phraseToPdf (proc.phrase, proc.instrument, info)
                                       : kind == 6 ? phraseToGuitarPro3 (proc.phrase, proc.instrument, info)
                                       : kind == 7 || kind == 8 ? phraseToSheetMusicPdf (proc.phrase, proc.instrument, info, kind == 7)
                                                   : phraseToMusicXml (proc.phrase, proc.instrument, info);
                juce::FileOutputStream out (file);
                ok = out.openedOk() && out.write (data.data(), data.size());
            }
            statusLabel.setText (ok ? "Saved " + file.getFileName() : juce::String ("Could not save the file."), juce::dontSendNotification);
        });
    }

    // -----------------------------------------------------------------------
    // Selected notes
    // -----------------------------------------------------------------------
    std::vector<int> PhrasePanel::selectedIndices() const
    {
        std::vector<int> out;
        for (int i : tab.selection)
            if (i >= 0 && i < (int) proc.phrase.notes.size()) out.push_back (i);
        if (out.empty() && tab.selected >= 0 && tab.selected < (int) proc.phrase.notes.size())
            out.push_back (tab.selected);
        std::sort (out.begin(), out.end());
        out.erase (std::unique (out.begin(), out.end()), out.end());
        return out;
    }

    void PhrasePanel::selectMatching (const std::vector<NoteEvent>& wanted)
    {
        // Indices change when the phrase is sorted: find the notes again by string, fret and start.
        tab.selection.clear();
        for (const auto& w : wanted)
            for (int i = 0; i < (int) proc.phrase.notes.size(); ++i)
            {
                const auto& n = proc.phrase.notes[(size_t) i];
                if (n.string == w.string && n.fret == w.fret && std::abs (n.start - w.start) < 1e-6 && ! tab.isSelected (i))
                {
                    tab.selection.push_back (i);
                    break;
                }
            }
        tab.selected = tab.selection.empty() ? -1 : tab.selection.front();
        if (tab.selected >= 0) loadControlsFrom (proc.phrase.notes[(size_t) tab.selected]);
        board.setMarks (marks());
        tab.repaint();
    }

    void PhrasePanel::selectAll()
    {
        insertMode = false;
        tab.selection.clear();
        for (int i = 0; i < (int) proc.phrase.notes.size(); ++i) tab.selection.push_back (i);
        tab.selected = tab.selection.empty() ? -1 : 0;
        selectionByHand = true;
        tab.repaint();
        statusLabel.setText (juce::String ((int) tab.selection.size()) + " notes selected.", juce::dontSendNotification);
    }

    void PhrasePanel::copySelection()
    {
        const auto idx = selectedIndices();
        if (idx.empty()) { statusLabel.setText ("Select notes first (click, Ctrl + click, or drag a box).", juce::dontSendNotification); return; }
        clipboard.clear();
        double first = 1e9;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        for (int i : idx)
        {
            auto n = proc.phrase.notes[(size_t) i];
            n.start -= first;
            n.tupletFrom -= first;   // a tuplet goes along with its notes
            clipboard.push_back (n);
        }
        statusLabel.setText ("Copied " + juce::String ((int) clipboard.size()) + " notes. Move the cursor and press Paste.",
                             juce::dontSendNotification);
    }

    void PhrasePanel::deleteSelection()
    {
        auto idx = selectedIndices();
        if (idx.empty()) return;
        pushUndo();
        for (auto it = idx.rbegin(); it != idx.rend(); ++it)
            proc.phrase.notes.erase (proc.phrase.notes.begin() + *it);
        tab.selection.clear();
        tab.selected = -1;
        commit();
    }

    void PhrasePanel::pasteClipboard()
    {
        if (clipboard.empty()) { statusLabel.setText ("Nothing copied yet.", juce::dontSendNotification); return; }
        pushUndo();

        // Notes selected by hand (box drag, Ctrl + click, Ctrl + A): they go, and the paste starts where the first of
        // them started. Otherwise it goes to the cursor.
        if (const auto idx = selectedIndices(); selectionByHand && ! tab.selection.empty() && ! idx.empty())
        {
            double first = 1.0e9;
            for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
            for (auto it = idx.rbegin(); it != idx.rend(); ++it)   // from the back, so the indices stay right
                proc.phrase.notes.erase (proc.phrase.notes.begin() + *it);
            tab.selection.clear();
            tab.selected = -1;
            tab.cursor = first;
        }

        // Chords keep their own (new) group numbers.
        std::map<int, int> groups;
        std::vector<NoteEvent> pasted;
        double end = tab.cursor;
        for (auto n : clipboard)
        {
            n.start += tab.cursor;
            n.tupletFrom += tab.cursor;
            if (n.group >= 0)
            {
                if (! groups.count (n.group)) groups[n.group] = proc.phrase.nextGroup++;
                n.group = groups[n.group];
            }
            end = std::max (end, n.start + n.length);
            pasted.push_back (n);
        }

        // Pasted notes win (one note per string at a time): a note already there that would still ring when a pasted
        // note on its string starts ends there; one that starts inside a pasted note goes.
        auto& notes = proc.phrase.notes;
        std::vector<bool> gone (notes.size(), false);
        for (size_t i = 0; i < notes.size(); ++i)
            for (const auto& p : pasted)
            {
                auto& m = notes[i];
                if (gone[i] || m.string != p.string
                    || m.start >= p.start + p.length - 1.0e-9 || p.start >= m.start + m.length - 1.0e-9)
                    continue;
                if (m.start >= p.start - 1.0e-9) gone[i] = true;
                else cutNote (m, p.start - m.start);
            }
        std::vector<NoteEvent> kept;
        for (size_t i = 0; i < notes.size(); ++i)
            if (! gone[i]) kept.push_back (notes[i]);
        notes = std::move (kept);
        notes.insert (notes.end(), pasted.begin(), pasted.end());
        // Make the phrase long enough.
        for (int bars : { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512 })
            if (bars * proc.phrase.barBeats() >= end || bars == 512) { proc.phrase.lengthBeats = std::max (proc.phrase.lengthBeats, bars * proc.phrase.barBeats()); break; }

        tab.cursor = std::min (end, proc.phrase.lengthBeats - stepBeats());
        commit();
        selectMatching (pasted);
        selectionByHand = false;   // pasting again repeats them after these (it does not replace them)
        statusLabel.setText ("Pasted " + juce::String ((int) pasted.size()) + " notes.", juce::dontSendNotification);
    }

    double PhrasePanel::moveSelection (double beats, bool undoStep)
    {
        const auto idx = selectedIndices();
        if (idx.empty()) return 0.0;
        double first = 1e9;
        for (int i : idx) first = std::min (first, proc.phrase.notes[(size_t) i].start);
        beats = std::max (beats, -first); // not before the start
        if (std::abs (beats) < 1e-9) return 0.0;

        if (undoStep) pushUndo();
        std::vector<NoteEvent> moved;
        for (int i : idx)
        {
            auto& n = proc.phrase.notes[(size_t) i];
            n.start = std::min (n.start + beats, proc.phrase.lengthBeats - 0.05);
            // Moving by one note of the same tuplet keeps it in its group; any other move takes the group along.
            const bool insideGroup = tupletOn() && n.tuplet == tupletBox.getSelectedId()
                                  && std::abs (n.tupletSpan - tupletSpanBeats()) < 1.0e-9 && std::abs (std::abs (beats) - stepBeats()) < 1.0e-9;
            if (n.tuplet >= 2 && ! insideGroup) n.tupletFrom += beats;
            moved.push_back (n);
        }
        // Moved left into the notes before it: those that ended where the selection started (all strings) now end where
        // it starts (the mirror of a longer note pushing the rest right). Notes that rang over it before keep their length.
        if (beats < 0.0)
        {
            const double newFirst = first + beats;
            for (int i = 0; i < (int) proc.phrase.notes.size(); ++i)
                if (auto& m = proc.phrase.notes[(size_t) i]; std::find (idx.begin(), idx.end(), i) == idx.end()
                    && m.start < newFirst - 1.0e-9 && m.start + m.length > newFirst + 1.0e-9 && m.start + m.length <= first + 1.0e-6)
                    cutNote (m, newFirst - m.start);
        }
        commit();
        selectMatching (moved);
        return beats;
    }

    void PhrasePanel::movedNotesWin()
    {
        // Like paste: a note on a moved note's string that still rings when it starts ends there; one that starts
        // inside it goes. Part of the move's undo step.
        auto& notes = proc.phrase.notes;
        const auto idx = selectedIndices();
        std::vector<NoteEvent> moved;
        for (int i : idx) moved.push_back (notes[(size_t) i]);
        std::vector<bool> gone (notes.size(), false);
        for (size_t i = 0; i < notes.size(); ++i)
            if (std::find (idx.begin(), idx.end(), (int) i) == idx.end())
                for (const auto& p : moved)
                {
                    auto& m = notes[i];
                    if (gone[i] || m.string != p.string
                        || m.start >= p.start + p.length - 1.0e-9 || p.start >= m.start + m.length - 1.0e-9)
                        continue;
                    if (m.start >= p.start - 1.0e-9) gone[i] = true;
                    else cutNote (m, p.start - m.start);
                }
        std::vector<NoteEvent> kept;
        for (size_t i = 0; i < notes.size(); ++i)
            if (! gone[i]) kept.push_back (notes[i]);
        notes = std::move (kept);
        commit();
        selectMatching (moved);
    }

    void PhrasePanel::scaleSelection (double ratio)
    {
        // The selected notes (and the rest of their chords) play "ratio" times as long, from where the selection starts:
        // half the Step = twice as fast. The notes after the selection move along: no overlap, no gap.
        auto idx = selectedIndices();
        auto& notes = proc.phrase.notes;
        for (size_t k = 0, count = idx.size(); k < count; ++k)
            if (const int group = notes[(size_t) idx[k]].group; group >= 0)
                for (int i = 0; i < (int) notes.size(); ++i)
                    if (notes[(size_t) i].group == group && std::find (idx.begin(), idx.end(), i) == idx.end())
                        idx.push_back (i);
        if (idx.empty() || std::abs (ratio - 1.0) < 1.0e-9) return;

        double from = 1.0e9, to = 0.0;
        std::map<int, double> chordStart;   // a strummed chord keeps its strum: it moves by its first note
        for (int i : idx)
        {
            const auto& n = notes[(size_t) i];
            from = std::min (from, n.start);
            to = std::max (to, n.start + n.length);
            if (n.group >= 0) chordStart[n.group] = chordStart.count (n.group) ? std::min (chordStart[n.group], n.start) : n.start;
        }
        const double shift = (to - from) * (ratio - 1.0);

        pushUndo();
        std::vector<NoteEvent> changed;
        double end = 0.0;
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            auto& n = notes[(size_t) i];
            if (std::find (idx.begin(), idx.end(), i) != idx.end())
            {
                const double anchor = n.group >= 0 ? chordStart[n.group] : n.start;
                n.start = from + (anchor - from) * ratio + (n.start - anchor);
                n.length *= ratio;
                if (n.tuplet >= 2) { n.tupletFrom = from + (n.tupletFrom - from) * ratio; n.tupletSpan *= ratio; }
                changed.push_back (n);
            }
            else if (n.start >= to - 1.0e-9)
            {
                n.start += shift;
                if (n.tuplet >= 2) n.tupletFrom += shift;
            }
            end = std::max (end, n.start + n.length);
        }
        if (end > proc.phrase.lengthBeats)   // longer than the phrase: it grows (whole bars, up to 512)
            proc.phrase.lengthBeats = std::min (512 * proc.phrase.barBeats(), std::ceil (end / proc.phrase.barBeats() - 1.0e-9) * proc.phrase.barBeats());
        commit();
        selectMatching (changed);
        selectionByHand = true;
        statusLabel.setText ("The selection now plays " + juce::String (ratio, 2) + " times as long ("
                             + (ratio < 1.0 ? "faster" : "slower") + "); the notes after it moved along. Ctrl + Z takes it back.",
                             juce::dontSendNotification);
    }

    void PhrasePanel::lengthenSelection (double beats, bool undoStep)
    {
        // Only the selected notes: each note of a chord has its own length (select the whole chord to change it all).
        const auto idx = selectedIndices();
        if (idx.empty())
        {
            statusLabel.setText ("Select a note first (click it; drag a box over a chord to change all its notes).", juce::dontSendNotification);
            return;
        }
        auto& notes = proc.phrase.notes;

        if (undoStep) pushUndo();   // a length drag on the tab view makes one undo step for the whole drag
        std::vector<NoteEvent> changed;
        double end = 0.0;
        // One note per string: a note that would grow into the next note on its string pushes that note and everything
        // after it (all strings) to the right, as far as it grows past it.
        double push = 0.0, pushFrom = 1.0e9;
        for (int i : idx)
        {
            const auto& n = notes[(size_t) i];
            double room = 1.0e9;
            for (const auto& m : notes)
                if (m.string == n.string && m.start > n.start + 1.0e-9) room = std::min (room, m.start - n.start);
            if (beats > 0.0 && n.length + beats > room + 1.0e-9)
            {
                push = std::max (push, n.length + beats - std::max (n.length, room));
                pushFrom = std::min (pushFrom, n.start + room);
            }
        }
        if (push > 0.0) makeRoom (pushFrom, push);
        const bool blocked = push > 0.0;

        for (int i : idx)
        {
            auto& n = notes[(size_t) i];
            // Never shorter than a 64th (a tuplet note: one of its own units).
            const double shortest = n.tuplet >= 2 && n.tupletSpan > 0.0 ? n.tupletSpan / n.tuplet : 0.0625;
            n.length = std::max (shortest, n.length + beats);
            end = std::max (end, n.start + n.length);
            changed.push_back (n);
        }
        if (end > proc.phrase.lengthBeats)   // longer than the phrase: it grows (whole bars, up to 512)
            proc.phrase.lengthBeats = std::min (512 * proc.phrase.barBeats(), std::ceil (end / proc.phrase.barBeats() - 1.0e-9) * proc.phrase.barBeats());
        commit();
        selectMatching (changed);
        const auto& shown = changed.front();
        auto count = [] (double v) { return std::abs (v - std::round (v)) < 1.0e-6 ? juce::String ((int) std::lround (v)) : juce::String (v, 2); };
        const juce::String units = shown.tuplet >= 2 && shown.tupletSpan > 0.0
            ? count (shown.length / (shown.tupletSpan / shown.tuplet)) + " notes of its " + juce::String (shown.tuplet) + "-tuplet"
            : count (shown.length * 64.0) + " 64ths";
        statusLabel.setText ("Length: " + juce::String (shown.length, 4) + " beats (" + units + ")"
                             + (blocked ? "   (the notes after it moved " + count (push * 64.0) + " 64ths later, on all strings)" : juce::String()),
                             juce::dontSendNotification);
    }

    void PhrasePanel::setSelectionFret (int fret, bool undoStep)
    {
        // Every selected note goes to this fret on its own string; a slide keeps its distance (8/10 -> 3/5).
        const auto idx = selectedIndices();
        if (idx.empty()) return;
        if (undoStep) pushUndo();
        auto& notes = proc.phrase.notes;
        // Slides into their own target note ("10/" + "12"): afterwards they aim at that note's (new) fret.
        std::vector<std::pair<size_t, size_t>> slides;   // sliding note, its target
        for (size_t i = 0; i < notes.size(); ++i)
            if (notes[i].slide == SlideType::SlideTo && slideTargetFollows (proc.phrase, notes[i]))
                for (size_t t = 0; t < notes.size(); ++t)
                    if (notes[t].string == notes[i].string && notes[t].fret == notes[i].slideToFret
                        && std::abs (notes[t].start - (notes[i].start + notes[i].length)) < 1.0e-3)
                        slides.push_back ({ i, t });
        std::vector<NoteEvent> changed;
        for (int i : idx)
        {
            auto& n = notes[(size_t) i];
            n.slideToFret = juce::jlimit (0, kNumFrets, n.slideToFret + fret - n.fret);
            n.fret = fret;
        }
        for (auto [i, t] : slides) notes[i].slideToFret = notes[t].fret;
        for (int i : idx) changed.push_back (notes[(size_t) i]);
        commit();
        selectMatching (changed);
        selectionByHand = true;
        statusLabel.setText ("Fret " + juce::String (fret) + " on " + juce::String ((int) changed.size()) + (changed.size() == 1 ? " note" : " notes")
                             + ". Type two digits quickly for frets 10 to 24.", juce::dontSendNotification);
    }

    void PhrasePanel::transposeSelection (int semitones)
    {
        const auto idx = selectedIndices();
        if (idx.empty()) return;
        for (int i : idx)
        {
            const int f = proc.phrase.notes[(size_t) i].fret + semitones;
            if (f < 0 || f > kNumFrets) { statusLabel.setText ("Cannot move past the nut or fret 24.", juce::dontSendNotification); return; }
        }
        pushUndo();
        std::vector<NoteEvent> moved;
        for (int i : idx)
        {
            auto& n = proc.phrase.notes[(size_t) i];
            n.fret += semitones;
            n.slideToFret = juce::jlimit (0, kNumFrets, n.slideToFret + semitones);
            moved.push_back (n);
        }
        commit();
        selectMatching (moved);
    }

    bool PhrasePanel::moveSelectionString (int direction, bool undoStep, bool samePitch)
    {
        const auto idx = selectedIndices();
        if (idx.empty()) return false;
        const auto& tuning = proc.instrument.tuning();
        for (int i : idx)
        {
            const auto& n = proc.phrase.notes[(size_t) i];
            const int s = n.string + direction;
            const int f = s < 0 || s >= proc.instrument.numStrings() ? -1
                        : samePitch ? n.fret + tuning[(size_t) n.string] - tuning[(size_t) s] : n.fret;
            if (f < 0 || f > kNumFrets) { statusLabel.setText ("That note cannot be played on the next string.", juce::dontSendNotification); return false; }
        }
        if (undoStep) pushUndo();
        std::vector<NoteEvent> moved;
        for (int i : idx)
        {
            auto& n = proc.phrase.notes[(size_t) i];
            const int s = n.string + direction;
            const int shift = samePitch ? tuning[(size_t) n.string] - tuning[(size_t) s] : 0;
            n.fret += shift;
            n.slideToFret = juce::jlimit (0, kNumFrets, n.slideToFret + shift);
            n.string = s;
            moved.push_back (n);
        }
        commit();
        selectMatching (moved);
        return true;
    }

    bool PhrasePanel::handleKey (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        const bool ctrl = mods.isCommandDown() || mods.isCtrlDown();
        const int code = k.getKeyCode();
        if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
        {
            // Write mode: notes you selected (click, box drag, Ctrl + A) go; else one step back, like Backspace in text.
            if (writeToggle.getToggleState() && ! (selectionByHand && ! tab.selection.empty())) deleteStepBack();
            else deleteSelection();
            return true;
        }
        if (ctrl && (code == 'C' || code == 'c')) { copySelection(); return true; }
        if (ctrl && (code == 'X' || code == 'x')) { copySelection(); deleteSelection(); return true; }
        if (ctrl && (code == 'V' || code == 'v')) { pasteClipboard(); return true; }
        if (ctrl && (code == 'A' || code == 'a')) { selectAll(); return true; }
        if (ctrl && (code == 'Z' || code == 'z')) { undo(); return true; }
        if (k == juce::KeyPress::returnKey && writeToggle.getToggleState()) { nextStep(); return true; }
        // Digits with notes selected by hand: they all go to that fret (two digits typed quickly = 10 .. 24).
        if (const auto ch = k.getTextCharacter(); ch >= '0' && ch <= '9' && ! ctrl && ! mods.isAltDown()
            && selectionByHand && ! tab.selection.empty())
        {
            const int digit = (int) (ch - '0');
            const auto now = juce::Time::getMillisecondCounter();
            const bool second = now - fretTypedAt < 800 && fretTyped >= 1 && fretTyped * 10 + digit <= kNumFrets;
            fretTyped = second ? fretTyped * 10 + digit : digit;
            fretTypedAt = now;
            setSelectionFret (fretTyped, ! second);   // the second digit is part of the first one's undo step
            return true;
        }
        // Digits with the cursor on a string (an empty place clicked): a note with that fret there, the cursor moves on.
        if (const auto ch = k.getTextCharacter(); ch >= '0' && ch <= '9' && ! ctrl && ! mods.isAltDown()
            && tab.cursorString >= 0 && tab.cursorString < proc.instrument.numStrings())
        {
            const int digit = (int) (ch - '0');
            const auto now = juce::Time::getMillisecondCounter();
            auto& notes = proc.phrase.notes;
            const auto typed = std::find_if (notes.begin(), notes.end(), [this] (const NoteEvent& m)
                { return m.string == typedNote.string && m.fret == typedNote.fret && std::abs (m.start - typedNote.start) < 1.0e-9; });
            if (now - fretTypedAt < 800 && typed != notes.end() && typed->fret >= 1 && typed->fret * 10 + digit <= kNumFrets)
            {
                typed->fret = typed->fret * 10 + digit;   // the second digit: 1 then 2 = 12 (the same note, same undo step)
                typedNote = *typed;
                commit();
                selectMatching ({ typedNote });
            }
            else
            {
                writeNote ({ tab.cursorString, digit });
                if (tab.selected >= 0 && tab.selected < (int) notes.size()) typedNote = notes[(size_t) tab.selected];
            }
            fretTypedAt = now;
            // Hear it.
            proc.liveNoteOn (typedNote.string, typedNote.fret);
            juce::Component::SafePointer<PhrasePanel> safe (this);
            juce::Timer::callAfterDelay (350, [safe, s = typedNote.string] { if (safe != nullptr) safe->proc.liveNoteOff (s); });
            return true;
        }
        if (k.getTextCharacter() == '/' && writeToggle.getToggleState())  { armSlide (1); return true; }
        if (k.getTextCharacter() == '\\' && writeToggle.getToggleState()) { armSlide (-1); return true; }
        if ((code == 'B' || code == 'b') && ! ctrl && writeToggle.getToggleState()) { armBend (mods.isShiftDown() ? -1 : 1); return true; }
        if ((code == 'Q' || code == 'q') && ! ctrl) { quarterBend (mods.isShiftDown() ? -1 : 1); return true; }
        if ((code == 'T' || code == 't') && ! ctrl) { tapTempo(); return true; }
        // A / D are held while clicking (hammer-on / pull-off, see writeNote): taken here so the DAW does not get them.
        if ((code == 'A' || code == 'a' || code == 'D' || code == 'd') && ! ctrl && writeToggle.getToggleState()) return true;
        if (code == juce::KeyPress::leftKey && ctrl)  { stepLength (-1); return true; }
        if (code == juce::KeyPress::rightKey && ctrl) { stepLength (1); return true; }
        if (code == juce::KeyPress::leftKey)  { nudgeSelection (-1, mods); return true; }
        if (code == juce::KeyPress::rightKey) { nudgeSelection (1, mods); return true; }
        if (code == juce::KeyPress::upKey)    { if (mods.isShiftDown()) moveSelectionString (-1); else transposeSelection (1); return true; }
        if (code == juce::KeyPress::downKey)  { if (mods.isShiftDown()) moveSelectionString (1); else transposeSelection (-1); return true; }
        return false;
    }

    void PhrasePanel::setZoom (float factor, double anchorBeat, int anchorOffset)
    {
        if (factor <= 0.0f)
        {
            // Fit: the whole phrase in the window
            const float fit = (tabViewport.getWidth() - kTabLeft * 2) / (float) std::max (1.0, proc.phrase.lengthBeats);
            zoom = std::max (0.02f, fit / kPxPerBeat);
        }
        else
            zoom = juce::jlimit (0.02f, 40.0f, factor);
        autoFit = false;

        // Buttons: keep the cursor in view. Ctrl + wheel: the view edge on the mouse's half stays where it is (mouse in the
        // left half: the left edge; right half: the right edge).
        const double cursorBeat = tab.cursor, oldPx = tab.pxPerBeat;
        const int viewW = tabViewport.getWidth(), oldViewX = tabViewport.getViewPositionX();
        const double leftBeat = anchorBeat - anchorOffset / oldPx, rightBeat = anchorBeat + (viewW - anchorOffset) / oldPx;
        refresh();
        auto xOf = [this] (double beat) { return (int) std::lround (kTabLeft + beat * tab.pxPerBeat); };
        int x = xOf (cursorBeat) - viewW / 2;
        if (anchorBeat >= 0.0)
            x = anchorOffset < viewW / 2 ? (oldViewX == 0 ? 0 : xOf (leftBeat)) : xOf (rightBeat) - viewW;
        tabViewport.setViewPosition (std::max (0, x), 0);
    }

    void PhrasePanel::updateLoopButton()
    {
        loopToggle.setToggleState (proc.loopEnd.load() > proc.loopStart.load(), juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    void PhrasePanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::background);
        // The command bar (play, record, edit, export) on a strip of its own, apart from the writing settings.
        g.setColour (theme::panel);
        g.fillRoundedRectangle (commandArea.toFloat(), 6.0f);
        g.setColour (theme::outline);
        g.drawRoundedRectangle (commandArea.toFloat().reduced (0.5f), 6.0f, 1.0f);
    }

    void PhrasePanel::resized()
    {
        auto r = getLocalBounds().reduced (6);
        auto row = [&r] { auto x = r.removeFromTop (26); r.removeFromTop (4); return x; };
        auto put = [] (juce::Rectangle<int>& x, juce::Component& c, int w) { c.setBounds (x.removeFromLeft (w)); x.removeFromLeft (4); };

        // The command bar: playing and recording, then editing, then getting the phrase out. Groups are set apart.
        commandArea = r.removeFromTop (2 * 26 + 4 + 8);
        r.removeFromTop (6);
        auto bar = commandArea.reduced (6, 4);
        auto gap = [] (juce::Rectangle<int>& x) { x.removeFromLeft (16); };

        auto t1 = bar.removeFromTop (26);
        bar.removeFromTop (4);
        put (t1, playButton, 70);      put (t1, playFromCursorToggle, 98); put (t1, recordButton, 112);    put (t1, countInToggle, 88);
        put (t1, loopToggle, 104);     put (t1, metronomeToggle, 98);  put (t1, tempoBox, 40); put (t1, tapButton, 44);
        gap (t1);
        put (t1, exportButton, 100);   put (t1, dragArea, 120);        put (t1, toReharmButton, 110);

        auto t2 = bar.removeFromTop (26);
        put (t2, undoButton, 60);      put (t2, clearButton, 60);
        gap (t2);
        put (t2, deleteButton, 90);    put (t2, cutButton, 44);        put (t2, copyButton, 50);   put (t2, pasteButton, 52);
        gap (t2);
        put (t2, editLabel, 66);
        put (t2, earlierButton, 28);   put (t2, laterButton, 28);      put (t2, pitchUpButton, 32); put (t2, pitchDownButton, 32);
        put (t2, shorterButton, 62);   put (t2, longerButton, 58);
        gap (t2);
        put (t2, zoomLabel, 44);       put (t2, zoomOutButton, 28);    put (t2, zoomInButton, 28); put (t2, zoomFitButton, 40);
        gap (t2);
        statusLabel.setBounds (t2.getWidth() < 250 ? t1 : t2);

        // The writing settings.
        auto a = row();
        put (a, writeToggle, 110);
        put (a, stepLabel, 40);        put (a, stepBox, 80);
        put (a, tupletLabel, 48);      put (a, tupletBox, 76);  put (a, tupletSpanBox, 96);
        put (a, techniqueLabel, 72);   put (a, techniqueBox, 150);
        put (a, velLabel, 60);         put (a, velocity, 170);

        auto b = row();
        put (b, bendUpButton, 92);     put (b, bendDownButton, 110);   put (b, bendQuarterButton, 76);
        put (b, slideUpButton, 92);    put (b, slideDownButton, 104);  put (b, slidePickToggle, 80);
        // Vibrato: after the bends and slides when there is room, else on a row of its own.
        juce::Rectangle<int> v;
        auto* vibratoRow = &b;
        if (b.getWidth() < 74 + 82 + 200 + 170 + 64 + 5 * 4) { v = row(); vibratoRow = &v; }
        put (*vibratoRow, vibratoToggle, 74);  put (*vibratoRow, vibShapeBox, 82);
        put (*vibratoRow, vibDepth, 200);      put (*vibratoRow, vibRate, 170);  put (*vibratoRow, vibSyncBox, 64);
        // Let ring and Tremolo: after the vibrato when there is room, else with the settings below.
        const bool ringHere = vibratoRow->getWidth() >= 12 + 80 + 56 + 76 + 3 * 4;
        if (ringHere)
        {
            vibratoRow->removeFromLeft (12);
            put (*vibratoRow, letRingToggle, 80);
            put (*vibratoRow, tremoloLabel, 56); put (*vibratoRow, tremoloBox, 76);
        }
        auto c = row();

        put (c, strumDownToggle, 100);
        put (c, strumLabel, 44);       put (c, strumMs, 150);
        put (c, chordButton, 90);
        put (c, directionBox, 120);    put (c, nextStepButton, 76);
        // Pick, phrase length, Time and Key: on this row when there is room, else on a row of their own (small windows).
        juce::Rectangle<int> d;
        auto* settings = &c;
        if (c.getWidth() < 12 + (ringHere ? 0 : 80 + 56 + 76 + 3 * 4) + 32 + 76 + 52 + 90 + 34 + 66 + 28 + 120 + 40 + 80 + 10 * 4)
        {
            d = row();
            settings = &d;
        }
        else c.removeFromLeft (12);
        if (! ringHere)
        {
            put (*settings, letRingToggle, 80);
            put (*settings, tremoloLabel, 56); put (*settings, tremoloBox, 76);
        }
        put (*settings, pickLabel, 32);  put (*settings, pickBox, 76);
        put (*settings, snapLabel, 40);  put (*settings, snapBox, 80);
        put (*settings, barsLabel, 52);  put (*settings, barsBox, 90);
        put (*settings, timeLabel, 34);  put (*settings, timeBox, 66);
        put (*settings, keyLabel, 28);   put (*settings, keyBox, 120);

        auto e = r.removeFromTop (kIdeasHeight);
        r.removeFromTop (4);
        auto buttons = e.removeFromLeft (330).withTrimmedTop (18);
        auto top = buttons.removeFromTop (24);
        recommendButton.setBounds (top.removeFromLeft (100));
        top.removeFromLeft (4);
        shuffleButton.setBounds (top.removeFromLeft (76));
        top.removeFromLeft (4);
        chordStepBox.setBounds (top);
        buttons.removeFromTop (4);
        auto bottom = buttons.removeFromTop (24);
        spiceLabel.setBounds (bottom.removeFromLeft (40));
        spice.setBounds (bottom.removeFromLeft (110));
        bottom.removeFromLeft (4);
        prevShapeButton.setBounds (bottom.removeFromLeft (24));
        bottom.removeFromLeft (2);
        nextShapeButton.setBounds (bottom.removeFromLeft (24));
        bottom.removeFromLeft (4);
        tonnetzToggle.setBounds (bottom);

        tonnetz.setVisible (tonnetzToggle.getToggleState());
        if (tonnetzToggle.getToggleState())
        {
            tonnetz.setBounds (r.removeFromBottom (kTonnetzHeight));
            r.removeFromBottom (4);
        }

        e.removeFromLeft (4);
        ideaStrip.setBounds (e);

        tabViewport.setBounds (r);
        refresh();
        if (restoreViewX >= 0 && tabViewport.getWidth() > 0)
        {
            tabViewport.setViewPosition (restoreViewX, 0);
            restoreViewX = -1;
        }
    }
}
