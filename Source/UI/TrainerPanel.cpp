#include "UI/TrainerPanel.h"

namespace gl
{
    TrainerPanel::TrainerPanel (GuitarLabProcessor& p) : proc (p)
    {
        auto label = [this] (juce::Label& l, const juce::String& text, const juce::String& tip)
        {
            l.setText (text, juce::dontSendNotification);
            l.setTooltip (tip);
            addAndMakeVisible (l);
        };

        label (modeLabel, "Quiz", "Quiz type\n"
            "Name the note: a dot appears on the neck. Click the note name (or a piano key).\n"
            "Find the note: a note name is shown. Click EVERY place it appears in the chosen strings and frets, then press Check.\n"
            "Arpeggio tones: a chord is shown. Click every chord tone in the chosen area, then press Check.\n"
            "Interval name: two dots appear. Name the distance from the blue dot up to the orange dot.\n"
            "EAR TRAINING (nothing is shown until you answer; press 'Play again' to hear it again):\n"
            "Ear: interval: two notes are played, low then high. Name the interval.\n"
            "Ear: chord type: a chord is strummed (a real guitar shape). Name its type (major, minor, 7th, ...).\n"
            "Ear: play it back: a note is played. Play the same note on your REAL guitar (turn on Guitar -> MIDI), "
            "or click it on the neck or the piano. Any octave counts.");
        modeBox.addItem ("Name the note", 1);
        modeBox.addItem ("Find the note", 2);
        modeBox.addItem ("Arpeggio tones", 3);
        modeBox.addItem ("Interval name", 4);
        modeBox.addItem ("Ear: interval", 5);
        modeBox.addItem ("Ear: chord type", 6);
        modeBox.addItem ("Ear: play it back", 7);
        modeBox.setSelectedId (1, juce::dontSendNotification);
        modeBox.setTooltip (modeLabel.getTooltip());
        modeBox.onChange = [this]
        {
            history.clear();   // Back goes through the questions of this mode
            historyAt = -1;
            updateAnswerButtons();
            nextQuestion();
        };
        addAndMakeVisible (modeBox);

        label (stringsLabel, "Strings", "Strings to practise\nOnly the ticked strings are used in questions.\n"
                                        "Example: tick only the 4th string (D on a 6-string) to drill its notes.");

        label (fretsLabel, "Frets", "Fret range\nOnly frets between these two numbers are used. The range is shaded yellow on the neck.\n"
                                    "Example: 12 to 24 to drill notes and arpeggios past the 12th fret.");
        for (auto* s : { &minFret, &maxFret })
        {
            s->setRange (0, kNumFrets, 1);
            s->setSliderStyle (juce::Slider::LinearHorizontal);
            s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 34, 20);
            s->setTooltip (fretsLabel.getTooltip());
            s->onValueChange = [this, s]
            {
                if (minFret.getValue() > maxFret.getValue())
                    (s == &minFret ? maxFret : minFret).setValue (s->getValue(), juce::dontSendNotification);
                applyFocus();
            };
            addAndMakeVisible (*s);
        }
        minFret.setValue (0, juce::dontSendNotification);
        maxFret.setValue (12, juce::dontSendNotification);

        naturalsToggle.setTooltip ("Natural notes only\nOnly ask about C D E F G A B (no sharps or flats). Good for beginners.\n"
                                   "Arpeggio answers still include sharps and flats when the chord needs them.");
        naturalsToggle.onClick = [this] { applyFocus(); };
        addAndMakeVisible (naturalsToggle);

        adaptiveToggle.setToggleState (true, juce::dontSendNotification);
        adaptiveToggle.setTooltip ("Drill my weak spots\nOn: spots you miss, or answer slowly, are asked much more often. New spots are asked often too.\n"
                                   "Off: every spot in the range is equally likely.");
        adaptiveToggle.onClick = [this] { proc.trainer.setAdaptive (adaptiveToggle.getToggleState()); };
        addAndMakeVisible (adaptiveToggle);

