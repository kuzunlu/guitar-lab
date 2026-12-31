#pragma once

#include "PluginProcessor.h"
#include "Theory/ChordSuggest.h"
#include "Theory/Reharm.h"
#include "Theory/Voicing.h"
#include "UI/FretboardComponent.h"
#include "UI/PianoComponent.h"
#include "UI/ShapesPanel.h"
#include "UI/Theme.h"
#include "UI/TonnetzView.h"
#include "UI/UiMemory.h"

#include <set>

namespace gl
{
    juce::String scaleText (const ScaleIdea& scale);   // "A Phrygian (A Bb C D E F G)"
    juce::String spiceTooltip();                       // the Spice slider (Reharm Lab and Play & Write)

    // A row of chord "cards". The width of a card is its length. Dragging the line after a card changes its length.
    class ChordStrip : public juce::Component,
                       public juce::TooltipClient
    {
    public:
        std::vector<TimedChord> chords;
        Key key;
        int selected = -1;
        juce::String title;
        bool ideaCards = false;     // chord ideas: names spelled for the key, no lengths, the reason on two lines
        int playing = -1;           // the card sounding now (Play), lit
        std::set<int> marked;       // the cards in the drawn box
        bool emptyAt (juce::Point<float> p) const { return cardAt (p) < 0 && edgeAt (p) < 0; }
        int  cardAt (juce::Point<float> p) const;
        // A chord from outside is held over the row: the cards make room for it there (place -1 = none), and it is drawn in the gap.
        int  placeAt (float x) const;
        void makeRoom (int place, double beats = 0.0, const juce::String& name = {});
        // The chord is in now: the cards stay where they are drawn and ease into place. Call before / after the row changes.
        std::vector<double> startsWithRoom() const;
        std::function<void (int)> onClick;                                  // -1 = empty space
        bool clickOnRelease = false;                                        // a card's onClick comes when the mouse lets go, and not after a drag
        std::function<void (int)> onRightClick;                             // not set = a right click is a click
        std::function<void (int)> onDoubleClick;
        std::function<void (const std::vector<double>&)> onLengthsChanged;  // new beats per chord, after a drag
        std::function<void (int from, int to)> onReorder;                   // a card was dragged to another place
        std::function<void (int)> onHover;                                  // the card under the mouse changed (-1 = none)
        juce::Rectangle<int> cardArea (int i) const { return cardBounds (i).toNearestInt(); }
        // Where each card is drawn now, in beats from the left; slideFrom: the cards ease in and out from there to their places.
        std::vector<double> starts() const;
        void slideFrom (std::vector<double> from);

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        juce::String getTooltip() override;

    private:
        int hovered = -1;
        juce::Rectangle<float> cardBounds (int i) const { return boundsAt (startOf (i), chords[(size_t) i].beats); }
        juce::Rectangle<float> boundsAt (double start, double beats) const;
        double totalBeats() const;                  // the whole width, with the gap
        int gapAt = -1;                             // makeRoom
        double gapBeats = 0.0;
        juce::String gapName;
        int edgeAt (juce::Point<float> p) const;    // card whose right edge is under the mouse, -1 = none

        int dragEdge = -1;
        std::vector<double> dragStartBeats;
        double dragTotal = 0.0;                     // length shown while dragging (the scale stays put)
        float  dragPxPerBeat = 1.0f;

        // A card dragged to another place: it follows the mouse, the others make room (like the layers of the Polyrhythm tab).
        struct Slide { double from = 0.0, to = 0.0, start = 0.0; };   // beats, beats, ms
        static constexpr double kSlideMs = 260.0;
        std::vector<Slide> slides;                  // one per card; over after kSlideMs
        int held = -1, moving = -1;                 // the card under the pressed mouse; the one being dragged
        double grab = 0.0, movingStart = 0.0;       // beats: where it was taken, and where its left edge is
        double startOf (int i) const;
        double placeOf (int i) const;               // without the animation
        int  dropPlace() const;
        bool sliding() const;
        juce::VBlankAttachment vblank { this, [this] { if (sliding()) repaint(); } };
    };

