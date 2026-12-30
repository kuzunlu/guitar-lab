#include "UI/TonnetzView.h"

#include <cmath>
#include <map>
#include <tuple>

namespace gl
{
    namespace
    {
        constexpr float kRowHeight = 0.866f;   // the height of an equal-sided triangle with side 1

        bool sameCell (const TonnetzCell& a, const TonnetzCell& b)
        {
            return a.fifths == b.fifths && a.thirds == b.thirds && a.major == b.major;
        }

        // The heat colours: how far a triangle is from the last chord in P/L/R steps.
        const juce::Colour kSmooth = theme::good, kSurprising = theme::root, kWild = theme::bad;
        const juce::Colour kHexatonic { 0xffb58cff }, kOctatonic { 0xff3fd0c9 };

        juce::Colour heatColour (int steps)
        {
            return steps <= 1 ? kSmooth : steps == 2 ? kSurprising : kWild;
        }

        // The band of steps the Spice slider lights up: 1 (smooth), 2 (surprising) or 3 and more (wild).
        int spiceBand (double spice)
        {
            return spice < 1.0 / 3.0 ? 1 : spice < 2.0 / 3.0 ? 2 : 3;
        }

        juce::String heatText (int steps)
        {
            return steps <= 1 ? "smooth (shares 2 notes)" : steps == 2 ? "surprising (a film-music move)" : "a wild jump";
        }
    }

