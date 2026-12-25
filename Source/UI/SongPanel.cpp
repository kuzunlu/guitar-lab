#include "UI/SongPanel.h"
#include "Theory/ChordFinder.h"

#include <cmath>

namespace gl
{
    namespace
    {
        juce::String clock (double seconds)
        {
            const int s = std::max (0, (int) (seconds + 0.1));   // 0.98 s is 0:01
            return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
        }

        juce::String sureText (float sure)
        {
            return sure >= 0.6f ? "clear" : sure >= 0.25f ? "quite sure" : "not sure: check it by ear";
        }

        // The loudness picture between two times, as lines from the middle.
        void drawWave (juce::Graphics& g, const std::vector<float>& peaks, juce::Rectangle<float> area,
                       const std::function<double (float)>& secondsAt, juce::Colour colour)
        {
            if (peaks.empty()) return;
            g.setColour (colour);
            const auto clip = g.getClipBounds();
            const int from = std::max ((int) area.getX(), clip.getX()), to = std::min ((int) area.getRight(), clip.getRight());
            for (int x = from; x < to; ++x)
            {
                const auto a = (long long) (secondsAt ((float) x) * SongPlayer::kPeaksPerSecond);
                const auto b = std::max (a + 1, (long long) (secondsAt ((float) x + 1.0f) * SongPlayer::kPeaksPerSecond));
                float top = 0.0f;
                for (auto i = std::max (0LL, a); i < std::min (b, (long long) peaks.size()); ++i) top = std::max (top, peaks[(size_t) i]);
                const float h = std::max (1.0f, std::min (1.0f, top) * area.getHeight());
                if (a < (long long) peaks.size() && b > 0) g.fillRect ((float) x, area.getCentreY() - h * 0.5f, 1.0f, h);
            }
        }
    }

    // =======================================================================
    // SongView
    // =======================================================================
    void SongView::setView (double start, double zoom)
    {
        pxPerSecond = juce::jlimit (4.0, 600.0, zoom);
        const double shown = getWidth() / pxPerSecond;
        viewStart = juce::jlimit (0.0, std::max (0.0, proc.song.seconds - shown * 0.5), start);
        repaint();
        if (onViewChanged) onViewChanged();
    }

    void SongView::showPlace (double seconds)
    {
        const float x = xOf (seconds);
        if (x < 0.0f || x > (float) getWidth() * 0.92f) setView (seconds - getWidth() * 0.08 / pxPerSecond, pxPerSecond);
    }

    void SongView::movePlayhead (double seconds, int chord)
    {
        if (chord != sounding) { sounding = chord; playhead = seconds; repaint(); return; }
        const float before = xOf (playhead), now = xOf (seconds);
        if (std::abs (now - before) < 0.05f) return;
        playhead = seconds;
        for (float x : { before, now }) repaint ((int) x - 3, 0, 7, getHeight());
    }

    juce::Rectangle<float> SongView::cardArea (int i) const
    {
        const auto& c = proc.song.chords[(size_t) i];
        const float top = (float) (kRuler + kWave + 4);
        return { xOf (c.start) + 1.0f, top, std::max (2.0f, (float) ((c.end - c.start) * pxPerSecond) - 2.0f), (float) getHeight() - top - 2.0f };
    }

    int SongView::cardAt (juce::Point<float> p) const
    {
        return p.y >= (float) (kRuler + kWave) ? songChordAt (proc.song, secondsAt (p.x)) : -1;
    }

    int SongView::edgeAt (juce::Point<float> p) const
    {
        if (p.y < (float) (kRuler + kWave)) return -1;
        const auto& chords = proc.song.chords;
        for (int i = 0; i + 1 < (int) chords.size(); ++i)
            if (std::abs (xOf (chords[(size_t) i].end) - p.x) <= 4.0f) return i;
        return -1;
    }

    void SongView::paint (juce::Graphics& g)
    {
        const auto& song = proc.song;
        const auto clip = g.getClipBounds();
        g.setColour (theme::background);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);
        if (song.beats.empty()) return;

        drawWave (g, proc.work.songPeaks, { 0.0f, (float) kRuler, (float) getWidth(), (float) kWave },
                  [this] (float x) { return secondsAt (x); }, theme::noteBar.withAlpha (0.75f));

