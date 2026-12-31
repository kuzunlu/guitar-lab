#include "PluginEditor.h"
#include "Theory/ChordFinder.h"

using namespace gl;

GuitarLabEditor::GuitarLabEditor (GuitarLabProcessor& p)
    : AudioProcessorEditor (&p),
      proc (p),
      instrumentBar (p),
      phrasePanel (p, fretboard),
      shapesPanel (p),
      reharmPanel (p, fretboard, piano),
      trainerPanel (p),
      trackerPanel (p),
      polyPanel (p),
      songPanel (p)
{
    proc.discardPendingUiEvents();
    setLookAndFeel (&lnf);
    tooltipWindow.setLookAndFeel (&lnf);

    content.addAndMakeVisible (instrumentBar);
    content.addAndMakeVisible (fretboard);
    content.addAndMakeVisible (piano);

    // Same order as the Tab enum. The first tab is the one that opens.
    tabs.addTab ("Guitar -> MIDI", theme::panel, &trackerPanel, false);
    tabs.addTab ("Play & Write",  theme::panel, &phrasePanel,  false);
    tabs.addTab ("Chord Shapes",  theme::panel, &shapesPanel,  false);
    tabs.addTab ("Reharm Lab",    theme::panel, &reharmPanel,  false);
    tabs.addTab ("Trainer",       theme::panel, &trainerPanel, false);
    tabs.addTab ("Polyrhythm & Polymeter", theme::panel, &polyPanel, false);
    tabs.addTab ("Song Chords",   theme::panel, &songPanel,    false);
    for (int i = 0; i < tabs.getNumTabs(); ++i)
        headerTabs.addTab (tabs.getTabNames()[i], theme::background, -1);
    headerTabs.getTabButton (TrackerTab)->setTooltip (
        "Guitar -> MIDI\nPlay your real guitar and turn it into MIDI in real time: notes, bends, slides, vibrato and velocity. "
        "Use Mono for single notes, Poly for chords on a normal guitar, or Hex for one input per string. "
        "Calibrate it to your guitar first.");
    headerTabs.getTabButton (PlayTab)->setTooltip (
        "Play & Write\nPlay the fretboard live (bends and slides with the mouse) and write MIDI phrases with "
        "hammer-ons, pull-offs, bends, slides, vibrato, harmonics and strummed chords.");
    headerTabs.getTabButton (ShapesTab)->setTooltip (
        "Chord Shapes\nType or pick any chord (Cmaj7, F#m7b5, G7#9, D/F#...) and see every way to play it on your guitar "
        "and tuning, as chord diagrams. Click one to hear it and see it on the fretboard.");
    headerTabs.getTabButton (ReharmTab)->setTooltip (
        "Reharm Lab\nType a progression (like I V vi IV), or play it on the guitar or the fretboard, and get tritone subs, "
        "borrowed chords, passing diminished chords and more, with voicings you can actually play. "
        "Recommend suggests the next chord, the key and the scales that fit.");
    headerTabs.getTabButton (TrainerTab)->setTooltip (
        "Trainer\nQuizzes on note names, finding notes, arpeggios and intervals. Focus on any strings and frets "
        "(like only the 4th string, or past the 12th fret). It learns your weak spots.");
    headerTabs.getTabButton (PolyTab)->setTooltip (
        "Polyrhythm & Polymeter\nStack any number of rhythms with their own offsets and sounds: polyrhythms (3 against 2, "
        "5:4, 2 to 8... in the same time) and polymeters (groups that loop on their own, like 5 against 7 on 16ths). "
        "Split steps into faster parts. See them as polygons and lanes, hear them, learn how to count them (slow to fast), "
        "and write them into Play & Write.");
    headerTabs.getTabButton (SongTab)->setTooltip (
        "Song Chords\nOpen a song file and get its chords as cards, at their real times. Play along with the shapes on the neck, "
        "correct a chord with a click, and write them all into Play & Write.");
    tabs.setTabBarDepth (0);                       // the buttons are in the header (headerTabs)
    tabs.getTabbedButtonBar().setVisible (false);
    headerTabs.onChange = [this] (int index) { tabs.setCurrentTabIndex (index); };
    tabs.onChange = [this]
    {
        headerTabs.setCurrentTabIndex (currentTab(), false);
        proc.uiState.setProperty ("tab", currentTab(), nullptr);
        layoutPage();
        page.setViewPosition (0, 0);
        updateDisplay();
        lastChordNotes.clear();
        updateChordName ({});
    };
    content.addAndMakeVisible (tabs);

    chordName.setJustificationType (juce::Justification::centredRight);
    chordName.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    chordName.setColour (juce::Label::textColourId, theme::accent);
    content.addAndMakeVisible (headerTabs); // after the top bar, so they sit on its header
    content.addAndMakeVisible (chordName);

    // The whole page scrolls (one scroll bar for everything), instead of lists scrolling inside the panels.
    page.setViewedComponent (&content, false);
    page.setScrollBarsShown (true, false);
    page.setSingleStepSizes (0, 48);
    addAndMakeVisible (page);

    // --- Wiring ---
    instrumentBar.onChange = [this] { instrumentChanged(); };

    fretboard.onPress = [this] (FretPos pos, const juce::ModifierKeys& mods)
    {
        pianoSpots.clear();
        switch (currentTab())
        {
            case PlayTab:    phrasePanel.fretPressed (pos, mods); break;
            case ReharmTab:  reharmPanel.fretPressed (pos, mods); break;
            case TrainerTab: trainerPanel.fretPressed (pos); break;
            default: break;
        }
        updateDisplay();
    };

    fretboard.onDrag = [this] (FretPos start, double bend, double slide)
    {
        // Live bends and slides work in every tab. Play & Write also shows them on the neck and writes them (Write mode).
        if (currentTab() == PlayTab)
            phrasePanel.fretDragged (start, bend, slide);
        else if (currentTab() == ReharmTab && reharmPanel.fretDragged (start, slide)) {}   // Shift: a slide in the chord
        else
            proc.liveBend (start.string, bend + slide);
    };

    fretboard.onRelease = [this] (FretPos pos)
    {
        switch (currentTab())
        {
            case PlayTab:    phrasePanel.fretReleased (pos); break;
            case ReharmTab:  reharmPanel.fretReleased(); break;
            case TrainerTab: trainerPanel.fretReleased(); break;
            default: break;
        }
    };

    piano.onKeyPress = [this] (MidiNote note)
    {
        // Play it on the first string that has it, and show every spot on the neck.
        pianoSpots = proc.instrument.positionsOf (note);
        if (! pianoSpots.empty())
        {
            proc.liveNoteOn (pianoSpots.front().string, pianoSpots.front().fret);
            pianoLiveString = pianoSpots.front().string;
        }
        if (currentTab() == TrainerTab)
            trainerPanel.pianoPressed (note);
        updateDisplay();
    };

    piano.onKeyRelease = [this] (MidiNote)
    {
        proc.liveNoteOff (pianoLiveString);
        pianoLiveString = -1;
    };

    reharmPanel.onDisplayChanged  = [this] { updateDisplay(); };
    reharmPanel.onHeightChanged   = [this] { if (currentTab() == ReharmTab) layoutPage(); };
    shapesPanel.onHeightChanged   = [this] { if (currentTab() == ShapesTab) layoutPage(); };
    phrasePanel.onHeightChanged   = [this] { if (currentTab() == PlayTab) layoutPage(); };
    polyPanel.onHeightChanged     = [this] { if (currentTab() == PolyTab) layoutPage(); };
    polyPanel.onWrite             = [this] (int cycles, bool asHeard, bool accents)
    {
        phrasePanel.writePolyrhythm (proc.polyrhythm, cycles, asHeard, accents);
        tabs.setCurrentTabIndex (PlayTab);
    };
    polyPanel.onRetime            = [this] (int cycles, bool accents)
    {
        phrasePanel.retimeSelection (proc.polyrhythm, cycles, accents);
        tabs.setCurrentTabIndex (PlayTab);
    };
    phrasePanel.onRhythmChanged   = [this] { polyPanel.refresh(); };
    phrasePanel.onEditRhythm      = [this] { tabs.setCurrentTabIndex (PolyTab); };
    phrasePanel.rhythmChoices     = [this] { return polyPanel.rhythmChoices(); };
    polyPanel.selectedNotes       = [this] { return phrasePanel.selectedNotes(); };
    setWantsKeyboardFocus (true);   // a click on empty space keeps Ctrl + Z / Ctrl + Y working
    phrasePanel.onUndo = polyPanel.onUndo = reharmPanel.onUndo = [this] { undoStep(); };
    phrasePanel.onRedo = polyPanel.onRedo = [this] { redoStep(); };
    reharmPanel.onWriteToPhrase   = [this] (const std::vector<std::pair<gl::Voicing, double>>& chords, bool replace)
    {
        phrasePanel.writeChords (chords, replace);
        tabs.setCurrentTabIndex (PlayTab);
    };
    songPanel.onDisplayChanged    = [this] { if (currentTab() == SongTab) updateDisplay(); };
    songPanel.onWrite             = [this] (const gl::SongPhrase& song)
    {
        phrasePanel.writeSong (song, proc.songName);
        tabs.setCurrentTabIndex (PlayTab);
    };
    songPanel.onSendChords        = [this] (const juce::String& chords)
    {
        reharmPanel.setProgression (chords);
        tabs.setCurrentTabIndex (ReharmTab);
    };
    trainerPanel.onDisplayChanged = [this] { updateDisplay(); };
    trackerPanel.onDisplayChanged = [this] { if (currentTab() == TrackerTab) updateDisplay(); };
    shapesPanel.onDisplayChanged  = [this] { if (currentTab() == ShapesTab) updateDisplay(); };
    phrasePanel.onSendChords      = [this] (const juce::String& chords)
    {
        reharmPanel.setProgression (chords);
        tabs.setCurrentTabIndex (ReharmTab);
    };
    trackerPanel.onTuningWanted   = [this] (const std::vector<MidiNote>& t) { instrumentBar.applyTuning (t); };
    trackerPanel.onTrackedNote    = [this] (int string, int fret, double seconds, int movedFrom)
    {
        if (currentTab() == PlayTab) phrasePanel.guitarNote (string, fret, seconds, movedFrom); // only writes what you see
        if (currentTab() == ReharmTab) reharmPanel.guitarNote (string, fret, movedFrom);
    };

    proc.onStateLoaded = [this] { reloadAll(); };

    // The window comes back with the size and tab it had when it was closed. Read the size first:
    // setResizeLimits() resizes the empty window, and resized() would store that size.
    const int savedWidth = proc.uiState.getProperty ("width", 1320), savedHeight = proc.uiState.getProperty ("height", 860);
    setResizable (true, true);
    setResizeLimits (1100, 560, 2400, 1500); // smaller windows scroll
    setSize (juce::jlimit (1100, 2400, savedWidth), juce::jlimit (560, 1500, savedHeight));
    tabs.setCurrentTabIndex (juce::jlimit (0, tabs.getNumTabs() - 1, (int) proc.uiState.getProperty ("tab", (int) TrackerTab)));
    headerTabs.setCurrentTabIndex (currentTab(), false);

    instrumentChanged();
    startTimerHz (30);
}

