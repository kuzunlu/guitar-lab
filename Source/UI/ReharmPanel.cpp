#include "UI/ReharmPanel.h"
#include "Midi/ChordTimeline.h"
#include "Theory/ChordFinder.h"

#include <cmath>

namespace gl
{
    namespace
    {
        // Short degree name of a note inside a chord: R, 3, b7, 9 ...
        juce::String degreeLabel (int semitonesFromRoot)
        {
            static const char* const names[12] = { "R", "b9", "9", "b3", "3", "11", "b5", "5", "#5", "6", "b7", "7" };
            return names[wrap12 (semitonesFromRoot)];
        }

        juce::String notesOf (const Chord& c, bool flats)
        {
            juce::StringArray names;
            for (auto pc : c.pitchClasses())
                names.add (juce::String (pitchClassName (pc, flats)));
            return names.joinIntoString (" ");
        }

        // The chord these notes make, as the progression box reads it ("Am", "G7"; a power chord counts as major).
        std::string chordToken (const std::vector<int>& notes, bool flats)
        {
            const auto names = nameChord (notes, flats);
            return names.empty() ? std::string() : chordsForReharm ({ ChordSpan { 0.0, 4.0, names.front().name, {} } });
        }
    }

    juce::String spiceTooltip()
    {
        return "Spice (for Shuffle)\nHow colourful the chords are that Shuffle brings.\n"
               "0% = safe: mostly the plain chords of the key, the usual moves (when they run out, a mild colour may come).\n"
               "100% = bold: borrowed chords, secondary dominants, the tritone sub, 9ths, sus chords and altered dominants "
               "(7b9, 7#9) come first.\n"
               "Recommend itself always shows the safest best ideas first; Spice only changes what Shuffle shows.";
    }

    juce::String scaleText (const ScaleIdea& scale)
    {
        juce::StringArray names;
        for (auto& n : scale.names) names.add (juce::String (n));
        return juce::String (scale.name) + " (" + names.joinIntoString (" ") + ")";
    }

    // =======================================================================
    // ChordStrip
    // =======================================================================
    juce::Rectangle<float> ChordStrip::cardBounds (int i) const
    {
        auto area = getLocalBounds().toFloat().withTrimmedTop (18.0f).reduced (2.0f);
        double total = 0;
        for (auto& c : chords) total += c.beats;
        if (dragEdge >= 0) total = std::max (total, dragTotal);
        if (total <= 0) return {};

        double before = 0;
        for (int k = 0; k < i; ++k) before += chords[(size_t) k].beats;

        const float x = area.getX() + (float) (before / total) * area.getWidth();
        const float w = (float) (chords[(size_t) i].beats / total) * area.getWidth();
        return { x + 2.0f, area.getY(), w - 4.0f, area.getHeight() };
    }

    int ChordStrip::cardAt (juce::Point<float> p) const
    {
        for (int i = 0; i < (int) chords.size(); ++i)
            if (cardBounds (i).contains (p))
                return i;
        return -1;
    }

