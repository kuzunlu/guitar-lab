#pragma once

#include "Midi/PhraseRecorder.h"
#include "Midi/ChordTimeline.h"
#include "Midi/TabExport.h"
#include "PluginProcessor.h"
#include "UI/FretboardComponent.h"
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
        int    selected = -1;          // the note the controls show (index into proc.phrase.notes), -1 = none
        std::vector<int> selection;    // every selected note (Ctrl + click, or drag a box)
        std::vector<ChordSpan> chords; // chord timeline, shown under the bar numbers
        double gridStep = 0.5;
        float  pxPerBeat = 52.0f;      // set by PhrasePanel (zoom)

        bool isSelected (int i) const { return std::find (selection.begin(), selection.end(), i) != selection.end(); }

        std::function<void()> onCursorMoved;
        std::function<void (int)> onSelect;
        std::function<void (int)> onDelete;
        std::function<void()> onSelectionChanged;
        std::function<void()> onLoopChanged;
        std::function<bool (const juce::KeyPress&)> onKey;
        std::function<void (float)> onZoom;   // Ctrl + mouse wheel: factor

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        bool keyPressed (const juce::KeyPress& k) override { return onKey && onKey (k); }
        juce::String getTooltip() override;

    private:
        float beatToX (double beat) const;
        double xToBeat (float x) const;
        double snap (double beat) const { return std::max (0.0, std::round (beat / gridStep) * gridStep); }
        int noteAt (juce::Point<float> p) const;

        GuitarLabProcessor& proc;
        bool boxSelecting = false, loopDragging = false, dragged = false;
        juce::Point<float> boxStart, boxEnd;
        double loopAnchor = 0.0;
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

    class PhrasePanel : public juce::Component
    {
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
        void restoreUi();          // after a project was loaded: the controls come back
        std::function<void (const juce::String&)> onSendChords; // "To Reharm Lab": the chords as a progression
        void timerTick();          // called by the editor ~30 times a second
        bool wantsOneAtATime() const; // Write mode: the tracker listens like Mono (the editor switches it)
        int heightFor() const;     // the page height this tab needs (taller with the Tonnetz shown)
        // Chords from the Reharm Lab (shape, beats): replace = the whole phrase, else at the cursor (the cursor moves on).
        // One Undo step.
        void writeChords (const std::vector<std::pair<Voicing, double>>& chords, bool replace);
        std::function<void()> onHeightChanged;

        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        void pushUndo();
        void undo();
        void commit();             // after any phrase change
        void writeNote (FretPos pos, double at = -1.0); // at >= 0: write there and leave the cursor
        FretPos freeSpot (FretPos pos, double beat) const;
        void nextStep();           // the cursor moves on one step (Enter / Next step)
        bool stacking() const { return directionBox.getSelectedId() == 2; } // Vertical: notes stack into a chord
        void addChordFromBuilder();
        void applyControlsToSelected();
        void setKeyAtCursor();     // the Key box: a key from the cursor's bar on
        void loadControlsFrom (const NoteEvent& n);
        NoteEvent noteFromControls (FretPos pos) const;
        double stepBeats() const;
        void showExportMenu();
        void exportAs (int kind);  // 1 MIDI, 2 text tab, 3 PDF, 4 MusicXML, 6 GP3, 7 sheet music + tab, 8 sheet music
        TabExportInfo exportInfo (const juce::String& title) const;

        // Working with selected notes
        bool handleKey (const juce::KeyPress& k);
        void copySelection();
        void deleteSelection();
        void pasteClipboard();
        void moveSelection (double beats);
        void lengthenSelection (double beats);  // the selected notes (and the rest of their chords) ring longer / shorter
        void transposeSelection (int semitones);
        void moveSelectionString (int direction); // -1 = to the next higher string, +1 = lower; same pitch
        void selectAll();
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

        void setZoom (float factor);    // 0 = fit the whole phrase
        void updateLoopButton();
        void startRecording();
        void stopRecording();
        void drainRecording();
        juce::File writeTempMidi();
        juce::MidiFile buildMidiFile();

        GuitarLabProcessor& proc;
        FretboardComponent& board;

        TabView tab;
        juce::Viewport tabViewport;

        juce::ToggleButton writeToggle { "Write mode" };
        juce::ComboBox directionBox;                     // Horizontal (one after another) / Vertical (a chord)
        juce::TextButton nextStepButton { "Next step" };
        struct GuitarWrite { int pitch = 0, trackerString = 0; FretPos spot; double start = 0.0, seconds = 0.0; };
        std::vector<GuitarWrite> recentGuitar;           // the last notes written from the guitar (to follow string moves)
        juce::ComboBox stepBox, barsBox, techniqueBox, bendBox, bendAmountBox, slideBox, pickBox, timeBox, keyBox;
        juce::Slider   slideDistance, velocity, vibDepth, vibRate, strumMs;
        juce::ToggleButton vibratoToggle { "Vibrato" }, letRingToggle { "Let ring" }, strumDownToggle { "Down strum" };
        juce::Label stepLabel, barsLabel, techniqueLabel, bendLabel, slideLabel, velLabel, vibLabel, strumLabel, statusLabel,
                    pickLabel, timeLabel, keyLabel;

        juce::TextButton playButton { "Play" }, clearButton { "Clear" }, undoButton { "Undo" },
                         chordButton { "Add chord" }, deleteButton { "Delete note" },
                         exportButton { "Export..." };

        // Practice / editing tools
        juce::ToggleButton loopToggle { "Loop section" }, metronomeToggle { "Metronome" }, countInToggle { "Count-in" };
        juce::TextButton zoomOutButton { "-" }, zoomInButton { "+" }, zoomFitButton { "Fit" },
                         copyButton { "Copy" }, cutButton { "Cut" }, pasteButton { "Paste" },
                         earlierButton { "<" }, laterButton { ">" }, pitchUpButton { "+1" }, pitchDownButton { "-1" },
                         shorterButton { "Shorter" }, longerButton { "Longer" };
        juce::Label zoomLabel, editLabel;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> metronomeAtt;
        std::vector<NoteEvent>& clipboard = proc.work.clipboard; // starts relative to the first copied note (kept in the processor)
        float zoom = 1.0f;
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

        std::vector<FretPos> chordBuilder;
        std::vector<std::string>& undoStack = proc.work.phraseUndo; // kept in the processor: survives closing the window
        int restoreViewX = -1;                 // scroll position to put back after the first layout
        juce::Rectangle<int> commandArea;      // the strip with play / record / edit / export (drawn in paint)
        bool loadingControls = false;
        int  liveString = -1;

        std::unique_ptr<juce::FileChooser> chooser;
        UiMemory memory { proc.uiState, "Phrase" }; // last member: see UiMemory
    };
}