GuitarLabEditor::~GuitarLabEditor()
{
    stopTimer();
    proc.allLiveNotesOff(); // delayed note-offs for previews cannot run once their panels are gone
    proc.onStateLoaded = nullptr;
    tooltipWindow.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void GuitarLabEditor::reloadAll()
{
    instrumentBar.restoreUi();
    shapesPanel.restoreUi();
    reharmPanel.restoreUi();
    trainerPanel.restoreUi();
    phrasePanel.restoreUi();
    trackerPanel.restoreUi();
    polyPanel.restoreUi();
    songPanel.restoreUi();
    tabs.setCurrentTabIndex (juce::jlimit (0, tabs.getNumTabs() - 1, (int) proc.uiState.getProperty ("tab", (int) TrackerTab)));
    headerTabs.setCurrentTabIndex (currentTab(), false);
    instrumentBar.refresh();
    reharmPanel.refresh();
    shapesPanel.refresh();
    trainerPanel.refresh();
    phrasePanel.refresh();
    instrumentChanged();
}

void GuitarLabEditor::instrumentChanged()
{
    fretboard.setInstrument (proc.instrument);
    piano.setInstrument (proc.instrument);
    fretboard.setPreferFlats (instrumentBar.preferFlats());
    piano.setPreferFlats (instrumentBar.preferFlats());
    shapesPanel.setPreferFlats (instrumentBar.preferFlats());

    // Only rebuild panels when the string count or tuning really changed.
    if (lastTuning != proc.instrument.tuning())
    {
        lastTuning = proc.instrument.tuning();
        trainerPanel.refresh();
        reharmPanel.refresh();
        shapesPanel.refresh();
        phrasePanel.refresh();
        trackerPanel.refresh();
        polyPanel.refresh();   // its To tab boxes list this guitar's strings
        songPanel.refresh();   // its chord shapes
        resized(); // the fretboard height depends on the string count
    }
    updateDisplay();
}

void GuitarLabEditor::updateDisplay()
{
    std::vector<FretboardComponent::Mark> marks;
    std::map<PitchClass, juce::Colour> boardLayer, pianoLayer;
    const auto scale = instrumentBar.scaleLayer();

    switch (currentTab())
    {
        case PlayTab:
            marks = phrasePanel.marks();
            boardLayer = scale;
            pianoLayer = scale;
            fretboard.setHeatMap ({});
            fretboard.setFretRangeHighlight (-1, -1);
            fretboard.setShowAllNoteNames (instrumentBar.showAllNames());
            break;

        case ShapesTab:
            marks = shapesPanel.marks();
            boardLayer = scale;
            pianoLayer = shapesPanel.chordLayer();
            fretboard.setHeatMap ({});
            fretboard.setFretRangeHighlight (-1, -1);
            fretboard.setShowAllNoteNames (instrumentBar.showAllNames());
            break;

        case ReharmTab:
            marks = reharmPanel.marks();
            boardLayer = scale;
            pianoLayer = reharmPanel.chordLayer().empty() ? scale : reharmPanel.chordLayer();
            fretboard.setHeatMap ({});
            fretboard.setFretRangeHighlight (-1, -1);
            fretboard.setShowAllNoteNames (instrumentBar.showAllNames());
            break;

        case SongTab:
            marks = songPanel.marks();
            boardLayer = scale;
            pianoLayer = songPanel.chordLayer().empty() ? scale : songPanel.chordLayer();
            fretboard.setHeatMap ({});
            fretboard.setFretRangeHighlight (-1, -1);
            fretboard.setShowAllNoteNames (instrumentBar.showAllNames());
            break;

        case TrainerTab:
        {
            // No scale layer and no note names here: they would give the answers away.
            marks = trainerPanel.marks();
            const auto [lo, hi] = trainerPanel.fretRange();
            fretboard.setFretRangeHighlight (lo, hi);
            fretboard.setShowAllNoteNames (false);
            if (trainerPanel.showHeatMap())
                fretboard.setHeatMap ([this] (FretPos p) { return proc.trainer.accuracyAt (p); });
            else
                fretboard.setHeatMap ({});
            break;
        }

        case TrackerTab:
            // Tracked notes show as green "sounding" dots; the scale overlay helps to see what you play.
            // While calibrating, the fret or chord shape to play next is shown in yellow.
            marks = trackerPanel.marks();
            boardLayer = scale;
            pianoLayer = scale;
            fretboard.setHeatMap ({});
            fretboard.setFretRangeHighlight (-1, -1);
            fretboard.setShowAllNoteNames (instrumentBar.showAllNames());
            break;

        default: break;
    }

    const bool quiz = currentTab() == TrainerTab && trainerPanel.awaitingAnswer();
    fretboard.setQuizActive (quiz);
    piano.setQuizActive (quiz);
    if (currentTab() != TrainerTab)
        for (auto p : pianoSpots)
            marks.push_back ({ p, theme::accent, {}, false });

    std::map<MidiNote, juce::Colour> pianoMarks;
    for (const auto& m : marks)
        if (proc.instrument.isValid (m.pos) && currentTab() != TrainerTab)
            pianoMarks[proc.instrument.noteAt (m.pos)] = m.colour;

    fretboard.setMarks (marks);
    fretboard.setPitchClassLayer (boardLayer);
    fretboard.setPreferFlats (instrumentBar.preferFlats());
    piano.setPitchClassLayer (pianoLayer);
    piano.setNoteMarks (pianoMarks);
    piano.setPreferFlats (instrumentBar.preferFlats());
    shapesPanel.setPreferFlats (instrumentBar.preferFlats());
}

void GuitarLabEditor::offerCrashedCopy()
{
    // A copy left over by a Guitar Lab that did not close normally (the app or the DAW crashed). "Later": not asked again
    // until the next start.
    static juce::StringArray later;
    const auto file = GuitarLabProcessor::findCrashedCopy();
    if (file == juce::File() || later.contains (file.getFileName())) return;
    later.add (file.getFileName());
    const auto when = file.getLastModificationTime();
    // Esc and closing the box give 0: that must never delete the copy. The last button gets the Esc key.
    enum { AskAgain = 0, BringBack = 1, Delete = 2 };
    const auto options = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon)
        .withTitle ("Bring back your last work?")
        .withMessage ("Guitar Lab did not close normally last time. It kept a copy of your work from "
            + when.formatted ("%H:%M") + " on " + when.formatted ("%d %B %Y") + ".\n\n"
        "Bring it back: the tabs, rhythms, Reharm Lab, tuning and settings of that copy replace what is in this window now "
        "(Undo cannot take this back).")
        .withButton ("Bring it back", BringBack).withButton ("Delete the copy", Delete).withButton ("Ask me next time", AskAgain)
        .withAssociatedComponent (this);
    juce::Component::SafePointer<GuitarLabEditor> safe (this);
    juce::AlertWindow::showAsync (options, [safe, file] (int result)
    {
        if (result == Delete) { file.moveToTrash(); return; }
        if (safe == nullptr || result != BringBack) return;
        if (safe->proc.loadCrashedCopy (file)) file.deleteFile();
        else juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "The copy could not be read",
                                                     "Nothing was changed. The copy is still here:\n" + file.getFullPathName());
    });
}