    void TonnetzView::layout()
    {
        // The triangles get as big as the height allows; the width decides how many columns there are.
        const auto area = getLocalBounds().toFloat().withTrimmedTop ((float) kTitle + 4.0f).withTrimmedBottom ((float) kLegend).reduced (12.0f, 12.0f);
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

    std::optional<TonnetzView::Placed> TonnetzView::place (const Chord& chord, juce::Point<float> near) const
    {
        // `near` in grid units (the reverse of pointAt).
        const double t = (origin.y - near.y) / (unit * kRowHeight) + tMin;
        const double f = (near.x - origin.x - (t - tMin) * unit * 0.5) / unit + fMin;
        Placed p;
        p.chord = chord;
        p.points = tonnetzShape (chord, fMin, fMax, tMin, tMax, f, t);
        if (p.points.empty())
            return std::nullopt;
        for (const auto& c : tonnetzFilled (p.points))
            if (c.fifths >= fMin && c.fifths < fMax && c.thirds >= tMin && c.thirds < tMax)
                p.cells.push_back (c);

        juce::Point<float> sum;
        for (const auto& q : p.points) sum += pointAt (q.fifths, q.thirds);
        p.at = sum / (float) p.points.size();
        if (const auto triad = tonnetzTriad (chord))
        {
            for (const auto& c : p.cells)
                if (tonnetzChordAt (c) == *triad) p.triadCell = c;
            if (! p.triadCell) p.triadCell = nearestCell (*triad, p.at);
            if (p.triadCell) p.at = centre (*p.triadCell);
        }
        return p;
    }

    std::vector<TonnetzView::Placed> TonnetzView::placedPath() const
    {
        std::vector<Placed> placed;
        auto previous = getLocalBounds().toFloat().getCentre();
        for (int i = 0; i < (int) path.size(); ++i)
            if (auto p = place (path[(size_t) i], previous))
            {
                p->index = i;
                previous = p->at;
                placed.push_back (*p);
            }
        return placed;
    }

    std::optional<TonnetzCell> TonnetzView::nearestCell (const Chord& chord, juce::Point<float> to) const
    {
        const auto cells = tonnetzCells (chord, fMin, fMax, tMin, tMax);
        if (cells.empty())
            return std::nullopt;
        return *std::min_element (cells.begin(), cells.end(), [&] (const TonnetzCell& a, const TonnetzCell& b)
                                  { return centre (a).getDistanceFrom (to) < centre (b).getDistanceFrom (to); });
    }

    std::optional<TonnetzCell> TonnetzView::neighbourWith (const TonnetzCell& c, const Chord& chord) const
    {
        // Up at (f, t) touches down (f, t), (f, t-1) and (f-1, t); down at (f, t) touches up (f, t), (f+1, t) and (f, t+1).
        const std::vector<TonnetzCell> around = c.major
            ? std::vector<TonnetzCell> { { c.fifths, c.thirds, false }, { c.fifths, c.thirds - 1, false }, { c.fifths - 1, c.thirds, false } }
            : std::vector<TonnetzCell> { { c.fifths, c.thirds, true }, { c.fifths + 1, c.thirds, true }, { c.fifths, c.thirds + 1, true } };
        for (const auto& n : around)
            if (n.fifths >= fMin && n.fifths < fMax && n.thirds >= tMin && n.thirds < tMax && tonnetzChordAt (n) == chord)
                return n;
        return std::nullopt;
    }

    juce::Path TonnetzView::cycleLine (const TonnetzCell& from, char other) const
    {
        // Walk P, other, P... one way and other, P, other... the other way; join the two walks into one line.
        auto walk = [&] (bool pFirst)
        {
            std::vector<juce::Point<float>> points;
            TonnetzCell cell = from;
            for (int i = 0; i < 8; ++i)
            {
                const char move = (i % 2 == 0) == pFirst ? 'P' : other;
                const auto next = neighbourWith (cell, tonnetzMove (tonnetzChordAt (cell), move));
                if (! next) break;
                cell = *next;
                points.push_back (centre (cell));
            }
            return points;
        };
        auto points = walk (false);
        std::reverse (points.begin(), points.end());
        points.push_back (centre (from));
        for (const auto& p : walk (true)) points.push_back (p);

        juce::Path line;
        line.startNewSubPath (points.front());
        for (size_t i = 1; i < points.size(); ++i) line.lineTo (points[i]);
        return line;
    }

    void TonnetzView::paintLegend (juce::Graphics& g, juce::Rectangle<int> r) const
    {
        g.setFont (juce::FontOptions (11.0f));
        r.removeFromLeft (6);
        auto item = [&] (juce::Colour colour, const juce::String& text, bool lit, bool dashed)
        {
            const auto swatch = r.removeFromLeft (dashed ? 22 : 12).toFloat().withSizeKeepingCentre (dashed ? 20.0f : 11.0f, dashed ? 2.0f : 11.0f);
            g.setColour (colour.withAlpha (lit || dashed ? 0.9f : 0.35f));
            if (dashed)
            {
                const float dash[] = { 4.0f, 3.0f };
                juce::Path line, p;
                line.startNewSubPath (swatch.getX(), swatch.getCentreY());
                line.lineTo (swatch.getRight(), swatch.getCentreY());
                juce::PathStrokeType (2.0f).createDashedStroke (p, line, dash, 2);
                g.fillPath (p);
            }
            else
                g.fillRect (swatch);
            r.removeFromLeft (4);
            g.setColour (lit ? theme::text : theme::textDim);
            const int w = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), text) + 14;
            g.drawText (text, r.removeFromLeft (w), juce::Justification::centredLeft, false);
        };
        const int band = spiceBand (spice);
        item (kSmooth, "1 step: smooth", band == 1, false);
        item (kSurprising, "2 steps: surprising", band == 2, false);
        item (kWild, "3+ steps: wild", band == 3, false);
        item (kHexatonic, "hexatonic cycle (P, L)", false, true);
        item (kOctatonic, "octatonic cycle (P, R)", false, true);
        g.setColour (theme::textDim);
        g.drawText ("Spice lights up one band. Letters = moves from the last chord.", r, juce::Justification::centredLeft, true);
    }

    // -----------------------------------------------------------------------
    void TonnetzView::paint (juce::Graphics& g)
    {
        g.fillAll (theme::panel);
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText (juce::String ("Tonnetz - each triangle is a chord (up = major, down = minor); touching triangles share 2 notes. "
                                  "The line is your progression, blue = the ideas. ")
                        + (onRightClick ? "Right click = hear, left click = add." : "Click to hear, double-click to add."),
                    getLocalBounds().removeFromTop (kTitle).withTrimmedLeft (6), juce::Justification::centredLeft, true);

        // The key's own chords are a little lighter.
        std::vector<Chord> inKey;
        for (int d = 0; d < 7; ++d)
            if (auto t = tonnetzTriad (key.diatonicChord (d, false))) inKey.push_back (*t);

        const auto placed = placedPath();
        std::vector<Placed> ideaShapes;
        const auto lastCentre = placed.empty() ? getLocalBounds().toFloat().getCentre() : placed.back().at;
        for (const auto& idea : ideas)
            if (const auto p = place (idea, lastCentre))
                ideaShapes.push_back (*p);
        auto inShapes = [] (const std::vector<Placed>& list, const TonnetzCell& c)
        {
            return std::any_of (list.begin(), list.end(), [&] (const Placed& p)
                                { return std::any_of (p.cells.begin(), p.cells.end(), [&] (const TonnetzCell& x) { return sameCell (x, c); }); });
        };

        // The heat map: how many P/L/R steps every chord is from the last chord of the progression (when it is
        // built on a major or minor triad).
        std::optional<TonnetzCell> lastCell;
        if (! placed.empty()) lastCell = placed.back().triadCell;
        std::map<int, int> stepsFrom;   // root * 2 + minor -> steps
        auto idOf = [] (const Chord& c) { return c.root * 2 + (c.quality == ChordQuality::Minor ? 1 : 0); };
        if (lastCell)
            for (int root = 0; root < 12; ++root)
                for (auto q : { ChordQuality::Major, ChordQuality::Minor })
                {
                    const auto moves = tonnetzMoves (tonnetzChordAt (*lastCell), Chord { root, q }, 6);
                    stepsFrom[idOf ({ root, q })] = moves ? (int) moves->size() : 6;
                }
        const int band = spiceBand (spice);

        struct Name { juce::String text; juce::Point<float> at; bool bright, bold, boxed; };
        std::vector<Name> names;
        for (const auto& c : allCells())
        {
            const Chord chord = tonnetzChordAt (c);
            const bool own = std::find (inKey.begin(), inKey.end(), chord) != inKey.end();
            const bool onPath = inShapes (placed, c);
            const bool idea = inShapes (ideaShapes, c);
            const bool hover = hovered && sameCell (*hovered, c);
            const auto shape = triangle (c);

            g.setColour (onPath ? theme::accent.withAlpha (0.35f) : idea ? theme::chordTone.withAlpha (0.22f)
                                : own ? theme::panelLight.brighter (0.15f) : theme::panelLight.darker (0.25f));
            g.fillPath (shape);
            if (lastCell && ! onPath && ! idea)
                if (const int steps = stepsFrom[idOf (chord)]; steps > 0)
                {
                    g.setColour (heatColour (steps).withAlpha (std::min (steps, 3) == band ? 0.34f : 0.09f));
                    g.fillPath (shape);
                }
            g.setColour (hover ? theme::text : theme::outline);
            g.strokePath (shape, juce::PathStrokeType (hover ? 2.0f : 1.0f));
            names.push_back ({ juce::String (chordNameInKey (chord, key)), centre (c), onPath || idea || hover, onPath || idea, false });
        }

        // Every chord's shape: the sides between its notes (a 7th chord's extra note, the line of a dim, aug or sus
        // chord). A triangle side of the shape is drawn too, so the whole shape has one outline. The name of a chord
        // that is more than its triangle (Cmaj7, Bdim) goes on its triangle, or on its line.
        auto drawShape = [&] (const Placed& p, juce::Colour colour, float width)
        {
            g.setColour (colour);
            for (size_t i = 0; i < p.points.size(); ++i)
                for (size_t j = i + 1; j < p.points.size(); ++j)
                    if (tonnetzTouch (p.points[i], p.points[j]))
                        g.drawLine ({ pointAt (p.points[i].fifths, p.points[i].thirds), pointAt (p.points[j].fifths, p.points[j].thirds) }, width);
            const juce::String name (chordNameInKey (p.chord, key));
            if (p.triadCell)
            {
                for (auto& n : names)
                    if (n.at == centre (*p.triadCell)) { n.text = name; n.bright = n.bold = true; }
            }
            else
                names.push_back ({ name, p.at, true, true, true });
        };
        for (const auto& p : ideaShapes) drawShape (p, theme::chordTone, 2.5f);
        for (const auto& p : placed)     drawShape (p, theme::accent.withAlpha (0.85f), 2.5f);

        // The two cycles through the last chord, as dashed lines (a little apart where they share the P step).
        if (lastCell)
            for (const auto& [other, colour, shift] : { std::tuple { 'L', kHexatonic, -1.5f }, std::tuple { 'R', kOctatonic, 1.5f } })
            {
                const float dash[] = { 5.0f, 4.0f };
                juce::Path dashed;
                juce::PathStrokeType (1.8f).createDashedStroke (dashed, cycleLine (*lastCell, other), dash, 2,
                                                                juce::AffineTransform::translation (shift, shift));
                g.setColour (colour.withAlpha (0.9f));
                g.fillPath (dashed);
            }

        // The progression as one line, with its steps numbered.
        if (! placed.empty())
        {
            juce::Path line;
            line.startNewSubPath (placed.front().at);
            for (size_t k = 1; k < placed.size(); ++k)
                line.lineTo (placed[k].at);
            g.setColour (theme::accent);
            g.strokePath (line, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            for (size_t k = 0; k < placed.size(); ++k)
            {
                const auto p = placed[k].at.translated (0.0f, unit * 0.2f);
                g.setColour (theme::accent);
                g.fillEllipse (juce::Rectangle<float> (15.0f, 15.0f).withCentre (p));
                g.setColour (theme::onAccent);
                g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
                g.drawText (juce::String (placed[k].index + 1), juce::Rectangle<float> (15.0f, 15.0f).withCentre (p), juce::Justification::centred, false);
            }
        }

        // The named moves from the last chord: P, L, R across a side; N, S, H on the nearest triangle of that chord.
        if (lastCell)
        {
            const Chord last = tonnetzChordAt (*lastCell);
            for (char m : { 'P', 'L', 'R', 'N', 'S', 'H' })
            {
                const Chord to = tonnetzMove (last, m);
                const auto cell = (m == 'P' || m == 'L' || m == 'R') ? neighbourWith (*lastCell, to) : nearestCell (to, centre (*lastCell));
                if (! cell || inShapes (placed, *cell))
                    continue;
                const auto p = centre (*cell).translated (0.0f, unit * 0.21f);
                const auto badge = juce::Rectangle<float> (13.0f, 13.0f).withCentre (p);
                const auto colour = heatColour (stepsFrom[idOf (to)]);
                g.setColour (theme::background);
                g.fillRoundedRectangle (badge, 3.0f);
                g.setColour (colour);
                g.drawRoundedRectangle (badge, 3.0f, 1.0f);
                g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                g.drawText (juce::String::charToString (m), badge, juce::Justification::centred, false);
            }
        }

        // The chord names last, so the lines never hide them. A chord on a line (dim, aug, sus) gets a small box a
        // little above its middle note, drawn after the notes so it stays readable.
        auto drawNames = [&] (bool boxed)
        {
            for (const auto& n : names)
            {
                if (n.boxed != boxed) continue;
                g.setFont (juce::FontOptions (unit > 55.0f ? 12.5f : 10.5f, n.bold ? juce::Font::bold : juce::Font::plain));
                auto box = juce::Rectangle<float> (unit * 0.8f, 16.0f).withCentre (n.at);
                if (n.boxed)
                {
                    const float w = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), n.text) + 10.0f;
                    box = juce::Rectangle<float> (w, 16.0f).withCentre (n.at.translated (0.0f, -unit * 0.3f));
                    g.setColour (theme::background.withAlpha (0.9f));
                    g.fillRoundedRectangle (box, 4.0f);
                    g.setColour (theme::accent.withAlpha (0.6f));
                    g.drawRoundedRectangle (box, 4.0f, 1.0f);
                }
                g.setColour (n.bright ? theme::text : theme::textDim);
                g.drawText (n.text, box, juce::Justification::centred, false);
            }
        };
        drawNames (false);

        // The notes at the corners; the notes of the last chord and of the ideas get a coloured ring.
        auto ringOf = [&] (int f, int t) -> std::optional<juce::Colour>
        {
            if (! placed.empty())
                for (const auto& q : placed.back().points)
                    if (q.fifths == f && q.thirds == t) return theme::accent;
            for (const auto& p : ideaShapes)
                for (const auto& q : p.points)
                    if (q.fifths == f && q.thirds == t) return theme::chordTone;
            return std::nullopt;
        };
        for (int f = fMin; f <= fMax; ++f)
            for (int t = tMin; t <= tMax; ++t)
            {
                const auto p = pointAt (f, t);
                if (! getLocalBounds().toFloat().contains (p)) continue;
                const auto dot = juce::Rectangle<float> (18.0f, 18.0f).withCentre (p);
                g.setColour (theme::background);
                g.fillEllipse (dot);
                const auto ring = ringOf (f, t);
                g.setColour (ring.value_or (theme::textDim));
                g.drawEllipse (dot, ring ? 2.0f : 1.0f);
                g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                g.drawText (juce::String (noteNameInKey (tonnetzNote (f, t), key)), dot, juce::Justification::centred, false);
            }

        drawNames (true);

        const auto legend = getLocalBounds().removeFromBottom (kLegend);
        if (lastCell)
            paintLegend (g, legend);
        else
        {
            g.setColour (theme::textDim);
            g.setFont (juce::FontOptions (11.0f));
            g.drawText (placed.empty() ? "Add chords: the grid then shows which moves from the last one are smooth, surprising or wild."
                                       : "The last chord is not built on a major or minor triangle (dim, aug, sus): the colours "
                                         "and moves show after a major or minor chord.",
                        legend.withTrimmedLeft (6), juce::Justification::centredLeft, true);
        }
    }

    void TonnetzView::mouseDown (const juce::MouseEvent& e)
    {
        const bool right = onRightClick && e.mods.isPopupMenu();
        if (onRightClick && ! right && e.getNumberOfClicks() > 1) return;   // a fast second click adds nothing more
        if (const auto c = cellAt (e.position); c && (right || onClick))
            (right ? onRightClick : onClick) (tonnetzChordAt (*c));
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
                   "surprising moves of film music.\nThe yellow line is your progression; blue triangles are Recommend's ideas.\n"
                   "Other chords are drawn by their notes: a 7th chord is two triangles side by side (Cmaj7 = C + Em) or a "
                   "triangle with one more note (G7 = G + F); a diminished chord is a line of minor thirds, an augmented chord "
                   "a line of major thirds, a sus chord a line of fifths.\n"
                   "Colours: how far each chord is from your last chord - green = 1 step (smooth), orange = 2 (surprising), "
                   "red = 3 or more (wild). The Spice slider lights up one of these bands.\n"
                   "Letters: the moves from the last chord. P, L, R = one step; N (C -> Fm), S (slide, C -> C#m) and "
                   "H (hexatonic pole, C -> Abm) are bigger moves with their own sound.\n"
                   "Dashed lines: two cycles through the last chord. Purple = hexatonic (P and L in turn: C Cm Ab Abm E Em), "
                   "teal = octatonic (P and R in turn: C Cm Eb Ebm Gb Gbm A Am). Film composers circle on them.";

        const Chord chord = tonnetzChordAt (*c);
        juce::StringArray notes;
        for (auto pc : chord.pitchClasses()) notes.add (juce::String (noteNameInKey (pc, key)));
        juce::String tip = juce::String (chordNameInKey (chord, key)) + "\nNotes: " + notes.joinIntoString (" ");
        if (! path.empty())
        {
            const auto& last = path.back();
            const juce::String from (chordNameInKey (last, key));
            if (const auto moves = tonnetzMoves (last, chord, 6))
                tip << "\nFrom " << from << ": "
                    << (moves->empty() ? juce::String ("the same triangle")
                                       : juce::String ((int) moves->size()) + (moves->size() == 1 ? " step (" : " steps (")
                                         + juce::String (tonnetzMovesText (*moves)) + ") - " + heatText ((int) moves->size()));
            if (const auto jump = tonnetzJump (last, chord))
                tip << "\nThis is " << juce::String (tonnetzJumpText (*jump, from.toStdString()));
            if (const auto triad = tonnetzTriad (last))
                for (char other : { 'L', 'R' })
                {
                    const auto cycle = tonnetzCycle (*triad, other);
                    if (std::find (cycle.begin() + 1, cycle.end(), chord) == cycle.end())
                        continue;
                    juce::StringArray names;
                    for (const auto& x : cycle) names.add (juce::String (chordNameInKey (x, key)));
                    tip << "\nOn the " << (other == 'L' ? "hexatonic" : "octatonic") << " cycle of " << from << ": "
                        << names.joinIntoString (" ");
                }
        }
        return tip + (onRightClick ? "\nRight click = hear it. Left click = add it to the end of your chords."
                                   : "\nClick to hear it, double-click to add it to the progression.");
    }
}