        label (strumLabel, "Play as", "How the chord is played (Ear: chord type)\n"
                                      "Each question picks one of the ticked ways. Tick more than one to mix them.\n"
                                      "At least one stays ticked.");
        togetherToggle.setTooltip ("All at once\nEvery note of the chord starts at the same moment, like a piano chord.");
        topDownToggle.setTooltip ("Top to bottom\nStrummed from the highest string (string 1) down to the lowest: the highest note first.");
        bottomUpToggle.setTooltip ("Bottom to top\nStrummed from the lowest string up to the highest: the lowest note first, like a down strum.");
        topDownToggle.setToggleState (true, juce::dontSendNotification);
        for (auto* t : { &togetherToggle, &topDownToggle, &bottomUpToggle })
        {
            t->onClick = [this, t]
            {
                if (! togetherToggle.getToggleState() && ! topDownToggle.getToggleState() && ! bottomUpToggle.getToggleState())
                    t->setToggleState (true, juce::dontSendNotification);
                applyFocus();
                fitStrumToTicks();
            };
            addAndMakeVisible (*t);
        }

        heatToggle.setTooltip ("Heat map\nColours every spot you have been asked about: green = you know it, red = you miss it.\n"
                               "Your scores are saved with the project / plugin state.");
        heatToggle.onClick = [this] { if (onDisplayChanged) onDisplayChanged(); };
        addAndMakeVisible (heatToggle);

        theme::primary (nextButton);
        nextButton.setTooltip ("Next question\nAsks a new question. Answer speed is measured from this moment.");
        nextButton.onClick = [this] { nextQuestion(); };
        addAndMakeVisible (nextButton);

        backButton.setTooltip ("Back\nShows the question before this one again (up to 50 back) and plays it (ear quizzes).\n"
                               "A question you already answered keeps its answer and does not count again. "
                               "Next then goes forward through them, then asks new ones. Changing the quiz starts a new list.");
        backButton.onClick = [this] { previousQuestion(); };
        addAndMakeVisible (backButton);

        checkButton.setTooltip ("Check\nFor 'Find the note' and 'Arpeggio tones': checks the spots you clicked.\n"
                                "Green = right, red dot = wrong click, red ring = a spot you missed.");
        checkButton.onClick = [this] { checkPositions(); };
        addAndMakeVisible (checkButton);

        resetButton.setTooltip ("Reset stats\nClick twice within three seconds to delete your scores and heat map. This cannot be undone.");
        resetButton.onClick = [this]
        {
            if (! isTimerRunning())
            {
                resetButton.setButtonText ("Confirm reset");
                startTimer (3000);
                return;
            }
            timerCallback();
            proc.trainer.resetStats();
            updateScore();
            if (onDisplayChanged) onDisplayChanged();
        };
        addAndMakeVisible (resetButton);

        replayButton.setTooltip ("Play again\nPlays the question once more (ear training).\n"
                                 "Ear: chord type: it follows the 'Play as' boxes. Untick the way it was played and it plays in a ticked way.");
        replayButton.onClick = [this] { fitStrumToTicks(); playQuestion(); };
        addAndMakeVisible (replayButton);

        for (int i = 0; i < 12; ++i)
        {
            auto* b = answerButtons.add (new juce::TextButton());
            b->onClick = [this, i]
            {
                if (mode() == QuizMode::IntervalName || mode() == QuizMode::EarInterval) answerInterval (i);
                else if (mode() == QuizMode::EarChord)                                    answerChord (i);
                else                                                                      answerName (i);
            };
            addAndMakeVisible (b);
        }

        promptLabel.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        promptLabel.setColour (juce::Label::textColourId, theme::text);
        promptLabel.setText ("Choose the strings and frets to practise, then press Start.", juce::dontSendNotification);
        addAndMakeVisible (promptLabel);