namespace
{
    // The change of this step moved the part that repeats in the Polyrhythm tab, and it is still there: back with it.
    void moveLoopBack (GuitarLabProcessor& proc, const GuitarLabProcessor::PanelWork::AppStep& step, GuitarLabProcessor::PanelWork::AppStep& other)
    {
        if (! step.loopMoved || proc.polyLoopStart.load() != step.loopNow.first || proc.polyLoopEnd.load() != step.loopNow.second) return;
        other.loopMoved = true;
        other.loopWas = step.loopNow;
        other.loopNow = step.loopWas;
        proc.setPolyLoop (step.loopWas.first, step.loopWas.second, true);
    }
}

void GuitarLabEditor::undoStep()
{
    auto& w = proc.work;
    if (w.undoSteps.empty()) return;
    const auto step = w.undoSteps.back();
    w.undoSteps.pop_back();
    w.redoSteps.push_back (proc.currentStep (step.tab));
    moveLoopBack (proc, step, w.redoSteps.back());
    applyStep (step);
}

void GuitarLabEditor::redoStep()
{
    auto& w = proc.work;
    if (w.redoSteps.empty()) return;
    const auto step = w.redoSteps.back();
    w.redoSteps.pop_back();
    w.undoSteps.push_back (proc.currentStep (step.tab));
    moveLoopBack (proc, step, w.undoSteps.back());
    applyStep (step);
}

