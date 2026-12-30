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

        // The chord these notes make, as the progression box reads it ("Am", "G7"; a power chord counts as major). Notes
        // that have no chord name: the notes, the lowest first ("C.E.F#"). Empty for one note only.
        std::string chordToken (const std::vector<int>& notes, bool flats)
        {
            const auto names = nameChord (notes, flats);
            const auto token = names.empty() ? std::string() : chordsForReharm ({ ChordSpan { 0.0, 4.0, names.front().name, {} } });
            if (names.empty() || parseTimedProgression (token, {}).size() == 1) return token;

            auto sorted = notes;
            std::sort (sorted.begin(), sorted.end());
            std::vector<PitchClass> different;
            for (int n : sorted)
                if (std::find (different.begin(), different.end(), pitchClassOf (n)) == different.end()) different.push_back (pitchClassOf (n));
            std::string text;
            for (auto pc : different) text += (text.empty() ? "" : ".") + pitchClassName (pc, flats);
            return text;
        }

        // GuitarLabProcessor::reharmShapes
        juce::String shapesText (const std::vector<TimedChord>& chords)
        {
            juce::StringArray all;
            for (const auto& tc : chords)
            {
                juce::StringArray frets, entered;
                for (int f : tc.frets) frets.add (juce::String (f));
                for (int f : tc.entered) entered.add (juce::String (f));
                all.add (frets.joinIntoString (",") + (entered.isEmpty() ? "" : "/" + entered.joinIntoString (",")));
            }
            return all.joinIntoString ("|");
        }

        void copyShape (TimedChord& to, const TimedChord& from)
        {
            to.frets = from.frets;
            to.entered = from.entered;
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

        const double before = startOf (i);

        const float x = area.getX() + (float) (before / total) * area.getWidth();
        const float w = (float) (chords[(size_t) i].beats / total) * area.getWidth();
        return { x + 2.0f, area.getY(), w - 4.0f, area.getHeight() };
    }

    double ChordStrip::placeOf (int i) const
    {
        double before = 0;
        for (int k = 0; k < i; ++k) before += chords[(size_t) k].beats;
        return before;
    }

    double ChordStrip::startOf (int i) const
    {
        if (i == moving) return movingStart;
        if (slides.size() != chords.size()) return placeOf (i);
        // Ease in and out (slow start, slow end) from where it was to its new place.
        const auto& s = slides[(size_t) i];
        const double t = juce::jlimit (0.0, 1.0, (juce::Time::getMillisecondCounterHiRes() - s.start) / kSlideMs);
        if (t >= 1.0 && moving < 0) return placeOf (i);
        const double eased = t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow (-2.0 * t + 2.0, 3.0) / 2.0;
        return s.from + (s.to - s.from) * eased;
    }

    std::vector<double> ChordStrip::starts() const
    {
        std::vector<double> out;
        for (int i = 0; i < (int) chords.size(); ++i) out.push_back (startOf (i));
        return out;
    }

    void ChordStrip::slideFrom (std::vector<double> from)
    {
        slides.clear();
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (from.size() == chords.size())
            for (int i = 0; i < (int) chords.size(); ++i) slides.push_back ({ from[(size_t) i], placeOf (i), now });
        repaint();
    }

    bool ChordStrip::sliding() const
    {
        // A little longer than the slide: the last picture shows every card in its place.
        const double now = juce::Time::getMillisecondCounterHiRes();
        return moving >= 0 || std::any_of (slides.begin(), slides.end(), [now] (const Slide& s) { return now - s.start < kSlideMs + 100.0; });
    }

    int ChordStrip::dropPlace() const
    {
        // The gap between the other cards that is nearest to the dragged card's left edge.
        int best = 0, place = 0;
        double before = 0.0, distance = std::abs (movingStart);
        for (int i = 0; i < (int) chords.size(); ++i)
        {
            if (i == moving) continue;
            before += chords[(size_t) i].beats;
            ++place;
            if (std::abs (movingStart - before) < distance) { distance = std::abs (movingStart - before); best = place; }
        }
        return best;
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

        std::vector<int> order;     // the dragged card is drawn last, over the others
        for (int i = 0; i < (int) chords.size(); ++i) if (i != moving) order.push_back (i);
        if (moving >= 0 && moving < (int) chords.size()) order.push_back (moving);
        const bool moves = sliding();
        for (int i : order)
        {
            const auto& tc = chords[(size_t) i];
            auto r = cardBounds (i);

            if (moves)   // cards pass over each other: nothing shines through
            {
                g.setColour (i == moving ? theme::panelLight : theme::background);
                g.fillRoundedRectangle (r, 5.0f);
            }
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
        held = -1;
        if (e.mods.isPopupMenu() && onRightClick)
        {
            dragEdge = -1;
            if (const int i = cardAt (e.position); i >= 0) onRightClick (i);
            return;
        }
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
        held = cardAt (e.position);
        if (onClick && e.getNumberOfClicks() < 2)   // the second click of a double-click is the double-click
            onClick (cardAt (e.position));
    }

    void ChordStrip::mouseDrag (const juce::MouseEvent& e)
    {
        const int count = (int) chords.size();
        if (held >= 0 && held < count && count > 1 && onReorder && (moving >= 0 || e.getDistanceFromDragStart() >= 5))
        {
            double total = 0.0;
            for (auto& tc : chords) total += tc.beats;
            const double perPx = total / std::max (1.0f, (float) getWidth() - 4.0f);
            if (moving < 0)
            {
                hovered = -1;
                if (onHover) onHover (-1);
                const double now = juce::Time::getMillisecondCounterHiRes();
                movingStart = startOf (held);
                slides.clear();
                for (int i = 0; i < count; ++i) slides.push_back ({ placeOf (i), placeOf (i), now - kSlideMs });
                grab = e.getMouseDownX() * perPx - movingStart;   // keep the spot of the card that was taken
                moving = held;
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            }
            // It follows the mouse (a little past the ends at most); the others make room.
            const double own = chords[(size_t) moving].beats, past = own * 0.3;
            movingStart = juce::jlimit (-past, total - own + past, e.position.x * perPx - grab);
            const int target = dropPlace();
            double at = 0.0;
            for (int i = 0, place = 0; i < count; ++i)
            {
                if (i == moving) continue;
                if (place++ == target) at += own;
                if (std::abs (slides[(size_t) i].to - at) > 1.0e-6)
                    slides[(size_t) i] = { startOf (i), at, juce::Time::getMillisecondCounterHiRes() };   // from where it is now
                at += chords[(size_t) i].beats;
            }
            repaint();
            return;
        }
        if (dragEdge < 0 || dragEdge >= count) return;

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
        held = -1;
        if (moving >= 0)
        {
            // The new order starts from where every card is now and eases into place.
            const int from = moving, to = dropPlace();
            auto now = starts();
            const double own = now[(size_t) from];
            now.erase (now.begin() + from);
            now.insert (now.begin() + to, own);
            moving = -1;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (from != to) onReorder (from, to);
            slideFrom (now);
            return;
        }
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
        if (e.mods.isPopupMenu() && onRightClick) return;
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
            return title + "\nLeft click a chord to hear it, to replace it or to insert a chord after it. Right click = delete it.\n"
                           "Drag a chord left or right to move it. Drag the line between two chords to change their lengths.";

        const auto& tc = chords[(size_t) i];
        if (ideaCards)
        {
            juce::String tip = juce::String (chordNameInKey (tc.chord, key)) + "\n" + juce::String (tc.reason)
                             + "\nNotes: " + notesOf (tc.chord, key.prefersFlats());
            for (const auto& sc : scalesForChord (tc.chord, key))
                tip << "\nSolo over it: " << scaleText (sc);
            return tip + (onRightClick ? "\n\nRight click = hear it and see it on the fretboard. Left click = add it to the end of your chords."
                                       : "\n\nClick to hear it and see it on the fretboard. Double-click to use it.");
        }
        juce::String tip = juce::String (tc.chord.name (key.prefersFlats())) + "   (" + juce::String (romanLabel (tc.chord, key))
                         + " in " + juce::String (key.name()) + ")\n"
                         + "Notes: " + notesOf (tc.chord, key.prefersFlats()) + "\n"
                         + "Length: " + juce::String (tc.beats, 2) + " beats";
        if (tc.substituted)
            tip << "\nWhy: " << juce::String (tc.reason);
        tip << "\nPoint at it to see its shape.\nLeft click = hear it, replace it, or insert a chord after it.\nRight click = delete it.\nDrag = move it to another place.";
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

        setWantsKeyboardFocus (true);
        label (inputLabel, "Chords", "Chords\n"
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
                           + "\n\nOn = 'Reharmonize' may use this kind of change, and it is among the cards when you click a chord.");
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
        reharmButton.setTooltip ("Reharmonize\nBuilds a new version of your chords in the row New chords. Press it again for another "
                                 "version, until you like one.\nChanged chords have a yellow border and show why they were chosen.\n"
                                 "How much changes, and which kinds of change are used: in the group Change.");
        reharmButton.onClick = [this] { runReharm(); };
        addAndMakeVisible (reharmButton);

        resetButton.setTooltip ("Reset\nPuts your own chords back in the row New chords.");
        resetButton.onClick = [this] { pushUndo(); result = original; revoice(); };
        addAndMakeVisible (resetButton);

        undoButton.setTooltip ("Undo\nGoes back one change: the progression, the key and the bottom row as they were before it. "
                               "Works for typing, replaced, inserted and removed chords, Reharmonize, Reset, dragged lengths, "
                               "added, moved and deleted chords, other fingerings and Tonnetz walk. Press again to go back further.");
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


        theme::primary (playButton);
        playButton.getProperties().set ("look", "round");   // the same button as in Play & Write
        playButton.setTooltip ("Play / Stop\nPlays the bottom row over and over (also: Space): each chord strummed with the shape shown, as long "
                               "as its card, at Guitar Lab's tempo (the Tempo of Play & Write). The card sounding is lit.\n"
                               "Press again to stop. It also stops when you listen to a chord or a card, or choose notes on the neck with Shift.\n"
                               "Changing the chords while it plays is fine: it plays the new ones.");
        playButton.onClick = [this] { togglePlay(); };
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

        originalStrip.title = "Your chords";
        originalStrip.onClick = [this] (int i) { selectCard (false, i); hearCard (false, i); };
        originalStrip.onReorder = [this] (int from, int to) { moveChord (false, from, to); };
        resultStrip.onReorder = [this] (int from, int to) { moveChord (true, from, to); };
        originalStrip.onRightClick = [this] (int i) { removeChord (false, i); };
        originalStrip.onLengthsChanged = [this] (const std::vector<double>& beats)
        {
            // Same as typing the new lengths: the text is rewritten and read again.
            for (size_t i = 0; i < beats.size() && i < original.size(); ++i) original[i].beats = beats[i];
            input.setText (progressionToText (original, currentKey().prefersFlats()), juce::dontSendNotification);
            parseInput();
        };
        originalStrip.onHover = [this] (int i) { showHoverShape (false, i); };
        addAndMakeVisible (originalStrip);

        resultStrip.title = "New chords (yellow = changed)";
        resultStrip.onClick = [this] (int i) { selectCard (true, i); hearCard (true, i); };
        resultStrip.onRightClick = [this] (int i) { removeChord (true, i); };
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

        label (suggestionsLabel, "All changes",
               "All changes\nEvery single change found for the row New chords, with a short reason.\n"
               "Left click = use it (the same as clicking the chord and then the card). Right click = hear the chord.\n"
               "Only the kinds of change that are on are listed.");
        suggestionList.setRowHeight (22);
        suggestionList.setColour (juce::ListBox::backgroundColourId, theme::panel);
        suggestionList.setTooltip (suggestionsLabel.getTooltip());
        addAndMakeVisible (suggestionList);

        // A chord is clicked: the cards of what can take its place, and of what can come after it
        label (hintLabel, "Left click a chord to hear it, to replace it or to insert a chord after it. Right click = delete it. Drag = move it.",
               "Replace or insert\nLeft click a chord in one of the two rows. Cards appear here: chords that can take its place, and "
               "chords that can come after it. Right click a card to hear it, left click to use it.");
        const juce::String cardTip = "\nRight click a card = hear the chord, nothing changes. Left click = use it. Left click the same card again "
                                     "to take it back, or another card to use that one instead.\nPoint at a card to see its shape and why it works.";
        label (insteadLabel, {}, "Instead of this chord\nChords that can take the place of the chord you clicked." + cardTip);
        label (afterLabel, {}, "After this chord\nChords that can come after the chord you clicked, one at a time. A new chord is "
                               "as long as the chord you clicked. The other chords keep their lengths."
                               + cardTip + "\nTo insert one more: click the new chord first.");
        for (auto* l : { &insteadLabel, &afterLabel, &changeHeading, &sendHeading, &shapesHeading, &nextHeading, &tonnetzHeading, &suggestionsLabel })
            l->setFont (juce::FontOptions (14.0f, juce::Font::bold));
        label (shapeLabel, {}, "Shape of this chord\nWays to play the chord, the easiest first: open chords, then barre chords, then small stretches.\n"
                               "For a chord you added from the neck: first Your fingering, then Suggested, the shape most guitarists use at that place.\n"
                               "Right click a diagram = hear it. Left click = use it (the yellow one is in use). The Shapes settings below choose where on the neck "
                               "and how far your hand stretches.");
        shapeLabel.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        shapeCards.onClick = [this] (int i) { useShape (i); };
        shapeCards.onRightClick = [this] (int i)
        {
            if (const int at = filterIndex(); at >= 0 && at < (int) result.size()) hear (shapeCards.shapes[(size_t) i], result[(size_t) at].chord.root);
        };
        addChildComponent (shapeCards);
        for (auto* own : { &ownReplace, &ownInsert })
        {
            const bool insert = own == &ownInsert;
            own->setTextToShowWhenEmpty ("or type one, then Enter", theme::textDim);
            own->setTooltip (juce::String (insert ? "Insert your own chord\nType any chord and press Enter: it comes after the chord you clicked."
                                                  : "Replace with your own chord\nType any chord and press Enter: it takes the place of the chord you clicked.")
                             + "\nOne chord, as a name (Am7, G/B) or a Roman numeral (V7).");
            own->onReturnKey = [this, insert] { useOwnChord (insert); };
            own->onEscapeKey = [own] { own->clear(); };
            addChildComponent (*own);
        }

        contextButton.setTooltip ("Play in context\nPlays the chord you clicked once with the chords around it, at your current tempo.");
        contextButton.onClick = [this]
        {
            if (playingContext) stopPlaying();
            else if (const int at = filterIndex(); at >= 0) playAround (at);
        };
        addChildComponent (contextButton);
        subReason.setColour (juce::Label::textColourId, theme::textDim);
        addChildComponent (subReason);

        // Entering chords by playing them, and ideas for the next chord
        hearToggle.setTooltip ("Guitar notes\nOn: play the notes of a chord on your guitar ONE BY ONE; each note is collected (blue "
                               "rings), like Write mode's Vertical in Play & Write. Then press Enter.\n"
                               "Meanwhile the tracker listens like Mono (one note at a time), so a note's overtones are not taken "
                               "for more notes. A wrong note: click it on the fretboard to take it away.");
        hearToggle.onClick = [this]
        {
            clicked.clear();
            slid.clear();
            updateCollected();
            if (isShowing()) grabKeyboardFocus();   // for Enter (a button with the focus would take it)
            if (onDisplayChanged) onDisplayChanged();
        };
        addAndMakeVisible (hearToggle);

        label (collectLabel, {}, "Add a chord from the neck\nHold Shift and click the notes of a chord (one per string, blue rings; click one again to take it "
                                 "away). Let go of Shift: the chord comes at the end of your chords.\n"
                                 "Hold Shift and DRAG a note along the string: it slides. Then two chords are added: the first one, and the one "
                                 "the notes make where the slide ends (when that is another chord).\n"
                                 "The chord keeps exactly the strings and frets you clicked. Notes without a chord name work too: the card shows "
                                 "the notes, like C.E.F#. Click the chord to see the shape most guitarists use there (Suggested), and more.\n"
                                 "With Guitar notes on: play the notes, then press Enter.");
        updateCollected();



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
        ideaStrip.onRightClick = [this] (int i) { selectIdea (i); };
        ideaStrip.onClick = [this] (int i)
        {
            if (i >= 0 && i < (int) ideas.size())
                addChord (chordNameInKey (ideas[(size_t) i].chord, currentKey()));
        };
        addAndMakeVisible (ideaStrip);

        keyInfo.setFont (juce::FontOptions (13.5f));
        keyInfo.setJustificationType (juce::Justification::topLeft);
        keyInfo.setTooltip ("Key and scales\nThe key your chords suggest (with Roman numerals: the key in the key boxes), "
                            "the scales for soloing over the whole progression, and for each chord the scale that fits it best.");
        addAndMakeVisible (keyInfo);

        tonnetz.onRightClick = [this] (const Chord& c)
        {
            if (const auto found = findVoicings (c, proc.instrument, voicingOptions(), 1); ! found.empty())
                hear (found.front(), c.root);
        };
        tonnetz.onClick = [this] (const Chord& c) { addChord (chordNameInKey (c, currentKey())); };
        addAndMakeVisible (tonnetz);

        label (changeHeading, "Change", "Change\nHow much Reharmonize changes, and which kinds of change it may use (the switches below).");
        label (sendHeading, "Send", "Send\nAnother way to send the chords to Play & Write.");
        label (shapesHeading, "Shapes", "Shapes\nHow the shapes on the neck are chosen, for every chord of this tab.");
        label (nextHeading, "Next chord", "Next chord\nMake your chords longer: play a chord on the neck or the guitar, or take an idea.");
        label (tonnetzHeading, "Tonnetz", "Tonnetz\nA map of chords: chords that lie close together sound smooth one after the other.");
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
        o.easyFirst = true;   // owner's wish: open chords and small stretches first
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
        proc.rememberStep (3);   // the Reharm Lab's place in the tab row
        undoButton.setEnabled (true);
    }

    void ReharmPanel::undo()
    {
        if (onUndo) onUndo();
    }

    void ReharmPanel::restore (const GuitarLabProcessor::PanelWork::ReharmState& s)
    {
        input.setText (s.input, juce::dontSendNotification);
        proc.reharmInput  = s.input;
        proc.reharmShapes = s.shapes;
        keyRoot.setSelectedId (s.keyTonic + 1, juce::dontSendNotification);
        keyMode.setSelectedId (s.keyMinor ? 2 : 1, juce::dontSendNotification);
        readOriginal();
        // Undo while cards are being compared: the same chord stays chosen, so its cards stay.
        const int keep = trial.index;
        trial = {};
        result = s.result;
        selectedInResult = true;
        selectedIndex = keep < (int) result.size() ? keep : -1;
        if (! ideas.empty())
            makeIdeas();   // the ideas follow the progression
        if (s.voicings.size() == result.size())
        {
            voicings = s.voicings;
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
        const bool sameText = input.getText() == proc.reharmInput;
        proc.reharmInput    = input.getText();
        proc.reharmKeyTonic = keyRoot.getSelectedId() - 1;
        proc.reharmKeyMinor = keyMode.getSelectedId() == 2;

        std::string err;
        auto chords = parseTimedProgression (input.getText().toStdString(), currentKey(), &err);
        errorLabel.setText (chords.empty() ? juce::String (err) : juce::String(), juce::dontSendNotification);

        // The fingerings stay with their chords: the saved ones, or (the text was changed) from both ends as far as
        // the chords are the same.
        if (sameText)
        {
            const auto shapes = juce::StringArray::fromTokens (proc.reharmShapes, "|", "");
            for (int i = 0; i < shapes.size() && i < (int) chords.size(); ++i)
            {
                for (const auto& fret : juce::StringArray::fromTokens (shapes[i].upToFirstOccurrenceOf ("/", false, false), ",", ""))
                    chords[(size_t) i].frets.push_back (fret.getIntValue());
                for (const auto& fret : juce::StringArray::fromTokens (shapes[i].fromFirstOccurrenceOf ("/", false, false), ",", ""))
                    chords[(size_t) i].entered.push_back (fret.getIntValue());
            }
        }
        else
        {
            const size_t both = std::min (chords.size(), original.size());
            size_t front = 0;
            for (; front < both && chords[front].chord == original[front].chord; ++front) copyShape (chords[front], original[front]);
            for (size_t k = 1; k <= both - front; ++k)
            {
                const auto& old = original[original.size() - k];
                auto& now = chords[chords.size() - k];
                if (! (now.chord == old.chord)) break;
                copyShape (now, old);
            }
        }
        original = chords;
        for (size_t i = 0; i < original.size(); ++i) original[i].from = (int) i;
        proc.reharmShapes = shapesText (original);
    }

    void ReharmPanel::runReharm()
    {
        pushUndo();
        ReharmOptions o;
        for (int k = 0; k < (int) SubKind::NumKinds; ++k)
            o.enabled[k] = kindToggles[k]->getToggleState();
        o.amount = amount.getValue() / 100.0;

        // Every press brings another version (when there is one).
        auto same = [] (const TimedChord& a, const TimedChord& b) { return a.chord == b.chord && a.beats == b.beats; };
        const auto before = result;
        for (int tries = 0; tries < 12; ++tries)
        {
            o.seed = ++seed;
            result = reharmonize (original, currentKey(), o);
            if (! std::equal (result.begin(), result.end(), before.begin(), before.end(), same)) break;
        }
        selectedIndex = -1;
        revoice();
    }

    void ReharmPanel::revoice()
    {
        std::vector<Chord> chords;
        for (auto& tc : result) chords.push_back (tc.chord);

        voicings = voiceLead (chords, proc.instrument, voicingOptions(), (int) area.getValue());
        for (size_t i = 0; i < voicings.size(); ++i)
            if (const auto own = enteredShape (result[i]); ! own.frets.empty()) voicings[i] = own;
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
            else if (! resultRow)
                v = topShape (index);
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
        if (ideas.empty() && ! original.empty())
        {
            ideaRound = 0;
            makeIdeas();   // always there (Recommend also sets the key)
        }

        // Suggestions for the current bottom row. The cards keep the ones from before the clicks on them.
        suggestions = findSuggestions (result, currentKey());
        auto same = [] (const TimedChord& a, const TimedChord& b) { return a.chord == b.chord && a.beats == b.beats; };
        if (trial.index >= 0 && ! std::equal (result.begin(), result.end(), trial.now.begin(), trial.now.end(), same))
            trial = {};   // the row was changed in another way
        if (trial.index < 0)
            cardSuggestions = suggestions;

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
                                          + " - right click = hear, left click = add (Shuffle = other ideas)";
        tonnetz.path.clear();
        for (auto& tc : original) tonnetz.path.push_back (tc.chord);
        tonnetz.ideas.clear();
        for (auto& tc : ideas) tonnetz.ideas.push_back (tc.chord);
        tonnetz.key = currentKey();
        tonnetz.spice = spice.getValue() / 100.0;
        tonnetz.repaint();
        shuffleButton.setEnabled (! ideas.empty());
        undoButton.setEnabled (! proc.work.undoSteps.empty());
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
        trial = {};
        cardSuggestions = suggestions;
        ownReplace.clear();
        ownInsert.clear();
        if (ideaSelected >= 0)
        {
            ideaSelected = ideaStrip.selected = -1;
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
            shownVoicing = topShape (index);

        originalStrip.selected = resultRow ? -1 : index;
        resultStrip.selected   = resultRow ? index : -1;
        originalStrip.repaint();
        resultStrip.repaint();

        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::hear (const Voicing& v, int root)
    {
        if (v.frets.empty()) return;
        shownVoicing = v;
        shownRoot = root;
        playVoicing (v);
        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::hearCard (bool resultRow, int index)
    {
        const auto& chords = resultRow ? result : original;
        if (index < 0 || index >= (int) chords.size()) return;
        const auto& chord = chords[(size_t) index].chord;
        if (resultRow && index < (int) voicings.size())
            hear (voicings[(size_t) index], chord.root);
        else if (! resultRow)
            hear (topShape (index), chord.root);
    }

    Voicing ReharmPanel::shapeOf (const Chord& c) const
    {
        const auto found = voiceLead (std::vector<Chord> { c }, proc.instrument, voicingOptions(), (int) area.getValue());
        return found.empty() ? Voicing {} : found.front();
    }

    void ReharmPanel::useShape (int index)
    {
        const int at = filterIndex();
        if (index < 0 || index >= (int) shapeCards.shapes.size() || at < 0 || at >= (int) result.size()) return;
        pushUndo();
        const auto shape = shapeCards.shapes[(size_t) index];
        auto& tc = result[(size_t) at];
        tc.frets = shape.frets;
        // The same chord in the top row gets it too (it is saved with the project), and the row the cards go back to.
        if (tc.from >= 0 && tc.from < (int) original.size() && original[(size_t) tc.from].chord == tc.chord)
        {
            original[(size_t) tc.from].frets = shape.frets;
            proc.reharmShapes = shapesText (original);
        }
        if (trial.index >= 0 && trial.base[(size_t) at].chord == tc.chord)
        {
            trial.base[(size_t) at].frets = shape.frets;
            trial.voicings[(size_t) at] = shape;
        }
        selectedInResult = true;
        selectedIndex = at;
        revoice();
        showChord (at);
    }

    void ReharmPanel::playVoicing (const Voicing& v)
    {
        stopPlaying();          // Play or a preview: you listen to this one now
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
    void ReharmPanel::togglePlay()
    {
        if (isTimerRunning()) stopPlaying(); else startPlaying();
    }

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
        if (audition && loop > 0)
        {
            stopPlaying();
            if (previewCard < (int) voicings.size() && voicings.size() == result.size())
            {
                shownVoicing = voicings[(size_t) previewCard];
                shownRoot = result[(size_t) previewCard].chord.root;
                if (onDisplayChanged) onDisplayChanged();
            }
            return;
        }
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
        for (auto p : slidNotes())   // where a slide ends
            if (std::find (clicked.begin(), clicked.end(), p) == clicked.end()) m.push_back ({ p, theme::accent, {}, false });
        if (! clicked.empty()) return m;   // a new chord is being chosen: the one before is gone from the neck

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
        if (! clicked.empty() || (! idea && (selectedIndex < 0 || selectedIndex >= (int) chords.size())))
            return layer;

        const auto& c = idea ? ideas[(size_t) ideaSelected].chord : chords[(size_t) selectedIndex].chord;
        for (auto pc : c.pitchClasses())
            layer[pc] = pc == c.root ? theme::root : theme::chordTone;
        return layer;
    }

    void ReharmPanel::fretPressed (FretPos pos, const juce::ModifierKeys& mods)
    {
        shiftPress = { -1, 0 };
        if (mods.isShiftDown())
        {
            if (clicked.empty())   // the first note of a new chord: whatever sounds stops
            {
                stopPlaying();
                ++playToken;
                proc.allLiveNotesOff();
            }
            // One note per string. A press on a note already collected takes it out on release, unless the press drags.
            shiftPress = pos;
            shiftDragged = false;
            shiftPressWasIn = std::find (clicked.begin(), clicked.end(), pos) != clicked.end();
            if (! shiftPressWasIn)
            {
                clicked.erase (std::remove_if (clicked.begin(), clicked.end(), [&] (FretPos p) { return p.string == pos.string; }), clicked.end());
                clicked.push_back (pos);
                slid.erase (pos.string);
            }
            shiftChord = true;
            updateCollected();
        }
        proc.liveNoteOn (pos.string, pos.fret);
        liveString = pos.string;
    }

    bool ReharmPanel::fretDragged (FretPos start, double slide)
    {
        if (shiftPress.string != start.string) return false;
        shiftDragged = shiftDragged || std::abs (slide) >= 0.5;
        const int to = juce::jlimit (0, kNumFrets, start.fret + (int) std::lround (slide));
        if (shiftDragged)
        {
            if (to != start.fret) slid[start.string] = to;
            else                  slid.erase (start.string);
            updateCollected();
        }
        proc.liveBend (start.string, slide);
        board.setDragHint ({ start.string, start.fret + slide, 0.0f, to != start.fret ? "slide to " + juce::String (to) : juce::String() });
        return true;
    }

    void ReharmPanel::fretReleased()
    {
        proc.liveNoteOff (liveString);
        liveString = -1;
        if (shiftPress.string < 0) return;

        board.setDragHint ({});
        if (shiftPressWasIn && ! shiftDragged)
        {
            clicked.erase (std::remove (clicked.begin(), clicked.end(), shiftPress), clicked.end());
            slid.erase (shiftPress.string);
        }
        shiftPress = { -1, 0 };
        updateCollected();
        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::timerTick()
    {
        // Shift let go (not while the mouse still holds a note: its drag is a slide of the chord).
        if (! shiftChord || liveString >= 0 || juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown()) return;
        shiftChord = false;
        addCollected();
    }

    std::vector<FretPos> ReharmPanel::slidNotes() const
    {
        auto spots = clicked;
        for (auto& p : spots)
            if (const auto to = slid.find (p.string); to != slid.end()) p.fret = to->second;
        return spots;
    }

    bool ReharmPanel::addCollected()
    {
        if (clicked.empty()) return false;
        const auto start = clicked, end = slidNotes();
        const auto first = chordOf (start), last = chordOf (end);
        const auto count = original.size();
        clicked.clear();
        slid.clear();
        shiftChord = false;

        auto add = [this] (const std::string& name, const std::vector<FretPos>& spots)
        {
            const auto read = parseTimedProgression (name, currentKey());
            if (read.size() != 1) return;
            Voicing entered { std::vector<int> ((size_t) proc.instrument.numStrings(), kMuted) };
            for (auto p : spots) entered.frets[(size_t) p.string] = p.fret;
            addChord (name, entered.frets);
        };
        if (! first.empty()) add (first, start);
        if (! last.empty() && last != first) add (last, end);

        updateCollected();
        if (original.size() > count)   // the neck shows the chord just added
        {
            shownVoicing = topShape ((int) original.size() - 1);
            shownRoot = original.back().chord.root;
        }
        if (first.empty() && last.empty())
            collectLabel.setText ("A chord needs 2 different notes: nothing added", juce::dontSendNotification);
        if (onDisplayChanged) onDisplayChanged();
        return true;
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
        slid.erase (spot.string);

        updateCollected();
        if (onDisplayChanged) onDisplayChanged();
    }

    std::string ReharmPanel::chordOf (const std::vector<FretPos>& spots) const
    {
        std::vector<int> notes;
        for (auto p : spots)
            if (proc.instrument.isValid (p))
                notes.push_back (proc.instrument.noteAt (p));
        return chordToken (notes, currentKey().prefersFlats());
    }

    Voicing ReharmPanel::ownShape (const Chord& chord, const std::vector<int>& frets) const
    {
        const Voicing v { frets };
        if (playsChord (v, chord, proc.instrument)) return v;
        // As clicked, it may miss a note of the chord: it counts while its notes still have that chord's name.
        if ((int) v.frets.size() != proc.instrument.numStrings()) return {};
        const auto read = parseTimedProgression (chordOf (v.positions()), currentKey());
        if (read.size() != 1) return {};
        const auto& named = read.front().chord;
        return named.root == chord.root && named.bass == chord.bass && named.intervals() == chord.intervals() ? v : Voicing {};
    }

    Voicing ReharmPanel::topShape (int index) const
    {
        const auto& tc = original[(size_t) index];
        if (auto v = enteredShape (tc); ! v.frets.empty()) return v;
        const auto found = findVoicings (tc.chord, proc.instrument, voicingOptions(), 1);
        return found.empty() ? Voicing {} : found.front();
    }

    void ReharmPanel::updateCollected()
    {
        juce::String text ("Shift + click notes on the neck to add a chord");
        if (! clicked.empty())
        {
            const juce::String first (chordOf (clicked)), last (chordOf (slidNotes()));
            text = first.isEmpty() ? last : last.isEmpty() || last == first ? first : first + ", then " + last;
            text = text.isEmpty() ? juce::String ("No chord yet") : text + (shiftChord ? ": let go of Shift to add" : ": press Enter to add");
        }
        collectLabel.setText (text, juce::dontSendNotification);
    }

    void ReharmPanel::addChord (const std::string& chord, const std::vector<int>& frets)
    {
        if (chord.empty())
            return;
        const auto text = input.getText().trim();
        input.setText (text + (text.isEmpty() ? "" : " ") + juce::String (chord), juce::dontSendNotification);

        // It comes at the end of both rows: the changes already made in the bottom row stay, and so does the chosen chord.
        auto row = result;
        const auto count = original.size();
        const int chosen = selectedIndex;
        ideaRound = 0;
        parseInput();
        if (original.size() == count + 1)
        {
            original.back().frets = original.back().entered = frets;
            proc.reharmShapes = shapesText (original);
            row.push_back (original.back());
            result = row;
            selectedIndex = chosen;
            revoice();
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
        ideas.clear();   // the old ideas were for the old chords (Recommend would also move the key boxes)
        ideaRound = 0;
        ideaSelected = -1;
        parseInput();
        updateKeyInfo();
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
        ideaSelected = ideaStrip.selected = index;   // a chord chosen above stays chosen, so nothing moves under the mouse
        shownRoot = ideas[(size_t) index].chord.root;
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
    // Replacing a chord, inserting one after it (only the kinds of change that are on)
    // -----------------------------------------------------------------------
    int ReharmPanel::filterIndex() const
    {
        if (trial.index >= 0) return trial.index;
        if (selectedIndex < 0) return -1;
        if (selectedInResult) return selectedIndex < (int) result.size() ? selectedIndex : -1;
        if (selectedIndex >= (int) original.size()) return -1;

        // A chord in the top row: the bottom-row chord that stands for it (-1 = it was removed there).
        for (int k = 0; k < (int) result.size(); ++k)
            if (result[(size_t) k].from == selectedIndex) return k;
        return -1;
    }

    const Suggestion* ReharmPanel::listedSuggestion (int row) const
    {
        if (row < 0) return nullptr;
        for (auto& s : suggestions)
            if (kindOn (s) && row-- == 0)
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

    void ReharmPanel::updateSuggestionHeader()
    {
        if (! preview.empty()) stopPlaying();
        hoverShape.setVisible (false);
        suggestionList.deselectAllRows();
        suggestionList.updateContent();
        suggestionList.repaint();

        const int at = filterIndex(), count = (int) result.size();
        const bool focused = at >= 0;
        hintLabel.setVisible (! focused);
        hintLabel.setText (selectedIndex >= 0 && ! focused ? "This chord is not in the new row any more: click a chord there."
                                                           : "Left click a chord to hear it, to replace it or to insert a chord after it. Right click = delete it. Drag = move it.",
                           juce::dontSendNotification);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &insteadLabel, &afterLabel, &ownReplace, &ownInsert, &contextButton,
                                                                            &shapeLabel, &shapeCards, &subReason })
            c->setVisible (focused);

        cardIds.clear();
        replaceCards = 0;
        shapeCards.shapes.clear();
        shapeCards.kinds.clear();
        if (focused && at < count)
        {
            // Other fingerings of the chord as it is now; the one in use is lit.
            const auto& chord = result[(size_t) at].chord;
            shapeLabel.setText ("Shape of " + juce::String (chordNameInKey (chord, currentKey())), juce::dontSendNotification);
            shapeCards.shapes = findVoicings (chord, proc.instrument, voicingOptions(), 16);
            // Entered on the neck: first as you clicked it, then the shape most guitarists use there.
            const auto yours = ownShape (chord, result[(size_t) at].entered);
            const auto suggested = yours.frets.empty() ? yours : bestFingering (chord, yours, proc.instrument);
            if (! yours.frets.empty())
                for (const auto& v : { suggested, yours })
                {
                    shapeCards.shapes.erase (std::remove (shapeCards.shapes.begin(), shapeCards.shapes.end(), v), shapeCards.shapes.end());
                    shapeCards.shapes.insert (shapeCards.shapes.begin(), v);
                }
            const auto now = at < (int) voicings.size() ? voicings[(size_t) at] : Voicing {};
            auto used = std::find (shapeCards.shapes.begin(), shapeCards.shapes.end(), now);
            if (now.numPlayed() > 0 && (used == shapeCards.shapes.end() || used - shapeCards.shapes.begin() >= shapeCards.columnsFor (std::max (400, getWidth() - 12))))
                used = shapeCards.shapes.insert (shapeCards.shapes.begin(), now);   // always to be seen
            shapeCards.selected = used == shapeCards.shapes.end() ? -1 : (int) (used - shapeCards.shapes.begin());
            std::vector<CommonShape> usual;
            if (const auto parsed = parseChordName (chord.name())) usual = commonShapes (*parsed, proc.instrument);
            for (const auto& v : shapeCards.shapes)
            {
                const auto known = std::find_if (usual.begin(), usual.end(), [&] (const CommonShape& c) { return c.voicing == v; });
                shapeCards.kinds.push_back (known == usual.end() ? juce::String() : juce::String (known->kind));
                if (! yours.frets.empty() && v == yours)          shapeCards.kinds.back() = "Your fingering";
                else if (! yours.frets.empty() && v == suggested) shapeCards.kinds.back() = "Suggested";
            }
            shapeCards.inst = proc.instrument;
            shapeCards.root = chord.root;
            shapeCards.flats = currentKey().prefersFlats();
            shapeCards.repaint();
        }
        if (focused)
        {
            const auto& base = trial.index >= 0 ? trial.base : result;
            const int next = (at + 1) % (int) base.size();
            const auto name = juce::String (chordNameInKey (base[(size_t) at].chord, currentKey()));
            insteadLabel.setText ("Instead of " + name, juce::dontSendNotification);
            afterLabel.setText ("After " + name, juce::dontSendNotification);
            for (bool insert : { false, true })
            {
                for (int i = 0; i < (int) cardSuggestions.size(); ++i)
                    if (const auto& s = cardSuggestions[(size_t) i]; s.insertsBefore == insert && s.index == (insert ? next : at) && kindOn (s))
                        cardIds.push_back (i);
                if (! insert) replaceCards = (int) cardIds.size();
            }
        }
        // Reuse buttons, so a click on a card never destroys the card being clicked.
        while (subCards.size() < (int) cardIds.size())
        {
            const int i = subCards.size();
            auto* b = subCards.add (new SubCard());
            b->hover = [this, i] (bool over) { hoverSuggestion (over ? i : -1); };
            b->onClick = [this, i] { if (i < (int) cardIds.size()) clickSuggestion (cardIds[(size_t) i]); };
            b->onRightClick = [this, i]
            {
                if (i >= (int) cardIds.size()) return;
                const auto& chord = cardSuggestions[(size_t) cardIds[(size_t) i]].replacement.front().chord;
                hear (shapeOf (chord), chord.root);
            };
            b->setMouseCursor (juce::MouseCursor::PointingHandCursor);
            addChildComponent (b);
        }
        for (int i = 0; i < subCards.size(); ++i)
        {
            auto* b = subCards[i];
            b->setVisible (i < (int) cardIds.size());
            if (i >= (int) cardIds.size()) continue;
            const int id = cardIds[(size_t) i];
            const auto& s = cardSuggestions[(size_t) id];
            b->setButtonText ((s.insertsBefore ? "+ " : "") + juce::String (chordNameInKey (s.replacement.front().chord, currentKey())));
            b->kind = juce::String (subKindName (s.kind));
            b->setToggleState (id == trial.replace || id == trial.insert, juce::dontSendNotification);
            b->setTooltip (suggestionTip (s) + "\n\nLeft click = use it. Left click again = take it back.\nRight click = hear it, nothing changes.");
            b->repaint();
        }
        hoverSuggestion (-1);
        resized();
    }

    void ReharmPanel::hoverSuggestion (int card)
    {
        hoverShape.setVisible (false);
        const bool over = card >= 0 && card < (int) cardIds.size();
        const int lit = trial.insert >= 0 ? trial.insert : trial.replace;
        const auto* s = over ? &cardSuggestions[(size_t) cardIds[(size_t) card]]
                             : lit >= 0 ? &cardSuggestions[(size_t) lit] : nullptr;
        juce::String text;
        if (s != nullptr)
            text = s->explanation;
        else if (std::any_of (kindToggles.begin(), kindToggles.end(), [] (auto* t) { return ! t->getToggleState(); }))
            text = "Some kinds of change are off (in the group Change), so there are fewer cards.";
        else
            text = "Right click a card = hear it. Left click = use it. Left click the same card again = take it back.";
        subReason.setText (text, juce::dontSendNotification);
        if (! over) return;

        const auto& chord = s->replacement.front().chord;
        const auto shape = shapeOf (chord);
        if (shape.frets.empty()) return;
        hoverShape.shapes = { shape };
        hoverShape.roots = { chord.root };
        hoverShape.kinds = { chordNameInKey (chord, currentKey()) };
        hoverShape.inst = proc.instrument;
        hoverShape.flats = currentKey().prefersFlats();
        positionDiagram (subCards[card]->getBounds(), false);
    }

    void ReharmPanel::clickSuggestion (int id)
    {
        const int at = filterIndex();
        if (id < 0 || id >= (int) cardSuggestions.size() || at < 0) return;
        const bool insert = cardSuggestions[(size_t) id].insertsBefore;

        pushUndo();
        if (trial.index < 0)
        {
            trial.base = result;
            trial.voicings = voicings;
            trial.index = at;
        }
        int& lit = insert ? trial.insert : trial.replace;
        lit = lit == id ? -1 : id;   // the same card again: back

        std::vector<Suggestion> use;
        for (int i : { trial.replace, trial.insert })
            if (i >= 0) use.push_back (cardSuggestions[(size_t) i]);
        const bool on = lit >= 0;
        trial.now = result = applySuggestions (trial.base, use);
        selectedInResult = true;
        selectedIndex = at;
        if (use.empty())
        {
            voicings = trial.voicings;      // the shapes as they were too
            updateView();
        }
        else
            revoice();
        showChord (insert && on ? at + 1 : at);
    }

    void ReharmPanel::useOwnChord (bool insert)
    {
        auto& box = insert ? ownInsert : ownReplace;
        const int at = filterIndex();
        if (at < 0 || at >= (int) result.size() || box.getText().trim().isEmpty()) return;

        std::string err;
        const auto typed = parseTimedProgression (box.getText().toStdString(), currentKey(), &err);
        if (typed.size() != 1)
        {
            subReason.setText (typed.empty() ? juce::String (err) : juce::String ("One chord at a time, like Am7."), juce::dontSendNotification);
            return;
        }

        pushUndo();
        trial = {};
        TimedChord chord { typed.front().chord, result[(size_t) at].beats, true, "Your own chord", {} };
        if (insert)
            result.insert (result.begin() + at + 1, chord);
        else
        {
            chord.from = result[(size_t) at].from;
            result[(size_t) at] = chord;
        }
        box.clear();
        selectedInResult = true;
        selectedIndex = insert ? at + 1 : at;   // the new chord is the clicked one now: the next one typed comes after it
        revoice();
        showChord (selectedIndex);
    }

    void ReharmPanel::removeChord (bool resultRow, int index)
    {
        const int count = (int) (resultRow ? result : original).size();
        if (index < 0 || index >= count || (resultRow && count < 2)) return;
        pushUndo();
        trial = {};
        // The chosen chord stays chosen (unless it is the one that goes).
        auto keepChosen = [this] (bool row, int gone)
        {
            if (selectedInResult != row || selectedIndex < gone) return;
            selectedIndex = selectedIndex == gone ? -1 : selectedIndex - 1;
        };
        const auto before = resultStrip.starts();
        int gone = index;
        if (! resultRow)
        {
            // Its text goes; below, its chord goes too (the chords inserted after it stay).
            const auto top = originalStrip.starts();
            auto wanted = original;
            wanted.erase (wanted.begin() + index);
            input.setText (progressionToText (wanted, currentKey().prefersFlats()), juce::dontSendNotification);
            readOriginal();
            for (size_t i = 0; i < original.size() && i < wanted.size(); ++i) copyShape (original[i], wanted[i]);
            proc.reharmShapes = shapesText (original);
            keepChosen (false, index);
            closeGap (originalStrip, original, top, index);

            gone = -1;
            for (int i = 0; i < (int) result.size(); ++i)
            {
                auto& from = result[(size_t) i].from;
                if (from == index) gone = i;
                else if (from > index) --from;
            }
            ideaRound = 0;
            makeIdeas();   // they follow the last chord
        }
        if (gone >= 0)
        {
            result.erase (result.begin() + gone);
            keepChosen (true, gone);
            closeGap (resultStrip, result, before, gone);
        }
        if (original.empty() || result.empty())
        {
            result = original;
            selectedIndex = -1;
        }
        revoice();
    }

    void ReharmPanel::closeGap (ChordStrip& strip, const std::vector<TimedChord>& now, std::vector<double> starts, int gone)
    {
        // The other cards ease together. The row is drawn as wide as before, so the old places are scaled.
        double old = 0.0, total = 0.0;
        for (const auto& tc : strip.chords) old += tc.beats;
        for (const auto& tc : now) total += tc.beats;
        if (gone < (int) starts.size()) starts.erase (starts.begin() + gone);
        for (auto& s : starts) s *= total / std::max (0.001, old);
        strip.chords = now;
        strip.slideFrom (starts);
    }

    void ReharmPanel::moveChord (bool resultRow, int from, int to)
    {
        const int count = (int) (resultRow ? result : original).size();
        if (from < 0 || to < 0 || from >= count || to >= count || from == to) return;
        pushUndo();
        trial = {};
        auto move = [] (auto& list, int a, int b)
        {
            const auto item = list[(size_t) a];
            list.erase (list.begin() + a);
            list.insert (list.begin() + b, item);
        };
        if (resultRow)
            move (result, from, to);
        else
        {
            // The text is written again in the new order; the fingerings go along.
            auto wanted = original;
            move (wanted, from, to);
            input.setText (progressionToText (wanted, currentKey().prefersFlats()), juce::dontSendNotification);
            readOriginal();
            for (size_t i = 0; i < original.size() && i < wanted.size(); ++i) copyShape (original[i], wanted[i]);
            proc.reharmShapes = shapesText (original);

            // Below, its chord goes along, with the chords inserted after it: behind the chord that is before it now.
            std::vector<int> row;   // places in the bottom row, in the new order
            for (int i = 0; i < (int) result.size(); ++i) row.push_back (i);
            auto groupOf = [&] (int typed)
            {
                const auto first = std::find_if (row.begin(), row.end(), [&] (int i) { return result[(size_t) i].from == typed; });
                auto last = first;
                if (last != row.end()) do ++last; while (last != row.end() && result[(size_t) *last].from < 0);
                return std::pair { first, last };
            };
            const auto [first, last] = groupOf (from);
            const std::vector<int> group (first, last);
            row.erase (first, last);
            auto place = row.begin();
            for (int i = to - 1; i >= 0; --i)
                if (const auto [a, b] = groupOf (wanted[(size_t) i].from); a != b) { place = b; break; }
            row.insert (place, group.begin(), group.end());

            const auto before = resultStrip.starts();
            std::vector<TimedChord> moved;
            std::vector<double> starts;
            for (int i : row)
            {
                moved.push_back (result[(size_t) i]);
                for (int k = 0; k < count; ++k)
                    if (result[(size_t) i].from >= 0 && wanted[(size_t) k].from == result[(size_t) i].from) moved.back().from = k;
                if (i < (int) before.size()) starts.push_back (before[(size_t) i]);
            }
            result = moved;
            resultStrip.chords = result;
            resultStrip.slideFrom (starts);
            ideaRound = 0;
            makeIdeas();   // they follow the last chord
        }
        selectedInResult = resultRow;
        selectedIndex = to;
        revoice();
        if (resultRow) showChord (to);
    }

    void ReharmPanel::showChord (int card)
    {
        if (card < 0 || card >= (int) result.size() || voicings.size() != result.size()) return;
        shownVoicing = voicings[(size_t) card];
        shownRoot = result[(size_t) card].chord.root;
        if (onDisplayChanged) onDisplayChanged();
    }

    void ReharmPanel::playAround (int card)
    {
        const int count = (int) result.size();
        if (card < 0 || card >= count || (int) voicings.size() != count) return;
        showChord (card);
        if (isTimerRunning() && preview.empty()) return;   // Play is on: it plays the new chords by itself

        stopPlaying();
        previewCard = card;
        std::vector<int> cards;
        if (card > 0) cards.push_back (card - 1);
        cards.push_back (card);
        if (card + 1 < count) cards.push_back (card + 1);
        for (int i : cards)
        {
            preview.push_back (result[(size_t) i]);
            previewShapes.push_back (voicings[(size_t) i]);
            previewTargets.push_back (i);
        }
        playingContext = true;
        contextButton.setButtonText ("Stop preview");
        startPlaying();
    }

    int ReharmPanel::getNumRows()
    {
        int count = 0;
        for (auto& s : suggestions)
            if (kindOn (s)) ++count;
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
        const int count = (int) result.size();
        g.drawText ((s->insertsBefore ? "After " + juce::String ((s->index + count - 1) % count + 1) : "Chord " + juce::String (s->index + 1))
                        + "  " + juce::String (subKindName (s->kind)),
                    4, 0, 190, height, juce::Justification::centredLeft);

        g.setColour (theme::text);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText (juce::String (s->explanation), 196, 0, width - 200, height, juce::Justification::centredLeft, true);
    }

    void ReharmPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
    {
        const auto* s = listedSuggestion (row);
        if (s == nullptr) return;
        if (e.mods.isPopupMenu())
        {
            const auto& chord = s->replacement.front().chord;
            hear (shapeOf (chord), chord.root);
            return;
        }
        if (e.getNumberOfClicks() > 1) return;   // the list is a new one after the first click

        // The same as clicking the chord, then the card. (An insertion before a chord = after the one before it.)
        const int id = (int) (s - suggestions.data()), count = (int) result.size();
        const int chord = s->insertsBefore ? (s->index + count - 1) % count : s->index;
        selectCard (true, chord);
        clickSuggestion (id);
    }

    juce::String ReharmPanel::suggestionTip (const Suggestion& s) const
    {
        return juce::String (subKindName (s.kind)) + "\n" + juce::String (s.explanation) + "\n\n" + juce::String (subKindDescription (s.kind));
    }

    juce::String ReharmPanel::getTooltipForRow (int row)
    {
        const auto* s = listedSuggestion (row);
        return s == nullptr ? juce::String() : suggestionTip (*s) + "\n\nLeft click = use it. Right click = hear it.";
    }

    int ReharmPanel::heightFor (int width)
    {
        return place (width, false);
    }

    // -----------------------------------------------------------------------
    void ReharmPanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::background);
    }

    void ReharmPanel::resized()
    {
        place (getWidth(), true);
    }

    int ReharmPanel::place (int width, bool set)
    {
        auto r = juce::Rectangle<int> (0, 0, width, 1000000).reduced (6);
        auto bounds = [set] (juce::Component& c, juce::Rectangle<int> b) { if (set) c.setBounds (b); };
        auto row = [&r] (int h = 26) { auto x = r.removeFromTop (h); r.removeFromTop (4); return x; };
        auto put = [&bounds] (juce::Rectangle<int>& x, juce::Component& c, int w) { bounds (c, x.removeFromLeft (w)); x.removeFromLeft (4); };

        // The main way of working: chords, key, the actions, the two rows.
        bounds (playButton, { 12, 15, 40, 40 });   // round, beside both rows, as in the other tabs
        auto a = row();
        a.removeFromLeft (52);
        put (a, inputLabel, 60);
        put (a, input, juce::jmin (640, a.getWidth() - 200));
        a.removeFromLeft (8);
        put (a, keyLabel, 32);
        put (a, keyRoot, 70);
        put (a, keyMode, 80);
        if (errorLabel.getText().isEmpty()) bounds (errorLabel, {});
        else                                bounds (errorLabel, row (20));

        auto b = row (28);
        b.removeFromLeft (56);
        put (b, reharmButton, 120);
        put (b, undoButton, 64);
        put (b, sendButton, 124);

        r.removeFromTop (2);
        bounds (originalStrip, r.removeFromTop (kStripsHeight / 2));
        bounds (resultStrip, r.removeFromTop (kStripsHeight / 2));
        r.removeFromTop (6);

        // The chord that was clicked: what can take its place, what can come after it.
        if (filterIndex() < 0)
            bounds (hintLabel, row (24));
        else
        {
            auto cards = [&] (int from, int to)
            {
                const int columns = std::max (1, r.getWidth() / 160), w = std::min (210, r.getWidth() / columns);
                for (int i = from; i < to; ++i)
                    bounds (*subCards[i], { r.getX() + (i - from) % columns * w, r.getY() + (i - from) / columns * subHeight, w - 4, subHeight - 4 });
                r.removeFromTop ((to - from + columns - 1) / columns * subHeight + 4);
            };
            auto head = row();
            put (head, insteadLabel, 170);
            put (head, ownReplace, 190);
            bounds (contextButton, head.removeFromRight (124));
            cards (0, replaceCards);
            head = row();
            put (head, afterLabel, 170);
            put (head, ownInsert, 190);
            cards (replaceCards, (int) cardIds.size());
            bounds (subReason, row (22));
            bounds (shapeLabel, row (22));
            bounds (shapeCards, row (ShapeGrid::kCardH));   // one row: as many as fit
        }

        // The rest, in groups: a bold heading, then its controls.
        const int heading = 84;
        r.removeFromTop (8);
        auto c = row();
        put (c, changeHeading, heading);
        put (c, amountLabel, 56);
        put (c, amount, 170);
        put (c, resetButton, 64);
        c.removeFromLeft (24);
        put (c, sendHeading, 46);
        put (c, sendAtCursorButton, 110);
        auto kinds = row (22);
        const int kindWidth = juce::jmin (154, kinds.getWidth() / kindToggles.size() - 4);
        for (auto* t : kindToggles)
            put (kinds, *t, kindWidth);
        r.removeFromTop (6);

        c = row();
        put (c, shapesHeading, heading);
        put (c, spanLabel, 86);   put (c, span, 120);
        put (c, areaLabel, 70);   put (c, area, 160);
        put (c, rootBass, 110);
        put (c, openStrings, 110);
        r.removeFromTop (6);

        c = row();
        put (c, nextHeading, heading);
        put (c, hearToggle, 104);
        put (c, collectLabel, 330);
        put (c, recommendButton, 110);
        put (c, shuffleButton, 76);
        put (c, spiceLabel, 44);
        put (c, spice, 170);
        bounds (ideaStrip, row (kIdeasHeight));
        bounds (keyInfo, row (keyInfoLines * 17 + 4));
        r.removeFromTop (6);

        c = row();
        put (c, tonnetzHeading, heading);
        put (c, walkLengthBox, 96);
        put (c, walkButton, 104);
        bounds (tonnetz, row (kTonnetzHeight));
        r.removeFromTop (6);

        bounds (suggestionsLabel, row (22));
        bounds (suggestionList, r.removeFromTop (std::max (6, getNumRows()) * suggestionList.getRowHeight() + 4));
        return r.getY() + 6;
    }
}
