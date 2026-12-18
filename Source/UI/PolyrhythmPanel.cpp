#include "UI/PolyrhythmPanel.h"

#include <cmath>

namespace gl
{
    namespace
    {
        constexpr double kTwoPi = 6.283185307179586;

        double frac (double x) { return x - std::floor (x); }

        // A point on a circle: phase 0 = top (12 o'clock), going clockwise (like juce::Path::addPieSegment).
        juce::Point<float> onCircle (juce::Point<float> c, double phase, float r)
        {
            const auto a = (float) (phase * kTwoPi);
            return { c.x + r * std::sin (a), c.y - r * std::cos (a) };
        }

        // The layer controls, left to right (widths), and their header text.
        constexpr int kColumns[] { 30, 86, 112, 146, 104, 86, 76, 70, 28, 28, 28 };
        constexpr int kGap = 6;
        const char* const kColumnNames[] { "", "Steps", "Offset (beats)", "Length", "Sound", "Note", "To tab", "Volume", "M", "S", "" };

        // The steps drawn for a layer (corners, lane cells): its steps, or with loops every step of every loop.
        int cellsOf (const PolyLayer& l) { return l.loops > 1 ? l.loops * polyLoopSteps (l) : l.pulses; }

        // Own lengths: a count (countBox) of a unit (unitBox; in 1/kPolyGrid beat). "one" / "many" are for text.
        struct LengthUnit { int units; const char* one; const char* many; const char* shortName; int most; };
        const LengthUnit kLengthUnits[] {
            { 420,  "sixteenth",         "sixteenths",         "16ths",           64 },
            { 840,  "eighth",            "eighths",            "8ths",            32 },
            { 1680, "beat",              "beats",              "beats",           32 },
            { 210,  "32nd",              "32nds",              "32nds",           64 },
            { 280,  "16th triplet",      "16th triplets",      "16th triplets",   48 },   // 6 in a beat
            { 560,  "8th triplet",       "8th triplets",       "8th triplets",    48 },   // 3 in a beat
            { 1120, "quarter triplet",   "quarter triplets",   "qtr triplets",    24 },   // 3 in 2 beats
            { 336,  "16th quintuplet",   "16th quintuplets",   "16th quint.",     40 },   // 5 in a beat
            { 672,  "8th quintuplet",    "8th quintuplets",    "8th quint.",      40 },   // 5 in 2 beats
            { 240,  "16th septuplet",    "16th septuplets",    "16th sept.",      56 },   // 7 in a beat
        };


        // The unit (index into kLengthUnits) and count that show an own length: the layer's own unit when it fits, else
        // the biggest unit that fits; -1 = none fits (a length typed in a file).
        std::pair<int, int> lengthShown (const PolyLayer& l)
        {
            const int total = (int) std::lround (l.length * kPolyGrid);
            int best = -1;
            for (int k = 0; k < (int) std::size (kLengthUnits); ++k)
                if (total % kLengthUnits[k].units == 0 && total / kLengthUnits[k].units >= 1)
                {
                    if (kLengthUnits[k].units == l.lengthUnit) return { k, total / kLengthUnits[k].units };
                    if (best < 0 || kLengthUnits[k].units > kLengthUnits[best].units) best = k;
                }
            return { best, best >= 0 ? total / kLengthUnits[best].units : 0 };
        }

        // "1/3", "-1/8", "0.25" -> beats.
        double parseBeats (const juce::String& text)
        {
            const auto t = text.trim().upToFirstOccurrenceOf (" ", false, false);
            if (t.contains ("/"))
            {
                const double d = t.fromFirstOccurrenceOf ("/", false, false).getDoubleValue();
                return d != 0.0 ? t.upToFirstOccurrenceOf ("/", false, false).getDoubleValue() / d : 0.0;
            }
            return t.getDoubleValue();
        }

        juce::String showBeats (double v)
        {
            // Common fractions read better as fractions: 1/3, -1/8.
            if (std::abs (v - std::round (v)) < 1.0e-6) return juce::String (juce::roundToInt (v));
            for (int d : { 2, 3, 4, 6, 8, 12, 16, 24, 48 })
                if (const double n = v * d; std::abs (n - std::round (n)) < 1.0e-6)
                    return juce::String (juce::roundToInt (n)) + "/" + juce::String (d);
            return juce::String (v, 3);
        }
    }

    // =========================================================================
    juce::Colour PolyrhythmPanel::colourOf (int layer) const
    {
        return layerColour (poly.layers[(size_t) std::clamp (layer, 0, kMaxPolyLayers - 1)].colour);
    }

    juce::Colour PolyrhythmPanel::layerColour (int layer)
    {
        static const juce::Colour colours[] {
            juce::Colour (0xffffc94a), juce::Colour (0xff4aa3ff), juce::Colour (0xff5dff9a), juce::Colour (0xffff8a3d),
            juce::Colour (0xffd46bff), juce::Colour (0xff36e2c8), juce::Colour (0xffff5d8f), juce::Colour (0xffb4e04a),
            juce::Colour (0xff7a8cff), juce::Colour (0xffffe08a), juce::Colour (0xff4ad6ff), juce::Colour (0xffff6b4a),
            juce::Colour (0xff9dff6b), juce::Colour (0xffc79bff), juce::Colour (0xff6bffd8), juce::Colour (0xffffa6c9) };
        return colours[(size_t) std::clamp (layer, 0, (int) std::size (colours) - 1)];
    }

    double PolyrhythmPanel::position() const
    {
        const double at = proc.polyPosition.load();
        if (at < 0.0 || ! proc.isPolyPlaying()) return -1.0;
        // The audio thread sets it once a block; between blocks it moves on smoothly (at most 0.2 s ahead).
        const double ms = juce::Time::getMillisecondCounterHiRes() - proc.polyPositionMs.load();
        return at + juce::jlimit (0.0, 200.0, ms) * proc.polyBeatsPerMs.load();
    }

    double PolyrhythmPanel::beatMs() const
    {
        const double perMs = proc.polyBeatsPerMs.load();
        return perMs > 0.0 ? 1.0 / perMs : 60000.0 / std::max (1.0, poly.bpm);
    }

    double PolyrhythmPanel::windowLength() const
    {
        const double cycleLength = polySequenceBeats (poly);   // one cycle, or the bar list once
        return fullToggle.getToggleState() ? juce::jlimit (cycleLength, kMaxWindow, polyPeriod (poly)) : cycleLength;
    }

    double PolyrhythmPanel::windowStart() const
    {
        const double pos = position(), length = windowLength();
        return pos < 0.0 ? 0.0 : std::floor (pos / length + 1.0e-9) * length;
    }

    double PolyrhythmPanel::msSinceHit (int layer, int step, double pos) const
    {
        if (pos < 0.0 || ! polyAudible (poly, layer) || poly.layers[(size_t) layer].hitRest[(size_t) step])
            return 1.0e9;
        // The last time it sounded: in its own loop (the cycle, or its own length; with a bar list, in its bar).
        double t = -1.0;
        const auto& l = poly.layers[(size_t) layer];
        if (polyHasBars (poly) && l.length <= 0.0)
        {
            double longest = 0.0;
            for (int b = 0; b < poly.numBars; ++b) longest = std::max (longest, poly.bars[(size_t) b]);
            polyForEachHit (poly, layer, pos - longest * std::max (1, l.loops) - std::abs (l.offset) - 1.0, pos + 1.0e-9,
                            [&] (double when, int k, long long, double) { if (k == step && when <= pos) t = std::max (t, when); });
            if (t < 0.0) return 1.0e9;
        }
        else
        {
            const double loop = polyLayerBeats (poly, layer), in = polyHitPhase (poly, layer, step) * loop;
            if (pos < in) return 1.0e9;
            t = std::floor ((pos - in) / loop) * loop + in;
        }
        if (! polyCycleSounds (poly, layer, polyBarAt (poly, t))) return 1.0e9;
        return (pos - t) * beatMs();
    }

    double PolyrhythmPanel::layerPhase (int layer, double pos) const
    {
        // Where the layer is in its phrase (0..1): its own loop, or with a bar list (a "Cycle" layer) the bar it is in.
        const auto& l = poly.layers[(size_t) layer];
        if (! polyHasBars (poly) || l.length > 0.0) return frac (pos / polyLayerBeats (poly, layer));
        const long long bar = polyBarAt (poly, pos);
        const int loops = std::max (1, l.loops);
        const double within = (pos - polyBarStart (poly, bar)) / polyBarLength (poly, bar);
        return ((double) (((bar % loops) + loops) % loops) + within) / loops;
    }