void GuitarLabEditor::applyStep (const GuitarLabProcessor::PanelWork::AppStep& step)
{
    // Only what differs is put back (each tab refreshes itself); then the tab the change was made on opens.
    // The rhythm first: the phrase's flags say which one is open, and its bars can be the rhythm's.
    const bool otherRhythm = gl::polyToText (proc.polyrhythm) != step.poly;
    if (otherRhythm) proc.polyrhythm = gl::polyFromText (step.poly);
    if (gl::phraseToText (proc.phrase) != step.phrase)
        phrasePanel.restorePhrase (step.phrase);
    if (otherRhythm)
        polyPanel.restoreState (step.poly);
    const auto now = proc.currentStep (step.tab);
    if (now.reharm.input != step.reharm.input || now.reharm.keyTonic != step.reharm.keyTonic || now.reharm.keyMinor != step.reharm.keyMinor
        || now.reharm.voicings != step.reharm.voicings || now.reharm.result.size() != step.reharm.result.size()
        || ! std::equal (now.reharm.result.begin(), now.reharm.result.end(), step.reharm.result.begin(),
                         [] (const gl::TimedChord& x, const gl::TimedChord& y) { return x.chord == y.chord && x.beats == y.beats && x.substituted == y.substituted; }))
        reharmPanel.restore (step.reharm);
    if (gl::songToText (proc.song) != step.song || proc.songPath != step.songPath)
    {
        proc.song = gl::songFromText (step.song);
        proc.songPath = step.songPath;
        proc.songName = step.songName;
        proc.work.songProblem.clear();
        songPanel.refresh();
    }
    if (step.tab >= 0 && step.tab < tabs.getNumTabs() && step.tab != currentTab())
        tabs.setCurrentTabIndex (step.tab);
    updateDisplay();
}

