#include "UI/TonnetzView.h"

#include <cmath>

namespace gl
{
    namespace
    {
        constexpr float kRowHeight = 0.866f;   // the height of an equal-sided triangle with side 1

        bool sameCell (const TonnetzCell& a, const TonnetzCell& b)
        {
            return a.fifths == b.fifths && a.thirds == b.thirds && a.major == b.major;
        }
    }

    void TonnetzView::layout()
    {
        // The triangles get as big as the height allows; the width decides how many columns there are.
        const auto area = getLocalBounds().toFloat().withTrimmedTop ((float) kTitle + 4.0f).reduced (12.0f, 12.0f);
        const int rows = tMax - tMin;
        unit = std::min (90.0f, area.getHeight() / (rows * kRowHeight));
        const int columns = std::max (6, (int) (area.getWidth() / unit - rows * 0.5f));
        fMin = -(columns / 2);
        fMax = fMin + columns;
        const float width = (columns + rows * 0.5f) * unit;
        origin = { area.getX() + (area.getWidth() - width) * 0.5f, area.getBottom() };
    }

    juce::Point<float> TonnetzView::pointAt (int fifths, int thirds) const
    {
        // One step right = a fifth; one step up = a major third (half a step to the right, one row up).
        return { origin.x + (float) (fifths - fMin) * unit + (float) (thirds - tMin) * unit * 0.5f,
                 origin.y - (float) (thirds - tMin) * unit * kRowHeight };
    }

    juce::Path TonnetzView::triangle (const TonnetzCell& c) const
    {
        juce::Path p;
        if (c.major)
            p.addTriangle (pointAt (c.fifths, c.thirds), pointAt (c.fifths + 1, c.thirds), pointAt (c.fifths, c.thirds + 1));
        else
            p.addTriangle (pointAt (c.fifths + 1, c.thirds), pointAt (c.fifths, c.thirds + 1), pointAt (c.fifths + 1, c.thirds + 1));
        return p;
    }

    juce::Point<float> TonnetzView::centre (const TonnetzCell& c) const
    {
        return c.major ? (pointAt (c.fifths, c.thirds) + pointAt (c.fifths + 1, c.thirds) + pointAt (c.fifths, c.thirds + 1)) / 3.0f
                       : (pointAt (c.fifths + 1, c.thirds) + pointAt (c.fifths, c.thirds + 1) + pointAt (c.fifths + 1, c.thirds + 1)) / 3.0f;
    }

    std::vector<TonnetzCell> TonnetzView::allCells() const
    {
        std::vector<TonnetzCell> cells;
        for (int f = fMin; f < fMax; ++f)
            for (int t = tMin; t < tMax; ++t)
                for (bool major : { true, false })
                    cells.push_back ({ f, t, major });
        return cells;
    }

    std::optional<TonnetzCell> TonnetzView::cellAt (juce::Point<float> p) const
    {
        for (const auto& c : allCells())
            if (triangle (c).contains (p))
                return c;
        return std::nullopt;
    }

    std::vector<std::pair<TonnetzCell, int>> TonnetzView::placedPath() const
    {
        std::vector<std::pair<TonnetzCell, int>> placed;
        auto previous = getLocalBounds().toFloat().getCentre();
        for (int i = 0; i < (int) path.size(); ++i)
        {
            const auto triad = tonnetzTriad (path[(size_t) i]);
            if (! triad)
                continue;
            const auto cells = tonnetzCells (*triad, fMin, fMax, tMin, tMax);
            if (cells.empty())
                continue;
            const auto best = *std::min_element (cells.begin(), cells.end(), [&] (const TonnetzCell& a, const TonnetzCell& b)
                                                 { return centre (a).getDistanceFrom (previous) < centre (b).getDistanceFrom (previous); });
            placed.push_back ({ best, i });
            previous = centre (best);
        }
        return placed;
    }

