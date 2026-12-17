#pragma once

#include "PluginProcessor.h"
#include "UI/Theme.h"
#include "UI/UiMemory.h"

namespace gl
{
    class PolyrhythmPanel;

    // Stacked polygons: one ring per layer, its hits as the corners, a dot running along each polygon, and a hand
    // going round once a cycle. Corners light up when they sound. A click starts or stops Play.
    class PolygonView : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit PolygonView (PolyrhythmPanel& o) : owner (o) {}
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        juce::String getTooltip() override;
    private:
        PolyrhythmPanel& owner;
    };

    // Lanes: one row per layer (next to its controls), the cycle from left to right, a cell per step and a dot per hit.
    // Gold lines show where layers meet; a bracket with a number marks a split step. Click a dot = silent / sound again;
    // drag a dot up or down = split its step into more or fewer even parts (Shift = split only that part).
    class LanesView : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit LanesView (PolyrhythmPanel& o) : owner (o) {}
        static constexpr int kRuler = 24, kRow = 34;
        // A layer's row: where it is (from the top of the lanes) and where its dots are.
        struct Row { int top = 0, height = kRow; float dotY = 18.0f; };
        static std::vector<Row> layoutRows (const Polyrhythm& p, int width);   // for a lanes width
        static int heightFor (const Polyrhythm& p, int width);
        static float xAt (double phase, int width) { return 12.0f + (float) phase * ((float) width - 24.0f); }
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        juce::String getTooltip() override;
    private:
        std::pair<int, int> hitAt (juce::Point<int> p) const;   // layer, hit; -1 = none
        std::vector<Row> shownRows() const;   // where the rows are now (they slide while a layer is dragged)
        float xOf (double phase) const;
        PolyrhythmPanel& owner;
        // A press on a hit: a click (no drag) makes it silent; a drag up / down splits its step.
        int dragLayer = -1, dragHit = -1, dragStartY = 0, dragBase = 1, dragParts = 1;
        bool dragging = false, dragOwn = false;
        PolyLayer before;                    // the layer when the drag started (each move starts from it)
    };

    // The step editor: the selected layer's steps as blocks over time, groups above their parts (one row per level),
    // using the whole width. Click a group to zoom into it (it fills the width; the path on top zooms out again), so
    // groups inside groups never get small. Hover a block: + splits it (a group: one more part), - removes it (its
    // neighbours fill its time). Click a hit: silent / sound.
    class RhythmTreeView : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit RhythmTreeView (PolyrhythmPanel& o) : owner (o) {}
        int  heightFor() const;
        void layerChanged() { zoom.clear(); repaint(); }   // another layer: back to its whole cycle
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        juce::String getTooltip() override;

        // A block is found by its path: the step, then the part in each group below it.
        using Path = std::vector<int>;
        void split (const Path& path);     // a hit becomes 2 parts; a group gets one more part
        void remove (const Path& path);    // the block goes; its group's other parts share its time
        void zoomTo (const Path& path);    // a group fills the width (empty = the whole cycle)
        const Path& zoomed() const { return zoom; }

    private:
        struct Block
        {
            juce::Rectangle<float> area;
            Path path;
            bool group = false, rest = false;
            int parts = 0, hit = -1, level = 0;   // hit: the layer's hit number (a hit, not a group)
        };
        std::vector<Block> layoutBlocks() const;               // the zoomed node's parts and everything below them
        std::vector<std::pair<juce::Rectangle<float>, Path>> crumbs() const;   // the path on top, each part clickable
        juce::Rectangle<float> plusOf (const Block& b) const;
        juce::Rectangle<float> minusOf (const Block& b) const;
        int  blockAt (juce::Point<float> p) const;
        bool validZoom();                                      // the zoomed group still there? (else back out)
        void edit (const std::function<bool (std::vector<PolyNode>&)>& change);
        static constexpr float kTop = 30.0f, kLevel = 38.0f, kBlock = 32.0f;
        PolyrhythmPanel& owner;
        Path zoom;
    };

    // The Learn box: what it is, where the layers meet, how to count it (with a counting grid), exercises.
    class LearnView : public juce::Component
    {
    public:
        explicit LearnView (PolyrhythmPanel& o) : owner (o) {}
        void update();
        int heightFor (int width) const;
        void paint (juce::Graphics&) override;
    private:
        juce::TextLayout layoutFor (const juce::String& heading, const juce::String& body, float width) const;
        int gridHeight() const;
        PolyrhythmPanel& owner;
        PolyLesson lesson;
        int grid = 0;
    };

    // The controls of one layer: hits, offset, sound, note, volume, mute, solo, remove.
    class LayerRow : public juce::Component, public juce::TooltipClient
    {
    public:
        LayerRow (PolyrhythmPanel& o, int index);
        void refresh();   // from proc.polyrhythm
        void resized() override;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;   // a click on the row selects the layer (its pattern shows)
        // Dragging the number chip up or down moves the layer to another place (a gold line shows where).
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        juce::String getTooltip() override;
        static constexpr int kWidth = 738;   // the lanes start after it
    private:
        void changed();
        juce::Rectangle<float> chipArea() const;
        PolyrhythmPanel& owner;
        int index;
        bool movingLayer = false;
        // Offset: dragging snaps to 1/48 beat (8ths, 16ths, triplets...); a typed value is kept exactly ("1/5" too).
        struct OffsetSlider : juce::Slider
        {
            double snapValue (double v, DragMode mode) override { return mode == notDragging ? v : std::round (v * 48.0) / 48.0; }
        };
        juce::Slider pulses, note, volume;
        OffsetSlider offset;
        juce::ComboBox sound, length;
        juce::TextButton mute { "M" }, solo { "S" }, remove { "X" };
    };

    class PolyrhythmPanel : public juce::Component
    {
    public:
        explicit PolyrhythmPanel (GuitarLabProcessor& p);
        ~PolyrhythmPanel() override;

        void refresh();     // after a project was loaded: every control from proc.polyrhythm
        void restoreUi();   // after a project was loaded: the remembered controls come back
        int  heightFor (int width) const;

        std::function<void()> onHeightChanged;
        std::function<void (int cycles)> onWrite;   // "Write to Play & Write"

        void resized() override;
        void paint (juce::Graphics&) override;
        void visibilityChanged() override;

        // Used by the views and rows.
        GuitarLabProcessor& proc;
        Polyrhythm& poly = proc.polyrhythm;
        static juce::Colour layerColour (int colour);        // one of the 16 layer colours
        juce::Colour colourOf (int layer) const;              // a layer's own colour (it moves with the layer)

        // Moving a layer by its chip: it follows the mouse, the others slide out of its way, and on release it eases
        // into its place. A row's place is a "slot" (0 = the top row; between two numbers while sliding).
        float rowSlot (int layer) const;
        void  dragLayer (int layer, int screenY);   // the mouse moved while a chip is held
        void  dropLayer();                          // the chip was let go
        bool  layerDragging() const { return draggingLayer >= 0; }
        int   draggedLayer() const { return draggingLayer; }
        bool  sliding() const;                      // rows still easing to their places
        double position() const;          // beats since Play (smooth, between audio blocks); -1 = stopped
        double beatMs() const;            // how long a beat lasts now (ms)
        double windowStart() const;       // where the cycle shown in the lanes starts (the one playing; beats)
        // How long ago (ms) this hit last sounded; a large number when it has not (stopped, rest, a silent cycle).
        double msSinceHit (int layer, int step, double pos) const;
        void changed (bool layersChanged = false);   // a setting changed: tell the audio thread, redraw, new Learn text
        void togglePlay();
        void removeLayer (int index);
        void moveLayer (int from, int to);            // to another place (the others move up or down to make room)
        void selectLayer (int index);                // its pattern shows in the Pattern box
        int  selectedLayer = 0;
        void checkpoint();   // the next change starts a new Undo step (a click, a preset...)
        void undo();
        void redo();
        bool keyPressed (const juce::KeyPress&) override;   // Ctrl + Z, Ctrl + Y (Ctrl + Shift + Z)

    private:
        void frame();
        void rebuildRows();
        void addLayer();
        void enableTempoControls();   // Follow tempo: the own tempo and Speed up are not used
        void showPattern();           // the selected layer's pattern into the Pattern box (unless it is being typed in)
        void applyPattern();          // the typed pattern into the selected layer

        juce::TextButton playButton { "Play" }, addButton { "+ Layer" }, writeButton { "Write to Play & Write" },
                         undoButton { "Undo" }, redoButton { "Redo" };
        void restoreState (const std::string& text);   // Undo / Redo: the tab as it was
        juce::Slider tempo, cycle, volume, rampTo;
        juce::Label tempoLabel, cycleLabel, volumeLabel, rampToLabel, gapLabel, patternLabel;
        juce::TextEditor patternBox;
        juce::ComboBox presetBox, rampStepBox, rampEveryBox, gapBox, writeCyclesBox, midiBox;
        juce::ToggleButton accentToggle { "Accent hit 1" }, rampToggle { "Speed up" }, followToggle { "Follow tempo" };

        PolygonView polygon { *this };
        LanesView lanes { *this };
        LearnView learn { *this };
        RhythmTreeView tree { *this };
        juce::OwnedArray<LayerRow> rows;
        juce::Rectangle<int> headerArea;
        // Sliding rows: each eases from `from` to `to` (slots) starting at `start` (ms).
        struct Slide { float from = 0.0f, to = 0.0f; double start = 0.0; };
        std::vector<Slide> slides;
        int   draggingLayer = -1;
        float dragSlot = 0.0f, grabOffset = 0.0f;   // the dragged row's slot; where on its row it was grabbed (px)
        void  slideTo (int layer, float slot);
        void  placeRows();                           // the rows' bounds from their slots
        static constexpr double kSlideMs = 200.0;
        bool wasPlaying = false;
        juce::VBlankAttachment vblank;
        UiMemory memory { proc.uiState, "Polyrhythm" }; // last member: see UiMemory
    };
}