bool GuitarLabEditor::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    // Space = Play / Stop on the tabs with a round Play button. In a DAW with Sync to host on, the DAW plays the tab: it gets the key.
    if (k.getKeyCode() == juce::KeyPress::spaceKey && ! mods.isAnyModifierKeyDown())
    {
        if (proc.wrapperType != juce::AudioProcessor::wrapperType_Standalone && currentTab() == PlayTab
            && proc.params.getRawParameterValue (ParamIDs::syncToHost)->load() > 0.5f)
            return false;
        if (currentTab() == PlayTab) { phrasePanel.togglePlay(); return true; }
        if (currentTab() == PolyTab) { polyPanel.togglePlay(); return true; }
        if (currentTab() == SongTab) { songPanel.togglePlay(); return true; }
        if (currentTab() == ReharmTab) { reharmPanel.togglePlay(); return true; }
        return false;
    }
    const int key = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) k.getKeyCode());
    if ((key == 't' || key == 'b') && ! mods.isAnyModifierKeyDown() && currentTab() == PolyTab) return polyPanel.keyPressed (k);   // tap tempo, B + click
    if (k == juce::KeyPress::returnKey && currentTab() == ReharmTab) return reharmPanel.addCollected();   // Guitar notes
    if (! mods.isCommandDown()) return false;
    if ((key == 'c' || key == 'v') && currentTab() == PolyTab) return polyPanel.keyPressed (k);   // what the mouse points at: no click needed before
    if ((key == 'c' || key == 'v') && currentTab() == ReharmTab) return reharmPanel.keyPressed (k);
    if (key == 'z' && ! mods.isShiftDown()) { undoStep(); return true; }
    if (key == 'y' || (key == 'z' && mods.isShiftDown())) { redoStep(); return true; }
    return false;
}

