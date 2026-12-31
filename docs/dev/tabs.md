# Tabs in detail

What each tab does and the names in the code. Moved from CLAUDE.md.

1. **Guitar -> MIDI** (opens first) – real-time tracking of a real guitar from the audio input. Modes:
   - *Mono* (normal guitar, one cable, single notes): fastest; bends, slides, vibrato; string guessed from the
     hand position and (after Full calibration) tone colour; only taught chords.
   - *Poly* (normal guitar, one cable, chords too): several notes at once with per-note bends (`PolyTracker`).
   - *Hex* (hexaphonic pickup, one input per string): every string tracked on its own.
   Calibration wizard: tuning first, then Quick (silence, open strings, 12th fret, soft/hard) or Full
   (every fret on every string, ~37 chords in mono/poly, soft and hard picking on every string).
   One thing at a time: press Listen (or Space), play, OK, next; Back goes to the step before.
   The whole setup (settings, tuning, calibration) can be saved and loaded as **presets** (files, shared by all projects).
   **Intonation report** (`UI/IntonationView`): from a Full calibration, how far every fret plays from its open string.
2. **Play & Write** – play the neck live (drag = bend / slide) and write MIDI phrases (up to 2048 bars, `kMaxPhraseBars`) with
   hammer-ons, pull-offs, taps, palm mute, dead notes, harmonics, bends, slides, vibrato and strummed chords.
   **Record guitar** writes the tracked notes into the phrase as editable tab (`PhraseRecorder`), with an optional
   1-bar count-in. **Step input:** in Write mode, fretboard clicks AND real-guitar notes (`TrackerPanel::onTrackedNote`
   -> `PhrasePanel::guitarNote`, only while this tab is open and Record guitar is off) are written at the cursor;
   a click always moves the cursor one Step (A / D / S = toggles that set the Technique box to hammer-on / pull-off / tap, again = Normal, one at a time, `toggleKeyTechnique`; F = palm mute on / off (also for notes selected by hand); W / E = down / up stroke in the Pick box, also for notes selected by hand, again = none, `toggleKeyPick`; not held keys: a missed key-up left them stuck; Shift + click collects notes, letting go of Shift writes them in Write mode (`shiftChord`, checked in `timerTick`); Add chord writes them all at once, one Step
   long, and moves one Step; a note clicked in the tab view is replaced by the next note written (same spot and length),
   then **insert** is on (`insertMode`): each later note, chord or Enter rest first moves everything from the cursor on (all
   strings) right (`makeRoom`), until the cursor / selection is changed by hand, Undo or Write mode off; Backspace / Delete remove every note starting in the step before the cursor and move it back,
   `deleteStepBack`; with Write off, or a selection made by hand in the tab view (`selectionByHand`), they delete the selection; a neck click gives the keys back to the tab view). No bend / slide
   boxes: **Slide up / down** (`armSlide`, keys / \) arm the next written note: the note ending there on its string
   becomes `SlideTo` it (`slideStart` 0.75..0 = slower), else it slides in (`slideInLength`); Enter instead = slide out.
   **Bend up / down** (`armBend`, keys B / Shift + B): the next clicked fret is the pitch the note before bends up to (or
   comes back down to): `applyArmedBend` adds the move to its bend curve and makes it one Step longer (no new note); when
   it cannot, the clicked note bends on its own (up: fretted 2 lower and bent up into it; down: starts bent, comes down).
   With "Re-pick" on, the string is picked again while bent (a new note on the same fret starting at the bent pitch).
   The moves chain (each adds to the bend curve and one Step: `addBendMove`); **Bend 1/4** (key Q, Shift = down, `quarterBend`)
   adds a quarter-step move (quarter steps only here, never on the neck). Switching Re-pick with a slide selected changes it.
   **Curve strip** (`CurveStrip` in PhrasePanel, toggle "Curve", key `curveStrip`): the selected note's `bendSlideAt`
   curve; drag `BendPoint`s (snap 1/16 beat, 1/32 for short notes, quarter steps; Shift fine), double-click adds,
   right-click = remove / `BendPoint::shape` (into that point, `curveAt`: 0 smooth, 1 straight, 2 slow start, 3 fast
   start); slides: drag start / end (`slideStart`, `slideEnd`, slide in = `slideInLength`), `slideShape`. `slideSpan`
   is the one place that knows a slide's usual start and end (renderer and strip): it ends with the note (owner's wish). Saved at the end of the N line.
   **Vibrato page** (`vibratoPage`, tabs `pageTab`): `NoteEvent::vibratoCurve` (BendPoints: position, width, shape) is the
   width over the whole note, every wave touches it (`vibratoWidthAt` / `vibratoAt` in MidiRenderer, shared by the renderer
   and the strip; empty curve = `vibratoDepth` after `vibratoDelay`, as before); `vibratoCycles` (0 = by the speed; a new
   curve starts at 3, `makeVibratoCurve`), `vibratoWave` (0 smooth, 1 triangle, 2 square), `vibratoShape` = where it sits.
   Right-click = `vibratoMenu`. The Width slider scales a drawn curve (its widest point); choosing a speed sets cycles to 0.
   The strip's yellow line is the pitch as heard (`pitchAt`: bends, slides and vibrato). Height `kCurveHeight` (230);
   `range` leaves room past the curve (2 half steps above its top, 1 below the note or 2 below a lower pitch), fixed while
   a point is dragged, and a dragged point stays inside the strip (the room grows after the drag).
   While playing, the strip repaints each timer tick and draws the playhead (`playBeat`: `playheadBeat` + time since the block, at most 0.2 s) and a dot on the curve.
   Write mode off: Slide edits the slide into the selected note, Bend removes its bend. A press + drag on the neck in Write mode
   (`dragWrite`, `FretboardComponent::setDragHint` shows the dot and "bend full" / "slide to 12") writes on release: every
   turn of the drag is one move, one Step each, picked once (`Turns`, 0.6 back = a turn; the neck reports bend AND slide from
   the press, with small dead zones; `DragWrite::add` cuts the drag into runs of one kind, a new run when the other kind goes
   0.5 fret / 0.7 half step from where it rested, so one drag chains slides and bends; `moves()`, written by `writeMoves`;
   Shift + press + drag = `forChord`: the moves are kept in `chordMoves` and written with the chord, the other chord notes
   ring until the last move ends (oblique bends); a Shift press on a collected note takes it out only without a drag;
   the drag's speed is not used: slides are medium, a bend move takes the first 35% of its Step):
   bends in whole half steps (below the pressed pitch = fretted lower and pre-bent; Re-pick = each move after the first is a
   new picked note), or slides from fret to fret (10 -> 12 -> 10 = `SlideTo` chain, one note-on). Backspace cuts notes ringing into
   the step (`cutNote` takes back the bend move added there). A SlideTo whose target note follows (`slideTargetFollows`) is written "10/" + "12" in tab and notation, and
   `MidiRenderer` plays the pair as ONE note (no second note-on) unless `NoteEvent::slidePicked` ("Re-pick"
   switch: a shift slide, no slur in the notation). The "Guitar: melody / chord" box is for guitar notes only: chord stacks them until Enter /
   Next step and never replaces a note: a guitar note whose string is taken on that beat goes to another string with the same pitch
   (`freeSpot`). A note the tracker moves to another string (note-off + note-on of the same pitch at the same sample)
   moves in the phrase too; a real unison keeps both. While Write mode is on (tab open, not recording),
   `proc.stepInputMono` makes `rebuildTracker` swap Poly for Mono (one note at a time: no overtone ghosts);
   the editor timer sets it from `PhrasePanel::wantsOneAtATime` / `ReharmPanel::wantsOneAtATime` (and back).
   **Tap rhythm** (`startTapRhythm` / `tapRhythm` / `endTapRhythm`, state in `PhrasePanel::tapping`): the selected notes
   in time order are steps (notes starting together = one step); one count-in bar, then Play from the selection's start
   plays `proc.playbackPhrase` (the rest of the phrase if Backing is on, else nothing, longer so it does not loop); each
   tap (Tap keys box, default J, up to 2 keys, auto-repeat ignored via `held`; or a left click, `TabView::onTapClick`) =
   the playhead (`playheadBeat` + time since `playheadMs`), snapped by the Snap box from the bar start, after the step
   before; done when taps = steps (lengths kept, cut at the next step on the string; later notes move with the last step;
   one Undo). Esc / the button / Play stopped / window closed = everything back, no Undo step.
   The `TabView` is only as wide as its viewport (`PhrasePanel::placeTab` on every scroll; `tabContent` is the full, empty
   width; `TabView::viewX` = where it starts): a component wider than ~16384 px stopped drawing on Windows (bar 21 zoomed in).
   Writing past the end of the phrase adds a bar (up to `kMaxPhraseBars`) instead of going back to bar 1. Practice/edit tools: loop a section (drag in the ruler), metronome, zoom, multi-select
   (Ctrl + click, box drag; near or past the view's left / right edge the view scrolls, `Viewport::autoScroll` with
   `beginDragAutoRepeat`, box points kept in whole-tab px; Shift + D / Shift + A = `selectSide`, all strings: from the
   selection's first note on / up to its last note (their start columns, within 1e-3, stay in), no selection: notes starting
   at / before the cursor), copy/cut/paste (at the cursor; with a selection made by hand, the selected notes go and the paste starts at the first of
   them; pasted notes win: notes on their strings are cut or removed, `pasteClipboard`; notes copied from one string go to `tab.cursorString`, same frets, unless they replace a selection), move/transpose with buttons or keys. Export: MIDI, text tab, PDF tab, sheet music PDF,
   MusicXML, Guitar Pro 3 (`Midi/TabExport`). Gold chord names under the bar numbers show the harmony over time
   (`Midi/ChordTimeline`); "To Reharm Lab" sends them there. **Recommend** (below the controls): ideas for the chord at
   the cursor from the chords before it (`PhrasePanel::recommend`); click = into the chord builder + heard, double-click
   = written at the cursor (`addChordFromBuilder`), then the ideas for the next chord. A chosen chord's shapes come from
   `voicingsFrom` (the smoothest move from the chord before the cursor first); < > or clicking the idea again shows the
   others, and the shape shown is the one written. **Chord length** box (half bar / next bar = default / 2 bars / 4 bars /
   one step; ids 5, 1, 3, 4, 2): a written chord rings to the next half bar or bar line (plus 1 or 3 bars) and the cursor
   goes there. **Shorter / Longer** (Ctrl + Left / Right; Left / Right alone and < > move the first selected note to the next grid line, by the zoom, Shift = 64ths, Alt = 16ths, `nudgeSelection`; every
   edit lands on grid lines (selection drag: `moveFirst` snaps);
   moved left, the notes that ended where the selection started, on all strings, end where it now starts; moved right into the
   notes after it on its string, those and everything after them, all strings, move right as far as it goes past them,
   and the phrase grows: `moveSelection`): the end goes to the next / previous grid line (`stepLength`; a tuplet note: its unit) (growing into the next note on their string pushes it and everything after it, all strings, right: `makeRoom`); only the selected
   notes (each note of a chord has its own length); the phrase grows past the end. Pressing a note in the tab
   view and dragging moves its end as far as the mouse moves (`TabView::lengthNear`: a plain note's end snaps to the grid lines of the zoom (`snap`, `lineStep`; finer = zoom in, a
   finer length stays when zoomed out); a tuplet note in its own notes, and when they are 24 px apart or more, their
   halves down to its 64th (`shortestLengthOf`), thirds and sixths; right = longer, left = shorter, up / down does nothing; a label at the end says the length, `lengthWords`; `TabView::onLengthDrag`, one undo step per drag; Shorter / Longer still go by the grid lines or tuplet halves); a plain
   click there selects only that note. A note of a selection of 2+ notes pressed and dragged moves the whole selection
  (`TabView::onMoveDrag`: across = grid steps (by the zoom), up / down = other strings with the same frets, one undo step; on release `movedNotesWin`
  cuts or removes the notes under it, like paste); a click without a drag selects only that note. Ctrl + wheel zooms keeping the view edge on the mouse's half (`setZoom` with an anchor); right-button drag pans
   (`TabView::onPan`), a right-click without a drag deletes the note (on release). Digits typed with notes selected by hand set their fret (`setSelectionFret`; two digits within 0.8 s = 10..24, one undo step; slides
   keep their distance, a slide into its own target note aims at its new fret). With nothing selected, a click on an empty place also sets
   `TabView::cursorString` (the row; a small box): a typed digit writes that fret there (`writeNote`, the cursor moves one Step; a quick
   second digit changes it to 10..24, `typedNote`), with or without Write mode. A control changed with notes selected
   (`applyControlsToSelected`) sets only that setting on EVERY selected note (found by comparing with the shown note).
   Layout ("Studio Dark", same controls as before, only placed differently): `layoutTransport` = the strip under the
   neck (`commandArea`, drawn in `paint`): Play and Record guitar (round), tempo, Tap, the playing pills (From cursor,
   Count-in, Loop section, Metronome, Rhythm, Backing), then Undo, Clear, Export..., Drag MIDI, To Reharm Lab; one row when it
   fits, else two. Left column: `layoutEditRow` (Delete, Cut/Copy/Paste, moving the selection, Tap rhythm, Zoom), the
   tab view (`tabViewHeight()`: `kTabRowHeight` per string, no growth), the status line, the curve strip, the chord ideas, the Tonnetz. Right column:
   `layoutInspector` (`kInspectorWidth`, a card with captions over the boxes and lines between groups, `inspectorLines`):
   Write mode; Step/Snap/Rhythm...; Technique/Pick; Velocity/Accent; bends; slides/Re-pick; Let ring/Palm mute; Vibrato and
   Tremolo; Strum and the chord buttons; Bars/Pickup/Time/Groups/Key; Curve/Tonnetz. The controls live in `inspectorInner` inside `inspectorBox`
   (the card); `collapseButton` (remembered as "settingsHidden") slides it out to a `kCollapsedWidth` strip with an
   eased animation (`inspectorAnim`, `inspectorPos`); the tab view widens without being fitted again (`collapseClicked`).
   A new setting must also go into the list that moves the controls into `inspectorInner` (end of the constructor). `layoutInspector (…, false)` only
   measures; `heightFor (width)` = transport + the taller column. Put a new setting into the inspector group it belongs
   to. **Notes in the tab view** (owner's "idea 1"): the label in the top half of the string row, starting at the
   note's start and clipped at the next note on that string; the length bar in the bottom half (`noteBar`, accent
   when selected), so a label never hides a short note. `commit()` keeps one note per string per start time (the
   selected one, else the newest), whatever edit made the second one. Write mode off greys and disables the tab view and the edit buttons (`showWriteState`) and clears the selection. The **Tonnetz** (switch, `PhrasePanel::updateTonnetz`) shows
   the chords before the cursor, like Recommend; `heightFor` makes the page taller for it. A double-click on a chord card
   sends no second click (`ChordStrip::mouseDown`), so it never moves to the next shape.
