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
        std::function<void (int)> onClick;                                  // -1 = empty space
        std::function<void (int)> onDoubleClick;
        std::function<void (const std::vector<double>&)> onLengthsChanged;  // new beats per chord, after a drag
        std::function<void (int)> onHover;                                  // the card under the mouse changed (-1 = none)
        juce::Rectangle<int> cardArea (int i) const { return cardBounds (i).toNearestInt(); }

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
        juce::Rectangle<float> cardBounds (int i) const;
        int cardAt (juce::Point<float> p) const;
        int edgeAt (juce::Point<float> p) const;    // card whose right edge is under the mouse, -1 = none

        int dragEdge = -1;
        std::vector<double> dragStartBeats;
        double dragTotal = 0.0;                     // length shown while dragging (the scale stays put)
        float  dragPxPerBeat = 1.0f;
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

        void fretPressed (FretPos pos);
        void fretReleased();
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

    private:
        // ListBoxModel (suggestion list)
        int getNumRows() override;
        void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
        void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
        juce::String getTooltipForRow (int row) override;
        void applyRow (int row);
        static constexpr int kStripsHeight = 170;   // the two chord rows together
        int  filterIndex() const;                   // bottom-row chord whose suggestions are listed, -1 = all
        bool isListed (const Suggestion& s) const;
        const Suggestion* listedSuggestion (int row) const;
        void updateSuggestionHeader();
        struct SubCard : juce::TextButton
        {
            juce::String kind;
            std::function<void (bool)> hover;
            std::function<void()> apply;
            void paintButton (juce::Graphics&, bool, bool) override;
            void mouseEnter (const juce::MouseEvent& e) override { TextButton::mouseEnter (e); hover (true); }
            void mouseExit (const juce::MouseEvent& e) override { TextButton::mouseExit (e); hover (false); }
            void mouseDown (const juce::MouseEvent& e) override
            {
                if (e.getNumberOfClicks() == 1) TextButton::mouseDown (e);
            }
            void mouseDoubleClick (const juce::MouseEvent&) override { apply(); }
        };
        int cardRows (int width) const;
        void previewSuggestion (int row, bool context);
        void hoverSuggestion (int row);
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
        void nextVoicing();
        void playVoicing (const Voicing& v);
        void sendToPhrase (bool atCursor);
        void pushUndo();                // the progression, key and bottom row as they are now, for Undo
        void undo();
        void startPlaying();            // Play: the bottom row, looped, strummed, at the tempo
        void stopPlaying();
        void timerCallback() override;
        VoicingOptions voicingOptions() const;

        // Chords entered by playing, and ideas for the next chord
        std::string chordToAdd() const;         // "Am": the notes collected (clicked or played); "" = none
        void addChord (const std::string& chord);
        void removeLastChord();
        bool typedNumerals() const;             // the progression has Roman numerals: it needs the key boxes
        void followKey();                       // chord names only: the key boxes take the key the chords suggest
        void recommend();                       // the key boxes follow the chords, then makeIdeas
        void makeIdeas();                       // ideas for the chord after the progression (round = ideaRound)
        void selectIdea (int index);
        void updateAddButton();
        void updateKeyInfo();
        void makeWalk();                        // "Tonnetz walk": a new progression from the key's home chord

        GuitarLabProcessor& proc;
        FretboardComponent& board;
        PianoComponent& piano;

        juce::Label inputLabel, keyLabel, amountLabel, spanLabel, areaLabel, errorLabel, suggestionsLabel;
        juce::TextEditor input;
        juce::ComboBox keyRoot, keyMode;
        juce::OwnedArray<juce::ToggleButton> kindToggles;
        juce::Slider amount, span, area;
        juce::ToggleButton rootBass { "Root in bass" }, openStrings { "Open strings" };
        juce::TextButton reharmButton { "Reharmonize" }, newIdeaButton { "New idea" }, resetButton { "Reset" },
                         nextVoicingButton { "Next voicing" }, applyButton { "Apply suggestion" }, sendButton { "Send to phrase" },
                         showAllButton { "Show all" }, undoButton { "Undo" }, playButton { "Play" }, sendAtCursorButton { "Add at cursor" };
        // Play: when it started, the chord sounding (loop * 1000 + card), when that chord started, the strings still to strum
        double playStartMs = 0.0, chordStartMs = 0.0;
        int playingKey = -1;
        std::vector<FretPos> strumLeft;
        juce::ToggleButton hearToggle { "Guitar notes" };
        juce::TextButton addChordButton { "Add chord" }, removeLastButton { "Remove last" },
                         recommendButton { "Recommend" }, shuffleButton { "Shuffle" }, useIdeaButton { "Use it" };
        juce::Label keyInfo, spiceLabel;
        juce::ComboBox walkLengthBox;
        juce::TextButton walkButton { "Tonnetz walk" };
        unsigned walkRound = 0;
        juce::String walkInput, walkMoves;       // the last walk's progression and its moves (shown while it is the input)
        juce::Slider spice;                      // 0..100 %: how colourful Shuffle's chords are
        static constexpr int kIdeasHeight = 86, kTonnetzHeight = 260;
        int keyInfoLines = 1;

        ChordStrip originalStrip, resultStrip, ideaStrip;
        TonnetzView tonnetz;
        juce::ListBox suggestionList { "Suggestions", this };
        juce::OwnedArray<SubCard> subCards;
        juce::TextButton contextButton { "Play in context" };
        juce::Label subReason;
        int cardCount = 0, chosenRow = -1;
        bool playingContext = false;
        static constexpr int subHeight = 66;
        std::vector<TimedChord> preview;
        std::vector<Voicing> previewShapes;
        std::vector<int> previewTargets;

        // The result and the choices live in the processor, so they are still there when the window opens again.
        std::vector<TimedChord> original;
        std::vector<TimedChord>& result = proc.work.reharmResult;
        std::vector<Suggestion> suggestions;
        std::vector<Voicing>& voicings = proc.work.reharmVoicings;         // one per result chord
        std::vector<int>& voicingChoice = proc.work.reharmVoicingChoice;   // which alternative is used (for "Next voicing")
        bool& selectedInResult = proc.work.reharmSelectedInResult;
        int&  selectedIndex = proc.work.reharmSelected;
        Voicing& shownVoicing = proc.work.reharmShown;
        int& shownRoot = proc.work.reharmShownRoot;
        unsigned& seed = proc.work.reharmSeed;
        std::vector<TimedChord>& ideas = proc.work.reharmIdeas;           // the chord ideas shown (empty = not asked)
        unsigned& ideaRound = proc.work.reharmIdeaRound;                   // 0 = the best ones; Shuffle counts up
        int& ideaSelected = proc.work.reharmIdeaSelected;
        std::vector<FretPos> clicked;            // notes clicked or played for "Add chord" (one per string)
        int liveString = -1;
        int playToken = 0;
        ShapeGrid hoverShape;                    // pops up next to the chord card under the mouse
        UiMemory memory { proc.uiState, "Reharm" }; // last member: see UiMemory
    };
}