void GuitarLabEditor::timerCallback()
{
    const int strings = proc.instrument.numStrings();
    std::vector<int> frets ((size_t) strings);
    std::vector<float> bends ((size_t) strings), slides ((size_t) strings);
    std::set<MidiNote> sounding;

    for (int s = 0; s < strings; ++s)
    {
        frets[(size_t) s] = proc.soundingFret[(size_t) s].load();
        bends[(size_t) s] = proc.soundingBend[(size_t) s].load();
        slides[(size_t) s] = proc.soundingSlide[(size_t) s].load();
        if (frets[(size_t) s] >= 0)
            sounding.insert (proc.instrument.noteAt ({ s, frets[(size_t) s] }));
    }
    for (int n = 0; n < 128; ++n)
        if (proc.externalNotes[(size_t) n].load())
            sounding.insert (n);

    fretboard.setSounding (frets, bends, slides);
    piano.setSounding (sounding);
    if (sounding != lastChordNotes)
    {
        lastChordNotes = sounding;
        updateChordName (sounding);
    }
    if (currentTab() == TrainerTab)
        trainerPanel.heard (sounding); // "Ear: play it back" listens to the guitar
    // Write mode (Play & Write) and Guitar notes (Reharm Lab): the notes come one at a time, so Poly listens like Mono
    // meanwhile (Mono does not take a note's overtones for more notes). Back to Poly as soon as this ends.
    const bool oneAtATime = phrasePanel.wantsOneAtATime() || reharmPanel.wantsOneAtATime();
    if (oneAtATime != proc.stepInputMono.load())
    {
        proc.stepInputMono = oneAtATime;
        proc.rebuildTracker();
    }
    if (! crashAsked && isShowing())
    {
        crashAsked = true;
        offerCrashedCopy();
    }
    phrasePanel.timerTick();
    reharmPanel.timerTick();
    songPanel.timerTick();
    trackerPanel.timerTick(); // always: the frame queue must be emptied even when the tab is hidden
}

