#pragma once

#include "Theory/ChordSuggest.h"
#include "Theory/Tonnetz.h"
#include "UI/Theme.h"

namespace gl
{
    // The Tonnetz as a picture: every major chord is a triangle pointing up, every minor chord one pointing down, and
    // two triangles that touch share two notes. The progression is drawn as a numbered path, the chord ideas are lit.
    class TonnetzView : public juce::Component,
                        public juce::TooltipClient
    {
    public:
        std::vector<Chord> path;    // the progression (chords that are no major or minor triad are left out)
        std::vector<Chord> ideas;   // Recommend's ideas
        Key key;
        double spice = 0.25;        // 0..1, the Spice slider: lights up the smooth, surprising or wild triangles
        std::function<void (const Chord&)> onClick, onDoubleClick;
        bool dragToAdd = false;     // the Reharm Lab: a click hears a triangle, a drag puts it into the progression (the panel does both)
        std::optional<Chord> chordUnder (juce::Point<float> p) const { const auto c = cellAt (p); return c ? std::optional<Chord> (tonnetzChordAt (*c)) : std::nullopt; }

        void paint (juce::Graphics&) override;
        void resized() override { layout(); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        juce::String getTooltip() override;

    private:
        static constexpr int kTitle = 18, kLegend = 18;
        int fMin = -6, fMax = 8, tMin = -1, tMax = 2;   // the grid points shown
        float unit = 60.0f;                              // the side of a triangle in pixels
        juce::Point<float> origin;                       // where grid point (fMin, tMin) is drawn

        void layout();
        juce::Point<float> pointAt (int fifths, int thirds) const;
        juce::Path triangle (const TonnetzCell& cell) const;
        juce::Point<float> centre (const TonnetzCell& cell) const;
        std::vector<TonnetzCell> allCells() const;
        std::optional<TonnetzCell> cellAt (juce::Point<float> p) const;
        // A chord drawn on the grid: its notes (as close together as they go), the triangles they fill, the triangle
        // of its major or minor triad (if it has one), and where its name / path step goes.
        struct Placed
        {
            Chord chord;
            std::vector<TonnetzPoint> points;
            std::vector<TonnetzCell> cells;
            std::optional<TonnetzCell> triadCell;
            juce::Point<float> at;
            int index = 0;   // its place in the path
        };
        std::optional<Placed> place (const Chord& chord, juce::Point<float> near) const;
        // Each path chord nearest the chord before, so the path is one line over the grid.
        std::vector<Placed> placedPath() const;
        // The triangle of this chord nearest a point (nothing when the chord is not on the grid).
        std::optional<TonnetzCell> nearestCell (const Chord& chord, juce::Point<float> to) const;
        // The triangle across a side that holds this chord (one P, L or R step), if there is one.
        std::optional<TonnetzCell> neighbourWith (const TonnetzCell& cell, const Chord& chord) const;
        // A cycle drawn from a triangle: P, other, P, other... both ways round, as far as the grid goes.
        juce::Path cycleLine (const TonnetzCell& from, char other) const;
        void paintLegend (juce::Graphics&, juce::Rectangle<int>) const;

        std::optional<TonnetzCell> hovered;
    };
}