        feedbackLabel.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        addAndMakeVisible (feedbackLabel);

        scoreLabel.setColour (juce::Label::textColourId, theme::textDim);
        scoreLabel.setTooltip ("Score\nTotal questions, how many you got right, and your current streak of right answers in a row.");
        addAndMakeVisible (scoreLabel);

        memory.remember (modeBox, "mode");
        memory.remember (minFret, "minFret");
        memory.remember (maxFret, "maxFret");
        memory.remember (naturalsToggle, "naturals");
        memory.remember (adaptiveToggle, "adaptive");
        memory.remember (heatToggle, "heatMap");
        memory.remember (togetherToggle, "chordTogether");
        memory.remember (topDownToggle, "chordTopDown");
        memory.remember (bottomUpToggle, "chordBottomUp");
        proc.trainer.setAdaptive (adaptiveToggle.getToggleState());

        // A question that was open when the window closed comes back (without playing it again).
        if (question)
        {
            showPrompt();
            feedbackLabel.setColour (juce::Label::textColourId, proc.work.trainerFeedbackGood ? theme::good : theme::bad);
            feedbackLabel.setText (proc.work.trainerFeedback, juce::dontSendNotification);
            nextButton.setButtonText ("Next");
            askedAt = juce::Time::getMillisecondCounterHiRes();
        }
        refresh();
    }

    void TrainerPanel::timerCallback()
    {
        stopTimer();
        resetButton.setButtonText ("Reset stats");
    }

    void TrainerPanel::restoreUi()
    {
        memory.restoreAll();
        proc.trainer.setAdaptive (adaptiveToggle.getToggleState());
        refresh();
    }

    // -----------------------------------------------------------------------
    void TrainerPanel::refresh()
    {
        stringToggles.clear();
        const int count = proc.instrument.numStrings();
        for (int s = 0; s < count; ++s)
        {
            auto* t = stringToggles.add (new juce::ToggleButton (juce::String (s + 1) + " "
                                         + juce::String (pitchClassName (pitchClassOf (proc.instrument.tuning()[(size_t) s])))));
            t->setToggleState (true, juce::dontSendNotification);
            t->setTooltip ("String " + juce::String (s + 1) + " (" + juce::String (midiNoteName (proc.instrument.tuning()[(size_t) s])) + ")\n"
                           "Tick to include this string in questions. String 1 is the highest string.");
            t->onClick = [this] { applyFocus(); };
            addAndMakeVisible (t);
        }
        // Remembered string choice ("110111"), when it was made for this many strings.
        const auto ticks = memory.data().getProperty ("strings").toString();
        if (ticks.length() == count)
            for (int s = 0; s < count; ++s)
                stringToggles[s]->setToggleState (ticks[s] == '1', juce::dontSendNotification);

        proc.trainer.setInstrument (proc.instrument);
        updateAnswerButtons();
        applyFocus();
        updateScore();
        resized();
    }

    void TrainerPanel::applyFocus()
    {
        QuizFocus f;
        juce::String ticks;
        for (auto* t : stringToggles)
        {
            f.strings.push_back (t->getToggleState());
            ticks << (t->getToggleState() ? "1" : "0");
        }
        memory.data().setProperty ("strings", ticks, nullptr);
        f.minFret = (int) minFret.getValue();
        f.maxFret = (int) maxFret.getValue();
        f.naturalsOnly = naturalsToggle.getToggleState();
        f.chordTogether = togetherToggle.getToggleState();
        f.chordTopDown = topDownToggle.getToggleState();
        f.chordBottomUp = bottomUpToggle.getToggleState();
        proc.trainer.setFocus (f);

        if (onDisplayChanged) onDisplayChanged();
    }

    void TrainerPanel::updateAnswerButtons()
    {
        const bool intervals = mode() == QuizMode::IntervalName || mode() == QuizMode::EarInterval;
        const bool names = mode() == QuizMode::NameTheNote || mode() == QuizMode::EarPlayBack;
        const bool chords = mode() == QuizMode::EarChord;
        const auto& qualities = earChordQualities();

        for (int i = 0; i < 12; ++i)
        {
            auto* b = answerButtons[i];
            bool visible = intervals || names;
            if (intervals)
            {
                // Ear intervals go up to the octave: the first button means "octave" there.
                const juce::String name = (i == 0 && mode() == QuizMode::EarInterval) ? juce::String ("octave") : juce::String (intervalName (i));
                b->setButtonText (name);
                b->setTooltip ("Answer: " + name + " (" + juce::String (i == 0 && mode() == QuizMode::EarInterval ? 12 : i) + " half steps)");
            }
            else if (chords)
            {
                visible = i < (int) qualities.size();
                if (visible)
                {
                    b->setButtonText (juce::String (chordQualityName (qualities[(size_t) i])));
                    b->setTooltip ("Answer: " + b->getButtonText() + " chord");
                }
            }
            else
            {
                b->setButtonText (juce::String (pitchClassName (i, false)) + (pitchClassName (i, false) != pitchClassName (i, true)
                                  ? "/" + juce::String (pitchClassName (i, true)) : juce::String()));
                b->setTooltip ("Answer: " + b->getButtonText() + "\nYou can also click a piano key with this note name"
                               + juce::String (mode() == QuizMode::EarPlayBack ? ", a spot on the neck, or play it on your guitar." : "."));
            }
            b->setVisible (visible);
        }
        checkButton.setVisible (! intervals && ! names && ! chords);
        replayButton.setVisible (isEarQuiz (mode()));
        for (juce::Component* c : { (juce::Component*) &strumLabel, (juce::Component*) &togetherToggle,
                                    (juce::Component*) &topDownToggle, (juce::Component*) &bottomUpToggle })
            c->setVisible (chords);
        resized();
    }

    void TrainerPanel::playQuestion()
    {
        if (! question) return;
        // Chords are strummed (40 ms between strings) or all at once, intervals are played one note after the other.
        // The audio thread plays them at exact times, so the strum sounds the same every time.
        proc.allLiveNotesOff();
        const bool together = question->playTogether;
        const auto strum = question->mode == QuizMode::EarChord ? question->strum : ChordStrum::TopDown;
        auto spots = question->shown; // highest note first
        if (strum == ChordStrum::BottomUp) std::reverse (spots.begin(), spots.end());
        int delay = 0;
        std::vector<GuitarLabProcessor::TimedSpot> timed;
        for (const auto p : spots)
        {
            const int length = together ? 1400 : 650;
            timed.push_back ({ p, (double) delay, (double) (delay + length) });
            delay += together ? (strum == ChordStrum::Together ? 0 : 40) : 700;
        }
        proc.playTimed (timed);
        ignoreUntil = juce::Time::getMillisecondCounterHiRes() + delay + (together ? 1500 : 700);
    }

    void TrainerPanel::heard (const std::set<MidiNote>& sounding)
    {
        // "Ear: play it back": a new note from the guitar (or the DAW) answers the question.
        std::set<MidiNote> fresh;
        for (auto n : sounding) if (! lastHeard.count (n)) fresh.insert (n);
        lastHeard = sounding;
        if (! question || answered || question->mode != QuizMode::EarPlayBack || fresh.empty()) return;
        if (juce::Time::getMillisecondCounterHiRes() < ignoreUntil) return;
        answerName (pitchClassOf (*fresh.begin()));
    }

    double TrainerPanel::secondsSinceAsked() const
    {
        return (juce::Time::getMillisecondCounterHiRes() - askedAt) / 1000.0;
    }

    void TrainerPanel::fitStrumToTicks()
    {
        if (! question || question->mode != QuizMode::EarChord) return;
        std::vector<ChordStrum> ways;
        if (togetherToggle.getToggleState()) ways.push_back (ChordStrum::Together);
        if (topDownToggle.getToggleState())  ways.push_back (ChordStrum::TopDown);
        if (bottomUpToggle.getToggleState()) ways.push_back (ChordStrum::BottomUp);
        if (ways.empty() || std::find (ways.begin(), ways.end(), question->strum) != ways.end()) return;
        question->strum = ways[(size_t) juce::Random::getSystemRandom().nextInt ((int) ways.size())];
        question->prompt = earChordPrompt (question->strum);
        showPrompt();
    }

    void TrainerPanel::showPrompt()
    {
        if (! question) return;
        const int back = (int) history.size() - 1 - historyAt;
        promptLabel.setText (juce::String (question->prompt) + (historyAt >= 0 && back > 0 ? "   (" + juce::String (back) + " back)" : juce::String()),
                             juce::dontSendNotification);
        backButton.setEnabled (historyAt > 0);
    }

    void TrainerPanel::saveShown()
    {
        if (! question || historyAt < 0 || historyAt >= (int) history.size()) return;
        history[(size_t) historyAt] = { *question, clicked, missed, wrong, answered, proc.work.trainerFeedback, proc.work.trainerFeedbackGood };
    }

    void TrainerPanel::previousQuestion()
    {
        if (historyAt <= 0 || historyAt >= (int) history.size()) return;
        saveShown();
        showPast (historyAt - 1);
    }

    void TrainerPanel::showPast (int index)
    {
        historyAt = index;
        const auto& past = history[(size_t) index];
        question = past.question;
        clicked = past.clicked;
        missed = past.missed;
        wrong = past.wrong;
        answered = past.answered;
        proc.work.trainerFeedback = past.feedback;
        proc.work.trainerFeedbackGood = past.good;
        askedAt = juce::Time::getMillisecondCounterHiRes();
        showPrompt();
        feedbackLabel.setColour (juce::Label::textColourId, past.good ? theme::good : theme::bad);
        feedbackLabel.setText (past.feedback, juce::dontSendNotification);
        nextButton.setButtonText ("Next");
        if (isEarQuiz (question->mode))
        {
            fitStrumToTicks();
            playQuestion();
        }
        if (onDisplayChanged) onDisplayChanged();
    }

    void TrainerPanel::nextQuestion()
    {
        // Back was used: Next goes forward through the questions already asked first.
        saveShown();
        if (historyAt >= 0 && historyAt + 1 < (int) history.size())
        {
            showPast (historyAt + 1);
            return;
        }
        applyFocus();
        question = proc.trainer.next (mode());
        history.push_back ({ *question });
        if (history.size() > 50) history.erase (history.begin());
        historyAt = (int) history.size() - 1;
        clicked.clear();
        missed.clear();
        wrong.clear();
        answered = false;
        askedAt = juce::Time::getMillisecondCounterHiRes();

        showPrompt();
        feedbackLabel.setText ({}, juce::dontSendNotification);
        proc.work.trainerFeedback = {};
        nextButton.setButtonText ("Next");

        // Play the shown note(s), so you also train your ear (ear quizzes: strummed or one after another).
        if (isEarQuiz (question->mode))
            playQuestion();
        else
            for (auto p : question->shown)
            {
                proc.liveNoteOn (p.string, p.fret);
                const int s = p.string;
                juce::Component::SafePointer<TrainerPanel> safe (this);
                juce::Timer::callAfterDelay (700, [safe, s] { if (safe != nullptr) safe->proc.liveNoteOff (s); });
            }

        if (onDisplayChanged) onDisplayChanged();
    }

    void TrainerPanel::showResult (bool ok, const juce::String& detail)
    {
        answered = true;
        feedbackLabel.setColour (juce::Label::textColourId, ok ? theme::good : theme::bad);
        feedbackLabel.setText ((ok ? "Right! " : "Not quite. ") + detail + "   (" + juce::String (secondsSinceAsked(), 1) + " s)",
                               juce::dontSendNotification);
        proc.work.trainerFeedback = feedbackLabel.getText();
        proc.work.trainerFeedbackGood = ok;
        updateScore();
        if (onDisplayChanged) onDisplayChanged();

        // Right answers move on by themselves after a short pause.
        if (ok)
        {
            juce::Component::SafePointer<TrainerPanel> safe (this);
            juce::Timer::callAfterDelay (900, [safe, asked = askedAt]
            {
                if (safe != nullptr && safe->isShowing() && safe->answered && safe->askedAt == asked)
                    safe->nextQuestion();
            });
        }
    }

    void TrainerPanel::answerName (PitchClass pc)
    {
        if (! question || answered || (question->mode != QuizMode::NameTheNote && question->mode != QuizMode::EarPlayBack)) return;
        const bool ok = proc.trainer.answerPitchClass (*question, pc, secondsSinceAsked());
        showResult (ok, (question->mode == QuizMode::EarPlayBack && ! ok ? "You played " + juce::String (pitchClassName (pc)) + ". " : juce::String())
                        + "It is " + juce::String (pitchClassName (question->targetPc)) + ".");
    }

    void TrainerPanel::answerInterval (int semitones)
    {
        if (! question || answered || (question->mode != QuizMode::IntervalName && question->mode != QuizMode::EarInterval)) return;
        const bool ok = proc.trainer.answerInterval (*question, semitones, secondsSinceAsked());
        showResult (ok, "It is " + juce::String (question->interval == 12 ? "an octave" : "a " + juce::String (intervalName (question->interval))) + ".");
    }

    void TrainerPanel::answerChord (int index)
    {
        const auto& qualities = earChordQualities();
        if (! question || answered || question->mode != QuizMode::EarChord || index < 0 || index >= (int) qualities.size()) return;
        const bool ok = proc.trainer.answerChordQuality (*question, qualities[(size_t) index], secondsSinceAsked());
        showResult (ok, "It is " + juce::String (question->chord.name()) + " (" + juce::String (chordQualityName (question->chord.quality)) + ").");
    }

    void TrainerPanel::checkPositions()
    {
        if (! question || answered) return;
        if (question->mode != QuizMode::FindTheNote && question->mode != QuizMode::ArpeggioTones) return;

        const bool ok = proc.trainer.answerPositions (*question, clicked, secondsSinceAsked(), &missed, &wrong);
        showResult (ok, juce::String ((int) missed.size()) + " missed, " + juce::String ((int) wrong.size()) + " wrong.");
    }

    void TrainerPanel::updateScore()
    {
        const auto& t = proc.trainer;
        const int pct = t.totalAsked() > 0 ? (int) std::round (100.0 * t.totalCorrect() / t.totalAsked()) : 0;
        scoreLabel.setText ("Asked: " + juce::String (t.totalAsked()) + "   Right: " + juce::String (pct) + "%   Streak: "
                            + juce::String (t.streak()), juce::dontSendNotification);
    }

    // -----------------------------------------------------------------------
    void TrainerPanel::fretPressed (FretPos pos)
    {
        proc.liveNoteOn (pos.string, pos.fret);
        liveString = pos.string;

        if (! question || answered) return;
        if (question->mode == QuizMode::EarPlayBack)
        {
            answerName (pitchClassOf (proc.instrument.noteAt (pos)));
            return;
        }
        if (question->mode == QuizMode::FindTheNote || question->mode == QuizMode::ArpeggioTones)
        {
            auto it = std::find (clicked.begin(), clicked.end(), pos);
            if (it != clicked.end()) clicked.erase (it);
            else                     clicked.push_back (pos);
            if (onDisplayChanged) onDisplayChanged();
        }
    }

    void TrainerPanel::fretReleased()
    {
        proc.liveNoteOff (liveString);
        liveString = -1;
    }

    void TrainerPanel::pianoPressed (MidiNote note)
    {
        if (question && (question->mode == QuizMode::NameTheNote || question->mode == QuizMode::EarPlayBack))
            answerName (pitchClassOf (note));
    }

    std::vector<FretboardComponent::Mark> TrainerPanel::marks() const
    {
        std::vector<FretboardComponent::Mark> m;
        if (! question) return m;

        // Ear training: nothing on the neck until you answer, then where the notes were.
        if (isEarQuiz (question->mode))
        {
            if (answered)
                for (size_t i = 0; i < question->shown.size(); ++i)
                    m.push_back ({ question->shown[i], i + 1 == question->shown.size() ? theme::root : theme::chordTone, {}, true });
            return m;
        }

        // Question dots. For Name and Interval questions the name must stay hidden: label "?".
        for (size_t i = 0; i < question->shown.size(); ++i)
        {
            const bool hideName = ! answered && (question->mode == QuizMode::NameTheNote || question->mode == QuizMode::IntervalName);
            const auto colour = i == 0 ? theme::chordTone : theme::root;
            m.push_back ({ question->shown[i], colour, hideName ? "?" : juce::String(), true });
        }

        for (auto p : clicked)
        {
            const bool isWrong = std::find (wrong.begin(), wrong.end(), p) != wrong.end();
            m.push_back ({ p, answered ? (isWrong ? theme::bad : theme::good) : theme::accent, answered ? juce::String() : "?", true });
        }

        for (auto p : missed)
            m.push_back ({ p, theme::bad, {}, false });

        return m;
    }

    // -----------------------------------------------------------------------
    void TrainerPanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::background);
        g.setColour (theme::panel);
        g.fillRoundedRectangle (practiceArea.toFloat(), 6.0f);
    }

    void TrainerPanel::resized()
    {
        auto r = getLocalBounds().reduced (6);
        auto row = [&r] (int h = 26) { auto x = r.removeFromTop (h); r.removeFromTop (4); return x; };
        auto put = [] (juce::Rectangle<int>& x, juce::Component& c, int w) { c.setBounds (x.removeFromLeft (w)); x.removeFromLeft (4); };

        auto a = row();
        put (a, modeLabel, 36);
        put (a, modeBox, 160);
        put (a, backButton, 60);
        put (a, nextButton, 80);
        if (checkButton.isVisible())  put (a, checkButton, 80);
        if (replayButton.isVisible()) put (a, replayButton, 90);
        put (a, naturalsToggle, 150);
        put (a, adaptiveToggle, 160);
        put (a, heatToggle, 130);
        resetButton.setBounds (a.removeFromRight (114));

        auto b = row();
        put (b, stringsLabel, 50);
        for (auto* t : stringToggles) put (b, *t, 64);
        put (b, fretsLabel, 40);
        put (b, minFret, 150);
        put (b, maxFret, 150);

        if (strumLabel.isVisible())
        {
            auto s = row();
            put (s, strumLabel, 50);
            put (s, togetherToggle, 110);
            put (s, topDownToggle, 120);
            put (s, bottomUpToggle, 120);
        }

        r.removeFromTop (8);
        practiceArea = r.removeFromTop (182);
        r = practiceArea.reduced (12);
        auto prompt = row (32);
        scoreLabel.setBounds (prompt.removeFromRight (260));
        promptLabel.setBounds (prompt);
        feedbackLabel.setBounds (row (26));

        auto c = row (36);
        const bool intervals = mode() == QuizMode::IntervalName || mode() == QuizMode::EarInterval || mode() == QuizMode::EarChord;
        // Keep all answers reachable in a small DAW window. Long names get two rows of six.
        const int columns = intervals && c.getWidth() < 12 * 104 ? 6 : 12;
        const int w = (c.getWidth() + 4) / columns - 4;
        for (auto* btn : answerButtons)
            if (btn->isVisible())
            {
                if (c.getWidth() < w) c = row (36);
                put (c, *btn, w);
            }
    }
}
