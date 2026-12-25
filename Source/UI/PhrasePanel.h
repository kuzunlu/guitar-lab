#pragma once

#include <optional>

#include "Midi/PhraseRecorder.h"
#include "Midi/ChordTimeline.h"
#include "Midi/RhythmTree.h"
#include "Midi/TabExport.h"
#include "PluginProcessor.h"
#include "UI/FretboardComponent.h"
#include "UI/PolyrhythmPanel.h"
#include "UI/ReharmPanel.h"
#include "UI/Theme.h"
#include "UI/UiMemory.h"

namespace gl
{
    // Tab-style timeline of the phrase. Strings are rows (highest on top), time goes right.
    class TabView : public juce::Component,
                    public juce::TooltipClient
    {
    public:
        explicit TabView (GuitarLabProcessor& p) : proc (p) { setWantsKeyboardFocus (true); }

        double cursor = 0.0;
        double playMark = 0.0;         // where Play starts ("From cursor"): the last click, not where writing moved the cursor
        bool   boxSelected = false;    // the selection came from a box drag: Play plays it once, then stops
        int    cursorString = -1;      // the string row clicked with the cursor (a typed fret number is written there), -1 = none
        int    selected = -1;          // the note the controls show (index into proc.phrase.notes), -1 = none
        std::vector<int> selection;    // every selected note (Ctrl + click, or drag a box)
        std::vector<ChordSpan> chords; // chord timeline, shown under the bar numbers
        double lengthStep = 1.0 / 64.0;   // a length drag changes the note by this much: the grid step, or its tuplet unit
        std::vector<std::pair<double, double>> pendingSlots;   // a rhythm to write into: its blocks still to fill (start, length)
        float  pxPerBeat = 52.0f;      // set by PhrasePanel (zoom)
        float  viewX = 0.0f;           // where this view starts in the whole tab (px): it is only as wide as the viewport
        // The grid follows the zoom: the finest of 1/4 .. 1/64 whose lines are at least 24 px apart (zoomed far out:
        // beats, then bars). Clicks snap to it and to the places of written tuplets; Alt + click = no snapping.
        double lineStep (double atBeat = 0.0) const;   // zoomed far out: the bar at that beat
        double lineNext (double beat, int dir, double step = 0.0) const;   // the line after (+1) / before (-1) a beat (step 0 = the zoom's)

        bool isSelected (int i) const { return std::find (selection.begin(), selection.end(), i) != selection.end(); }

        std::function<void()> onCursorMoved;
        std::function<void (int)> onSelect;
        std::function<void (int)> onDelete;
        std::function<void()> onSelectionChanged;
        std::function<void()> onLoopChanged;
        std::function<bool (const juce::KeyPress&)> onKey;
        std::function<void (float, double, float)> onZoom;   // Ctrl + mouse wheel: factor, beat under the mouse, its x here
        std::function<void (double, bool)> onLengthDrag;     // a pressed note dragged: beats longer (+) / shorter (-), first change
        std::function<void (int, bool)> onPan;               // right-button drag: screen px moved since the press, press
        std::function<void (double, int, int)> onMoveDrag;   // a selected note dragged: beats, strings since the press; 0 press, 1 drag, 2 release
        std::function<bool()> onTapClick;                    // Tap rhythm is on: a left click is a tap (true = taken)
        std::function<void (std::vector<int>, juce::Rectangle<int>)> onTupletTag;   // a tuplet's number or "Tuplet..." clicked: its notes, the tag here

        // A tuplet group as drawn: a box over just its notes (their string rows, the group's time) with its number on top.
        // A group inside another (level 1, 2 ...) is a box inside that one's box.
        struct TupletBox
        {
            int n = 0, low = 0, high = 0;
            double from = 0.0, span = 0.0;
            std::vector<int> notes;
            juce::String label;
            juce::Rectangle<float> tag;
            int level = 0, normal = 0;
            std::vector<TupletGroup> chain;   // the groups up to this one, outer to inner
        };
        std::vector<TupletBox> tupletBoxes() const;
        // The selection (2+ notes, not one whole group): a dashed box around it with a "Tuplet..." tag; empty = none.
        juce::Rectangle<float> selectionBox() const;
        juce::Rectangle<float> selectionTag() const;
        std::vector<juce::Rectangle<float>> rhythmFlags() const;   // Rhythm switch on: a flag where each rhythm starts
        int rhythmFlagAt (juce::Point<float> p) const;             // -1 = none
        std::function<void (int, juce::Rectangle<int>)> onRhythmFlag;   // a flag clicked (not dragged): its number, where it is here
        float beatToX (double beat) const;
        double xToBeat (float x) const;

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress& k) override { return onKey && onKey (k); }
        juce::String getTooltip() override;