        // Beats and bars. Bar numbers where there is room for them.
        const float barWidth = (float) (60.0 / song.bpm * song.beatsPerBar * pxPerSecond);
        const int every = barWidth >= 34.0f ? 1 : barWidth >= 17.0f ? 2 : barWidth >= 8.0f ? 4 : 8;
        g.setFont (juce::FontOptions (12.0f));
        for (size_t i = 0; i < song.beats.size(); ++i)
        {
            const float x = xOf (song.beats[i]);
            if (x < (float) clip.getX() - 40.0f || x > (float) clip.getRight() + 1.0f) continue;
            const int offset = (int) i - song.firstDownbeat;
            const bool one = offset >= 0 && offset % song.beatsPerBar == 0;
            if (one)
            {
                g.setColour (juce::Colour (0xff3a3f4a));
                g.fillRect (x, 0.0f, 1.0f, (float) (kRuler + kWave));
                if (const int bar = offset / song.beatsPerBar; bar % every == 0)
                {
                    g.setColour (theme::textDim);
                    g.drawText (juce::String (bar + 1), juce::Rectangle<float> (x + 4.0f, 0.0f, 36.0f, (float) kRuler), juce::Justification::centredLeft);
                }
            }
            else if (barWidth >= 50.0f)
            {
                g.setColour (juce::Colour (0xff2a2e38));
                g.fillRect (x, (float) kRuler - 5.0f, 1.0f, 5.0f);
            }
        }