    void ChordStrip::paint (juce::Graphics& g)
    {
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText (title, getLocalBounds().removeFromTop (16), juce::Justification::centredLeft);

        for (int i = 0; i < (int) chords.size(); ++i)
        {
            const auto& tc = chords[(size_t) i];
            auto r = cardBounds (i);

            g.setColour (tc.substituted ? theme::accent.withAlpha (0.16f) : theme::panelLight);
            g.fillRoundedRectangle (r, 5.0f);
            if (i == playing)
            {
                g.setColour (theme::sounding.withAlpha (0.22f));
                g.fillRoundedRectangle (r, 5.0f);
            }
            g.setColour (i == selected ? theme::sounding : (tc.substituted ? theme::accent : theme::panelLight.brighter (0.3f)));
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, i == selected ? 2.5f : 1.0f);

            const bool narrow = r.getWidth() < 64;
            g.setColour (theme::text);
            g.setFont (juce::FontOptions (narrow ? 13.0f : 18.0f, juce::Font::bold));
            if (ideaCards)
            {
                g.drawText (juce::String (chordNameInKey (tc.chord, key)) + "   " + juce::String (romanInKey (tc.chord, key)),
                            r.withHeight (r.getHeight() * 0.45f).translated (0, 2), juce::Justification::centred, true);
                g.setColour (theme::accent.withAlpha (0.9f));
                g.setFont (juce::FontOptions (11.0f));
                // "V in D minor: builds tension ...": the card shows the part after the colon.
                g.drawFittedText (juce::String (tc.reason).fromFirstOccurrenceOf (": ", false, false),
                                  r.withTrimmedTop (r.getHeight() * 0.45f).reduced (4.0f, 1.0f).toNearestInt(),
                                  juce::Justification::centredTop, 2, 1.0f);
                continue;
            }
            g.drawText (juce::String (chordNameInKey (tc.chord, key)), r.withHeight (r.getHeight() * 0.5f).translated (0, 4),
                        juce::Justification::centred, true);

            g.setColour (theme::textDim);
            g.setFont (juce::FontOptions (narrow ? 10.0f : 12.0f));
            g.drawText (juce::String (romanLabel (tc.chord, key)) + (narrow ? "" : "   " + juce::String (tc.beats, tc.beats == std::floor (tc.beats) ? 0 : 1) + " beats"),
                        r.withTrimmedTop (r.getHeight() * 0.5f).withHeight (r.getHeight() * 0.25f), juce::Justification::centred, true);

            if (tc.substituted && ! narrow)
            {
                g.setColour (theme::accent.withAlpha (0.9f));
                g.setFont (juce::FontOptions (10.5f));
                g.drawText (juce::String (tc.reason), r.withTrimmedTop (r.getHeight() * 0.72f).reduced (3, 0),
                            juce::Justification::centred, true);
            }
        }
    }

    int ChordStrip::edgeAt (juce::Point<float> p) const
    {
        if (onLengthsChanged == nullptr) return -1;
        for (int i = 0; i < (int) chords.size(); ++i)
        {
            const auto r = cardBounds (i);
            if (p.y >= r.getY() && p.y <= r.getBottom() && std::abs (p.x - (r.getRight() + 2.0f)) <= 5.0f)
                return i;
        }
        return -1;
    }

    void ChordStrip::mouseMove (const juce::MouseEvent& e)
    {
        const bool onEdge = edgeAt (e.position) >= 0;
        setMouseCursor (onEdge ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        if (const int card = onEdge ? -1 : cardAt (e.position); card != hovered)
        {
            hovered = card;
            if (onHover) onHover (card);
        }
    }

    void ChordStrip::mouseExit (const juce::MouseEvent&)
    {
        if (hovered < 0) return;
        hovered = -1;
        if (onHover) onHover (-1);
    }

    void ChordStrip::mouseDown (const juce::MouseEvent& e)
    {
        dragEdge = edgeAt (e.position);
        if (dragEdge >= 0)
        {
            dragStartBeats.clear();
            dragTotal = 0.0;
            for (auto& c : chords) { dragStartBeats.push_back (c.beats); dragTotal += c.beats; }
            const auto area = getLocalBounds().toFloat().withTrimmedTop (18.0f).reduced (2.0f);
            dragPxPerBeat = (float) (area.getWidth() / std::max (0.5, dragTotal));
            return;
        }
        if (onClick && e.getNumberOfClicks() < 2)   // the second click of a double-click is the double-click
            onClick (cardAt (e.position));
    }

    void ChordStrip::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragEdge < 0 || dragEdge >= (int) chords.size()) return;

        // Half-beat steps (Shift: quarter beats). Every chord keeps at least one step.
        const double step = e.mods.isShiftDown() ? 0.25 : 0.5;
        double delta = std::round (e.getDistanceFromDragStartX() / dragPxPerBeat / step) * step;
        const int i = dragEdge;
        const bool last = i + 1 >= (int) chords.size();
        delta = std::max (delta, step - dragStartBeats[(size_t) i]);
        if (! last) delta = std::min (delta, dragStartBeats[(size_t) i + 1] - step);

        chords[(size_t) i].beats = dragStartBeats[(size_t) i] + delta;
        if (! last) chords[(size_t) i + 1].beats = dragStartBeats[(size_t) i + 1] - delta;
        repaint();
    }

    void ChordStrip::mouseUp (const juce::MouseEvent&)
    {
        if (dragEdge < 0) return;
        dragEdge = -1;
        std::vector<double> beats;
        for (auto& c : chords) beats.push_back (c.beats);
        if (beats != dragStartBeats && onLengthsChanged)
            onLengthsChanged (beats);
        repaint();
    }

    void ChordStrip::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (const int i = cardAt (e.position); i >= 0 && onDoubleClick)
            onDoubleClick (i);
    }

    juce::String ChordStrip::getTooltip()
    {
        const int i = cardAt (getMouseXYRelative().toFloat());
        if (edgeAt (getMouseXYRelative().toFloat()) >= 0)
            return "Change the length\nDrag this line left or right to make the chord before it shorter or longer "
                   "(the next chord gets the rest). Half-beat steps; hold Shift for quarter beats.";
        if (i < 0)
            return title + "\nClick a chord to hear it, see its shape and list only its suggestions. "
                           "Click empty space to list all suggestions again.\n"
                           "Drag the line between two chords to change their lengths.";

        const auto& tc = chords[(size_t) i];
        if (ideaCards)
        {
            juce::String tip = juce::String (chordNameInKey (tc.chord, key)) + "\n" + juce::String (tc.reason)
                             + "\nNotes: " + notesOf (tc.chord, key.prefersFlats());
            for (const auto& sc : scalesForChord (tc.chord, key))
                tip << "\nSolo over it: " << scaleText (sc);
            return tip + "\n\nClick to hear it and see it on the fretboard. Double-click to use it.";
        }
        juce::String tip = juce::String (tc.chord.name (key.prefersFlats())) + "   (" + juce::String (romanLabel (tc.chord, key))
                         + " in " + juce::String (key.name()) + ")\n"
                         + "Notes: " + notesOf (tc.chord, key.prefersFlats()) + "\n"
                         + "Length: " + juce::String (tc.beats, 2) + " beats";
        if (tc.substituted)
            tip << "\nWhy: " << juce::String (tc.reason);
        tip << "\nPoint at it to see its shape. Click to hear it, show its voicing on the fretboard and list only its suggestions.";
        return tip;
    }

    // =======================================================================
    // ReharmPanel
    // =======================================================================
    ReharmPanel::ReharmPanel (GuitarLabProcessor& p, FretboardComponent& b, PianoComponent& pi)
        : proc (p), board (b), piano (pi)
    {
        auto label = [this] (juce::Label& l, const juce::String& text, const juce::String& tip)
        {
            l.setText (text, juce::dontSendNotification);
            l.setTooltip (tip);
            addAndMakeVisible (l);
        };

        label (inputLabel, "Progression", "Progression\n"
            "Type chords split by spaces, dashes, commas or bar lines.\n"
            "Roman numerals (in the key on the right): I V vi IV, ii7 V7 Imaj7, bVII, iv, V/V, viio7, iiø7\n"
            "Or chord names: C G Am F, Dm7 G7 Cmaj7, F#m7b5, Bb7#9, Esus4, C6/9, G13\n"
            "Slash chords (the bass note after /): C G/B Am C/G F. Other symbols work too: C7#11, Ebmaj7#11, G7alt.\n"
            "UPPER case numeral = major, lower case = minor.\n"
            "Lengths: each chord gets one bar (4 beats). Write C:2 for 2 beats (any length: G:1.5, F:8).\n"
            "Bar lines share a bar: | C G | Am | = C and G 2 beats each, Am 4 beats.\n"
            "You can also drag the line between two chord cards below.");
        input.setText (proc.reharmInput, juce::dontSendNotification);
        input.setTooltip (inputLabel.getTooltip());
        input.onReturnKey = [this] { parseInput(); };
        input.onFocusLost = [this] { if (input.getText() != proc.reharmInput) parseInput(); }; // leaving the tab must not reset the result
        addAndMakeVisible (input);

        label (keyLabel, "Key", "Key\nThe key of the song. Roman numerals are read in this key, and the engine uses it to decide "
                                "which chords are 'borrowed' or 'diatonic'.\nMinor keys use the natural minor scale.");
        for (int pc = 0; pc < 12; ++pc)
            keyRoot.addItem (juce::String (pitchClassName (pc, keyPrefersFlats (pc, false))), pc + 1);
        keyRoot.setSelectedId (proc.reharmKeyTonic + 1, juce::dontSendNotification);
        keyRoot.setTooltip (keyLabel.getTooltip());
        keyRoot.onChange = [this] { parseInput(); };
        addAndMakeVisible (keyRoot);

        keyMode.addItem ("Major", 1);
        keyMode.addItem ("Minor", 2);
        keyMode.setSelectedId (proc.reharmKeyMinor ? 2 : 1, juce::dontSendNotification);
        keyMode.setTooltip (keyLabel.getTooltip());
        keyMode.onChange = [this] { parseInput(); };
        addAndMakeVisible (keyMode);

        for (int k = 0; k < (int) SubKind::NumKinds; ++k)
        {
            auto* t = kindToggles.add (new juce::ToggleButton (juce::String (subKindName ((SubKind) k))));
            t->setToggleState (true, juce::dontSendNotification);
            t->setTooltip (juce::String (subKindDescription ((SubKind) k))
                           + "\n\nTick = 'Reharmonize' may use this kind of change. The suggestion list below is filtered the same way.");
            t->onClick = [this] { updateSuggestionHeader(); if (onHeightChanged) onHeightChanged(); };
            addAndMakeVisible (t);
        }

        label (amountLabel, "Amount", "Amount of change\n0% = keep every chord. 100% = try to change every chord.\n"
                                      "Each chord gets at most one change, chosen at random from the ticked kinds.");
        amount.setRange (0, 100, 1);
        amount.setValue (50, juce::dontSendNotification);
        amount.setTextValueSuffix (" %");
        amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 50, 20);
        amount.setTooltip (amountLabel.getTooltip());
        addAndMakeVisible (amount);

        theme::primary (reharmButton);
        reharmButton.setTooltip ("Reharmonize\nBuilds a new version of your progression using the ticked substitution kinds and the amount.\n"
                                 "Changed chords have a yellow border and show why they were chosen.");
        reharmButton.onClick = [this] { runReharm(); };
        addAndMakeVisible (reharmButton);

        newIdeaButton.setTooltip ("New idea\nSame settings, different random choices. Press it again and again until you like one.");
        newIdeaButton.onClick = [this] { ++seed; runReharm(); };
        addAndMakeVisible (newIdeaButton);

        resetButton.setTooltip ("Reset\nGoes back to your original progression.");
        resetButton.onClick = [this] { pushUndo(); result = original; revoice(); };
        addAndMakeVisible (resetButton);

        undoButton.setTooltip ("Undo\nGoes back one change: the progression, the key and the bottom row as they were before it. "
                               "Works for typing, Add chord, Remove last, Use it, Tonnetz walk, Reharmonize, New idea, Reset, "
                               "applied suggestions, dragged lengths and Next voicing. Press again to go back further.");
        undoButton.onClick = [this] { undo(); };
        undoButton.setEnabled (false);
        addAndMakeVisible (undoButton);

        // Voicing options
        label (spanLabel, "Hand stretch", "Hand stretch (frets)\nThe largest number of frets the voicing may cover. "
                                          "4 = normal hand. 5 = wide stretch. 3 = very compact shapes.");
        span.setRange (3, 6, 1);
        span.setValue (4, juce::dontSendNotification);
        span.setTextBoxStyle (juce::Slider::TextBoxRight, false, 34, 20);
        span.setTooltip (spanLabel.getTooltip());
        span.onValueChange = [this] { revoice(); };
        addAndMakeVisible (span);

        label (areaLabel, "Neck area", "Neck area (fret)\nWhere on the neck the voicings should stay. 0-3 = open position, "
                                       "5-9 = middle of the neck, 12+ = high up.\nThe engine then picks shapes that move as little as possible "
                                       "from chord to chord (voice leading).");
        area.setRange (0, 20, 1);
        area.setValue (3, juce::dontSendNotification);
        area.setTextBoxStyle (juce::Slider::TextBoxRight, false, 34, 20);
        area.setTooltip (areaLabel.getTooltip());
        area.onValueChange = [this] { revoice(); };
        addAndMakeVisible (area);

        rootBass.setToggleState (true, juce::dontSendNotification);
        rootBass.setTooltip ("Root in bass\nOn: the lowest note of every voicing is the chord's root (clear, solid sound).\n"
                             "Off: inversions are allowed too (smoother bass lines, more shapes).");
        rootBass.onClick = [this] { revoice(); };
        addAndMakeVisible (rootBass);

        openStrings.setToggleState (true, juce::dontSendNotification);
        openStrings.setTooltip ("Open strings\nOn: voicings may use open strings (only when the neck area includes the open position).\n"
                                "Off: only fretted notes, so every shape can be moved to other keys.");
        openStrings.onClick = [this] { revoice(); };
        addAndMakeVisible (openStrings);

        nextVoicingButton.setTooltip ("Next voicing\nShows another playable shape for the selected chord (in the bottom row). "
                                      "The new shape is used when you send the progression to the phrase.");
        nextVoicingButton.onClick = [this] { nextVoicing(); };
        addAndMakeVisible (nextVoicingButton);

        playButton.setTooltip ("Play / Stop\nPlays the bottom row over and over: each chord strummed with the shape shown, as long "
                               "as its card, at Guitar Lab's tempo (the Tempo of Play & Write). The card sounding is lit.\n"
                               "Press again to stop. Changing the chords while it plays is fine: it plays the new ones.");
        playButton.onClick = [this] { if (isTimerRunning()) stopPlaying(); else startPlaying(); };
        addAndMakeVisible (playButton);

        sendButton.setTooltip ("Send to phrase\nWrites the bottom row into the phrase of Play & Write as strummed chords "
                               "(one chord per card, with the shapes shown, as long as the cards), so it plays in your DAW and can "
                               "be exported as MIDI.\nThis REPLACES the notes in the phrase (Undo in Play & Write brings them back). "
                               "To keep them, use Add at cursor.");
        sendButton.onClick = [this] { sendToPhrase (false); };
        addAndMakeVisible (sendButton);

        sendAtCursorButton.setTooltip ("Add at cursor\nWrites the bottom row into the phrase of Play & Write at its yellow cursor, "
                                       "after what is already there: the notes in the phrase stay. The cursor moves to the end of "
                                       "the chords, and the phrase grows if needed.\nUndo in Play & Write takes it back.");
        sendAtCursorButton.onClick = [this] { sendToPhrase (true); };
        addAndMakeVisible (sendAtCursorButton);

        errorLabel.setColour (juce::Label::textColourId, theme::bad);
        addAndMakeVisible (errorLabel);

        originalStrip.title = "Your progression";
        originalStrip.onClick = [this] (int i) { selectCard (false, i); };
        originalStrip.onLengthsChanged = [this] (const std::vector<double>& beats)
        {
            // Same as typing the new lengths: the text is rewritten and read again.
            for (size_t i = 0; i < beats.size() && i < original.size(); ++i) original[i].beats = beats[i];
            input.setText (progressionToText (original, currentKey().prefersFlats()), juce::dontSendNotification);
            parseInput();
        };
        originalStrip.onHover = [this] (int i) { showHoverShape (false, i); };
        addAndMakeVisible (originalStrip);

        resultStrip.title = "Reharmonized (yellow = changed)";
        resultStrip.onClick = [this] (int i) { selectCard (true, i); };
        resultStrip.onLengthsChanged = [this] (const std::vector<double>& beats)
        {
            pushUndo();
            for (size_t i = 0; i < beats.size() && i < result.size(); ++i) result[i].beats = beats[i];
            revoice();
        };
        resultStrip.onHover = [this] (int i) { showHoverShape (true, i); };
        addAndMakeVisible (resultStrip);

        hoverShape.setInterceptsMouseClicks (false, false); // the mouse keeps moving over the cards below it
        addChildComponent (hoverShape);

        label (suggestionsLabel, "Single suggestions (double-click to apply to the bottom row)",
               "Suggestion list\nEvery single change the engine found for the bottom row, with a short reason.\n"
               "Double-click one (or select it and press 'Apply suggestion') to apply just that change.\n"
               "Only ticked kinds are listed.");
        suggestionList.setRowHeight (22);
        suggestionList.setColour (juce::ListBox::backgroundColourId, theme::panel);
        suggestionList.setTooltip (suggestionsLabel.getTooltip());
        addAndMakeVisible (suggestionList);

        showAllButton.setTooltip ("Show all\nThe list shows only the suggestions for the selected chord. "
                                  "Click to list the suggestions for every chord again.");
        showAllButton.onClick = [this] { selectCard (selectedInResult, -1); };
        addChildComponent (showAllButton);

        applyButton.setTooltip ("Apply suggestion\nApplies the selected suggestion to the bottom row.");
        applyButton.onClick = [this]
        {
            const int row = filterIndex() >= 0 ? chosenRow : suggestionList.getSelectedRow();
            if (row >= 0) applyRow (row);
        };
        addAndMakeVisible (applyButton);
        contextButton.setTooltip ("Play in context\nChoose a substitution first. Hear it once with the surrounding chords at your current tempo. The progression stays unchanged.");
        contextButton.onClick = [this]
        {
            if (playingContext) stopPlaying();
            else previewSuggestion (chosenRow, true);
        };
        addChildComponent (contextButton);
        subReason.setColour (juce::Label::textColourId, theme::textDim);
        addChildComponent (subReason);

        // Entering chords by playing them, and ideas for the next chord
        hearToggle.setTooltip ("Guitar notes\nOn: play the notes of a chord on your guitar ONE BY ONE; each note is collected (blue "
                               "rings), like Write mode's Vertical in Play & Write. Then press Add chord.\n"
                               "Meanwhile the tracker listens like Mono (one note at a time), so a note's overtones are not taken "
                               "for more notes. A wrong note: click it on the fretboard to take it away.");
        addAndMakeVisible (hearToggle);

        addChordButton.setTooltip ("Add chord\nAdds the collected notes as a chord to the end of the progression.\n"
                                   "Collect them by clicking frets (one per string; click a note again to take it away) or, with "
                                   "Guitar notes on, by playing them one by one on your guitar.\n"
                                   "The button shows the chord it will add.");
        addChordButton.onClick = [this] { addChord (chordToAdd()); };
        addAndMakeVisible (addChordButton);

        removeLastButton.setTooltip ("Remove last\nTakes the last chord off the end of the progression.");
        removeLastButton.onClick = [this] { removeLastChord(); };
        addAndMakeVisible (removeLastButton);

        theme::primary (recommendButton);
        recommendButton.setTooltip ("Recommend\nSuggests chords that could come next after your progression, each with the reason, "
                                    "and shows the key and the scales that fit.\n"
                                    "When the progression is chord names (not Roman numerals), the key boxes take the key your chords suggest.\n"
                                    "The ideas follow the progression as it grows: add one and the ideas for the chord after it appear.");
        recommendButton.onClick = [this] { ideaRound = 0; recommend(); };
        addAndMakeVisible (recommendButton);

        shuffleButton.setTooltip ("Shuffle\nDon't like these? Shows other chords that fit too. Press it again for more; "
                                  "now and then the best ones come back.\nSpice (next to it) sets how colourful they are.");

        shuffleButton.onClick = [this] { ++ideaRound; recommend(); };
        addAndMakeVisible (shuffleButton);

        useIdeaButton.setTooltip ("Use it\nAdds the idea you clicked to the end of your progression (double-clicking a card does the same).");
        useIdeaButton.onClick = [this]
        {
            if (ideaSelected >= 0 && ideaSelected < (int) ideas.size())
                addChord (chordNameInKey (ideas[(size_t) ideaSelected].chord, currentKey()));
        };
        addAndMakeVisible (useIdeaButton);

        label (spiceLabel, "Spice", spiceTooltip() + "\nOn the Tonnetz below it also lights up the triangles of that "
                                                     "colour: low = smooth (green), middle = surprising (orange), high = wild (red).");
        spice.setRange (0, 100, 1);
        spice.setValue (25, juce::dontSendNotification);
        spice.setTextValueSuffix (" %");
        spice.setTextBoxStyle (juce::Slider::TextBoxRight, false, 50, 20);
        spice.setTooltip (spiceLabel.getTooltip());
        spice.onValueChange = [this]
        {
            tonnetz.spice = spice.getValue() / 100.0;
            tonnetz.repaint();
            if (ideaRound > 0 && ! ideas.empty()) { makeIdeas(); updateView(); }
        };
        addAndMakeVisible (spice);

        for (int n : { 4, 6, 8, 12, 16 })
            walkLengthBox.addItem (juce::String (n) + " chords", n);
        walkLengthBox.setSelectedId (8, juce::dontSendNotification);
        walkLengthBox.setTooltip ("Walk length\nHow many chords the Tonnetz walk draws.");
        addAndMakeVisible (walkLengthBox);
        walkButton.setTooltip ("Tonnetz walk\nDraws a whole progression as a walk over the Tonnetz, starting on the home chord of "
                               "the key in the key boxes. Each chord is 1 to 3 steps from the one before; the last one leads "
                               "back to the first, so it loops.\nSpice sets the style: low = smooth steps that stay in the key "
                               "(pop), middle = surprising two-step moves (film), high = far jumps (N, S, H) and runs round the "
                               "hexatonic and octatonic cycles (mystery).\nPress again for another walk. It REPLACES the "
                               "progression above; the moves are listed in the key box.");
        walkButton.onClick = [this] { makeWalk(); };
        addAndMakeVisible (walkButton);

        ideaStrip.ideaCards = true;
        ideaStrip.onClick = [this] (int i) { selectIdea (i); };
        ideaStrip.onDoubleClick = [this] (int i)
        {
            if (i < (int) ideas.size())
                addChord (chordNameInKey (ideas[(size_t) i].chord, currentKey()));
        };
        addAndMakeVisible (ideaStrip);

        keyInfo.setFont (juce::FontOptions (13.5f));
        keyInfo.setJustificationType (juce::Justification::topLeft);
        keyInfo.setTooltip ("Key and scales\nThe key your chords suggest (with Roman numerals: the key in the key boxes), "
                            "the scales for soloing over the whole progression, and for each chord the scale that fits it best.");
        addAndMakeVisible (keyInfo);

        tonnetz.onClick = [this] (const Chord& c)
        {
            // The neck shows this chord now, not the card chosen before.
            selectCard (selectedInResult, -1);
            if (const auto found = findVoicings (c, proc.instrument, voicingOptions(), 1); ! found.empty())
            {
                shownVoicing = found.front();
                shownRoot = c.root;
                playVoicing (shownVoicing);
            }
            if (onDisplayChanged) onDisplayChanged();
        };
        tonnetz.onDoubleClick = [this] (const Chord& c) { addChord (chordNameInKey (c, currentKey())); };
        addAndMakeVisible (tonnetz);

        memory.remember (hearToggle, "hearGuitar");
        memory.remember (spice, "spice");
        memory.remember (walkLengthBox, "walkLength");
        memory.remember (amount, "amount");
        memory.remember (span, "stretch");
        memory.remember (area, "area");
        memory.remember (rootBass, "rootBass");
        memory.remember (openStrings, "openStrings");
        for (int k = 0; k < kindToggles.size(); ++k)
            memory.remember (*kindToggles[k], juce::Identifier ("kind" + juce::String (k)));
        refresh();
    }

    juce::String ReharmPanel::workKey() const
    {
        juce::StringArray tuning;
        for (auto n : proc.instrument.tuning()) tuning.add (juce::String (n));
        return input.getText() + "|" + juce::String (keyRoot.getSelectedId()) + "|" + juce::String (keyMode.getSelectedId())
             + "|" + tuning.joinIntoString (",");
    }

    // -----------------------------------------------------------------------
    Key ReharmPanel::currentKey() const
    {
        return { keyRoot.getSelectedId() - 1, keyMode.getSelectedId() == 2 };
    }

    VoicingOptions ReharmPanel::voicingOptions() const
    {
        VoicingOptions o;
        o.maxSpan = (int) span.getValue();
        o.rootInBass = rootBass.getToggleState();
        o.allowOpenStrings = openStrings.getToggleState();
        o.minFret = std::max (0, (int) area.getValue() - 3);
        o.maxFret = std::min (kNumFrets, (int) area.getValue() + 7);
        return o;
    }

    ReharmPanel::~ReharmPanel()
    {
        if (isTimerRunning())
            proc.allLiveNotesOff();
    }

    void ReharmPanel::pushUndo()
    {
        // The state before the change: the input as last read (the text box may already hold the new text).
        GuitarLabProcessor::PanelWork::ReharmState s { proc.reharmInput, proc.reharmKeyTonic, proc.reharmKeyMinor, result, voicings, voicingChoice };
        if (! undoStack.empty())
        {
            const auto& top = undoStack.back();
            auto sameChords = [] (const std::vector<TimedChord>& a, const std::vector<TimedChord>& b)
            {
                return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), [] (const TimedChord& x, const TimedChord& y)
                                                           { return x.chord == y.chord && x.beats == y.beats && x.substituted == y.substituted; });
            };
            if (top.input == s.input && top.keyTonic == s.keyTonic && top.keyMinor == s.keyMinor && sameChords (top.result, s.result)
                && top.voicings == s.voicings)
                return;   // nothing changed since the last one
        }
        undoStack.push_back (std::move (s));
        if (undoStack.size() > 100)
            undoStack.erase (undoStack.begin());
        undoButton.setEnabled (true);
    }

    void ReharmPanel::undo()
    {
        if (undoStack.empty())
            return;
        const auto s = undoStack.back();
        undoStack.pop_back();
        input.setText (s.input, juce::dontSendNotification);
        keyRoot.setSelectedId (s.keyTonic + 1, juce::dontSendNotification);
        keyMode.setSelectedId (s.keyMinor ? 2 : 1, juce::dontSendNotification);
        readOriginal();
        result = s.result;
        selectedIndex = -1;
        if (! ideas.empty())
            makeIdeas();   // the ideas follow the progression
        if (s.voicings.size() == result.size())
        {
            voicings = s.voicings;
            voicingChoice = s.voicingChoice;
            updateView();
        }
        else
            revoice();
    }

    void ReharmPanel::parseInput (bool undoable)
    {
        if (undoable)
            pushUndo();
        readOriginal();
        result = original;
        selectedIndex = -1;
        if (! ideas.empty())
            makeIdeas();   // the ideas follow the progression
        revoice();
    }

    void ReharmPanel::readOriginal()
    {
        proc.reharmInput    = input.getText();
        proc.reharmKeyTonic = keyRoot.getSelectedId() - 1;
        proc.reharmKeyMinor = keyMode.getSelectedId() == 2;

        std::string err;
        const auto chords = parseTimedProgression (input.getText().toStdString(), currentKey(), &err);
        errorLabel.setText (chords.empty() ? juce::String (err) : juce::String(), juce::dontSendNotification);

        original = chords;
    }

    void ReharmPanel::runReharm()
    {
        pushUndo();
        ReharmOptions o;
        for (int k = 0; k < (int) SubKind::NumKinds; ++k)
            o.enabled[k] = kindToggles[k]->getToggleState();
        o.amount = amount.getValue() / 100.0;
        o.seed = seed;

        result = reharmonize (original, currentKey(), o);
        selectedIndex = -1;
        revoice();
    }

    void ReharmPanel::revoice()
    {
        std::vector<Chord> chords;
        for (auto& tc : result) chords.push_back (tc.chord);

        voicings = voiceLead (chords, proc.instrument, voicingOptions(), (int) area.getValue());
        voicingChoice.assign (result.size(), -1);
        updateView();
    }

    void ReharmPanel::showHoverShape (bool resultRow, int index)
    {
        const auto& chords = resultRow ? result : original;
        Voicing v;
        if (index >= 0 && index < (int) chords.size())
        {
            if (resultRow && index < (int) voicings.size())
                v = voicings[(size_t) index];  // the voicing the bottom row really uses
            else if (auto found = findVoicings (chords[(size_t) index].chord, proc.instrument, voicingOptions(), 1); ! found.empty())
                v = found.front();
        }
        if (v.frets.empty())
        {
            hoverShape.setVisible (false);
            return;
        }

        hoverShape.shapes = { v };
        hoverShape.roots.clear();
        hoverShape.kinds.clear();
        hoverShape.inst = proc.instrument;
        hoverShape.root = chords[(size_t) index].chord.root;
        hoverShape.flats = currentKey().prefersFlats();

        // Next to the card: below the bottom row, above the top row (or the other way when there is no room).
        auto& strip = resultRow ? resultStrip : originalStrip;
        positionDiagram (getLocalArea (&strip, strip.cardArea (index)), resultRow);
    }

    void ReharmPanel::positionDiagram (juce::Rectangle<int> card, bool below)
    {
        const int w = ShapeGrid::kCardW * (int) hoverShape.shapes.size(), h = ShapeGrid::kCardH;
        int y = below ? card.getBottom() + 4 : card.getY() - h - 4;
        if (y < 0) y = card.getBottom() + 4;
        if (y + h > getHeight()) y = std::max (0, card.getY() - h - 4);
        hoverShape.setBounds (juce::jlimit (0, std::max (0, getWidth() - w), card.getCentreX() - w / 2), y, w, h);
        hoverShape.setVisible (true);
        hoverShape.toFront (false);
        hoverShape.repaint();
    }

    void ReharmPanel::updateView()
    {
        proc.work.reharmFor = workKey();
        hoverShape.setVisible (false);

        // Suggestions for the current bottom row.
        suggestions = findSuggestions (result, currentKey());

        originalStrip.chords = original;
        originalStrip.key = currentKey();
        resultStrip.chords = result;
        resultStrip.key = currentKey();
        originalStrip.selected = selectedInResult ? -1 : selectedIndex;
        resultStrip.selected   = selectedInResult ? selectedIndex : -1;
        ideaStrip.chords = ideas;
        ideaStrip.key = currentKey();
        ideaStrip.selected = ideaSelected;
        ideaStrip.title = ideas.empty() ? "Next chord ideas: press Recommend"
                                        : "Next chord ideas in " + juce::String (currentKey().name())
                                          + " - click to hear, double-click to add (Shuffle = other ideas)";
        tonnetz.path.clear();
        for (auto& tc : original) tonnetz.path.push_back (tc.chord);
        tonnetz.ideas.clear();
        for (auto& tc : ideas) tonnetz.ideas.push_back (tc.chord);
        tonnetz.key = currentKey();
        tonnetz.spice = spice.getValue() / 100.0;
        tonnetz.repaint();
        shuffleButton.setEnabled (! ideas.empty());
        useIdeaButton.setEnabled (ideaSelected >= 0);
        undoButton.setEnabled (! undoStack.empty());
        updateKeyInfo();

        if (selectedInResult && selectedIndex >= 0 && selectedIndex < (int) voicings.size())
        {
            shownVoicing = voicings[(size_t) selectedIndex];
            shownRoot = -1;
        }
        else if (selectedIndex < 0)
            shownVoicing = {};

        updateSuggestionHeader();
        repaint();
        if (onDisplayChanged) onDisplayChanged();
        if (onHeightChanged) onHeightChanged();
    }

    void ReharmPanel::selectCard (bool resultRow, int index)
    {
        selectedInResult = resultRow;
        selectedIndex = index;
        shownRoot = -1;
        if (ideaSelected >= 0)
        {
            ideaSelected = ideaStrip.selected = -1;
            useIdeaButton.setEnabled (false);
            ideaStrip.repaint();
            updateKeyInfo();
        }
        updateSuggestionHeader();
        if (onHeightChanged) onHeightChanged();

        if (index < 0)
        {
            shownVoicing = {};
            originalStrip.selected = resultStrip.selected = -1;
            originalStrip.repaint();
            resultStrip.repaint();
            if (onDisplayChanged) onDisplayChanged();
            return;
        }

        if (resultRow && index < (int) voicings.size())
            shownVoicing = voicings[(size_t) index];
        else if (! resultRow && index < (int) original.size())
        {
            auto found = findVoicings (original[(size_t) index].chord, proc.instrument, voicingOptions(), 1);
            shownVoicing = found.empty() ? Voicing{} : found.front();
        }

        originalStrip.selected = resultRow ? -1 : index;
        resultStrip.selected   = resultRow ? index : -1;
        originalStrip.repaint();
        resultStrip.repaint();

        playVoicing (shownVoicing);
        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::nextVoicing()
    {
        if (! selectedInResult || selectedIndex < 0 || selectedIndex >= (int) result.size())
            return;

        const auto alts = findVoicings (result[(size_t) selectedIndex].chord, proc.instrument, voicingOptions(), 16);
        if (alts.empty()) return;

        pushUndo();
        auto& choice = voicingChoice[(size_t) selectedIndex];
        choice = (choice + 1) % (int) alts.size();
        voicings[(size_t) selectedIndex] = alts[(size_t) choice];
        shownVoicing = voicings[(size_t) selectedIndex];
        shownRoot = -1;

        playVoicing (shownVoicing);
        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::playVoicing (const Voicing& v)
    {
        if (! preview.empty()) stopPlaying();
        proc.allLiveNotesOff(); // a new chord cuts off the one before
        for (int s = 0; s < (int) v.frets.size(); ++s)
            if (v.frets[(size_t) s] != kMuted)
                proc.liveNoteOn (s, v.frets[(size_t) s]);

        const int token = ++playToken;
        juce::Component::SafePointer<ReharmPanel> safe (this);
        const int strings = (int) v.frets.size();
        juce::Timer::callAfterDelay (1400, [safe, token, strings]
        {
            if (safe == nullptr || safe->playToken != token) return;
            for (int s = 0; s < strings; ++s)
                safe->proc.liveNoteOff (s);
        });
    }

    void ReharmPanel::sendToPhrase (bool atCursor)
    {
        if (result.empty() || onWriteToPhrase == nullptr) return;

        // Play & Write writes them (so its Undo can take them back).
        std::vector<std::pair<Voicing, double>> chords;
        for (size_t i = 0; i < result.size() && i < voicings.size(); ++i)
            chords.push_back ({ voicings[i], result[i].beats });
        onWriteToPhrase (chords, ! atCursor);
    }

    // -----------------------------------------------------------------------
    // Play: the bottom row, looped
    void ReharmPanel::startPlaying()
    {
        if (result.empty())
            return;
        ++playToken; // an earlier audition must not cut off this strum
        playStartMs = juce::Time::getMillisecondCounterHiRes();
        playingKey = -1;
        playButton.setButtonText ("Stop");
        startTimer (5);
        timerCallback();
    }

    void ReharmPanel::stopPlaying()
    {
        if (! isTimerRunning())
            return;
        stopTimer();
        preview.clear();
        playingContext = false;
        previewShapes.clear();
        previewTargets.clear();
        contextButton.setButtonText ("Play in context");
        proc.allLiveNotesOff();
        playingKey = -1;
        strumLeft.clear();
        resultStrip.playing = -1;
        resultStrip.repaint();
        playButton.setButtonText ("Play");
    }

    void ReharmPanel::visibilityChanged()
    {
        if (! isVisible())
            stopPlaying();   // another tab: the sound stops
    }

    void ReharmPanel::timerCallback()
    {
        const bool audition = ! preview.empty();
        const auto& sequence = audition ? preview : result;
        const auto& shapes = audition ? previewShapes : voicings;
        double total = 0.0;
        for (const auto& tc : sequence) total += tc.beats;
        if (sequence.empty() || shapes.size() != sequence.size() || total <= 0.0)
        {
            stopPlaying();
            return;
        }

        // Where the loop is now, in beats, and the card sounding there.
        const double now = juce::Time::getMillisecondCounterHiRes();
        const double bpm = proc.params.getRawParameterValue (ParamIDs::internalBpm)->load();
        const double beats = (now - playStartMs) / 60000.0 * std::max (20.0, bpm);
        const int loop = (int) std::floor (beats / total);
        if (audition && loop > 0) { stopPlaying(); return; }
        double at = beats - loop * total;
        int card = 0;
        while (card + 1 < (int) sequence.size() && at >= sequence[(size_t) card].beats)
            at -= sequence[(size_t) card++].beats;

        // A new chord: the one before stops, this one is strummed from the lowest string up, 15 ms a string.
        if (const int key = loop * 1000 + card; key != playingKey)
        {
            playingKey = key;
            proc.allLiveNotesOff();
            strumLeft.clear();
            const auto& v = shapes[(size_t) card];
            for (int s = (int) v.frets.size() - 1; s >= 0; --s)
                if (v.frets[(size_t) s] != kMuted) strumLeft.push_back ({ s, v.frets[(size_t) s] });
            chordStartMs = now;
            resultStrip.playing = audition ? previewTargets[(size_t) card] : card;
            resultStrip.repaint();
            // The neck shows the chord sounding now, and keeps it after Play or a preview ends.
            shownVoicing = v;
            shownRoot = sequence[(size_t) card].chord.root;
            if (onDisplayChanged) onDisplayChanged();
        }
        const int played = (int) shapes[(size_t) card].numPlayed() - (int) strumLeft.size();
        if (! strumLeft.empty() && now - chordStartMs >= played * 15.0)
        {
            proc.liveNoteOn (strumLeft.front().string, strumLeft.front().fret);
            strumLeft.erase (strumLeft.begin());
        }
    }

    std::vector<FretboardComponent::Mark> ReharmPanel::marks() const
    {
        std::vector<FretboardComponent::Mark> m;
        for (auto p : clicked)
            m.push_back ({ p, theme::chordTone, {}, false });

        const auto& chords = selectedInResult ? result : original;
        PitchClass root = 0;
        if (shownRoot >= 0)
            root = shownRoot;   // the last chord heard was not the chosen card or idea (Tonnetz click, Play)
        else if (ideaSelected >= 0 && ideaSelected < (int) ideas.size())
            root = ideas[(size_t) ideaSelected].chord.root;
        else if (selectedIndex >= 0 && selectedIndex < (int) chords.size())
            root = chords[(size_t) selectedIndex].chord.root;
        else
            return m;

        for (auto p : shownVoicing.positions())
        {
            if (! proc.instrument.isValid (p)) continue;
            const int interval = wrap12 (pitchClassOf (proc.instrument.noteAt (p)) - root);
            m.push_back ({ p, interval == 0 ? theme::root : theme::chordTone, degreeLabel (interval), true });
        }
        return m;
    }

    std::map<PitchClass, juce::Colour> ReharmPanel::chordLayer() const
    {
        std::map<PitchClass, juce::Colour> layer;
        const auto& chords = selectedInResult ? result : original;
        const bool idea = ideaSelected >= 0 && ideaSelected < (int) ideas.size();
        if (! idea && (selectedIndex < 0 || selectedIndex >= (int) chords.size()))
            return layer;

        const auto& c = idea ? ideas[(size_t) ideaSelected].chord : chords[(size_t) selectedIndex].chord;
        for (auto pc : c.pitchClasses())
            layer[pc] = pc == c.root ? theme::root : theme::chordTone;
        return layer;
    }

    void ReharmPanel::fretPressed (FretPos pos)
    {
        // Collect the note for "Add chord" (one per string; the same note again takes it away).
        if (auto same = std::find (clicked.begin(), clicked.end(), pos); same != clicked.end())
            clicked.erase (same);
        else
        {
            clicked.erase (std::remove_if (clicked.begin(), clicked.end(), [&] (FretPos p) { return p.string == pos.string; }), clicked.end());
            clicked.push_back (pos);
        }
        updateAddButton();

        proc.liveNoteOn (pos.string, pos.fret);
        liveString = pos.string;
    }

    void ReharmPanel::fretReleased()
    {
        proc.liveNoteOff (liveString);
        liveString = -1;
    }

    // -----------------------------------------------------------------------
    // Chords entered by playing, ideas for the next chord
    // -----------------------------------------------------------------------
    void ReharmPanel::guitarNote (int string, int fret, int movedFrom)
    {
        if (! hearToggle.getToggleState() || ! proc.instrument.isValid ({ string, fret }))
            return;

        const int pitch = proc.instrument.noteAt ({ string, fret });
        auto pitchOf = [this] (FretPos p) { return proc.instrument.noteAt (p); };
        // The tracker moved this note from another string: the same note, not a second one.
        if (movedFrom >= 0)
            clicked.erase (std::remove_if (clicked.begin(), clicked.end(), [&] (FretPos p) { return p.string == movedFrom && pitchOf (p) == pitch; }),
                           clicked.end());
        // The same note again (picked twice): nothing new.
        if (std::any_of (clicked.begin(), clicked.end(), [&] (FretPos p) { return pitchOf (p) == pitch; }))
            return;

        // The tracker only guesses the string: when it is taken, the same pitch on a free string (nearest fret),
        // like Write mode's Vertical. No free string: the new note replaces the one on that string.
        auto taken = [&] (int s) { return std::any_of (clicked.begin(), clicked.end(), [&] (FretPos p) { return p.string == s; }); };
        FretPos spot { string, fret };
        if (taken (string))
        {
            int nearest = 1000;
            for (auto p : proc.instrument.positionsOf (pitch))
                if (! taken (p.string) && std::abs (p.fret - fret) < nearest)
                {
                    spot = p;
                    nearest = std::abs (p.fret - fret);
                }
        }
        clicked.erase (std::remove_if (clicked.begin(), clicked.end(), [&] (FretPos p) { return p.string == spot.string; }), clicked.end());
        clicked.push_back (spot);

        updateAddButton();
        if (onDisplayChanged) onDisplayChanged();
    }

    std::string ReharmPanel::chordToAdd() const
    {
        std::vector<int> notes;
        for (auto p : clicked)
            if (proc.instrument.isValid (p))
                notes.push_back (proc.instrument.noteAt (p));
        return chordToken (notes, currentKey().prefersFlats());
    }

    void ReharmPanel::updateAddButton()
    {
        const auto chord = chordToAdd();
        addChordButton.setButtonText (chord.empty() ? juce::String ("Add chord") : "Add chord: " + juce::String (chord));
    }

    void ReharmPanel::addChord (const std::string& chord)
    {
        if (chord.empty())
            return;
        const auto text = input.getText().trim();
        input.setText (text + (text.isEmpty() ? "" : " ") + juce::String (chord), juce::dontSendNotification);
        clicked.clear();
        updateAddButton();
        parseInput();
        if (! ideas.empty())
        {
            ideaRound = 0;
            recommend();
        }
    }

    void ReharmPanel::makeWalk()
    {
        const Key key = currentKey();
        const auto walk = tonnetzWalk (key, walkLengthBox.getSelectedId(), spice.getValue() / 100.0, ++walkRound);
        juce::StringArray names;
        walkMoves = "Tonnetz walk (Spice " + juce::String ((int) spice.getValue()) + "%):  ";
        for (const auto& step : walk)
        {
            names.add (juce::String (chordNameInKey (step.chord, key)));
            if (! step.move.empty()) walkMoves << "  -" << juce::String (step.move) << "->  ";
            walkMoves << names[names.size() - 1];
        }
        walkInput = names.joinIntoString (" ");
        input.setText (walkInput, juce::dontSendNotification);
        clicked.clear();
        updateAddButton();
        ideas.clear();   // the old ideas were for the old chords (Recommend would also move the key boxes)
        ideaRound = 0;
        ideaSelected = -1;
        parseInput();
        updateKeyInfo();
    }

    void ReharmPanel::removeLastChord()
    {
        if (original.empty())
            return;
        auto rest = original;
        rest.pop_back();
        input.setText (progressionToText (rest, currentKey().prefersFlats()), juce::dontSendNotification);
        parseInput();
        if (! ideas.empty())
        {
            ideaRound = 0;
            recommend();
        }
    }

    bool ReharmPanel::typedNumerals() const
    {
        // Roman numerals start with I, V, i or v, maybe after b or # ("bVII"); chord names with a letter A-G.
        auto numeral = [] (char c) { return c == 'I' || c == 'V' || c == 'i' || c == 'v'; };
        return std::any_of (original.begin(), original.end(), [&] (const TimedChord& tc)
        {
            const auto& t = tc.text;
            return ! t.empty() && (numeral (t[0]) || ((t[0] == 'b' || t[0] == '#') && t.size() > 1 && numeral (t[1])));
        });
    }

    void ReharmPanel::followKey()
    {
        if (original.empty() || typedNumerals())
            return;
        std::vector<Chord> chords;
        for (auto& tc : original) chords.push_back (tc.chord);
        const auto key = guessKeys (chords).front().key;
        if (key.tonic == currentKey().tonic && key.minor == currentKey().minor)
            return;
        keyRoot.setSelectedId (key.tonic + 1, juce::dontSendNotification);
        keyMode.setSelectedId (key.minor ? 2 : 1, juce::dontSendNotification);
        readOriginal();   // keeps the key; chord names read the same in any key
    }

    void ReharmPanel::recommend()
    {
        followKey();
        makeIdeas();
        updateView();
    }

    void ReharmPanel::makeIdeas()
    {
        std::vector<Chord> chords;
        for (auto& tc : original) chords.push_back (tc.chord);
        ideas.clear();
        for (auto& idea : pickIdeas (nextChordIdeas (chords, currentKey()), 4, ideaRound, spice.getValue() / 100.0))
            ideas.push_back ({ idea.chord, 4.0, true, idea.reason, {} });
        ideaSelected = -1;
    }

    void ReharmPanel::selectIdea (int index)
    {
        if (index < 0 || index >= (int) ideas.size())
            return;
        selectCard (selectedInResult, -1);   // the cards above lose their selection
        ideaSelected = ideaStrip.selected = index;
        useIdeaButton.setEnabled (true);
        ideaStrip.repaint();

        const auto found = findVoicings (ideas[(size_t) index].chord, proc.instrument, voicingOptions(), 1);
        shownVoicing = found.empty() ? Voicing{} : found.front();
        playVoicing (shownVoicing);
        updateKeyInfo();
        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::updateKeyInfo()
    {
        juce::StringArray lines;
        std::vector<Chord> chords;
        for (auto& tc : original) chords.push_back (tc.chord);
        const Key key = currentKey();

        if (! chords.empty())
        {
            juce::String first = "Key: " + juce::String (key.name());
            if (! typedNumerals())
            {
                const auto guesses = guessKeys (chords);
                const auto& best = guesses.front().key;
                if (best.tonic == key.tonic && best.minor == key.minor)
                    first << " (from your chords" << (guesses[1].score >= guesses[0].score - 1.0 ? ", or " + juce::String (guesses[1].key.name()) : juce::String())
                          << ")";
                else
                    first << " (your chords suggest " << juce::String (best.name()) << ": press Recommend to use it)";
            }
            const auto keyScales = scalesForKey (key);
            first << ".   Solo over all of it: " << scaleText (keyScales[0]) << " or " << scaleText (keyScales[1]);
            lines.add (first);

            auto scaleLine = [&] (const juce::String& prefix, const Chord& c)
            {
                const auto scales = scalesForChord (c, key);
                if (scales.empty()) return;
                lines.add (prefix + juce::String (chordNameInKey (c, key)) + ":  " + scaleText (scales[0]) + "  - " + juce::String (scales[0].why)
                           + (scales.size() > 1 ? "   (or " + juce::String (scales[1].name) + ")" : juce::String()));
            };
            std::vector<Chord> done;
            for (auto& c : chords)
                if (std::find (done.begin(), done.end(), c) == done.end() && done.size() < 8)
                {
                    done.push_back (c);
                    scaleLine ({}, c);
                }
            if (ideaSelected >= 0 && ideaSelected < (int) ideas.size())
                scaleLine ("Idea ", ideas[(size_t) ideaSelected].chord);
        }

        if (walkMoves.isNotEmpty() && input.getText() == walkInput)
            lines.insert (0, walkMoves);
        keyInfo.setText (lines.joinIntoString ("\n"), juce::dontSendNotification);
        if (lines.size() != keyInfoLines)
        {
            keyInfoLines = lines.size();
            resized();
            if (onHeightChanged) onHeightChanged();
        }
    }

    void ReharmPanel::refresh()
    {
        input.setText (proc.reharmInput, juce::dontSendNotification);
        keyRoot.setSelectedId (proc.reharmKeyTonic + 1, juce::dontSendNotification);
        keyMode.setSelectedId (proc.reharmKeyMinor ? 2 : 1, juce::dontSendNotification);

        // The window was closed and opened again (same input, key and tuning): keep the result, the voicings
        // and the selection as they were. Otherwise start again from the typed progression.
        if (proc.work.reharmFor == workKey() && ! result.empty() && voicings.size() == result.size())
        {
            readOriginal();
            updateView();
        }
        else
            parseInput (false);
    }

    void ReharmPanel::restoreUi()
    {
        memory.restoreAll();
        refresh();
    }

    // -----------------------------------------------------------------------
    // Suggestion list (only ticked kinds)
    // -----------------------------------------------------------------------
    int ReharmPanel::filterIndex() const
    {
        if (selectedIndex < 0) return -1;
        if (selectedInResult) return selectedIndex < (int) result.size() ? selectedIndex : -1;
        if (selectedIndex >= (int) original.size()) return -1;

        // A chord in the top row: the bottom-row chord that sounds at the same beat.
        double start = 0.0;
        for (int k = 0; k < selectedIndex; ++k) start += original[(size_t) k].beats;
        double at = 0.0;
        for (int k = 0; k < (int) result.size(); ++k)
        {
            if (start < at + result[(size_t) k].beats - 1.0e-9) return k;
            at += result[(size_t) k].beats;
        }
        return -1;
    }

    bool ReharmPanel::isListed (const Suggestion& s) const
    {
        const int only = filterIndex();
        return kindToggles[(int) s.kind]->getToggleState() && (only < 0 || s.index == only);
    }

    const Suggestion* ReharmPanel::listedSuggestion (int row) const
    {
        if (row < 0) return nullptr;
        for (auto& s : suggestions)
            if (isListed (s) && row-- == 0)
                return &s;
        return nullptr;
    }

    void ReharmPanel::SubCard::paintButton (juce::Graphics& g, bool over, bool down)
    {
        auto r = getLocalBounds().toFloat().reduced (1);
        const bool active = getToggleState();
        g.setColour (active ? theme::accent.withAlpha (0.15f) : theme::panelLight.brighter (over ? 0.16f : 0.0f));
        g.fillRoundedRectangle (r, 6);
        g.setColour (active || down || hasKeyboardFocus (false) ? theme::accent : theme::outline);
        g.drawRoundedRectangle (r, 6, active ? 2.0f : 1.0f);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (getButtonText(), r.removeFromTop (34), juce::Justification::centred);
        g.setColour (theme::accent);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (kind, r, juce::Justification::centredTop);
    }

    int ReharmPanel::cardRows (int width) const
    {
        const int columns = std::max (1, width / 192);
        return (cardCount + columns - 1) / columns;
    }

    void ReharmPanel::updateSuggestionHeader()
    {
        if (! preview.empty()) stopPlaying();
        hoverShape.setVisible (false);
        chosenRow = -1;
        suggestionList.deselectAllRows();
        suggestionList.updateContent();
        suggestionList.repaint();
        const int only = filterIndex();
        const bool focused = only >= 0;
        showAllButton.setVisible (focused);
        suggestionList.setVisible (! focused);
        contextButton.setVisible (focused);
        contextButton.setEnabled (false);
        subReason.setVisible (focused);
        applyButton.setEnabled (! focused);
        suggestionsLabel.setText (focused ? "Substitutions for " + juce::String (chordNameInKey (result[(size_t) only].chord, currentKey()))
                                           + "   /   Chord " + juce::String (only + 1)
                                         : juce::String ("All suggestions (double-click to apply)"), juce::dontSendNotification);
        cardCount = focused ? getNumRows() : 0;
        // Reuse buttons so applying a change never destroys the button handling the double-click.
        while (subCards.size() < cardCount)
        {
            const int i = subCards.size();
            auto* b = subCards.add (new SubCard());
            b->hover = [this, i] (bool over) { hoverSuggestion (over ? i : -1); };
            b->onClick = [this, i] { previewSuggestion (i, false); };
            b->apply = [this, i] { applyRow (i); };
            b->setMouseCursor (juce::MouseCursor::PointingHandCursor);
            addChildComponent (b);
        }
        for (int i = 0; i < subCards.size(); ++i)
        {
            auto* b = subCards[i];
            b->setVisible (i < cardCount);
            if (i >= cardCount) continue;
            const auto& s = *listedSuggestion (i);
            juce::StringArray names;
            for (const auto& t : s.replacement) names.add (chordNameInKey (t.chord, currentKey()));
            b->setButtonText (names.joinIntoString ("  >  "));
            b->kind = (s.insertsBefore ? "Insert   /   " : "Replace   /   ") + juce::String (subKindName (s.kind));
            b->setToggleState (false, juce::dontSendNotification);
            b->setTooltip (getTooltipForRow (i) + " Click once to listen, then choose Play in context to hear the surrounding chords.");
            b->repaint();
        }
        hoverSuggestion (-1);
        resized();
    }

    void ReharmPanel::hoverSuggestion (int row)
    {
        hoverShape.setVisible (false);
        const auto* s = listedSuggestion (row >= 0 ? row : chosenRow);
        subReason.setText (s ? juce::String (s->explanation)
                             : juce::String (cardCount ? "Click to listen. Double-click to apply. Choose Play in context to hear the surrounding chords."
                                                       : "No substitutions for this chord. Try enabling more types above."), juce::dontSendNotification);
        if (row < 0 || ! s || s->replacement.empty()) return;
        std::vector<Chord> chords;
        for (const auto& t : s->replacement) chords.push_back (t.chord);
        hoverShape.shapes = voiceLead (chords, proc.instrument, voicingOptions(), (int) area.getValue());
        hoverShape.roots.clear();
        hoverShape.kinds.clear();
        for (const auto& chord : chords)
        {
            hoverShape.roots.push_back (chord.root);
            hoverShape.kinds.push_back (chordNameInKey (chord, currentKey()));
        }
        hoverShape.inst = proc.instrument;
        hoverShape.flats = currentKey().prefersFlats();
        positionDiagram (subCards[row]->getBounds(), false);
    }

    void ReharmPanel::previewSuggestion (int row, bool context)
    {
        const auto* s = listedSuggestion (row);
        if (! s || row < 0 || row >= cardCount || s->replacement.empty() || result.size() != voicings.size()) return;
        stopPlaying();
        chosenRow = row;
        for (int i = 0; i < cardCount; ++i)
            subCards[i]->setToggleState (row == i, juce::dontSendNotification);
        contextButton.setEnabled (true);
        applyButton.setEnabled (true);
        subReason.setText (s->explanation, juce::dontSendNotification);

        // Use the engine's beat lengths. An insertion before chord one belongs at the end of the loop.
        const auto changed = applySuggestion (result, *s);
        const int index = s->index, count = (int) result.size();
        const int first = s->insertsBefore && index == 0 ? count : index;
        const int n = (int) s->replacement.size();
        std::vector<Chord> chords;
        for (const auto& t : s->replacement) chords.push_back (t.chord);
        auto shapes = voiceLead (chords, proc.instrument, voicingOptions(), (int) area.getValue());
        auto append = [this] (const TimedChord& step, const Voicing& shape, int target)
        {
            preview.push_back (step);
            previewShapes.push_back (shape);
            previewTargets.push_back (target);
        };
        if (context && (index > 0 || s->insertsBefore))
            append (changed[(size_t) first - 1], voicings[(size_t) ((index + count - 1) % count)], (index + count - 1) % count);
        for (int i = 0; i < n; ++i)
            append (changed[(size_t) (first + i)], shapes[(size_t) i], index);
        const int next = index + (s->insertsBefore ? 0 : 1);
        if (context && next < count)
            append (result[(size_t) next], voicings[(size_t) next], next);
        playingContext = context;
        contextButton.setButtonText (context ? "Stop preview" : "Play in context");
        startPlaying();
    }

    int ReharmPanel::getNumRows()
    {
        int count = 0;
        for (auto& s : suggestions)
            if (isListed (s)) ++count;
        return count;
    }

    void ReharmPanel::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected)
    {
        const auto* s = listedSuggestion (row);
        if (s == nullptr) return;

        if (isSelected)
            g.fillAll (theme::accent.withAlpha (0.2f));

        g.setColour (theme::accent);
        g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        g.drawText ("Chord " + juce::String (s->index + 1) + "  " + juce::String (subKindName (s->kind)),
                    4, 0, 190, height, juce::Justification::centredLeft);

        g.setColour (theme::text);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText (juce::String (s->explanation), 196, 0, width - 200, height, juce::Justification::centredLeft, true);
    }

    void ReharmPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
    {
        applyRow (row);
    }

    void ReharmPanel::applyRow (int row)
    {
        const auto* s = listedSuggestion (row);
        if (s == nullptr) return;

        pushUndo();
        result = applySuggestion (result, *s);
        selectedIndex = -1;
        revoice();
    }

    juce::String ReharmPanel::getTooltipForRow (int row)
    {
        const auto* s = listedSuggestion (row);
        if (s == nullptr) return {};
        return juce::String (subKindName (s->kind)) + " on chord " + juce::String (s->index + 1) + "\n"
             + juce::String (s->explanation) + "\n\n" + juce::String (subKindDescription (s->kind))
             + "\n\nDouble-click to apply.";
    }

    int ReharmPanel::heightFor (int width)
    {
        // Same rows as resized(): margin, three rows of controls, the two chord rows, the list header, then every
        // suggestion (at least a few rows, so the empty list still looks like a list).
        const int suggestionsHeight = filterIndex() >= 0 ? cardRows (width - 12) * subHeight + 26
                                                        : std::max (6, getNumRows()) * suggestionList.getRowHeight() + 4;
        return 6 + 30 + (errorLabel.getText().isEmpty() ? 0 : 24) + 26 + 30 + 30 + kStripsHeight + 4 + kIdeasHeight + 4 + keyInfoLines * 17 + 4 + 4 + kTonnetzHeight + 4
             + 30 + suggestionsHeight + 6;
    }

    // -----------------------------------------------------------------------
    void ReharmPanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::background);
    }

    void ReharmPanel::resized()
    {
        auto r = getLocalBounds().reduced (6);
        auto row = [&r] (int h = 26) { auto x = r.removeFromTop (h); r.removeFromTop (4); return x; };
        auto put = [] (juce::Rectangle<int>& x, juce::Component& c, int w) { c.setBounds (x.removeFromLeft (w)); x.removeFromLeft (4); };

        auto a = row();
        put (a, inputLabel, 80);
        put (a, input, juce::jmin (430, r.getWidth() - 830));
        put (a, keyLabel, 30);
        put (a, keyRoot, 70);
        put (a, keyMode, 80);
        put (a, amountLabel, 56);
        put (a, amount, 170);
        put (a, reharmButton, 100);
        put (a, newIdeaButton, 80);
        put (a, resetButton, 60);
        put (a, undoButton, 56);
        errorLabel.setBounds (errorLabel.getText().isEmpty() ? juce::Rectangle<int>() : row (20));

        auto b = row (22);
        const int kindWidth = juce::jmin (150, b.getWidth() / kindToggles.size() - 4);
        for (auto* t : kindToggles)
            put (b, *t, kindWidth);

        auto c = row();
        put (c, spanLabel, 86);   put (c, span, 120);
        put (c, areaLabel, 70);   put (c, area, r.getWidth() < 1120 ? 120 : 160);
        put (c, rootBass, 110);
        put (c, openStrings, 110);
        put (c, nextVoicingButton, 100);
        c.removeFromLeft (12);
        put (c, playButton, 64);
        put (c, sendButton, 120);
        put (c, sendAtCursorButton, 110);

        auto d = row();
        put (d, hearToggle, 104);
        put (d, addChordButton, 150);
        put (d, removeLastButton, 96);
        d.removeFromLeft (r.getWidth() < 1110 ? 4 : 20);
        put (d, recommendButton, 110);
        put (d, shuffleButton, 76);
        put (d, useIdeaButton, 70);
        put (d, spiceLabel, 44);
        put (d, spice, 170);
        d.removeFromLeft (r.getWidth() < 1110 ? 4 : 16);
        put (d, walkLengthBox, 96);
        put (d, walkButton, 104);

        auto strips = r.removeFromTop (kStripsHeight);
        originalStrip.setBounds (strips.removeFromTop (strips.getHeight() / 2));
        resultStrip.setBounds (strips);
        r.removeFromTop (4);
        const bool focused = filterIndex() >= 0;
        auto layoutHeader = [&]
        {
            auto header = row();
            applyButton.setBounds (header.removeFromRight (134));
            if (focused)
            {
                header.removeFromRight (4);
                contextButton.setBounds (header.removeFromRight (134));
                header.removeFromRight (4);
                showAllButton.setBounds (header.removeFromRight (84));
            }
            suggestionsLabel.setBounds (header);
        };
        if (focused)
        {
            layoutHeader();
            const int rows = cardRows (r.getWidth());
            const int columns = std::max (1, std::min (cardCount, r.getWidth() / 192));
            auto grid = r.removeFromTop (rows * subHeight);
            const int w = std::min (320, grid.getWidth() / columns);
            for (int i = 0; i < cardCount; ++i)
                subCards[i]->setBounds (grid.getX() + i % columns * w, grid.getY() + i / columns * subHeight, w - 4, subHeight - 4);
            subReason.setBounds (row (22));
        }
        ideaStrip.setBounds (r.removeFromTop (kIdeasHeight));
        r.removeFromTop (4);
        keyInfo.setBounds (r.removeFromTop (keyInfoLines * 17 + 4));
        r.removeFromTop (4);
        tonnetz.setBounds (r.removeFromTop (kTonnetzHeight));
        r.removeFromTop (4);

        if (! focused)
        {
            layoutHeader();
            suggestionList.setBounds (r);
        }
    }
}
