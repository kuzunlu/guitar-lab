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
        constexpr int kColumns[] { 30, 86, 112, 104, 112, 86, 70, 28, 28, 28 };
        constexpr int kGap = 6;
        const char* const kColumnNames[] { "", "Steps", "Offset (beats)", "Length", "Sound", "Note", "Volume", "M", "S", "" };

        // The Length box: the cycle, or an own length (id = 1/48 beats + 1; the cycle = 1). Groups of 16ths and 8ths
        // that are not whole beats, then whole beats.
        std::vector<std::pair<int, juce::String>> lengthItems()
        {
            std::vector<std::pair<int, juce::String>> items { { 1, "Cycle" } };
            for (int n : { 3, 5, 7, 9, 11, 13, 15 }) items.push_back ({ n * 12 + 1, juce::String (n) + " sixteenths" });
            for (int n : { 3, 5, 7, 9, 11, 13, 15 }) items.push_back ({ n * 24 + 1, juce::String (n) + " eighths" });
            for (int n = 1; n <= 16; ++n) items.push_back ({ n * 48 + 1, juce::String (n) + (n == 1 ? " beat" : " beats") });
            return items;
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

    double PolyrhythmPanel::windowStart() const
    {
        const double pos = position(), cycleLength = std::max (0.25, poly.cycleBeats);
        return pos < 0.0 ? 0.0 : std::floor (pos / cycleLength + 1.0e-9) * cycleLength;
    }

    double PolyrhythmPanel::msSinceHit (int layer, int step, double pos) const
    {
        if (pos < 0.0 || ! polyAudible (poly, layer) || poly.layers[(size_t) layer].hitRest[(size_t) step])
            return 1.0e9;
        // The last time it sounded: in its own loop (the cycle, or its own length).
        const double loop = polyLayerBeats (poly, layer), in = polyHitPhase (poly, layer, step) * loop;
        if (pos < in) return 1.0e9;
        const double t = std::floor ((pos - in) / loop) * loop + in;
        if (! polyCycleSounds (poly, layer, (long long) std::floor (t / std::max (0.25, poly.cycleBeats) + 1.0e-9))) return 1.0e9;
        return (pos - t) * beatMs();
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
        const double cycleBeats = std::max (0.25, p.cycleBeats);
        const double hand = playing ? frac (pos / cycleBeats) : 0.0;
        const long long cycleNow = playing ? (long long) std::floor (pos / cycleBeats + 1.0e-9) : 0;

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
        for (int beat = 0; beat < p.cycleBeats - 1.0e-9; ++beat)
        {
            const double ph = beat / p.cycleBeats;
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
        const auto ups = polyLineUps (p, (double) cycleNow * cycleBeats);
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

            std::vector<juce::Point<float>> corners;   // one per step
            for (int k = 0; k < l.pulses; ++k)
                corners.push_back (onCircle (c, polyStepPhase (p, i, k), r));
            juce::Path shape;
            if (l.pulses == 1)
                shape.addLineSegment ({ c, corners[0] }, 1.0f);
            else
            {
                shape.startNewSubPath (corners[0]);
                for (size_t k = 1; k < corners.size(); ++k) shape.lineTo (corners[k]);
                if (l.pulses > 2) shape.closeSubPath();
                g.setColour (col.withAlpha (0.07f * alpha));
                g.fillPath (shape);
            }
            g.setColour (col.withAlpha (0.6f * alpha));
            g.strokePath (shape, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            for (int k = 0; k < l.numHits; ++k)
            {
                // A step's first hit sits on its corner; the hits of a split step lie along the edge to the next corner.
                const int s = l.hitStep[(size_t) k];
                const double along = l.hitAt[(size_t) k] * l.pulses - s;
                const auto at = l.pulses == 1 ? onCircle (c, polyHitPhase (p, i, k), r)
                                              : corners[(size_t) s] + (corners[(size_t) ((s + 1) % l.pulses)] - corners[(size_t) s]) * (float) along;
                const bool rest = l.hitRest[(size_t) k];
                const bool part = along > 1.0e-9 || l.hitLength[(size_t) k] * l.pulses < 1.0 - 1.0e-9;   // a split hit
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
            if (playing && l.pulses >= 2)
            {
                const double local = frac (pos / loop - polyStepPhase (p, i, 0)) * l.pulses;
                const int j = std::min (l.pulses - 1, (int) local);
                const auto from = corners[(size_t) j], to = corners[(size_t) ((j + 1) % l.pulses)];
                runner = from + (to - from) * (float) (local - j);
            }
            else if (playing)
                runner = onCircle (c, frac (pos / loop) + polyStepPhase (p, i, 0), r);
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
        const double from = owner.windowStart(), cycle = std::max (0.25, p.cycleBeats), loop = polyLayerBeats (p, layer);
        for (int k = 0; k < p.layers[(size_t) layer].numHits; ++k)
        {
            // Each time the hit sounds in the cycle shown (an own-length layer may hit more than once, or not at all).
            const double in = polyHitPhase (p, layer, k) * loop;
            for (double t = std::ceil ((from - in) / loop - 1.0e-9) * loop + in; t < from + cycle - 1.0e-9; t += loop)
                if (const float d = std::abs (xOf ((t - from) / cycle) - (float) pt.x); d < bestDistance)
                {
                    bestDistance = d;
                    best = k;
                }
        }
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

        // The counting grid, the beats and the cycle's ends.
        const double cycle = std::max (0.25, p.cycleBeats), from = owner.windowStart();
        if (const int grid = std::abs (polyPeriod (p) - cycle) < 1.0e-9 ? polyCountingGrid (p, 96) : 0; grid > 0)
            for (int k = 0; k <= grid; ++k)
            {
                g.setColour (theme::textDim.withAlpha (0.08f));
                g.drawVerticalLine (juce::roundToInt (xOf ((double) k / grid)), (float) kRuler, h);
                g.setColour (theme::textDim.withAlpha (0.4f));
                g.drawVerticalLine (juce::roundToInt (xOf ((double) k / grid)), (float) kRuler - 4.0f, (float) kRuler);
            }
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        for (int beat = 0; beat <= p.cycleBeats + 1.0e-9; ++beat)
        {
            const float x = xOf (beat / p.cycleBeats);
            g.setColour (theme::textDim.withAlpha (beat == 0 || beat >= p.cycleBeats - 1.0e-9 ? 0.5f : 0.22f));
            g.drawVerticalLine (juce::roundToInt (x), 4.0f, h);
            if (beat < p.cycleBeats - 1.0e-9)
            {
                g.setColour (theme::textDim);
                g.drawText (juce::String (beat + 1), juce::Rectangle<float> (x + 3.0f, 2.0f, 30.0f, 16.0f), juce::Justification::centredLeft);
            }
        }

        // Where layers meet.
        for (const auto& u : polyLineUps (p, from))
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
            const auto col = PolyrhythmPanel::layerColour (i);
            float alpha = polyAudible (p, i) ? 1.0f : 0.25f;
            if (playing && ! polyCycleSounds (p, i, (long long) std::floor (pos / cycle + 1.0e-9))) alpha *= 0.45f;
            const auto& row = rows[(size_t) i];
            const float top = (float) row.top, y = top + row.dotY;
            const double loop = polyLayerBeats (p, i);
            // Every time something at `in` beats into the layer's loop falls in the cycle shown (one loop earlier too,
            // as it may still ring into it), as beats from the cycle's start.
            auto times = [&] (double in)
            {
                std::vector<double> out;
                for (double t = std::ceil ((from - loop - in) / loop - 1.0e-9) * loop + in; t < from + cycle - 1.0e-9; t += loop)
                    out.push_back (t - from);
                return out;
            };
            // A span of the cycle shown (beats from its start), cut at its edges.
            // `gap` px are left free at its end (so hits next to each other stay apart), not where the cycle cuts it.
            auto span = [&] (double at, double beats, float y0, float height, float corner, float gap = 0.0f)
            {
                const float end = xOf ((at + beats) / cycle);
                const float x0 = std::max (xOf (at / cycle), xOf (0.0)), x1 = end >= xOf (1.0) - 0.5f ? xOf (1.0) : end - gap;
                if (x1 > x0) g.fillRoundedRectangle (juce::Rectangle<float> (x0, y0, std::max (1.0f, x1 - x0), height), corner);
            };
            // The steps as cells, so the layer's structure shows even where hits are silent.
            for (int s = 0; s < l.pulses; ++s)
            {
                g.setColour (col.withAlpha ((s % 2 == 0 ? 0.07f : 0.035f) * alpha));
                for (double at : times (polyStepPhase (p, i, s) * loop))
                    span (at, loop / l.pulses, top + 3.0f, (float) row.height - 6.0f, 4.0f);
            }
            // An own length: a tick where each of its loops starts (watch them move from cycle to cycle).
            if (l.length > 0.0)
                for (double at : times (polyStepPhase (p, i, 0) * loop))
                    if (at >= -1.0e-9)
                    {
                        g.setColour (col.withAlpha (0.9f * alpha));
                        g.fillRect (juce::Rectangle<float> (xOf (at / cycle) - 1.0f, top + 2.0f, 2.0f, (float) row.height - 4.0f));
                    }
            for (int k = 0; k < l.numHits; ++k)
              for (double at : times (polyHitPhase (p, i, k) * loop))
              {
                if (at < -1.0e-9 && ! (l.hitLength[(size_t) k] * loop + at > 0.0)) continue;
                const float x = xOf (at / cycle);
                const bool rest = l.hitRest[(size_t) k];
                const bool part = l.hitLength[(size_t) k] * l.pulses < 1.0 - 1.0e-9;   // a hit of a split step
                const float flash = (float) std::exp (-owner.msSinceHit (i, k, pos) / 150.0);
                if (! rest)
                {
                    g.setColour (col.withAlpha ((0.16f + 0.3f * flash) * alpha));
                    span (at, l.hitLength[(size_t) k] * loop, y - 4.0f, 8.0f, 4.0f, 2.0f);   // as long as the hit lasts
                }
                if (at < -1.0e-9) continue;   // it started in the cycle before: only its tail shows
                const float dot = (part ? 3.8f : 5.0f) + (k == 0 && p.accentFirst ? 1.0f : 0.0f) + 3.0f * flash;
                if (rest)
                {
                    g.setColour (theme::textDim.withAlpha (0.7f * alpha));
                    g.drawEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ x, y }), 1.3f);
                }
                else
                {
                    if (flash > 0.02f)
                    {
                        g.setColour (col.withAlpha (0.3f * flash));
                        g.fillEllipse (juce::Rectangle<float> (dot * 4.0f, dot * 4.0f).withCentre ({ x, y }));
                    }
                    g.setColour (col.withAlpha (alpha).brighter (0.5f * flash));
                    g.fillEllipse (juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre ({ x, y }));
                }
                if ((hovered.first == i && hovered.second == k && dragLayer < 0) || (dragging && dragLayer == i && dragHit == k))
                {
                    g.setColour (theme::text);
                    g.drawEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ x, y }), 1.2f);
                }
              }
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
        const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        auto steps = polyStepsOf (l);
        const auto* root = zoom.empty() ? nullptr : nodeAt (steps, zoom);
        const auto& children = root != nullptr ? root->parts : steps;

        // The hit number of every hit, and where the zoomed part starts (shares of the cycle).
        int firstHit = 0;
        {
            auto* list = &steps;
            for (int index : zoom)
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
                b.rest = nodes[i].rest;
                b.parts = (int) nodes[i].parts.size();
                b.area = { x + part * (float) i, kTop + kLevel * (float) level, part, kBlock };
                if (! b.group) b.hit = hit++;
                out.push_back (b);
                if (b.group) place (nodes[i].parts, b.area.getX(), part, level + 1, b.path);
            }
        };
        place (children, left, width, 0, zoom);
        return out;
    }

    int RhythmTreeView::heightFor() const
    {
        const auto& l = owner.poly.layers[(size_t) std::clamp (owner.selectedLayer, 0, owner.poly.numLayers - 1)];
        auto steps = polyStepsOf (l);
        const auto* root = zoom.empty() ? nullptr : nodeAt (steps, zoom);
        const int levels = 1 + depthBelow (root != nullptr ? root->parts : steps);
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

    juce::Rectangle<float> RhythmTreeView::plusOf (const Block& b) const
    {
        return b.area.getWidth() < 34.0f ? juce::Rectangle<float>()
                                         : juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ b.area.getRight() - 12.0f, b.area.getY() + 11.0f });
    }

    juce::Rectangle<float> RhythmTreeView::minusOf (const Block& b) const
    {
        return b.area.getWidth() < 54.0f ? juce::Rectangle<float>()
                                         : juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ b.area.getRight() - 30.0f, b.area.getY() + 11.0f });
    }

    int RhythmTreeView::blockAt (juce::Point<float> p) const
    {
        const auto blocks = layoutBlocks();
        for (int i = (int) blocks.size() - 1; i >= 0; --i)
            if (blocks[(size_t) i].area.contains (p)) return i;
        return -1;
    }

    void RhythmTreeView::paint (juce::Graphics& g)
    {
        validZoom();
        const auto& p = owner.poly;
        const int layer = std::clamp (owner.selectedLayer, 0, p.numLayers - 1);
        const auto& l = p.layers[(size_t) layer];
        const auto col = owner.colourOf (layer);
        const double pos = owner.position();

        // The path on top.
        const auto path = crumbs();
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        for (size_t i = 0; i < path.size(); ++i)
        {
            const bool last = i + 1 == path.size();
            const bool over = isMouseOver() && path[i].first.contains (getMouseXYRelative().toFloat());
            if (! last)
            {
                g.setColour (over ? theme::panelLight.brighter (0.2f) : theme::panelLight);
                g.fillRoundedRectangle (path[i].first, 5.0f);
                g.setColour (theme::textDim);
                g.drawText (">", juce::Rectangle<float> (path[i].first.getRight(), 2.0f, 14.0f, 22.0f), juce::Justification::centred);
            }
            const auto& z = path[i].second;
            const auto name = z.empty() ? juce::String ("Whole cycle") : (z.size() == 1 ? "Step " : "Part ") + juce::String (z.back() + 1);
            g.setColour (i + 1 == path.size() ? col : theme::text);
            g.drawText (name, path[i].first, juce::Justification::centred);
        }
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f));
        const float hintX = path.empty() ? 0.0f : path.back().first.getRight() + 16.0f;
        g.drawText ("Layer " + juce::String (layer + 1) + ": click a group to zoom in, a hit to make it silent. "
                    "Hover a block: + splits it, - removes it.",
                    juce::Rectangle<float> (hintX, 2.0f, (float) getWidth() - hintX, 22.0f), juce::Justification::centredLeft, true);

        // The blocks: groups above their parts, one row per level.
        const auto blocks = layoutBlocks();
        const int hovered = isMouseOver() ? blockAt (getMouseXYRelative().toFloat()) : -1;
        for (int i = 0; i < (int) blocks.size(); ++i)
        {
            const auto& b = blocks[(size_t) i];
            const auto r = b.area.reduced (1.5f, 0.0f);
            const float flash = b.hit >= 0 ? (float) std::exp (-owner.msSinceHit (layer, b.hit, pos) / 150.0) : 0.0f;
            if (b.group)
            {
                g.setColour (col.withAlpha (i == hovered ? 0.3f : 0.18f));
                g.fillRoundedRectangle (r, 5.0f);
                g.setColour (col.withAlpha (0.7f));
                g.drawRoundedRectangle (r, 5.0f, 1.2f);
                // A line down to its parts, so the levels read as one tree.
                g.drawLine (r.getCentreX(), r.getBottom(), r.getCentreX(), r.getBottom() + kLevel - kBlock, 1.0f);
            }
            else if (b.rest)
            {
                g.setColour (theme::textDim.withAlpha (i == hovered ? 0.9f : 0.6f));
                g.drawRoundedRectangle (r, 5.0f, 1.2f);
            }
            else
            {
                g.setColour (col.withAlpha (0.55f + 0.45f * flash).brighter (0.4f * flash));
                g.fillRoundedRectangle (r, 5.0f);
                if (i == hovered)
                {
                    g.setColour (theme::text);
                    g.drawRoundedRectangle (r, 5.0f, 1.5f);
                }
            }

            // Its name: a group says how many parts; a hit its number (and how long it is, when there is room).
            juce::String text = b.group ? juce::String (b.parts) + " parts" : b.rest ? juce::String ("rest") : juce::String (b.hit + 1);
            const double beats = l.hitLength[(size_t) std::max (0, b.hit)] * polyLayerBeats (p, layer);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            const float textWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 6.0f;
            if (! b.group && ! b.rest && r.getWidth() > textWidth + 70.0f)
                text << "  (" << juce::String (beats, 3).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") << " beat)";
            if (r.getWidth() >= textWidth || b.group)
            {
                g.setColour (b.group || b.rest ? theme::text : theme::onAccent);
                const auto room = (i == hovered ? r.withTrimmedRight (40.0f) : r).withTrimmedLeft (4.0f);
                if (room.getWidth() >= std::min (textWidth, 20.0f))
                    g.drawText (b.group && room.getWidth() < textWidth ? juce::String (b.parts) : text, room,
                                juce::Justification::centred, true);
            }

            // + and - on the block under the mouse.
            if (i == hovered)
                for (const auto& [box, sign] : { std::pair { plusOf (b), juce::String ("+") }, std::pair { minusOf (b), juce::String ("-") } })
                    if (! box.isEmpty())
                    {
                        g.setColour (theme::background.withAlpha (0.9f));
                        g.fillEllipse (box);
                        g.setColour (theme::text);
                        g.drawEllipse (box, 1.0f);
                        g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
                        g.drawText (sign, box.translated (0.0f, -1.0f), juce::Justification::centred);
                    }
        }

        // The playhead, when it is inside the zoomed part.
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
            const double loop = polyLayerBeats (p, layer);
            const double phase = frac ((pos - l.offset) / loop);
            if (phase >= at && phase < at + length)
            {
                const float x = (float) ((phase - at) / length) * (float) getWidth();
                g.setColour (theme::accent);
                g.drawLine (x, kTop - 2.0f, x, (float) getHeight(), 2.0f);
            }
        }
    }

    void RhythmTreeView::edit (const std::function<bool (std::vector<PolyNode>&)>& change)
    {
        auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        auto steps = polyStepsOf (l);
        if (! change (steps)) return;
        tidy (steps);
        owner.checkpoint();
        if (polyStoreSteps (l, steps))
            owner.changed();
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
        if (plusOf (b).contains (at)) { split (b.path); return; }
        if (minusOf (b).contains (at)) { remove (b.path); return; }
        if (b.group) { zoomTo (b.path); return; }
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
            if (plusOf (b).contains (at))
                return b.group ? "One more part\nThis group gets one more even part; all its parts get shorter."
                               : "Split\nThis hit becomes 2 even hits in the same time.";
            if (minusOf (b).contains (at))
                return "Remove\nThis block goes; the other parts of its group share its time (a step: the other steps).";
            if (b.group)
                return "Group of " + juce::String (b.parts) + "\nIts parts share its time evenly. Click to zoom in: it fills "
                       "the whole width, so the parts inside it are easy to edit.";
            const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
            return "Hit " + juce::String (b.hit + 1) + (b.rest ? " (silent)" : "") + "\nLasts "
                 + juce::String (l.hitLength[(size_t) b.hit] * polyLayerBeats (owner.poly, owner.selectedLayer), 3) + " beats. Click to make it "
                 + (b.rest ? "sound again." : "silent (a rest).") + " Hover it: + splits it, - removes it.";
        }
        return "Step editor\nThe selected layer's steps as blocks over time (click a layer's row or lane to choose it). "
               "A group sits above its parts. Click a group to zoom into it; the path on top zooms out again. "
               "Hover a block: + splits it (a group: one more part), - removes it. Click a hit: silent / sound.";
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

        offset.setSliderStyle (juce::Slider::LinearHorizontal);
        offset.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 24);
        offset.textFromValueFunction = [] (double v) { return showBeats (v); };
        offset.valueFromTextFunction = [] (const juce::String& t) { return parseBeats (t); };
        offset.setDoubleClickReturnValue (true, 0.0);
        offset.setTooltip ("Offset (beats)\nMoves this layer later (right) or earlier (left) by any amount, in beats. "
                           "Dragging snaps to 1/48 of a beat (8ths, 16ths and triplets); type any value, fractions too: "
                           "1/2, 1/3, -1/8, 0.3. Double-click = back to 0.\n"
                           "An offset turns the polygon and moves the dots in the lanes.");
        offset.onValueChange = [this] { changed(); };
        addAndMakeVisible (offset);

        for (int s = 0; s < (int) PolySound::NumSounds; ++s)
            sound.addItem (polySoundName ((PolySound) s), s + 1);
        sound.setTooltip ("Sound\nThe sound of this layer. Wood block, Clave, Click, Bell and Soft beep follow the Note; "
                          "the drums do not. Different sounds (or notes) make the layers easy to tell apart.");
        sound.onChange = [this] { changed(); };
        addAndMakeVisible (sound);

        for (const auto& [id, name] : lengthItems()) length.addItem (name, id);
        length.setTooltip ("Length\n\"Cycle\": this layer spreads its steps over the shared cycle (a polyrhythm: 3 against 2 "
                           "in the same time).\nAn own length (5 sixteenths, 7 eighths, 3 beats...): the layer loops on its own "
                           "and drifts against the cycle (a polymeter: groups of 5 against 7 on the same 16th pulse). Its "
                           "steps are spread over that length, so 5 steps in 5 sixteenths = one step per 16th. "
                           "It lines up with the cycle again after a while; the Learn box says when.");
        length.onChange = [this] { changed(); };
        addAndMakeVisible (length);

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
        pulses.setValue (l.pulses, juce::dontSendNotification);
        offset.setRange (-p.cycleBeats, p.cycleBeats, 0.0);
        offset.setValue (l.offset, juce::dontSendNotification);
        sound.setSelectedId ((int) l.sound + 1, juce::dontSendNotification);
        {
            const int id = l.length > 0.0 ? (int) std::lround (l.length * 48.0) + 1 : 1;
            if (length.indexOfItemId (id) < 0) length.addItem (juce::String (l.length, 3) + " beats", id);   // from text
            length.setSelectedId (id, juce::dontSendNotification);
        }
        note.setValue (l.note, juce::dontSendNotification);
        volume.setValue (l.volume, juce::dontSendNotification);
        mute.setToggleState (l.muted, juce::dontSendNotification);
        solo.setToggleState (l.solo, juce::dontSendNotification);
        remove.setEnabled (p.numLayers > 1);
    }

    void LayerRow::changed()
    {
        auto& l = owner.poly.layers[(size_t) index];
        if (const int steps = (int) pulses.getValue(); steps != l.pulses)
            polySetSteps (l, steps);
        l.offset = offset.getValue();
        l.sound = (PolySound) std::max (0, sound.getSelectedId() - 1);
        l.length = length.getSelectedId() > 1 ? (length.getSelectedId() - 1) / 48.0 : 0.0;
        l.note = (int) note.getValue();
        l.volume = (float) volume.getValue();
        l.muted = mute.getToggleState();
        l.solo = solo.getToggleState();
        owner.changed();
    }

    void LayerRow::resized()
    {
        // The controls stay one line high, level with the lane's dots (a row with brackets is taller).
        auto r = getLocalBounds().withTrimmedTop (std::max (0, getHeight() - LanesView::kRow)).reduced (0, 3);
        juce::Component* parts[] { nullptr, &pulses, &offset, &length, &sound, &note, &volume, &mute, &solo, &remove };
        for (size_t k = 0; k < std::size (kColumns); ++k)
        {
            const auto cell = r.removeFromLeft (kColumns[k]);
            r.removeFromLeft (kGap);
            if (parts[k] != nullptr) parts[k]->setBounds (cell);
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
                   "goes with it. The top layer is layer 1 (it keeps playing in Gaps).";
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
        int id = 1;
        for (const auto& preset : polyPresets())
            presetBox.addItem (preset.name, id++);
        presetBox.setTooltip ("Presets\nCommon polyrhythms: 3:2, 4:3, 5:4 ... and big stacks (2 to 8 = seven layers). "
                              "It replaces the layers; tempo, cycle and practice settings stay.");
        presetBox.onChange = [this]
        {
            const int chosen = presetBox.getSelectedId() - 1;
            if (chosen < 0) return;
            checkpoint();
            polyApplyPreset (poly, polyPresets()[(size_t) chosen]);
            presetBox.setSelectedId (0, juce::dontSendNotification);
            changed (true);
        };
        addAndMakeVisible (presetBox);

        addButton.setTooltip ("+ Layer\nAdds a layer (up to 16) with one more hit than the last one. "
                              "Set its hits, offset and sound in its row below.");
        addButton.onClick = [this] { addLayer(); };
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
        accentToggle.setToggleState (poly.accentFirst, juce::dontSendNotification);
        rampToggle.setToggleState (poly.rampOn, juce::dontSendNotification);
        rampTo.setValue (poly.rampTo, juce::dontSendNotification);
        if (rampStepBox.indexOfItemId ((int) poly.rampStep) < 0) poly.rampStep = 5.0;
        rampStepBox.setSelectedId ((int) poly.rampStep, juce::dontSendNotification);
        if (rampEveryBox.indexOfItemId (poly.rampEvery) < 0) poly.rampEvery = 4;
        rampEveryBox.setSelectedId (poly.rampEvery, juce::dontSendNotification);
        gapBox.setSelectedId (poly.gap + 1, juce::dontSendNotification);
        followToggle.setToggleState (poly.followTempo, juce::dontSendNotification);
        midiBox.setSelectedId (poly.midiChannel == 0 ? 100 : poly.midiChannel, juce::dontSendNotification);
        enableTempoControls();
        volume.setValue (poly.volume, juce::dontSendNotification);
        rebuildRows();
        showPattern();
        learn.update();
        if (proc.work.polyCurrent.empty() || proc.work.polyCurrent != polyToText (poly))
            proc.work.polyCurrent = polyToText (poly);   // a loaded project: Undo starts from here
        undoButton.setEnabled (! proc.work.polyUndo.empty());
        redoButton.setEnabled (! proc.work.polyRedo.empty());
        resized();
        repaint();
        if (onHeightChanged) onHeightChanged();   // rows with brackets are taller: the page may need more room
    }

    void PolyrhythmPanel::selectLayer (int index)
    {
        if (index != selectedLayer) tree.layerChanged();
        selectedLayer = std::clamp (index, 0, poly.numLayers - 1);
        showPattern();
        resized();
        tree.repaint();
        if (onHeightChanged) onHeightChanged();
        for (auto* row : rows) row->repaint();
    }

    void PolyrhythmPanel::showPattern()
    {
        selectedLayer = std::clamp (selectedLayer, 0, poly.numLayers - 1);
        patternLabel.setText ("Layer " + juce::String (selectedLayer + 1) + " pattern", juce::dontSendNotification);
        patternLabel.setColour (juce::Label::textColourId, colourOf (selectedLayer));
        if (! patternBox.hasKeyboardFocus (true))
        {
            patternBox.setText (poly.layers[(size_t) selectedLayer].patternText(), juce::dontSendNotification);
            patternBox.setColour (juce::TextEditor::outlineColourId, theme::outline);
        }
    }

    void PolyrhythmPanel::applyPattern()
    {
        std::string error;
        auto& l = poly.layers[(size_t) std::clamp (selectedLayer, 0, poly.numLayers - 1)];
        if (patternBox.getText().toStdString() == l.patternText()) return;
        checkpoint();
        if (polySetPattern (l, patternBox.getText().toStdString(), &error))
        {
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
            {
                w.polyUndo.push_back (w.polyCurrent);
                if (w.polyUndo.size() > 200) w.polyUndo.erase (w.polyUndo.begin());
                w.polyRedo.clear();
            }
            w.polyCurrent = text;
            w.polyLastChange = now;
        }
        undoButton.setEnabled (! w.polyUndo.empty());
        redoButton.setEnabled (! w.polyRedo.empty());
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
        auto& w = proc.work;
        if (w.polyUndo.empty()) return;
        w.polyRedo.push_back (polyToText (poly));
        const auto text = w.polyUndo.back();
        w.polyUndo.pop_back();
        restoreState (text);
    }

    void PolyrhythmPanel::redo()
    {
        auto& w = proc.work;
        if (w.polyRedo.empty()) return;
        w.polyUndo.push_back (polyToText (poly));
        const auto text = w.polyRedo.back();
        w.polyRedo.pop_back();
        restoreState (text);
    }

    bool PolyrhythmPanel::keyPressed (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        if (! mods.isCommandDown()) return false;
        const int key = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) k.getKeyCode());
        if (key == 'z' && ! mods.isShiftDown()) { undo(); return true; }
        if (key == 'y' || (key == 'z' && mods.isShiftDown())) { redo(); return true; }
        return false;
    }

    void PolyrhythmPanel::addLayer()
    {
        checkpoint();
        if (poly.numLayers >= kMaxPolyLayers) return;
        const int last = poly.layers[(size_t) poly.numLayers - 1].pulses;
        poly.layers[(size_t) poly.numLayers] = polyDefaultLayer (poly.numLayers, std::min (kMaxPolyPulses, last + 1));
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
        if (poly.numLayers <= 1 || index < 0 || index >= poly.numLayers) return;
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
        to = std::clamp (to, 0, poly.numLayers - 1);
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
            rows[i]->setBounds (12, lanes.getY() + LanesView::kRuler + juce::roundToInt (rowSlot (i) * (float) LanesView::kRow),
                                LayerRow::kWidth, LanesView::kRow);
        lanes.repaint();
    }

    void PolyrhythmPanel::dragLayer (int layer, int screenY)
    {
        const float y = (float) getLocalPoint (nullptr, juce::Point<int> (0, screenY)).y - (float) (lanes.getY() + LanesView::kRuler);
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
        return top + 30 + LanesView::heightFor (poly, width - 12 - lanesX) + 12 + tree.heightFor() + 14;
    }

    void PolyrhythmPanel::resized()
    {
        const int width = getWidth();
        auto row = getLocalBounds().reduced (12, 0).withY (10).withHeight (30);
        auto place = [&row] (juce::Component& c, int w) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (8); };
        place (playButton, 84);
        place (tempoLabel, 48);
        place (tempo, 200);
        place (cycleLabel, 44);
        place (cycle, 128);
        place (presetBox, 150);
        place (addButton, 84);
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
        patternBox.setBounds (patternLabel.getRight() + 6, header, std::max (120, midiBox.getX() - 16 - patternLabel.getRight() - 6), 26);
        lanes.setBounds (lanesX, header + 30, width - 12 - lanesX, LanesView::heightFor (poly, width - 12 - lanesX));
        placeRows();
        tree.setBounds (12, lanes.getBottom() + 12, width - 24, tree.heightFor());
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
        const int y = lanes.getY() + LanesView::kRuler - 18;
        for (size_t k = 0; k < std::size (kColumns); ++k)
        {
            g.drawText (kColumnNames[k], juce::Rectangle<int> (x, y, kColumns[k], 16), juce::Justification::centred);
            x += kColumns[k] + kGap;
        }
    }
}
