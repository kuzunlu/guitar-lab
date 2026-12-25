#pragma once

#include "PluginProcessor.h"
#include "Midi/PolyPart.h"
#include "UI/RhythmTreeView.h"
#include "UI/StillPicture.h"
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
        StillPicture back, front;            // under and over the hand's trail
        std::vector<PolyLineUp> ups;         // of the cycle that starts at upsAt
        double upsAt = 0.0;
        int upsRhythm = 0, upsPlaces = 0;    // the rhythm they belong to (Worked::version); +1 when they moved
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
        void mouseExit (const juce::MouseEvent&) override { mouseAt = { -1.0f, -1.0f }; repaint(); }
        juce::String getTooltip() override;
        // Where a paste goes: the layer under the mouse and the nearest start of a hit or rest there (beats into the part
        // shown); inside the box: the box's start. False = the mouse is not on a layer.
        bool pastePlace (int& layer, double& at) const;
    private:
        // The box: a drag sideways (from an empty place: any way) over layers and time. It snaps to the hits and rests of the
        // layers inside it.
        int  rowAt (float y) const;                            // the nearest layer, -1 = there is none
        std::vector<double> unitsOf (int first, int last) const;   // where their hits and rests start (beats into the part shown), and its end
        double beatAt (float x) const;
        bool boxing = false;
        juce::Point<float> pressAt, mouseAt { -1.0f, -1.0f };
        std::pair<int, int> hitAt (juce::Point<int> p) const;   // layer, hit; -1 = none
        std::vector<Row> shownRows() const;   // where the rows are now (they slide while a layer is dragged)
        float xOf (double phase) const;
        PolyrhythmPanel& owner;
        // A press on a hit: a click (no drag) makes it silent; a drag up / down splits its step.
        // A drag in the ruler (the beat numbers) marks the part that Loop part repeats; a click there ends it.
        double loopAnchor = -1.0;            // where the drag started (beats), -1 = no such drag
        bool loopMoved = false;
        double snapped (float x, bool freely) const;   // the nearest beat, or hit or rest of a layer you hear (beats since Play); freely = right there
        int dragLayer = -1, dragHit = -1, dragStartY = 0, dragBase = 1, dragParts = 1;
        bool dragging = false, dragOwn = false;
        StillPicture still;
        std::vector<PolyLineUp> ups;         // of the part shown (upsFrom, upsLength)
        double upsFrom = 0.0, upsLength = 0.0;
        int upsRhythm = 0;
        PolyLayer before;                    // the layer when the drag started (each move starts from it)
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

    // The selected layer's bars, one block each, as wide as it is long (only there when the layer has more than one bar).
    // On top: what they change. - / + on a block: one step shorter / longer; a click: its time signature and more.
    class BarsView : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit BarsView (PolyrhythmPanel& o);
        static constexpr int kHeight = 78;
        void refresh();
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        juce::String getTooltip() override;
        void setBar (int bar, double beats);
        void stepBar (int bar, int steps);        // Alt + click: this many steps longer (negative: shorter)
        void addBar (int after);
        void addTime (int after, double beats);   // a silent piece after this bar; the hits keep their times
        void removeBar (int bar);
        void keepOnly (int bar);                  // the other bars go away
        juce::String effectText() const;          // "Only layer 1 changes..."
    private:
        juce::Rectangle<float> blockArea (int bar) const;
        int  barAt (juce::Point<float> p) const;
        void showMenu (int bar);
        PolyrhythmPanel& owner;
        juce::TextButton addButton { "+ Bar" }, sameButton { "Same hits in every bar" };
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
        static constexpr int kWidth = 854;   // the lanes start after it
    private:
        void changed();
        juce::Rectangle<float> chipArea() const;
        PolyrhythmPanel& owner;
        int index;
        bool movingLayer = false;
        // Offset: a knob. Drag up / right = later; it snaps to 1/48 beat (8ths, 16ths, triplets...). Hold Shift: 8 times
        // slower, snapping to 1/192 beat. A typed value is kept exactly ("1/5" too).
        struct OffsetSlider : juce::Slider
        {
            void mouseDown (const juce::MouseEvent& e) override { last = e.position; exact = getValue(); }
            void mouseDrag (const juce::MouseEvent& e) override
            {
                const float moved = (e.position.x - last.x) - (e.position.y - last.y);
                last = e.position;
                const bool fine = e.mods.isShiftDown();
                exact = juce::jlimit (getMinimum(), getMaximum(), exact + moved * (getMaximum() - getMinimum()) / (fine ? 2000.0 : 250.0));
                const double grid = fine ? 192.0 : 48.0;
                setValue (std::round (exact * grid) / grid, juce::sendNotificationSync);
            }
            void mouseUp (const juce::MouseEvent&) override {}
            void paint (juce::Graphics& g) override
            {
                // A round knob: the arc from 0 (top) to the value, a pointer; the text box is beside it.
                const auto area = getLocalBounds().toFloat().withTrimmedRight ((float) getTextBoxWidth() + 2.0f);
                const float d = std::min (area.getWidth(), area.getHeight()) - 2.0f;
                const auto knob = juce::Rectangle<float> (d, d).withCentre (area.getCentre());
                const float range = (float) std::max (1.0e-9, std::max (std::abs (getMinimum()), std::abs (getMaximum())));
                const float angle = juce::jlimit (-1.0f, 1.0f, (float) getValue() / range) * juce::MathConstants<float>::pi * 0.8f;
                g.setColour (theme::panelLight);
                g.fillEllipse (knob);
                g.setColour (theme::outline);
                g.drawEllipse (knob.reduced (0.5f), 1.0f);
                if (std::abs (angle) > 0.001f)
                {
                    juce::Path arc;
                    arc.addCentredArc (knob.getCentreX(), knob.getCentreY(), d / 2.0f - 1.5f, d / 2.0f - 1.5f, 0.0f,
                                       std::min (0.0f, angle), std::max (0.0f, angle), true);
                    g.setColour (theme::accent);
                    g.strokePath (arc, juce::PathStrokeType (2.5f));
                }
                const auto tip = knob.getCentre() + juce::Point<float> (std::sin (angle), -std::cos (angle)) * (d / 2.0f - 4.0f);
                g.setColour (theme::text);
                g.drawLine (juce::Line<float> (knob.getCentre(), tip), 2.0f);
            }
            juce::Point<float> last;
            double exact = 0.0;
        };
        juce::Slider pulses, note, volume;
        OffsetSlider offset;
        juce::ComboBox sound;
        juce::ComboBox target;     // To tab: 1 = Chords, s + 2 = string s, 100 = not used (Re-time selection)
        juce::Slider countBox;     // Length: how many of the unit (drag up / down, or click and type)
        juce::ComboBox unitBox;    // Length: Cycle, or the unit (1 = Cycle, k + 2 = kLengthUnits[k])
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
        std::function<void (int cycles, bool asHeard, bool accents)> onWrite;   // "Write to Play & Write" (asHeard: Gaps and chance hits as they sound)
        std::function<void (int cycles, bool accents)> onRetime;  // "Re-time selection": the notes selected in Play & Write onto the hits
        std::function<std::vector<int>()> selectedNotes;   // the notes selected in Play & Write (indices into proc.phrase)

        // Your own presets: a snapshot of everything on the tab (the rhythm, tempo, practice settings, Full period, how
        // many cycles to write), one text file each, shared by all projects. The folder can be changed (for tests).
        juce::File snapshotFolder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                        .getChildFile ("Guitar Lab").getChildFile ("Rhythm presets");
        bool saveSnapshot (const juce::String& name);
        bool loadSnapshot (const juce::File& file);
        void refreshPresetBox();
        // Every rhythm to choose from (the flags in Play & Write): your own presets, then the built-in ones.
        struct RhythmChoice { juce::String name; std::string text; bool own = false; };
        std::vector<RhythmChoice> rhythmChoices() const;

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
        bool running() const;             // playing: on its own, or under the tab (Play & Write's Rhythm switch)
        double position() const;          // beats since Play (smooth, between audio blocks); -1 = stopped
        bool hasLoop() const;             // a part is marked in the ruler
        bool looping() const { return running() && proc.polyLooping.load(); }   // and it repeats now
        long long cycleAt (double beat) const;   // for Gaps and Speed up: the cycle there, or the time round while a part repeats
        void setLoop (double start, double end);   // beats since Play; end <= start = off
        double beatMs() const;            // how long a beat lasts now (ms)
        double windowStart() const;       // where the part shown in the lanes starts (the cycle / period playing; beats)
        double windowStart (int layer) const;   // the same for one row: a muted layer stands still, as when stopped
        double windowLength() const;
        double layerPhase (int layer, double pos) const;   // where a layer is in its phrase (0..1), bars included      // beats the lanes show: one cycle, or (Full period) until all start together again
        static constexpr double kMaxWindow = 256.0;   // longer periods: the lanes show their first 256 beats
        // Calls f (beat, hit, flash) for every hit of a layer that just sounded and still glows (flash 1 = now, 0 = gone).
        void forEachFlash (int layer, double pos, const std::function<void (double, int, float)>& f) const;
        double silentLayers (double pos) const;   // a bit for every layer that a Gaps cycle leaves out at `pos`
        // What the pictures need from the rhythm, worked out once after every change (not every frame). It compares the
        // rhythm itself, so no change can be missed.
        struct Worked
        {
            int version = 0;                            // +1 with every change
            Polyrhythm rhythm;
            int grid = 0;                               // polyCountingGrid
            double period = 0.0;                        // polyPeriod
            juce::String name;
            std::vector<std::vector<double>> starts;    // each layer: where its steps start (shares of its phrase), then 1
            std::vector<double> hitsPerBeat;            // each layer: hits that sound
            int heard = 0;                              // layers you hear
        };
        const Worked& worked() const;
        void flashButton (juce::TextButton& b, const juce::String& text);   // a short message on a button, then its name again
        void changed (bool layersChanged = false);   // a setting changed: tell the audio thread, redraw, new Learn text
        void togglePlay();
        void removeLayer (int index);
        void duplicateLayer (int index);              // a copy right under it (Ctrl + D), selected
        void insertLayer (int index, const PolyLayer& layer);   // a new layer at this place, in a colour of its own, selected
        // Ctrl + C / Ctrl + V, as text on the clipboard: the block of the step editor under the mouse ("(1 2 3 - -)"), else
        // the selected layer with its sound ("POLY 1..."). A pattern of several steps pasted next to the blocks = a new layer.
        // The box over the lanes goes first: "PART 1...", pasted where the mouse is in the lanes.
        struct Box { int first = -1, last = -1; double from = 0.0, to = 0.0; };   // layers; beats into the part the lanes show
        Box box;
        PolyPart copiedPart;                          // the last box copied (the frame that shows where it would go)
        bool hasBox() const { return box.first >= 0 && box.last < poly.numLayers && box.to > box.from && box.to <= windowLength() + 1.0e-6; }
        void clearBox() { tree.clearSelection(); if (box.first >= 0) { box = {}; lanes.repaint(); } }
        bool hasSelection() const { return hasBox() || tree.hasSelection(); }   // in the lanes, or in the step editor (one of them)
        double layerTime (double share) const;        // a place in the selected layer (share of it) as beats since Play
        void silenceSelection();                      // Delete
        void pastePart (const PolyPart& part);
        juce::String copyText();
        void pasteText (const juce::String& text);
        void accentStep (const std::vector<int>& path);   // an accent on this step of the selected layer = a bar starts there; again = no accent
        void showNote (const juce::String& text);     // a short message in the step editor's top line
        juce::String clipNote;
        void showSelected() { showNote ("Selected. Ctrl + C = copy, Delete = silent, Esc = no selection."); }
        void moveLayer (int from, int to);            // to another place (the others move up or down to make room)
        void selectLayer (int index);                // its pattern shows in the Pattern box
        int  selectedLayer = 0;
        void checkpoint();   // the next change starts a new Undo step (a click, a preset...)
        void restoreState (const std::string& text);   // Undo / Redo: the tab as it was
        std::function<void()> onUndo, onRedo;          // the app's Undo / Redo
        void undo();
        void redo();
        bool keyPressed (const juce::KeyPress&) override;   // Ctrl + Z, Ctrl + Y (Ctrl + Shift + Z)

    private:
        friend class BarsView;   // resets the step editor's zoom when the first bar is added or the last one goes
        void frame();
        void rebuildRows();
        void addLayer();
        void enableTempoControls();   // Follow tempo: the own tempo and Speed up are not used
        void showPattern();           // the selected layer's pattern into the Pattern box (unless it is being typed in)
        void applyPattern();          // the typed pattern into the selected layer

        juce::Label flagLabel;   // several rhythms under the tab: which one is open here
        juce::String flagTextLong, flagTextShort;   // by the room there is
        juce::TextButton playButton { "Play" }, addButton { "+ Layer" }, writeButton { "Write to Play & Write" },
                         undoButton { "Undo" }, redoButton { "Redo" };
        juce::ComboBox diceBox;                            // hits with a chance: a new roll every time, or rolled once
        juce::TextButton rerollButton { "Re-roll" };
        juce::TextButton retimeButton { "Re-time selection" }, fromNotesButton { "+ Layer from selection" };
        juce::ToggleButton barToggle { "Bar view" };       // the selected layer's bars show above the step editor (only a view)
        juce::ToggleButton asHeardToggle { "As heard" };   // Write to Play & Write: Gaps and chance hits as they sound
        juce::ToggleButton keepAccentsToggle { "Keep accents while writing" };   // Write to Play & Write, Re-time selection: the accents go along
        juce::ToggleButton fullToggle { "Full period" };   // the lanes show the whole period, not one cycle (full width)
        int rowsTop = 0;   // where the layer table's ruler starts (the rows are under it)

        juce::Slider tempo, cycle, volume, rampTo;
        juce::TextButton stepBeatButton { "1 step = ..." };   // counts the rhythm in other beats: the same sound, another BPM
        void showStepBeatMenu();
        juce::Label tempoLabel, cycleLabel, volumeLabel, rampToLabel, gapLabel, patternLabel;
        juce::TextEditor patternBox;
        juce::ComboBox presetBox, rampStepBox, rampEveryBox, gapBox, writeCyclesBox, midiBox;
        juce::TextEditor presetName;          // "Save as preset...": the name, typed where the preset box is
        juce::Array<juce::File> snapshotFiles;
        static constexpr int kSaveSnapshotId = 10000, kSnapshotId = 20000, kDeleteSnapshotId = 30000;
        juce::ToggleButton accentToggle { "Accent bar starts" }, rampToggle { "Speed up" }, followToggle { "Follow tempo" };

        PolygonView polygon { *this };
        LanesView lanes { *this };
        BarsView bars { *this };
        LearnView learn { *this };
        // The step editor shows the selected layer's steps (it is shared with Play & Write's Rhythm...).
        struct LayerTree : RhythmTreeSource
        {
            explicit LayerTree (PolyrhythmPanel& o) : owner (o) {}
            bool hasTree() const override { return owner.poly.numLayers > 0; }
            std::vector<PolyNode> treeSteps() const override;
            bool storeTree (std::vector<PolyNode> steps) override;
            double treeBeats() const override;
            juce::Colour treeColour() const override;
            juce::String emptyText() const override;
            juce::String hintText() const override;
            juce::String wholeName() const override { return "Whole cycle"; }
            bool topIsLoops() const override;
            std::vector<double> topShares() const override;
            void topBlockChanging (int index, bool added) override { topIndex = index; topAdded = added; }
            int  topIndex = -1;       // the bar that goes away, or the one a new bar comes after
            bool topAdded = false;
            void forEachFlash (const std::function<void (int, float)>& f) const override;
            int  treeVersion() const override;
            double playPhase() const override;
            juce::String hitTooltip (int hit, bool rest, double beats, int chance) const override;
            juce::String tooltipText() const override;
            void treeClicked() override { owner.clearBox(); owner.grabKeyboardFocus(); }
            void treeResized() override { owner.changed(); }
            bool canSelect() const override { return true; }
            void selectionMade() override { owner.showSelected(); }
            void accentClicked (const std::vector<int>& path) override { owner.accentStep (path); }
            double copiedShare() const override { return owner.copiedPart.beats / std::max (1.0e-9, treeBeats()); }
            PolyrhythmPanel& owner;
        };
        LayerTree layerTree { *this };
        RhythmTreeView tree { layerTree };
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
        mutable Worked workedOut;
        juce::VBlankAttachment vblank;
        UiMemory memory { proc.uiState, "Polyrhythm" }; // last member: see UiMemory
    };
}