    private:
        double snap (double beat) const;   // the nearest grid line (from the bar start) or written tuplet place
        double lengthNear (double want) const;   // a length drag: the nearest length the pressed note can have
        int noteAt (juce::Point<float> p) const;
        float rowHeight() const;

        GuitarLabProcessor& proc;
        bool boxSelecting = false, loopDragging = false, dragged = false;
        bool flagMoved = false;        // this drag already moved it
        int  flagDragging = -1;        // the rhythm flag that was pressed: dragging moves where that rhythm starts
        juce::Point<float> boxStart, boxEnd;   // in the whole tab (+ viewX): the view scrolls while a box is dragged
        bool lengthDragging = false;   // a note was pressed: dragging changes its length
        bool lengthChanged = false;    // this drag already changed it (one undo step for the whole drag)
        bool lengthTuplet = false;     // that note is a tuplet note (its lengths go by its own notes, not by 64ths)
        double lengthFromEnd = 0.0;    // where the note ended when it was pressed
        double lengthShortest = 0.0625; // the shortest it may get (a tuplet note: its own 64th)
        int    lengthString = 0;       // that note: its string and start (they do not change while its length does)
        double lengthStart = 0.0;
        bool moveDragging = false;     // a note of a selection was pressed: dragging moves the whole selection
        int  moveHit = -1;             // that note (a click without a drag selects only it)
        double moveFirst = 0.0;        // where the earliest selected note started (it lands on the grid lines)
        bool panning = false;          // right button down: drag = move the view, click = delete the note
        int  panHit = -1, panStartScreenX = 0;
        juce::Point<float> pressPoint;
        double loopAnchor = 0.0;
    };

    // The song's named parts (Intro, Verse ...) in a row over the tab view: a click goes there. Not part of the tab view, so
    // it works with Write mode off too.
    class SectionStrip : public juce::Component,
                         public juce::TooltipClient
    {
    public:
        SectionStrip (GuitarLabProcessor& p, TabView& t) : proc (p), tab (t) {}

        std::function<void (int)> onJump;                 // a section clicked
        std::function<void (int, double)> onMenu;         // right click, or a click where no section is: the section (-1), the beat

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        juce::String getTooltip() override;

    private:
        int sectionAt (float x) const;
        GuitarLabProcessor& proc;
        TabView& tab;
    };

    // Grab this with the mouse and drop it on a DAW track: the phrase arrives as a MIDI clip.
    class DragMidiArea : public juce::Component,
                         public juce::SettableTooltipClient
    {
    public:
        std::function<juce::File()> makeFile;

        void paint (juce::Graphics&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override { dragging = false; }

    private:
        bool dragging = false;
    };

    class PhrasePanel;

    // Under the tab view: the selected note's pitch over its length. Bend points to drag (double-click adds one, right-click:
    // remove it or the shape of the move into it); a slide's start and end to drag, and its shape (right-click).
    // Its Vibrato page: the vibrato's width as a curve with points the same way (every wave touches it), and in the
    // right-click menu the count of waves, the wave (smooth, triangle, square) and where it sits (up, around, down).
    class CurveStrip : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit CurveStrip (PhrasePanel& o) : owner (o) {}
        void update();   // the panel's timer: repaints when the selected note changed
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        juce::String getTooltip() override;

    private:
        PhrasePanel& owner;
        NoteEvent* note() const;                 // the selected note (the one the controls show); nullptr = none
        juce::Rectangle<float> plot() const;     // where the curve is drawn
        struct Range { double low = -0.5, high = 2.5; };
        Range range (const NoteEvent& n) const;  // semitones shown
        float xOf (double pos) const;
        float yOf (double semitones, const Range& r) const;
        double posAt (float x, const NoteEvent& n, bool fine) const;          // snapped to the beat grid unless fine
        double semitonesAt (float y, const Range& r, bool fine) const;        // snapped to quarter steps unless fine
        // What is under the mouse: a bend point (index), or a slide handle (-2 = start, -3 = end); -1 = nothing.
        int hitAt (juce::Point<float> p) const;
        void edited (bool final);   // the note changed: heard / redrawn; final = one Undo step done, the panel updated
        void shapeMenu (int point);  // right-click
        void vibratoMenu (int point);   // right-click on the Vibrato page

        // The Vibrato page: points are the vibrato curve's (vibratoCurve), not the bend's.
        bool vibratoPage = false;
        juce::Rectangle<float> pageTab (bool vibrato) const;   // the two page tabs at the top right
        double secondsPerBeat (const NoteEvent& n) const;      // the tempo at the note
        double pitchAt (const NoteEvent& n, double pos) const; // as heard: bends, slides and vibrato
        // Where the width curve is drawn at pos (lower: the bottom line of an Around vibrato), and the width a y means.
        float widthY (const NoteEvent& n, double pos, double width, bool lower, const Range& r) const;
        double widthAt (const NoteEvent& n, double pos, float y, const Range& r, bool fine) const;
        static void makeVibratoCurve (NoteEvent& n);           // vibrato on, its curve from the Width setting, 3 waves

        int dragging = -1;          // as hitAt
        bool undoPushed = false;
        int hover = -1;
        Range dragRange;            // kept while dragging (the strip does not rescale under the mouse)
        juce::String shown;         // what was drawn last (update repaints when it changes)
        juce::String signature() const;   // the selected note's place and curve, as text
        double playBeat() const;          // where Play is now (smooth, between audio blocks); -1 = stopped
        bool wasPlaying = false;
    };

    class PhrasePanel : public juce::Component
    {
        friend class CurveStrip;
    public:
        PhrasePanel (GuitarLabProcessor& p, FretboardComponent& board);
        ~PhrasePanel() override;

        // Fretboard events while this tab is shown.
        void fretPressed (FretPos pos, const juce::ModifierKeys& mods);
        void fretDragged (FretPos start, double bend, double slide);
        void fretReleased (FretPos pos);

        // A note the tracker sent (real guitar). In Write mode it is written like a click on the fretboard.
        // movedFrom >= 0: the tracker moved this note from that string (it ended the old note at the same moment).
        void guitarNote (int string, int fret, double seconds, int movedFrom);

        // Marks this panel wants on the fretboard (chord builder notes, selected note).
        std::vector<FretboardComponent::Mark> marks() const;

        void refresh();            // after the phrase was changed elsewhere
        void showWriteState();     // Write mode off: the tab view and the edit buttons are greyed out and do nothing
        void restoreUi();          // after a project was loaded: the controls come back
        std::function<void (const juce::String&)> onSendChords; // "To Reharm Lab": the chords as a progression
        void timerTick();          // called by the editor ~30 times a second
        bool wantsOneAtATime() const; // Write mode: the tracker listens like Mono (the editor switches it)
        int heightFor (int width); // the page height this tab needs (more rows of settings when narrow, the Tonnetz)
        // Chords from the Reharm Lab (shape, beats): replace = the whole phrase, else at the cursor (the cursor moves on).
        // One Undo step.
        void writeChords (const std::vector<std::pair<Voicing, double>>& chords, bool replace);
        // The Polyrhythm tab's layers, `cycles` cycles at the cursor (the cursor moves after them). One Undo step.
        void writeSong (const SongPhrase& song, const juce::String& name);   // the Song Chords tab's chords: replaces the phrase
        void writePolyrhythm (const Polyrhythm& poly, int cycles, bool asHeard, bool accents);   // asHeard: Gaps and chance hits as they sound
        // The selected notes onto the Polyrhythm tab's hits (polyRetimeNotes). One Undo step.
        void retimeSelection (const Polyrhythm& poly, int cycles, bool accents);
        // The app's Undo / Redo (the editor runs them for every tab), and a phrase from an Undo step put back.
        std::function<void()> onUndo, onRedo;
        std::function<void()> onRhythmChanged;   // the open rhythm (or its tempo) was changed here: the Polyrhythm tab refreshes
        std::function<void()> onEditRhythm;      // open the Polyrhythm tab
        std::function<std::vector<PolyrhythmPanel::RhythmChoice>()> rhythmChoices;   // your presets and the built-in rhythms
        void togglePlay();                       // the Play button (also the Space key)

        // The rhythm flags' and sections' menu actions. One Undo step each.
        void openRhythmFlag (int flag);          // into the Polyrhythm tab, and go there
        void chooseRhythm (int flag, const std::string& name, const std::string& text);
        void addRhythmFlag (const std::string& name, const std::string& text);   // where you last clicked
        void removeRhythmFlag (int flag);
        void addSection (double beat, const juce::String& name);   // from the bar the beat is in; "Verse" again = "Verse 2"
        void renameSection (int index, const juce::String& name);
        void removeSection (int index);
        void loopSection (int index);
        void jumpToSection (int index);
        void restorePhrase (const std::string& text);
        std::vector<int> selectedNotes() const { return selectedIndices(); }
        std::function<void()> onHeightChanged;

        void resized() override;
        void paint (juce::Graphics&) override;
        // Keys pressed while one of this tab's buttons or boxes has the focus (the tab view handles its own).
        bool keyPressed (const juce::KeyPress& k) override { return handleKey (k); }

    private:
        void pushUndo();
        void undo();
        void redo();
        Technique boxTechnique() const;   // the Technique box's choice (Normal when nothing is chosen)
        void toggleKeyTechnique (Technique t);   // A / D / S in Write mode: that technique on (another one off), again = Normal
        void toggleKeyPick (int pick);           // W / E: down / up stroke for the selection and the next notes, again = none
        void commit();             // after any phrase change
        void writeNote (FretPos pos, double at = -1.0, bool stack = false); // at >= 0: write there and leave the cursor; stack: the cursor stays
        FretPos freeSpot (FretPos pos, double beat) const;
        void nextStep();           // the cursor moves on one step (Enter / Next step)
        // Rhythm... (Ctrl + R, the Polyrhythm tab's step editor in a pop-up): on these notes, their rhythm; with none, a
        // rhythm to write into from the cursor (the next notes go into its blocks, one after another).
        void   showRhythmEditor (std::vector<int> notes);
        std::vector<RhythmLeaf> writeSlots;     // the rhythm to write into: its blocks (rests are skipped); empty = the Step box
        std::vector<PolyNode> slotSteps;        // ... as steps (Rhythm... shows them again), from slotFrom, slotStep beats each
        double slotFrom = 0.0, slotStep = 1.0;
        size_t nextSlot = 0;                    // the next block to write into
        void   setWriteRhythm (std::vector<PolyNode> steps, double from, double step);   // no steps = none
        const RhythmLeaf* slotAt (double beat) const;   // the block (not a rest) that starts there, or nullptr
        // A note or rest written in the block at `at`: where the cursor goes (the next block; after the last one the
        // rhythm is done and writing goes by the Step box again); -1 = no block there.
        double slotAfter (double at);
        void deleteStepBack();     // Write mode Backspace / Delete: the notes of the step before the cursor go, the cursor moves back
        void armSlide (int direction);          // Slide up (+1) / down (-1): again = slower, the 5th press = off
        void armBend (int direction);           // Bend up (+1) / down (-1): again = slower, the 5th press = off (Write mode off: remove a bend)
        void updateArmedButtons();
        void applyArmedSlide (NoteEvent& n);    // before n is added: the note before slides into it, or n slides in
        void editSelectedSlide (int direction); // Write mode off: the slide into the selected note, slower each press
        std::optional<NoteEvent> applyArmedBend (NoteEvent& n); // the note before bends to n (returned, n not written)
        NoteEvent* noteEndingAt (int string, double beat);      // the note on that string that ends there, if any
        void cutNote (NoteEvent& n, double keep);               // shorter, taking back a bend move past the cut
        bool stacking() const { return directionBox.getSelectedId() == 2; } // Guitar: chord: guitar notes stack into a chord
        void addChordFromBuilder (bool oneStep = false); // oneStep: Add chord (one Step), else the Chord length box
        void applyControlsToSelected();
        void setKeyAtCursor();     // the Key box: a key from the cursor's bar on
        void loadControlsFrom (const NoteEvent& n);
        NoteEvent noteFromControls (FretPos pos) const;
        double stepBeats() const;
        void nudgeSelection (int direction, const juce::ModifierKeys& mods);   // Left / Right, < >: to the next grid line (Shift 64th, Alt 16th)
        void stepLength (int direction);   // Shorter / Longer: the end to the next / previous grid line (a tuplet note: its unit)
        void showExportMenu();
        void exportAs (int kind);  // 1 MIDI, 2 text tab, 3 PDF, 4 MusicXML, 6 GP3, 7 sheet music + tab, 8 sheet music
        TabExportInfo exportInfo (const juce::String& title) const;

        // Working with selected notes
        bool handleKey (const juce::KeyPress& k);
        void copySelection();
        void deleteSelection();
        void pasteClipboard();
        double moveSelection (double beats, bool undoStep = true);   // returns the beats it really moved
        void movedNotesWin();      // after a move drag: notes under the moved ones (same string) are cut or removed
        // Insert (Write mode): a clicked note is replaced by the next note written; after it every written note (or rest)
        // first makes room: everything from the cursor on, on all strings, moves right. Ends when the cursor or the
        // selection is changed by hand, on Undo or with Write mode off.
        bool   insertMode = false;
        double roomMadeAt = -1.0;             // the spot room was made for last (notes stacked there make no more)
        void   makeRoom (double at, double beats);
        void scaleSelection (double ratio);
        void setSelectionFret (int fret, bool undoStep);   // digits typed with notes selected by hand
        int  fretTyped = -1;                  // the fret typed last, and when (a second digit quickly = two digits)
        juce::uint32 fretTypedAt = 0;
        NoteEvent typedNote;                  // the note written last by typing a fret number (a quick second digit changes it)   // Step changed with a box selection: it plays ratio times as long
        int  stepIdBefore = 0;                // the Step box before its last change (0 = not known yet)
        void lengthenSelection (double beats, bool undoStep = true);  // the selected notes (and the rest of their chords) ring longer / shorter
        void transposeSelection (int semitones);
        // -1 = to the next higher string, +1 = lower; same pitch (keys), or the same frets (a drag in the tab view)
        bool moveSelectionString (int direction, bool undoStep = true, bool samePitch = true);
        void selectAll();
        void selectSide (int direction);   // Shift + D (+1): every note from the selection (none: the cursor) on; Shift + A (-1): up to it
        void selectMatching (const std::vector<NoteEvent>& notes);
        std::vector<int> selectedIndices() const;

        // Ideas for the next chord (from the chords written before the cursor)
        void recommend();
        void selectIdea (int index);    // into the chord builder (blue rings) and heard
        void writeIdea (int index);     // written at the cursor, then the ideas for the chord after it
        void chooseChord (const Chord& chord);   // its shapes, smoothest from the chord before first; shows the first
        void showShape (int which);     // one of those shapes into the chord builder, heard
        void writeChosen();             // the chord builder written at the cursor, then the next ideas
        Voicing chordBefore() const;    // the shape written last before the cursor (empty: none)
        void updateTonnetz();

        void setZoom (float factor, double anchorBeat = -1.0, int anchorOffset = 0);   // 0 = fit the whole phrase;
                                        // anchorBeat >= 0: that beat stays anchorOffset px from the left of the view
        void updateLoopButton();
        void startRecording();
        void stopRecording();
        void drainRecording();
        void startTapRhythm();
        void tapRhythm();                     // one tap: the next step starts now
        void endTapRhythm (bool keep);        // keep = all steps tapped; false = Esc / closed: put everything back
        juce::File writeTempMidi();
        juce::MidiFile buildMidiFile (bool accents = true);   // false: no note louder than the others because of an accent

        GuitarLabProcessor& proc;
        FretboardComponent& board;

        TabView tab;
        // The tab view is only as wide as the viewport and moves along with it (placeTab): a component as wide as a long
        // phrase stops being drawn past ~16384 px on Windows (bar 21 when zoomed in). tabContent is the whole width, empty.
        juce::Component tabContent;
        struct TabViewport : juce::Viewport
        {
            std::function<void()> onScroll;
            void visibleAreaChanged (const juce::Rectangle<int>&) override { if (onScroll) onScroll(); }
        };
        TabViewport tabViewport;
        void placeTab();
        SectionStrip sections { proc, tab };
        static constexpr int kSectionsHeight = 24;
        void showRhythmMenu (int flag, juce::Rectangle<int> area);
        void showSectionMenu (int index, double beat);
        void askName (const juce::String& title, const juce::String& now, std::function<void (juce::String)> done);
        // The tab follows Play: it turns the page when the green line gets near the right edge or jumps out of view. When you
        // scroll away while it plays, it waits until the line is in view again.
        void followPlay();
        bool followWaits = false;
        int  followedX = 0, sectionShown = -1;
        CurveStrip curve { *this };
        juce::ToggleButton curveToggle { "Curve" };   // the curve strip under the tab view
        static constexpr int kCurveHeight = 230;

        juce::ToggleButton writeToggle { "Write mode" };
        juce::ComboBox directionBox;                     // Guitar: melody (one after another) / chord (stacked)
        juce::TextButton nextStepButton { "Next step" };
        juce::TextButton slideUpButton { "Slide up" }, slideDownButton { "Slide down" },
                         bendUpButton { "Bend up" }, bendDownButton { "Bend down" };
        juce::TextButton bendQuarterButton { "Bend 1/4" };
        juce::ToggleButton slidePickToggle { "Re-pick" };   // slides / button bends written now pick the string again
        int slideArmed = 0;                              // the next written note slides: +1..+4 up, -1..-4 down (higher = slower)
        int bendArmed = 0;                               // the next clicked pitch is a bend: +1..+4 up, -1..-4 down (higher = slower)
        // Write mode: the note written by a press on the neck, and what the drag does to it (written on release).
        // The turns of a drag, each one a move: up / down for a bend (half steps), left / right for a slide (frets).
        struct Turns
        {
            std::vector<double> samples;   // the value from the pressed pitch / fret, as dragged
            void add (double v) { samples.push_back (v); }
            std::vector<int> path() const; // 0, then every turn and the end, rounded, without repeats
        };
        // One move of a drag: a slide (to = frets from the pressed fret) or a bend (to = half steps on the fret it is on).
        struct NeckMove { bool slide = false; int to = 0, from = 0; };
        // A drag is a chain of runs, each bends or slides (slide to 9, bend full, release, slide back to 7). A run ends
        // when the other kind of move goes far enough from where it rested.
        struct DragWrite
        {
            int string = -1, fret = 0;
            double start = 0.0;       // the written note's start (a chord note: not written yet)
            bool forChord = false;    // Shift held: a note of the chord being collected, its moves kept for it
            struct Run { bool slide = false; int base = 0; double otherRest = 0.0; Turns turns; };
            std::vector<Run> runs;
            void add (double bend, double slide);
            std::vector<NeckMove> moves() const;
        };
        DragWrite dragWrite;
        // Writes a drag's moves from the note at (string, fret, start): bends shape that note (one Step each), slides
        // write the next notes on its string. pressed = the first moves may bend below it (a pre-bend).
        void writeMoves (int string, int fret, double start, const std::vector<NeckMove>& moves, bool pressed);
        std::vector<std::pair<FretPos, std::vector<NeckMove>>> chordMoves;   // Shift + drag: a collected chord note's moves
        bool shiftPressWasIn = false;   // that Shift press was on a note already collected (no drag = take it out)
        juce::String movesText (const std::vector<NeckMove>& moves, int fret) const;   // "slide to 9, bend full"
        void addBendMove (NoteEvent& note, double target, double extra, int level);   // see applyArmedBend
        void quarterBend (int direction);  // Bend 1/4 button: the note before bends a quarter step further up / down
        struct MoveDrag { double beats = 0.0; int strings = 0; bool changed = false; };   // a selection dragged in the tab view
        MoveDrag moveDrag;
        bool selectionByHand = false;                    // the selection was made in the tab view (not the note just written)
        struct GuitarWrite { int pitch = 0, trackerString = 0; FretPos spot; double start = 0.0, seconds = 0.0; };
        std::vector<GuitarWrite> recentGuitar;           // the last notes written from the guitar (to follow string moves)
        juce::ComboBox stepBox, barsBox, techniqueBox, pickBox, timeBox, keyBox;
        juce::ComboBox groupsBox;                     // the grouping of the time signature at the cursor (7/8 = 3+2+2 ...)
        juce::ComboBox pickupBox;                     // a pickup bar: id 1 = none, id k + 1 = k * pickupStep beats
        double pickupStep = 0.5;
        std::vector<std::vector<int>> groupChoices;   // its items from id 2 on (id 1 = the usual)
        juce::TextButton rhythmButton { "Rhythm..." };    // the step editor on the selected notes (Ctrl + R)
        juce::Slider   velocity, vibDepth, vibRate, strumMs;
        juce::ToggleButton vibratoToggle { "Vibrato" }, letRingToggle { "Let ring" };
        juce::ToggleButton palmMuteToggle { "Palm mute" };
        juce::ToggleButton accentToggle { "Accent" };
        juce::ComboBox vibShapeBox, vibSyncBox, tremoloBox;   // vibrato up / around / down; Hz or in time; tremolo picking speed
        juce::Label stepLabel, barsLabel, techniqueLabel, velLabel, tremoloLabel, strumLabel, statusLabel,
                    pickLabel, timeLabel, keyLabel, vibratoLabel;   // vibratoLabel: names the vibrato controls (its switch is with the others)

        juce::TextButton playButton { "Play" }, clearButton { "Clear" }, undoButton { "Undo" },
                         chordButton { "Add chord" }, deleteButton { "Delete note" },
                         exportButton { "Export..." };

        // Practice / editing tools
        juce::ToggleButton loopToggle { "Loop section" }, metronomeToggle { "Metronome" }, countInToggle { "Count-in" },
                           playFromCursorToggle { "From cursor" },
                           rhythmToggle { "Rhythm" };   // the Polyrhythm tab's rhythm plays under the tab, at its tempo
        juce::TextButton tapButton { "Tap" };   // tap tempo: the internal tempo from the last taps, a whole number
        juce::Label tempoBox;                   // the internal tempo, typed in (whole BPM)
        std::vector<double> taps;               // when they were tapped (ms)
        void tapTempo();
        // "Bars from": the time signatures are the phrase's own, or (Rhythm on) the rhythm's / one of its layers'.
        juce::Label barsFromLabel;
        juce::ComboBox barsFromBox;             // id 1 = own, 2 = the rhythm, 3.. = layer 1..
        int shownRhythm = -1, shownBars = 0;    // the rhythm its names were made for; the bars the panel shows
        void fillBarsFrom();
        void barsFromChanged();
        juce::String barsFromStatus() const;    // what the bars are now, for the status line
        void setTempo (int bpm);                // the internal tempo parameter (1..300); Rhythm on: the rhythm's
        double tempoNow() const;                // the tempo at bar 1: the first rhythm's under the tab, else the internal one
        double tempoAtCursor() const;           // the rhythm's there, else the phrase's own
        void strumNow (int pick);               // the selected chords strummed again, at the tempos Play has
        Phrase heardPhrase() const;             // for files: with the rhythms' tempos while they are used
        juce::Label rhythmVolumeLabel;
        juce::Slider rhythmVolume;              // 0..150 %: the rhythms under the tab against the tab itself
        juce::TextButton zoomOutButton { "-" }, zoomInButton { "+" }, zoomFitButton { "Fit" },
                         copyButton { "Copy" }, cutButton { "Cut" }, pasteButton { "Paste" },
                         earlierButton { "<" }, laterButton { ">" }, pitchUpButton { "+1" }, pitchDownButton { "-1" },
                         shorterButton { "Shorter" }, longerButton { "Longer" };
        juce::Label zoomLabel, editLabel;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> metronomeAtt;
        std::vector<NoteEvent>& clipboard = proc.work.clipboard; // starts relative to the first copied note (kept in the processor)
        float zoom = 1.0f;
        int   panStartX = 0;                // view position when a right-button drag started
        bool  autoFit = true;               // short phrases fill the width
        bool  playbackForRecording = false; // Play was started by the count-in: stop it with the recording
        DragMidiArea dragArea;
        juce::TextButton toReharmButton { "To Reharm Lab" };
        juce::TextButton recommendButton { "Recommend" }, shuffleButton { "Shuffle" };
        ChordStrip ideaStrip;
        juce::Label spiceLabel;
        juce::Slider spice;                 // 0..100 %: how colourful Shuffle's chords are
        static constexpr int kIdeasHeight = 74;
        std::vector<TimedChord>& ideas = proc.work.phraseIdeas;
        unsigned& ideaRound = proc.work.phraseIdeaRound;
        Key& ideaKey = proc.work.phraseIdeaKey;
        juce::String ideaKeyText;           // "key F major (or D minor), solo with F major pentatonic (F G A C D)"
        int ideaToken = 0;                  // the idea heard last (its notes stop after a while)
        juce::TextButton prevShapeButton { "<" }, nextShapeButton { ">" };
        std::vector<Voicing> shapes;        // the shapes of the chosen idea, the smoothest move first
        int shapeIndex = 0;
        juce::String shapeTitle;            // the strip title while a chord is chosen
        juce::ComboBox chordStepBox;        // after a chord: 1 = the cursor goes to the next bar, 2 = one step
        juce::ToggleButton tonnetzToggle { "Tonnetz" };
        TonnetzView tonnetz;
        static constexpr int kTonnetzHeight = 260;

        // Recording the real guitar (tracked notes) into the phrase
        juce::TextButton recordButton { "Record guitar" };
        juce::Label snapLabel;
        juce::ComboBox snapBox;
        PhraseRecorder recorder;
        bool   recordStarted = false;    // first tracked event arrived
        double lastRecordBeat = 0.0;
        std::vector<GuitarLabProcessor::RecordEvent> recordBuffer = std::vector<GuitarLabProcessor::RecordEvent> (4096);

        // Tap rhythm: the selected notes keep their order and pitches; one count-in bar, then Play runs from the
        // selection's start and each tap (a Tap key or a click in the tab view) is the start of the next step (a note, or
        // a chord's notes). It ends when every step has its tap.
        juce::TextButton tapRhythmButton { "Tap rhythm" };
        juce::Label tapKeysLabel;
        juce::TextEditor tapKeysBox;           // one or two keys (two: alternate fingers on fast passages)
        juce::ToggleButton tapBackingToggle { "Backing" };
        struct TapState
        {
            bool on = false;
            std::vector<std::vector<int>> steps;   // note indices of each step, in time order
            size_t next = 0;                       // the step the next tap starts
            double lastBeat = -1.0e9;
            double oldLastStart = 0.0;             // where the last step started before
            Phrase before;                         // for Esc
            double loopStart = 0.0, loopEnd = 0.0;
            std::array<bool, 2> held {};           // a Tap key is down (its auto-repeat is not a tap)
            int stoppedTicks = 0;                  // timer ticks with Play stopped
        } tapping;
        juce::String tapKeys() const;          // the keys from tapKeysBox (upper case, at most 2), "J" if empty

        std::vector<FretPos> chordBuilder;
        bool shiftChord = false;               // Shift + click collected notes: letting go of Shift writes them (Write on)
        int restoreViewX = -1;                 // scroll position to put back after the first layout
        juce::Rectangle<int> commandArea;      // the transport bar: play, record, tempo, playing switches, undo, export (drawn in paint)
        juce::Rectangle<int> inspectorArea;    // the settings panel at the right (the part shown)
        // The settings panel: a card (drawn by the box, with thin lines between its groups) that holds the controls
        // (in `inspectorInner`) and the button that hides it. Hidden, it slides out to the right and leaves a thin
        // strip with the button; the tab view gets the room and shows more bars (same zoom).
        struct InspectorBox : juce::Component
        {
            std::vector<int> lines;            // y of the thin lines between its groups
            void paint (juce::Graphics& g) override;
        };
        InspectorBox inspectorBox;
        juce::Component inspectorInner;
        juce::TextButton collapseButton;       // toggles: on = the settings panel is hidden
        // The slide runs with the screen's frames (smooth); `inspectorMoving` while it runs.
        std::function<void()> inspectorTick;
        bool inspectorMoving = false;
        juce::VBlankAttachment inspectorFrames { this, [this] (double) { if (inspectorMoving && inspectorTick) inspectorTick(); } };
        float inspectorPos = 0.0f, inspectorFrom = 0.0f;   // 0 = shown .. 1 = hidden (eased while it moves)
        double inspectorStart = 0.0;
        static constexpr int kCollapsedWidth = 40;
        int inspectorWidthNow() const { return kInspectorWidth - juce::roundToInt ((kInspectorWidth - kCollapsedWidth) * inspectorPos); }
        void collapseClicked();
        static constexpr int kTabRowHeight = 34;   // one string row of the tab view (the view is this tall per string)
        int tabViewHeight() const { return 70 + kTabRowHeight * proc.instrument.numStrings(); }
        static constexpr int kInspectorWidth = 288;
        // Each returns what it needs (rows, or the height); apply = false only measures.
        int layoutTransport (juce::Rectangle<int> area, bool apply);  // rows: 1, or 2 when the window is narrow
        int layoutEditRow (juce::Rectangle<int> area, bool apply);    // rows of the edit buttons above the tab view
        int layoutInspector (juce::Rectangle<int> area, bool apply);  // height of the settings panel
        bool loadingControls = false;
        int  liveString = -1;

        std::unique_ptr<juce::FileChooser> chooser;
        UiMemory memory { proc.uiState, "Phrase" }; // last member: see UiMemory
    };
}