        // The chords.
        for (int i = 0; i < (int) song.chords.size(); ++i)
        {
            const auto& c = song.chords[(size_t) i];
            const auto r = cardArea (i);
            if (r.getRight() < (float) clip.getX() || r.getX() > (float) clip.getRight()) continue;
            const bool none = c.name.empty(), chosen = i == proc.work.songSelected, now = i == sounding;
            g.setColour (none ? theme::panel : now ? theme::sounding.withAlpha (0.22f).overlaidWith (theme::sounding.withAlpha (0.0f)) : theme::panelLight);
            g.fillRoundedRectangle (r, 6.0f);
            if (! none || chosen)
            {
                g.setColour (chosen ? theme::accent : now ? theme::sounding : juce::Colour (0xff343844));
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, chosen ? 2.0f : 1.0f);
            }
            if (none || r.getWidth() < 14.0f) continue;
            const bool unsure = c.sure < 0.25f;
            const juce::String text = juce::String (c.name) + (unsure ? " ?" : "");
            const float size = r.getWidth() >= 70.0f ? 20.0f : r.getWidth() >= 40.0f ? 15.0f : 11.0f;
            g.setColour (unsure ? theme::textDim : theme::text);
            g.setFont (juce::FontOptions (size, juce::Font::bold));
            // The name stays in view while its card is scrolled out at the left.
            const auto seen = r.withLeft (std::max (r.getX(), std::min (0.0f, r.getRight() - 60.0f))).reduced (2.0f, 0.0f);
            g.drawText (text, seen.withTrimmedBottom (r.getHeight() * 0.3f), juce::Justification::centred, true);
            if (r.getWidth() >= 60.0f)
            {
                const double beats = std::round ((songBeatAt (song, c.end) - songBeatAt (song, c.start)) * 2.0) / 2.0;
                g.setColour (theme::textDim);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (clock (c.start) + "   " + juce::String (beats, beats == std::floor (beats) ? 0 : 1) + (beats == 1.0 ? " beat" : " beats"),
                            seen.withTrimmedTop (r.getHeight() * 0.62f), juce::Justification::centredTop, true);
            }
        }

        g.setColour (theme::sounding);
        g.fillRect (xOf (playhead) - 1.0f, 0.0f, 2.0f, (float) getHeight());
    }

    void SongView::mouseMove (const juce::MouseEvent& e)
    {
        setMouseCursor (edgeAt (e.position) >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
    }

    void SongView::mouseDown (const juce::MouseEvent& e)
    {
        dragEdge = -1;
        dragMoved = dragSeek = false;
        if (proc.song.beats.empty()) return;
        const double at = secondsAt (e.position.x);
        if (e.mods.isPopupMenu())
        {
            if (e.position.y < (float) (kRuler + kWave) && onBarStart) onBarStart ((int) std::round (songBeatAt (proc.song, at)));
            return;
        }
        if (e.position.y < (float) (kRuler + kWave)) { dragSeek = true; if (onSeek) onSeek (at); return; }
        dragEdge = edgeAt (e.position);
        if (dragEdge < 0 && e.getNumberOfClicks() < 2 && onSelect) onSelect (cardAt (e.position));
    }

    void SongView::mouseDrag (const juce::MouseEvent& e)
    {
        if (dragSeek) { if (onSeek) onSeek (secondsAt (e.position.x)); return; }
        if (dragEdge < 0) return;
        if (! dragMoved)
        {
            if (std::abs (e.getDistanceFromDragStartX()) < 3) return;
            dragMoved = true;
            if (onEdgeStart) onEdgeStart();
        }
        if (onEdge) onEdge (dragEdge, songBeatAt (proc.song, secondsAt (e.position.x)));
    }

    void SongView::mouseUp (const juce::MouseEvent&) { dragEdge = -1; dragSeek = false; }

    void SongView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (edgeAt (e.position) >= 0) return;
        if (const int i = cardAt (e.position); i >= 0 && onSplit) onSplit (i, songBeatAt (proc.song, secondsAt (e.position.x)));
    }

    void SongView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (proc.song.beats.empty()) { juce::Component::mouseWheelMove (e, w); return; }
        const float move = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        if (e.mods.isCommandDown())
        {
            // The place under the mouse stays where it is.
            const double at = secondsAt (e.position.x), zoom = juce::jlimit (4.0, 600.0, pxPerSecond * std::pow (2.0, (double) move * 1.5));
            setView (at - e.position.x / zoom, zoom);
        }
        else setView (viewStart - move * 400.0 / pxPerSecond, pxPerSecond);
    }

    juce::String SongView::getTooltip()
    {
        const auto p = getMouseXYRelative().toFloat();
        const juce::String move = "\nMouse wheel = move along the song. Ctrl + wheel = zoom.";
        if (proc.song.beats.empty()) return "Song Chords\nOpen a song file, or drag one onto this place, to find its chords.";
        if (edgeAt (p) >= 0)
            return "Where the chord changes\nDrag this line left or right when the chord changes earlier or later. It goes to beats and half beats." + move;
        if (const int i = cardAt (p); i >= 0)
        {
            const auto& c = proc.song.chords[(size_t) i];
            juce::String tip = (c.name.empty() ? juce::String ("No chord") : juce::String (c.name)) + "\n" + clock (c.start) + " to " + clock (c.end);
            if (! c.name.empty()) tip << "\nHow sure: " << sureText (c.sure);
            return tip + "\nClick = hear it, see its shape and change it below. Double-click = cut it in two at that beat." + move;
        }
        return "The song\nClick = play from there. The numbers are the bars.\nRight click on a beat = a bar starts there (that beat is a \"1\")." + move;
    }

    // =======================================================================
    // SongOverview
    // =======================================================================
    void SongOverview::paint (juce::Graphics& g)
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour (theme::background);
        g.fillRoundedRectangle (area, 6.0f);
        const double all = proc.song.seconds;
        if (all <= 0.0 || getWidth() <= 0) return;
        const double each = all / getWidth();
        const auto xOf = [&] (double s) { return (float) (s / each); };
        const float left = xOf (view.viewStart), width = std::max (6.0f, xOf (view.getWidth() / view.pxPerSecond));
        g.setColour (theme::accent.withAlpha (0.14f));
        g.fillRoundedRectangle (juce::Rectangle<float> (left, 0.0f, width, area.getHeight()).getIntersection (area), 4.0f);
        drawWave (g, proc.work.songPeaks, area.reduced (0.0f, 4.0f), [each] (float x) { return x * each; }, theme::textDim.withAlpha (0.6f));
        g.setColour (theme::accent.withAlpha (0.8f));
        g.drawRoundedRectangle (juce::Rectangle<float> (left, 0.5f, width, area.getHeight() - 1.0f).getIntersection (area.reduced (0.5f)), 4.0f, 1.0f);
        g.setColour (theme::sounding);
        g.fillRect (xOf (view.playhead) - 1.0f, 0.0f, 2.0f, area.getHeight());
    }

    void SongOverview::mouseDrag (const juce::MouseEvent& e)
    {
        if (proc.song.seconds <= 0.0 || getWidth() <= 0) return;
        const double at = juce::jlimit (0.0, 1.0, (double) e.position.x / getWidth()) * proc.song.seconds;
        view.setView (at - view.getWidth() * 0.5 / view.pxPerSecond, view.pxPerSecond);
        if (onSeek) onSeek (at);
    }

    // =======================================================================
    // SongPanel
    // =======================================================================
    SongPanel::SongPanel (GuitarLabProcessor& p) : proc (p), view (p), overview (p, view)
    {
        for (auto* b : { &playButton, &openButton, &cancelButton, &slowerButton, &fasterButton, &moveOneButton, &noChordButton, &writeButton, &reharmButton })
            addAndMakeVisible (*b);

        playButton.getProperties().set ("look", "round");
        theme::primary (playButton);
        playButton.setTooltip ("Play / Stop\nPlays the song from the green line (also: Space). The chord that sounds is lit, and its shape "
                               "is on the big fretboard, so you can play along.\nClick in the song to play from another place.");
        playButton.onClick = [this] { togglePlay(); };
        openButton.setTooltip ("Open a song\nChoose a song file (WAV, MP3, FLAC, OGG or AIFF, at most 20 minutes), or drag it onto this tab. "
                               "Guitar Lab listens to the whole song and shows its chords as cards, at their real times.\n"
                               "It works best with a clear guitar or piano. In a full band most chords are right, but 7ths, slash chords and "
                               "jazz chords are often a guess: a card with a ? is one to check by ear.\n"
                               "The file stays where it is: a project only remembers its place and the chords.");
        openButton.onClick = [this] { chooseFile(); };
        cancelButton.setTooltip ("Cancel\nStops looking for chords. The song from before stays.");
        cancelButton.onClick = [this] { proc.songPlayer.cancelJob(); };

        for (auto* l : { &title, &status, &tempoLabel, &barLabel, &volumeLabel, &tempoBox, &chordTitle, &choicesLabel }) addAndMakeVisible (*l);
        title.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        title.setMinimumHorizontalScale (0.8f);
        status.setColour (juce::Label::textColourId, theme::textDim);
        chordTitle.setFont (juce::FontOptions (24.0f, juce::Font::bold));
        choicesLabel.setColour (juce::Label::textColourId, theme::textDim);
        for (auto [l, text] : { std::pair { &tempoLabel, "Tempo" }, { &barLabel, "Beats a bar" }, { &volumeLabel, "Song volume" } })
        {
            l->setText (text, juce::dontSendNotification);
            l->setColour (juce::Label::textColourId, theme::textDim);
        }

        tempoBox.setEditable (true);
        tempoBox.setJustificationType (juce::Justification::centred);
        tempoBox.setColour (juce::Label::backgroundColourId, theme::panelLight);
        tempoBox.setColour (juce::Label::outlineColourId, theme::outline);
        tempoBox.setTooltip ("Tempo\nThe song's usual tempo in beats per minute, found by listening. The beats follow the band when it gets "
                             "faster or slower.\nIf it is really wrong, click it, type the right tempo and press Enter: Guitar Lab listens again "
                             "with that tempo (your own changes to the chords are lost; Undo brings them back).\n"
                             "If it is only twice too fast or too slow, use / 2 and x 2.");
        tempoBox.onEditorShow = [this] { if (auto* e = tempoBox.getCurrentTextEditor()) e->setInputRestrictions (5, "0123456789."); };
        tempoBox.onTextChange = [this]
        {
            const double bpm = tempoBox.getText().getDoubleValue();
            const juce::File file = juce::File::isAbsolutePath (proc.songPath) ? juce::File (proc.songPath) : juce::File();
            if (hasSong() && bpm >= 30.0 && bpm <= 300.0 && std::abs (bpm - proc.song.bpm) > 0.6 && file.existsAsFile()) analyse (file, bpm);
            else changed();
        };
        slowerButton.setTooltip ("Half the tempo\nCounts the song half as fast (160 becomes 80): two beats become one. The chords stay at their places in the song.");
        fasterButton.setTooltip ("Double the tempo\nCounts the song twice as fast (80 becomes 160): every beat becomes two. The chords stay at their places in the song.");
        for (auto* b : { &slowerButton, &fasterButton })
            b->onClick = [this, b]
            {
                proc.rememberStep (kTab);
                if (! songDouble (proc.song, b == &fasterButton)) proc.dropLastStep();
                changed();
            };
        for (int n = 2; n <= 7; ++n) barBox.addItem (juce::String (n), n);
        barBox.setTooltip ("Beats a bar\nHow many beats a bar has: 4 for most songs, 3 for a waltz. It moves the bar lines, not the chords.");
        barBox.onChange = [this]
        {
            if (! hasSong() || barBox.getSelectedId() == proc.song.beatsPerBar) return;
            proc.rememberStep (kTab);
            proc.song.beatsPerBar = barBox.getSelectedId();
            proc.song.firstDownbeat %= proc.song.beatsPerBar;
            changed();
        };
        addAndMakeVisible (barBox);
        moveOneButton.setTooltip ("Move the 1\nMoves all bar lines one beat later, when the bars start on the wrong beat. After a whole bar they are "
                                  "back where they were.\nOr right click on a beat in the song: a bar starts there.");
        moveOneButton.onClick = [this]
        {
            if (! hasSong()) return;
            proc.rememberStep (kTab);
            proc.song.firstDownbeat = (proc.song.firstDownbeat + 1) % proc.song.beatsPerBar;
            changed();
        };
        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        volume.setRange (0.0, 1.0, 0.01);
        volume.setValue (0.8, juce::dontSendNotification);
        volume.setDoubleClickReturnValue (true, 0.8);
        volume.setTooltip ("Song volume\nHow loud the song is, next to your guitar and the built-in sound. Double-click = the normal volume.");
        volume.onValueChange = [this] { proc.songPlayer.setVolume ((float) volume.getValue()); };
        addAndMakeVisible (volume);

        addAndMakeVisible (view);
        addAndMakeVisible (overview);
        overview.setTooltip ("The whole song\nThe yellow frame is the part you see below. Click or drag to go to another place.");
        view.onSeek = overview.onSeek = [this] (double at)
        {
            at = juce::jlimit (0.0, std::max (0.0, proc.song.seconds), at);
            proc.songPlayer.setPosition (at);
            view.movePlayhead (at, songChordAt (proc.song, at));
            overview.repaint();
            updateChord();
        };
        view.onViewChanged = [this]
        {
            overview.repaint();
            memory.data().setProperty ("zoom", view.pxPerSecond, nullptr);
            memory.data().setProperty ("view", view.viewStart, nullptr);
        };
        view.onSelect = [this] (int i) { select (i, true); };
        view.onSplit = [this] (int i, double beat)
        {
            proc.rememberStep (kTab);
            const auto before = proc.song.chords.size();
            songSplit (proc.song, i, beat);
            if (proc.song.chords.size() == before) proc.dropLastStep();
            else proc.work.songSelected = i + 1;
            changed();
        };
        view.onEdgeStart = [this] { proc.rememberStep (kTab); };
        view.onEdge = [this] (int i, double beat) { songMoveEdge (proc.song, i, beat); changed(); };
        view.onBarStart = [this] (int beat)
        {
            proc.rememberStep (kTab);
            const int per = proc.song.beatsPerBar;
            proc.song.firstDownbeat = ((beat % per) + per) % per;
            changed();
        };

        addAndMakeVisible (shape);
        shape.onClick = [this] (int) { hearShape(); };
        for (int i = 0; i < 5; ++i)
        {
            auto* b = choices.add (new juce::TextButton());
            b->setTooltip ("Another reading\nThe song also sounds a bit like this chord. Click to use it instead; the chord from before stays here "
                           "as a choice.");
            b->onClick = [this, b] { rename (b->getButtonText()); };
            addChildComponent (b);
        }
        ownName.setTextToShowWhenEmpty ("Own name", theme::textDim);
        ownName.setTooltip ("Own name\nType the chord yourself (Am7, F#m7b5, D/F#...) and press Enter.");
        ownName.onReturnKey = [this]
        {
            const auto name = ownName.getText().trim();
            if (name.isEmpty()) return;
            if (! parseChordName (name.toStdString()) || name.containsChar (' '))
            {
                choicesLabel.setText ("\"" + name + "\" is not a chord name Guitar Lab knows.", juce::dontSendNotification);
                return;
            }
            ownName.clear();
            rename (name);
        };
        ownName.onEscapeKey = [this] { ownName.clear(); };
        addAndMakeVisible (ownName);
        noChordButton.setTooltip ("No chord\nTakes the chord away here (a break, or only drums). Nothing is written there in Play & Write.");
        noChordButton.onClick = [this] { rename ({}); };
        everyToggle.setTooltip ("Change every one like it\nOn = a new name goes to every card with the same chord in the song.\nOff = only this card changes.");
        addAndMakeVisible (everyToggle);

        theme::primary (writeButton);
        writeButton.setTooltip ("Write to Play & Write\nWrites every chord as a strummed shape into the tab, at its real time: the bars and the tempo "
                                "follow the recording (a new tempo where the band gets faster or slower).\n"
                                "It replaces what is in Play & Write; Undo there brings it back. "
                                "With Sync to host on, a DAW plays it at the DAW's tempo.");
        writeButton.onClick = [this]
        {
            if (! hasSong() || onWrite == nullptr) return;
            const auto written = songToPhrase (proc.song, proc.instrument);
            if (written.written > 0) onWrite (written);
        };
        reharmButton.setTooltip ("To Reharm Lab\nSends the chords and their lengths to the Reharm Lab, to look for other chords. "
                                 "It replaces the progression there; Undo brings it back.");
        reharmButton.onClick = [this]
        {
            if (hasSong() && onSendChords) onSendChords (juce::String (chordsForReharm (songSpans (proc.song))));
        };

        memory.remember (volume, "volume");
        memory.remember (everyToggle, "every");
        restoreUi();
    }

    SongPanel::~SongPanel()
    {
        proc.songPlayer.play (false);   // nothing could stop it while the window is closed
    }

    void SongPanel::restoreUi()
    {
        memory.restoreAll();
        proc.songPlayer.setVolume ((float) volume.getValue());
        view.pxPerSecond = juce::jlimit (4.0, 600.0, (double) memory.data().getProperty ("zoom", 60.0));
        view.viewStart = std::max (0.0, (double) memory.data().getProperty ("view", 0.0));
        triedPath.clear();
        refresh();
    }

    void SongPanel::refresh()
    {
        shape.inst = proc.instrument;
        shownName = "?";                // the shape again: the tuning may have changed
        changed();
    }

    void SongPanel::changed()
    {
        const bool song = hasSong();
        if (proc.work.songSelected >= (int) proc.song.chords.size()) proc.work.songSelected = -1;
        for (auto* c : std::initializer_list<juce::Component*> { &slowerButton, &fasterButton, &moveOneButton, &barBox, &tempoBox, &writeButton, &reharmButton,
                                                                 &noChordButton, &ownName, &everyToggle, &overview })
            c->setEnabled (song && ! working());
        view.setEnabled (song && ! working());
        view.setAlpha (working() ? 0.4f : 1.0f);
        openButton.setEnabled (! working());
        cancelButton.setVisible (working());
        tempoBox.setText (song ? (std::abs (proc.song.bpm - std::round (proc.song.bpm)) < 0.05 ? juce::String (juce::roundToInt (proc.song.bpm)) : juce::String (proc.song.bpm, 1)) : juce::String(), juce::dontSendNotification);
        barBox.setSelectedId (song ? proc.song.beatsPerBar : 4, juce::dontSendNotification);
        if (! working())
        {
            title.setText (song ? proc.songName : juce::String ("No song yet"), juce::dontSendNotification);
            juce::String s;
            if (proc.work.songProblem.isNotEmpty()) s = proc.work.songProblem;
            else if (song)
            {
                int count = 0;
                for (auto& c : proc.song.chords) count += ! c.name.empty();
                s << clock (proc.song.seconds) << "   key: " << juce::String (proc.song.key.name()) << "   " << count << (count == 1 ? " chord" : " chords");
                if (std::abs (proc.song.tuningCents) >= 15.0)
                    s << "   tuned " << juce::String (std::abs (juce::roundToInt (proc.song.tuningCents))) << " cents " << (proc.song.tuningCents > 0 ? "high" : "low");
            }
            else s = "WAV, MP3, FLAC, OGG or AIFF";
            status.setText (s, juce::dontSendNotification);
        }
        playButton.setEnabled (song && proc.songPlayer.isOpen() && ! working());
        view.sounding = songChordAt (proc.song, view.playhead);
        view.repaint();
        overview.repaint();
        repaint();
        updateChord();
    }

    // -----------------------------------------------------------------------
    // The file
    // -----------------------------------------------------------------------
    void SongPanel::chooseFile()
    {
        const juce::File last = juce::File::isAbsolutePath (proc.songPath) ? juce::File (proc.songPath).getParentDirectory()
                                                                           : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        chooser = std::make_unique<juce::FileChooser> ("Open a song", last, SongPlayer::fileTypes());
        juce::Component::SafePointer<SongPanel> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile()) safe->openFile (fc.getResult());
        });
    }

    void SongPanel::filesDropped (const juce::StringArray& files, int, int)
    {
        if (! files.isEmpty() && ! working()) openFile (juce::File (files[0]));
    }

    void SongPanel::openFile (const juce::File& file)
    {
        // A file that cannot be read changes nothing (syncFile opens the song from before again).
        proc.work.songProblem = proc.songPlayer.open (file);
        if (proc.work.songProblem.isEmpty()) analyse (file, 0.0);
        else { triedPath.clear(); changed(); }
    }

    void SongPanel::analyse (const juce::File& file, double bpm)
    {
        proc.songPlayer.play (false);
        SongOptions options;
        options.bpm = bpm;
        if (bpm > 0.0) options.beatsPerBar = proc.song.beatsPerBar;
        proc.songPlayer.startJob (file, true, options);
        title.setText (file.getFileNameWithoutExtension(), juce::dontSendNotification);
        changed();
    }

    void SongPanel::takeJob()
    {
        auto& job = proc.songPlayer.job;
        if (job == nullptr) return;
        if (! job->done.load())
        {
            if (job->chords)
                status.setText ("Listening for chords... " + juce::String (juce::roundToInt (job->progress.load() * 100.0f)) + "%", juce::dontSendNotification);
            return;
        }
        const std::unique_ptr<SongPlayer::Job> done = std::move (job);
        const auto path = done->file.getFullPathName();
        if (done->cancel.load() || done->error.isNotEmpty())
        {
            if (done->chords)
            {
                if (! done->cancel.load()) proc.work.songProblem = done->error;
                triedPath.clear();      // back to the song from before
            }
            changed();
            return;
        }
        proc.work.songPeaks = std::move (done->peaks);
        proc.work.songPeaksFor = path;
        if (done->chords)
        {
            proc.rememberStep (kTab);
            const bool other = path != proc.songPath || ! hasSong();
            proc.song = std::move (done->result);
            proc.songPath = path;
            proc.songName = done->file.getFileNameWithoutExtension();
            proc.work.songProblem.clear();
            proc.work.songSelected = -1;
            if (other)
            {
                view.playhead = 0.0;
                view.setView (0.0, 120.0 / (60.0 / proc.song.bpm * proc.song.beatsPerBar));   // a bar is about 120 px
            }
        }
        changed();
    }

    void SongPanel::syncFile()
    {
        if (working()) return;
        auto& player = proc.songPlayer;
        const auto path = proc.songPath;
        if (! hasSong() || ! juce::File::isAbsolutePath (path))
        {
            if (player.isOpen()) { player.close(); changed(); }
            if (hasSong() && triedPath != "-")
            {
                triedPath = "-";
                proc.work.songPeaks.clear();
                proc.work.songPeaksFor.clear();
                proc.work.songProblem = "The song file is not here, only its chords. Open the song to hear it.";
                changed();
            }
            return;
        }
        const juce::File file (path);
        if (player.file() != file && triedPath != path)
        {
            triedPath = path;
            const auto problem = player.open (file);
            if (problem.isNotEmpty()) proc.work.songProblem = problem + ". The chords are still here.";
            changed();
        }
        if (player.isOpen() && proc.work.songPeaksFor != path && player.job == nullptr) player.startJob (file, false, {});
        if (! player.isOpen() && proc.work.songPeaksFor.isNotEmpty() && proc.work.songPeaksFor != path)
        {
            proc.work.songPeaks.clear();
            proc.work.songPeaksFor.clear();
        }
    }

    // -----------------------------------------------------------------------
    // Playing
    // -----------------------------------------------------------------------
    void SongPanel::togglePlay()
    {
        if (! playButton.isEnabled()) return;
        proc.songPlayer.play (! proc.songPlayer.isPlaying());
        frame();
    }

    void SongPanel::timerTick()
    {
        takeJob();
        if (isShowing()) syncFile();
        frame();
    }

    void SongPanel::frame()
    {
        const bool playing = proc.songPlayer.isPlaying();
        if (playing != wasPlaying)
        {
            wasPlaying = playing;
            playButton.setButtonText (playing ? "Stop" : "Play");
            updateChord();
        }
        if (! playing || ! hasSong()) return;
        const double at = proc.songPlayer.position();
        const int chord = songChordAt (proc.song, at);
        const bool next = chord != view.sounding;
        const int x = (int) (view.playhead / proc.song.seconds * overview.getWidth());
        view.movePlayhead (at, chord);
        view.showPlace (at);
        overview.repaint (x - 3, 0, 8, overview.getHeight());
        if (next) updateChord();
    }

    void SongPanel::visibilityChanged()
    {
        if (! isVisible()) proc.songPlayer.play (false);   // another tab: the sound stops
    }

    // -----------------------------------------------------------------------
    // The chord shown
    // -----------------------------------------------------------------------
    int SongPanel::shownChord() const
    {
        return proc.songPlayer.isPlaying() ? view.sounding : proc.work.songSelected;
    }

    void SongPanel::select (int index, bool hear)
    {
        proc.work.songSelected = index;
        if (index >= 0 && index < (int) proc.song.chords.size() && ! proc.songPlayer.isPlaying())
        {
            const double at = proc.song.chords[(size_t) index].start;
            proc.songPlayer.setPosition (at);
            view.movePlayhead (at, index);
        }
        view.repaint();
        overview.repaint();
        updateChord();
        if (hear && ! proc.songPlayer.isPlaying()) hearShape();
    }

    void SongPanel::rename (const juce::String& name)
    {
        const int i = proc.work.songSelected;
        if (i < 0 || i >= (int) proc.song.chords.size()) return;
        const double middle = 0.5 * (proc.song.chords[(size_t) i].start + proc.song.chords[(size_t) i].end);
        proc.rememberStep (kTab);
        songRename (proc.song, i, name.toStdString(), everyToggle.getToggleState());
        proc.work.songSelected = songChordAt (proc.song, middle);     // neighbours with the same name were joined
        changed();
        if (! proc.songPlayer.isPlaying()) hearShape();
    }

    void SongPanel::updateChord()
    {
        const int i = shownChord();
        const auto* c = i >= 0 && i < (int) proc.song.chords.size() ? &proc.song.chords[(size_t) i] : nullptr;
        const juce::String name = c != nullptr ? juce::String (c->name) : juce::String();
        if (name != shownName)
        {
            shownName = name;
            shownShape = name.isEmpty() ? Voicing {} : songShape (name.toStdString(), proc.instrument);
            shape.shapes.clear();
            if (! shownShape.frets.empty()) shape.shapes.push_back (shownShape);
            if (const auto parsed = parseChordName (name.toStdString())) shape.root = parsed->root;
            shape.flats = proc.song.key.prefersFlats();
            shape.selected = shape.shapes.empty() ? -1 : 0;
            shape.setVisible (! shape.shapes.empty());
            shape.repaint();
            if (onDisplayChanged) onDisplayChanged();
        }
        // Changes are made to the selected card; while the song plays the names below only show what sounds.
        const bool edit = c != nullptr && i == proc.work.songSelected && ! working();
        chordTitle.setText (c == nullptr ? (hasSong() ? "Click a chord" : "") : c->name.empty() ? "No chord" : name, juce::dontSendNotification);
        juce::String info;
        if (c != nullptr && ! c->name.empty()) info << "How sure: " << sureText (c->sure) << ".";
        if (edit && ! c->others.empty()) info << " It could also be:";
        if (c == nullptr && hasSong()) info = "Hear it, see its shape and change it here. Drag the line between two cards to move the change.";
        choicesLabel.setText (info, juce::dontSendNotification);
        for (int k = 0; k < choices.size(); ++k)
        {
            const bool on = edit && k < (int) c->others.size();
            choices[k]->setVisible (on);
            if (on) choices[k]->setButtonText (juce::String (c->others[(size_t) k]));
        }
        for (auto* x : std::initializer_list<juce::Component*> { &ownName, &noChordButton, &everyToggle }) x->setVisible (edit);
    }

    void SongPanel::hearShape()
    {
        // A strum, low string first (the audio thread times it).
        std::vector<GuitarLabProcessor::TimedSpot> spots;
        double at = 0.0;
        for (int s = (int) shownShape.frets.size() - 1; s >= 0; --s)
            if (const int f = shownShape.frets[(size_t) s]; f != kMuted)
            {
                spots.push_back ({ { s, f }, at, 1500.0 });
                at += 22.0;
            }
        if (! spots.empty()) proc.playTimed (spots);
    }

    std::vector<FretboardComponent::Mark> SongPanel::marks() const
    {
        std::vector<FretboardComponent::Mark> m;
        const auto parsed = parseChordName (shownName.toStdString());
        if (! parsed || shownShape.frets.empty()) return m;
        for (auto p : shownShape.positions())
            if (proc.instrument.isValid (p))
                m.push_back ({ p, pitchClassOf (proc.instrument.noteAt (p)) == parsed->root ? theme::root : theme::chordTone, {}, true });
        return m;
    }

    std::map<PitchClass, juce::Colour> SongPanel::chordLayer() const
    {
        std::map<PitchClass, juce::Colour> layer;
        if (const auto parsed = parseChordName (shownName.toStdString()))
            for (int iv : parsed->intervals) layer[(parsed->root + iv) % 12] = iv == 0 ? theme::root : theme::chordTone;
        return layer;
    }

    // -----------------------------------------------------------------------
    void SongPanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme::panel);
        if (hasSong()) return;
        const auto r = view.getBounds().getUnion (overview.getBounds()).toFloat();
        g.setColour (theme::background);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
        g.drawText (working() ? "Listening to the song..." : "Drop a song here, or press Open song", r.withTrimmedBottom (r.getHeight() * 0.45f), juce::Justification::centredBottom);
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (14.0f));
        g.drawText ("You get its chords as cards at their real times, ready for Play & Write.", r.withTrimmedTop (r.getHeight() * 0.58f), juce::Justification::centredTop);
    }

    void SongPanel::resized()
    {
        const int w = getWidth();
        playButton.setBounds (12, 12, 40, 40);
        openButton.setBounds (62, 18, 120, 28);
        cancelButton.setBounds (w - 112, 18, 100, 28);
        title.setBounds (194, 10, w - 194 - 124, 24);
        status.setBounds (194, 32, w - 194 - 124, 20);

        int x = 12;
        const int y = 64;
        auto place = [&] (juce::Component& c, int width, int gap = 8) { c.setBounds (x, y, width, 28); x += width + gap; };
        place (tempoLabel, 54, 2);
        place (tempoBox, 60, 4);
        place (slowerButton, 44, 4);
        place (fasterButton, 44, 20);
        place (barLabel, 86, 2);
        place (barBox, 60, 8);
        place (moveOneButton, 100, 20);
        place (volumeLabel, 92, 2);
        place (volume, 130);
        writeButton.setBounds (w - 12 - 180, y, 180, 28);
        reharmButton.setBounds (writeButton.getX() - 8 - 120, y, 120, 28);

        overview.setBounds (12, 104, w - 24, 30);
        view.setBounds (12, 142, w - 24, 172);

        const int top = 326;
        shape.setBounds (12, top, ShapeGrid::kCardW, ShapeGrid::kCardH);
        const int left = shape.getRight() + 16;
        chordTitle.setBounds (left, top + 2, 240, 32);
        choicesLabel.setBounds (left, top + 36, w - left - 12, 22);
        for (int i = 0; i < choices.size(); ++i) choices[i]->setBounds (left + 4 + i * 98, top + 64, 90, 28);
        ownName.setBounds (left + 4, top + 102, 188, 28);
        noChordButton.setBounds (left + 200, top + 102, 90, 28);
        everyToggle.setBounds (left + 304, top + 102, 230, 28);
    }
}