3. **Chord Shapes** – type or pick any chord symbol (`Cmaj7`, `F#m7b5`, `G7#9`, `D/F#`, `E7alt`) and see every
   playable shape for this tuning as chord diagrams (`parseChordName` + `findShapes`).
4. **Reharm Lab** – (the main row has only Chords, Key, Reharmonize, Play, Undo, Clear all and Send to phrase; the rest is in groups with
   headings below, always visible: the owner did not want it behind a More button; `place` is the one
   layout for `resized` and `heightFor`. Reharmonize takes a new seed with every press.) **Suggestion cards**: a
   chosen chord shows cards "Instead of G" and "After G" (`cardIds`). RULE of the owner (2026-12-31) for every card to choose from (these, next
   chord ideas, Tonnetz, All changes): a click only HEARS it (`hear`, when the mouse lets go: a drag starts silent, the chord sounds when it is dropped), right click does nothing, and held and DRAGGED into one of the two rows it is
   inserted there. NOTHING is replaced directly: the user inserts, then deletes the old chord. How: the panel listens to the cards' mouse
   (`cardUnder` -> `carried`), `carryTo` moves the card that follows the mouse, scrolls the page and lets the rows make room
   (`ChordStrip::makeRoom`, `placeAt`), `dropCarried` inserts: Your chords = the row below gets it too (`insertTyped`, `placeBelow`, shared
   with paste), New chords = only there; no chords yet = both rows. The chosen chord stays chosen. Every chord put in is heard (`showUsed`, not while Play is on).
   RULES of the owner: on the two chord ROWS left click = choose + hear, right click = DELETE (`removeChords`; top row: the chord
   below goes too). A box drawn from an empty place (title lines, below the rows; the panel listens to the rows' mouse) marks cards
   (`ChordStrip::marked`, `mark`): Backspace / Delete / right click on one deletes them all, Esc lets go. **Clear all** empties both rows.
   **Ctrl + C / Ctrl + V** (`copyChords`, `pasteChords`, kept in `proc.work`): the marked chords, else the chosen one; pasted (inserted) after the
   marked / chosen chord of that row, else at the end of both; into the top row = the row below gets them too. The pasted ones are marked.
   On the rows too a click counts on release (`ChordStrip::clickOnRelease`); a chord dragged to another place sounds when it is dropped. A fingering (`shapeCards`) is used and heard with a click.
   Play & Write keeps click = hear, double-click = write for its ideas and Tonnetz. A typed chord (`useOwnChord`) comes after the chosen one. RULE of the owner: always ONE
   chord per suggestion, never two in one slot (`findSuggestions`; a ii-V = the ii, then the V). "After" cards =
   the insertions before the next chord; after the last chord = before the first.
   A card dragged left / right = another place (`ChordStrip::onReorder` -> `moveChord`,
   same ease in and out as the layers; top row: the chord below goes along with the chords inserted after it). RULE of the owner: the chords are an ORDER, timings stay: an inserted chord is as long as the chord before it, no other
   length ever changes (also Reharmonize, Remove). `TimedChord::from` ties a bottom chord to its typed one.
   (pointing at a chord card pops up its chord diagram: `ReharmPanel::showHoverShape`, a `ShapeGrid`)
   type a progression (`I V vi IV`, `Dm7 G7 Cmaj7`, lengths `C:2 G:2 Am F:8` or `| C G | Am |`,
   or drag the line between two chord cards), get substitutions
   (tritone sub, secondary dominant, borrowed chord, passing diminished, related ii-V, diatonic sub,
   backdoor dominant, extensions) with playable, voice-led voicings. **Undo** (`ReharmPanel::pushUndo` -> the app's
   `proc.rememberStep`; `restore` puts a step back): the input as last read (`proc.reharmInput`), key, bottom row and its voicings before each
   change (`parseInput` pushes unless called with false, e.g. by `refresh`; also Reharmonize, Reset, replaced, inserted and
   removed chords, dragged lengths, another fingering). **Play** loops the bottom row with its voicings, strummed, at `internalBpm`
   (a 5 ms `juce::Timer`, live notes; stops when the tab is hidden; `ChordStrip::playing` lights the card).
   The same round button as in the other tabs, and Space. Hearing any chord or card (`playVoicing`) and the first Shift + click stop it;
   using a card does not.
   **Send to phrase** (replace) and **Add at cursor** go through `onWriteToPhrase` -> `PhrasePanel::writeChords`, so
   Play & Write's Undo takes them back. Chords can also be entered on the neck, as in
   Play & Write (no Add chord button): **Shift + click** collects notes (`clicked`), letting go of Shift adds the chord (`timerTick` ->
   `addCollected`; meanwhile the neck shows only the notes chosen, then the chord added); Shift + drag = that note slides (`slid`): the chord, then the chord with the slides' LAST notes, when it is
   another one. The chord keeps EXACTLY the clicked strings and frets (owner's rule),
   also when a chord note is missing (`ownShape`) or the notes have no chord name: then the notes are the name, with dots, lowest first
   ("C.E.F#", read by `parseChordSymbol` as custom intervals; `chordToken` writes it). `TimedChord::frets` = the fingering in use,
   `TimedChord::entered` = as clicked (`proc.reharmShapes`, saved as "frets/entered"). The shape row starts with **Your fingering** and
   **Suggested** (`bestFingering`, Theory/Voicing: the usual shape the notes are part of, else as entered when complete and playable, else
   the nearest good one, at the same place on the neck).
   The chosen chord shows its other fingerings (`shapeCards`, `useShape`). `VoicingOptions::easyFirst` (this tab): open chords first, then the
   usual barre shapes, then small stretches; Chord Shapes sorts with `easierToPlay`. With **Guitar notes** on, tracked notes are
   collected one at a time (the owner does NOT want strummed chords taken; `guitarNote`, tracker like Mono meanwhile, a taken string ->
   same pitch on a free string) and Enter adds them. **Recommend** shows 4 ideas for the next chord
   (`Theory/ChordSuggest`: `guessKeys`, `nextChordIdeas` = hand-weighted harmony rules (role home/away/tension, root
   motion, shared notes, return home) with a reason each, `pickIdeas` = one per root; **Shuffle** = a seeded weighted
   random mix that avoids the chords shown before; **Spice** slider (both tabs) = how colourful Shuffle is: each idea
   has `colour` 0 plain / 1 some (9th, sus, secondary dominant, most borrowed) / 2 bold (tritone sub, 7b9 / 7#9, bVI,
   bIII), spice moves them up or down; Recommend itself (round 0) always shows the safe best), and a "Key and scales" box (`scalesForKey`, `scalesForChord` =
   the scale on the chord's root that holds its notes and stays closest to the key). With chord names (no Roman
   numerals) Recommend sets the key boxes to the guessed key. Names are spelled for the key (`chordNameInKey`: Eb for
   bIII, C#dim7 in D minor). **Tonnetz** (`Theory/Tonnetz`, `UI/TonnetzView` below the key box, behind the switch `showTonnetz`, off at first): the note grid
   (right = a fifth, up = a major third; major chord = triangle up, minor = down), the progression as a numbered path
   (each chord on its triangle nearest the one before), ideas outlined; click = hear, drag into a row = insert. Recommend
   names one-step neighbours ("one Tonnetz step (R)") and adds triads 2-3 P/L/R steps away as bold (colour 2) ideas.
   Spice on the grid: every triangle is tinted by its P/L/R steps from the last chord (green 1 = smooth, orange 2 =
   surprising, red 3+ = wild) and the Spice slider lights up one band (`TonnetzView::spice`); letters mark the moves
   from the last chord (P, L, R and the named bigger moves `tonnetzJump`: N = C <-> Fm, S slide = C <-> C#m,
   H hexatonic pole = C <-> Abm); dashed lines are the two cycles through it (`tonnetzCycle`: hexatonic = P and L in
   turn, 6 chords; octatonic = P and R in turn, 8). Recommend names N/S/H and, after one P/L/R step, suggests the
   next step round a cycle (with the whole cycle in the reason).
   Any chord is drawn by its notes (`tonnetzShape`: the closest set of grid points, `tonnetzFilled` / `tonnetzTouch`):
   maj7 / m7 = two triangles, 7 = a triangle and a note, dim / aug / sus / power chords = a line with a boxed name.
   **Tonnetz walk** (Reharm Lab, `tonnetzWalk`): a whole progression from the key's home chord, 1-3 steps a chord,
   weighted by Spice (in-key smooth steps .. N/S/H and cycles), the last chord close to the first; it replaces the
   progression and lists its moves in the key box. Chord cards spell names for the key (`chordNameInKey`).
5. **Trainer** – note-name, find-the-note, arpeggio and interval quizzes, focused on chosen strings
   and frets, weighted toward the player's weak spots, with a heat map. Ear training: interval, chord type (Play as
   tick boxes, shown only there: all at once / top to bottom = highest note first / bottom to top; each question picks
   one of the ticked ways, `QuizFocus::chordTogether` ..., `Question::strum`; unticking the open question's way changes it, `fitStrumToTicks`), Back / Next through the last 50 questions of the quiz (`PanelWork::trainerHistory`, `trainerAt`; answered ones keep their answer); questions play through `proc.playTimed` (the audio thread starts and stops the notes, so the 40 ms strum is exact; the built-in sound uses the same noise per note and string, so a chord sounds the same each time), and
   "play it back" (answered with the real guitar through tracking, or a click).
6. **Polyrhythm & Polymeter** (tab name) – layers of even steps over one shared cycle, or (**own length**,
   `PolyLayer::length` beats, 0 = the cycle; Offset = a knob, `OffsetSlider`: drag, Shift = 8x finer; + Layer under the rows adds a 1-step layer and selects it, always in the cycle (owner's rule: layers stay in Cycle whenever they can; `tidyBars` / `storeIn` put one that is as long as the cycle again back); Ctrl + D = `duplicateLayer` (copy under the selected one, new colour); X removes any layer, 0 layers is allowed; Length box: Cycle / 3..15 sixteenths or eighths / 1..16 beats) looping on
   their own (a polymeter: 5 vs 7 on 16ths). Time is in beats everywhere (`polyLayerBeats`, the audio clock, `polyPosition`);
   `polyPeriod` = when all heard layers start together again (lcm in 1/`kPolyGrid` = 1/240240 beat = 1680 x 11 x 13, so 5s, 7s, 11s and 13s in a
   beat fit; muted layers and, when no heard layer uses it, the cycle do not count; a muted layer stands still in every picture: `windowStart (layer)`); the lanes are
   full width under the table and always show `windowLength()` (the full period, at most 256 beats; the switch for it is gone, owner's wish) (C1, C2... = cycles, B1, B2... = a layer's bars; they restart each period; only own lengths heard = the ruler counts their common unit, 1..35 sixteenths, total at the right); Length box =
   a unit sub-menu (`kLengthUnits`, `PolyLayer::lengthUnit` remembers it) x any count; a hit can play only sometimes
   (`PolyNode::chance` / `hitChance`, "3?50" in the pattern, right-click in the step editor; `Polyrhythm::rollOnce` false =
   the audio thread rolls `polyDice` each time round, true = `polyRolledIn (p, layer, hit, loop)` (a hash of `rollSeed`,
   Re-roll = a new seed); writing to Play & Write writes every hit); Length = `countBox` x `unitBox`; **bars of
   one layer** (`PolyLayer::loops` 1..16 = how many; the code says loops): the pattern is one top-level group per bar, all as long
   (`polyBaseBeats`), or with `ownBars` each its own length (`barBeats`, `N` line): 7/8 then 9/8. Only that layer changes.
   **+ Bar** (`BarsView::appendBar`, `sizeBox`, `polyReadMeter`, `polyAppendBar`) = a new n/d bar of n hits at the end, never a copy; Shift + click = a copy.
   `polyAddBar` / `polyRemoveBar` / `polySetBarBeats` (steps keep their size when they fit) / `polyCopyLoop`; `polyLayerBeats` = all
   its bars, `hitAt` = shares of that, so audio / lanes / period need nothing special. **Bar view**
   (always there, no switch: owner's wish) = `BarsView` right above the step editor. Clicks as in the step editor: Alt + click / right click = one step
   more / fewer (the steps keep their size), Shift + click / right click = one bar more / fewer, click = `barBox` on the bar (`typeSize`, `polySetBarMeter`: the + Bar rule), right click = a menu (length, copy, remove,
   keep only this bar). `effectText` says what changes; over a bar the line shows the clicks. With one bar a new length becomes the layer's own Length. The rhythm's own bars (cycle numbers, Gaps, Speed up, time
   signatures: `polyBarAt` / `polyBarStart` / `polyBarLength` / `polySequenceBeats`) follow `polyBarLayer` = the first heard layer with
   `ownBars`, else every cycle is `cycleBeats`. An older text's `B` line (one bar list for all) becomes these bars on every
   "Cycle" layer in `polyFromText` (sounds the same; `testOldBarList`, `testLayerBars`).
   **Tap** / key T (`tapTempo`): the average of the last 8 taps, as in Play & Write.
   **1 step = ...** (`stepBeatButton`, `polySetStepBeats`): the same sound counted in other beats (lengths, offsets, BPM and the loop scaled together; Undo brings the loop back too). ALL hit timing goes through `polyForEachHit` (template, no allocation: audio, lanes,
   line-ups, flashes, writing) - use it for anything new; `PolyrhythmPanel::layerPhase` = where a layer is (ring,
   step editor); cycle numbers for Gaps / Speed up = `polyBarAt`; `polyLineUps (p, fromBeat)` = line-ups in that cycle;
   the lanes show the cycle that is playing (`windowStart`), so own-length layers move from cycle to cycle (the first hit of
   each bar is a bigger dot (7 px) with a bigger cross over it in a lighter shade of the layer colour; no marks, since vertical lines = where layers meet); own-length rings in the picture are dashed and turn on their own clock; writing fills the cycles
   written with each layer's loops. Presets include polymeters (`polyApplyPreset`: lengths, patterns, sounds). Own presets ("Save as preset...", My presets, Delete submenu): `saveSnapshot` / `loadSnapshot`, a `.glpoly` file = `polyToText` + a `VIEW full writeCycles` line (the parser skips unknown tags), saved with LF line endings (a CR would turn a trailing rest into a hit), in `%APPDATA%/Guitar Lab/Rhythm presets`.
   Polyrhythm details: (`Midi/Polyrhythm`: up to 16 layers, 1-256 steps each, a cycle / own length of up to 256 beats (`kMaxPolyBeats`),
   offset in beats (any amount; typed fractions like 1/3), sound, note, volume, mute / solo). **Split steps:** a layer's
   steps are a pattern (`PolyLayer::pattern`, text like `1 (2 3) 4 (5 6 7 8)`: numbers / x = hits, - = rest, a bracket
   group shares ONE step's time evenly, groups in groups up to 8 deep (`kMaxPolyDepth`), 4096 hits, 256 bars (`kMaxPolyLoops`), 31 parts a group, as in Play & Write; a bar up to 256 steps). Change it only with
   `polySetPattern` / `polySetSteps` / `polySetParts` / `polyToggleRest`: they also fill the plain arrays the audio thread
   uses (`numHits`, `hitAt`, `hitLength`, `hitStep`, `hitRest`). `pulses` = steps (the Steps box). In the lanes (an overview, no brackets: nesting made them unreadable): click a dot = rest; drag it up / down = its
   group gets more / fewer parts (Shift = that part on its own). **Step editor** (`UI/RhythmTreeView`, shared with Play &
   Write's Rhythm...: it shows a `RhythmTreeSource`, here `PolyrhythmPanel::LayerTree`, which keeps the bars and checkpoints; under the lanes, full
   width, the selected layer): blocks over time, groups above their parts (one row per level); click a group = zoom in
   (it fills the width, the path on top zooms out), hover + = split / one more part, - = remove the block (the others
   share its time), click a hit = rest. It edits the tree (`polyStepsOf` / `polyStoreSteps`). The Pattern box shows the
   selected layer's text; typing never joins bars (`polyTypePattern`: one ( ) per bar, or all steps in a row, else refused with a message).
   Bars are light grey (`isLoop`), groups of parts in the layer's colour. Drag a layer's number chip up / down: it follows the mouse,
   the others slide out of its way and it eases into place on release (`dragLayer` / `dropLayer`, `rowSlot`, ease in-out
   200 ms), then `moveLayer`. Colours belong to the layer (`PolyLayer::colour`, saved; a new layer gets an unused one). **Undo / Redo** (buttons, Ctrl + Z / Y = the app's Undo): `changed()`
   remembers `proc.work.polyCurrent` (the state before) with `proc.rememberStep (5, &polyCurrent)`; it starts a new step after a 0.5 s pause or a `checkpoint()` (a click, preset,
   pattern, layer added / removed), so a slider or split drag is one step. Drawing: only what moves is drawn every frame; the rest is a `StillPicture` (redrawn when its key changes), and `worked()` keeps what is worked out from the rhythm until it changes. Measure with `GuitarLabScreenshots <folder> --speed`. The audio thread's rhythms get their room once (`polyReserve`), so copying never allocates. `PolygonView` = one ring per
   layer (outside = layer 1), steps as polygon corners, split hits along the edges, a hand and a running dot per layer;
   `LanesView` = one row per layer under the layer table (`kRow` high; a `LayerRow` in the table = `kTableRow`), a cell per step; Ctrl + wheel = zoom (`zoom`, `viewAt` = share of the part shown; `keepView` keeps what you see when the
   rhythm gets longer; Shift + wheel / own thin bar = sideways; pages turn with the playhead; remembered as `lanesZoom`, `lanesFrom`); every x goes through `xOf`; gold = where layers meet
   (`polyLineUps`). Learn box (`polyLesson`: what it is, where they meet, how to count on the `polyCountingGrid` (the
   smallest grid holding every hit, up to 48) with a grid table, exercises slow to fast). Practice: Speed up
   (`polyBpmAt`: +step every N cycles up to a goal), Gaps (`polyCycleSounds`: every layer but 1 silent in some cycles).
   **Write to Play & Write** (`writePolyrhythmAt` via `PhrasePanel::writePolyrhythm`, one Undo; one-to-one with the tab):
   from the cursor's bar line (bar 1 in a pickup), each cycle / bar of the list becomes a phrase bar with its time
   signature (`meterOfBeats`: 4 = 4/4, 3.5 = 7/8, 1.25 = 5/16; not possible = bars kept, `metersImpossible`), its own
   tempo + Speed up become tempo changes (`polyBpmAt` per cycle; not with Follow DAW tempo; bar 1 = the Tempo setting,
   `PolyWriteResult::firstBpm`); after the written bars the old time signature and tempo come back. Then `writePolyrhythm`:
   each layer's notes first, then strings (highest note first: a free string, frets 0-15, then to 24, octaves moved; none
   left: a string whose layers never start a hit at the same moment, notes there end at the next start); `skipped` = the
   rest, named in the status line. **Keep accents while writing** switch (`keepAccentsToggle`, also Re-time selection): `polyAccented` hits become `NoteEvent::accent`
   at velocity 80 for all; off = no accents, velocity 100. **As heard** switch (`asHeardToggle`, remembered): Gaps (`polyCycleSounds`) and chance
   hits (`polyRolledIn`, as with Roll once) as they sound; off = every hit. Tuplets, also inside tuplets: the cycle in
   groups of whole beats of the time signature (gcd of steps and beats; 3 steps in 2 beats = one group), every level by
   `rhythmLeaves` (`Midi/RhythmTree`, the same as Play & Write's step editor); a layer late by part of such a group writes
   no marks when those groups are tuplets; several bars: no marks. Tested in `testPolyWriteAt`, `testNestedTuplets`.
   **Re-time selection** (`polyRetimeNotes` via `PhrasePanel::retimeSelection`, editor hook `onRetime`): selected notes keep
   pitches, move onto the hits of the layers aimed at them (`PolyLayer::target`: 0 = Chords, 1..8 = string, -1 = not
   used; "To tab" column; saved as the L line's last field), notes in order, looping, each rings to the next hit; notes no
   layer aims at stay. **+ Layer from selection** (`polyLayerFromNotes`, hook `selectedNotes`): own-length layer, hits at
   the note starts on the coarsest grid that holds them (1 .. 16 a beat, 11 and 13 too), whole beats long, at most 256 steps; its menu's
   "One layer per string" (`perString`) makes one layer per string, same length and start, `target` = that string.

- **Polyrhythm playback** runs on the audio thread with its own clock in cycles (`renderPolyrhythm`, every hit on its exact
  sample): each hit is a MIDI note (the layer's note) on `Polyrhythm::midiChannel` (default 10, 0 = off; note-off half a
  step later, `polyOffs`; the strings' channels are never used by default), and with the Built-in sound (`synthOn`) on, a
  `PercussionVoices` hit in the audio (`PolySound`: 5 that follow the note, kick, snare, hi-hat, 3 toms, crash and china = recordings in `Audio/Samples` (CC BY 4.0, name in LICENSE.txt, README and the manual), packed in with `juce_add_binary_data`; when playback stops every hit ends (`stop()`); saved as numbers, so new ones go at the end). Follow DAW tempo (`followTempo`): Play & Write's / the DAW's tempo, and while either
  transport plays, cycles = its beat position / cycle length. The UI edits `proc.polyrhythm` (plain fixed-size data, saved as `polyrhythm` text
  in the project) and calls `proc.polyChanged()`; the audio thread copies it with a try-lock. The panel reads
  `polyPosition` / `polyPositionMs` / `polyCyclesPerMs` and moves on smoothly between blocks (`VBlankAttachment`).
  Play stops when the tab is hidden or the window is closed (like the Reharm Lab's Play).
  **Copy and paste** (`copyText` / `pasteText`, Ctrl + C / Ctrl + V, text on the clipboard): the selection, else the step editor's block under the mouse
  (`RhythmTreeView::blockSpan`), as `PART 2` text (`Midi/PolyPart`: the blocks as they are, so rests, parts, chances and accents stay the same); else the selected layer as a one-layer `POLY 1` text (pasted as a new layer under the
  selected one). A typed pattern goes in as long as the block under the mouse; beside the blocks = a new layer.
  A paste **inserts** (`pastePart`): nothing is overwritten. **A layer on Cycle (`polyInCycle`) works with ratios** (`polyShareIn`; Backspace = `polyShareOut`): the blocks become siblings of the one beside them and
  share its group's (or the layer's) time; the layer and the cycle never change their length, also with Add in time on. The block beside = the hovered one or the selection (`RhythmTreeView::pasteBeside`), in the lanes the biggest that ends there.
  A layer with its own length works with lengths (`polyInsertPart`, `polyInsertPiece`): what comes after moves on, the layer gets longer. Place = the nearer end
  of the hit under the mouse, or after the selection (`pasteSpot`, `LanesView::pastePlace`; line = `theme::insertMark`). The mouse did not move since the last paste = after it.
  Such a layer that then lasts whole cycles goes back into the cycle with a bar per cycle (`polyIntoCycle`, only when nobody picked its length). Steps of another size come in as bars without an accent (as with Add in time); a copy of a whole bar next to a bar as long = a new bar.
  **The box** (`PolyrhythmPanel::box`, layers + beats into the part shown): a sideways drag in the lanes, snapped to the hits and rests of
  its layers (`LanesView::unitsOf`). It goes first for Ctrl + C. Delete = `silenceSelection`; Backspace = `removeSelection` (`polyShareOut` on Cycle, else `polyRemovePart`): the opposite of a paste.
  The same in the step editor for the selected layer (`RhythmTreeView::select`, shares of the layer; `canSelect` = only in this tab: a plain click acts on mouse up there). One of the two at a time.
  **The loop stays on its notes**: whatever adds or removes time calls `keepLoop` after `changed()` (`polyLoopAfter`; only for the longest layer you hear). The undo step keeps where the loop was and went (`AppStep::loopMoved`), and `setPolyLoop (.., moved)` lets the sound go on at the same note.
  **Under the mouse** (`PolyrhythmPanel::blockUnderMouse`: a block of the step editor, or a bar of the Bar view): marked in white in the lanes and in the Bar view.
  **The length line** (`LengthLine` under the lanes, `polyLengthText`): the whole selected layer, and the selection / the bar or block under the mouse, as a time signature, beats, 16ths, 32nds, 64ths (else triplets, quintuplets, septuplets).
  **Beats are shown as fractions** (`polyBeatsText` / `polyBeatsFromText`: 14 1/2, -1/8), never decimals; BPM and seconds stay decimals.
  **Add time after it** (menu of a bar in `BarsView`, `polyAddRest`): a silent bar of its own length, so no hit moves (a longer Cycle stretches every step).
  **Add in time** (`inTimeToggle`, `changeInTime`, `polyAddInTime` / `polyRemoveInTime`): Shift + click = a beat more after the block / the block away with its time; every other hit keeps its length. A step of another length than its neighbours becomes a bar of its own (`BarList` in Polyrhythm.cpp), with its accent off. Bars made this way may be as short as `kMinPolyPiece`.
  **Accents** (Ctrl + right click a block: `accentStep`, `polyToggleAccent`): free, on any note (`PolyNode::accent`, `PolyLayer::hitAccent`, "5!" in the pattern text, "-!" for a silent one); bars never change. A group's click goes on its first note (`polyHitOfPath`). **Accent bar starts** (`accentFirst`) makes every bar start louder too; the ones turned off by hand are the bits of `PolyLayer::plainBars` ("Q" line, "A" in older texts), and the switch clears the bits. Everything that sounds, draws or writes an accent asks `polyAccented`; `polyHasAccents` / `polyClearAccents` for the whole rhythm. New bars and joining bars: B held + click / right click a step (`barKeyDown`, `barAtStep`), or the Bar view's menu (`BarsView::splitBar` / `joinBar`, `polySplitBar` / `polyJoinBar`).
  The mouse wheel never changes a knob, slider or number box in this tab (`setScrollWheelEnabled (false)` on each): it scrolls the page.
  **Loop part** (`setPolyLoop`, `polyLoopStart` / `polyLoopEnd` = beats since Play, not saved, like Play & Write's Loop section):
  a drag in the lanes' ruler (`LanesView::snapped`: beats and every hit or rest of the layers you hear, Shift = free; a click there ends it, there is no switch); `renderPolyrhythm`
  jumps back on the exact sample. While it repeats (`polyLooping`), Speed up and Gaps count `polyRound` instead of cycles
  (`PolyrhythmPanel::cycleAt`). Only on the tab's own clock. Another rhythm (preset, flag, project) ends it; "1 step = ..." moves it along.
- **Rhythms under the tab** (Play & Write's Rhythm switch, `rhythmToggle`): the flags are in the phrase (`Phrase::rhythms`,
  `rhythmOn`, `openRhythm`; text lines Y, W, w), so Undo, projects and snapshots have them. At most `kMaxRhythmFlags`. One flag is
  **open**: its rhythm is `proc.polyrhythm` (the Polyrhythm tab), its text in the phrase is empty; `proc.openRhythm (flag)` swaps
  (that tab's `flagLabel` says which one it edits when there are several). `Midi/RhythmTrack` turns the flags into parts
  (`rhythmParts`, part i = flag i, each from its flag to the next), their tempos (`heardTempos`, `atHeardTempos`) and their hits as
  notes (`rhythmNotes`, for the MIDI file). `proc.updateRhythmBars()` (from `phraseChanged` / `polyChanged`) makes `underParts` and
  hands a copy to the audio thread (`underShared` -> `audioUnder`, fixed places: no allocation).
  While the phrase plays (own Play or the DAW), `renderPolyrhythm` takes Play's position: `polyUnderPhrase` cuts the block into the
  spans where each part sounds (again every round of the phrase; `playEnd` = a loop section's end or a selection's end). Tempo =
  the part's (not with its Follow DAW tempo; before the first flag the first one's): `tempoAt` on the audio thread, `playBpmAt` /
  `renderBpm` on the message thread; Speed up counts from the flag; with Sync on the DAW's tempo. `phrase.tempos` and the Internal
  tempo stay as they are, only unused (`heardPhrase()` = the phrase with the tempos Play has, for files and strums; `tempoNow()` =
  bar 1's, `tempoAtCursor()`). `setTempo` changes the rhythm at the cursor. `proc.rhythmLevel` = the Rhythm volume slider.
  Flags in the view: `TabView::rhythmFlags` (drag = move, click = `showRhythmMenu`). `polyWithPlay` = a rhythm runs with Play
  now, so the Polyrhythm tab's picture moves (while the open one sounds) and its Stop stops Play.
  **Bars from** (`barsFromBox`, `proc.rhythmBarsFrom`: -2 own, -1 the rhythm, 0.. a layer): while Rhythm is on the phrase really has the
  rhythm's time signatures (`polyBarsUnderPhrase`, a bar = `polyBarAsMeter`, groups from the layer's hits), so the metronome, bar
  numbers and files need nothing special. `Phrase::rhythmBars` keeps its own bars, keys and tempos as text (saved and undone with the
  phrase, lines R and O); `proc.updateRhythmBars()` (from `phraseChanged` / `polyChanged`) makes them again from there every time, so
  never edit `phrase.meters` while `rhythmBars.on()`. `polyOwnBarsBack` = back (keeps a length, keys and tempos changed meanwhile).
  Checked in `testRhythmTrack`, `testPolyBarsUnderPhrase`, `testPolyUnderPhrase` and the screenshot tool's `--check-ui`.
- **Sections** (`Phrase::sections`, text lines S; `SectionStrip` over the tab view, not greyed with Write mode off): a section goes
  to the next one. Click = `jumpToSection` (Play and a loop go along), right click / empty place = `showSectionMenu`. A new time
  signature or pickup moves sections and flags along with the notes (`setMeterFrom`, `setPickup`). Markers in the MIDI file.
- **Following Play** (`followPlay`, from `timerTick`): turns the page at 90 % of the width or when the line jumps out of view; waits
  after a scroll by hand until the line is in view again; not when all that plays is in view. **Space** = Play / Stop: `GuitarLabEditor::keyPressed`.
- Ear quizzes (`QuizMode::Ear*`) hide every dot until answered. "Play it back" is answered by
  `TrainerPanel::heard()` (the editor passes the sounding notes each tick while the Trainer tab is open);
  `ignoreUntil` skips the question's own notes.

## Song Chords (`UI/SongPanel`, tab 7)

- **Finding the chords** (`Tracking/SongChords`, `analyseSong`; no JUCE, offline, about 3 s for a 5-minute song): sound at 11 kHz ->
  onsets -> tempo + beats (dynamic programming) -> spectrum on a pitch grid -> `NoteFinder` (which notes with their overtones add up to
  the sound) -> treble and bass notes per half beat -> the best chain of chords (Viterbi; a change costs less on a beat) -> bars.
  `SongChord::sure` < 0.25 = the card shows "?". `others` = the next 5 names.
- Measured (`tools/benchmark/SongBench.cpp`, IDMT dataset4, electric guitar, the half not used for tuning; right root / also right
  major-minor type, of the time): guitar alone 80 / 74 %, with made-up drums, bass and melody 85 / 77 %; cards without "?" 83-87 % right,
  with "?" 68 %; the right root is the card's or one of its choices 91-96 %. NOT measured on real full songs.
  Tried without a gain on that half: a second window (8192), comparing repeated parts, taking the drums out first, a second longer listen
  at the unsure chords.
- **Changing and writing** (`Midi/SongTab`): `songRename` / `songSplit` / `songMoveEdge` / `songDouble`, `songToText` (saved as `song`),
  `songToPhrase` = strummed shapes (`songShape`: the most usual fingering) at their real times: phrase beat 0 = the song's first beat, beats
  before the first 1 = a pickup, a tempo change only where one tempo would be more than 30 ms off. Tests: `testSongChords`.
- **The file** (`Audio/SongPlayer`): `open` / `play` stream it from disk (`AudioTransportSource`), `startJob` reads it on its own thread
  (loudness picture, and the chords); `SongPanel::takeJob` takes the result over. JUCE's own readers only: the Windows Media one needs a DLL
  that some Windows editions do not have. The audio is never saved; `songPath` is left out of snapshots (it is a folder on the sender's
  computer). `syncFile` opens the song of a loaded project. The song stops when another tab opens or the window closes.
- `SongView` scrolls sideways (wheel, Ctrl + wheel = zoom), `SongOverview` = the whole song. Changes are Undo steps (`AppStep::song`).
