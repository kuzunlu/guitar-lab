#pragma once

#include "Midi/SongTab.h"
#include "PluginProcessor.h"
#include "UI/FretboardComponent.h"
#include "UI/ShapesPanel.h"
#include "UI/Theme.h"
#include "UI/UiMemory.h"

namespace gl
{
    // The song from left to right at its real times: bars, the sound and a card for every chord.
    class SongView : public juce::Component,
                     public juce::TooltipClient
    {
    public:
        explicit SongView (GuitarLabProcessor& p) : proc (p) {}

        double viewStart = 0.0;                 // seconds at the left edge
        double pxPerSecond = 60.0;
        double playhead = 0.0;                  // seconds
        int    sounding = -1;                   // the chord under the playhead

        std::function<void (double)> onSeek;                        // seconds
        std::function<void (int)> onSelect;                         // a card clicked
        std::function<void (int, double)> onSplit;                  // a card double-clicked at this beat
        std::function<void()> onEdgeStart;                          // before a drag changes the chords
        std::function<void (int, double)> onEdge;                   // the line after this card, dragged to this beat
        std::function<void (int)> onBarStart;                       // right click: this beat is a "1"
        std::function<void()> onViewChanged;

        float  xOf (double seconds) const { return (float) ((seconds - viewStart) * pxPerSecond); }
        double secondsAt (float x) const  { return viewStart + x / pxPerSecond; }
        void   setView (double start, double zoom);
        void   showPlace (double seconds);      // turns the page when it is out of view
        juce::Rectangle<float> cardArea (int i) const;
        void   movePlayhead (double seconds, int chord);

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        juce::String getTooltip() override;

        static constexpr int kRuler = 20, kWave = 56;

    private:
        int cardAt (juce::Point<float> p) const;
        int edgeAt (juce::Point<float> p) const;

        GuitarLabProcessor& proc;
        int  dragEdge = -1;
        bool dragMoved = false, dragSeek = false;
    };

    // The whole song in one narrow strip: where the view is, and a click goes there.
    class SongOverview : public juce::Component,
                         public juce::SettableTooltipClient
    {
    public:
        SongOverview (GuitarLabProcessor& p, SongView& v) : proc (p), view (v) {}
        std::function<void (double)> onSeek;
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
        void mouseDrag (const juce::MouseEvent&) override;

    private:
        GuitarLabProcessor& proc;
        SongView& view;
    };

    // "Song Chords" tab: open a song file, get its chords as cards at their real times, write them into Play & Write.
    class SongPanel : public juce::Component,
                      public juce::FileDragAndDropTarget
    {
    public:
        static constexpr int kTab = 6;          // = GuitarLabEditor::SongTab (for Undo)

        explicit SongPanel (GuitarLabProcessor& p);
        ~SongPanel() override;

        void refresh();                         // the tuning changed, or the song was put back (Undo, a project)
        void restoreUi();
        void timerTick();                       // always (30 times a second): a finished analysis is taken over
        void togglePlay();
        void openFile (const juce::File& file);

        std::vector<FretboardComponent::Mark> marks() const;
        std::map<PitchClass, juce::Colour> chordLayer() const;

        std::function<void()> onDisplayChanged;
        std::function<void (const SongPhrase&)> onWrite;
        std::function<void (const juce::String&)> onSendChords;

        int  heightFor (int) const { return 500; }
        void resized() override;
        void paint (juce::Graphics&) override;
        void visibilityChanged() override;
        bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
        void filesDropped (const juce::StringArray& files, int, int) override;

    private:
        bool hasSong() const { return ! proc.song.beats.empty(); }
        bool working() const { return proc.songPlayer.job != nullptr && proc.songPlayer.job->chords; }
        void chooseFile();
        void analyse (const juce::File& file, double bpm);
        void takeJob();
        void syncFile();                        // the player has the song's file open, and its loudness picture is there
        void frame();                           // moves the playhead
        void changed();                         // the chords or bars changed: show them
        void updateChord();                     // the chord shown below and on the neck
        int  shownChord() const;                // while playing: the one sounding; else the selected one
        void select (int index, bool hear);
        void rename (const juce::String& name);
        void hearShape();

        GuitarLabProcessor& proc;
        juce::TextButton playButton { "Play" }, openButton { "Open song..." }, cancelButton { "Cancel" };
        juce::Label title, status;
        juce::Label tempoLabel, barLabel, volumeLabel, tempoBox;
        juce::TextButton slowerButton { "/ 2" }, fasterButton { "x 2" }, moveOneButton { "Move the 1" };
        juce::ComboBox barBox;
        juce::Slider volume;
        SongView view;
        SongOverview overview;
        ShapeGrid shape;
        juce::Label chordTitle, choicesLabel;
        juce::OwnedArray<juce::TextButton> choices;
        juce::TextEditor ownName;
        juce::TextButton noChordButton { "No chord" };
        juce::ToggleButton everyToggle { "Change every one like it" };
        juce::TextButton writeButton { "Write to Play & Write" }, reharmButton { "To Reharm Lab" };

        std::unique_ptr<juce::FileChooser> chooser;
        juce::String triedPath;                 // syncFile: this path was tried (no second try every frame)
        Voicing shownShape;
        juce::String shownName;
        bool wasPlaying = false;
        int  playToken = 0;
        juce::VBlankAttachment vblank { this, [this] { frame(); } };
        UiMemory memory { proc.uiState, "Song" }; // last member: see UiMemory
    };
}