void GuitarLabEditor::updateChordName (const std::set<MidiNote>& sounding)
{
    // Hidden in the Trainer: it would give answers away.
    const std::vector<int> notes (sounding.begin(), sounding.end());
    const auto matches = currentTab() == TrainerTab ? std::vector<gl::ChordMatch> {}
                                                    : gl::nameChord (notes, instrumentBar.preferFlats());

    juce::String tip ("Chord analyser\n"
                      "Names the chord made by the notes sounding right now: your real guitar (Guitar -> MIDI), "
                      "the fretboard or piano, the phrase while it plays, or MIDI coming in.\n"
                      "A name after '/' is the bass note (C/E = C major with E as the lowest note). "
                      "The same notes can often be read more than one way; the other readings are listed below.");

    if (matches.empty())
    {
        chordName.setText (currentTab() == TrainerTab || notes.empty() ? juce::String()
                               : juce::String (gl::midiNoteName (notes.front(), instrumentBar.preferFlats())),
                           juce::dontSendNotification);
        chordName.setTooltip (tip);
        return;
    }

    chordName.setText ("Chord: " + juce::String (matches.front().name), juce::dontSendNotification);
    tip << "\n\nNow: " << matches.front().name << " = " << matches.front().meaning;
    for (size_t i = 1; i < matches.size() && i < 5; ++i)
        tip << "\nOr: " << matches[i].name << " = " << matches[i].meaning;
    chordName.setTooltip (tip);
}

void GuitarLabEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}

void GuitarLabEditor::resized()
{
    proc.uiState.setProperty ("width", getWidth(), nullptr);
    proc.uiState.setProperty ("height", getHeight(), nullptr);
    page.setBounds (getLocalBounds());
    layoutPage();
}

int GuitarLabEditor::panelHeight (int width)
{
    // Lists grow to show everything; the other tabs need at least the height they were designed for.
    switch (currentTab())
    {
        case ShapesTab:  return shapesPanel.heightFor (width);
        case ReharmTab:  return reharmPanel.heightFor (width);
        case TrackerTab: return 430;
        case PlayTab:    return phrasePanel.heightFor (width);
        case TrainerTab: return 330;
        case PolyTab:    return polyPanel.heightFor (width);
        case SongTab:    return songPanel.heightFor (width);
        default:         return 400;
    }
}

void GuitarLabEditor::layoutPage()
{
    const int strings = proc.instrument.numStrings();
    const int boardHeight = juce::jlimit (180, 340, 30 * strings + 40);
    const int pianoHeight = juce::jlimit (70, 120, getHeight() / 9);
    // Room for the scroll bar is always kept, so a tab that needs it does not make everything shift sideways.
    const int width = getWidth() - page.getScrollBarThickness();
    const int fixed = instrumentBar.heightFor (width) + boardHeight + pianoHeight;

    // The tab area fills the window, or is as tall as the open panel needs (then the page scrolls).
    auto tabsHeight = [&] (int w) { return std::max (getHeight() - fixed, tabs.getTabBarDepth() + 4 + panelHeight (w - 4)); };
    const int tabsH = tabsHeight (width);
    content.setSize (width, fixed + tabsH);

    auto r = content.getLocalBounds();
    instrumentBar.setBounds (r.removeFromTop (instrumentBar.heightFor (width)));
    piano.setBounds (r.removeFromBottom (pianoHeight));
    fretboard.setBounds (r.removeFromTop (boardHeight));
    tabs.setBounds (r);

    // The header: the tabs after the logo, the chord name in the space up to the version number.
    const int tabsX = instrumentBar.logoRight() + 16, headEnd = instrumentBar.headerRightStart();
    const int tabsRoom = headEnd - tabsX - 120;
    auto tabsWidthWith = [&] (const juce::StringArray& names)
    {
        int w = 8;
        for (int i = 0; i < headerTabs.getNumTabs(); ++i)
            if (auto* b = headerTabs.getTabButton (i))
                w += juce::GlyphArrangement::getStringWidthInt (lnf.getTabButtonFont (*b, 32.0f), names[i]) + 32;
        return w;
    };
    // Short names when the window is too narrow for the full ones.
    static const juce::StringArray shortNames { "Guitar -> MIDI", "Play & Write", "Shapes", "Reharm", "Trainer", "Polyrhythm", "Song" };
    const auto fullNames = tabs.getTabNames();
    const auto& names = tabsWidthWith (fullNames) <= tabsRoom ? fullNames : shortNames;
    for (int i = 0; i < headerTabs.getNumTabs(); ++i) headerTabs.setTabName (i, names[i]);
    const int tabsWidth = juce::jmin (tabsWidthWith (names), tabsRoom);
    headerTabs.setBounds (tabsX, (gl::InstrumentBar::kHeaderHeight - 38) / 2, tabsWidth, 38);
    chordName.setBounds (headerTabs.getRight() + 12, 0, juce::jmax (0, headEnd - headerTabs.getRight() - 24), gl::InstrumentBar::kHeaderHeight);
}