    // -----------------------------------------------------------------------
    void TonnetzView::paint (juce::Graphics& g)
    {
        g.fillAll (theme::panel);
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText ("Tonnetz - each triangle is a chord (up = major, down = minor); touching triangles share 2 notes. "
                    "The line is your progression, blue = the ideas. Click to hear, double-click to add.",
                    getLocalBounds().removeFromTop (kTitle).withTrimmedLeft (6), juce::Justification::centredLeft, true);

        // The key's own chords are a little lighter.
        std::vector<Chord> inKey;
        for (int d = 0; d < 7; ++d)
            if (auto t = tonnetzTriad (key.diatonicChord (d, false))) inKey.push_back (*t);

        const auto placed = placedPath();
        std::vector<TonnetzCell> ideaCells;
        const auto lastCentre = placed.empty() ? getLocalBounds().toFloat().getCentre() : centre (placed.back().first);
        for (const auto& idea : ideas)
            if (const auto triad = tonnetzTriad (idea))
                if (const auto cells = tonnetzCells (*triad, fMin, fMax, tMin, tMax); ! cells.empty())
                    ideaCells.push_back (*std::min_element (cells.begin(), cells.end(), [&] (const TonnetzCell& a, const TonnetzCell& b)
                                         { return centre (a).getDistanceFrom (lastCentre) < centre (b).getDistanceFrom (lastCentre); }));

        for (const auto& c : allCells())
        {
            const Chord chord = tonnetzChordAt (c);
            const bool own = std::find (inKey.begin(), inKey.end(), chord) != inKey.end();
            const bool onPath = std::any_of (placed.begin(), placed.end(), [&] (const auto& p) { return sameCell (p.first, c); });
            const bool idea = std::any_of (ideaCells.begin(), ideaCells.end(), [&] (const TonnetzCell& x) { return sameCell (x, c); });
            const bool hover = hovered && sameCell (*hovered, c);
            const auto shape = triangle (c);

            g.setColour (onPath ? theme::accent.withAlpha (0.35f) : idea ? theme::chordTone.withAlpha (0.22f)
                                : own ? theme::panelLight.brighter (0.15f) : theme::panelLight.darker (0.25f));
            g.fillPath (shape);
            g.setColour (hover ? theme::text : theme::outline);
            g.strokePath (shape, juce::PathStrokeType (hover ? 2.0f : 1.0f));
            if (idea)
            {
                g.setColour (theme::chordTone);
                g.strokePath (shape, juce::PathStrokeType (2.5f));
            }

            g.setColour (onPath || idea || hover ? theme::text : theme::textDim);
            g.setFont (juce::FontOptions (unit > 55.0f ? 12.5f : 10.5f, onPath || idea ? juce::Font::bold : juce::Font::plain));
            g.drawText (juce::String (chordNameInKey (chord, key)), juce::Rectangle<float> (unit * 0.8f, 16.0f).withCentre (centre (c)),
                        juce::Justification::centred, false);
        }

        // The progression as one line, with its steps numbered.
        if (! placed.empty())
        {
            juce::Path line;
            line.startNewSubPath (centre (placed.front().first));
            for (size_t k = 1; k < placed.size(); ++k)
                line.lineTo (centre (placed[k].first));
            g.setColour (theme::accent);
            g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            for (size_t k = 0; k < placed.size(); ++k)
            {
                const auto p = centre (placed[k].first).translated (0.0f, unit * 0.2f);
                g.setColour (theme::accent);
                g.fillEllipse (juce::Rectangle<float> (15.0f, 15.0f).withCentre (p));
                g.setColour (theme::onAccent);
                g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
                g.drawText (juce::String (placed[k].second + 1), juce::Rectangle<float> (15.0f, 15.0f).withCentre (p), juce::Justification::centred, false);
            }
        }

        // The notes at the corners.
        for (int f = fMin; f <= fMax; ++f)
            for (int t = tMin; t <= tMax; ++t)
            {
                const auto p = pointAt (f, t);
                if (! getLocalBounds().toFloat().contains (p)) continue;
                const auto dot = juce::Rectangle<float> (18.0f, 18.0f).withCentre (p);
                g.setColour (theme::background);
                g.fillEllipse (dot);
                g.setColour (theme::textDim);
                g.drawEllipse (dot, 1.0f);
                g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                g.drawText (juce::String (noteNameInKey (tonnetzNote (f, t), key)), dot, juce::Justification::centred, false);
            }
    }

    void TonnetzView::mouseDown (const juce::MouseEvent& e)
    {
        if (const auto c = cellAt (e.position); c && onClick)
            onClick (tonnetzChordAt (*c));
    }

    void TonnetzView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (const auto c = cellAt (e.position); c && onDoubleClick)
            onDoubleClick (tonnetzChordAt (*c));
    }

    void TonnetzView::mouseMove (const juce::MouseEvent& e)
    {
        const auto c = cellAt (e.position);
        if (c.has_value() != hovered.has_value() || (c && ! sameCell (*c, *hovered)))
        {
            hovered = c;
            repaint();
        }
    }

    void TonnetzView::mouseExit (const juce::MouseEvent&)
    {
        if (! hovered) return;
        hovered.reset();
        repaint();
    }

    juce::String TonnetzView::getTooltip()
    {
        const auto c = cellAt (getMouseXYRelative().toFloat());
        if (! c)
            return "Tonnetz (\"tone network\")\nThe 12 notes on a grid: one step right = up a fifth, one step up-right = up a "
                   "major third. Every major chord is a triangle pointing up, every minor chord one pointing down.\n"
                   "Two triangles that touch share two notes, so moving between them sounds smooth. The three moves across "
                   "a side are P (C <-> Cm), R (C <-> Am) and L (C <-> Em). Two or three steps (C -> Ab, C -> E) are the "
                   "surprising moves of film music.\nThe yellow line is your progression; blue triangles are Recommend's ideas.";

        const Chord chord = tonnetzChordAt (*c);
        juce::StringArray notes;
        for (auto pc : chord.pitchClasses()) notes.add (juce::String (noteNameInKey (pc, key)));
        juce::String tip = juce::String (chordNameInKey (chord, key)) + "\nNotes: " + notes.joinIntoString (" ");
        if (! path.empty())
        {
            const auto& last = path.back();
            if (const auto moves = tonnetzMoves (last, chord, 6))
                tip << "\nFrom " << juce::String (chordNameInKey (last, key)) << ": "
                    << (moves->empty() ? juce::String ("the same triangle")
                                       : juce::String ((int) moves->size()) + (moves->size() == 1 ? " step (" : " steps (")
                                         + juce::String (tonnetzMovesText (*moves)) + ")");
        }
        return tip + "\nClick to hear it, double-click to add it to the progression.";
    }
}