    // =========================================================================
    void PolygonView::paint (juce::Graphics& g)
    {
        const auto& p = owner.poly;
        const auto b = getLocalBounds().toFloat();
        const auto c = b.getCentre();
        const float big = std::min (b.getWidth(), b.getHeight()) * 0.5f - 24.0f;   // the outer ring; beat numbers go outside
        const double pos = owner.position();
        const bool playing = pos >= 0.0;
        // One turn = the bar playing (with a bar list, bars have different lengths).
        const long long cycleNow = playing ? polyBarAt (p, pos) : 0;
        const double cycleBeats = polyBarLength (p, cycleNow), barStart = polyBarStart (p, cycleNow);
        const double hand = playing ? juce::jlimit (0.0, 1.0, (pos - barStart) / cycleBeats) : 0.0;

        g.setColour (theme::background);
        g.fillRoundedRectangle (b, 12.0f);
        juce::ColourGradient glow (theme::panelLight.withAlpha (0.8f), c.x, c.y, theme::background, c.x + big + 20.0f, c.y, true);
        g.setGradientFill (glow);
        g.fillEllipse (juce::Rectangle<float> (big * 2.0f + 40.0f, big * 2.0f + 40.0f).withCentre (c));

        // Beats round the outside, the counting grid as small ticks.
        g.setColour (theme::outline);
        g.drawEllipse (juce::Rectangle<float> (big * 2.0f, big * 2.0f).withCentre (c), 1.2f);
        if (const int grid = polyCountingGrid (p, 96); grid > 0)
        {
            g.setColour (theme::textDim.withAlpha (0.35f));
            for (int k = 0; k < grid; ++k)
                g.drawLine (juce::Line<float> (onCircle (c, (double) k / grid, big - 3.0f), onCircle (c, (double) k / grid, big + 3.0f)), 1.0f);
        }
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        for (int beat = 0; beat < cycleBeats - 1.0e-9; ++beat)
        {
            const double ph = beat / cycleBeats;
            g.setColour (theme::textDim);
            g.drawLine (juce::Line<float> (onCircle (c, ph, big - 6.0f), onCircle (c, ph, big + 6.0f)), beat == 0 ? 2.0f : 1.4f);
            g.drawText (juce::String (beat + 1), juce::Rectangle<float> (24.0f, 16.0f).withCentre (onCircle (c, ph, big + 15.0f)),
                        juce::Justification::centred);
        }

        // The hand's trail: thin slices that fade out behind it.
        if (playing)
            for (int i = 0; i < 30; ++i)
            {
                juce::Path slice;
                const double to = hand - i * 0.005, from = to - 0.005;
                slice.addPieSegment (juce::Rectangle<float> (big * 2.0f, big * 2.0f).withCentre (c),
                                     (float) (from * kTwoPi), (float) (to * kTwoPi), 0.0f);
                g.setColour (theme::accent.withAlpha (0.3f * (1.0f - i / 30.0f)));
                g.fillPath (slice);
            }

        // Where layers meet: gold marks on the outer ring, a gold spoke flashes as the hand passes.
        const auto ups = polyLineUps (p, barStart);
        const int n = p.numLayers;
        // Rings from 0.88 of the outer ring inwards, 0.17 apart while there is room (few layers stay big).
        const float innermost = std::max (0.28f, 0.88f - 0.17f * (float) (n - 1));
        auto radius = [&] (int i) { return n == 1 ? big * 0.84f : big * (0.88f - (0.88f - innermost) * (float) i / (float) (n - 1)); };
        for (const auto& u : ups)
        {
            const float flash = playing && pos >= u.beat ? (float) std::exp (-(pos - u.beat) * owner.beatMs() / 180.0) : 0.0f;
            if (flash > 0.02f)
            {
                g.setColour (theme::accent.withAlpha (0.7f * flash));
                g.drawLine (juce::Line<float> (onCircle (c, u.phase, radius (n - 1) * 0.6f), onCircle (c, u.phase, big)), 1.0f + 3.0f * flash);
            }
            juce::Path diamond;
            const auto at = onCircle (c, u.phase, big);
            diamond.addRectangle (-3.5f, -3.5f, 7.0f, 7.0f);
            diamond.applyTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::pi * 0.25f).translated (at));
            g.setColour (theme::accent.withAlpha (0.55f + 0.45f * flash));
            g.fillPath (diamond);
        }

        // The layers: a ring each (outside = layer 1), the hits as the corners of a polygon.
        for (int i = n - 1; i >= 0; --i)
        {
            const auto& l = p.layers[(size_t) i];
            const auto col = owner.colourOf (i);
            float alpha = polyAudible (p, i) ? 1.0f : 0.25f;
            if (playing && ! polyCycleSounds (p, i, cycleNow)) alpha *= 0.45f;   // a Gaps cycle
            const float r = radius (i);
            const double loop = polyLayerBeats (p, i);   // this ring's own clock: one turn = one loop of the layer
            if (l.length > 0.0)
            {
                // An own length: a dashed ring (it turns at its own speed, not with the hand).
                juce::Path ring;
                ring.addEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c));
                juce::Path dashed;
                const float dashes[] { 4.0f, 4.0f };
                juce::PathStrokeType (1.2f).createDashedStroke (dashed, ring, dashes, 2);
                g.setColour (col.withAlpha (0.45f * alpha));
                g.fillPath (dashed);
            }
            else
            {
                g.setColour (col.withAlpha (0.12f * alpha));
                g.drawEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c), 1.0f);
            }

            std::vector<juce::Point<float>> corners;   // one per step (with loops: every step of every loop)
            const int n = cellsOf (l);
            for (int k = 0; k < n; ++k)
                corners.push_back (onCircle (c, frac ((double) k / n + l.offset / loop), r));
            juce::Path shape;
            if (n == 1)
                shape.addLineSegment ({ c, corners[0] }, 1.0f);
            else
            {
                shape.startNewSubPath (corners[0]);
                for (size_t k = 1; k < corners.size(); ++k) shape.lineTo (corners[k]);
                if (n > 2) shape.closeSubPath();
                g.setColour (col.withAlpha (0.07f * alpha));
                g.fillPath (shape);
            }
            g.setColour (col.withAlpha (0.6f * alpha));
            g.strokePath (shape, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            for (int k = 0; k < l.numHits; ++k)
            {
                // A step's first hit sits on its corner; the hits of a split step lie along the edge to the next corner.
                const int s = std::min (n - 1, (int) std::floor (l.hitAt[(size_t) k] * n + 1.0e-9));
                const double along = l.hitAt[(size_t) k] * n - s;
                const auto at = n == 1 ? onCircle (c, polyHitPhase (p, i, k), r)
                                       : corners[(size_t) s] + (corners[(size_t) ((s + 1) % n)] - corners[(size_t) s]) * (float) along;
                const bool rest = l.hitRest[(size_t) k];
                const bool part = along > 1.0e-9 || l.hitLength[(size_t) k] * n < 1.0 - 1.0e-9;   // a split hit
                const float flash = (float) std::exp (-owner.msSinceHit (i, k, pos) / 150.0);
                const float dot = (part ? 2.6f : 3.5f) + (k == 0 && p.accentFirst ? 1.2f : 0.0f) + 4.0f * flash;
                if (rest)
                {
                    g.setColour (theme::textDim.withAlpha (0.6f * alpha));
                    g.drawEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (at), 1.2f);
                    continue;
                }
                if (flash > 0.02f)
                {
                    g.setColour (col.withAlpha (0.25f * flash));
                    g.fillEllipse (juce::Rectangle<float> (dot * 5.0f, dot * 5.0f).withCentre (at));
                    const float ripple = dot + 26.0f * (1.0f - flash);
                    g.setColour (col.withAlpha (0.55f * flash));
                    g.drawEllipse (juce::Rectangle<float> (ripple * 2.0f, ripple * 2.0f).withCentre (at), 1.4f);
                }
                g.setColour (col.withAlpha (alpha * (0.6f + 0.4f * flash)).brighter (0.5f * flash));
                g.fillEllipse (juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre (at));
            }

            // A dot runs along the polygon and reaches each corner as it sounds.
            juce::Point<float> runner = corners[0];
            if (playing && n >= 2)
            {
                const double local = frac (owner.layerPhase (i, pos) - polyStepPhase (p, i, 0)) * n;
                const int j = std::min (n - 1, (int) local);
                const auto from = corners[(size_t) j], to = corners[(size_t) ((j + 1) % n)];
                runner = from + (to - from) * (float) (local - j);
            }
            else if (playing)
                runner = onCircle (c, owner.layerPhase (i, pos) + polyStepPhase (p, i, 0), r);
            g.setColour (col.withAlpha (0.3f * alpha));
            g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (runner));
            g.setColour (col.brighter (0.6f).withAlpha (alpha));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (runner));
        }

        // The hand.
        g.setColour (theme::accent.withAlpha (playing ? 0.95f : 0.45f));
        g.drawLine (juce::Line<float> (c, onCircle (c, hand, big + 6.0f)), 2.0f);

        // In the middle: the name. Top left: the tempo (Speed up changes it) and the cycle.
        const float inner = std::min (big * 0.26f, radius (n - 1) * 0.85f);   // small: the polygons stay in view
        g.setColour (theme::background.withAlpha (0.85f));
        g.fillEllipse (juce::Rectangle<float> (inner * 2.0f, inner * 2.0f).withCentre (c));
        auto name = juce::String (polyName (p));
        if (name.isEmpty()) name = "-";
        float size = 30.0f;
        const float width = juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (size, juce::Font::bold)), name);
        if (width > inner * 1.7f) size = std::max (10.0f, size * inner * 1.7f / width);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (size, juce::Font::bold));
        g.drawText (name, juce::Rectangle<float> (inner * 2.0f, size + 4.0f).withCentre (c), juce::Justification::centred);
        const double bpm = playing ? owner.proc.polyBpmNow.load() : p.bpm;
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        g.drawText (juce::String (juce::roundToInt (bpm)) + " BPM", juce::Rectangle<float> (12.0f, 10.0f, 120.0f, 18.0f),
                    juce::Justification::centredLeft);
        if (playing)
        {
            g.setColour (theme::textDim);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText ("Cycle " + juce::String (cycleNow + 1), juce::Rectangle<float> (12.0f, 28.0f, 120.0f, 16.0f),
                        juce::Justification::centredLeft);
        }
    }

    void PolygonView::mouseDown (const juce::MouseEvent&) { owner.grabKeyboardFocus(); owner.togglePlay(); }

    juce::String PolygonView::getTooltip()
    {
        return "Polyrhythm picture\nOne ring per layer (the outside ring is layer 1). Each layer's hits are the corners of "
               "its polygon: 3 hits = a triangle, 4 = a square. The hand goes round once a cycle; a corner lights up when "
               "it sounds, and a dot runs along each polygon to its next corner.\n"
               "Gold marks on the outer ring = places where layers hit together. Numbers round the outside = the beats.\n"
               "Click to start or stop.";
    }

    // =========================================================================
    float LanesView::xOf (double phase) const
    {
        return xAt (phase, getWidth());
    }

    std::vector<LanesView::Row> LanesView::layoutRows (const Polyrhythm& p, int width)
    {
        // Only the hits here: the step editor below shows (and edits) the groups at a size that stays readable.
        juce::ignoreUnused (width);
        std::vector<Row> rows;
        for (int i = 0; i < p.numLayers; ++i)
        {
            Row row;
            row.top = kRuler + i * kRow;
            rows.push_back (row);
        }
        return rows;
    }

    int LanesView::heightFor (const Polyrhythm& p, int width)
    {
        const auto rows = layoutRows (p, width);
        return rows.empty() ? kRuler : rows.back().top + rows.back().height;
    }

    std::vector<LanesView::Row> LanesView::shownRows() const
    {
        auto rows = layoutRows (owner.poly, getWidth());
        for (int i = 0; i < (int) rows.size(); ++i)
            rows[(size_t) i].top = kRuler + juce::roundToInt (owner.rowSlot (i) * (float) kRow);
        return rows;
    }

    std::pair<int, int> LanesView::hitAt (juce::Point<int> pt) const
    {
        const auto& p = owner.poly;
        const auto rows = shownRows();
        int layer = -1;
        for (int i = 0; i < (int) rows.size(); ++i)
            if (pt.y >= rows[(size_t) i].top && pt.y < rows[(size_t) i].top + rows[(size_t) i].height) layer = i;
        if (layer < 0) return { -1, -1 };
        int best = -1;
        float bestDistance = 9.0f;
        const double from = owner.windowStart(), cycle = owner.windowLength();
        // Each time a hit sounds in the part shown (an own-length layer may hit more than once, or not at all).
        polyForEachHit (p, layer, from, from + cycle, [&] (double t, int k, long long, double)
        {
            if (const float d = std::abs (xOf ((t - from) / cycle) - (float) pt.x); d < bestDistance)
            {
                bestDistance = d;
                best = k;
            }
        });
        return { best < 0 ? -1 : layer, best };
    }

    void LanesView::paint (juce::Graphics& g)
    {
        const auto& p = owner.poly;
        const double pos = owner.position();
        const bool playing = pos >= 0.0;
        const float h = (float) getHeight();

        const auto rows = shownRows();
        g.setColour (theme::background);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
        // Each layer's row where it is now; a layer being dragged is drawn last, on top, lifted a little.
        std::vector<int> order;
        for (int i = 0; i < (int) rows.size(); ++i) if (i != owner.draggedLayer()) order.push_back (i);
        if (owner.draggedLayer() >= 0 && owner.draggedLayer() < (int) rows.size()) order.push_back (owner.draggedLayer());
        for (int i : order)
        {
            const auto r = juce::Rectangle<float> (0.0f, (float) rows[(size_t) i].top, (float) getWidth(), (float) rows[(size_t) i].height);
            if (i == owner.draggedLayer())
            {
                g.setColour (theme::panelLight);
                g.fillRoundedRectangle (r, 6.0f);
                g.setColour (owner.colourOf (i).withAlpha (0.8f));
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.5f);
            }
            else if (i % 2 == 1)
            {
                g.setColour (theme::panelLight.withAlpha (0.25f));
                g.fillRect (r);
            }
        }

        // The bars shown (the list once, or the full period): bar lines, each bar's name, its beats; the counting grid
        // when one plain cycle is shown.
        const double cycle = owner.windowLength(), from = owner.windowStart();
        const bool bars = polyHasBars (p);
        if (const int grid = ! bars && std::abs (cycle - std::max (0.25, p.cycleBeats)) < 1.0e-9 && std::abs (polyPeriod (p) - cycle) < 1.0e-9
                             ? polyCountingGrid (p, 96) : 0; grid > 0)
            for (int k = 0; k <= grid; ++k)
            {
                g.setColour (theme::textDim.withAlpha (0.08f));
                g.drawVerticalLine (juce::roundToInt (xOf ((double) k / grid)), (float) kRuler, h);
                g.setColour (theme::textDim.withAlpha (0.4f));
                g.drawVerticalLine (juce::roundToInt (xOf ((double) k / grid)), (float) kRuler - 4.0f, (float) kRuler);
            }
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        const float pxPerBeat = (xOf (1.0) - xOf (0.0)) / (float) cycle;
        const int labelEvery = pxPerBeat >= 22.0f ? 1 : pxPerBeat >= 11.0f ? 2 : pxPerBeat >= 5.0f ? 4 : 0;
        auto meterText = [] (double beats)
        {
            if (std::abs (beats - std::round (beats)) < 1.0e-9) return juce::String ((int) std::lround (beats)) + "/4";
            if (std::abs (beats * 2.0 - std::round (beats * 2.0)) < 1.0e-9) return juce::String ((int) std::lround (beats * 2.0)) + "/8";
            return juce::String ((int) std::lround (beats * 4.0)) + "/16";
        };
        // Only own lengths are heard (no bar list): the cycle plays no part, so the full period is counted in the layers'
        // common unit (5 and 7 sixteenths: 1 to 35 sixteenths) instead of in cycles.
        const LengthUnit* countUnit = nullptr;
        if (! bars && std::abs (cycle - polyPeriod (p)) < 1.0e-9)
        {
            long long common = 0;
            for (int i = 0; i < p.numLayers && common >= 0; ++i)
            {
                if (! polyAudible (p, i)) continue;
                const auto& l = p.layers[(size_t) i];
                if (l.length <= 0.0) common = -1;   // it follows the cycle: count cycles
                else common = std::gcd (std::gcd (common, std::llround (l.length * kPolyGrid)), (long long) std::max (0, l.lengthUnit));
            }
            for (const auto& u : kLengthUnits)
                if (u.units == common) countUnit = &u;
        }
        if (countUnit != nullptr)
        {
            const int counts = (int) std::lround (cycle * kPolyGrid / countUnit->units);
            const float pxPerCount = (xOf (1.0) - xOf (0.0)) / (float) counts;
            const juce::String total = juce::String (counts) + " " + countUnit->many;
            const juce::Font font (juce::FontOptions (12.0f, juce::Font::bold));
            const float totalLeft = xOf (1.0) - 4.0f - juce::GlyphArrangement::getStringWidth (font, total);
            int every = 1;   // numbers every 1st, 2nd, 5th... count, so they do not run into each other
            for (int k : { 1, 2, 5, 10, 20, 50, 100 })
            {
                every = k;
                if (pxPerCount * (float) k >= 22.0f) break;
            }
            for (int n = 0; n < counts; ++n)
            {
                const float x = xOf ((double) n / counts);
                if (n > 0 && pxPerCount >= 3.0f)
                {
                    g.setColour (theme::textDim.withAlpha (0.08f));
                    g.drawVerticalLine (juce::roundToInt (x), (float) kRuler, h);
                    g.setColour (theme::textDim.withAlpha (0.4f));
                    g.drawVerticalLine (juce::roundToInt (x), (float) kRuler - 4.0f, (float) kRuler);
                }
                if ((n == 0 || (n + 1) % every == 0) && x + 24.0f < totalLeft)
                {
                    g.setColour (theme::textDim);
                    g.drawText (juce::String (n + 1), juce::Rectangle<float> (x + 3.0f, 2.0f, 30.0f, 16.0f), juce::Justification::centredLeft);
                }
            }
            g.setColour (theme::textDim.withAlpha (0.5f));
            g.drawVerticalLine (juce::roundToInt (xOf (0.0)), 4.0f, h);
            g.setColour (theme::accent);   // how long until everything lines up again
            g.drawText (total, juce::Rectangle<float> (totalLeft, 2.0f, xOf (1.0) - 4.0f - totalLeft, 16.0f), juce::Justification::centredRight);
        }
        const long long firstBar = polyBarAt (p, from + 1.0e-9);
        const bool manyBars = polyBarStart (p, firstBar + 1) < from + cycle - 1.0e-9;
        int barEvery = 1;   // bar names every 1st, 2nd, 5th... bar, so they do not run into each other
        if (manyBars)
            for (int k : { 1, 2, 5, 10, 20, 50 })
            {
                barEvery = k;
                if (pxPerBeat * (float) polySequenceBeats (p) / (float) std::max (1, bars ? p.numBars : 1) * (float) k >= (bars ? 52.0f : 30.0f)) break;
            }
        for (long long bar = firstBar; countUnit == nullptr; ++bar)
        {
            const double start = polyBarStart (p, bar), length = polyBarLength (p, bar);
            if (start >= from + cycle - 1.0e-9) break;
            const float x = xOf ((start - from) / cycle);
            g.setColour (theme::textDim.withAlpha (bar == firstBar ? 0.5f : manyBars ? 0.4f : 0.22f));
            g.drawVerticalLine (juce::roundToInt (x), 4.0f, h);
            if (manyBars)
            {
                if ((bar - firstBar) % barEvery == 0)
                {
                    g.setColour (theme::text);
                    // Counted from the part shown (it starts again with each period), not since Play.
                    g.drawText ("C" + juce::String (bar - firstBar + 1) + (bars ? " " + meterText (length) : juce::String()),
                                juce::Rectangle<float> (x + 3.0f, 2.0f, 60.0f, 16.0f), juce::Justification::centredLeft);
                }
            }
            else if (labelEvery > 0)
            {
                g.setColour (theme::textDim);
                g.drawText ("1", juce::Rectangle<float> (x + 3.0f, 2.0f, 30.0f, 16.0f), juce::Justification::centredLeft);
            }
            for (int beat = 1; beat < length - 1.0e-9; ++beat)
            {
                if (pxPerBeat < 3.0f) break;
                const float bx = xOf ((start + beat - from) / cycle);
                g.setColour (theme::textDim.withAlpha (0.22f));
                g.drawVerticalLine (juce::roundToInt (bx), 4.0f, h);
                if (! manyBars && labelEvery > 0 && beat % labelEvery == 0)
                {
                    g.setColour (theme::textDim);
                    g.drawText (juce::String (beat + 1), juce::Rectangle<float> (bx + 3.0f, 2.0f, 30.0f, 16.0f), juce::Justification::centredLeft);
                }
            }
        }
        g.setColour (theme::textDim.withAlpha (0.5f));
        g.drawVerticalLine (juce::roundToInt (xOf (1.0)), 4.0f, h);

        // Where layers meet, bar by bar.
        std::vector<PolyLineUp> ups;
        for (long long bar = firstBar; polyBarStart (p, bar) < from + cycle - 1.0e-9; ++bar)
            for (auto u : polyLineUps (p, polyBarStart (p, bar)))
            {
                u.phase = (u.beat - from) / cycle;   // where it is in the part shown
                ups.push_back (u);
            }
        for (const auto& u : ups)
        {
            const float flash = playing && pos >= u.beat ? (float) std::exp (-(pos - u.beat) * owner.beatMs() / 180.0) : 0.0f;
            const auto& first = rows[(size_t) std::max (0, *std::min_element (u.layers.begin(), u.layers.end()))];
            const auto& last = rows[(size_t) *std::max_element (u.layers.begin(), u.layers.end())];
            const float lineTop = (float) first.top + first.dotY - 10.0f, lineBottom = (float) last.top + last.dotY + 10.0f;
            g.setColour (theme::accent.withAlpha (0.28f + 0.6f * flash));
            g.fillRect (juce::Rectangle<float> (xOf (u.phase) - 1.0f - flash, lineTop, 2.0f + 2.0f * flash, lineBottom - lineTop));
        }

        // The hits: a dot where each one sounds and a soft bar for how long it lasts.
        const auto mouse = getMouseXYRelative();
        const auto hovered = isMouseOver() ? hitAt (mouse) : std::pair<int, int> { -1, -1 };
        for (int i : order)
        {
            const auto& l = p.layers[(size_t) i];
            const auto col = owner.colourOf (i);
            float alpha = polyAudible (p, i) ? 1.0f : 0.25f;
            if (playing && ! polyCycleSounds (p, i, polyBarAt (p, pos))) alpha *= 0.45f;
            const auto& row = rows[(size_t) i];
            const float top = (float) row.top, y = top + row.dotY;
            const int loops = std::max (1, l.loops);
            // A span of the part shown (beats from its start), cut at its edges.
            // `gap` px are left free at its end (so hits next to each other stay apart), not where the window cuts it.
            auto span = [&] (double at, double beats, float y0, float height, float corner, float gap = 0.0f)
            {
                const float end = xOf ((at + beats) / cycle);
                const float x0 = std::max (xOf (at / cycle), xOf (0.0)), x1 = end >= xOf (1.0) - 0.5f ? xOf (1.0) : end - gap;
                if (x1 > x0) g.fillRoundedRectangle (juce::Rectangle<float> (x0, y0, std::max (1.0f, x1 - x0), height), corner);
            };
            // Its loops in the part shown (start, length, which loop): its own length / the cycle, or with a bar list
            // (a "Cycle" layer) one per bar.
            struct Segment { double start, length; int which; };
            std::vector<Segment> segments;
            if (l.length > 0.0 || ! bars)
            {
                const double seg = polyLayerBeats (p, i) / loops;
                for (double m = std::floor ((from - seg - l.offset) / seg); m * seg + l.offset < from + cycle - 1.0e-9; m += 1.0)
                    segments.push_back ({ m * seg + l.offset - from, seg, (int) ((((long long) m) % loops + loops) % loops) });
            }
            else
                for (long long bar = polyBarAt (p, from - std::abs (l.offset) - 1.0); ; ++bar)
                {
                    const double start = polyBarStart (p, bar) + l.offset;
                    if (start >= from + cycle - 1.0e-9) break;
                    segments.push_back ({ start - from, polyBarLength (p, bar), (int) (((bar % loops) + loops) % loops) });
                }
            // The steps as cells, so the layer's structure shows even where hits are silent.
            const int cellsPerLoop = std::max (1, loops > 1 ? polyLoopSteps (l) : l.pulses);
            for (const auto& sg : segments)
                for (int s = 0; s < cellsPerLoop; ++s)
                {
                    g.setColour (col.withAlpha ((s % 2 == 0 ? 0.07f : 0.035f) * alpha));
                    span (sg.start + sg.length * s / cellsPerLoop, sg.length / cellsPerLoop, top + 3.0f, (float) row.height - 6.0f, 4.0f);
                }
            const double back = polyLayerBeats (p, i) + (bars ? polySequenceBeats (p) : 0.0);   // hits that still ring into it
            polyForEachHit (p, i, from - back, from + cycle, [&] (double t, int k, long long loop, double beats)
            {
                const double at = t - from;
                if (at < -1.0e-9 && ! (beats + at > 0.0)) return;
                const float x = xOf (at / cycle);
                // Rolled once: a hit that rolled "no" in this loop shows like a rest.
                const bool rest = l.hitRest[(size_t) k] || (p.rollOnce && ! polyRolledIn (p, i, k, loop));
                const bool part = l.hitLength[(size_t) k] * cellsOf (l) < 1.0 - 1.0e-9;   // a hit of a split step
                const float flash = (float) std::exp (-owner.msSinceHit (i, k, pos) / 150.0);
                if (! rest)
                {
                    g.setColour (col.withAlpha ((0.16f + 0.3f * flash) * alpha));
                    span (at, beats, y - 4.0f, 8.0f, 4.0f, 2.0f);   // as long as the hit lasts
                }
                if (at < -1.0e-9) return;   // it started before the part shown: only its tail shows
                // The first hit of each loop (own length, loops or bars) is a bigger dot with a bigger cross over it, in
                // nearly its colour: you see where the loops begin.
                const double inLoops = l.hitAt[(size_t) k] * loops;
                const bool loopStart = (l.length > 0.0 || loops > 1 || bars) && std::abs (inLoops - std::round (inLoops)) < 1.0e-9;
                const float dot = (loopStart ? 7.0f : part ? 3.8f : 5.0f) + (k == 0 && p.accentFirst ? 1.0f : 0.0f) + 3.0f * flash;
                const auto cross = [&] (float half, float thickness)
                {
                    g.drawLine (x - half, y - half, x + half, y + half, thickness);
                    g.drawLine (x - half, y + half, x + half, y - half, thickness);
                };
                if (rest)
                {
                    g.setColour (theme::textDim.withAlpha (0.7f * alpha));
                    const float ring = loopStart ? 14.0f : 10.0f;
                    g.drawEllipse (juce::Rectangle<float> (ring, ring).withCentre ({ x, y }), 1.3f);
                    if (loopStart) cross (ring * 0.62f, 1.8f);
                }
                else
                {
                    if (flash > 0.02f)
                    {
                        g.setColour (col.withAlpha (0.3f * flash));
                        g.fillEllipse (juce::Rectangle<float> (dot * 4.0f, dot * 4.0f).withCentre ({ x, y }));
                    }
                    const float sure = 0.35f + 0.65f * (float) l.hitChance[(size_t) k] / 100.0f;   // plays only sometimes: fainter
                    g.setColour (col.withAlpha (alpha * sure).brighter (0.5f * flash));
                    g.fillEllipse (juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre ({ x, y }));
                    if (loopStart)
                    {
                        g.setColour (col.brighter (0.45f).withAlpha (alpha));
                        cross (dot * 1.3f, 2.4f);
                    }
                    if (l.hitChance[(size_t) k] < 100)
                    {
                        g.setColour (col.withAlpha (alpha));   // a ring: "maybe"
                        g.drawEllipse (juce::Rectangle<float> (dot * 2.0f + 3.0f, dot * 2.0f + 3.0f).withCentre ({ x, y }), 1.0f);
                    }
                }
                if ((hovered.first == i && hovered.second == k && dragLayer < 0) || (dragging && dragLayer == i && dragHit == k))
                {
                    g.setColour (theme::text);
                    g.drawEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ x, y }), 1.2f);
                }
            });
        }

        // The playhead with a short glow behind it.
        if (playing)
        {
            const float x = xOf ((pos - from) / cycle);
            juce::ColourGradient trail (theme::accent.withAlpha (0.0f), x - 40.0f, 0.0f, theme::accent.withAlpha (0.18f), x, 0.0f, false);
            g.setGradientFill (trail);
            g.fillRect (juce::Rectangle<float> (x - 40.0f, (float) kRuler, 40.0f, h - kRuler));
            g.setColour (theme::accent);
            g.drawLine (x, 2.0f, x, h, 2.0f);
        }

        // While splitting: how many parts, next to the mouse.
        if (dragging && dragLayer >= 0)
        {
            const auto at = getMouseXYRelative().toFloat();
            const auto text = (dragOwn ? "this part in " : "split in ") + juce::String (dragParts);
            const auto box = juce::Rectangle<float> (at.x + 14.0f, at.y - 22.0f, 96.0f, 18.0f);
            g.setColour (theme::background.withAlpha (0.9f));
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (owner.colourOf (dragLayer));
            g.drawRoundedRectangle (box, 4.0f, 1.0f);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            g.drawText (dragParts == 1 && ! dragOwn ? juce::String ("one hit") : text, box, juce::Justification::centred);
        }
    }

    void LanesView::mouseMove (const juce::MouseEvent& e)
    {
        setMouseCursor (hitAt (e.getPosition()).first >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }

    void LanesView::mouseDown (const juce::MouseEvent& e)
    {
        owner.grabKeyboardFocus();   // Ctrl + Z / Ctrl + Y work after a click here
        const auto rows = shownRows();
        for (int i = 0; i < (int) rows.size(); ++i)
            if (e.y >= rows[(size_t) i].top && e.y < rows[(size_t) i].top + rows[(size_t) i].height) owner.selectLayer (i);
        const auto [layer, hit] = hitAt (e.getPosition());
        dragLayer = layer;
        dragHit = hit;
        dragging = false;
        if (layer < 0) return;
        before = owner.poly.layers[(size_t) layer];
        owner.checkpoint();   // the click or drag is one Undo step
        dragOwn = e.mods.isShiftDown();
        dragBase = dragOwn ? 1 : polyPartsOf (before, hit);
        dragParts = dragBase;
        dragStartY = e.y;
    }

    void LanesView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragLayer < 0) return;
        const int dy = dragStartY - e.y;
        if (! dragging && std::abs (dy) < 5) return;
        dragging = true;
        // Every 16 px up = one part more, down = one less. Each move starts again from the layer as it was.
        const int parts = std::clamp (dragBase + (int) std::lround (dy / 16.0), 1, kMaxPolyGroup);
        if (parts != dragParts)
        {
            dragParts = parts;
            auto l = before;
            polySetParts (l, dragHit, parts, dragOwn);
            owner.poly.layers[(size_t) dragLayer] = l;
            owner.changed();
        }
        repaint();
    }

    void LanesView::mouseUp (const juce::MouseEvent&)
    {
        if (dragLayer >= 0 && ! dragging)
        {
            polyToggleRest (owner.poly.layers[(size_t) dragLayer], dragHit);
            owner.changed();
        }
        dragLayer = -1;
        dragging = false;
        repaint();
    }

    juce::String LanesView::getTooltip()
    {
        const auto [layer, step] = hitAt (getMouseXYRelative());
        if (layer >= 0)
        {
            const auto& p = owner.poly;
            const auto& l = p.layers[(size_t) layer];
            const bool rest = l.hitRest[(size_t) step];
            return "Layer " + juce::String (layer + 1) + ", hit " + juce::String (step + 1) + " of " + juce::String (l.numHits)
                 + " (step " + juce::String (l.hitStep[(size_t) step] + 1) + " of " + juce::String (l.pulses) + ")"
                 + "\nSounds " + juce::String (polyHitPhase (p, layer, step) * polyLayerBeats (p, layer), 2) + " beats into "
                 + (l.length > 0.0 ? "its own loop (" + juce::String (l.length, 2) + " beats long)." : juce::String ("the cycle."))
                 + (rest ? "\nNow silent. Click to make it sound again." : "\nClick to make this hit silent (a rest).")
                 + "\nDrag up to split its step into more even parts (2, 3, 4...), down for fewer; the step keeps its "
                   "length. Shift + drag splits only this one part (a group inside a group).";
        }
        return "Lanes\nOne row per layer, next to its controls. Left to right = one cycle; the numbers on top are the "
               "beats, the small ticks the counting grid. Each cell is a step, a dot = a hit, the soft bar = how long it lasts. "
               "A bracket with a number = a step split into that many even parts.\n"
               "Gold lines = layers hitting together. Click a dot to make that hit silent (an empty ring), click again "
               "to bring it back. Drag a dot up or down to split its step.";
    }

    // =========================================================================
    namespace
    {
        // The node a path leads to (the step, then the part in each group); nullptr when it is not there.
        PolyNode* nodeAt (std::vector<PolyNode>& steps, const RhythmTreeView::Path& path)
        {
            auto* list = &steps;
            PolyNode* node = nullptr;
            for (int index : path)
            {
                if (index < 0 || index >= (int) list->size()) return nullptr;
                node = &(*list)[(size_t) index];
                list = &node->parts;
            }
            return node;
        }

        // The list a path's node is in (the steps, or its group's parts).
        std::vector<PolyNode>* listOf (std::vector<PolyNode>& steps, const RhythmTreeView::Path& path)
        {
            if (path.size() <= 1) return &steps;
            auto* parent = nodeAt (steps, RhythmTreeView::Path (path.begin(), path.end() - 1));
            return parent != nullptr ? &parent->parts : nullptr;
        }

        int depthBelow (const std::vector<PolyNode>& nodes)
        {
            int d = 0;
            for (const auto& n : nodes) if (! n.parts.empty()) d = std::max (d, 1 + depthBelow (n.parts));
            return d;
        }

        int countLeaves (const std::vector<PolyNode>& nodes)
        {
            int n = 0;
            for (const auto& node : nodes) n += node.parts.empty() ? 1 : countLeaves (node.parts);
            return n;
        }

        bool allRests (const std::vector<PolyNode>& nodes)
        {
            for (const auto& n : nodes)
                if (n.parts.empty() ? ! n.rest : ! allRests (n.parts)) return false;
            return true;
        }

        // The thinnest hit's share of these nodes' time (one node = 1).
        float minLeafShare (const std::vector<PolyNode>& nodes)
        {
            float share = 1.0f;
            for (const auto& n : nodes)
                share = std::min (share, n.parts.empty() ? 1.0f : minLeafShare (n.parts));
            return share / (float) std::max<size_t> (1, nodes.size());
        }

        // A group of one part is just that part.
        void tidy (std::vector<PolyNode>& nodes)
        {
            for (auto& n : nodes)
            {
                tidy (n.parts);
                if (n.parts.size() == 1) { auto only = n.parts.front(); n = only; }
            }
        }
    }

    bool RhythmTreeView::validZoom()
    {
        if (owner.poly.numLayers <= 0) { zoom.clear(); return true; }
        auto steps = polyStepsOf (owner.poly.layers[(size_t) owner.selectedLayer]);
        while (! zoom.empty())
        {
            const auto* node = nodeAt (steps, zoom);
            if (node != nullptr && ! node->parts.empty()) return true;
            zoom.pop_back();   // that group is gone: zoom out
        }
        return true;
    }

    std::vector<RhythmTreeView::Block> RhythmTreeView::layoutBlocks() const
    {
        std::vector<Block> out;
        if (owner.poly.numLayers <= 0) return out;
        const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        auto steps = polyStepsOf (l);
        // The pattern may have changed under the zoom (a preset, Undo, the pattern box): a group that is gone = the
        // whole cycle until the next paint zooms out (validZoom).
        const auto* zoomed = zoom.empty() ? nullptr : nodeAt (steps, zoom);
        const Path shown = zoomed != nullptr && ! zoomed->parts.empty() ? zoom : Path();
        const auto* root = shown.empty() ? nullptr : zoomed;
        const auto& children = root != nullptr ? root->parts : steps;

        // The hit number of every hit, and where the zoomed part starts (shares of the cycle).
        int firstHit = 0;
        {
            auto* list = &steps;
            for (int index : shown)
            {
                for (int k = 0; k < index; ++k)
                    firstHit += (*list)[(size_t) k].parts.empty() ? 1 : countLeaves ((*list)[(size_t) k].parts);
                list = &(*list)[(size_t) index].parts;
            }
        }
        const float left = 0.0f, width = (float) getWidth();
        int hit = firstHit;
        std::function<void (const std::vector<PolyNode>&, float, float, int, const Path&)> place =
            [&] (const std::vector<PolyNode>& nodes, float x, float w, int level, const Path& at)
        {
            const float part = w / (float) std::max<size_t> (1, nodes.size());
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                Block b;
                b.path = at;
                b.path.push_back ((int) i);
                b.level = level;
                b.group = ! nodes[i].parts.empty();
                b.rest = b.group ? allRests (nodes[i].parts) : nodes[i].rest;   // a group: silent when all its hits are
                b.isLoop = l.loops > 1 && b.path.size() == 1;                     // with loops: the top level = the loops
                b.parts = (int) nodes[i].parts.size();
                b.area = { x + part * (float) i, kTop + kLevel * (float) level, part, kBlock };
                if (! b.group) b.hit = hit++;
                else
                {
                    b.leaves = countLeaves (nodes[i].parts);
                    b.thinnest = part * minLeafShare (nodes[i].parts);
                }
                out.push_back (b);
                if (b.group) place (nodes[i].parts, b.area.getX(), part, level + 1, b.path);
            }
        };
        place (children, left, width, 0, shown);
        return out;
    }

    int RhythmTreeView::heightFor() const
    {
        int levels = 1;
        if (getWidth() > 0)
            for (const auto& b : layoutBlocks()) levels = std::max (levels, b.level + 1);
        else
        {
            const auto& l = owner.poly.layers[(size_t) std::clamp (owner.selectedLayer, 0, std::max (0, owner.poly.numLayers - 1))];
            auto steps = polyStepsOf (l);
            const auto* root = zoom.empty() ? nullptr : nodeAt (steps, zoom);
            levels = 1 + depthBelow (root != nullptr ? root->parts : steps);
        }
        return (int) (kTop + kLevel * (float) levels + 4.0f);
    }

    std::vector<std::pair<juce::Rectangle<float>, RhythmTreeView::Path>> RhythmTreeView::crumbs() const
    {
        // "Layer 1 > Whole cycle > Step 2 > Part 3": each part zooms there.
        std::vector<std::pair<juce::Rectangle<float>, Path>> out;
        const juce::Font font (juce::FontOptions (13.0f, juce::Font::bold));
        float x = 0.0f;
        auto add = [&] (const juce::String& text, const Path& path)
        {
            const float w = juce::GlyphArrangement::getStringWidth (font, text) + 12.0f;
            out.push_back ({ { x, 2.0f, w, 22.0f }, path });
            x += w + 14.0f;   // room for the ">" between
        };
        add ("Whole cycle", {});
        for (size_t d = 0; d < zoom.size(); ++d)
            add ((d == 0 ? "Step " : "Part ") + juce::String (zoom[d] + 1), Path (zoom.begin(), zoom.begin() + (long) d + 1));
        return out;
    }

    int RhythmTreeView::blockAt (juce::Point<float> p) const
    {
        const auto blocks = layoutBlocks();
        for (int i = (int) blocks.size() - 1; i >= 0; --i)
            if (blocks[(size_t) i].area.contains (p)) return i;
        return -1;
    }

    void RhythmTreeView::mouseMove (const juce::MouseEvent& e)
    {
        hoverBlock = blockAt (e.position);
        repaint();
    }

    void RhythmTreeView::paint (juce::Graphics& g)
    {
        if (owner.poly.numLayers <= 0)
        {
            g.setColour (theme::textDim);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText ("No layers yet. Press + Layer (under the layers) to add one.", getLocalBounds().withTrimmedTop (4).withHeight (24),
                        juce::Justification::centredLeft);
            return;
        }
        validZoom();
        const auto& p = owner.poly;
        const int layer = std::clamp (owner.selectedLayer, 0, std::max (0, p.numLayers - 1));
        const auto& l = p.layers[(size_t) layer];
        const auto col = owner.colourOf (layer);
        const double pos = owner.position();
        const auto mouse = getMouseXYRelative().toFloat();

        // The path on top: chips, the one shown in the layer's colour.
        const auto path = crumbs();
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        for (size_t i = 0; i < path.size(); ++i)
        {
            const bool last = i + 1 == path.size();
            const bool over = isMouseOver() && path[i].first.contains (mouse);
            const auto chip = path[i].first.reduced (0.0f, 1.0f);
            g.setColour (last ? col.withAlpha (0.16f) : (over ? theme::panelLight.brighter (0.2f) : theme::panelLight));
            g.fillRoundedRectangle (chip, chip.getHeight() / 2.0f);
            if (last)
            {
                g.setColour (col.withAlpha (0.6f));
                g.drawRoundedRectangle (chip.reduced (0.5f), chip.getHeight() / 2.0f, 1.0f);
            }
            else
            {
                g.setColour (theme::textDim);
                g.drawText (">", juce::Rectangle<float> (path[i].first.getRight(), 2.0f, 14.0f, 22.0f), juce::Justification::centred);
            }
            const auto& z = path[i].second;
            const auto name = z.empty() ? juce::String ("Whole cycle") : (z.size() == 1 ? "Step " : "Part ") + juce::String (z.back() + 1);
            g.setColour (last ? col.brighter (0.3f) : theme::text);
            g.drawText (name, path[i].first, juce::Justification::centred);
        }
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f));
        const float hintX = path.empty() ? 0.0f : path.back().first.getRight() + 16.0f;
        g.drawText ("Layer " + juce::String (layer + 1) + ": click a hit or group = silent, Ctrl + click a group = open it. "
                    "Shift / Alt + left / right click: more / fewer beats or parts (see the tooltip).",
                    juce::Rectangle<float> (hintX, 2.0f, (float) getWidth() - hintX, 22.0f), juce::Justification::centredLeft, true);

        // The card behind the blocks, a faint band on every second level.
        const auto blocks = layoutBlocks();
        int levels = 1;
        for (const auto& b : blocks) levels = std::max (levels, b.level + 1);
        const auto card = juce::Rectangle<float> (0.0f, kTop - 4.0f, (float) getWidth(), kLevel * (float) levels + 4.0f);
        g.setColour (theme::background);
        g.fillRoundedRectangle (card, 8.0f);
        for (int lv = 1; lv < levels; lv += 2)
        {
            g.setColour (theme::panelLight.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> (0.0f, kTop + kLevel * (float) lv - 3.0f, (float) getWidth(), kLevel));
        }

        // The blocks: groups above their parts, one row per level.
        const int hovered = isMouseOver() ? hoverBlock : -1;
        std::pair<juce::String, juce::Rectangle<float>> floating;   // the hovered block's full label, when it did not fit
        for (int i = 0; i < (int) blocks.size(); ++i)
        {
            const auto& b = blocks[(size_t) i];
            // The gap between blocks shrinks first when they get thin; a hit is always at least 1 px wide.
            const float gap = juce::jlimit (0.0f, 1.5f, (b.area.getWidth() - 1.0f) * 0.25f);
            auto r = b.area.reduced (gap, 0.0f);
            if (r.getWidth() < 1.0f) r = r.withSizeKeepingCentre (1.0f, r.getHeight());
            const bool thin = r.getWidth() < 5.0f;   // too thin for rounded corners and dashes: a plain line
            const float flash = b.hit >= 0 ? (float) std::exp (-owner.msSinceHit (layer, b.hit, pos) / 150.0) : 0.0f;
            const float corner = std::min (6.0f, r.getWidth() / 2.0f);
            if (thin)
            {
                const auto c = b.group || ! b.rest ? col.brighter (b.group ? 0.0f : 0.3f * flash) : theme::textDim;
                g.setColour (c.withAlpha (b.rest ? 0.35f : (b.group ? 0.6f : 0.9f)));
                g.fillRect (r);
            }
            else if (b.group)
            {
                // A header bar with a bracket down to its parts, so the levels read as one tree.
                // Bright, so it never looks like a rest; all its hits silent: dashed and dim like a rest.
                if (b.rest)
                {
                    juce::Path outline, dashed;
                    outline.addRoundedRectangle (r.reduced (0.5f), corner);
                    const float dashes[] = { 4.0f, 3.0f };
                    juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                    g.setColour (theme::textDim.withAlpha (i == hovered ? 0.95f : 0.55f));
                    g.fillPath (dashed);
                }
                else
                {
                    g.setGradientFill (juce::ColourGradient (col.withAlpha (i == hovered ? 0.72f : 0.6f), 0.0f, r.getY(),
                                                             col.withAlpha (i == hovered ? 0.5f : 0.4f), 0.0f, r.getBottom(), false));
                    g.fillRoundedRectangle (r, corner);
                    g.setColour (col.brighter (0.3f));
                    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.2f);
                }
                // Hits under it too thin to show their own labels: the bar says how many there are.
                if (b.thinnest < 6.0f && ! b.rest)
                {
                    juce::Graphics::ScopedSaveState keep (g);
                    g.reduceClipRegion (r.toNearestInt());
                    g.setColour (juce::Colours::white.withAlpha (0.07f));
                    for (float sx = r.getX() - r.getHeight(); sx < r.getRight(); sx += 6.0f)
                        g.drawLine (sx, r.getBottom(), sx + r.getHeight(), r.getY(), 2.0f);
                }
                const float y0 = r.getBottom(), y1 = r.getBottom() + kLevel - kBlock;
                g.setColour (b.rest ? theme::textDim.withAlpha (0.4f) : col.withAlpha (0.6f));
                g.drawLine (r.getX() + 2.0f, y0, r.getX() + 2.0f, y1, 1.0f);
                g.drawLine (r.getRight() - 2.0f, y0, r.getRight() - 2.0f, y1, 1.0f);
            }
            else if (b.rest)
            {
                juce::Path outline;
                outline.addRoundedRectangle (r.reduced (0.5f), corner);
                juce::Path dashed;
                const float dashes[] = { 4.0f, 3.0f };
                juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (theme::textDim.withAlpha (i == hovered ? 0.95f : 0.55f));
                g.fillPath (dashed);
            }
            else
            {
                if (flash > 0.02f)
                {
                    g.setColour (col.withAlpha (0.35f * flash));
                    g.fillRoundedRectangle (r.expanded (2.5f * flash), corner + 2.0f);
                }
                const auto top = col.brighter (0.25f + 0.4f * flash), bottom = col.darker (0.2f);
                const float sure = 0.35f + 0.65f * (float) l.hitChance[(size_t) b.hit] / 100.0f;   // plays only sometimes: fainter
                g.setGradientFill (juce::ColourGradient (top.withAlpha (0.92f * sure), 0.0f, r.getY(), bottom.withAlpha (0.85f * sure), 0.0f, r.getBottom(), false));
                g.fillRoundedRectangle (r, corner);
                g.setColour (juce::Colours::white.withAlpha (0.18f));   // a thin light edge on top
                g.drawLine (r.getX() + corner, r.getY() + 1.0f, r.getRight() - corner, r.getY() + 1.0f, 1.0f);
            }
            if (i == hovered)
            {
                g.setColour (theme::text.withAlpha (0.9f));
                if (thin) g.drawRect (r.expanded (1.0f, 0.0f), 1.0f);
                else      g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.5f);
            }

            // Its name: the longest that fits. A group says how many parts (and, with thin hits under it, how many hits);
            // a hit its number (and how long it is, when there is room).
            const double beats = l.hitLength[(size_t) std::max (0, b.hit)] * polyLayerBeats (p, layer);
            const auto hits = juce::String (b.leaves) + " hits";
            juce::StringArray names;
            if (b.isLoop) names.addArray ({ "Loop " + juce::String (b.path.back() + 1) + "  (" + juce::String (std::max (1, b.parts)) + (b.parts > 1 ? " steps)" : " step)"),
                                            "Loop " + juce::String (b.path.back() + 1), "L" + juce::String (b.path.back() + 1) });
            else if (b.group && b.thinnest < 6.0f) names.addArray ({ juce::String (b.parts) + " parts, " + hits, hits, juce::String (b.leaves) });
            else if (b.group)                 names.addArray ({ juce::String (b.parts) + " parts", juce::String (b.parts) });
            else if (b.rest)                  names.addArray ({ "rest " + juce::String (b.hit + 1), "rest", "-" });
            else
            {
                const int chance = l.hitChance[(size_t) b.hit];
                const auto number = juce::String (b.hit + 1) + (chance < 100 ? "  " + juce::String (chance) + "%" : juce::String());
                names.addArray ({ number + "  (" + juce::String (beats, 3).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " beat)",
                                  number, juce::String (b.hit + 1) });
            }
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            const auto room = r.reduced (3.0f, 0.0f);
            int shown = -1;
            for (int k = 0; k < names.size() && shown < 0; ++k)
                if (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), names[k]) + 4.0f <= room.getWidth()) shown = k;
            if (shown >= 0)
            {
                g.setColour (b.rest ? theme::textDim : b.group ? theme::text : theme::onAccent);
                g.drawText (names[shown], room, juce::Justification::centred, false);
            }
            if (i == hovered && shown != 0) floating = { names[0], b.area };
        }

        if (floating.first.isNotEmpty())
        {
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), floating.first) + 14.0f;
            const float x = juce::jlimit (0.0f, std::max (0.0f, (float) getWidth() - w), floating.second.getCentreX() - w / 2.0f);
            const auto chip = juce::Rectangle<float> (x, floating.second.getY() - 22.0f, w, 20.0f);
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (chip.translated (0.0f, 2.0f), 10.0f);
            g.setColour (theme::panelLight);
            g.fillRoundedRectangle (chip, 10.0f);
            g.setColour (col);
            g.drawRoundedRectangle (chip.reduced (0.5f), 10.0f, 1.0f);
            g.setColour (theme::text);
            g.drawText (floating.first, chip, juce::Justification::centred, false);
        }

        // The playhead, when it is inside the zoomed part: a soft glow, a line and a small marker on top.
        if (pos >= 0.0)
        {
            auto steps = polyStepsOf (l);
            double at = 0.0, length = 1.0;
            auto* list = &steps;
            for (int index : zoom)
            {
                length /= (double) list->size();
                at += length * index;
                list = &(*list)[(size_t) index].parts;
            }
            const double phase = owner.layerPhase (layer, pos - l.offset);   // its own loop, or (bars) the bar it is in
            if (phase >= at && phase < at + length)
            {
                const float x = (float) ((phase - at) / length) * (float) getWidth();
                g.setColour (theme::accent.withAlpha (0.18f));
                g.fillRect (juce::Rectangle<float> (x - 3.0f, card.getY(), 6.0f, card.getHeight()));
                g.setColour (theme::accent);
                g.fillRect (juce::Rectangle<float> (x - 1.0f, card.getY(), 2.0f, card.getHeight()));
                juce::Path tip;
                tip.addTriangle (x - 5.0f, card.getY() - 1.0f, x + 5.0f, card.getY() - 1.0f, x, card.getY() + 5.0f);
                g.fillPath (tip);
            }
        }
    }

    void RhythmTreeView::edit (const std::function<bool (std::vector<PolyNode>&)>& change)
    {
        auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        auto steps = polyStepsOf (l);
        if (! change (steps)) return;
        tidy (steps);
        int loops = l.loops;
        if (loops > 1)
        {
            // With loops the top level is the loops: one added or removed there = one loop more or less.
            if ((int) steps.size() > kMaxPolyLoops) return;
            loops = (int) steps.size();
            if (loops == 1 && ! steps[0].parts.empty()) { auto only = steps[0].parts; steps = only; }
        }
        owner.checkpoint();
        if (polyStoreSteps (l, steps))
        {
            l.loops = std::max (1, loops);
            owner.changed();
        }
    }

    void RhythmTreeView::split (const Path& path)
    {
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr) return false;
            if (node->parts.empty()) node->parts.assign (2, PolyNode {});
            else if ((int) node->parts.size() < kMaxPolyGroup) node->parts.push_back (PolyNode {});
            else return false;
            node->rest = false;
            return true;
        });
    }

    void RhythmTreeView::addBeside (const Path& path)
    {
        // One more beat right after this one, in the same group (a step: one more step); they all share the time.
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* list = listOf (steps, path);
            const int most = path.size() <= 1 ? kMaxPolyPulses : kMaxPolyGroup;
            if (list == nullptr || path.empty() || (int) list->size() >= most) return false;
            list->insert (list->begin() + path.back() + 1, PolyNode {});
            return true;
        });
    }

    void RhythmTreeView::fewerParts (const Path& path)
    {
        // A group loses its last part (2 parts left -> 1: it is a plain beat again); a plain beat stays as it is.
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr || node->parts.empty()) return false;
            node->parts.pop_back();
            return true;
        });
    }

    void RhythmTreeView::remove (const Path& path)
    {
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* list = listOf (steps, path);
            if (list == nullptr || path.empty() || path.back() >= (int) list->size() || list->size() <= 1) return false;
            list->erase (list->begin() + path.back());
            return true;
        });
    }

    void RhythmTreeView::toggleGroupRests (const Path& path)
    {
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr) return false;
            bool anySounds = false;
            std::function<void (const PolyNode&)> look = [&] (const PolyNode& n)
            {
                if (n.parts.empty()) anySounds = anySounds || ! n.rest;
                for (const auto& c : n.parts) look (c);
            };
            look (*node);
            std::function<void (PolyNode&)> set = [&] (PolyNode& n)
            {
                if (n.parts.empty()) n.rest = anySounds;
                for (auto& c : n.parts) set (c);
            };
            set (*node);
            return true;
        });
    }

    void RhythmTreeView::zoomTo (const Path& path)
    {
        zoom = path;
        validZoom();
        owner.changed();   // the editor's height follows the levels shown
    }

    void RhythmTreeView::mouseDown (const juce::MouseEvent& e)
    {
        owner.grabKeyboardFocus();   // Ctrl + Z / Ctrl + Y
        const auto at = e.position;
        for (const auto& [box, path] : crumbs())
            if (box.contains (at)) { zoomTo (path); return; }
        const int i = blockAt (at);
        if (i < 0) return;
        const auto b = layoutBlocks()[(size_t) i];
        const bool right = e.mods.isPopupMenu();
        // Shift: the beats around it (its group) get one more / one fewer. Alt: the beat itself gets more / fewer parts.
        if (e.mods.isShiftDown()) { if (right) remove (b.path); else addBeside (b.path); return; }
        if (e.mods.isAltDown())   { if (right) fewerParts (b.path); else split (b.path); return; }
        if (right)
        {
            // A right click on a hit: how often it plays, 100 -> 75 -> 50 -> 25 -> 100 %.
            if (b.group || b.hit < 0) return;
            auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
            const int now = l.hitChance[(size_t) b.hit];
            owner.checkpoint();
            polySetChance (l, b.hit, now > 75 ? 75 : now > 50 ? 50 : now > 25 ? 25 : 100);
            owner.changed();
            return;
        }
        if (b.group && e.mods.isCommandDown()) { zoomTo (b.path); return; }   // Ctrl + click: open the group
        if (b.group) { toggleGroupRests (b.path); return; }                   // all its hits silent / sound
        owner.checkpoint();
        polyToggleRest (owner.poly.layers[(size_t) owner.selectedLayer], b.hit);
        owner.changed();
    }

    juce::String RhythmTreeView::getTooltip()
    {
        const auto at = getMouseXYRelative().toFloat();
        for (const auto& [box, path] : crumbs())
            if (box.contains (at))
                return "Zoom out\nShows this part again" + juce::String (path.empty() ? " (the whole cycle)." : ".");
        const int i = blockAt (at);
        if (i >= 0)
        {
            const auto b = layoutBlocks()[(size_t) i];
            if (b.group)
                return "Group of " + juce::String (b.parts) + "\nIts parts share its time evenly. Click to make all its hits "
                       "silent (click again: they sound again). Ctrl + click opens it: it fills the whole width, so its "
                       "parts are easy to edit; the path on top goes back.\n"
                       "Shift + click / right click = one more / one fewer beat beside it.\n"
                       "Alt + click / right click = one more / one fewer part inside it.";
            const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
            return "Hit " + juce::String (b.hit + 1) + (b.rest ? " (silent)" : "") + "\nLasts "
                 + juce::String (l.hitLength[(size_t) b.hit] * polyLayerBeats (owner.poly, owner.selectedLayer), 3) + " beats. Click to make it "
                 + (b.rest ? "sound again." : "silent (a rest).")
                 + (l.hitChance[(size_t) b.hit] < 100 ? "\nPlays " + juce::String ((int) l.hitChance[(size_t) b.hit]) + "% of the time." : juce::String())
                 + "\nRight click = how often it plays (100 / 75 / 50 / 25 %)."
                   "\nShift + click / right click = one more beat right after it / remove it (its group shares the time).\n"
                   "Alt + click = split it into 2 parts.";
        }
        return "Step editor\nThe selected layer's steps as blocks over time (click a layer's row or lane to choose it). "
               "A group sits above its parts. Click a group = all its hits silent / sound; Ctrl + click a group to open it; the path on top goes back (Backspace = one level back). "
               "Click a hit: silent / sound.\n"
               "Shift + click / right click a block = one more / one fewer beat in its group. "
               "Alt + click / right click = one more / one fewer part inside it.";
    }

    // =========================================================================
    void LearnView::update()
    {
        lesson = polyLesson (owner.poly);
        grid = polyCountingGrid (owner.poly);
        repaint();
    }

    juce::TextLayout LearnView::layoutFor (const juce::String& heading, const juce::String& body, float width) const
    {
        juce::AttributedString s;
        s.append (heading + "\n", juce::Font (juce::FontOptions (14.0f, juce::Font::bold)), theme::accent);
        s.append (body, juce::Font (juce::FontOptions (13.5f)), theme::text);
        s.setLineSpacing (2.0f);
        juce::TextLayout layout;
        layout.createLayout (s, width);
        return layout;
    }

    int LearnView::gridHeight() const
    {
        if (grid <= 0) return 0;
        int audible = 0;
        for (int i = 0; i < owner.poly.numLayers; ++i) audible += polyAudible (owner.poly, i) ? 1 : 0;
        return (audible + 2) * 17 + 10;
    }

    int LearnView::heightFor (int width) const
    {
        const float w = (float) width - 24.0f;
        float h = 12.0f;
        h += layoutFor ("What it is", lesson.what, w).getHeight() + 10.0f;
        h += layoutFor ("Where the layers meet", lesson.meet, w).getHeight() + 10.0f;
        h += layoutFor ("How to count it", lesson.count, w).getHeight() + 6.0f + (float) gridHeight();
        h += layoutFor ("Practise it, slow to fast", lesson.exercises, w).getHeight() + 12.0f;
        return (int) std::ceil (h);
    }

    void LearnView::paint (juce::Graphics& g)
    {
        g.setColour (theme::background.withAlpha (0.6f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
        const float w = (float) getWidth() - 24.0f;
        float y = 12.0f;
        auto section = [&] (const juce::String& heading, const std::string& body, float after)
        {
            const auto layout = layoutFor (heading, body, w);
            layout.draw (g, { 12.0f, y, w, layout.getHeight() });
            y += layout.getHeight() + after;
        };
        section ("What it is", lesson.what, 10.0f);
        section ("Where the layers meet", lesson.meet, 10.0f);
        section ("How to count it", lesson.count, 6.0f);

        // The counting grid: the counts on top, a row per layer with its hits filled in, then all of them together.
        if (grid > 0)
        {
            const auto& p = owner.poly;
            const float label = 74.0f, cell = std::min (24.0f, (w - label) / (float) grid);
            float row = y;
            auto rowLabel = [&] (const juce::String& text, juce::Colour col)
            {
                g.setColour (col);
                g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
                g.drawText (text, juce::Rectangle<float> (12.0f, row, label - 4.0f, 16.0f), juce::Justification::centredLeft);
            };
            rowLabel ("Count", theme::textDim);
            g.setFont (juce::FontOptions (cell < 16.0f ? 9.5f : 12.0f));
            for (int k = 0; k < grid; ++k)
                g.drawText (juce::String (k + 1), juce::Rectangle<float> (12.0f + label + k * cell, row, cell, 16.0f), juce::Justification::centred);
            row += 17.0f;
            std::vector<bool> together ((size_t) grid, false);
            auto cells = [&] (const std::vector<bool>& on, juce::Colour col)
            {
                for (int k = 0; k < grid; ++k)
                {
                    const auto r = juce::Rectangle<float> (12.0f + label + k * cell, row, cell, 16.0f).reduced (1.5f, 1.5f);
                    g.setColour (on[(size_t) k] ? col : theme::panelLight.withAlpha (0.5f));
                    g.fillRoundedRectangle (r, 3.0f);
                }
                row += 17.0f;
            };
            for (int i = 0; i < p.numLayers; ++i)
            {
                if (! polyAudible (p, i)) continue;
                std::vector<bool> on ((size_t) grid, false);
                for (int k : polyGridHits (p, i, grid)) on[(size_t) k] = together[(size_t) k] = true;
                rowLabel ("Layer " + juce::String (i + 1), owner.colourOf (i));
                cells (on, owner.colourOf (i));
            }
            rowLabel ("Together", theme::text);
            cells (together, theme::text.withAlpha (0.85f));
            y = row + 10.0f;
        }
        section ("Practise it, slow to fast", lesson.exercises, 0.0f);
    }

    // =========================================================================
    LayerRow::LayerRow (PolyrhythmPanel& o, int i) : owner (o), index (i)
    {
        pulses.setSliderStyle (juce::Slider::IncDecButtons);
        pulses.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 34, 26);
        pulses.setRange (1, kMaxPolyPulses, 1);
        pulses.setTooltip ("Steps\nHow many even steps this layer has in one cycle (1 to 64). "
                           "3 against 2 = one layer with 3 steps and one with 2.\n"
                           "A step can be split into faster even hits: drag its dot up in the lanes. Steps you split keep "
                           "their split when you change this number.");
        pulses.onValueChange = [this] { changed(); };
        addAndMakeVisible (pulses);

        offset.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        offset.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 24);
        offset.textFromValueFunction = [] (double v) { return showBeats (v); };
        offset.valueFromTextFunction = [] (const juce::String& t) { return parseBeats (t); };
        offset.setDoubleClickReturnValue (true, 0.0);
        offset.setTooltip ("Offset (beats)\nA knob: drag up (or right) = this layer comes later, down (or left) = earlier. "
                           "It snaps to 1/48 of a beat (8ths, 16ths and triplets). Hold Shift while dragging for fine moves "
                           "(8 times slower, 1/192 beat). Or type any value in the box, fractions too: 1/2, 1/3, -1/8, 0.3. "
                           "Double-click the knob = back to 0.\n"
                           "An offset turns the polygon and moves the dots in the lanes.");
        offset.onValueChange = [this] { changed(); };
        addAndMakeVisible (offset);

        for (int s = 0; s < (int) PolySound::NumSounds; ++s)
            sound.addItem (polySoundName ((PolySound) s), s + 1);
        sound.setTooltip ("Sound\nThe sound of this layer. Wood block, Clave, Click, Bell and Soft beep follow the Note; "
                          "the drums do not. Different sounds (or notes) make the layers easy to tell apart.");
        sound.onChange = [this] { changed(); };
        addAndMakeVisible (sound);

        // Length = how many (countBox) of a unit (unitBox), or the Cycle.
        unitBox.addItem ("Cycle", 1);
        for (int k = 0; k < (int) std::size (kLengthUnits); ++k)
        {
            if (k == 3) unitBox.addSeparator();   // triplets, 5s and 7s below
            unitBox.addItem (kLengthUnits[k].shortName, k + 2);
        }
        countBox.setSliderStyle (juce::Slider::LinearBarVertical);
        countBox.setRange (1.0, 64.0, 1.0);
        countBox.setValue (4.0, juce::dontSendNotification);
        countBox.setTextBoxIsEditable (true);
        countBox.setMouseDragSensitivity (300);
        countBox.setColour (juce::Slider::trackColourId, juce::Colours::transparentBlack);
        countBox.onValueChange = [this] { changed(); };
        addAndMakeVisible (countBox);
        juce::String lengthTip ("Length\n\"Cycle\": this layer spreads its steps over the shared cycle (a polyrhythm: 3 against 2 "
                           "in the same time).\nAn own length (5 sixteenths, 7 eighths, 3 beats...): the layer loops on its own "
                           "and drifts against the cycle (a polymeter: groups of 5 against 7 on the same 16th pulse). Its "
                           "steps are spread over that length, so 5 steps in 5 sixteenths = one step per 16th. "
                           "It lines up with the cycle again after a while; the Learn box says when.\n"
                           "Pick a unit (32nds, 16ths, 8ths, beats; 16th / 8th / quarter triplets; 16th quintuplets = 5 in a "
                           "beat, 8th quintuplets = 5 in 2 beats, 16th septuplets = 7 in a beat), then how many: any count, "
                           "even ones too (6 sixteenths, 4 eighths...).\n"
                           "The number: drag it up / down, or double-click and type.");
        unitBox.setTooltip (lengthTip);
        countBox.setTooltip (lengthTip);
        unitBox.onChange = [this] { changed(); };
        addAndMakeVisible (unitBox);

        note.setSliderStyle (juce::Slider::IncDecButtons);
        note.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 40, 26);
        note.setRange (24, 108, 1);
        note.textFromValueFunction = [] (double v) { return juce::String (midiNoteName ((int) v)); };
        note.valueFromTextFunction = [] (const juce::String& t)
        {
            if (const auto n = parseMidiNote (t.trim().toStdString())) return (double) *n;
            return t.getDoubleValue();
        };
        note.setTooltip ("Note\nThe pitch of this layer's sound (type C5, F#4...). "
                         "It is also the MIDI note this layer sends (MIDI out), so on a drum track it picks the drum "
                         "(C1 = kick, D1 = snare, F#1 = hi-hat). Write to Play & Write uses it too: each layer goes on "
                         "its own string at this note (an octave up or down when it does not fit).");
        note.onValueChange = [this] { changed(); };
        addAndMakeVisible (note);

        target.addItem ("Chords", 1);
        for (int s = 0; s < kMaxStrings; ++s) target.addItem ("String " + juce::String (s + 1), s + 2);
        target.addItem ("Not used", 100);
        target.setTooltip ("To tab\nWhere this layer's hits go when you press 'Re-time selection': the notes selected in "
                           "Play & Write keep their pitches and move onto the hits.\n"
                           "Chords: the selected notes that no string layer takes, a chord (notes starting together) at a time.\n"
                           "String 1, 2...: the selected notes on that string, one at a time, so every string can have its "
                           "own rhythm (string 1 = the highest).\n"
                           "Not used: this layer is left out.\n"
                           "The notes are used in order, again from the first when there are more hits. Layers aimed at the "
                           "same place play together.");
        target.onChange = [this] { changed(); };
        addAndMakeVisible (target);

        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (0.0, 1.0, 0.01);
        volume.setTooltip ("Volume\nHow loud this layer is. Turn the layer you know down to test the other one.");
        volume.onValueChange = [this] { changed(); };
        addAndMakeVisible (volume);

        mute.setClickingTogglesState (true);
        mute.setColour (juce::TextButton::buttonOnColourId, theme::bad);
        mute.setTooltip ("Mute\nSilences this layer (it stays in the picture, dimmed).");
        mute.onClick = [this] { changed(); };
        addAndMakeVisible (mute);

        solo.setClickingTogglesState (true);
        solo.setColour (juce::TextButton::buttonOnColourId, theme::accent);
        solo.setColour (juce::TextButton::textColourOnId, theme::onAccent);
        solo.setTooltip ("Solo\nHear only the soloed layers (more than one can be soloed).");
        solo.onClick = [this] { changed(); };
        addAndMakeVisible (solo);

        remove.setTooltip ("Remove\nRemoves this layer.");
        remove.onClick = [this] { owner.removeLayer (index); };
        addAndMakeVisible (remove);

        refresh();
    }

    void LayerRow::refresh()
    {
        const auto& p = owner.poly;
        const auto& l = p.layers[(size_t) index];
        pulses.setRange (1, l.loops > 1 ? kMaxPolyGroup : kMaxPolyPulses, 1);   // with loops: steps in each loop
        pulses.setValue (polyLoopSteps (l), juce::dontSendNotification);
        offset.setRange (-p.cycleBeats, p.cycleBeats, 0.0);
        offset.setValue (l.offset, juce::dontSendNotification);
        sound.setSelectedId ((int) l.sound + 1, juce::dontSendNotification);
        {
            if (l.length <= 0.0) unitBox.setSelectedId (1, juce::dontSendNotification);
            else if (const auto [unit, count] = lengthShown (l); unit >= 0)
            {
                unitBox.setSelectedId (unit + 2, juce::dontSendNotification);
                countBox.setRange (1.0, (double) std::max (count, kLengthUnits[unit].most), 1.0);
                countBox.setValue (count, juce::dontSendNotification);
            }
            else
                unitBox.setText (juce::String (l.length, 3) + " beats", juce::dontSendNotification);   // typed in a file
            countBox.setEnabled (unitBox.getSelectedId() > 1);
        }
        note.setValue (l.note, juce::dontSendNotification);
        target.setSelectedId (l.target < 0 ? 100 : l.target + 1, juce::dontSendNotification);
        volume.setValue (l.volume, juce::dontSendNotification);
        mute.setToggleState (l.muted, juce::dontSendNotification);
        solo.setToggleState (l.solo, juce::dontSendNotification);
        remove.setEnabled (p.numLayers > 0);
    }

    void LayerRow::changed()
    {
        auto& l = owner.poly.layers[(size_t) index];
        if (const int steps = (int) pulses.getValue(); steps != polyLoopSteps (l))
            polySetSteps (l, steps);   // in every loop
        l.offset = offset.getValue();
        l.sound = (PolySound) std::max (0, sound.getSelectedId() - 1);
        if (const int id = unitBox.getSelectedId(); id > 1)
        {
            const auto& u = kLengthUnits[(size_t) (id - 2)];
            const int count = juce::jlimit (1, u.most, (int) countBox.getValue());
            l.lengthUnit = u.units;
            l.length = u.units * count / (double) kPolyGrid;
        }
        else if (id == 1)
            l.length = 0.0;
        l.note = (int) note.getValue();
        l.target = target.getSelectedId() == 100 ? -1 : std::max (0, target.getSelectedId() - 1);
        l.volume = (float) volume.getValue();
        l.muted = mute.getToggleState();
        l.solo = solo.getToggleState();
        owner.changed();
    }

    void LayerRow::resized()
    {
        // The controls stay one line high, level with the lane's dots (a row with brackets is taller).
        auto r = getLocalBounds().withTrimmedTop (std::max (0, getHeight() - LanesView::kRow)).reduced (0, 3);
        juce::Component* parts[] { nullptr, &pulses, &offset, nullptr, &sound, &note, &target, &volume, &mute, &solo, &remove };
        for (size_t k = 0; k < std::size (kColumns); ++k)
        {
            auto cell = r.removeFromLeft (kColumns[k]);
            r.removeFromLeft (kGap);
            if (parts[k] != nullptr) parts[k]->setBounds (cell);
            else if (k == 3)
            {
                countBox.setBounds (cell.removeFromLeft (36));   // Length: count, then unit
                cell.removeFromLeft (4);
                unitBox.setBounds (cell);
            }
        }
    }

    juce::Rectangle<float> LayerRow::chipArea() const
    {
        // Level with the controls (they sit at the row's bottom).
        return { 2.0f, (float) std::max (0, getHeight() - LanesView::kRow) + 5.0f, 26.0f, (float) LanesView::kRow - 10.0f };
    }

    void LayerRow::mouseDown (const juce::MouseEvent& e)
    {
        owner.selectLayer (index);
        movingLayer = chipArea().expanded (2.0f).contains (e.position);
    }

    void LayerRow::mouseMove (const juce::MouseEvent& e)
    {
        setMouseCursor (chipArea().expanded (2.0f).contains (e.position) ? juce::MouseCursor::DraggingHandCursor
                                                                         : juce::MouseCursor::NormalCursor);
    }

    void LayerRow::mouseDrag (const juce::MouseEvent& e)
    {
        if (movingLayer && (owner.layerDragging() || std::abs (e.getDistanceFromDragStartY()) > 3))
        {
            toFront (false);   // above the rows it passes
            owner.dragLayer (index, e.getScreenY());
        }
    }

    void LayerRow::mouseUp (const juce::MouseEvent&)
    {
        if (movingLayer && owner.layerDragging())
            owner.dropLayer();   // it eases into its place; the rows are rebuilt after this click
        movingLayer = false;
    }

    juce::String LayerRow::getTooltip()
    {
        if (chipArea().expanded (2.0f).contains (getMouseXYRelative().toFloat()))
            return "Layer " + juce::String (index + 1) + "\nClick: show its steps in the step editor and its pattern above.\n"
                   "Drag up or down: move the layer to another place; the other layers slide out of its way. Its colour "
                   "goes with it. The top layer is layer 1 (it keeps playing in Gaps).\n"
                   "Ctrl + D: a copy of the selected layer right under it.";
        return {};
    }

    void LayerRow::paint (juce::Graphics& g)
    {
        const auto chip = chipArea();
        g.setColour (owner.colourOf (index));
        g.fillRoundedRectangle (chip, 5.0f);
        if (owner.selectedLayer == index)   // its pattern is in the Pattern box
        {
            g.setColour (theme::text);
            g.drawRoundedRectangle (chip.expanded (1.5f), 6.0f, 1.5f);
        }
        g.setColour (theme::onAccent);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (juce::String (index + 1), chip, juce::Justification::centred);
    }

    // =========================================================================
    PolyrhythmPanel::PolyrhythmPanel (GuitarLabProcessor& p)
        : proc (p), vblank (this, [this] (double) { frame(); })
    {
        theme::primary (playButton);
        playButton.setTooltip ("Play / Stop\nPlays all layers in a loop (or click the picture). Every hit is a MIDI note "
                               "(see MIDI out), and with the Built-in sound on you also hear the layers' own sounds. "
                               "It stops when you open another tab.");
        playButton.onClick = [this] { togglePlay(); };
        addAndMakeVisible (playButton);

        auto label = [this] (juce::Label& l, const juce::String& text, const juce::String& tip)
        {
            l.setText (text, juce::dontSendNotification);
            l.setJustificationType (juce::Justification::centredRight);
            l.setTooltip (tip);
            addAndMakeVisible (l);
        };

        const juce::String tempoTip ("Tempo\nBeats per minute of the cycle's beats (the numbers round the picture). "
                                     "Slow it down to learn a new polyrhythm. This tab has its own tempo; "
                                     "Play & Write keeps its own.");
        label (tempoLabel, "Tempo", tempoTip);
        tempo.setSliderStyle (juce::Slider::LinearHorizontal);
        tempo.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
        tempo.setRange (20.0, 300.0, 1.0);
        tempo.setTextValueSuffix (" BPM");
        tempo.setTooltip (tempoTip);
        tempo.onValueChange = [this] { poly.bpm = tempo.getValue(); changed(); };
        addAndMakeVisible (tempo);

        const juce::String cycleTip ("Cycle\nHow many beats one cycle lasts: every layer spreads its hits evenly over it, "
                                     "and all layers start again together after it. 4 = one bar of 4/4, 3.5 = one bar of 7/8.");
        label (cycleLabel, "Cycle", cycleTip);
        cycle.setSliderStyle (juce::Slider::IncDecButtons);
        cycle.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 70, 26);
        cycle.setRange (0.5, 16.0, 0.5);
        cycle.setTextValueSuffix (" beats");
        cycle.setTooltip (cycleTip);
        cycle.onValueChange = [this] { poly.cycleBeats = cycle.getValue(); changed (true); };
        addAndMakeVisible (cycle);

        presetBox.setTextWhenNothingSelected ("Presets...");
        refreshPresetBox();
        presetBox.setTooltip ("Presets\nSave as preset...: saves everything on this tab now as your own preset (a snapshot): "
                              "the layers with their patterns, sounds, lengths and loops, tempo, cycle, bars, Speed up, Gaps, "
                              "chance, MIDI out, Full period and how many cycles to write. Type a name, press Enter (Esc = cancel). "
                              "A preset with the same name is replaced.\n"
                              "My presets: loading one brings all of that back (Undo goes back). Delete moves the file to the "
                              "Recycle Bin. They are shared by all projects and the standalone app, saved as small text files in:\n"
                              + snapshotFolder.getFullPathName() + "\n"
                              "Rhythms: common polyrhythms (3:2, 4:3, 5:4 ...) and big stacks (2 to 8 = seven layers). "
                              "They replace the layers; tempo, cycle and practice settings stay.");
        presetBox.onChange = [this]
        {
            const int id = presetBox.getSelectedId();
            presetBox.setSelectedId (0, juce::dontSendNotification);
            if (id == kSaveSnapshotId)
            {
                presetName.clear();
                presetName.setVisible (true);
                presetName.grabKeyboardFocus();
            }
            else if (id >= kDeleteSnapshotId)
            {
                if (id - kDeleteSnapshotId < snapshotFiles.size()) snapshotFiles[id - kDeleteSnapshotId].moveToTrash();
                refreshPresetBox();
            }
            else if (id >= kSnapshotId)
            {
                if (id - kSnapshotId < snapshotFiles.size()) loadSnapshot (snapshotFiles[id - kSnapshotId]);
            }
            else if (id >= 1 && id <= (int) polyPresets().size())
            {
                checkpoint();
                polyApplyPreset (poly, polyPresets()[(size_t) id - 1]);
                changed (true);
            }
        };
        addAndMakeVisible (presetBox);

        presetName.setTextToShowWhenEmpty ("Preset name, then Enter", theme::textDim);
        presetName.setTooltip (presetBox.getTooltip());
        presetName.onReturnKey = [this]
        {
            if (presetName.getText().trim().isNotEmpty()) saveSnapshot (presetName.getText());
            presetName.setVisible (false);
        };
        presetName.onEscapeKey = [this] { presetName.setVisible (false); };
        presetName.onFocusLost = [this] { presetName.setVisible (false); };
        addChildComponent (presetName);

        addButton.setTooltip ("+ Layer\nAdds a layer under the others (up to 16), starting with one step. "
                              "Set its steps, offset and sound in its row.");
        addButton.onClick = [this] { addLayer(); };

        retimeButton.setTooltip ("Re-time selection\nSelect notes in Play & Write first. They keep their pitches and move "
                                 "onto this rhythm's hits, for the cycles set next to Write (from where the first selected "
                                 "note starts). Each layer's 'To tab' says which notes it takes: Chords, or the notes on one "
                                 "string. The notes are used in order, again from the first when there are more hits; each "
                                 "rings until the next hit. One Undo in Play & Write takes it back.");
        retimeButton.onClick = [this] { if (onRetime) onRetime (std::max (1, writeCyclesBox.getSelectedId())); };
        addAndMakeVisible (retimeButton);
        fromNotesButton.setTooltip ("+ Layer from selection\nThe rhythm of the notes selected in Play & Write as new layers: "
                                    "a hit where each note starts, rests in between, on the coarsest grid that holds them (16ths, "
                                    "triplets, 32nds, 5s or 7s in a beat), whole beats long from the first note to the end of the "
                                    "last. Pitches are not used. A menu asks:\n"
                                    "One layer: every string together (notes starting together = one hit).\n"
                                    "One layer per string: each string's own rhythm, all as long and starting together, with "
                                    "'To tab' set to its string, so Re-time selection puts each rhythm back on its string.");
        fromNotesButton.onClick = [this]
        {
            juce::PopupMenu menu;
            menu.addItem (1, "One layer: all strings together");
            menu.addItem (2, "One layer per string");
            juce::Component::SafePointer<PolyrhythmPanel> safe (this);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fromNotesButton), [safe] (int chosen)
            {
                if (safe == nullptr || chosen == 0) return;
                const auto selection = safe->selectedNotes ? safe->selectedNotes() : std::vector<int>();
                Polyrhythm next = safe->poly;
                std::string error;
                if (! polyLayerFromNotes (next, safe->proc.phrase, selection, &error, chosen == 2))
                {
                    safe->flashButton (safe->fromNotesButton, juce::String (error));
                    return;
                }
                safe->checkpoint();
                safe->poly = next;
                safe->changed (true);
                safe->selectLayer (safe->poly.numLayers - 1);
            });
        };
        addAndMakeVisible (fromNotesButton);
        diceBox.addItem ("Chance: new roll each time", 1);
        diceBox.addItem ("Chance: rolled once", 2);
        diceBox.setTooltip ("Hits that play only sometimes (right-click a hit in the step editor: 75 / 50 / 25 %)\n"
                            "New roll each time: every time round the dice are rolled again, so it never repeats exactly.\n"
                            "Rolled once: the dice are rolled once for every hit in every loop of the full period, so the same "
                            "variation comes back each time round (good to learn it); Re-roll makes a new one.");
        diceBox.onChange = [this]
        {
            checkpoint();
            poly.rollOnce = diceBox.getSelectedId() == 2;
            rerollButton.setEnabled (poly.rollOnce);
            changed();
        };
        addAndMakeVisible (diceBox);
        loopsLabel.setJustificationType (juce::Justification::centredRight);
        loopsBox.setSliderStyle (juce::Slider::LinearBarVertical);
        loopsBox.setRange (1.0, (double) kMaxPolyLoops, 1.0);
        loopsBox.setMouseDragSensitivity (200);
        loopsBox.setTextBoxIsEditable (true);
        loopsBox.setColour (juce::Slider::trackColourId, juce::Colours::transparentBlack);
        const juce::String loopsTip ("Loops (the selected layer)\nHow many loops make up this layer's phrase (1 to 8). With 4, "
                                     "the layer plays 4 loops before it repeats, and each loop can be different: a fill in "
                                     "loop 4, a rest in loop 2... New loops start as copies of loop 1.\n"
                                     "In the step editor each loop is a block on top (Loop 1, Loop 2...): Ctrl + click one to "
                                     "edit only that loop. Shift + click / right click on a loop = one loop more / this loop "
                                     "removed. In the lanes a tick marks each loop's start (L1, L2...).");
        loopsLabel.setTooltip (loopsTip);
        loopsBox.setTooltip (loopsTip);
        loopsBox.onValueChange = [this]
        {
            if (poly.numLayers <= 0) return;
            auto& l = poly.layers[(size_t) std::clamp (selectedLayer, 0, poly.numLayers - 1)];
            if ((int) loopsBox.getValue() == l.loops) return;
            checkpoint();
            if (! polySetLoops (l, (int) loopsBox.getValue()))
                loopsBox.setValue (l.loops, juce::dontSendNotification);   // too many hits
            tree.zoomTo ({});
            changed (true);
        };
        addAndMakeVisible (loopsLabel);
        addAndMakeVisible (loopsBox);
        copyLoopButton.setTooltip ("Same as loop 1\nEvery loop of the selected layer becomes like its loop 1 again.");
        copyLoopButton.onClick = [this]
        {
            if (poly.numLayers <= 0) return;
            checkpoint();
            polyCopyLoop (poly.layers[(size_t) std::clamp (selectedLayer, 0, poly.numLayers - 1)], 0);
            changed (true);
        };
        addAndMakeVisible (copyLoopButton);
        rerollButton.setTooltip ("Re-roll\nA new variation for the hits that play only sometimes (when they are rolled once).");
        rerollButton.onClick = [this]
        {
            checkpoint();
            poly.rollSeed = (uint32_t) juce::Random::getSystemRandom().nextInt (0x7fffffff) + 1u;
            changed();
        };
        addAndMakeVisible (rerollButton);
        fullToggle.setTooltip ("Full period\nOff: the lanes show one cycle (the one playing), so layers with their own "
                               "length seem to drift.\nOn: the lanes show the whole stretch until every layer starts together "
                               "again (5 against 7 sixteenths = 35 sixteenths), with each cycle marked (C1, C2...) and every "
                               "place the layers meet in gold. Very long periods show their first 256 beats.");
        fullToggle.onClick = [this] { changed (true); };   // the page is laid out again (the lanes move)
        addAndMakeVisible (fullToggle);
        addAndMakeVisible (addButton);

        accentToggle.setTooltip ("Accent hit 1\nEach layer's first hit is louder (and a little bigger in the picture), "
                                 "so you hear where its cycle starts.");
        accentToggle.onClick = [this] { poly.accentFirst = accentToggle.getToggleState(); changed(); };
        addAndMakeVisible (accentToggle);

        followToggle.setTooltip ("Follow tempo\nOff: this tab has its own Tempo (and Speed up).\n"
                                 "On: it uses Play & Write's tempo (the DAW's when Sync to host is on and the DAW plays). "
                                 "While the DAW or Guitar Lab's own Play runs, the cycles are counted from their beat "
                                 "position, so they line up with the bars. Speed up is not used then.");
        followToggle.onClick = [this] { poly.followTempo = followToggle.getToggleState(); enableTempoControls(); changed(); };
        addAndMakeVisible (followToggle);

        rampToggle.setTooltip ("Speed up\nPractice from slow to fast: Play starts at the Tempo and gets faster by the step "
                               "every few cycles, up to the goal. The picture shows the tempo now.");
        rampToggle.onClick = [this] { poly.rampOn = rampToggle.getToggleState(); changed(); };
        addAndMakeVisible (rampToggle);

        const juce::String rampTip ("Speed up: goal\nThe tempo Speed up stops at. Lower than the Tempo = it slows down instead.");
        label (rampToLabel, "to", rampTip);
        rampTo.setSliderStyle (juce::Slider::LinearHorizontal);
        rampTo.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
        rampTo.setRange (20.0, 300.0, 1.0);
        rampTo.setTextValueSuffix (" BPM");
        rampTo.setTooltip (rampTip);
        rampTo.onValueChange = [this] { poly.rampTo = rampTo.getValue(); changed(); };
        addAndMakeVisible (rampTo);

        for (int step : { 1, 2, 3, 5, 10 }) rampStepBox.addItem ("+" + juce::String (step) + " BPM", step);
        rampStepBox.setTooltip ("Speed up: step\nHow much faster it gets each time.");
        rampStepBox.onChange = [this] { poly.rampStep = rampStepBox.getSelectedId(); changed(); };
        addAndMakeVisible (rampStepBox);

        for (int every : { 1, 2, 4, 8, 16 }) rampEveryBox.addItem ("every " + juce::String (every) + (every == 1 ? " cycle" : " cycles"), every);
        rampEveryBox.setTooltip ("Speed up: how often\nAfter how many cycles the tempo goes up by the step.");
        rampEveryBox.onChange = [this] { poly.rampEvery = rampEveryBox.getSelectedId(); changed(); };
        addAndMakeVisible (rampEveryBox);

        const juce::String gapTip ("Gaps\nTest yourself: in some cycles every layer but layer 1 goes silent. Keep the "
                                   "silent layers going in your head (or on the guitar) and check that you are still "
                                   "together when they come back.");
        label (gapLabel, "Gaps", gapTip);
        gapBox.addItem ("No gaps", 1);
        gapBox.addItem ("Every 2nd cycle silent", 2);
        gapBox.addItem ("2 cycles on, 2 off", 3);
        gapBox.setTooltip (gapTip);
        gapBox.onChange = [this] { poly.gap = gapBox.getSelectedId() - 1; changed(); };
        addAndMakeVisible (gapBox);

        const juce::String volumeTip ("Volume\nHow loud the polyrhythm is (all layers). Each layer also has its own volume.");
        label (volumeLabel, "Volume", volumeTip);
        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (0.0, 1.0, 0.01);
        volume.setTooltip (volumeTip);
        volume.onValueChange = [this] { poly.volume = (float) volume.getValue(); changed(); };
        addAndMakeVisible (volume);

        midiBox.addItem ("MIDI out: off", 100);
        for (int ch = 1; ch <= 16; ++ch) midiBox.addItem ("MIDI out: channel " + juce::String (ch), ch);
        midiBox.setTooltip ("MIDI out\nEvery hit is sent as a MIDI note on this channel: the layer's Note, louder for "
                            "accents and higher volume. Route it to a drum track in your DAW (channel 10 is the usual drum "
                            "channel; there C1 = kick, D1 = snare, F#1 = hi-hat).\n"
                            "Pick a channel your strings do not use: they start at the First channel in MIDI / Sound "
                            "settings (default 2), one channel per string.");
        midiBox.onChange = [this] { const int id = midiBox.getSelectedId(); poly.midiChannel = id == 100 ? 0 : id; changed(); };
        addAndMakeVisible (midiBox);

        for (int cycles : { 1, 2, 4, 8, 16 }) writeCyclesBox.addItem (juce::String (cycles) + (cycles == 1 ? " cycle" : " cycles"), cycles);
        writeCyclesBox.setSelectedId (2, juce::dontSendNotification);
        writeCyclesBox.setTooltip ("Cycles to write\nHow many cycles Write to Play & Write puts into the phrase.");
        addAndMakeVisible (writeCyclesBox);

        theme::primary (writeButton);
        writeButton.setTooltip ("Write to Play & Write\nWrites the polyrhythm into the phrase at the cursor: each heard layer "
                                "on its own string (at its Note), one note per hit, accents louder. Groups that do not fit "
                                "the beat are written as tuplets (3 in 2 beats...). Silent hits stay rests; Gaps are not "
                                "written. One Undo in Play & Write takes it all back.");
        writeButton.onClick = [this] { if (onWrite) onWrite (std::max (1, writeCyclesBox.getSelectedId())); };
        addAndMakeVisible (writeButton);

        const juce::String patternTip ("Pattern\nThe selected layer's steps as text (click a layer's row or its lane to "
                                       "select it). Each number is a hit, - is a rest. Brackets split one step into even "
                                       "parts: 1 (2 3) 4 (5 6 7 8) = 4 steps, the 2nd played as 2 hits and the 4th as 4, "
                                       "in the same time. Brackets may hold brackets: 1 (2 (3 4)) 5.\n"
                                       "Press Enter to use it. Dragging dots in the lanes does the same with the mouse.");
        patternLabel.setJustificationType (juce::Justification::centredRight);
        patternLabel.setTooltip (patternTip);
        addAndMakeVisible (patternLabel);
        patternBox.setTooltip (patternTip);
        patternBox.setFont (juce::FontOptions (14.0f));
        patternBox.onReturnKey = [this] { applyPattern(); };
        patternBox.onFocusLost = [this] { applyPattern(); };

        barsLabel.setText ("Bars", juce::dontSendNotification);
        barsLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (barsLabel);
        barsBox.setTextToShowWhenEmpty ("e.g. 7/8 9/8", theme::textDim);
        barsBox.setTooltip ("Bars (changing meters)\nType bars to play in turn, then again: 7/8 9/8, or 4/4 4/4 4/4 7/8, "
                            "or in beats: 3.5 4.5. Press Enter. Empty = every cycle is the Cycle length.\n"
                            "A layer on \"Cycle\" spreads its steps over each bar (closer together in a short bar); layers "
                            "with their own length just keep going across the bars. The cycle numbers (C1, C2...), Gaps "
                            "and Speed up count bars, and the full period covers the whole list.");
        barsLabel.setTooltip (barsBox.getTooltip());
        barsBox.onReturnKey = [this] { applyBars(); };
        barsBox.onFocusLost = [this] { applyBars(); };
        addAndMakeVisible (barsBox);
        patternBox.onEscapeKey = [this] { patternBox.giveAwayKeyboardFocus(); showPattern(); };
        addAndMakeVisible (patternBox);

        addAndMakeVisible (polygon);
        addAndMakeVisible (lanes);
        addAndMakeVisible (tree);
        addAndMakeVisible (learn);

        undoButton.setTooltip ("Undo (Ctrl + Z)\nTakes back the last change in this tab: a split, a silent hit, a layer, "
                               "a preset, a slider move (one drag = one step). The history stays while the plugin is open.");
        undoButton.onClick = [this] { undo(); };
        addAndMakeVisible (undoButton);
        redoButton.setTooltip ("Redo (Ctrl + Y)\nBrings back what Undo took back (until you change something else).");
        redoButton.onClick = [this] { redo(); };
        addAndMakeVisible (redoButton);
        setWantsKeyboardFocus (true);

        memory.remember (writeCyclesBox, "writeCycles");
        memory.remember (fullToggle, "fullPeriod");
        refresh();
    }

    PolyrhythmPanel::~PolyrhythmPanel()
    {
        proc.setPolyPlaying (false);   // nobody can stop it once the window is gone
    }

    void PolyrhythmPanel::refresh()
    {
        tempo.setValue (poly.bpm, juce::dontSendNotification);
        cycle.setValue (poly.cycleBeats, juce::dontSendNotification);
        cycle.setEnabled (! polyHasBars (poly));   // the bar list sets the cycles then
        if (! barsBox.hasKeyboardFocus (true)) barsBox.setText (polyBarsText (poly), juce::dontSendNotification);
        accentToggle.setToggleState (poly.accentFirst, juce::dontSendNotification);
        rampToggle.setToggleState (poly.rampOn, juce::dontSendNotification);
        rampTo.setValue (poly.rampTo, juce::dontSendNotification);
        if (rampStepBox.indexOfItemId ((int) poly.rampStep) < 0) poly.rampStep = 5.0;
        rampStepBox.setSelectedId ((int) poly.rampStep, juce::dontSendNotification);
        if (rampEveryBox.indexOfItemId (poly.rampEvery) < 0) poly.rampEvery = 4;
        rampEveryBox.setSelectedId (poly.rampEvery, juce::dontSendNotification);
        gapBox.setSelectedId (poly.gap + 1, juce::dontSendNotification);
        followToggle.setToggleState (poly.followTempo, juce::dontSendNotification);
        diceBox.setSelectedId (poly.rollOnce ? 2 : 1, juce::dontSendNotification);
        rerollButton.setEnabled (poly.rollOnce);
        midiBox.setSelectedId (poly.midiChannel == 0 ? 100 : poly.midiChannel, juce::dontSendNotification);
        enableTempoControls();
        volume.setValue (poly.volume, juce::dontSendNotification);
        rebuildRows();
        showPattern();
        learn.update();
        if (proc.work.polyCurrent.empty() || proc.work.polyCurrent != polyToText (poly))
            proc.work.polyCurrent = polyToText (poly);   // a loaded project: Undo starts from here
        undoButton.setEnabled (! proc.work.undoSteps.empty());
        redoButton.setEnabled (! proc.work.redoSteps.empty());
        resized();
        repaint();
        if (onHeightChanged) onHeightChanged();   // rows with brackets are taller: the page may need more room
    }

    void PolyrhythmPanel::selectLayer (int index)
    {
        if (index != selectedLayer) tree.layerChanged();
        selectedLayer = std::clamp (index, 0, std::max (0, poly.numLayers - 1));
        showPattern();
        resized();
        tree.repaint();
        if (onHeightChanged) onHeightChanged();
        for (auto* row : rows) row->repaint();
    }

    void PolyrhythmPanel::showPattern()
    {
        selectedLayer = std::clamp (selectedLayer, 0, std::max (0, poly.numLayers - 1));
        patternLabel.setText (poly.numLayers > 0 ? "Layer " + juce::String (selectedLayer + 1) + " pattern" : juce::String ("No layers"),
                              juce::dontSendNotification);
        patternBox.setEnabled (poly.numLayers > 0);
        {
            const bool any = poly.numLayers > 0;
            const int loops = any ? poly.layers[(size_t) selectedLayer].loops : 1;
            loopsLabel.setText ("Layer " + juce::String (selectedLayer + 1) + " loops", juce::dontSendNotification);
            loopsLabel.setColour (juce::Label::textColourId, any ? colourOf (selectedLayer) : theme::textDim);
            loopsBox.setValue (loops, juce::dontSendNotification);
            loopsBox.setEnabled (any);
            copyLoopButton.setEnabled (any && loops > 1);
        }
        if (poly.numLayers <= 0) { patternBox.setText ({}, juce::dontSendNotification); return; }
        patternLabel.setColour (juce::Label::textColourId, colourOf (selectedLayer));
        if (! patternBox.hasKeyboardFocus (true))
        {
            patternBox.setText (poly.layers[(size_t) selectedLayer].patternText(), juce::dontSendNotification);
            patternBox.setColour (juce::TextEditor::outlineColourId, theme::outline);
        }
    }

    void PolyrhythmPanel::flashButton (juce::TextButton& b, const juce::String& text)
    {
        const auto name = b.getName().isNotEmpty() ? b.getName() : b.getButtonText();
        b.setName (name);
        b.setButtonText (text);
        juce::Component::SafePointer<juce::TextButton> safe (&b);
        juce::Timer::callAfterDelay (3000, [safe, name] { if (safe != nullptr) safe->setButtonText (name); });
    }

    void PolyrhythmPanel::refreshPresetBox()
    {
        snapshotFiles = snapshotFolder.findChildFiles (juce::File::findFiles, false, "*.glpoly");
        snapshotFiles.sort();
        presetBox.clear (juce::dontSendNotification);
        presetBox.addItem ("Save as preset...", kSaveSnapshotId);
        if (! snapshotFiles.isEmpty())
        {
            presetBox.addSectionHeading ("My presets");
            juce::PopupMenu remove;
            for (int i = 0; i < snapshotFiles.size(); ++i)
            {
                presetBox.addItem (snapshotFiles[i].getFileNameWithoutExtension(), kSnapshotId + i);
                remove.addItem (kDeleteSnapshotId + i, snapshotFiles[i].getFileNameWithoutExtension());
            }
            presetBox.getRootMenu()->addSubMenu ("Delete one of my presets", remove);
        }
        presetBox.addSectionHeading ("Rhythms");
        int id = 1;
        for (const auto& preset : polyPresets())
            presetBox.addItem (preset.name, id++);
    }

    bool PolyrhythmPanel::saveSnapshot (const juce::String& name)
    {
        const auto legal = juce::File::createLegalFileName (name.trim());
        if (legal.isEmpty()) return false;
        // The rhythm as the project saves it, then the view: Full period, cycles to write.
        const auto text = juce::String (polyToText (poly)) + "VIEW " + juce::String (fullToggle.getToggleState() ? 1 : 0)
                        + " " + juce::String (writeCyclesBox.getSelectedId()) + "\n";
        const auto file = snapshotFolder.getChildFile (legal + ".glpoly");
        const bool ok = snapshotFolder.createDirectory() && file.replaceWithText (text, false, false, "\n");
        refreshPresetBox();
        return ok;
    }

    bool PolyrhythmPanel::loadSnapshot (const juce::File& file)
    {
        const auto text = file.loadFileAsString().removeCharacters ("\r");   // a file edited by hand may have CR LF
        if (! text.startsWith ("POLY")) return false;
        checkpoint();
        poly = polyFromText (text.toStdString());
        changed (true);
        refresh();
        for (const auto& line : juce::StringArray::fromLines (text))
            if (line.startsWith ("VIEW "))
            {
                const auto v = juce::StringArray::fromTokens (line.substring (5), " ", "");
                if (v.size() >= 2 && writeCyclesBox.indexOfItemId (v[1].getIntValue()) >= 0)
                    writeCyclesBox.setSelectedId (v[1].getIntValue(), juce::sendNotificationSync);
                if (v.size() >= 1) fullToggle.setToggleState (v[0] == "1", juce::sendNotificationSync);
            }
        return true;
    }

    void PolyrhythmPanel::applyBars()
    {
        std::vector<double> list;
        std::string error;
        if (! polyParseBars (barsBox.getText().toStdString(), list, &error))
        {
            barsBox.setColour (juce::TextEditor::outlineColourId, theme::bad);
            barsBox.setTooltip ("Bars: not used\n" + juce::String (error) + "\n\n" + barsLabel.getTooltip());
            barsBox.repaint();
            return;
        }
        barsBox.setColour (juce::TextEditor::outlineColourId, theme::outline);
        barsBox.setTooltip (barsLabel.getTooltip());
        Polyrhythm next = poly;
        next.numBars = 0;
        if (list.size() == 1) next.cycleBeats = list[0];   // one bar = the cycle
        else if (list.size() >= 2)
        {
            for (size_t b = 0; b < list.size(); ++b) next.bars[b] = list[b];
            next.numBars = (int) list.size();
            next.cycleBeats = list[0];
        }
        if (polyToText (next) == polyToText (poly)) return;
        checkpoint();
        poly = next;
        changed (true);
        refresh();   // the Cycle box follows (greyed with a bar list)
    }

    void PolyrhythmPanel::applyPattern()
    {
        if (poly.numLayers <= 0) return;   // no layer to type into
        std::string error;
        auto& l = poly.layers[(size_t) std::clamp (selectedLayer, 0, std::max (0, poly.numLayers - 1))];
        if (patternBox.getText().toStdString() == l.patternText()) return;
        checkpoint();
        if (polySetPattern (l, patternBox.getText().toStdString(), &error))
        {
            if (l.loops > 1 && l.pulses != l.loops) l.loops = 1;   // loops = one top-level group each
            patternBox.setColour (juce::TextEditor::outlineColourId, theme::outline);
            patternBox.setTooltip (patternLabel.getTooltip());
            changed();
        }
        else
        {
            // Kept as typed, so it can be fixed; the layer does not change.
            patternBox.setColour (juce::TextEditor::outlineColourId, theme::bad);
            patternBox.setTooltip ("Pattern: not used\n" + juce::String (error) + "\n\n" + patternLabel.getTooltip());
        }
        patternBox.repaint();
    }

    void PolyrhythmPanel::restoreUi()
    {
        memory.restoreAll();
        refresh();
    }

    void PolyrhythmPanel::enableTempoControls()
    {
        const bool own = ! poly.followTempo;
        for (juce::Component* c : std::initializer_list<juce::Component*> { &tempo, &tempoLabel, &rampToggle, &rampTo,
                                                                           &rampToLabel, &rampStepBox, &rampEveryBox })
            c->setEnabled (own);
    }

    void PolyrhythmPanel::rebuildRows()
    {
        rows.clear();
        for (int i = 0; i < poly.numLayers; ++i)
            addAndMakeVisible (rows.add (new LayerRow (*this, i)));
        addButton.setEnabled (poly.numLayers < kMaxPolyLayers);
    }

    void PolyrhythmPanel::checkpoint()
    {
        proc.work.polyLastChange = 0.0;
    }

    void PolyrhythmPanel::changed (bool layersChanged)
    {
        // Undo: a change after a pause (or a checkpoint) keeps the state from before it as a new step.
        auto& w = proc.work;
        if (const auto text = polyToText (poly); text != w.polyCurrent)
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (now - w.polyLastChange > 500.0 && ! w.polyCurrent.empty())
                proc.rememberStep (5, &w.polyCurrent);   // the Polyrhythm tab's place in the tab row
            w.polyCurrent = text;
            w.polyLastChange = now;
        }
        undoButton.setEnabled (! w.undoSteps.empty());
        redoButton.setEnabled (! w.redoSteps.empty());
        proc.polyChanged();
        if (layersChanged)
            rebuildRows();
        else
            for (auto* row : rows) row->refresh();
        showPattern();
        learn.update();
        resized();
        repaint();
        if (onHeightChanged) onHeightChanged();
    }

    void PolyrhythmPanel::restoreState (const std::string& text)
    {
        poly = polyFromText (text);
        proc.work.polyCurrent = text;
        proc.work.polyLastChange = 0.0;
        proc.polyChanged();
        refresh();
        if (onHeightChanged) onHeightChanged();
    }

    void PolyrhythmPanel::undo()
    {
        if (onUndo) onUndo();
    }

    void PolyrhythmPanel::redo()
    {
        if (onRedo) onRedo();
    }

    bool PolyrhythmPanel::keyPressed (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        if (k.getKeyCode() == juce::KeyPress::backspaceKey && ! tree.zoomed().empty())
        {
            // The step editor goes back one level (Whole cycle > Step 2 > Part 3 -> Step 2).
            auto up = tree.zoomed();
            up.pop_back();
            tree.zoomTo (up);
            return true;
        }
        if (! mods.isCommandDown()) return false;
        const int key = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) k.getKeyCode());
        if (key == 'd') { duplicateLayer (selectedLayer); return true; }
        if (key == 'z' && ! mods.isShiftDown()) { undo(); return true; }
        if (key == 'y' || (key == 'z' && mods.isShiftDown())) { redo(); return true; }
        return false;
    }

    void PolyrhythmPanel::duplicateLayer (int index)
    {
        if (index < 0 || index >= poly.numLayers || poly.numLayers >= kMaxPolyLayers) return;
        checkpoint();
        for (int i = poly.numLayers; i > index + 1; --i)
            poly.layers[(size_t) i] = poly.layers[(size_t) i - 1];
        poly.layers[(size_t) index + 1] = poly.layers[(size_t) index];
        ++poly.numLayers;
        for (int c = 0; c < kMaxPolyLayers; ++c)   // the copy gets a colour no other layer has
            if (std::none_of (poly.layers.begin(), poly.layers.begin() + poly.numLayers, [c] (const PolyLayer& l) { return l.colour == c; }))
            {
                poly.layers[(size_t) index + 1].colour = c;
                break;
            }
        changed (true);
        selectLayer (index + 1);
    }

    void PolyrhythmPanel::addLayer()
    {
        checkpoint();
        if (poly.numLayers >= kMaxPolyLayers) return;
        poly.layers[(size_t) poly.numLayers] = polyDefaultLayer (poly.numLayers, 1);   // one step; set it in its row
        for (int c = 0; c < kMaxPolyLayers; ++c)   // a colour no other layer has
            if (std::none_of (poly.layers.begin(), poly.layers.begin() + poly.numLayers, [c] (const PolyLayer& l) { return l.colour == c; }))
            {
                poly.layers[(size_t) poly.numLayers].colour = c;
                break;
            }
        ++poly.numLayers;
        changed (true);
    }

    void PolyrhythmPanel::removeLayer (int index)
    {
        if (index < 0 || index >= poly.numLayers) return;
        checkpoint();
        for (int i = index; i + 1 < poly.numLayers; ++i)
            poly.layers[(size_t) i] = poly.layers[(size_t) i + 1];
        --poly.numLayers;
        // Called from the row's own button: rebuild the rows after the click has finished.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PolyrhythmPanel> (this)]
                                         { if (safe != nullptr) safe->changed (true); });
    }

    void PolyrhythmPanel::moveLayer (int from, int to)
    {
        to = std::clamp (to, 0, std::max (0, poly.numLayers - 1));
        if (from < 0 || from >= poly.numLayers || from == to) return;
        checkpoint();
        const auto moving = poly.layers[(size_t) from];
        for (int i = from; i < to; ++i) poly.layers[(size_t) i] = poly.layers[(size_t) i + 1];
        for (int i = from; i > to; --i) poly.layers[(size_t) i] = poly.layers[(size_t) i - 1];
        poly.layers[(size_t) to] = moving;
        selectedLayer = to;
        tree.layerChanged();
        // Called from the row being dragged: rebuild the rows after the mouse event has finished.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PolyrhythmPanel> (this)]
                                         { if (safe != nullptr) safe->changed (true); });
    }

    float PolyrhythmPanel::rowSlot (int layer) const
    {
        if (layer == draggingLayer) return dragSlot;
        if (layer < 0 || layer >= (int) slides.size()) return (float) layer;
        // Ease in and out (slow start, slow end) from where it was to its new place.
        const auto& s = slides[(size_t) layer];
        const double t = juce::jlimit (0.0, 1.0, (juce::Time::getMillisecondCounterHiRes() - s.start) / kSlideMs);
        const double eased = t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow (-2.0 * t + 2.0, 3.0) / 2.0;
        return s.from + (s.to - s.from) * (float) eased;
    }

    bool PolyrhythmPanel::sliding() const
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        return draggingLayer >= 0 || std::any_of (slides.begin(), slides.end(), [now] (const Slide& s) { return now - s.start < kSlideMs; });
    }

    void PolyrhythmPanel::slideTo (int layer, float slot)
    {
        if ((int) slides.size() < poly.numLayers)
            for (int i = (int) slides.size(); i < poly.numLayers; ++i) slides.push_back ({ (float) i, (float) i, 0.0 });
        auto& s = slides[(size_t) layer];
        if (std::abs (s.to - slot) < 1.0e-4f) return;
        s = { rowSlot (layer), slot, juce::Time::getMillisecondCounterHiRes() };   // from where it is now
    }

    void PolyrhythmPanel::placeRows()
    {
        for (int i = 0; i < rows.size() && i < poly.numLayers; ++i)
            rows[i]->setBounds (12, rowsTop + LanesView::kRuler + juce::roundToInt (rowSlot (i) * (float) LanesView::kRow),
                                LayerRow::kWidth, LanesView::kRow);
        lanes.repaint();
    }

    void PolyrhythmPanel::dragLayer (int layer, int screenY)
    {
        const float y = (float) getLocalPoint (nullptr, juce::Point<int> (0, screenY)).y - (float) (rowsTop + LanesView::kRuler);
        if (draggingLayer != layer)
        {
            draggingLayer = layer;
            grabOffset = y - rowSlot (layer) * (float) LanesView::kRow;   // keep the spot of the row that was grabbed
        }
        // The dragged row follows the mouse (a little past the ends at most); the others make room.
        dragSlot = juce::jlimit (-0.4f, (float) poly.numLayers - 0.6f, (y - grabOffset) / (float) LanesView::kRow);
        const int target = juce::jlimit (0, poly.numLayers - 1, juce::roundToInt (dragSlot));
        for (int i = 0; i < poly.numLayers; ++i)
            if (i != layer)
                slideTo (i, (float) (i > layer && i <= target ? i - 1 : i < layer && i >= target ? i + 1 : i));
        placeRows();
    }

    void PolyrhythmPanel::dropLayer()
    {
        if (draggingLayer < 0) return;
        const int from = draggingLayer, to = juce::jlimit (0, poly.numLayers - 1, juce::roundToInt (dragSlot));
        // Where every row is now, by layer, so the new order starts from there and eases into place.
        std::vector<float> now;
        for (int i = 0; i < poly.numLayers; ++i) now.push_back (rowSlot (i));
        draggingLayer = -1;
        std::vector<int> order;   // new place -> old layer
        for (int i = 0; i < poly.numLayers; ++i) if (i != from) order.push_back (i);
        order.insert (order.begin() + to, from);
        slides.assign ((size_t) poly.numLayers, {});
        const double start = juce::Time::getMillisecondCounterHiRes();
        for (int j = 0; j < poly.numLayers; ++j)
            slides[(size_t) j] = { now[(size_t) order[(size_t) j]], (float) j, start };
        if (from != to) moveLayer (from, to);
        else placeRows();
    }

    void PolyrhythmPanel::togglePlay()
    {
        proc.setPolyPlaying (! proc.isPolyPlaying());
        frame();
    }

    void PolyrhythmPanel::frame()
    {
        const bool playing = proc.isPolyPlaying();
        if (playing || playing != wasPlaying)
        {
            polygon.repaint();
            lanes.repaint();
            tree.repaint();   // its playhead and flashing hits move every frame too
        }
        if (sliding()) placeRows();   // rows easing into their places after a layer was moved
        if (playing != wasPlaying)
            playButton.setButtonText (playing ? "Stop" : "Play");
        wasPlaying = playing;
    }

    void PolyrhythmPanel::visibilityChanged()
    {
        if (! isVisible() && proc.isPolyPlaying())
            proc.setPolyPlaying (false);   // another tab: the sound stops
    }

    int PolyrhythmPanel::heightFor (int width) const
    {
        const int size = juce::jlimit (300, 440, (int) ((width - 24) * 0.38));
        const int top = 86 + std::max (size, learn.heightFor (width - size - 40)) + 12;
        const int lanesX = 12 + LayerRow::kWidth + 8;
        const int lanesHeight = LanesView::heightFor (poly, width - 12 - lanesX);
        // Full period: the lanes get the whole width, under the layer table (the rows keep their place).
        const int wide = fullToggle.getToggleState() ? 10 + LanesView::heightFor (poly, width - 24) : 0;
        return top + 30 + lanesHeight + 6 + 26 + wide + 12 + tree.heightFor() + 14;
    }

    void PolyrhythmPanel::resized()
    {
        const int width = getWidth();
        auto row = getLocalBounds().reduced (12, 0).withY (10).withHeight (30);
        auto place = [&row] (juce::Component& c, int w) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (8); };
        place (playButton, 84);
        place (tempoLabel, 48);
        place (tempo, 140);
        place (cycleLabel, 44);
        place (cycle, 128);
        place (barsLabel, 34);
        place (barsBox, 110);
        place (presetBox, 150);
        presetName.setBounds (presetBox.getBounds());   // over the preset box while a name is typed
        place (accentToggle, 120);
        place (followToggle, 124);

        row = getLocalBounds().reduced (12, 0).withY (46).withHeight (30);
        place (rampToggle, 92);
        place (rampToLabel, 22);
        place (rampTo, 170);
        place (rampStepBox, 92);
        place (rampEveryBox, 128);
        place (gapLabel, 40);
        place (gapBox, 190);
        place (volumeLabel, 54);
        place (volume, 110);

        const int size = juce::jlimit (300, 440, (int) ((width - 24) * 0.38));
        polygon.setBounds (12, 86, size, size);
        const int learnWidth = width - size - 40;
        learn.setBounds (12 + size + 16, 86, learnWidth, learn.heightFor (learnWidth));

        const int header = 86 + std::max (size, learn.getHeight()) + 12;
        headerArea = { 12, header, LayerRow::kWidth, 30 };
        const int lanesX = 12 + LayerRow::kWidth + 8;
        writeButton.setBounds (width - 12 - 176, header, 176, 26);
        writeCyclesBox.setBounds (writeButton.getX() - 8 - 110, header, 110, 26);
        midiBox.setBounds (writeCyclesBox.getX() - 16 - 190, header, 190, 26);
        undoButton.setBounds (12 + 64, header, 54, 26);
        redoButton.setBounds (undoButton.getRight() + 4, header, 54, 26);
        patternLabel.setBounds (redoButton.getRight() + 8, header, 120, 26);
        fullToggle.setBounds (midiBox.getX() - 12 - 110, header, 110, 26);
        patternBox.setBounds (patternLabel.getRight() + 6, header, std::max (120, fullToggle.getX() - 12 - patternLabel.getRight() - 6), 26);
        rowsTop = header + 30;
        const int tableBottom = rowsTop + LanesView::heightFor (poly, width - 12 - lanesX);
        addButton.setBounds (12, tableBottom + 6, 96, 26);   // under the layer rows
        diceBox.setBounds (addButton.getRight() + 16, tableBottom + 6, 200, 26);
        rerollButton.setBounds (diceBox.getRight() + 6, tableBottom + 6, 76, 26);
        loopsLabel.setBounds (rerollButton.getRight() + 20, tableBottom + 6, 112, 26);
        loopsBox.setBounds (loopsLabel.getRight() + 4, tableBottom + 6, 40, 26);
        copyLoopButton.setBounds (loopsBox.getRight() + 6, tableBottom + 6, 150, 26);
        retimeButton.setBounds (width - 12 - 134, tableBottom + 6, 134, 26);   // the bridge to Play & Write, at the right
        fromNotesButton.setBounds (retimeButton.getX() - 6 - 160, tableBottom + 6, 160, 26);
        int below = addButton.getBottom();
        if (fullToggle.getToggleState())
        {
            // Full period: the lanes get the whole width, under the layer table.
            lanes.setBounds (12, below + 10, width - 24, LanesView::heightFor (poly, width - 24));
            below = lanes.getBottom();
        }
        else
            lanes.setBounds (lanesX, rowsTop, width - 12 - lanesX, tableBottom - rowsTop);
        placeRows();
        tree.setBounds (12, below + 12, width - 24, tree.heightFor());
    }

    void PolyrhythmPanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::panel);
        // The layer table's title and column names (above the rows, the lanes' ruler beside them).
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText ("Layers", headerArea.withHeight (26), juce::Justification::centredLeft);
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        int x = headerArea.getX();
        const int y = rowsTop + LanesView::kRuler - 18;
        for (size_t k = 0; k < std::size (kColumns); ++k)
        {
            g.drawText (kColumnNames[k], juce::Rectangle<int> (x, y, kColumns[k], 16), juce::Justification::centred);
            x += kColumns[k] + kGap;
        }
    }
}
