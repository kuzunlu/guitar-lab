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

        // Where every step of a layer starts (shares of its phrase), bar after bar; then 1.
        std::vector<double> stepStarts (const PolyLayer& l)
        {
            std::vector<double> out;
            const auto steps = polyStepsPerBar (l);
            for (int b = 0; b < (int) steps.size(); ++b)
                for (int s = 0; s < steps[(size_t) b]; ++s)
                    out.push_back (polyLoopStart (l, b) + polyLoopShare (l, b) * s / steps[(size_t) b]);
            out.push_back (1.0);
            return out;
        }

        // The step a place in the phrase is in.
        int stepAt (const std::vector<double>& starts, double at)
        {
            const auto after = std::upper_bound (starts.begin(), starts.end(), at + 1.0e-9);
            return std::clamp ((int) (after - starts.begin()) - 1, 0, std::max (0, (int) starts.size() - 2));
        }

        // Own lengths: a count (countBox) of a unit (unitBox; in 1/kPolyGrid beat). "one" / "many" are for text.
        struct LengthUnit { int units; const char* one; const char* many; const char* shortName; int most; };
        const LengthUnit kLengthUnits[] {
            { kPolyGrid / 4,      "sixteenth",         "sixteenths",         "16ths",           256 },
            { kPolyGrid / 2,      "eighth",            "eighths",            "8ths",            256 },
            { kPolyGrid,          "beat",              "beats",              "beats",           256 },
            { kPolyGrid / 8,      "32nd",              "32nds",              "32nds",           256 },
            { kPolyGrid / 6,      "16th triplet",      "16th triplets",      "16th triplets",   256 },   // 6 in a beat
            { kPolyGrid / 3,      "8th triplet",       "8th triplets",       "8th triplets",    256 },   // 3 in a beat
            { kPolyGrid * 2 / 3,  "quarter triplet",   "quarter triplets",   "qtr triplets",    256 },   // 3 in 2 beats
            { kPolyGrid / 5,      "16th quintuplet",   "16th quintuplets",   "16th quint.",     256 },   // 5 in a beat
            { kPolyGrid * 2 / 5,  "8th quintuplet",    "8th quintuplets",    "8th quint.",      256 },   // 5 in 2 beats
            { kPolyGrid / 7,      "16th septuplet",    "16th septuplets",    "16th sept.",      256 },   // 7 in a beat
            { kPolyGrid / 11,     "eleventh of a beat", "elevenths of a beat", "11ths",         256 },   // 11 in a beat
            { kPolyGrid / 13,     "thirteenth of a beat", "thirteenths of a beat", "13ths",     256 },  // 13 in a beat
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

        // "1/3", "-1/8", "14 1/2", "0.25" -> beats, and back (always as a fraction).
        double parseBeats (const juce::String& text) { return polyBeatsFromText (text.toStdString()); }
        juce::String showBeats (double v) { return juce::String (polyBeatsText (v)); }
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
        if (at < 0.0 || ! running()) return -1.0;
        // The audio thread sets it once a block; between blocks it moves on smoothly (at most 0.2 s ahead).
        const double ms = juce::Time::getMillisecondCounterHiRes() - proc.polyPositionMs.load();
        const double now = at + juce::jlimit (0.0, 200.0, ms) * proc.polyBeatsPerMs.load();
        const double from = proc.polyLoopStart.load(), to = proc.polyLoopEnd.load();
        return proc.polyLooping.load() && now >= to && to > from ? from + std::fmod (now - to, to - from) : now;
    }

    bool PolyrhythmPanel::hasLoop() const { return proc.polyLoopEnd.load() >= proc.polyLoopStart.load() + GuitarLabProcessor::kMinPolyLoop; }
    long long PolyrhythmPanel::cycleAt (double beat) const { return looping() ? proc.polyRound.load() : polyBarAt (poly, beat); }

    void PolyrhythmPanel::setLoop (double start, double end)
    {
        proc.setPolyLoop (start, end);
        lanes.repaint();
        polygon.repaint();
    }

    double PolyrhythmPanel::beatMs() const
    {
        const double perMs = proc.polyBeatsPerMs.load();
        return perMs > 0.0 ? 1.0 / perMs : 60000.0 / std::max (1.0, poly.bpm);
    }

    const PolyrhythmPanel::Worked& PolyrhythmPanel::worked() const
    {
        auto& w = workedOut;
        if (w.version > 0 && w.rhythm == poly) return w;
        ++w.version;
        w.rhythm = poly;
        w.grid = polyCountingGrid (poly, 96);
        w.period = polyPeriod (poly);
        w.name = juce::String (polyName (poly));
        w.starts.clear();
        w.hitsPerBeat.clear();
        w.heard = 0;
        for (int i = 0; i < poly.numLayers; ++i)
        {
            const auto& l = poly.layers[(size_t) i];
            w.starts.push_back (stepStarts (l));
            w.hitsPerBeat.push_back ((double) std::count (l.hitRest.begin(), l.hitRest.end(), (uint8_t) 0) / polyLayerBeats (poly, i));
            if (polyAudible (poly, i)) ++w.heard;
        }
        return w;
    }

    double PolyrhythmPanel::windowLength() const
    {
        const double cycleLength = polySequenceBeats (poly);   // one cycle, or the bar list once
        return fullToggle.getToggleState() ? std::max (cycleLength, std::min (kMaxWindow, worked().period)) : cycleLength;
    }

    double PolyrhythmPanel::windowStart() const
    {
        // Stopped: the first part, or where Loop part will start.
        const double pos = running() ? position() : hasLoop() ? proc.polyLoopStart.load() : -1.0, length = windowLength();
        return pos < 0.0 ? 0.0 : std::floor (pos / length + 1.0e-9) * length;
    }

    double PolyrhythmPanel::windowStart (int layer) const { return polyAudible (poly, layer) ? windowStart() : 0.0; }

    double PolyrhythmPanel::silentLayers (double pos) const
    {
        double mask = 0.0;
        for (int i = 0; i < poly.numLayers && pos >= 0.0; ++i)
            if (! polyCycleSounds (poly, i, cycleAt (pos))) mask += (double) (1 << i);
        return mask;
    }

    void PolyrhythmPanel::forEachFlash (int layer, double pos, const std::function<void (double, int, float)>& f) const
    {
        const auto& w = worked();
        if (pos < 0.0 || ! polyAudible (poly, layer) || w.hitsPerBeat[(size_t) layer] <= 0.0) return;
        // A flash fades in 150 ms (gone after about 4 times that). When the hits come faster it fades sooner, so that only a
        // few of them glow at the same time: a whole row that glows says nothing, and it is slow to draw.
        const double beat = beatMs(), most = std::clamp (96 / std::max (1, w.heard), 6, 12);
        const double fade = std::min (150.0, most * beat / w.hitsPerBeat[(size_t) layer] / 3.9);
        const auto& l = poly.layers[(size_t) layer];
        polyForEachHit (poly, layer, std::max (looping() ? proc.polyLoopStart.load() : 0.0, pos - 3.9 * fade / beat), pos + 1.0e-6, [&] (double t, int k, long long loop, double)
        {
            if (l.hitRest[(size_t) k] || ! polyCycleSounds (poly, layer, cycleAt (t))) return;
            if (poly.rollOnce && ! polyRolledIn (poly, layer, k, loop)) return;
            f (t, k, (float) std::exp (-std::max (0.0, pos - t) * beat / fade));
        });
    }

    double PolyrhythmPanel::layerPhase (int layer, double pos) const
    {
        return frac (pos / polyLayerBeats (poly, layer));   // where the layer is in its phrase (0..1)
    }

    // =========================================================================
    void PolygonView::paint (juce::Graphics& g)
    {
        const auto& p = owner.poly;
        const auto& w = owner.worked();
        const auto b = getLocalBounds().toFloat();
        const auto c = b.getCentre();
        const float big = std::min (b.getWidth(), b.getHeight()) * 0.5f - 24.0f;   // the outer ring; beat numbers go outside
        const double pos = owner.position();
        const bool playing = pos >= 0.0;
        // One turn = the cycle playing (a layer's bars can give cycles different lengths).
        const long long cycleNow = playing ? polyBarAt (p, pos) : owner.hasLoop() ? polyBarAt (p, owner.proc.polyLoopStart.load() + 1.0e-9) : 0;
        const double heardFrom = owner.looping() ? owner.proc.polyLoopStart.load() - 1.0e-9 : 0.0;   // nothing before it sounded
        const double cycleBeats = polyBarLength (p, cycleNow), barStart = polyBarStart (p, cycleNow);
        const double hand = playing ? juce::jlimit (0.0, 1.0, (pos - barStart) / cycleBeats) : 0.0;
        const int n = p.numLayers;
        // Rings from 0.88 of the outer ring inwards, 0.17 apart while there is room (few layers stay big).
        const float innermost = std::max (0.28f, 0.88f - 0.17f * (float) (n - 1));
        auto radius = [&] (int i) { return n == 1 ? big * 0.84f : big * (0.88f - (0.88f - innermost) * (float) i / (float) (n - 1)); };
        // Where a layer's step is on its ring, and a hit: a step's first hit sits on its corner; the hits of a split step lie
        // along the edge to the next corner.
        auto corner = [&] (int i, int step)
        {
            return onCircle (c, frac (w.starts[(size_t) i][(size_t) step] + p.layers[(size_t) i].offset / polyLayerBeats (p, i)), radius (i));
        };
        auto placeOf = [&] (int i, int k)
        {
            const auto& starts = w.starts[(size_t) i];
            const int steps = (int) starts.size() - 1;
            if (steps == 1) return onCircle (c, polyHitPhase (p, i, k), radius (i));
            const double at = p.layers[(size_t) i].hitAt[(size_t) k];
            const int s = stepAt (starts, at);
            const auto from = corner (i, s), to = corner (i, (s + 1) % steps);
            return from + (to - from) * (float) ((at - starts[(size_t) s]) / (starts[(size_t) s + 1] - starts[(size_t) s]));
        };
        auto dotSize = [&] (int i, int k)
        {
            const auto& l = p.layers[(size_t) i];
            const auto& starts = w.starts[(size_t) i];
            const double at = l.hitAt[(size_t) k];
            const int s = stepAt (starts, at);
            const bool part = at - starts[(size_t) s] > 1.0e-9 || l.hitLength[(size_t) k] < (starts[(size_t) s + 1] - starts[(size_t) s]) * (1.0 - 1.0e-9);   // a split hit
            return (part ? 2.6f : 3.5f) + (polyAccented (p, l, k) ? 1.2f : 0.0f);
        };
        const double silent = owner.silentLayers (pos);   // the layers a Gaps cycle leaves out
        auto alphaOf = [&] (int i)
        {
            const bool gap = playing && ! polyCycleSounds (p, i, owner.cycleAt (pos));
            return (polyAudible (p, i) ? 1.0f : 0.25f) * (gap ? 0.45f : 1.0f);
        };

        back.paint (g, *this, { (double) w.version, cycleBeats }, [&] (juce::Graphics& g)
        {
            g.setColour (theme::background);
            g.fillRoundedRectangle (b, 12.0f);
            juce::ColourGradient glow (theme::panelLight.withAlpha (0.8f), c.x, c.y, theme::background, c.x + big + 20.0f, c.y, true);
            g.setGradientFill (glow);
            g.fillEllipse (juce::Rectangle<float> (big * 2.0f + 40.0f, big * 2.0f + 40.0f).withCentre (c));

            // Beats round the outside, the counting grid as small ticks.
            g.setColour (theme::outline);
            g.drawEllipse (juce::Rectangle<float> (big * 2.0f, big * 2.0f).withCentre (c), 1.2f);
            if (w.grid > 0)
            {
                g.setColour (theme::textDim.withAlpha (0.35f));
                for (int k = 0; k < w.grid; ++k)
                    g.drawLine (juce::Line<float> (onCircle (c, (double) k / w.grid, big - 3.0f), onCircle (c, (double) k / w.grid, big + 3.0f)), 1.0f);
            }
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            // A long cycle: a number at every 2nd, 4th... beat, so they do not run into each other.
            int numberEvery = 1;
            while (numberEvery < kMaxPolyBeats && kTwoPi * (big + 15.0) * numberEvery / cycleBeats < 26.0) numberEvery *= 2;
            for (int beat = 0; beat < cycleBeats - 1.0e-9; ++beat)
            {
                const double ph = beat / cycleBeats;
                g.setColour (theme::textDim);
                g.drawLine (juce::Line<float> (onCircle (c, ph, big - 6.0f), onCircle (c, ph, big + 6.0f)), beat == 0 ? 2.0f : 1.4f);
                if (beat % numberEvery == 0 && (beat == 0 || numberEvery == 1 || beat + numberEvery < cycleBeats + 1.0e-9))
                    g.drawText (juce::String (beat + 1), juce::Rectangle<float> (24.0f, 16.0f).withCentre (onCircle (c, ph, big + 15.0f)),
                            juce::Justification::centred);
            }
        });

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

        // Where layers meet (worked out once a cycle): gold marks on the outer ring, a gold spoke flashes as the hand passes.
        if (upsRhythm != w.version || upsAt != barStart)
        {
            auto now = polyLineUps (p, barStart);
            if (upsRhythm != w.version || ! std::equal (now.begin(), now.end(), ups.begin(), ups.end(),
                                                        [] (const PolyLineUp& x, const PolyLineUp& y) { return std::abs (x.phase - y.phase) < 1.0e-6; }))
                ++upsPlaces;   // the marks are somewhere else than in the cycle before
            ups = std::move (now);
            upsRhythm = w.version;
            upsAt = barStart;
        }
        auto mark = [&] (juce::Graphics& g, double phase, float alpha)
        {
            juce::Path diamond;
            diamond.addRectangle (-3.5f, -3.5f, 7.0f, 7.0f);
            diamond.applyTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::pi * 0.25f).translated (onCircle (c, phase, big)));
            g.setColour (theme::accent.withAlpha (alpha));
            g.fillPath (diamond);
        };
        const double beatMs = owner.beatMs();
        if (playing)
            for (const auto& u : ups)
            {
                if (pos < u.beat) break;
                const float flash = (float) std::exp (-(pos - u.beat) * beatMs / 180.0);
                if (flash <= 0.02f || u.beat < heardFrom) continue;
                g.setColour (theme::accent.withAlpha (0.7f * flash));
                g.drawLine (juce::Line<float> (onCircle (c, u.phase, radius (n - 1) * 0.6f), onCircle (c, u.phase, big)), 1.0f + 3.0f * flash);
                mark (g, u.phase, flash);
            }

        // The layers: a ring each (outside = layer 1), the hits as the corners of a polygon.
        front.paint (g, *this, { (double) w.version, (double) upsPlaces, silent }, [&] (juce::Graphics& g)
        {
            double lastMark = -1.0;
            for (const auto& u : ups)
                if (lastMark < 0.0 || (u.phase - lastMark) * kTwoPi * big >= 2.0)
                    mark (g, lastMark = u.phase, 0.55f);
            for (int i = n - 1; i >= 0; --i)
            {
                const auto& l = p.layers[(size_t) i];
                const auto col = owner.colourOf (i);
                const float alpha = alphaOf (i), r = radius (i);
                if (l.length > 0.0 || l.ownBars)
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

                const int steps = (int) w.starts[(size_t) i].size() - 1;   // a corner per step (of every bar)
                juce::Path shape;
                if (steps == 1)
                    shape.addLineSegment ({ c, corner (i, 0) }, 1.0f);
                else
                {
                    shape.startNewSubPath (corner (i, 0));
                    for (int k = 1; k < steps; ++k) shape.lineTo (corner (i, k));
                    if (steps > 2) shape.closeSubPath();
                    g.setColour (col.withAlpha (0.07f * alpha));
                    g.fillPath (shape);
                }
                g.setColour (col.withAlpha (0.6f * alpha));
                g.strokePath (shape, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                juce::Point<float> last (-100.0f, -100.0f);
                bool lastSilent = false;
                for (int k = 0; k < l.numHits; ++k)
                {
                    const auto at = placeOf (i, k);
                    const bool rest = l.hitRest[(size_t) k];
                    if (at.getDistanceFrom (last) < 1.5f && (rest || ! lastSilent)) continue;   // hundreds of hits: they are one line here
                    last = at;
                    lastSilent = rest;
                    if (rest)
                    {
                        g.setColour (theme::textDim.withAlpha (0.6f * alpha));
                        g.drawEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (at), 1.2f);
                        continue;
                    }
                    const float dot = dotSize (i, k);
                    g.setColour (col.withAlpha (alpha * 0.6f));
                    g.fillEllipse (juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre (at));
                }
            }
        });

        // What moves: the corners that just sounded light up, and a dot runs along each polygon and reaches each corner as it sounds.
        for (int i = n - 1; i >= 0; --i)
        {
            const auto col = owner.colourOf (i);
            const float alpha = alphaOf (i);
            owner.forEachFlash (i, pos, [&] (double, int k, float flash)
            {
                const auto at = placeOf (i, k);
                const float dot = dotSize (i, k) + 4.0f * flash;
                g.setColour (col.withAlpha (0.25f * flash));
                g.fillEllipse (juce::Rectangle<float> (dot * 5.0f, dot * 5.0f).withCentre (at));
                const float ripple = dot + 26.0f * (1.0f - flash);
                g.setColour (col.withAlpha (0.55f * flash));
                g.drawEllipse (juce::Rectangle<float> (ripple * 2.0f, ripple * 2.0f).withCentre (at), 1.4f);
                g.setColour (col.withAlpha (alpha * (0.6f + 0.4f * flash)).brighter (0.5f * flash));
                g.fillEllipse (juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre (at));
            });

            const auto& starts = w.starts[(size_t) i];
            const int steps = (int) starts.size() - 1;
            auto runner = corner (i, 0);
            const bool runs = playing && polyAudible (p, i);   // a muted layer stands still
            if (runs && steps >= 2)
            {
                const double local = frac (owner.layerPhase (i, pos) - polyStepPhase (p, i, 0));
                const int j = stepAt (starts, local);
                const auto from = corner (i, j), to = corner (i, (j + 1) % steps);
                runner = from + (to - from) * (float) ((local - starts[(size_t) j]) / (starts[(size_t) j + 1] - starts[(size_t) j]));
            }
            else if (runs)
                runner = onCircle (c, owner.layerPhase (i, pos) + polyStepPhase (p, i, 0), radius (i));
            g.setColour (col.withAlpha (0.3f * alpha));
            g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (runner));
            g.setColour (col.brighter (0.6f).withAlpha (alpha));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (runner));
        }

        // Loop part: a gold arc over the part that repeats.
        if (owner.hasLoop())
        {
            const double from = std::max (0.0, (owner.proc.polyLoopStart.load() - barStart) / cycleBeats);
            const double to = std::min (1.0, (owner.proc.polyLoopEnd.load() - barStart) / cycleBeats);
            if (to > from)
            {
                juce::Path arc;
                arc.addCentredArc (c.x, c.y, big, big, 0.0f, (float) (from * kTwoPi), (float) (to * kTwoPi), true);
                g.setColour (theme::accent.withAlpha (0.8f));
                g.strokePath (arc, juce::PathStrokeType (4.0f));
            }
        }

        // The hand.
        g.setColour (theme::accent.withAlpha (playing ? 0.95f : 0.45f));
        g.drawLine (juce::Line<float> (c, onCircle (c, hand, big + 6.0f)), 2.0f);

        // In the middle: the name. Top left: the tempo (Speed up changes it) and the cycle.
        const float inner = std::min (big * 0.26f, radius (n - 1) * 0.85f);   // small: the polygons stay in view
        g.setColour (theme::background.withAlpha (0.85f));
        g.fillEllipse (juce::Rectangle<float> (inner * 2.0f, inner * 2.0f).withCentre (c));
        auto name = w.name;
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
            g.drawText (owner.looping() ? "Loop " + juce::String (owner.proc.polyRound.load() + 1) : "Cycle " + juce::String (cycleNow + 1), juce::Rectangle<float> (12.0f, 28.0f, 120.0f, 16.0f),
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
        return 12.0f + (float) ((phase - viewAt) * zoom * ((double) getWidth() - 24.0));
    }

    void LanesView::keepView()
    {
        const double length = owner.windowLength();
        if (zoom > 1.0 && viewLength > 0.0 && std::abs (length - viewLength) > 1.0e-9)
        {
            zoom *= length / viewLength;
            viewAt *= viewLength / length;
        }
        viewLength = length;
        zoom = juce::jlimit (1.0, std::max (4.0, length), zoom);   // closest: one beat fills the view
        viewAt = juce::jlimit (0.0, 1.0 - 1.0 / zoom, viewAt);
    }

    void LanesView::setView (double newZoom, double from)
    {
        zoom = newZoom;
        viewAt = from;
        if (getWidth() > 0) keepView();
        following = false;   // until the playhead is in view again
        repaint();
    }

    void LanesView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        keepView();
        const bool sideways = std::abs (w.deltaX) > std::abs (w.deltaY);
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            // The place under the mouse stays where it is.
            const double share = juce::jlimit (0.0, 1.0, ((double) e.position.x - 12.0) / std::max (1.0, (double) getWidth() - 24.0));
            const double under = viewAt + share / zoom;
            zoom *= std::pow (2.0, (double) w.deltaY * 1.2);
            keepView();   // its limits
            setView (zoom, under - share / zoom);
        }
        else if (zoom > 1.0 && (sideways || e.mods.isShiftDown()))
            setView (zoom, viewAt - (double) (sideways ? w.deltaX : w.deltaY) * 0.5 / zoom);
        else { juce::Component::mouseWheelMove (e, w); return; }   // the page scrolls
        owner.rememberLanes();
    }

    juce::Rectangle<float> LanesView::scrollThumb() const
    {
        if (zoom <= 1.0) return {};
        const float track = (float) getWidth() - 24.0f, wide = std::max (30.0f, track / (float) zoom);
        return { 12.0f + (float) (viewAt / (1.0 - 1.0 / zoom)) * (track - wide), (float) (getHeight() - kBar) + 3.0f, wide, (float) kBar - 5.0f };
    }

    void LanesView::scrollAtEdge (const juce::MouseEvent& e)
    {
        const bool left = e.position.x < 0.0f, right = e.position.x > (float) getWidth();
        const bool moves = zoom > 1.0 && (left || right);
        beginDragAutoRepeat (moves ? 40 : 0);   // it goes on while the mouse stands still there
        if (moves) setView (zoom, viewAt + (left ? -0.03 : 0.03) / zoom);
    }

    std::vector<LanesView::Row> LanesView::layoutRows (const Polyrhythm& p, int rowHeight)
    {
        // Only the hits here: the step editor below shows (and edits) the groups at a size that stays readable.
        std::vector<Row> rows;
        for (int i = 0; i < p.numLayers; ++i)
        {
            Row row;
            row.top = kRuler + i * rowHeight;
            row.height = rowHeight;
            row.dotY = (float) rowHeight * 0.54f;
            rows.push_back (row);
        }
        return rows;
    }

    int LanesView::heightFor (const Polyrhythm& p, int rowHeight)
    {
        const auto rows = layoutRows (p, rowHeight);
        return (rows.empty() ? kRuler : rows.back().top + rows.back().height) + kBar;
    }

    int LanesView::rowHeight() const { return owner.lanesUnderTable() ? kRow : kTableRow; }

    std::vector<LanesView::Row> LanesView::shownRows() const
    {
        auto rows = layoutRows (owner.poly, rowHeight());
        for (int i = 0; i < (int) rows.size(); ++i)
            rows[(size_t) i].top = kRuler + juce::roundToInt (owner.rowSlot (i) * (float) rowHeight());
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
        float bestDistance = 11.0f;
        const double from = owner.windowStart (layer), cycle = owner.windowLength();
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
        const auto& w = owner.worked();
        const double pos = owner.position();
        const bool playing = pos >= 0.0;
        const float h = (float) (getHeight() - kBar), wide = (float) getWidth();

        const auto rows = shownRows();
        const double cycle = owner.windowLength(), from = owner.windowStart();
        keepView();
        // Zoomed in: the view turns its pages with the playhead, until you scroll away from it.
        if (! playing) following = true;
        else if (const double head = (pos - from) / cycle; head >= viewAt - 1.0e-9 && head <= viewAt + 1.0 / zoom) following = true;
        else if (following && ! boxing && ! dragging && loopAnchor < 0.0 && barGrab < 0.0)
            viewAt = juce::jlimit (0.0, 1.0 - 1.0 / zoom, head - 0.02 / zoom);
        const bool bars = polyHasBars (p);
        // Is every window the same picture? Not when a layer's own length does not fit in it, or the dice rolled for each time round.
        bool same = ! p.rollOnce;
        for (int i = 0; i < p.numLayers; ++i)
            if (const double times = cycle / polyLayerBeats (p, i); polyAudible (p, i) && std::abs (times - std::round (times)) > 1.0e-9) same = false;
        // Each layer's row where it is now; a layer being dragged is drawn last, on top, lifted a little.
        std::vector<int> order;
        for (int i = 0; i < (int) rows.size(); ++i) if (i != owner.draggedLayer()) order.push_back (i);
        if (owner.draggedLayer() >= 0 && owner.draggedLayer() < (int) rows.size()) order.push_back (owner.draggedLayer());
        auto alphaOf = [&] (int i)
        {
            const bool gap = playing && ! polyCycleSounds (p, i, owner.cycleAt (pos));
            return (polyAudible (p, i) ? 1.0f : 0.25f) * (gap ? 0.45f : 1.0f);
        };
        // A span of the part shown (beats from its start), cut at its edges.
        // `gap` px are left free at its end (so hits next to each other stay apart), not where the window cuts it.
        auto span = [&] (juce::Graphics& g, double at, double beats, float y0, float height, float corner, float gap = 0.0f)
        {
            const float end = xOf ((at + beats) / cycle);
            const float x0 = std::max ({ xOf (at / cycle), xOf (0.0), -20.0f }), x1 = std::min (end >= xOf (1.0) - 0.5f ? xOf (1.0) : end - gap, wide + 20.0f);
            if (x0 > wide || end < 0.0f) return;   // zoomed in: not in view
            if (x1 > x0) g.fillRoundedRectangle (juce::Rectangle<float> (x0, y0, std::max (1.0f, x1 - x0), height), corner);
        };
        // A hit's dot, `at` beats into the part shown; flash 0..1 = it just sounded.
        auto drawDot = [&] (juce::Graphics& g, int i, int k, double at, bool rest, float flash)
        {
            const auto& l = p.layers[(size_t) i];
            const auto col = owner.colourOf (i);
            const float alpha = alphaOf (i), x = xOf (at / cycle), y = (float) rows[(size_t) i].top + rows[(size_t) i].dotY;
            if (x < -30.0f || x > wide + 30.0f) return;
            const auto& starts = w.starts[(size_t) i];
            const int step = stepAt (starts, l.hitAt[(size_t) k]);
            const bool part = l.hitLength[(size_t) k] < (starts[(size_t) step + 1] - starts[(size_t) step]) * (1.0 - 1.0e-9);   // a hit of a split step
            // An accent is a bigger dot with a bigger cross over it, in nearly its colour. The start of a bar (own length
            // or bars) without an accent: a small upright line.
            const bool accented = polyAccented (p, l, k);
            const bool plainStart = ! accented && (l.length > 0.0 || l.loops > 1) && polyStartsBar (l, k);
            // Little room (a long rhythm, short notes): smaller, so they stay apart.
            const float room = (xOf (1.0) - xOf (0.0)) * (float) (l.hitLength[(size_t) k] * polyLayerBeats (p, i) / cycle), fit = juce::jlimit (0.55f, rowHeight() < kRow ? 0.8f : 1.0f, room / 14.0f);
            const float dot = (accented ? 10.0f : part ? 5.0f : 6.5f) * fit + 4.0f * flash;
            if (plainStart)
            {
                g.setColour (col.brighter (0.45f).withAlpha (0.8f * alpha));
                g.drawLine (x, y - (float) rowHeight() * 0.35f, x, y + (float) rowHeight() * 0.35f, 2.0f);
            }
            const auto cross = [&] (float half, float thickness)
            {
                g.drawLine (x - half, y - half, x + half, y + half, thickness);
                g.drawLine (x - half, y + half, x + half, y - half, thickness);
            };
            if (rest)
            {
                g.setColour (theme::textDim.withAlpha (0.7f * alpha));
                const float ring = (accented ? 18.0f : 13.0f) * fit;
                g.drawEllipse (juce::Rectangle<float> (ring, ring).withCentre ({ x, y }), 1.3f);
                if (accented) cross (ring * 0.62f, 1.8f);
                return;
            }
            if (flash > 0.02f)
            {
                g.setColour (col.withAlpha (0.3f * flash));
                g.fillEllipse (juce::Rectangle<float> (dot * 4.0f, dot * 4.0f).withCentre ({ x, y }));
            }
            const float sure = 0.35f + 0.65f * (float) l.hitChance[(size_t) k] / 100.0f;   // plays only sometimes: fainter
            g.setColour (col.withAlpha (alpha * sure).brighter (0.5f * flash));
            g.fillEllipse (juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre ({ x, y }));
            if (accented)
            {
                g.setColour (col.brighter (0.45f).withAlpha (alpha));
                cross (dot * 1.3f, 2.4f);
            }
            if (l.hitChance[(size_t) k] < 100)
            {
                g.setColour (col.withAlpha (alpha));   // a ring: "maybe"
                g.drawEllipse (juce::Rectangle<float> (dot * 2.0f + 3.0f, dot * 2.0f + 3.0f).withCentre ({ x, y }), 1.0f);
            }
        };
        // Where layers meet, bar by bar (worked out once for each part shown).
        if (upsRhythm != w.version || upsFrom != from || upsLength != cycle)
        {
            ups.clear();
            for (long long bar = polyBarAt (p, from + 1.0e-9); polyBarStart (p, bar) < from + cycle - 1.0e-9; ++bar)
                for (auto& u : polyLineUps (p, polyBarStart (p, bar)))
                {
                    u.phase = (u.beat - from) / cycle;   // where it is in the part shown
                    ups.push_back (std::move (u));
                }
            upsRhythm = w.version;
            upsFrom = from;
            upsLength = cycle;
        }
        auto lineUp = [&] (juce::Graphics& g, const PolyLineUp& u, float alpha, float wider)
        {
            const auto& first = rows[(size_t) std::max (0, *std::min_element (u.layers.begin(), u.layers.end()))];
            const auto& last = rows[(size_t) *std::max_element (u.layers.begin(), u.layers.end())];
            const float lineTop = (float) first.top + first.dotY - (float) first.height * 0.3f, lineBottom = (float) last.top + last.dotY + (float) last.height * 0.3f;
            g.setColour (theme::accent.withAlpha (alpha));
            g.fillRect (juce::Rectangle<float> (xOf (u.phase) - 1.0f - wider, lineTop, 2.0f + 2.0f * wider, lineBottom - lineTop));
        };

        std::vector<double> key { (double) w.version, zoom, viewAt, cycle, same ? 0.0 : from, owner.silentLayers (pos), (double) owner.draggedLayer() };
        for (const auto& row : rows) key.push_back (row.top);
        still.paint (g, *this, std::move (key), [&] (juce::Graphics& g)
        {
        g.setColour (theme::background);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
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

        // The bars shown (all once, or the full period): bar lines, each bar's name, its beats; the counting grid
        // when one plain cycle is shown.
        if (const int grid = ! bars && std::abs (cycle - std::max (0.25, p.cycleBeats)) < 1.0e-9 && std::abs (w.period - cycle) < 1.0e-9
                             ? w.grid : 0; grid > 0)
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
        // Only own lengths are heard (all bars as long): the cycle plays no part, so the full period is counted in the layers'
        // common unit (5 and 7 sixteenths: 1 to 35 sixteenths) instead of in cycles.
        const LengthUnit* countUnit = nullptr;
        if (! bars && std::abs (cycle - w.period) < 1.0e-9)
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
            const float right = std::min (xOf (1.0), wide - 12.0f), totalLeft = right - 4.0f - juce::GlyphArrangement::getStringWidth (font, total);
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
            g.drawText (total, juce::Rectangle<float> (totalLeft, 2.0f, right - 4.0f - totalLeft, 16.0f), juce::Justification::centredRight);
        }
        const long long firstBar = polyBarAt (p, from + 1.0e-9);
        const bool manyBars = polyBarStart (p, firstBar + 1) < from + cycle - 1.0e-9;
        int barEvery = 1;   // bar names every 1st, 2nd, 5th... bar, so they do not run into each other
        if (manyBars)
            for (int k : { 1, 2, 5, 10, 20, 50 })
            {
                barEvery = k;
                if (pxPerBeat * (float) polySequenceBeats (p) / (float) std::max (1, bars ? p.layers[(size_t) polyBarLayer (p)].loops : 1) * (float) k >= (bars ? 22.0f : 30.0f)) break;
            }
        // The longest of these names that fits before the next one starts (bars can be very short).
        auto nameBar = [&] (const juce::StringArray& names, float x, float room)
        {
            if (x < 0.0f) { room += x; x = 0.0f; }   // zoomed in: the bar you are in keeps its name in view
            if (x > wide || room <= 0.0f) return;
            for (const auto& name : names)
                if (const float wide = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name); wide <= room - 5.0f)
                {
                    g.drawText (name, juce::Rectangle<float> (x + 3.0f, 2.0f, wide + 2.0f, 16.0f), juce::Justification::centredLeft, false);
                    return;
                }
        };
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
                    // In the colour of the layer these bars come from. Counted from the part shown (it starts again with each period), not since Play.
                    g.setColour (bars ? owner.colourOf (polyBarLayer (p)).brighter (0.2f) : theme::text);
                    const auto name = (bars ? "B" : "C") + juce::String (bar - firstBar + 1);   // a bar, or a cycle
                    nameBar (bars ? juce::StringArray { name + " " + juce::String (polyBeatsAsMeter (length)), name } : juce::StringArray { name },
                             x, xOf (std::min (cycle, polyBarStart (p, bar + barEvery) - from) / cycle) - x);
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

        float lastLine = -100.0f;
        for (const auto& u : ups)
        {
            if (u.layers.size() == 2 && xOf (u.phase) - lastLine < 1.5f) continue;
            lastLine = xOf (u.phase);
            lineUp (g, u, 0.28f, 0.0f);
        }

        // The hits: a dot where each one sounds and a soft bar for how long it lasts.
        for (int i : order)
        {
            const auto& l = p.layers[(size_t) i];
            const auto col = owner.colourOf (i);
            const float alpha = alphaOf (i);
            const double from = owner.windowStart (i);
            const auto& row = rows[(size_t) i];
            const float top = (float) row.top, y = top + row.dotY;
            const int loops = std::max (1, l.loops);
            const auto stepsPerBar = polyStepsPerBar (l);
            // Its bars in the part shown (start, length, which bar).
            struct Segment { double start, length; int which; };
            std::vector<Segment> segments;
            const double phrase = polyLayerBeats (p, i);
            for (double m = std::floor ((from - l.offset) / phrase - 1.0e-9); m * phrase + l.offset < from + cycle - 1.0e-9; m += 1.0)
                for (int b = 0; b < loops; ++b)
                    segments.push_back ({ (m + polyLoopStart (l, b)) * phrase + l.offset - from, polyBarBeats (p, i, b), b });
            // The steps as cells, so the layer's structure shows even where hits are silent.
            for (const auto& sg : segments)
            {
                if (xOf ((sg.start + sg.length) / cycle) < 0.0f || xOf (sg.start / cycle) > wide) continue;
                // Steps thinner than 2 px would only be noise: one cell for the whole bar.
                const int cells = xOf (sg.length / cycle) - xOf (0.0) >= 2.0f * (float) stepsPerBar[(size_t) sg.which] ? stepsPerBar[(size_t) sg.which] : 1;
                for (int s = 0; s < cells; ++s)
                {
                    g.setColour (col.withAlpha ((s % 2 == 0 ? 0.07f : 0.035f) * alpha));
                    span (g, sg.start + sg.length * s / cells, sg.length / cells, top + 3.0f, (float) row.height - 6.0f, 4.0f);
                }
                // Bars of different lengths: a line in the layer's colour where each starts, and its length.
                if (l.ownBars && sg.start > -1.0e-9 && sg.start < cycle - 1.0e-9)
                {
                    const float x = xOf (sg.start / cycle);
                    g.setColour (col.withAlpha (0.75f * alpha));
                    g.fillRect (juce::Rectangle<float> (x - 0.75f, top + 2.0f, 1.5f, (float) row.height - 4.0f));
                    if (i != polyBarLayer (p) && xOf ((sg.start + sg.length) / cycle) - x > 44.0f)   // the bar lines on top name the others
                    {
                        g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
                        g.setColour (col.brighter (0.3f).withAlpha (alpha));
                        g.drawText (juce::String (polyBeatsAsMeter (sg.length)), juce::Rectangle<float> (x + 10.0f, top + 1.0f, 60.0f, 12.0f),
                                    juce::Justification::centredLeft);
                    }
                }
            }
            const double back = phrase;   // hits that still ring into it
            float last = -100.0f;
            bool lastSilent = false;
            polyForEachHit (p, i, from - back, from + cycle, [&] (double t, int k, long long loop, double beats)
            {
                const double at = t - from;
                if (at < -1.0e-9 && ! (beats + at > 0.0)) return;
                // Rolled once: a hit that rolled "no" in this loop shows like a rest.
                const bool rest = l.hitRest[(size_t) k] || (p.rollOnce && ! polyRolledIn (p, i, k, loop));
                if (at >= -1.0e-9)
                {
                    const float x = xOf (at / cycle);
                    if (x - last < 1.5f && ! polyStartsBar (l, k) && (rest || ! lastSilent)) return;   // hundreds of hits: they are one line here
                    last = x;
                    lastSilent = rest;
                }
                if (! rest)
                {
                    g.setColour (col.withAlpha (0.16f * alpha));
                    span (g, at, beats, y - 5.0f, 10.0f, 5.0f, 2.0f);   // as long as the hit lasts
                }
                if (at >= -1.0e-9) drawDot (g, i, k, at, rest, 0.0f);   // else it started before the part shown: only its tail shows
            });
        }
        });

        // Loop part: shaded, with a gold strip in the ruler (as in Play & Write).
        if (owner.hasLoop())
        {
            const double a = std::max (0.0, (owner.proc.polyLoopStart.load() - from) / cycle), z = std::min (1.0, (owner.proc.polyLoopEnd.load() - from) / cycle);
            if (z > a)
            {
                g.setColour (theme::accent.withAlpha (0.09f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (a), (float) kRuler, xOf (z), h));
                g.setColour (theme::accent.withAlpha (0.38f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (a), 0.0f, xOf (z), (float) kRuler - 4.0f));
            }
        }

        // What moves: the lines and hits that just sounded light up.
        if (playing)
        {
            const double beatMs = owner.beatMs();
            const double heardFrom = owner.looping() ? owner.proc.polyLoopStart.load() - 1.0e-9 : from;   // nothing before it sounded
            for (const auto& u : ups)
            {
                if (pos < u.beat) break;
                if (u.beat < heardFrom) continue;
                if (const float flash = (float) std::exp (-(pos - u.beat) * beatMs / 180.0); flash > 0.02f) lineUp (g, u, 0.6f * flash, flash);
            }
            for (int i : order)
                owner.forEachFlash (i, pos, [&] (double t, int k, float flash)
                {
                    double at = t - from;
                    if (at < -1.0e-9 && ! same) return;   // it is not in this part any more
                    if (at < -1.0e-9) at += cycle;        // the end of the last time round
                    g.setColour (owner.colourOf (i).withAlpha (0.3f * flash * alphaOf (i)));
                    span (g, at, p.layers[(size_t) i].hitLength[(size_t) k] * polyLayerBeats (p, i), (float) rows[(size_t) i].top + rows[(size_t) i].dotY - 5.0f, 10.0f, 5.0f, 2.0f);
                    drawDot (g, i, k, at, false, flash);
                });
        }
        // The hit under the mouse, or being split: a ring.
        const auto hovered = dragging ? std::pair<int, int> { dragLayer, dragHit } : isMouseOver() && dragLayer < 0 ? hitAt (getMouseXYRelative()) : std::pair<int, int> { -1, -1 };
        if (hovered.first >= 0 && hovered.first < p.numLayers)
            polyForEachHit (p, hovered.first, owner.windowStart (hovered.first), owner.windowStart (hovered.first) + cycle, [&] (double t, int k, long long, double)
            {
                const double from = owner.windowStart (hovered.first);
                if (k != hovered.second) return;
                g.setColour (theme::text);
                g.drawEllipse (juce::Rectangle<float> (22.0f, 22.0f).withCentre ({ xOf ((t - from) / cycle), (float) rows[(size_t) hovered.first].top + rows[(size_t) hovered.first].dotY }), 1.2f);
            });

        // The block under the mouse in the step editor, each time it comes in the part shown.
        if (double a = 0.0, z = 0.0; owner.selectedLayer < p.numLayers && owner.blockUnderMouse (a, z))
        {
            const int layer = owner.selectedLayer;
            const auto& row = rows[(size_t) layer];
            const double length = polyLayerBeats (p, layer), start = p.layers[(size_t) layer].offset + a * length - owner.windowStart (layer), beats = (z - a) * length;
            for (double t = start - std::floor ((start + beats) / length + 1.0e-9) * length; t < cycle - 1.0e-9; t += length)
            {
                if (t + beats <= 1.0e-9) continue;
                const float x0 = xOf (std::max (0.0, t) / cycle), x1 = std::max (x0 + 3.0f, xOf (std::min (cycle, t + beats) / cycle));
                const auto area = juce::Rectangle<float>::leftTopRightBottom (x0 - 1.0f, (float) row.top + 2.0f, x1 + 1.0f, (float) (row.top + row.height) - 2.0f);
                g.setColour (juce::Colours::white.withAlpha (0.2f));
                g.fillRoundedRectangle (area, 4.0f);
                g.setColour (juce::Colours::white);
                g.drawRoundedRectangle (area, 4.0f, 1.4f);
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x0, (float) kRuler - 4.0f, x1, (float) kRuler - 1.0f));   // and under the bar names
            }
        }

        // The box, and (after a copy) a line where Ctrl + V would put it in.
        if (owner.hasBox())
        {
            auto frame = [&] (int first, int last, double a, double z)
            {
                return juce::Rectangle<float>::leftTopRightBottom (xOf (a / cycle), (float) rows[(size_t) first].top + 1.0f,
                                                                   xOf (std::min (cycle, z) / cycle), (float) (rows[(size_t) last].top + rows[(size_t) last].height) - 1.0f);
            };
            const auto area = frame (owner.box.first, owner.box.last, owner.box.from, owner.box.to);
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.fillRoundedRectangle (area, 4.0f);
            g.setColour (juce::Colours::white.withAlpha (0.85f));
            g.drawRoundedRectangle (area.reduced (0.5f), 4.0f, 1.4f);
        }
        int pasteLayer = 0;
        double pasteAt = 0.0;
        bool after = false;
        if (! boxing && owner.copiedPart.beats > 0.0 && pastePlace (pasteLayer, pasteAt, after))
        {
            const auto& last = rows[(size_t) (std::min (p.numLayers, pasteLayer + (int) owner.copiedPart.rows.size()) - 1)];
            theme::insertMark (g, xOf (pasteAt / cycle), (float) rows[(size_t) pasteLayer].top + 1.0f, (float) (last.top + last.height) - 1.0f);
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

        // Zoomed in: which part of the whole is in view (drag it).
        if (zoom > 1.0)
        {
            const auto thumb = scrollThumb();
            g.setColour (theme::panelLight.withAlpha (0.6f));
            g.fillRoundedRectangle (thumb.withX (12.0f).withWidth (wide - 24.0f), thumb.getHeight() * 0.5f);
            g.setColour (theme::textDim.withAlpha (barGrab >= 0.0f ? 1.0f : 0.7f));
            g.fillRoundedRectangle (thumb, thumb.getHeight() * 0.5f);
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

    double LanesView::beatAt (float x) const
    {
        return juce::jlimit (0.0, 1.0, (double) ((x - xOf (0.0)) / (xOf (1.0) - xOf (0.0)))) * owner.windowLength();
    }

    int LanesView::rowAt (float y) const
    {
        const auto rows = shownRows();
        int best = -1;
        float distance = 1.0e9f;
        for (int i = 0; i < (int) rows.size(); ++i)
            if (const float d = std::abs (y - ((float) rows[(size_t) i].top + (float) rows[(size_t) i].height * 0.5f)); d < distance) { distance = d; best = i; }
        return best;
    }

    std::vector<double> LanesView::unitsOf (int first, int last) const
    {
        const double length = owner.windowLength();
        std::vector<double> out { 0.0, length };
        for (int i = std::max (0, first); i <= last && i < owner.poly.numLayers; ++i)
        {
            const double from = owner.windowStart (i);
            polyForEachHit (owner.poly, i, from, from + length, [&] (double t, int, long long, double) { out.push_back (juce::jlimit (0.0, length, t - from)); });
        }
        std::sort (out.begin(), out.end());
        out.erase (std::unique (out.begin(), out.end(), [] (double a, double b) { return b - a < 1.0e-7; }), out.end());
        return out;
    }

    bool LanesView::pastePlace (int& layer, double& at, bool& after) const
    {
        if (mouseAt.y < (float) kRuler || mouseAt.y > (float) getHeight() || owner.poly.numLayers <= 0) return false;
        layer = rowAt (mouseAt.y);
        const double beat = beatAt (mouseAt.x);
        if (owner.hasBox() && (mouseAt == pastedAt || (layer >= owner.box.first && layer <= owner.box.last && beat >= owner.box.from && beat < owner.box.to)))
        {
            layer = owner.box.first;
            at = owner.box.to;
            after = true;
            return true;
        }
        const auto units = unitsOf (layer, layer);
        at = *std::min_element (units.begin(), units.end(), [beat] (double a, double b) { return std::abs (a - beat) < std::abs (b - beat); });
        after = beat < at;   // the mouse is on what ends there
        return true;
    }

    double LanesView::snapped (float x, bool freely) const
    {
        const auto& p = owner.poly;
        const double from = owner.windowStart(), length = owner.windowLength();
        const double at = juce::jlimit (0.0, length, (double) ((x - xOf (0.0)) / (xOf (1.0) - xOf (0.0))) * length);
        if (freely) return from + at;
        double best = at < length * 0.5 ? 0.0 : length;   // the edges
        auto look = [&] (double t) { if (t > -1.0e-9 && t < length + 1.0e-9 && std::abs (t - at) < std::abs (best - at)) best = t; };
        // The beats, counted from the start of the cycle there.
        const double bar = polyBarStart (p, polyBarAt (p, from + at)) - from;
        look (bar + std::floor (at - bar));
        look (bar + std::floor (at - bar) + 1.0);
        for (int i = 0; i < p.numLayers; ++i)
        {
            if (! polyAudible (p, i) && owner.worked().heard > 0) continue;   // the layers you hear
            const auto& starts = p.layers[(size_t) i].hitAt;                  // every part of its steps, silent ones too
            const double phrase = polyLayerBeats (p, i), offset = p.layers[(size_t) i].offset;
            const double round = std::floor ((from + at - offset) / phrase) * phrase + offset - from;
            const auto next = std::lower_bound (starts.begin(), starts.end(), (at - round) / phrase);
            if (next != starts.end())   look (round + *next * phrase);
            if (next != starts.begin()) look (round + *(next - 1) * phrase);
            look (round + phrase);
        }
        return from + best;
    }

    void LanesView::mouseMove (const juce::MouseEvent& e)
    {
        mouseAt = e.position;
        if (e.y < kRuler) setMouseCursor (juce::MouseCursor::IBeamCursor);
        else setMouseCursor (hitAt (e.getPosition()).first >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }

    void LanesView::mouseDown (const juce::MouseEvent& e)
    {
        owner.grabKeyboardFocus();   // Ctrl + Z / Ctrl + Y work after a click here
        if (zoom > 1.0 && e.y >= getHeight() - kBar)
        {
            const auto thumb = scrollThumb();
            barGrab = e.position.x >= thumb.getX() && e.position.x <= thumb.getRight() ? e.position.x - thumb.getX() : thumb.getWidth() * 0.5f;
            mouseDrag (e);
            return;
        }
        if (e.y < kRuler)
        {
            loopAnchor = snapped (e.position.x, e.mods.isShiftDown());
            loopMoved = false;
            return;
        }
        boxing = false;
        pressAt = e.position;
        pressBeat = beatAt (e.position.x);
        owner.clearBox();
        owner.copiedPart = {};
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
        if (barGrab >= 0.0f)
        {
            const float room = (float) getWidth() - 24.0f - scrollThumb().getWidth();
            if (room > 0.0f) setView (zoom, (double) ((e.position.x - barGrab - 12.0f) / room) * (1.0 - 1.0 / zoom));
            return;
        }
        if (loopAnchor >= 0.0)
        {
            if (! loopMoved && std::abs (e.getDistanceFromDragStartX()) < 4) return;
            loopMoved = true;
            scrollAtEdge (e);
            const double at = snapped (e.position.x, e.mods.isShiftDown());
            if (std::abs (at - loopAnchor) >= GuitarLabProcessor::kMinPolyLoop) owner.setLoop (std::min (at, loopAnchor), std::max (at, loopAnchor));
            return;
        }
        mouseAt = e.position;
        const auto moved = e.position - pressAt;
        if (! boxing && ! dragging && owner.poly.numLayers > 0 && moved.getDistanceFromOrigin() >= 5.0f && (dragLayer < 0 || std::abs (moved.x) > std::abs (moved.y)))
            boxing = true;
        if (boxing)
        {
            scrollAtEdge (e);
            // From the hit or rest nearest to the press to the one nearest to the mouse; at least one of them.
            const int a = rowAt (pressAt.y), b = rowAt (e.position.y);
            PolyrhythmPanel::Box box { std::min (a, b), std::max (a, b), 0.0, 0.0 };
            const auto units = unitsOf (box.first, box.last);
            auto nearest = [&] (double beat) { return *std::min_element (units.begin(), units.end(), [beat] (double x, double y) { return std::abs (x - beat) < std::abs (y - beat); }); };
            const double start = nearest (pressBeat), end = nearest (beatAt (e.position.x));
            box.from = std::min (start, end);
            box.to = std::max (start, end);
            if (box.to - box.from < 1.0e-7)
            {
                const auto after = std::upper_bound (units.begin(), units.end() - 1, pressBeat);   // the one pressed on
                box.to = *after;
                box.from = after == units.begin() ? 0.0 : *(after - 1);
            }
            owner.box = box;
            owner.showLength();
            repaint();
            return;
        }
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
        if (barGrab >= 0.0f)
        {
            barGrab = -1.0f;
            owner.rememberLanes();
            repaint();
            return;
        }
        if (loopAnchor >= 0.0)
        {
            loopAnchor = -1.0;
            if (! loopMoved) owner.setLoop (0.0, 0.0);   // a click on the ruler (no drag) ends the loop
            return;
        }
        if (boxing)
        {
            boxing = false;
            dragLayer = -1;
            owner.showSelected();
            repaint();
            return;
        }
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
        if (zoom > 1.0 && getMouseXYRelative().y >= getHeight() - kBar)
            return "Scroll bar\nThe lanes are zoomed in. Drag this left or right to see another part (Shift + mouse wheel does the same).\nCtrl + mouse wheel over the lanes: zoom. Zoom all the way out and the whole rhythm fits again.";
        if (getMouseXYRelative().y < kRuler)
            return "Ruler\nDrag here to mark a part (gold): Play then repeats only that part. It snaps to the beats and to every hit and silent part of all layers you hear.\n"
                   "Hold Shift while you drag: no snapping, any place you like.\n"
                   "Click here once (no drag) to end the loop.\n"
                   "With Speed up on, it gets faster as the part comes round again. It works with Play on this tab; under the tab in Play & Write, use Loop section there.";
        const auto [layer, step] = hitAt (getMouseXYRelative());
        if (layer >= 0)
        {
            const auto& p = owner.poly;
            const auto& l = p.layers[(size_t) layer];
            const bool rest = l.hitRest[(size_t) step];
            return "Layer " + juce::String (layer + 1) + ", hit " + juce::String (step + 1) + " of " + juce::String (l.numHits)
                 + (l.loops > 1 ? juce::String() : " (step " + juce::String (l.hitStep[(size_t) step] + 1) + " of " + juce::String (l.pulses) + ")")
                 + "\nSounds " + showBeats (polyHitPhase (p, layer, step) * polyLayerBeats (p, layer)) + " beats into "
                 + (l.loops > 1 ? "its " + juce::String (l.loops) + " bars (this one is in bar " + juce::String (l.hitStep[(size_t) step] + 1) + ")."
                    : l.length > 0.0 ? "its own loop (" + showBeats (l.length) + " beats long)." : juce::String ("the cycle."))
                 + (rest ? "\nNow silent. Click to make it sound again." : "\nClick to make this hit silent (a rest).")
                 + "\nDrag up to split its step into more even parts (2, 3, 4...), down for fewer; the step keeps its "
                   "length. Shift + drag splits only this one part (a group inside a group).";
        }
        return "Lanes\nOne row per layer, next to its controls. Left to right = one cycle; the numbers on top are the "
               "beats, the small ticks the counting grid. Each cell is a step, a dot = a hit, the soft bar = how long it lasts. "
               "A bracket with a number = a step split into that many even parts.\n"
               "Gold lines = layers hitting together. Click a dot to make that hit silent (an empty ring), click again "
               "to bring it back. Drag a dot up or down to split its step.\n"
               "Drag sideways (or from an empty place) = select a part of one or more layers with a box. It snaps to their hits and silent parts. "
               "Then Ctrl + C = copy, Ctrl + V = put it in where the mouse is (a line shows the place, nothing is lost), Backspace = take it out, Delete = only make it silent, Esc = no selection.\n"
               "On Cycle, the cycle stays as long as it is and the notes share it again. A layer with its own length gets longer or shorter.\n"
               "Ctrl + mouse wheel = zoom in or out where the mouse is. Zoomed in: Shift + wheel or the bar at the bottom = move left or right; while it plays, the view follows.";
    }

    // =========================================================================
    std::vector<PolyNode> PolyrhythmPanel::LayerTree::treeSteps() const
    {
        return polyStepsOf (owner.poly.layers[(size_t) std::clamp (owner.selectedLayer, 0, std::max (0, owner.poly.numLayers - 1))]);
    }

    bool PolyrhythmPanel::LayerTree::storeTree (std::vector<PolyNode> steps)
    {
        auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        if (const int more = (int) steps.size() - l.loops; l.loops > 1 && more != 0)
        {
            // The top level is the bars: one added (a copy of the one before it) or removed there.
            const int index = topIndex;
            topIndex = -1;
            owner.checkpoint();
            const auto was = owner.poly;
            const auto [from, to] = owner.spanOf ({ std::max (0, index) });
            if (index < 0 || std::abs (more) != 1 || topAdded != (more > 0)
                || ! (topAdded ? polyAddBar (owner.poly, owner.selectedLayer, index) : polyRemoveBar (owner.poly, owner.selectedLayer, index))) return false;
            owner.changed();
            owner.keepLoop (was, owner.selectedLayer, topAdded ? to : from, topAdded ? 0.0 : to - from);
            return true;
        }
        topIndex = -1;
        owner.checkpoint();
        if (! polyStoreSteps (l, steps)) return false;
        owner.changed();
        return true;
    }

    std::vector<double> PolyrhythmPanel::LayerTree::topShares() const
    {
        const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        std::vector<double> out;
        if (l.ownBars) for (int b = 0; b < l.loops; ++b) out.push_back (polyLoopShare (l, b));
        return out;
    }

    double PolyrhythmPanel::LayerTree::treeBeats() const { return polyLayerBeats (owner.poly, owner.selectedLayer); }
    juce::Colour PolyrhythmPanel::LayerTree::treeColour() const { return owner.colourOf (std::clamp (owner.selectedLayer, 0, std::max (0, owner.poly.numLayers - 1))); }
    bool PolyrhythmPanel::LayerTree::topIsLoops() const { return owner.poly.layers[(size_t) owner.selectedLayer].loops > 1; }

    juce::String PolyrhythmPanel::LayerTree::emptyText() const
    {
        return "No layers yet. Press + Layer (under the layers) to add one.";
    }

    juce::String PolyrhythmPanel::LayerTree::hintText() const
    {
        if (owner.clipNote.isNotEmpty()) return owner.clipNote;
        if (owner.writesInTime())
            return "Layer " + juce::String (owner.selectedLayer + 1) + ", in time: Shift + left click = 1 beat more after it, Shift + right click = this block away. "
                   "Alt + left / right click = divide it into more / fewer. The speed stays.";
        return "Layer " + juce::String (owner.selectedLayer + 1) + ": click = silent, drag = select (then Ctrl + C, Ctrl + V), Ctrl + click a group = open it. "
               "Shift / Alt + left / right click: more / fewer. Ctrl + right click = accent. B + click = new bar.";
    }

    void PolyrhythmPanel::LayerTree::forEachFlash (const std::function<void (int, float)>& f) const
    {
        owner.forEachFlash (owner.selectedLayer, owner.position(), [&f] (double, int hit, float flash) { f (hit, flash); });
    }

    int PolyrhythmPanel::LayerTree::treeVersion() const { return owner.worked().version * kMaxPolyLayers + owner.selectedLayer; }

    double PolyrhythmPanel::LayerTree::playPhase() const
    {
        const double pos = owner.position();
        if (pos < 0.0 || ! polyAudible (owner.poly, owner.selectedLayer)) return -1.0;
        return owner.layerPhase (owner.selectedLayer, pos - owner.poly.layers[(size_t) owner.selectedLayer].offset);
    }

    juce::String PolyrhythmPanel::LayerTree::hitTooltip (int hit, bool rest, double beats, int chance) const
    {
        return "Hit " + juce::String (hit + 1) + (rest ? " (silent)" : "") + "\nLasts " + showBeats (beats)
             + " beats. Click to make it " + (rest ? "sound again." : "silent (a rest).")
             + (chance < 100 ? "\nPlays " + juce::String (chance) + "% of the time." : juce::String())
             + "\nRight click = how often it plays (100 / 75 / 50 / 25 %)."
               "\nShift + click / right click = one more beat right after it / remove it (its group shares the time).\n"
               "Alt + click = split it into 2 parts.";
    }

    juce::String PolyrhythmPanel::LayerTree::tooltipText() const
    {
        return "Step editor\nThe selected layer's steps as blocks over time (click a layer's row or lane to choose it). "
               "The block under the mouse is marked in the lanes above too. "
               "A group sits above its parts. Click a group = all its hits silent / sound; Ctrl + click a group to open it; the path on top goes back (Backspace = one level back). "
               "Click a hit: silent / sound.\n"
               "Drag over the blocks = select a part, down to the smallest hit or silent part. Then Ctrl + C = copy, Ctrl + V = put it in before or after the block under the mouse "
               "(a line shows the place, nothing is lost), Backspace = take it out, Delete = only make it silent, Esc = no selection.\n"
               "On Cycle, the cycle stays as long as it is and the notes share it again. A layer with its own length gets longer or shorter.\n"
               "Shift + click / right click a block = one more / one fewer beat in its group. "
               "Alt + click / right click = one more / one fewer part inside it.\n"
               "With Add in time on, Shift + click adds a whole beat and Shift + right click takes the block away with its time: the layer gets longer or shorter, the speed stays.\n"
               "Ctrl + right click a note = an accent (louder); again = no accent. Any note can have one, also a part inside a step; on a group it goes on its first note. Bars do not change.\n"
               "Notes with an accent have a white line on top (and a > when there is room).\n"
               "Hold B + click a step = a new bar starts there; B + right click = its bar joins the one before it. The hits keep their times.\n"
               "Ctrl + C copies the block under the mouse (a step, a group or a hit), Ctrl + V puts the copy in next to the block under the mouse.";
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
    BarsView::BarsView (PolyrhythmPanel& o) : owner (o)
    {
        const juce::String tip = "Type the size of the new bar in the box, for example 7/8 or 3/16, then press + Bar (or Enter): the new bar goes to the end of this layer.\n"
                                 "7/8 = 7 notes, each an 1/8 note. 3/16 = 3 notes, each a 1/16 note. 1/4 = one note of 1 beat. All of them sound; click the ones you want silent.\n"
                                 "Nothing is copied and the other bars do not change. Press again for one more bar of the same size (up to 256 bars).";
        addButton.setTooltip ("+ Bar\n" + tip);
        addButton.onClick = [this] { appendBar(); };
        sizeBox.setTooltip ("Size of the new bar\n" + tip);
        sizeBox.setFont (juce::FontOptions (14.0f));
        sizeBox.setJustification (juce::Justification::centred);
        sizeBox.setSelectAllWhenFocused (true);
        sizeBox.setInputRestrictions (9, "0123456789/ ");
        sizeBox.setTextToShowWhenEmpty ("7/8", theme::textDim);
        sizeBox.setText ("4/4", juce::dontSendNotification);
        sizeBox.onReturnKey = [this] { appendBar(); };
        sizeBox.onEscapeKey = [this] { sizeBox.giveAwayKeyboardFocus(); };
        sizeBox.onTextChange = [this]
        {
            sizeBox.setColour (juce::TextEditor::outlineColourId, theme::outline);
            sizeBox.repaint();
        };
        addAndMakeVisible (sizeBox);
        barBox.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        barBox.setJustification (juce::Justification::centred);
        barBox.setSelectAllWhenFocused (true);
        barBox.setInputRestrictions (9, "0123456789/ ");
        barBox.setTooltip ("Size of this bar\nType it, for example 7/8 or 3/16, then press Enter. 7/8 = 7 notes, each an 1/8 note.\n"
                           "Notes that keep their size stay as they are; else the bar gets new notes. Esc or a click somewhere else = no change.");
        barBox.onReturnKey = [this] { useTypedSize(); };
        barBox.onEscapeKey = [this] { barBox.setVisible (false); owner.grabKeyboardFocus(); };
        barBox.onFocusLost = [this] { barBox.setVisible (false); };
        barBox.onTextChange = [this] { barBox.setColour (juce::TextEditor::outlineColourId, theme::accent); barBox.repaint(); };
        addChildComponent (barBox);
        for (auto* box : { &sizeBox, &barBox })   // marked text stays easy to read
        {
            box->setColour (juce::TextEditor::highlightColourId, theme::accent.withAlpha (0.35f));
            box->setColour (juce::TextEditor::highlightedTextColourId, theme::text);
        }
        addAndMakeVisible (addButton);
        sameButton.setTooltip ("Same hits in every bar\nEvery bar of this layer gets the hits of its bar 1 again. The bars keep their lengths.");
        sameButton.onClick = [this]
        {
            owner.checkpoint();
            polyCopyLoop (owner.poly.layers[(size_t) owner.selectedLayer], 0);
            owner.changed (true);
        };
        addAndMakeVisible (sameButton);
    }

    void BarsView::refresh()
    {
        const int count = owner.poly.numLayers > 0 ? owner.poly.layers[(size_t) owner.selectedLayer].loops : 0;
        addButton.setEnabled (count > 0 && count < kMaxPolyLoops);
        sameButton.setEnabled (count > 1);
        if (barBox.isVisible() && (layerTyped != owner.selectedLayer || barTyped >= count)) barBox.setVisible (false);
        repaint();
    }

    void BarsView::resized()
    {
        sameButton.setBounds (getWidth() - 170, 2, 170, 24);
        addButton.setBounds (sameButton.getX() - 6 - 70, 2, 70, 24);
        sizeBox.setBounds (addButton.getX() - 4 - 72, 2, 72, 24);
    }

    juce::Rectangle<float> BarsView::blockArea (int bar) const
    {
        const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        const auto w = (float) getWidth();
        return { w * (float) polyLoopStart (l, bar) + 1.5f, 32.0f, w * (float) polyLoopShare (l, bar) - 3.0f, (float) kHeight - 36.0f };
    }

    int BarsView::barAt (juce::Point<float> p) const
    {
        for (int b = 0; b < owner.poly.layers[(size_t) owner.selectedLayer].loops; ++b)
            if (blockArea (b).contains (p)) return b;
        return -1;
    }

    juce::String BarsView::effectText() const
    {
        const auto& p = owner.poly;
        const int layer = owner.selectedLayer, lead = polyBarLayer (p);
        if (p.layers[(size_t) layer].loops < 2) return "It plays the same every time. + Bar adds a second bar, as long as the box says.";
        const auto only = "Only layer " + juce::String (layer + 1) + " changes.";
        if (! p.layers[(size_t) layer].ownBars) return only + " Its bars are all as long; each can have its own hits.";
        if (lead == layer) return only + " The bar lines (B1, B2...) and the bars in Play & Write follow it too.";
        if (lead >= 0)     return only + " The bar lines follow layer " + juce::String (lead + 1) + ".";
        return only + " It is not heard now, so the bar lines do not follow it.";
    }

    void BarsView::paint (juce::Graphics& g)
    {
        const auto& p = owner.poly;
        if (p.numLayers <= 0) return;
        const int layer = owner.selectedLayer;
        const auto& l = p.layers[(size_t) layer];
        const auto col = owner.colourOf (layer);
        const auto mouse = getMouseXYRelative().toFloat();

        const juce::Font title (juce::FontOptions (14.0f, juce::Font::bold));
        const auto text = "Layer " + juce::String (layer + 1) + " plays " + (l.loops > 1 ? juce::String (l.loops) + " bars in turn" : juce::String ("1 bar"));
        const float w = juce::GlyphArrangement::getStringWidth (title, text);
        g.setFont (title);
        g.setColour (col.brighter (0.3f));
        g.drawText (text, juce::Rectangle<float> (0.0f, 2.0f, w + 4.0f, 24.0f), juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (13.0f));
        g.setColour (theme::text);
        // Over a bar: what the clicks do. Else: what these bars change.
        g.drawText (isMouseOver() && barAt (mouse) >= 0 ? juce::String ("Click: type its size. Right click: menu. Alt + left / right click: 1 step more / fewer. Shift: 1 bar more / fewer.") : effectText(),
                    juce::Rectangle<float> (w + 16.0f, 2.0f, std::max (0.0f, (float) sizeBox.getX() - w - 26.0f), 24.0f),
                    juce::Justification::centredLeft, true);

        // The bar playing now is brighter.
        int now = -1;
        if (const double phase = l.loops > 1 && owner.running() && polyAudible (p, layer) ? owner.layerPhase (layer, owner.position() - l.offset) : -1.0; phase >= 0.0)
            for (int b = 0; b < l.loops; ++b)
                if (phase >= polyLoopStart (l, b) - 1.0e-9) now = b;
        const auto steps = polyStepsPerBar (l);
        for (int b = 0; b < l.loops; ++b)
        {
            const auto r = blockArea (b);
            const bool over = isMouseOver() && r.contains (mouse);
            g.setColour (col.withAlpha (b == now ? 0.42f : over ? 0.28f : 0.18f));
            g.fillRoundedRectangle (r, 7.0f);
            g.setColour (col.withAlpha (b == now || over ? 1.0f : 0.6f));
            g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.2f);
            const auto length = juce::String (polyBeatsAsMeter (polyBarBeats (p, layer, b)));
            const auto count = juce::String (steps[(size_t) b]) + (steps[(size_t) b] == 1 ? " step" : " steps");
            // Each line: the longest text that fits. A length too wide for its bar stands like a time signature (1 over 8).
            auto fits = [&] (const juce::Font& font, const juce::String& s, float room) { return juce::GlyphArrangement::getStringWidth (font, s) <= room; };
            auto inside = r.reduced (2.0f, 3.0f);
            const juce::Font big (juce::FontOptions (16.0f, juce::Font::bold)), small (juce::FontOptions (12.0f));
            const auto brief = length.upToFirstOccurrenceOf (" beat", false, false);
            g.setColour (theme::text);
            if (! fits (big, brief, inside.getWidth()) && brief.containsOnly ("0123456789/") && brief.containsChar ('/'))
            {
                const auto top = brief.upToFirstOccurrenceOf ("/", false, false), bottom = brief.fromFirstOccurrenceOf ("/", false, false);
                for (float size : { 15.0f, 12.0f, 9.0f })
                {
                    const juce::Font font (juce::FontOptions (size, juce::Font::bold));
                    const float wide = std::max (juce::GlyphArrangement::getStringWidth (font, top), juce::GlyphArrangement::getStringWidth (font, bottom));
                    if (wide > r.getWidth() - 2.0f) continue;
                    const auto middle = r.getCentre();
                    g.setFont (font);
                    g.drawText (top, r.withBottom (middle.y).withTrimmedTop (middle.y - r.getY() - size - 2.0f), juce::Justification::centred, false);
                    g.drawText (bottom, r.withTop (middle.y).withHeight (size + 2.0f), juce::Justification::centred, false);
                    g.fillRect (juce::Rectangle<float> (wide, 1.2f).withCentre (middle));
                    break;
                }
                continue;
            }
            g.setFont (big);
            for (const auto& name : { length, brief })
                if (fits (big, name, inside.getWidth())) { g.drawText (name, inside.withHeight (inside.getHeight() * 0.56f), juce::Justification::centred, false); break; }
            g.setColour (theme::textDim.brighter (0.2f));
            g.setFont (small);
            for (const auto& name : { "Bar " + juce::String (b + 1) + ", " + count, count, juce::String (steps[(size_t) b]) })
                if (fits (small, name, inside.getWidth() - 4.0f)) { g.drawText (name, inside.withTrimmedTop (inside.getHeight() * 0.56f), juce::Justification::centred, false); break; }
        }

        // The note under the mouse in the step editor (or the bar under it here): its bar has a white frame, its place is lighter.
        if (double from = 0.0, to = 0.0; owner.blockUnderMouse (from, to))
            for (int b = 0; b < l.loops; ++b)
            {
                const double start = polyLoopStart (l, b), end = start + polyLoopShare (l, b);
                if (to <= start + 1.0e-9 || from >= end - 1.0e-9) continue;
                const auto r = blockArea (b);
                const float x0 = std::max (r.getX(), (float) (from * getWidth())), x1 = std::max (x0 + 3.0f, std::min (r.getRight(), (float) (to * getWidth())));
                g.setColour (juce::Colours::white.withAlpha (0.25f));
                g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (x0, r.getY(), x1, r.getBottom()), 5.0f);
                g.setColour (juce::Colours::white);
                g.drawRoundedRectangle (r.reduced (0.7f), 7.0f, 1.6f);
            }
    }

    std::vector<int> BarsView::barPath (int bar) const
    {
        return owner.poly.layers[(size_t) owner.selectedLayer].loops > 1 ? std::vector<int> { bar } : std::vector<int> {};   // one bar = the whole layer
    }

    void BarsView::setBar (int bar, double beats)
    {
        owner.checkpoint();
        const auto was = owner.poly;
        const auto [from, to] = owner.spanOf (barPath (bar));
        if (! polySetBarBeats (owner.poly, owner.selectedLayer, bar, beats)) return;
        owner.changed (true);
        const double shorter = std::max (0.0, to - from - beats);   // it changes at its end
        owner.keepLoop (was, owner.selectedLayer, to - shorter, shorter);
    }

    void BarsView::stepBar (int bar, int more)
    {
        const auto& p = owner.poly;
        const double length = polyBarBeats (p, owner.selectedLayer, bar);
        const int steps = polyStepsPerBar (p.layers[(size_t) owner.selectedLayer])[(size_t) bar];
        if (steps + more >= 1 && steps + more <= kMaxPolyPulses) setBar (bar, length * (steps + more) / steps);
    }

    void BarsView::addBar (int after)
    {
        owner.checkpoint();
        const auto was = owner.poly;
        const double end = owner.spanOf (barPath (after)).second;
        if (! polyAddBar (owner.poly, owner.selectedLayer, after)) { owner.flashButton (addButton, "Full"); return; }
        if (owner.poly.layers[(size_t) owner.selectedLayer].loops == 2) owner.tree.zoomTo ({});   // its blocks were steps, now they are bars
        owner.changed (true);
        owner.keepLoop (was, owner.selectedLayer, end, 0.0);
    }

    bool BarsView::readSize (juce::TextEditor& box, int& count, int& unit)
    {
        const bool readable = polyReadMeter (box.getText().toStdString(), count, unit);
        if (readable && 4.0 * count / unit >= kMinPolyBar - 1.0e-9) return true;
        box.setColour (juce::TextEditor::outlineColourId, theme::bad);
        box.repaint();
        owner.showNote (readable ? "That bar is too short: 1/16 is the shortest." : "Type the size of the bar, for example 7/8 or 3/16.");
        return false;
    }

    void BarsView::typeSize (int bar)
    {
        barTyped = bar;
        layerTyped = owner.selectedLayer;
        // Over the bar; a short bar gets a box wide enough to type in.
        const auto r = blockArea (bar);
        const int wide = 84;
        barBox.setBounds (juce::jlimit (0, std::max (0, getWidth() - wide), juce::roundToInt (r.getCentreX()) - wide / 2), juce::roundToInt (r.getCentreY()) - 18, wide, 36);
        // Its size now; a bar only triplets fill: in 12ths, 24ths...
        const double beats = polyBarBeats (owner.poly, owner.selectedLayer, bar);
        juce::String text;
        for (int unit : { 4, 8, 16, 32, 64, 6, 12, 24, 48, 20, 40 })
            if (const double n = beats * unit / 4.0; std::abs (n - std::round (n)) < 1.0e-7) { text = juce::String (std::lround (n)) + "/" + juce::String (unit); break; }
        sizeWas = text;
        barBox.setText (text, juce::dontSendNotification);
        barBox.setColour (juce::TextEditor::outlineColourId, theme::accent);
        barBox.setColour (juce::TextEditor::focusedOutlineColourId, theme::accent);
        barBox.setVisible (true);
        barBox.toFront (false);
        barBox.grabKeyboardFocus();
        barBox.selectAll();
    }

    void BarsView::useTypedSize()
    {
        const int bar = barTyped;
        int count = 0, unit = 0;
        if (! readSize (barBox, count, unit)) return;
        barBox.setVisible (false);
        owner.grabKeyboardFocus();   // Ctrl + Z works at once
        if (barBox.getText().trim() == sizeWas || layerTyped != owner.selectedLayer || bar < 0 || bar >= owner.poly.layers[(size_t) layerTyped].loops) return;
        const double beats = 4.0 * count / unit;
        const auto was = owner.poly;
        auto next = was;
        const auto [from, to] = owner.spanOf (barPath (bar));
        if (! polySetBarMeter (next, layerTyped, bar, count, unit)) { owner.showNote ("No room: a bar holds up to " + juce::String (kMaxPolyPulses) + " steps, and a layer up to 4096 hits and rests."); return; }
        owner.checkpoint();
        owner.poly = next;
        owner.changed (true);
        const double shorter = std::max (0.0, to - from - beats);   // it changes at its end
        owner.keepLoop (was, owner.selectedLayer, to - shorter, shorter);
    }

    void BarsView::appendBar()
    {
        int count = 0, unit = 0;
        if (! readSize (sizeBox, count, unit)) return;
        const auto was = owner.poly;
        auto next = was;
        const double end = owner.spanOf (barPath (was.layers[(size_t) owner.selectedLayer].loops - 1)).second;
        if (! polyAppendBar (next, owner.selectedLayer, count, unit)) { owner.flashButton (addButton, "Full"); return; }
        owner.checkpoint();
        owner.poly = next;
        if (owner.poly.layers[(size_t) owner.selectedLayer].loops == 2) owner.tree.zoomTo ({});   // its blocks were steps, now they are bars
        owner.changed (true);
        owner.keepLoop (was, owner.selectedLayer, end, 0.0);
    }

    void BarsView::addTime (int after, double beats)
    {
        owner.checkpoint();
        const auto was = owner.poly;
        const double end = owner.spanOf (barPath (after)).second;
        if (! polyAddRest (owner.poly, owner.selectedLayer, after, beats))
        {
            owner.showNote ("No room: with several bars, a bar holds up to " + juce::String (kMaxPolyPulses) + " steps, and a layer up to " + juce::String (kMaxPolyLoops) + " bars.");
            return;
        }
        if (owner.poly.layers[(size_t) owner.selectedLayer].loops == 2) owner.tree.zoomTo ({});   // its blocks were steps, now they are bars
        owner.changed (true);
        owner.keepLoop (was, owner.selectedLayer, end, 0.0);
        owner.showNote ("Added " + showBeats (beats) + (beats > 1.0 ? " beats" : " beat") + " at the end of bar " + juce::String (after + 1) + ". Click the new block to make it sound.");
    }

    void BarsView::splitBar (int bar, int step)
    {
        auto next = owner.poly;
        if (! polySplitBar (next, owner.selectedLayer, bar, step))
        {
            owner.showNote ("No bar can start here: a bar is a 16th or longer, and a layer has up to " + juce::String (kMaxPolyLoops) + " bars.");
            return;
        }
        owner.checkpoint();
        owner.poly = next;
        owner.barToggle.setToggleState (true, juce::dontSendNotification);   // the bars it made
        owner.tree.layerChanged();   // its blocks may be bars now
        owner.changed (true);
        owner.showNote ("A new bar starts here. B + right click it = one bar again.");
    }

    void BarsView::joinBar (int bar)
    {
        auto next = owner.poly;
        if (! polyJoinBar (next, owner.selectedLayer, bar))
        {
            owner.showNote ("They cannot be one bar: their steps have different lengths.");
            return;
        }
        owner.checkpoint();
        owner.poly = next;
        owner.tree.layerChanged();   // its blocks may be steps again
        owner.changed (true);
        owner.showNote ("The two bars are one now.");
    }

    void BarsView::removeBar (int bar)
    {
        owner.checkpoint();
        const auto was = owner.poly;
        const auto [from, to] = owner.spanOf (barPath (bar));
        if (! polyRemoveBar (owner.poly, owner.selectedLayer, bar)) return;
        if (owner.poly.layers[(size_t) owner.selectedLayer].loops == 1) owner.tree.zoomTo ({});
        owner.changed (true);
        owner.keepLoop (was, owner.selectedLayer, from, to - from);
    }

    void BarsView::keepOnly (int bar)
    {
        owner.checkpoint();
        for (int b = owner.poly.layers[(size_t) owner.selectedLayer].loops - 1; b >= 0; --b)
            if (b != bar) polyRemoveBar (owner.poly, owner.selectedLayer, b);
        owner.tree.zoomTo ({});
        owner.changed (true);
    }

    void BarsView::showMenu (int bar)
    {
        const auto& l = owner.poly.layers[(size_t) owner.selectedLayer];
        const double now = polyBarBeats (owner.poly, owner.selectedLayer, bar);
        juce::PopupMenu menu;
        menu.addSectionHeader ("Bar " + juce::String (bar + 1) + " is");
        // The id is the length in 16ths.
        auto add = [now] (juce::PopupMenu& to, int sixteenths, const juce::String& text)
        {
            to.addItem (sixteenths, text, true, std::abs (now * 4.0 - sixteenths) < 1.0e-9);
        };
        for (int n : { 2, 3, 4, 5, 6, 7 }) add (menu, n * 4, juce::String (n) + "/4" + (n == 3 ? "  (as long as 6/8)" : n == 6 ? "  (as long as 12/8)" : ""));
        menu.addSeparator();
        for (int n : { 3, 5, 7, 9, 11, 13, 15 }) add (menu, n * 2, juce::String (n) + "/8");
        juce::PopupMenu short16;
        for (int n : { 3, 5, 7, 9, 11, 13, 15, 17, 19 }) add (short16, n, juce::String (n) + "/16");
        menu.addSubMenu ("In 16ths", short16);
        juce::PopupMenu time;
        for (int n : { 1, 2, 3, 4, 6, 8, 12, 16 })   // ids 2000 + the length in 16ths
            time.addItem (2000 + n, juce::String (polyBeatsAsMeter (n / 4.0)) + (n == 2 ? "  (half a beat)" : n == 4 ? "  (1 beat)" : ""));
        menu.addSeparator();
        menu.addSubMenu ("Add time after it (silent, all hits keep their times)", time, l.loops < kMaxPolyLoops);
        menu.addSeparator();
        // A new bar inside this one: before which step (ids 10000 + the step). The hits keep their times.
        const int steps = polyStepsPerBar (l)[(size_t) bar];
        juce::PopupMenu cuts;
        for (int s = 1; s < steps; ++s)
        {
            const double head = now * s / steps;
            cuts.addItem (10000 + s, "At step " + juce::String (s + 1) + "  (" + juce::String (polyBeatsAsMeter (head)) + " + " + juce::String (polyBeatsAsMeter (now - head)) + ")",
                          head >= 0.25 - 1.0e-9 && now - head >= 0.25 - 1.0e-9);
        }
        menu.addSubMenu ("Start a new bar inside it (all hits keep their times)", cuts, steps > 1 && l.loops < kMaxPolyLoops);
        menu.addItem (1004, "Join it with the bar before it", bar > 0);
        menu.addItem (1001, "Copy this bar (the copy comes right after it)", l.loops < kMaxPolyLoops);
        menu.addItem (1002, "Remove this bar", l.loops > 1);
        menu.addItem (1003, "Keep only this bar (back to 1 bar)", l.loops > 1);
        juce::Component::SafePointer<BarsView> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (blockArea (bar).toNearestInt())),
                            [safe, bar] (int chosen)
        {
            if (safe == nullptr || chosen == 0 || bar >= safe->owner.poly.layers[(size_t) safe->owner.selectedLayer].loops) return;
            if (chosen > 10000) safe->splitBar (bar, chosen - 10000);
            else if (chosen == 1004) safe->joinBar (bar);
            else if (chosen == 1001) safe->addBar (bar);
            else if (chosen == 1002) safe->removeBar (bar);
            else if (chosen == 1003) safe->keepOnly (bar);
            else if (chosen > 2000) safe->addTime (bar, (chosen - 2000) / 4.0);
            else safe->setBar (bar, chosen / 4.0);
        });
    }

    void BarsView::mouseMove (const juce::MouseEvent&)
    {
        repaint();
        owner.lanes.repaint();   // the bar is marked there too
        owner.lengthLine.repaint();
    }

    // =========================================================================
    std::pair<juce::String, double> LengthLine::part() const
    {
        const auto& p = owner.poly;
        if (p.numLayers <= 0) return {};
        const double length = polyLayerBeats (p, owner.selectedLayer);
        if (owner.tree.hasSelection()) return { "Selected", (owner.tree.selectionTo() - owner.tree.selectionFrom()) * length };
        if (owner.hasBox()) return { "Selected", owner.box.to - owner.box.from };
        if (const int bar = owner.bars.isVisible() ? owner.bars.barUnderMouse() : -1; bar >= 0) return { "Bar " + juce::String (bar + 1), polyBarBeats (p, owner.selectedLayer, bar) };
        if (double from = 0.0, to = 0.0; owner.blockUnderMouse (from, to)) return { "Under the mouse", (to - from) * length };
        return {};
    }

    void LengthLine::paint (juce::Graphics& g)
    {
        const auto& p = owner.poly;
        if (p.numLayers <= 0) return;
        const juce::Font bold (juce::FontOptions (13.0f, juce::Font::bold)), plain (juce::FontOptions (13.0f));
        auto wide = [] (const juce::Font& f, const juce::String& s) { return juce::GlyphArrangement::getStringWidth (f, s) + 4.0f; };
        auto area = getLocalBounds().toFloat();
        // Its name, then the lengths; false = no room for it.
        auto show = [&] (const juce::String& name, double beats, juce::Colour colour, juce::Rectangle<float>& room)
        {
            const auto text = juce::String (polyLengthText (beats));
            const float a = wide (bold, name + ":  "), b = wide (plain, text);
            if (a + b > room.getWidth()) return false;
            g.setFont (bold);
            g.setColour (colour);
            g.drawText (name + ":", room.removeFromLeft (a), juce::Justification::centredLeft, false);
            g.setFont (plain);
            g.setColour (theme::text);
            g.drawText (text, room.removeFromLeft (b), juce::Justification::centredLeft, false);
            room.removeFromLeft (28.0f);
            return true;
        };
        const auto layer = "Layer " + juce::String (owner.selectedLayer + 1);
        const double length = polyLayerBeats (p, owner.selectedLayer);
        const auto [name, beats] = part();
        auto after = area;
        after.removeFromLeft (wide (bold, layer + ":  ") + wide (plain, juce::String (polyLengthText (length))) + 28.0f);
        const bool both = beats <= 0.0 || wide (bold, name + ":  ") + wide (plain, juce::String (polyLengthText (beats))) <= after.getWidth();
        if (both) show (layer, length, owner.colourOf (owner.selectedLayer).brighter (0.3f), area);   // a small window: only the part
        if (beats > 0.0) show (name, beats, theme::accent, area);
    }

    juce::String LengthLine::getTooltip()
    {
        return "How long it is\nThe whole selected layer (all its bars together): as one time signature, in beats, and how many 16ths, 32nds or 64ths fill the same time.\n"
               "Next to it the same for the part you selected, or for the block or bar under the mouse.\n"
               "Use it to fill the same time on another layer: 104 16ths and 208 32nds last equally long. A length that only triplets fill is counted in triplets.";
    }

    void BarsView::mouseDown (const juce::MouseEvent& e)
    {
        owner.grabKeyboardFocus();
        const int bar = barAt (e.position);
        if (bar < 0) return;
        // As in the step editor: Shift = one more / one fewer of these, Alt = one more / one fewer step inside it.
        const bool right = e.mods.isPopupMenu();
        if (e.mods.isShiftDown())    { if (right) removeBar (bar); else addBar (bar); }
        else if (e.mods.isAltDown()) stepBar (bar, right ? -1 : 1);
        else if (right) showMenu (bar);
        else typeSize (bar);
    }

    juce::String BarsView::getTooltip()
    {
        const auto mouse = getMouseXYRelative().toFloat();
        const int bar = barAt (mouse);
        if (bar >= 0)
            return "Bar " + juce::String (bar + 1) + "\nLasts " + juce::String (polyBeatsAsMeter (polyBarBeats (owner.poly, owner.selectedLayer, bar))) + ", "
                   + juce::String (polyStepsPerBar (owner.poly.layers[(size_t) owner.selectedLayer])[(size_t) bar]) + " step(s).\n"
                   "Click: type its size, for example 7/8 (7 notes, each an 1/8 note), then Enter. The same as the box next to + Bar, but for this bar.\n"
                   "Right click: a menu with time signatures, add time after it (1/8, 1/4...), copy it or remove it. It can also start a new bar inside this one, or join it with the bar before it. Faster: hold B and click / right click a step in the step editor.\n"
                   "Alt + click / right click = one more / one fewer step at its end; the bar gets longer / shorter, the steps keep their size.\n"
                   "Shift + click / right click = one more bar right after it (a copy) / remove it.\n"
                   + (owner.poly.layers[(size_t) owner.selectedLayer].loops < 2
                      ? juce::String ("This is the only bar, so a new length becomes the layer's own Length (a polymeter).\n") : juce::String()) +
                   "In the menu and with Alt, a new length keeps the size of the steps: 7 steps in 7/8 become 9 steps in 9/8. When that does not fit, the same "
                   "steps are spread over the new length.\nIts hits are in the step editor right below.";
        return "Bars of one layer\n" + effectText() + "\nThe layer plays these bars one after the other, then starts again.";
    }

    // =========================================================================
    LayerRow::LayerRow (PolyrhythmPanel& o, int i) : owner (o), index (i)
    {
        pulses.setSliderStyle (juce::Slider::IncDecButtons);
        pulses.setScrollWheelEnabled (false);   // the wheel scrolls the page
        pulses.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 34, 26);
        pulses.setRange (1, kMaxPolyPulses, 1);
        pulses.setTooltip ("Steps\nHow many even steps this layer has in one cycle (1 to 256). "
                           "3 against 2 = one layer with 3 steps and one with 2.\n"
                           "A step can be split into faster even hits: drag its dot up in the lanes. Steps you split keep "
                           "their split when you change this number. With several bars: the steps in bar 1; the others follow.\n"
                           "With Add in time on (right of the step editor): + adds a beat at the end, - takes the last step away; the speed stays.");
        pulses.onValueChange = [this] { changed(); };
        addAndMakeVisible (pulses);

        offset.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        offset.setScrollWheelEnabled (false);   // the wheel scrolls the page
        offset.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 24);
        offset.textFromValueFunction = [] (double v) { return showBeats (v); };
        offset.valueFromTextFunction = [] (const juce::String& t) { return parseBeats (t); };
        offset.setDoubleClickReturnValue (true, 0.0);
        offset.setTooltip ("Offset (beats)\nA knob: drag up (or right) = this layer comes later, down (or left) = earlier. "
                           "It snaps to 1/48 of a beat (8ths, 16ths and triplets). Hold Shift while dragging for fine moves "
                           "(8 times slower, 1/192 beat). Or type any value in the box, fractions too: 1/2, 1/3, -1/8, 1 1/2. "
                           "Double-click the knob = back to 0.\n"
                           "An offset turns the polygon and moves the dots in the lanes.");
        offset.onValueChange = [this] { changed(); };
        addAndMakeVisible (offset);

        for (int s = 0; s < (int) PolySound::NumSounds; ++s)
            sound.addItem (polySoundName ((PolySound) s), s + 1);
        sound.setTooltip ("Sound\nThe sound of this layer. Wood block, Clave, Click, Bell and Soft beep follow the Note; "
                          "the drums and cymbals (Kick drum to China) do not. Different sounds (or notes) make the layers easy to tell apart.");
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
        countBox.setScrollWheelEnabled (false);   // the wheel scrolls the page
        countBox.setRange (1.0, kMaxPolyBeats, 1.0);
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
                           "beat, 8th quintuplets = 5 in 2 beats, 16th septuplets = 7 in a beat, 11ths = 11 in a beat, 13ths = 13 in a beat), "
                           "then how many: any count, "
                           "even ones too (6 sixteenths, 4 eighths...).\n"
                           "The number: drag it up / down, or double-click and type.\n"
                           "Text like 7/8 9/8 here: this layer plays bars of different lengths (set with Bar view, above the "
                           "step editor). Picking a length makes them all as long again.");
        unitBox.setTooltip (lengthTip);
        countBox.setTooltip (lengthTip);
        unitBox.onChange = [this] { changed(); };
        addAndMakeVisible (unitBox);

        note.setSliderStyle (juce::Slider::IncDecButtons);
        note.setScrollWheelEnabled (false);   // the wheel scrolls the page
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
        volume.setScrollWheelEnabled (false);   // the wheel scrolls the page
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (0.0, 1.0, 0.01);
        volume.setDoubleClickReturnValue (true, 0.8);   // double-click = back to the default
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
        pulses.setRange (1, kMaxPolyPulses, 1);   // several bars: steps in the first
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
                unitBox.setText (showBeats (l.length) + " beats", juce::dontSendNotification);   // typed in a file
            if (l.ownBars)   // bars of different lengths: shown here, set in the bars strip
                unitBox.setText (juce::String (polyBarsText (l)), juce::dontSendNotification);
            countBox.setEnabled (unitBox.getSelectedId() > 1);
        }
        note.setValue (l.note, juce::dontSendNotification);
        // To tab: only the strings this guitar has (filled again when the string count changes).
        const int strings = owner.proc.instrument.numStrings();
        if (target.getNumItems() != strings + 2)
        {
            target.clear (juce::dontSendNotification);
            target.addItem ("Chords", 1);
            for (int s = 0; s < strings; ++s) target.addItem ("String " + juce::String (s + 1), s + 2);
            target.addItem ("Not used", 100);
        }
        target.setSelectedId (l.target < 0 ? 100 : l.target + 1, juce::dontSendNotification);
        if (l.target >= strings) target.setText ("String " + juce::String (l.target + 1) + " (not on this guitar)", juce::dontSendNotification);
        volume.setValue (l.volume, juce::dontSendNotification);
        mute.setToggleState (l.muted, juce::dontSendNotification);
        solo.setToggleState (l.solo, juce::dontSendNotification);
        remove.setEnabled (p.numLayers > 0);
    }

    void LayerRow::changed()
    {
        auto& l = owner.poly.layers[(size_t) index];
        if (const int steps = (int) pulses.getValue(), more = steps - polyLoopSteps (l); more != 0)
        {
            // Add in time: whole beats more or fewer at the end, for a layer with its own length or a layer alone (the cycle goes
            // along). A layer in the cycle next to others stays in it: its steps share the cycle.
            const bool inTime = owner.writesInTime() && (l.length > 0.0 || l.loops > 1 || owner.poly.numLayers == 1);
            if (inTime)
                for (int k = 0; k < std::abs (more); ++k)
                {
                    const auto perBar = polyStepsPerBar (l);
                    const int last = std::max (0, l.loops - 1);
                    if (! (more > 0 ? polyAddInTime (owner.poly, index, last, kMaxPolyPulses, 1.0)
                                    : polyRemoveInTime (owner.poly, index, last, { perBar[(size_t) last] - 1 }))) break;
                }
            else polySetSteps (l, steps);   // in every loop
            if (inTime)
            {
                owner.changed();
                refresh();   // the length and (with several bars) the steps in bar 1 again
                return;
            }
        }
        l.offset = offset.getValue();
        l.sound = (PolySound) std::max (0, sound.getSelectedId() - 1);
        if (unitBox.getSelectedId() > 0) polyEqualBars (l);   // a length was picked: every bar as long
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
        auto r = getLocalBounds().withTrimmedTop (std::max (0, getHeight() - LanesView::kTableRow)).reduced (0, 3);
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
        return { 2.0f, (float) std::max (0, getHeight() - LanesView::kTableRow) + 5.0f, 26.0f, (float) LanesView::kTableRow - 10.0f };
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
                   "Ctrl + D: a copy of the selected layer right under it.\n"
                   "Ctrl + C, Ctrl + V: copy the selected layer (its hits and its sound) and paste it as a new layer, in another rhythm too.";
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
        playButton.setTooltip ("Play / Stop\nPlays all layers in a loop (or click the picture, or press Space). Every hit is a MIDI note "
                               "(see MIDI out), and with the Built-in sound on you also hear the layers' own sounds. "
                               "It stops when you open another tab.\n"
                               "To hear it under your tab, turn on Rhythm in Play & Write: while that plays, this picture runs with it and "
                               "Stop stops it.");
        playButton.onClick = [this] { togglePlay(); };
        playButton.getProperties().set ("look", "round");   // the same button as in Play & Write
        addAndMakeVisible (playButton);
        flagLabel.setColour (juce::Label::textColourId, theme::rhythmMark);
        flagLabel.setTooltip ("The rhythm you edit here\nYour tab in Play & Write has several rhythms, one at each pink flag. "
                              "This tab shows and changes one of them. To edit another one: Play & Write, click its flag, "
                              "Edit in the Polyrhythm tab.");
        addChildComponent (flagLabel);

        auto label = [this] (juce::Label& l, const juce::String& text, const juce::String& tip)
        {
            l.setText (text, juce::dontSendNotification);
            l.setJustificationType (juce::Justification::centredRight);
            l.setTooltip (tip);
            addAndMakeVisible (l);
        };

        const juce::String tempoTip ("Tempo\nBeats per minute of the cycle's beats (the numbers round the picture). "
                                     "Slow it down to learn a new polyrhythm. This tab has its own tempo; "
                                     "Play & Write keeps its own, until you turn on Rhythm there: then this is its tempo too.");
        label (tempoLabel, "Tempo", tempoTip);
        tempo.setSliderStyle (juce::Slider::LinearHorizontal);
        tempo.setScrollWheelEnabled (false);   // the wheel scrolls the page
        tempo.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
        tempo.setRange (1.0, 300.0, 1.0);
        tempo.setTextValueSuffix (" BPM");
        tempo.setTooltip (tempoTip);
        tempo.onValueChange = [this] { poly.bpm = tempo.getValue(); changed(); };
        addAndMakeVisible (tempo);
        tapButton.setTooltip ("Tap tempo (key T)\nTap one beat at a time, at least twice: the tempo becomes the average of your last taps (up to 8), "
                              "rounded to a whole number. A pause of 2 seconds starts a new count.\n"
                              "Use it to get the tempo of a recording. The beats are the ones of the Cycle (the numbers over the lanes).\n"
                              "Not used with Follow tempo.");
        tapButton.onClick = [this] { tapTempo(); };
        addAndMakeVisible (tapButton);

        const juce::String cycleTip ("Cycle\nHow many beats one cycle lasts: every layer spreads its hits evenly over it, "
                                     "and all layers start again together after it. 4 = one bar of 4/4, 3 1/2 = one bar of 7/8. 1/2 to 256 beats: use - and +, or "
                                     "click the number and type (3 1/2, 7/2 or 3.5).\n"
                                     "A longer cycle stretches every step. To add time at the end and keep the hits where they are: Bar view, click the bar, Add time after it.\n"
                                     "Layers with their own Length, or with bars of different lengths, do not follow it.");
        label (cycleLabel, "Cycle", cycleTip);
        cycle.setSliderStyle (juce::Slider::IncDecButtons);
        cycle.setScrollWheelEnabled (false);   // the wheel scrolls the page
        cycle.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 70, 26);
        cycle.setRange (0.5, kMaxPolyBeats, 0.5);
        cycle.setTextValueSuffix (" beats");
        cycle.setTooltip (cycleTip);
        cycle.onValueChange = [this] { poly.cycleBeats = cycle.getValue(); changed (true); };
        // The box moves in half beats; a cycle in between (1 step = ...) is shown as it is.
        cycle.textFromValueFunction = [this] (double v)
        {
            const double beats = std::abs (v - poly.cycleBeats) < 0.26 ? poly.cycleBeats : v;
            return showBeats (beats);   // " beats" is the suffix
        };
        cycle.valueFromTextFunction = [] (const juce::String& t) { return parseBeats (t); };
        addAndMakeVisible (cycle);
        stepBeatButton.setTooltip ("1 step = ...\nSays what one step of the selected layer is: a beat, an 8th or a 16th. The Tempo and the Cycle change "
                                   "together, so the rhythm sounds the same, but the BPM is the real one.\n"
                                   "Use it when your rhythm sounds like a recording but the BPM is far off: the menu shows the BPM of "
                                   "each choice, so pick the one near the recording.\n"
                                   "With Rhythm on in Play & Write, the notes of your tab follow the new BPM. Not used with Follow tempo.");
        stepBeatButton.onClick = [this] { showStepBeatMenu(); };
        addAndMakeVisible (stepBeatButton);

        presetBox.setTextWhenNothingSelected ("Presets...");
        refreshPresetBox();
        presetBox.setTooltip ("Presets\nSave as preset...: saves everything on this tab now as your own preset (a snapshot): "
                              "the layers with their patterns, sounds, lengths and bars, tempo, cycle, Speed up, Gaps, "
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
                setLoop (0.0, 0.0);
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
        retimeButton.onClick = [this] { if (onRetime) onRetime (std::max (1, writeCyclesBox.getSelectedId()), keepAccentsToggle.getToggleState()); };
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
        barToggle.setTooltip ("Bar view\nShows the bars of the selected layer above the step editor. It is only a view: turning it on or off never changes the sound.\n"
                              "Most rhythms do not need more than one bar. Use it when a layer should play something else in the next bar: "
                              "a fill in bar 4, or 7/8 and then 9/8.\n"
                              "First try the simple things: Steps (how many hits), Length (its own loop, a polymeter) and clicking hits silent.\n"
                              "A number like (2 bars) here: this layer has more than one bar.");
        barToggle.onClick = [this] { selectLayer (selectedLayer); };   // shows or hides the strip, the page is laid out again
        addAndMakeVisible (barToggle);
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
                               "again (5 against 7 sixteenths = 35 sixteenths), with each cycle marked (C1, C2... = cycle 1, 2; with bars: B1, B2...) and every "
                               "place the layers meet in gold. Very long periods show their first 256 beats.");
        fullToggle.setToggleState (true, juce::dontSendNotification);   // on at first (a saved choice wins)
        fullToggle.onClick = [this] { changed (true); };   // the page is laid out again (the lanes move)
        addAndMakeVisible (fullToggle);
        addAndMakeVisible (addButton);

        accentToggle.setTooltip ("Accent bar starts\nOn: the first hit of every bar is louder, so you hear where each bar starts (more accents: by hand, see below). An accent shows as a white line and a > in the step editor, and as a big dot with a cross in the lanes.\n"
                                 "Each layer follows its own bars: a layer with its own Length gets the accent each time it starts again.\n"
                                 "Accents by hand: Ctrl + right click any note in the step editor. They stay when this switch is off, and one bar start can be turned off the same way. On again = every bar start.");
        accentToggle.onClick = [this]
        {
            poly.accentFirst = accentToggle.getToggleState();
            for (auto& l : poly.layers) l.plainBars.reset();   // on = every bar start
            changed();
        };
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
        rampTo.setScrollWheelEnabled (false);   // the wheel scrolls the page
        rampTo.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
        rampTo.setRange (1.0, 300.0, 1.0);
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
        volume.setScrollWheelEnabled (false);   // the wheel scrolls the page
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (0.0, 1.0, 0.01);
        volume.setDoubleClickReturnValue (true, 0.8);   // double-click = back to the default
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
        writeButton.setTooltip ("Write to Play & Write\nWrites the polyrhythm into the phrase from the bar the cursor is in: "
                                "each cycle (or bar of the layer the bar lines follow) becomes a bar with its time signature (4 beats = 4/4, "
                                "3 1/2 = 7/8), and the rhythm's tempo and Speed up become tempo changes (not with Follow tempo); "
                                "after it, the bars and tempo go back to what they were. Each heard layer goes on its own "
                                "string (at its Note), one note per hit, as long as the hit (Keep accents while writing: with the accents); with more layers "
                                "than strings, layers that never hit at the same moment share a string. Groups that do not fit "
                                "the beat are written as tuplets (3 in 2 beats...). Silent hits stay rests; As heard also "
                                "leaves out Gaps and chance hits that did not play. Then choose the notes (type a fret number) "
                                "and lengths there. One Undo in Play & Write takes it all back.");
        writeButton.onClick = [this] { if (onWrite) onWrite (std::max (1, writeCyclesBox.getSelectedId()), asHeardToggle.getToggleState(), keepAccentsToggle.getToggleState()); };
        addAndMakeVisible (writeButton);
        asHeardToggle.setTooltip ("As heard\nOn: Write to Play & Write writes what you hear: layers that are silent in a "
                                  "cycle (Gaps) stay empty there, and a hit that plays only sometimes is written only where it "
                                  "plays (as rolled with the seed; with a new roll every time this is one possible take: Re-roll "
                                  "for another).\nOff: every hit of every cycle is written.");
        addAndMakeVisible (asHeardToggle);
        keepAccentsToggle.setToggleState (true, juce::dontSendNotification);
        keepAccentsToggle.setTooltip ("Keep accents while writing\nOnly for Write to Play & Write and Re-time selection: it does not change what you hear in this tab.\n"
                                      "On: the hits that are louder here (accents) become accented notes in the tab: a > next to the fret, "
                                      "louder when it plays and in the MIDI, and a > in the tab and sheet music files.\n"
                                      "Off: every note is written equally loud, with no accents. Re-timed notes keep the accents they have.\n"
                                      "It does nothing when no hit has an accent.");
        addAndMakeVisible (keepAccentsToggle);

        const juce::String patternTip ("Pattern\nThe selected layer's steps as text (click a layer's row or its lane to "
                                       "select it). Each number is a hit, - is a rest. Brackets split one step into even "
                                       "parts: 1 (2 3) 4 (5 6 7 8) = 4 steps, the 2nd played as 2 hits and the 4th as 4, "
                                       "in the same time. Brackets may hold brackets: 1 (2 (3 4)) 5. A ! after a number is an accent: 1! 2 3.\n"
                                       "With several bars, the first ( ) is bar 1, the next ( ) is bar 2. The bars stay: type one ( ) for each bar, or all their steps in a row.\n"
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
        addChildComponent (bars);
        addAndMakeVisible (lengthLine);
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
        memory.remember (asHeardToggle, "writeAsHeard");
        memory.remember (keepAccentsToggle, "writeAccents");
        memory.remember (fullToggle, "fullPeriod");
        inTimeToggle.setTooltip ("Add in time\nWrite a rhythm piece by piece at the Tempo, without changing the speed of what is there.\n"
                                 "On: Shift + left click a block in the step editor = a new block of 1 beat after it. Alt + left click divides that block (2, 3, 4... parts). "
                                 "Shift + right click = the block goes, with its time: 8 parts minus 5 = 3 fast hits, then the rhythm goes on or starts again. "
                                 "The layer gets longer or shorter; every other hit keeps its length. - / + in Steps adds or takes beats too, but a layer set to Cycle next to other layers stays as long as the cycle. + Layer always adds a Cycle layer.\n"
                                 "Off: Shift adds or removes steps that share the same time (more steps = faster), for polyrhythms like 4:3.\n"
                                 "Tip: tap the tempo of the recording first. Only this layer gets longer; other layers keep their length. A layer alone takes the Cycle with it.");
        inTimeToggle.onClick = [this] { tree.repaint(); };
        addAndMakeVisible (inTimeToggle);
        memory.remember (barToggle, "barView");
        memory.remember (inTimeToggle, "addInTime");
        memory.remember (bars.newBarSize(), "newBar");
        lanes.setView ((double) memory.data().getProperty ("lanesZoom", 1.0), (double) memory.data().getProperty ("lanesFrom", 0.0));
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
        cycle.updateText();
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
        // Several rhythms under the tab: which one this tab edits.
        {
            const auto& flags = proc.phrase.rhythms;
            const int open = proc.phrase.openRhythm;
            flagTextLong = flagTextShort = {};
            if (flags.size() > 1 && open < (int) flags.size())
            {
                flagTextShort = "Flag " + juce::String (open + 1) + " of " + juce::String (flags.size());
                flagTextLong = flagTextShort + " in Play & Write: "
                     + (flags[(size_t) open].name.empty() ? juce::String() : proc.rhythmFlagName (open) + ", ")
                     + "bar " + juce::String (proc.phrase.barNumber (proc.phrase.barAt (flags[(size_t) open].at + 1.0e-6)));
            }
        }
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
        clearBox();   // Ctrl + C copies this layer now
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
        lengthLine.repaint();
        selectedLayer = std::clamp (selectedLayer, 0, std::max (0, poly.numLayers - 1));
        patternLabel.setText (poly.numLayers > 0 ? "Layer " + juce::String (selectedLayer + 1) + " pattern" : juce::String ("No layers"),
                              juce::dontSendNotification);
        patternBox.setEnabled (poly.numLayers > 0);
        {
            const bool any = poly.numLayers > 0;
            const int count = any ? poly.layers[(size_t) selectedLayer].loops : 1;
            barToggle.setButtonText (count > 1 ? "Bar view (" + juce::String (count) + " bars)" : juce::String ("Bar view"));
            barToggle.setEnabled (any);
            bars.setVisible (any && barToggle.getToggleState());
            bars.refresh();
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

    std::vector<PolyrhythmPanel::RhythmChoice> PolyrhythmPanel::rhythmChoices() const
    {
        std::vector<RhythmChoice> list;
        auto files = snapshotFolder.findChildFiles (juce::File::findFiles, false, "*.glpoly");
        files.sort();
        for (const auto& f : files)
            if (const auto text = f.loadFileAsString().removeCharacters ("\r"); text.startsWith ("POLY"))
                list.push_back ({ f.getFileNameWithoutExtension(), polyToText (polyFromText (text.toStdString())), true });
        for (const auto& preset : polyPresets())
        {
            Polyrhythm p;
            polyApplyPreset (p, preset);
            p.bpm = poly.bpm;
            list.push_back ({ juce::String (preset.name), polyToText (p), false });
        }
        return list;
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
        setLoop (0.0, 0.0);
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

    void PolyrhythmPanel::showStepBeatMenu()
    {
        if (poly.numLayers <= 0) return;
        const int layer = std::clamp (selectedLayer, 0, poly.numLayers - 1);
        struct Choice { double beats; const char* name; };
        static const Choice choices[] { { 2.0, "a half note" }, { 1.0, "a beat" }, { 0.5, "an 8th" }, { 1.0 / 3.0, "an 8th triplet" }, { 0.25, "a 16th" } };
        const double now = polyBarBeats (poly, layer, 0) / polyLoopSteps (poly.layers[(size_t) layer]);
        juce::PopupMenu menu;
        menu.addSectionHeader ("It sounds the same. One step of layer " + juce::String (layer + 1) + " is:");
        for (int k = 0; k < (int) std::size (choices); ++k)
        {
            auto next = std::make_unique<Polyrhythm> (poly);
            const bool fits = polySetStepBeats (*next, layer, choices[k].beats);
            const double bpm = poly.bpm * choices[k].beats / now;
            menu.addItem (k + 1, juce::String (choices[k].name) + ":  " + juce::String (bpm, 1).replace (".0", "") + " BPM"
                                 + (fits ? ", cycle " + showBeats (next->cycleBeats) + " beats"
                                         : juce::String (" (out of range)")),
                          fits, std::abs (now - choices[k].beats) < 1.0e-9);
        }
        juce::Component::SafePointer<PolyrhythmPanel> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&stepBeatButton), [safe, layer] (int chosen)
        {
            if (safe == nullptr || chosen == 0) return;
            safe->setStepBeats (layer, choices[chosen - 1].beats);
        });
    }

    void PolyrhythmPanel::setStepBeats (int layer, double beats)
    {
        checkpoint();
        const double was = polyLayerBeats (poly, layer);
        if (! polySetStepBeats (poly, layer, beats)) return;
        const double longer = polyLayerBeats (poly, layer) / was;   // the part that repeats stays the same music
        const std::pair<double, double> before { proc.polyLoopStart.load(), proc.polyLoopEnd.load() }, after { before.first * longer, before.second * longer };
        const bool moves = hasLoop() && longer != 1.0;
        setLoop (after.first, after.second);
        changed (true);
        if (auto& steps = proc.work.undoSteps; moves && ! steps.empty())   // Undo brings the old one back
        {
            steps.back().loopMoved = true;
            steps.back().loopWas = before;
            steps.back().loopNow = after;
        }
        refresh();   // the Tempo and Cycle boxes
    }

    void PolyrhythmPanel::applyPattern()
    {
        if (poly.numLayers <= 0) return;   // no layer to type into
        std::string error;
        auto& l = poly.layers[(size_t) std::clamp (selectedLayer, 0, std::max (0, poly.numLayers - 1))];
        if (patternBox.getText().toStdString() == l.patternText()) return;
        checkpoint();
        if (polyTypePattern (l, patternBox.getText().toStdString(), &error))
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
            showNote ("Pattern not used. " + juce::String (error));
        }
        patternBox.repaint();
    }

    void PolyrhythmPanel::restoreUi()
    {
        memory.restoreAll();
        lanes.setView ((double) memory.data().getProperty ("lanesZoom", 1.0), (double) memory.data().getProperty ("lanesFrom", 0.0));
        refresh();
    }

    void PolyrhythmPanel::tapTempo()
    {
        // The average of the last (up to 8) taps, as a whole number of BPM; a 2 s pause starts again.
        if (poly.followTempo) return;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        if (taps.size() < 2) { showNote ("Tap tempo: keep tapping in time."); return; }
        const double each = (taps.back() - taps.front()) / (double) (taps.size() - 1);
        tempo.setValue (juce::jlimit (1.0, 300.0, std::round (60000.0 / std::max (1.0, each))), juce::sendNotificationSync);
        showNote ("Tempo " + juce::String (juce::roundToInt (poly.bpm)) + " BPM (from " + juce::String ((int) taps.size()) + " taps).");
    }

    void PolyrhythmPanel::enableTempoControls()
    {
        const bool own = ! poly.followTempo;
        tapButton.setEnabled (own);
        stepBeatButton.setEnabled (own);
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
        if ((hasSelection() || copiedPart.beats > 0.0) && k.getKeyCode() == juce::KeyPress::escapeKey) { clearBox(); copiedPart = {}; tree.repaint(); lanes.repaint(); return true; }
        if (hasSelection() && k.getKeyCode() == juce::KeyPress::deleteKey) { silenceSelection(); return true; }
        if (hasSelection() && k.getKeyCode() == juce::KeyPress::backspaceKey) { removeSelection(); return true; }
        if (k.getKeyCode() == juce::KeyPress::backspaceKey && ! tree.zoomed().empty())
        {
            // The step editor goes back one level (Whole cycle > Step 2 > Part 3 -> Step 2).
            auto up = tree.zoomed();
            up.pop_back();
            tree.zoomTo (up);
            return true;
        }
        const int key = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) k.getKeyCode());
        if (key == 't' && ! mods.isAnyModifierKeyDown()) { tapTempo(); return true; }
        if (key == 'b' && ! mods.isAnyModifierKeyDown()) return true;   // held for B + click: not a key for the DAW
        if (! mods.isCommandDown()) return false;
        if (key == 'd') { duplicateLayer (selectedLayer); return true; }
        if (key == 'c') { if (const auto text = copyText(); text.isNotEmpty()) juce::SystemClipboard::copyTextToClipboard (text); return true; }
        if (key == 'v') { pasteText (juce::SystemClipboard::getTextFromClipboard().replace ("\r\n", "\n").trim()); return true; }
        if (key == 'z' && ! mods.isShiftDown()) { undo(); return true; }
        if (key == 'y' || (key == 'z' && mods.isShiftDown())) { redo(); return true; }
        return false;
    }

    void PolyrhythmPanel::duplicateLayer (int index)
    {
        if (index < 0 || index >= poly.numLayers) return;
        const auto same = poly.layers[(size_t) index];
        insertLayer (index + 1, same);
    }

    void PolyrhythmPanel::insertLayer (int index, const PolyLayer& layer)
    {
        if (index < 0 || index > poly.numLayers || poly.numLayers >= kMaxPolyLayers) return;
        checkpoint();
        for (int i = poly.numLayers; i > index; --i)
            poly.layers[(size_t) i] = poly.layers[(size_t) i - 1];
        poly.layers[(size_t) index] = layer;
        ++poly.numLayers;
        for (int c = 0; c < kMaxPolyLayers; ++c)   // the copy gets a colour no other layer has
            if (std::none_of (poly.layers.begin(), poly.layers.begin() + poly.numLayers, [c] (const PolyLayer& l) { return l.colour == c; }))
            {
                poly.layers[(size_t) index].colour = c;
                break;
            }
        changed (true);
        selectLayer (index);
    }

    juce::String PolyrhythmPanel::copyText()
    {
        if (poly.numLayers <= 0) return {};
        if (tree.copiesSelection())
        {
            const double a = layerTime (tree.selectionFrom()), b = layerTime (tree.selectionTo());
            copiedPart = { b - a, { polyPartOf (poly, selectedLayer, a, b) } };
            showNote ("Copied. Point at a place here or in the lanes: Ctrl + V puts it in at the line.");
            return juce::String (polyPartToText (copiedPart));
        }
        if (hasBox())
        {
            copiedPart = {};
            copiedPart.beats = box.to - box.from;
            for (int i = box.first; i <= box.last; ++i)
                copiedPart.rows.push_back (polyPartOf (poly, i, windowStart (i) + box.from, windowStart (i) + box.to));
            showNote ("Copied. Point at a place in the lanes: Ctrl + V puts it in at the line.");
            return juce::String (polyPartToText (copiedPart));
        }
        if (double from = 0.0, to = 0.0; tree.blockSpan (from, to))
        {
            const double a = layerTime (from), b = layerTime (to);
            copiedPart = { b - a, { polyPartOf (poly, selectedLayer, a, b) } };
            showNote ("Copied this block. Ctrl + V puts it in at the line.");
            return juce::String (polyPartToText (copiedPart));
        }
        copiedPart = {};
        Polyrhythm one = poly;
        one.numLayers = 1;
        one.layers[0] = poly.layers[(size_t) selectedLayer];
        showNote ("Copied layer " + juce::String (selectedLayer + 1) + ". Ctrl + V adds it as a new layer.");
        return juce::String (polyToText (one));
    }

    void PolyrhythmPanel::pasteText (const juce::String& text)
    {
        if (text.length() > 100000) return;
        if (PolyPart part; polyPartFromText (text.toStdString(), part)) { pastePart (part); return; }
        const int place = std::min (poly.numLayers, selectedLayer + 1);
        const bool full = poly.numLayers >= kMaxPolyLayers;
        if (text.startsWith ("POLY ") && text.contains ("\nL "))   // without a layer in it, it is no copied layer
        {
            const auto from = polyFromText (text.toStdString());
            if (from.numLayers < 1) return;
            if (full) { showNote ("No room: there are " + juce::String (kMaxPolyLayers) + " layers already."); return; }
            insertLayer (place, from.layers[0]);
            showNote ("Pasted as layer " + juce::String (selectedLayer + 1) + ".");
            return;
        }
        std::vector<PolyNode> steps;
        const auto pattern = text.replaceCharacter ('\n', ' ').toStdString();   // copied over several lines
        // Only a pattern's own signs: plain words on the clipboard are no rhythm (the reader takes any word as a hit).
        if (text.isEmpty() || ! text.containsOnly ("0123456789xX-._()[]?!, \t\n") || ! parsePolyPattern (pattern, steps) || steps.empty())
        {
            showNote ("Nothing to paste: copy a block or a layer first (Ctrl + C).");
            return;
        }
        if (double from = 0.0, to = 0.0; tree.blockSpan (from, to))
        {
            pastePart (polyPartOfSteps (steps, (to - from) * polyLayerBeats (poly, selectedLayer)));   // as long as the block there
            return;
        }
        if (steps.size() == 1) { showNote ("Point at a block of the step editor, then press Ctrl + V."); return; }
        if (full) { showNote ("No room: there are " + juce::String (kMaxPolyLayers) + " layers already."); return; }
        auto layer = polyDefaultLayer (poly.numLayers, 1);
        if (! polySetPattern (layer, pattern)) { showNote ("That pattern has too many hits."); return; }
        insertLayer (place, layer);
        showNote ("Pasted the pattern as layer " + juce::String (selectedLayer + 1) + ".");
    }

    bool PolyrhythmPanel::changeInTime (const std::vector<int>& path, bool add)
    {
        if (! writesInTime() || path.empty() || poly.numLayers <= 0) return false;
        const int had = poly.layers[(size_t) selectedLayer].loops;
        const int bar = had > 1 ? path[0] : 0;
        const std::vector<int> inBar (path.begin() + (had > 1 ? 1 : 0), path.end());   // empty = the whole bar
        auto next = poly;
        if (! (add ? polyAddInTime (next, selectedLayer, bar, inBar.empty() ? kMaxPolyPulses : inBar[0], 1.0) : polyRemoveInTime (next, selectedLayer, bar, inBar)))
        {
            showNote (add ? "No room: this layer is full." : "Nothing taken away: a layer keeps at least one hit, 1/8 of a beat long.");
            return true;
        }
        const auto was = poly;
        // A beat comes after the step (or the bar); a block goes.
        const auto block = spanOf (add ? std::vector<int> (path.begin(), path.begin() + (long) std::min<size_t> (path.size(), had > 1 ? 2 : 1)) : path);
        checkpoint();
        poly = next;
        if (poly.layers[(size_t) selectedLayer].loops != had) tree.layerChanged();   // other blocks on top
        changed (true);
        keepLoop (was, selectedLayer, add ? block.second : block.first, add ? 0.0 : block.second - block.first);
        cycle.setValue (poly.cycleBeats, juce::dontSendNotification);
        cycle.updateText();
        showNote ((add ? "Added 1 beat. " : "Taken away with its time. ") + juce::String ("Layer ") + juce::String (selectedLayer + 1) + " lasts "
                  + showBeats (polyLayerBeats (poly, selectedLayer)) + " beats now.");
        return true;
    }

    void PolyrhythmPanel::barAtStep (const std::vector<int>& path, bool join)
    {
        if (path.empty() || poly.numLayers <= 0) return;
        const bool several = poly.layers[(size_t) selectedLayer].loops > 1;
        const int bar = several ? path[0] : 0;
        const size_t at = several ? 1 : 0;   // where the step is in the path; a part inside a step = its step
        const int step = path.size() > at ? path[at] : 0;
        if (join && bar == 0) showNote ("This is the first bar: there is none before it to join.");
        else if (join) bars.joinBar (bar);
        else if (step == 0) showNote ("A bar starts here already. B + right click = join it with the bar before it.");
        else bars.splitBar (bar, step);
    }

    void PolyrhythmPanel::accentStep (const std::vector<int>& path)
    {
        if (poly.numLayers <= 0) return;
        const int hit = polyHitOfPath (polyStepsOf (poly.layers[(size_t) selectedLayer]), path);
        auto next = poly;
        if (! polyToggleAccent (next, selectedLayer, hit)) return;
        checkpoint();
        poly = next;
        const auto& l = poly.layers[(size_t) selectedLayer];
        accentToggle.setToggleState (poly.accentFirst, juce::dontSendNotification);
        changed (true);
        showNote (! polyAccented (poly, l, hit) ? "Accent off."
                  : l.hitRest[(size_t) hit] ? "Accent on, but this note is silent: click it to make it sound."
                  : "Accent on. Ctrl + right click it again = no accent.");
    }

    void PolyrhythmPanel::pastePart (const PolyPart& part)
    {
        int layer = 0;
        double share = 0.0, at = 0.0;
        bool after = false;
        // In the step editor: the selected layer (more rows: the layers below it).
        const bool inTree = tree.pasteSpot (share);
        if (inTree) { layer = selectedLayer; after = share > 0.0; }
        else if (! lanes.pastePlace (layer, at, after)) { showNote ("Point at a block, or at a place in the lanes, then press Ctrl + V."); return; }
        const int count = std::min ((int) part.rows.size(), poly.numLayers - layer);
        std::vector<PolyPlace> places;
        for (int i = layer; i < layer + count; ++i) places.push_back ({ i, placeIn (i, inTree ? layerTime (share) : windowStart (i) + at, after) });
        // A layer on Cycle never gets longer: its notes share the cycle again. A layer with its own length gets longer by the part.
        auto next = poly;
        std::vector<std::pair<double, double>> put;   // where each row is now (beats from its layer's start)
        std::vector<PolyPlace> longer;
        PolyPart rest { part.beats, {} };
        bool fits = true;
        for (int i = 0; i < count && fits; ++i)
        {
            const auto& place = places[(size_t) i];
            put.push_back ({ place.at, place.at + part.beats });
            if (! polyInCycle (poly.layers[(size_t) place.layer])) { longer.push_back (place); rest.rows.push_back (part.rows[(size_t) i]); continue; }
            const double length = polyLayerBeats (poly, place.layer);
            std::pair<double, double> beside { after ? 0.0 : place.at, after ? place.at : length };   // the biggest block there
            bool behind = after;
            if (inTree)
            {
                const auto block = tree.pasteBeside (share);
                beside = { block.first * length, block.second * length };
                behind = std::abs (block.second - share) < 1.0e-9;
            }
            else if (after && hasBox() && std::abs (box.to - at) < 1.0e-9) beside.first = std::max (0.0, place.at - (box.to - box.from));
            fits = polyShareIn (next, place.layer, beside.first, beside.second, behind, part.rows[(size_t) i], put.back());
        }
        if (! fits || (! longer.empty() && ! polyInsertPart (next, longer, rest))) { showNote ("It does not fit there: too many notes in one place, or a hit would get too short."); return; }
        const auto was = poly;
        rhythmReplaced (next);
        if (! longer.empty()) keepLoop (was, longer[0].layer, longer[0].at, 0.0);
        // The new part is selected: the same keys again put one more after it.
        if (inTree)
        {
            const double length = polyLayerBeats (poly, selectedLayer);
            tree.selectPasted (put[0].first / length, put[0].second / length);
        }
        else
        {
            bool together = true;
            double from = 0.0;
            const double long0 = put[0].second - put[0].first;
            for (int i = layer; i < layer + count; ++i)
            {
                const auto& row = put[(size_t) (i - layer)];
                const double length = polyLayerBeats (poly, i), start = poly.layers[(size_t) i].offset + row.first - windowStart (i);
                const double shown = start + std::ceil (-start / length - 1.0e-7) * length;   // its first time in the part shown
                if (i == layer) from = std::max (0.0, shown);
                together = together && std::abs (shown - from) < 1.0e-6 && std::abs (row.second - row.first - long0) < 1.0e-6;
            }
            if (together && from + long0 <= windowLength() + 1.0e-6) box = { layer, layer + count - 1, from, from + long0 };
            lanes.rememberPaste();
        }
        lanes.repaint();
        const juce::String missing (count < (int) part.rows.size() ? "There are not enough layers below for all of it. " : "");
        if (longer.empty()) showNote ("Put in. " + missing + "The notes share the same time again: the cycle is as long as before. Ctrl + Z takes it back.");
        else showNote ("Put in " + showBeats (part.beats) + (part.beats > 1.0 + 1.0e-9 ? " beats. " : " beat. ")
                  + (missing.isNotEmpty() ? missing
                     : count == 1 ? "Layer " + juce::String (layer + 1) + " lasts " + showBeats (polyLayerBeats (poly, layer)) + " beats now. " : juce::String ("What came after it moved on. "))
                  + "Ctrl + Z takes it back.");
    }

    double PolyrhythmPanel::layerTime (double share) const
    {
        return poly.layers[(size_t) selectedLayer].offset + share * polyLayerBeats (poly, selectedLayer);
    }

    void PolyrhythmPanel::keepLoop (const Polyrhythm& was, int layer, double at, double removed)
    {
        if (! hasLoop() || layer < 0 || layer >= was.numLayers || layer >= poly.numLayers) return;
        const double length = polyLayerBeats (was, layer), added = polyLayerBeats (poly, layer) - length + removed;
        for (int i = 0; i < was.numLayers; ++i)
            if (i != layer && polyAudible (was, i) && polyLayerBeats (was, i) > length + 1.0e-9) return;
        const std::pair<double, double> before { proc.polyLoopStart.load(), proc.polyLoopEnd.load() };
        auto after = polyLoopAfter (before.first, before.second, was.layers[(size_t) layer].offset, length, at, removed, added);
        if (std::abs (after.first - before.first) < 1.0e-9 && std::abs (after.second - before.second) < 1.0e-9) return;
        if (after.second < after.first + GuitarLabProcessor::kMinPolyLoop) after = { 0.0, 0.0 };   // all of it went
        proc.setPolyLoop (after.first, after.second, true);
        if (auto& steps = proc.work.undoSteps; ! steps.empty())   // Undo moves it back
        {
            steps.back().loopMoved = true;
            steps.back().loopWas = before;
            steps.back().loopNow = after;
        }
        lanes.repaint();
        polygon.repaint();
    }

    bool PolyrhythmPanel::blockUnderMouse (double& from, double& to) const
    {
        const int bar = bars.isVisible() && poly.numLayers > 0 ? bars.barUnderMouse() : -1;
        if (bar < 0) return tree.blockSpan (from, to);
        const auto& l = poly.layers[(size_t) selectedLayer];
        from = polyLoopStart (l, bar);
        to = from + polyLoopShare (l, bar);
        return true;
    }

    std::pair<double, double> PolyrhythmPanel::spanOf (const std::vector<int>& path) const
    {
        const auto& l = poly.layers[(size_t) selectedLayer];
        const auto steps = polyStepsOf (l);
        const bool several = l.loops > 1 && (int) steps.size() == l.loops;
        const auto* list = &steps;
        double from = 0.0, length = polyLayerBeats (poly, selectedLayer);
        for (int index : path)
        {
            if (index < 0 || index >= (int) list->size()) break;
            const bool bar = several && list == &steps;
            from += length * (bar ? polyLoopStart (l, index) : (double) index / (double) list->size());
            length *= bar ? polyLoopShare (l, index) : 1.0 / (double) list->size();
            list = &(*list)[(size_t) index].parts;
        }
        return { from, from + length };
    }

    double PolyrhythmPanel::placeIn (int layer, double time, bool after) const
    {
        const double length = polyLayerBeats (poly, layer), at = time - poly.layers[(size_t) layer].offset;
        const double place = at - std::floor (at / length) * length;
        return place < 1.0e-7 || place > length - 1.0e-7 ? (after ? length : 0.0) : place;   // where the layer comes round
    }

    void PolyrhythmPanel::rhythmReplaced (const Polyrhythm& next)
    {
        checkpoint();
        poly = next;
        tree.layerChanged();   // other blocks on top
        box = {};
        changed (true);
        cycle.setValue (poly.cycleBeats, juce::dontSendNotification);
        cycle.updateText();
        lanes.repaint();
    }

    void PolyrhythmPanel::removeSelection()
    {
        std::vector<PolyPlace> places;
        double beats = box.to - box.from;
        if (tree.hasSelection())
        {
            const double from = layerTime (tree.selectionFrom());
            beats = layerTime (tree.selectionTo()) - from;
            places.push_back ({ selectedLayer, placeIn (selectedLayer, from, false) });
        }
        else for (int i = box.first; i <= box.last; ++i) places.push_back ({ i, placeIn (i, windowStart (i) + box.from, false) });
        auto next = poly;
        std::vector<PolyPlace> shorter;   // on Cycle the other notes share its time; a layer with its own length gets shorter
        bool ok = true, found = false;
        for (const auto& place : places)
        {
            if (! polyInCycle (poly.layers[(size_t) place.layer])) { shorter.push_back (place); continue; }
            const double length = polyLayerBeats (poly, place.layer);
            ok = ok && beats < length - 1.0e-7;
            found = polyShareOut (next, place.layer, place.at, place.at + beats) || found;
        }
        if (! ok || (! found && shorter.empty()) || (! shorter.empty() && ! polyRemovePart (next, shorter, beats))) { showNote ("Not taken out: too little would be left of a layer. Delete makes it silent; X removes a whole layer."); return; }
        const auto was = poly;
        rhythmReplaced (next);
        if (shorter.empty()) { showNote ("Took it out. The other notes share its time: the cycle is as long as before. Ctrl + Z brings it back."); return; }
        if (const auto& first = shorter[0]; first.at + beats <= polyLayerBeats (was, first.layer) + 1.0e-6) keepLoop (was, first.layer, first.at, beats);
        showNote ("Took out " + showBeats (beats) + (beats > 1.0 + 1.0e-9 ? " beats. " : " beat. ")
                  + (places.size() == 1 ? "Layer " + juce::String (places[0].layer + 1) + " lasts " + showBeats (polyLayerBeats (poly, places[0].layer)) + " beats now. " : juce::String ("What came after moved up. "))
                  + "Ctrl + Z brings it back.");
    }

    void PolyrhythmPanel::silenceSelection()
    {
        checkpoint();
        if (tree.hasSelection()) polySilencePart (poly, selectedLayer, layerTime (tree.selectionFrom()), layerTime (tree.selectionTo()));
        else for (int i = box.first; i <= box.last; ++i) polySilencePart (poly, i, windowStart (i) + box.from, windowStart (i) + box.to);
        changed();
        lanes.repaint();
        showNote ("Silent. Ctrl + Z takes it back.");
    }

    void PolyrhythmPanel::showNote (const juce::String& text)
    {
        clipNote = text;
        tree.repaint();
        juce::Component::SafePointer<PolyrhythmPanel> safe (this);
        juce::Timer::callAfterDelay (3000, [safe, text]
        {
            if (safe == nullptr || safe->clipNote != text) return;
            safe->clipNote.clear();
            safe->tree.repaint();
        });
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
        if (writesInTime() && poly.numLayers == 1) poly.cycleBeats = 1.0;   // the first one: one beat to start with. A new layer is always in the cycle.
        changed (true);
        selectLayer (poly.numLayers - 1);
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
            rows[i]->setBounds (12, rowsTop + LanesView::kRuler + juce::roundToInt (rowSlot (i) * (float) LanesView::kTableRow),
                                LayerRow::kWidth, LanesView::kTableRow);
        lanes.repaint();
    }

    void PolyrhythmPanel::dragLayer (int layer, int screenY)
    {
        const float y = (float) getLocalPoint (nullptr, juce::Point<int> (0, screenY)).y - (float) (rowsTop + LanesView::kRuler);
        if (draggingLayer != layer)
        {
            draggingLayer = layer;
            grabOffset = y - rowSlot (layer) * (float) LanesView::kTableRow;   // keep the spot of the row that was grabbed
        }
        // The dragged row follows the mouse (a little past the ends at most); the others make room.
        dragSlot = juce::jlimit (-0.4f, (float) poly.numLayers - 0.6f, (y - grabOffset) / (float) LanesView::kTableRow);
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
        if (proc.polyWithPlay.load()) proc.setInternalPlaying (false);   // it runs with Play & Write's Play: stop that
        else                          proc.setPolyPlaying (! proc.isPolyPlaying());
        frame();
    }

    bool PolyrhythmPanel::running() const
    {
        return proc.isPolyPlaying() || proc.polyWithPlay.load();   // on its own, or under the tab (the Rhythm switch there)
    }

    void PolyrhythmPanel::frame()
    {
        const bool playing = running();
        if (playing || playing != wasPlaying)
        {
            polygon.repaint();
            lanes.repaint();
            bars.repaint();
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
        const int lanesHeight = LanesView::heightFor (poly, LanesView::kTableRow) - (lanesUnderTable() ? LanesView::kBar : 0);
        // Full period: the lanes get the whole width, under the layer table (the rows keep their place).
        const int wide = lanesUnderTable() ? 10 + LanesView::heightFor (poly, LanesView::kRow) : 0;
        const int strip = bars.isVisible() ? BarsView::kHeight + 8 : 0;
        return top + 30 + lanesHeight + 6 + 26 + wide + 28 + 12 + strip + tree.heightFor() + 14;
    }

    void PolyrhythmPanel::resized()
    {
        const int width = getWidth();
        playButton.setBounds (12, 23, 40, 40);   // round, as tall as in Play & Write, beside both rows
        const auto controls = getLocalBounds().reduced (12, 0).withTrimmedLeft (52);
        auto row = controls.withY (10).withHeight (30);
        auto place = [&row] (juce::Component& c, int w) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (8); };
        place (tempoLabel, 48);
        place (tempo, 140);
        place (tapButton, 48);
        place (cycleLabel, 44);
        place (cycle, 128);
        place (stepBeatButton, 92);
        place (presetBox, juce::jlimit (112, 150, controls.getRight() - row.getX() - (146 + 124 + 2 * 8)));
        presetName.setBounds (presetBox.getBounds());   // over the preset box while a name is typed
        place (accentToggle, 146);
        place (followToggle, 124);

        row = controls.withY (46).withHeight (30);
        place (rampToggle, 92);
        place (rampToLabel, 22);
        place (rampTo, 134);
        place (rampStepBox, 92);
        place (rampEveryBox, 128);
        place (gapLabel, 40);
        place (gapBox, 174);
        place (volumeLabel, 54);
        place (volume, 110);
        flagLabel.setBounds (row.withTrimmedLeft (4));
        flagLabel.setText (row.getWidth() > 290 ? flagTextLong : flagTextShort, juce::dontSendNotification);
        flagLabel.setVisible (flagTextLong.isNotEmpty());

        const int size = juce::jlimit (300, 440, (int) ((width - 24) * 0.38));
        polygon.setBounds (12, 86, size, size);
        const int learnWidth = width - size - 40;
        learn.setBounds (12 + size + 16, 86, learnWidth, learn.heightFor (learnWidth));

        const int header = 86 + std::max (size, learn.getHeight()) + 12;
        headerArea = { 12, header, LayerRow::kWidth, 30 };
        const int lanesX = 12 + LayerRow::kWidth + 8;
        writeButton.setBounds (width - 12 - 176, header, 176, 26);
        writeCyclesBox.setBounds (writeButton.getX() - 8 - 110, header, 110, 26);
        asHeardToggle.setBounds (writeCyclesBox.getX() - 8 - 92, header, 92, 26);
        midiBox.setBounds (asHeardToggle.getX() - 12 - 190, header, 190, 26);
        undoButton.setBounds (12 + 64, header, 54, 26);
        redoButton.setBounds (undoButton.getRight() + 4, header, 54, 26);
        patternLabel.setBounds (redoButton.getRight() + 8, header, 120, 26);
        fullToggle.setBounds (midiBox.getX() - 12 - 110, header, 110, 26);
        patternBox.setBounds (patternLabel.getRight() + 6, header, std::max (120, fullToggle.getX() - 12 - patternLabel.getRight() - 6), 26);
        rowsTop = header + 30;
        const int tableBottom = rowsTop + LanesView::heightFor (poly, LanesView::kTableRow) - (lanesUnderTable() ? LanesView::kBar : 0);
        addButton.setBounds (12, tableBottom + 6, 96, 26);   // under the layer rows
        diceBox.setBounds (addButton.getRight() + 16, tableBottom + 6, 200, 26);
        rerollButton.setBounds (diceBox.getRight() + 6, tableBottom + 6, 76, 26);
        barToggle.setBounds (rerollButton.getRight() + 10, tableBottom + 6, 146, 26);
        retimeButton.setBounds (width - 12 - 134, tableBottom + 6, 134, 26);   // the bridge to Play & Write, at the right
        fromNotesButton.setBounds (retimeButton.getX() - 6 - 160, tableBottom + 6, 160, 26);
        keepAccentsToggle.setBounds (fromNotesButton.getX() - 8 - 200, tableBottom + 6, 200, 26);
        int below = addButton.getBottom();
        if (fullToggle.getToggleState())
        {
            // Full period: the lanes get the whole width, under the layer table.
            lanes.setBounds (12, below + 10, width - 24, LanesView::heightFor (poly, LanesView::kRow));
            below = lanes.getBottom();
        }
        else
            lanes.setBounds (lanesX, rowsTop, width - 12 - lanesX, tableBottom - rowsTop);
        placeRows();
        lengthLine.setBounds (12, below + 10, width - 24, 22);
        below += 28;
        if (bars.isVisible())
        {
            bars.setBounds (12, below + 12, width - 24, BarsView::kHeight);   // right above the step editor: its blocks are in line
            below = bars.getBottom() - 4;
        }
        tree.setBounds (12, below + 12, width - 24, tree.heightFor());
        inTimeToggle.setBounds (tree.getRight() - 122, tree.getY(), 122, 26);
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