    class ReharmPanel : public juce::Component,
                        private juce::ListBoxModel,
                        private juce::Timer
    {
    public:
        ReharmPanel (GuitarLabProcessor& p, FretboardComponent& board, PianoComponent& piano);
        ~ReharmPanel() override;

        void refresh();                 // after the instrument changed or a project was loaded
        void restoreUi();               // after a project was loaded: the controls come back
        void setProgression (const juce::String& text) { input.setText (text, juce::dontSendNotification); parseInput(); }
        // The app's Undo (the editor runs it for every tab), and the Reharm Lab from an Undo step put back.
        std::function<void()> onUndo;
        void restore (const GuitarLabProcessor::PanelWork::ReharmState& s);
        std::vector<FretboardComponent::Mark> marks() const;
        std::map<PitchClass, juce::Colour> chordLayer() const; // for the piano
        void togglePlay();                                     // the Play button (also the Space key)

        // Shift + click collects notes, letting go of Shift adds the chord (as in Play & Write). Shift + drag = that note
        // slides: the chord with the slides' last notes is added too, when it is another chord.
        void fretPressed (FretPos pos, const juce::ModifierKeys& mods);
        bool fretDragged (FretPos start, double slide);   // false = no Shift: a plain live bend or slide
        void fretReleased();
        void timerTick();               // called by the editor ~30 times a second: Shift let go
        bool addCollected();            // the collected notes become cards, with that fingering (Enter for Guitar notes)
        // A note the tracker sent (real guitar). With "Guitar notes" on it is collected like a fretboard click.
        void guitarNote (int string, int fret, int movedFrom);
        bool wantsOneAtATime() const { return isShowing() && hearToggle.getToggleState(); } // the tracker listens like Mono

        // "Send to phrase" / "Add at cursor": these shapes and lengths (beats) go into the phrase (replace = all of it)
        std::function<void (const std::vector<std::pair<Voicing, double>>&, bool replace)> onWriteToPhrase;
        std::function<void()> onDisplayChanged; // fretboard / piano should redraw marks
        std::function<void()> onHeightChanged;  // the number of suggestions changed: the page must be laid out again
        int heightFor (int width);              // height that shows every suggestion (the whole page scrolls)

        void resized() override;
        void paint (juce::Graphics&) override;
        void visibilityChanged() override;
        // A box drawn with the mouse over the two rows marks chords (from any empty place: it hears the rows' clicks too).
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void paintOverChildren (juce::Graphics&) override;
        bool keyPressed (const juce::KeyPress&) override;   // Backspace / Delete = delete the marked chords, Esc = let go; Ctrl + C, Ctrl + V

        Voicing topShape (int index) const;     // the shape of a chord of the top row

    private:
        // ListBoxModel ("All changes")
        int getNumRows() override;
        void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
        juce::String getTooltipForRow (int row) override;
        juce::String suggestionTip (const Suggestion& s) const;
        static constexpr int kStripsHeight = 170;   // the two chord rows together
        int  filterIndex() const;                   // the bottom-row chord the chosen card stands for, -1 = none
        bool kindOn (const Suggestion& s) const { return kindToggles[(int) s.kind]->getToggleState(); }
        const Suggestion* listedSuggestion (int row) const;
        void updateSuggestionHeader();
        struct SubCard : juce::TextButton
        {
            juce::String kind;
            std::function<void (bool)> hover;
            void paintButton (juce::Graphics&, bool, bool) override;
            void mouseEnter (const juce::MouseEvent& e) override { TextButton::mouseEnter (e); hover (true); }
            void mouseExit (const juce::MouseEvent& e) override { TextButton::mouseExit (e); hover (false); }
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (! e.mods.isPopupMenu()) TextButton::mouseDown (e);
            }
            void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) TextButton::mouseDrag (e); }
            void mouseUp (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) TextButton::mouseUp (e); }
        };
        // Every card to choose from (Instead of, After, next chord ideas, Tonnetz, All changes): a click = you hear it (on release, so
        // a drag starts silent). Held and dragged into one of the two rows = it is inserted there, and heard then. Nothing is ever replaced (the owner's rule).
        std::optional<TimedChord> cardUnder (const juce::MouseEvent& e);
        std::optional<TimedChord> carried;          // the pressed card's chord
        bool carrying = false;                      // ... and it is being dragged
        juce::Rectangle<int> ghostArea;             // the card that follows the mouse
        int dropRow = -1, dropPlace = 0;            // 0 = Your chords, 1 = New chords, -1 = not over a row
        void carryTo (const juce::MouseEvent& e);
        void dropCarried();
        double lengthAt (bool resultRow, int place) const;   // of a chord inserted there: as long as the one before it
        int  placeBelow (int place) const;          // where a chord typed at `place` comes in the bottom row
        int  insertTyped (int place, std::vector<TimedChord> typed, std::vector<TimedChord> row);
        void useOwnChord();                         // the typed chord comes after the clicked one
        // Right click on a card, or the box: these cards go, in one Undo step. Top row: the chords below go too.
        void removeChords (std::set<int> top, std::set<int> bottom);
        bool copyChords();           // the marked chords, else the chosen one; false = none
        bool pasteChords();          // after the marked or chosen chord of that row, else at the end of both rows; they stay marked
        void clearAll();                                     // every chord of both rows
        void mark (const std::set<int>& top, const std::set<int>& bottom);
        juce::Point<int> boxStart;
        juce::Rectangle<int> box;                            // while it is drawn
        bool boxPossible = false, boxDrawing = false;
        void closeGap (ChordStrip& strip, const std::vector<TimedChord>& now, std::vector<double> starts, int gone);
        void moveChord (bool resultRow, int from, int to);   // a card dragged; top row: its chord below goes along
        void showChord (int card);                  // the neck shows that chord of the bottom row
        void showUsed (int card);                   // ... and you hear it: a click just put it there (not while Play is on: it plays it anyway)
        void playAround (int card);                 // hear that chord of the bottom row with its neighbours, once
        Voicing shapeOf (const Chord& c) const;     // the shape a card shows and plays
        void hear (const Voicing& v, int root);     // hear one chord and see it on the neck, nothing changes
        void hearCard (bool resultRow, int index);
        void hoverSuggestion (int card);
        void positionDiagram (juce::Rectangle<int> card, bool below);

        Key currentKey() const;
        void parseInput (bool undoable = true);   // undoable = Undo can go back to before it
        void readOriginal();            // reads the typed progression into `original` (the result stays)
        void runReharm();
        void revoice();
        void updateView();              // strips, suggestion list and fretboard for the current result
        juce::String workKey() const;   // input, key and tuning: the saved result only fits these
        void selectCard (bool resultRow, int index);
        void showHoverShape (bool resultRow, int index); // the chord diagram of the card under the mouse (-1 = hide)
        void useShape (int index);              // a diagram under the cards: that fingering for the chosen chord
        void playVoicing (const Voicing& v);
        void sendToPhrase (bool atCursor);
        void pushUndo();                // the progression, key and bottom row as they are now, for Undo
        void undo();
        void startPlaying();            // Play: the bottom row, looped, strummed, at the tempo
        void stopPlaying();
        void timerCallback() override;
        VoicingOptions voicingOptions() const;

        // Chords entered by playing, and ideas for the next chord
        std::string chordOf (const std::vector<FretPos>& spots) const;   // "Am"; "" = no chord
        std::vector<FretPos> slidNotes() const;                          // the collected notes, the slid ones where they end
        Voicing enteredShape (const TimedChord& tc) const { return ownShape (tc.chord, tc.frets); }   // its own fingering, when it (still) plays that chord
        Voicing ownShape (const Chord& chord, const std::vector<int>& frets) const;
        void addChord (const std::string& chord, const std::vector<int>& frets = {});
        bool typedNumerals() const;             // the progression has Roman numerals: it needs the key boxes
        void followKey();                       // chord names only: the key boxes take the key the chords suggest
        void recommend();                       // the key boxes follow the chords, then makeIdeas
        void makeIdeas();                       // ideas for the chord after the progression (round = ideaRound)
        void selectIdea (int index);
        void updateCollected();                 // the text that says what is collected
        void updateKeyInfo();
        void makeWalk();                        // "Tonnetz walk": a new progression from the key's home chord

        GuitarLabProcessor& proc;
        FretboardComponent& board;
        PianoComponent& piano;

        int  place (int width, bool set);           // the layout; returns its height (set = false: only counts)

        juce::Label inputLabel, keyLabel, amountLabel, spanLabel, areaLabel, errorLabel, suggestionsLabel, hintLabel,
                    changeHeading, sendHeading, shapesHeading, nextHeading, insteadLabel, afterLabel, shapeLabel;
        ShapeGrid shapeCards;                       // the chosen chord's other fingerings
        juce::TextEditor ownInsert;                 // "type your own" next to After
        juce::TextEditor input;
        juce::ComboBox keyRoot, keyMode;
        juce::OwnedArray<juce::ToggleButton> kindToggles;
        juce::Slider amount, span, area;
        juce::ToggleButton rootBass { "Root in bass" }, openStrings { "Open strings" };
        juce::TextButton reharmButton { "Reharmonize" }, resetButton { "Reset" },
                         sendButton { "Send to phrase" },
                         undoButton { "Undo" }, clearButton { "Clear all" }, playButton { "Play" }, sendAtCursorButton { "Add at cursor" };
        // Play: when it started, the chord sounding (loop * 1000 + card), when that chord started, the strings still to strum
        double playStartMs = 0.0, chordStartMs = 0.0;
        int playingKey = -1;
        std::vector<FretPos> strumLeft;
        juce::ToggleButton hearToggle { "Guitar notes" };
        juce::TextButton recommendButton { "Recommend" }, shuffleButton { "Shuffle" };
        juce::Label keyInfo, spiceLabel, collectLabel;
        juce::ComboBox walkLengthBox;
        juce::TextButton walkButton { "Tonnetz walk" };
        unsigned walkRound = 0;
        juce::String walkInput, walkMoves;       // the last walk's progression and its moves (shown while it is the input)
        juce::Slider spice;                      // 0..100 %: how colourful Shuffle's chords are
        static constexpr int kIdeasHeight = 86, kTonnetzHeight = 260;
        int keyInfoLines = 1;

        ChordStrip originalStrip, resultStrip, ideaStrip;
        TonnetzView tonnetz;
        juce::ToggleButton showTonnetz { "Tonnetz" };   // off at first: the map takes much room
        juce::ListBox suggestionList { "Suggestions", this };
        juce::OwnedArray<SubCard> subCards;
        juce::TextButton contextButton { "Play in context" };
        juce::Label subReason;
        std::vector<int> cardIds;                   // the cards shown: places in suggestions, first the replacements
        int replaceCards = 0;                       // ... and how many of them are replacements
        bool playingContext = false;
        static constexpr int subHeight = 66;
        std::vector<TimedChord> preview;
        std::vector<Voicing> previewShapes;
        std::vector<int> previewTargets;
        int previewCard = -1;                       // the chord it is about: the neck shows it again when the preview ends

        // The result and the choices live in the processor, so they are still there when the window opens again.
        std::vector<TimedChord> original;
        std::vector<TimedChord>& result = proc.work.reharmResult;
        std::vector<Suggestion> suggestions;
        std::vector<Voicing>& voicings = proc.work.reharmVoicings;         // one per result chord
        bool& selectedInResult = proc.work.reharmSelectedInResult;
        int&  selectedIndex = proc.work.reharmSelected;
        Voicing& shownVoicing = proc.work.reharmShown;
        int& shownRoot = proc.work.reharmShownRoot;
        unsigned& seed = proc.work.reharmSeed;
        std::vector<TimedChord>& ideas = proc.work.reharmIdeas;           // the chord ideas shown (empty = not asked)
        unsigned& ideaRound = proc.work.reharmIdeaRound;                   // 0 = the best ones; Shuffle counts up
        int& ideaSelected = proc.work.reharmIdeaSelected;
        std::vector<FretPos> clicked;            // notes collected for a chord: Shift + click or the guitar (one per string)
        std::map<int, int> slid;                 // Shift + drag: the fret where that string's note ends
        FretPos shiftPress { -1, 0 };            // the note the mouse holds with Shift (string -1 = none)
        bool shiftPressWasIn = false;            // ... it was collected already (no drag = take it out)
        bool shiftDragged = false;
        bool shiftChord = false;                 // Shift + click collected notes: letting go of Shift adds them
        int liveString = -1;
        int playToken = 0;
        ShapeGrid hoverShape;                    // pops up next to the chord card under the mouse
        UiMemory memory { proc.uiState, "Reharm" }; // last member: see UiMemory
    };
}
