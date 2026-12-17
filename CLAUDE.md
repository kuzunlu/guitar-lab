# Guitar Lab

A VST3 audio effect plugin with MIDI output (plus a standalone app) for guitarists. Built with C++20 and JUCE.
Six tabs share one 24-fret neck (6, 7 or 8 strings, any tuning), a piano view at the bottom, and a
**chord analyser** at the right of the tab row (names the chord of whatever sounds: "Chord: Cmaj7/E").
Tab order (= the `Tab` enum in `PluginEditor.h`, = the `addTab` order):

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
2. **Play & Write** – play the neck live (drag = bend / slide) and write MIDI phrases (up to 512 bars) with
   hammer-ons, pull-offs, taps, palm mute, dead notes, harmonics, bends, slides, vibrato and strummed chords.
   **Record guitar** writes the tracked notes into the phrase as editable tab (`PhraseRecorder`), with an optional
   1-bar count-in. **Step input:** in Write mode, fretboard clicks AND real-guitar notes (`TrackerPanel::onTrackedNote`
   -> `PhrasePanel::guitarNote`, only while this tab is open and Record guitar is off) are written at the cursor;
   a click always moves the cursor one Step (holding A / D / S makes it a hammer-on / pull-off / tap, `writeNote`; Shift + click collects notes; Add chord writes them all at once, one Step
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
   Write mode off: Slide edits the slide into the selected note, Bend removes its bend. A press + drag on the neck in Write mode
   (`dragWrite`, `FretboardComponent::setDragHint` shows the dot and "bend full" / "slide to 12") writes on release: every
   turn of the drag is one move, one Step each, picked once (`Turns`, 0.6 back = a turn; `dragSlides` = the kind it made;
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
   Writing past the end of the phrase adds a bar (up to 512) instead of going back to bar 1. Practice/edit tools: loop a section (drag in the ruler), metronome, zoom, multi-select
   (Ctrl + click, box drag), copy/cut/paste (at the cursor; with a selection made by hand, the selected notes go and the paste starts at the first of
   them; pasted notes win: notes on their strings are cut or removed, `pasteClipboard`), move/transpose with buttons or keys. Export: MIDI, text tab, PDF tab, sheet music PDF,
   MusicXML, Guitar Pro 3 (`Midi/TabExport`). Gold chord names under the bar numbers show the harmony over time
   (`Midi/ChordTimeline`); "To Reharm Lab" sends them there. **Recommend** (below the controls): ideas for the chord at
   the cursor from the chords before it (`PhrasePanel::recommend`); click = into the chord builder + heard, double-click
   = written at the cursor (`addChordFromBuilder`), then the ideas for the next chord. A chosen chord's shapes come from
   `voicingsFrom` (the smoothest move from the chord before the cursor first); < > or clicking the idea again shows the
   others, and the shape shown is the one written. **Chord length** box (half bar / next bar = default / 2 bars / 4 bars /
   one step; ids 5, 1, 3, 4, 2): a written chord rings to the next half bar or bar line (plus 1 or 3 bars) and the cursor
   goes there. **Shorter / Longer** (Ctrl + Left / Right; Left / Right alone and < > move the first selected note to the next grid line, by the zoom, Shift = 64ths, Alt = 16ths, `nudgeSelection`; every
   edit lands on grid lines (selection drag: `moveFirst` snaps);
   moved left, the notes that ended where the selection started, on all strings, end where it now starts: `moveSelection`): the end goes to the next / previous grid line (`stepLength`; a tuplet note: its unit) (growing into the next note on their string pushes it and everything after it, all strings, right: `makeRoom`); only the selected
   notes (each note of a chord has its own length); the phrase grows past the end. Pressing a note in the tab
   view and dragging changes its length by the zoom's grid step (`lineStep`; a tuplet note by its own unit; right / up = longer, `TabView::onLengthDrag`, one undo step per drag); a plain
   click there selects only that note. A note of a selection of 2+ notes pressed and dragged moves the whole selection
  (`TabView::onMoveDrag`: across = grid steps (by the zoom), up / down = other strings with the same frets, one undo step; on release `movedNotesWin`
  cuts or removes the notes under it, like paste); a click without a drag selects only that note. Ctrl + wheel zooms keeping the view edge on the mouse's half (`setZoom` with an anchor); right-button drag pans
   (`TabView::onPan`), a right-click without a drag deletes the note (on release). Digits typed with notes selected by hand set their fret (`setSelectionFret`; two digits within 0.8 s = 10..24, one undo step; slides
   keep their distance, a slide into its own target note aims at its new fret). With nothing selected, a click on an empty place also sets
   `TabView::cursorString` (the row; a small box): a typed digit writes that fret there (`writeNote`, the cursor moves one Step; a quick
   second digit changes it to 10..24, `typedNote`), with or without Write mode. A control changed with notes selected
   (`applyControlsToSelected`) sets only that setting on EVERY selected note (found by comparing with the shown note).
   Layout (owner's order): the tab view first (right under the fretboard; at least `kTabViewHeight`, it gets a tall
   window's extra height), then the commands (play, record, undo, delete, cut/copy/paste, selection tools, zoom, export)
   in their own strip (`commandArea`, drawn in `paint`; it flows the same way, `layoutCommands`, the status text takes
   the rest of its row), then only writing settings: `layoutSettings` flows groups that
   stay together (a label and its box) left to right and starts a new row when a group does not fit; nothing is
   squeezed and `heightFor (width)` counts the rows. Add new settings as a group there. The **Tonnetz** (switch, `PhrasePanel::updateTonnetz`) shows
   the chords before the cursor, like Recommend; `heightFor` makes the page taller for it. A double-click on a chord card
   sends no second click (`ChordStrip::mouseDown`), so it never moves to the next shape.
3. **Chord Shapes** – type or pick any chord symbol (`Cmaj7`, `F#m7b5`, `G7#9`, `D/F#`, `E7alt`) and see every
   playable shape for this tuning as chord diagrams (`parseChordName` + `findShapes`).
4. **Reharm Lab** – (pointing at a chord card pops up its chord diagram: `ReharmPanel::showHoverShape`, a `ShapeGrid`)
   type a progression (`I V vi IV`, `Dm7 G7 Cmaj7`, lengths `C:2 G:2 Am F:8` or `| C G | Am |`,
   or drag the line between two chord cards), get substitutions
   (tritone sub, secondary dominant, borrowed chord, passing diminished, related ii-V, diatonic sub,
   backdoor dominant, extensions) with playable, voice-led voicings. **Undo** (`ReharmPanel::pushUndo` / `undo`, history in
   `proc.work.reharmUndo`): the input as last read (`proc.reharmInput`), key, bottom row and its voicings before each
   change (`parseInput` pushes unless called with false, e.g. by `refresh`; also Reharmonize, Reset, applied suggestions,
   dragged lengths, Next voicing). **Play** loops the bottom row with its voicings, strummed, at `internalBpm`
   (a 5 ms `juce::Timer`, live notes; stops when the tab is hidden; `ChordStrip::playing` lights the card).
   **Send to phrase** (replace) and **Add at cursor** go through `onWriteToPhrase` -> `PhrasePanel::writeChords`, so
   Play & Write's Undo takes them back. Chords can also be entered by playing, note by
   note (the owner does NOT want strummed chords taken): clicked frets (one per string, toggle) or, with **Guitar
   notes** on, tracked notes one at a time (`ReharmPanel::guitarNote`, tracker like Mono meanwhile, a taken string ->
   same pitch on a free string) -> **Add chord**. **Recommend** shows 4 ideas for the next chord
   (`Theory/ChordSuggest`: `guessKeys`, `nextChordIdeas` = hand-weighted harmony rules (role home/away/tension, root
   motion, shared notes, return home) with a reason each, `pickIdeas` = one per root; **Shuffle** = a seeded weighted
   random mix that avoids the chords shown before; **Spice** slider (both tabs) = how colourful Shuffle is: each idea
   has `colour` 0 plain / 1 some (9th, sus, secondary dominant, most borrowed) / 2 bold (tritone sub, 7b9 / 7#9, bVI,
   bIII), spice moves them up or down; Recommend itself (round 0) always shows the safe best), and a "Key and scales" box (`scalesForKey`, `scalesForChord` =
   the scale on the chord's root that holds its notes and stays closest to the key). With chord names (no Roman
   numerals) Recommend sets the key boxes to the guessed key. Names are spelled for the key (`chordNameInKey`: Eb for
   bIII, C#dim7 in D minor). **Tonnetz** (`Theory/Tonnetz`, `UI/TonnetzView` below the key box): the note grid
   (right = a fifth, up = a major third; major chord = triangle up, minor = down), the progression as a numbered path
   (each chord on its triangle nearest the one before), ideas outlined; click = hear, double-click = add. Recommend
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
   and frets, weighted toward the player's weak spots, with a heat map. Ear training: interval, chord type, and
   "play it back" (answered with the real guitar through tracking, or a click).
6. **Polyrhythm & Polymeter** (tab name) – layers of even steps over one shared cycle, or (**own length**,
   `PolyLayer::length` beats, 0 = the cycle; Length box: Cycle / 3..15 sixteenths or eighths / 1..16 beats) looping on
   their own (a polymeter: 5 vs 7 on 16ths). Time is in beats everywhere (`polyLayerBeats`, the audio clock, `polyPosition`);
   `polyPeriod` = when all start together again (lcm in 1/48 beats); `polyLineUps (p, fromBeat)` = line-ups in that cycle;
   the lanes show the cycle that is playing (`windowStart`), so own-length layers move from cycle to cycle (a tick marks
   each loop start); own-length rings in the picture are dashed and turn on their own clock; writing fills the cycles
   written with each layer's loops. Presets include polymeters (`polyApplyPreset`: lengths, patterns, sounds).
   Polyrhythm details: (`Midi/Polyrhythm`: up to 16 layers, 1-64 steps each,
   offset in beats (any amount; typed fractions like 1/3), sound, note, volume, mute / solo). **Split steps:** a layer's
   steps are a pattern (`PolyLayer::pattern`, text like `1 (2 3) 4 (5 6 7 8)`: numbers / x = hits, - = rest, a bracket
   group shares ONE step's time evenly, groups in groups up to 4 deep, 128 hits, 16 parts a group). Change it only with
   `polySetPattern` / `polySetSteps` / `polySetParts` / `polyToggleRest`: they also fill the plain arrays the audio thread
   uses (`numHits`, `hitAt`, `hitLength`, `hitStep`, `hitRest`). `pulses` = steps (the Steps box). In the lanes (an overview, no brackets: nesting made them unreadable): click a dot = rest; drag it up / down = its
   group gets more / fewer parts (Shift = that part on its own). **Step editor** (`RhythmTreeView`, under the lanes, full
   width, the selected layer): blocks over time, groups above their parts (one row per level); click a group = zoom in
   (it fills the width, the path on top zooms out), hover + = split / one more part, - = remove the block (the others
   share its time), click a hit = rest. It edits the tree (`polyStepsOf` / `polyStoreSteps`). The Pattern box shows the
   selected layer's text. Drag a layer's number chip up / down: it follows the mouse,
   the others slide out of its way and it eases into place on release (`dragLayer` / `dropLayer`, `rowSlot`, ease in-out
   200 ms), then `moveLayer`. Colours belong to the layer (`PolyLayer::colour`, saved; a new layer gets an unused one). **Undo / Redo** (buttons, Ctrl + Z / Y): `proc.work.polyUndo` /
   `polyRedo` hold `polyToText` states; `changed()` starts a new step after a 0.5 s pause or a `checkpoint()` (a click, preset,
   pattern, layer added / removed), so a slider or split drag is one step. `PolygonView` = one ring per
   layer (outside = layer 1), steps as polygon corners, split hits along the edges, a hand and a running dot per layer;
   `LanesView` = one row per layer next to its `LayerRow` controls, a cell per step; gold = where layers meet
   (`polyLineUps`). Learn box (`polyLesson`: what it is, where they meet, how to count on the `polyCountingGrid` (the
   smallest grid holding every hit, up to 48) with a grid table, exercises slow to fast). Practice: Speed up
   (`polyBpmAt`: +step every N cycles up to a goal), Gaps (`polyCycleSounds`: every layer but 1 silent in some cycles).
   **Write to Play & Write** (`writePolyrhythm` via `PhrasePanel::writePolyrhythm`, one Undo): each heard layer on its own
   string at its note (octaves moved to fit, frets 0-15), one note per hit, as long as the hit; tuplets (never nested):
   plain layers when the steps are off the 64th grid and the cycle splits into groups of whole beats (1-8), split layers
   per group directly in a step of whole beats; Gaps are not written.

## Build

Tools on the dev machine: Visual Studio Build Tools 2026 (MSVC 14.51), Windows SDK 10.0.26100,
CMake 4.3.1 (bundled with Build Tools). JUCE is fetched by CMake, pinned to tag `9.0.5`.

```powershell
cmd /c build.bat      # finds Visual Studio, CMake + Ninja in Release, then runs the tests
```

`build.bat` (also used by `tools/make-release.ps1`) always reconfigures, so the version from `git describe` stays
current. The first run downloads JUCE (~2 min). It ends with "All tests passed." and these outputs:
- `build/GuitarLab_artefacts/Release/VST3/Guitar Lab.vst3`
- `build/GuitarLab_artefacts/Release/Standalone/Guitar Lab.exe`
- `build/GuitarLabTests.exe`

The `build` folder must be a **Ninja** build. If it was made with another generator, delete it first
(CMake cannot switch generators in one folder).

The C++ runtime is static (`/MT`), so the plugin needs only Windows' own DLLs (no VC++ redistributable).
`COPY_PLUGIN_AFTER_BUILD` is off on purpose. Do not install the plugin into system folders without asking.
Inno Setup 6.7.3 is installed for the owner's user only (`%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe`).

### Plugin type and vendor (like MIDI Guitar 3)

- Guitar Lab is an **audio effect** (`IS_SYNTH FALSE`, VST3 category `Fx`) with MIDI in and MIDI out.
  It goes on the audio track the guitar is plugged into. Other tracks play its MIDI by routing
  (Ableton: MIDI track -> MIDI From = the guitar track, second box = Guitar Lab). Do not make it an instrument
  again: then Ableton only allows it on MIDI tracks and the guitar audio cannot reach it.
- **Guitar -> MIDI is the first tab and opens by default.** The `Tab` enum in `PluginEditor.h` must match
  the `addTab` order (Tracker, Play, Shapes, Reharm, Trainer, Polyrhythm). That tab also has the **Built-in sound** switch (same `synthOn` parameter as in
  MIDI / Sound settings): on to practise with Guitar Lab's own sound, off when the MIDI plays another instrument.
- `COMPANY_NAME` is `Kursat` (the vendor name DAWs show), the same as the owner's stream-bridge plugin.
- Keep `PLUGIN_MANUFACTURER_CODE Kuzu` and `PLUGIN_CODE GtLb` unchanged: together they are the plugin's ID.
  Changing them makes DAWs see a new plugin, and saved projects lose their Guitar Lab.

## Code layout

| Folder | What | Depends on JUCE? |
|---|---|---|
| `Source/Theory/` | Notes, instrument + tunings, chords + Roman numerals, reharm engine, voicing search (`findVoicings`, `findShapes` for any note set), trainer logic, `ChordFinder` (notes -> chord names, chord symbol -> notes), `ChordSuggest` (key guess, next-chord ideas, scales), `Tonnetz` (P/L/R moves, the grid) | **No** |
| `Source/Midi/` | `Phrase` (the note/technique model), `MidiRenderer` (phrase -> MIDI events), `PhraseRecorder` (tracked MIDI -> phrase notes), `TabExport` (tab text for a note; text tab, PDF, MusicXML and GP3 files), `ChordTimeline` (phrase -> chord names over time), `Notation` (phrase -> standard notation), `SheetMusic` (the sheet music PDF), `MusicGlyphs` (clef, notes, rests... as PDF paths), `PdfWriter`, `Polyrhythm` (the Polyrhythm tab's layers, line-ups, counting grid, lessons, writing into a phrase) | **No** |
| `Source/Tracking/` | `PitchDetector` (YIN on a downsampled copy), `Spectrum` (FFT, tone colour, chroma), `Calibration` + `CalibrationSession` (wizard logic), `GuitarTracker` (audio -> notes/bends/velocity/chords; runs `PolyTracker` in poly mode) | **No** |
| `Source/Audio/` | `PluckSynth`: small built-in plucked-string sound (one voice per MIDI channel); `PercussionVoices`: the Polyrhythm tab's hits (sine + noise, no samples) | Yes |
| `Source/UI/` | Fretboard, piano, top bar, the six tab panels (`ShapesPanel` = Chord Shapes, `PolyrhythmPanel`), `IntonationView`, theme + tooltip look, `Tooltip.h` (tooltips wait 1 s), `UiMemory.h` (panel state that survives closing the window). The top bar's **Manual** button opens `Manual/index.html` next to the app, else the latest GitHub release | Yes |
| `Source/PluginProcessor.*` | Parameters, state save/load, playback in sync with the host, live notes | Yes |
| `Source/PluginEditor.*` | Lays out the window and routes fretboard/piano clicks to the open tab | Yes |
| `Tests/CoreTests.cpp` | Plain asserts for `Theory/`, `Midi/` and `Tracking/` (no framework) | No |
| `installer/GuitarLab.iss` | Inno Setup 6 installer script | - |
| `docs/manual/` | The user manual (`index.html` + `img/`). Shipped in the release zip and the installer | - |
| `tools/make-manual-images.bat` | Makes `docs/manual/img` from the real plugin window, off-screen (`tools/screenshots`, CMake option `GUITAR_LAB_SCREENSHOTS`, build folder `build-manual`). Run `build.bat` first | - |
| `build.bat` | The build (CMake + Ninja with Visual Studio's toolchain), then runs the tests | - |
| `tools/make-release.ps1` | Builds, tests and packs a release (zip, installer, notes) into `build/release` | - |
| `README.md`, `LICENSE` | GitHub front page; licence = all rights reserved, JUCE under the JUCE 9 Starter licence | - |

Keep `Theory/`, `Midi/` and `Tracking/` free of JUCE, so they stay testable and could move to another plugin format.

## Rules that are easy to break

- **String index 0 is the HIGHEST string** (like tab). The UI shows "string 1" for index 0.
  Tuning boxes in the top bar are shown low-to-high, so they map `box i -> string (count - 1 - i)`.
- **One MIDI channel per string.** Highest string = `firstChannel` (default 2), next string = next channel.
  With MPE on, channel 1 is the master channel. Never put two strings on one channel: pitch bend is per channel.
- **Palm mute is a switch, not a technique** (`NoteEvent::palmMute`, like `letRing`), so it goes with any technique (a
  palm-muted hammer-on). `Technique::PalmMute` stays only for old phrases (loads as Normal + palmMute) and as the palm
  mute keyswitch's index (it wins over the technique's keyswitch). Tab view, text tab and PDF tab show palm mute and let
  ring as sections above the strings (`markSections`: marked notes within a beat, an unmarked note in between ends it;
  `Notation`'s P.M. / let ring spans use the same rule); `noteTabText` never writes them. A palm-muted note still rings
  into a legato note written right after it (`MidiRenderer`).
- **Built-in sound (`PluckSynth`)**: a note-on glides (no new pluck) only while the voice's note is still HELD (no note-off
  yet) and ringing, and its velocity is 90 or less; after a note-off it is always a new pluck (palm mutes, soft picks).
- **Strummed chords** (`Phrase::addChord`) are written with every note on the chord's spot; the strum is `NoteEvent::strumDelay`,
  added only by `renderPhrase` (the note sounds that much later and ends at the same place). Older phrases (notes written
  apart) are put back on one spot when loaded.
- Bends, slides and vibrato are **pitch bend**, limited by the bend range setting (default 12).
  Vibrato (`NoteEvent`): `vibratoDepth` = width in half steps (lowest to highest), `vibratoShape` 0 = up (default, a
  guitar without a bar), 1 = around, 2 = down; `vibratoPerBeat` > 0 = in time with the tempo (else `vibratoRateHz`). `MidiRenderer` fits whole waves
  from the vibrato's start to the note's end (the speed moves a little), so it always ends on the note's pitch; Around also
  gets smaller over its last half wave. Phrases
  saved before these fields had the depth as the swing each way: they load as around, twice as wide. `tremolo` = tremolo
  picking, picks a beat (`MidiRenderer` repeats the note-on; slashes on the stem in the sheet music).
  `setupMessages()` sends the MPE zone (RPN 6) and bend range (RPN 0) at playback start.
- Inside `MidiRenderer`, events on the same beat are ordered: note-off, then controls/bends, then note-on.
  Legato notes (hammer/pull/tap, slide target) overlap the previous note by `legatoOverlapBeats`.
- **Audio thread safety:** the UI edits `proc.phrase` / `proc.instrument` on the message thread and then
  calls `proc.phraseChanged()`, which renders new events and swaps them in under a `SpinLock`.
  The audio thread only uses `ScopedTryLock` and never allocates or frees the event vectors.
  Live notes from the UI go through `juce::MidiMessageCollector`.
- After changing anything that affects MIDI output, call `proc.phraseChanged()`.
- **Tracking:** `GuitarTracker::prepare` allocates, so the tracker is built on the message thread in
  `proc.rebuildTracker()` and swapped in under `trackerLock` (audio thread: `ScopedTryLock` only).
  Call `rebuildTracker()` after changing the calibration, the instrument, or any `track*` parameter
  (parameter changes do it by themselves through `parameterChanged`).
- The input buffer shares channels with the output, so `processBlock` copies the guitar input to
  `inputCopy` BEFORE clearing the buffer.
- Analysis frames go to the UI through `frameFifo` (lock-free). The editor timer must drain it every tick,
  even when the Guitar -> MIDI tab is hidden.
- While `proc.calibrating` is true the tracker runs but sends no MIDI. The wizard rebuilds the tracker with an
  empty calibration first, so in hex mode frame channels are raw input numbers (needed to find the channel map).
- A calibration only fits the tuning it was made for (`cal.tuning`). With another tuning, `rebuildTracker()`
  keeps only the loudness values and drops the per-string cents and channel map.
- Spectrum work (tone colour, chroma) runs on the audio thread only every 4th hop while calibrating
  (`TrackerSettings::features`), and otherwise once per note start (string guess) or at ~60 ms (chord check).
  Keep it that way: an FFT on every hop for 8 strings is too expensive.
- Mono chords: the single note starts at once (low latency); about 60 ms later, if the chroma matches a
  taught chord, the note is swapped for the whole shape. Do not delay single notes to wait for chords.
- Mono legato: a pitch jump of 7+ half steps inside a ringing note must hold for 3 readings (~10 ms) before it becomes a
  new note. Such jumps are mostly an overtone read for a moment; on real licks this removed ~70% of the too-high notes.
- **Mono and Poly have their own knobs** (the owner expects different things from them): Speed / safety and Sensitivity
  are `trackStability` / `trackSensitivity` for mono and hex, `trackStabilityPoly` / `trackSensitivityPoly` for poly
  (`ParamIDs::stabilityFor (mode)`; the panel re-attaches the sliders when the mode changes; older projects and presets
  copy the shared value into the poly one). The tracker uses the values of the mode that listens NOW (Write mode's Mono
  uses Mono's). Make new tracker settings per mode too.
- **Pitch window (mono, `trackPitchWindow`, 2..8, 8 = "full" = classic, default 4):** `PitchDetector::setWindowWaves`
  compares, for each lag, only the newest N waves of that pitch instead of a window sized for the lowest note, so high
  notes start sooner. Never used by Poly's clear-note check or while calibrating (classic window there).
- **Wait after pick (poly, `trackWaitPoly`: Off / 11 / 21 / 43 ms = `waitFrames` 0/1/2/4, default Off).** The learned
  judge is ALWAYS learned with the default settings (wait 0, safety 3), not the knobs: measured on IDMT (benchmark
  `--detail mismatch`), the default judge is as good or better (found minus wrong) at every other wait / safety than a
  judge learned at that setting, so the knobs can change without a new calibration. With it, wait 11 ms: single-note
  licks wrong 40.8% -> 31.5%, found 92.1% -> 91.7%. Hysteresis is greyed out when a learned judge is in use (the judge
  decides instead of that rule).
- **Record guitar:** while `proc.recordingGuitar` is true, every tracker MIDI message is stamped with a beat
  and sent through `recordFifo` to `PhrasePanel`, which feeds `PhraseRecorder`. The clock is chosen once when
  recording starts: DAW / Play position if running (notes keep their place in the bar), else a free clock at
  the current tempo. Notes are added on Stop with one undo step; recording starts at the first note.
- `PhraseRecorder` depends on the tracker's message order: on a legato change the tracker sends
  *bend (new note) -> note-on (new) -> note-off (old)* at the same time, so a bend with the same beat as a
  legato note-on belongs to the new note. A short single note that ends exactly where a chord with the same
  pitch starts is the tracker's chord swap and is dropped. Keep both in sync if the tracker changes.
- Recorded bends keep their exact curve (so the sound is faithful); the tab text rounds them to half steps.
- **Poly mode (`PolyTracker`)**, ~90 analyses a second: low-pass + downsample to ~12 kHz, 30 Hz low cut,
  2048-point FFT with a low-latency window (fast fall over the last 256 samples) on a log scale (3 bins per
  semitone), square-rooted, explained by NMF (KL, 15 rounds, warm start) with fixed fingerprints plus a noise
  fingerprint. Without calibration: one fingerprint per pitch (`1/h^1.3`). After a Full calibration: one per string
  and fret, from that spot's **attack fingerprint** (harmonics 2-16 measured 40-70 ms after the pick, `H` lines in
  the calibration file); a pitch's activation is the sum of its fingerprints. The after-attack tone colour is NOT used
  (it made Poly worse). Notes start after `stableFrames - 1` frames (+1 below 105 Hz) and must pass:
  enough share of the energy, not a harmonic "ghost" of a louder note (`isGhost`), own harmonic peaks
  (`hasHarmonicPeaks`), not inside a ringing note's bend (`isClaimed`). **Hysteresis** (`trackHysteresis`, 0..1,
  default 0 = off): a pitch at +12/19/24/28/31 above a LOUDER note picked in the last ~8 frames (a candidate, a note
  whose energy jumped at the attack, or a young note; re-picked notes do not count, or arpeggios break) needs up to
  4x more share. It never delays a note. **Clear-note veto** (always on): voice 0's one-note pitch detector still runs in
  poly mode and hands each reading to Poly (`PolyTracker::hint`, stamped with its input sample, so Poly never uses a
  reading from after its own analysis). When it hears one note clearly (clarity > 0.9, 2 readings in a row) and that note
  was just picked (not ringing for 8+ frames, not re-picked), Poly starts no note at +12/19/24/28/31 above it. On real
  licks this halved the wrong notes on single notes; it costs ~3% of the notes in chord licks (an exception for
  "another note in the same pick" was tried and let most mistakes back in).
  **Learned note scorer (after a Full calibration):** `cal.net` (`NoteNet` in `Calibration.h`, saved as `N`/`NM`/`NS`/`NW`/
  `NB`/`NO` lines) decides INSTEAD of the rules above whether a possible new note starts. It sees 40 features
  (`PolyTracker::noteFeatures`: the rules' measures, when the note's energy started compared with its louder "parent"
  below (the short spectra of the last 4 analyses), how much more there is than the calibrated parent makes alone, and
  the clear-note detector). `Tracking/NoteLearner`: the wizard keeps ~1 s of audio per fret (`CalibrationAudio`,
  `captureFretAudio`: copied from `tunerRing` 0.6 s after a fret is OK; saved to AppData\Guitar Lab\Calibration
  audio\latest.glaudio on Save), and after **Finish** on the Done page `learnNoteNet` mixes them into chords/arpeggios/
  melodies with known notes, trains a small network (24 tanh units, Adam) on what Poly saw, and sets its strictness on
  another mix ("balanced" = best found-minus-wrong + 1). It runs on a thread in `proc.work.calLearning` (1-2 min);
  Save / Try it wait for it. Benchmark (IDMT, `tools/benchmark --detail learn3`): chord licks 74.3% / 76 wrong ->
  76.5% / 22.5, single-note licks 89.1% / 67 -> 92.1% / 41, ~5 ms faster. Without such a calibration nothing changes.
  The learning uses default tracker settings; the scorer only fits the guitar and setup it was learned on.
  It also learns from the calibration's chord steps: `captureFretAudio` keeps each chord's audio since Listen
  (`CalibrationAudio::shapes`, file version 2) and `shapeMixes` turns every strum into known notes. **Extra Poly
  practice** (wizard switch, `polyExtraShapesFor`, ~39 steps): octaves, fifths, 12ths, thirds and sixths, played like
  chords; `ChordTemplate::learnOnly` keeps them out of `cal.chords` (Mono would turn single notes into octaves).
  A draft whose plan goes past the normal chords gets the practice shapes back when loaded. Strings: a small search
  (`startNotes`) - one note per string, hand span, near the hand, notes of the same strum may move string.
  In a strum of 3+ notes, `completeChord` adds octave notes hidden in a known shape (common shapes + taught chords)
  as soon as a new note starts (and again at ~75 and ~130 ms); when the pitches fit a shape exactly, notes move to
  the shape's strings. Real octaves in chords look like harmonic ghosts in the spectrum, so the shape is the proof.
  Re-picks: a pick attack that no new note explains. Bends: exact pitch from a 512-point FFT.
  The wizard always listens like mono (`GuitarTracker::prepare` swaps Poly for Mono while calibrating), so one
  calibration fits mono and poly. `TrackMode` values are saved in projects: only add new modes at the end.
- The poly rules were tuned on synthetic plucks (Karplus-Strong with a triangle pick shape at many pick
  positions). Before changing a threshold, run the chord tests in `testPolyTracking`; real-guitar recordings
  (WAV) are the best test when the owner has them.
- Tracking tests use synthetic decaying sawtooth "plucks" in `Tests/CoreTests.cpp`. Add a test there for any
  change to note start/stop, bend vs. legato decisions, or the calibration steps.
- **The window can be deleted at any time** (DAWs delete the editor when they hide it). Nothing may live only in a
  panel: control settings are remembered with `UiMemory` (`memory.remember (control, "key")`, saved in
  `proc.uiState` and in the project); work in progress (reharm result, trainer question, undo history, the
  calibration session) lives in `proc.work` and panels use it through references. `UiMemory` must be the LAST
  member of a panel. Open tab and window size are in `proc.uiState` too. Add new controls to the memory.
- **One scroll bar for the whole page** (`GuitarLabEditor::layoutPage`). Panels do not scroll up/down by themselves:
  a panel with a growing list reports `heightFor (width)` and calls `onHeightChanged`; the editor makes the page
  taller. Only the Play & Write tab view scrolls sideways.
- **Calibration flow (`CalibrationSession`):** Ready -> `listen()` -> Listening -> OK (next item, Ready) or Decide
  (Again / Use it anyway / Skip). Frames only count while listening, and only after a NEW pick attack (or sound after
  a quiet moment), so a note still ringing from the step before is ignored. Each fret of a Full calibration is its own
  item. `back()` restores the snapshot taken before the previous item. 10 s of nothing: back to Ready.
  **Auto listen** (wizard switch + delay, remembered in `UiMemory` "Calibration") presses Listen by itself a set time
  after a step is Ready; never in Decide, and "Stop listening" pauses it until the next step.
  **Sound cues** (`proc.playCue`, audio output only): tick = listening started, ding-ding = OK, low tone = problem.
  The wizard finds them by comparing phase and step number with the last tick (`playCues`).
  **Unfinished calibration:** while the wizard is on its Running page, the project saves `calibrationDraft`
  (`CalibrationSession::saveDraft`: plan, step, tuning, levels, the calibration so far). Loading it opens the wizard
  at the same step; Back cannot go to steps from before the load (`backLimit`). (The fret recordings for the learned
  scorer are not in the draft: after loading one, only the frets played since are learned from.)
  **Done page:** first "all steps played - was the last one right?" (Back / Finish / Discard, `proc.work.calConfirmed`);
  only after Finish the results show and the learning starts.
- **Lighthouse tuner** (`UI/LighthouseTuner`, "Tuner..." on the Guitar -> MIDI tab): the processor copies the raw input
  into `tunerRing` ONLY while `proc.tunerOn` is true (tuner open). The tuner runs its own YIN on every screen refresh
  (`VBlankAttachment`) and smooths the cents; closed, it costs nothing. **Note log** (`NoteLogView`): every tracker
  note-on/off goes through `trackedFifo` (`popTrackedEvents`), drained by `TrackerPanel::timerTick`.
  **Delay per note:** the plugin reports 0 latency and puts each MIDI event on its exact sample, so delay = note-on sample
  minus pick sample. `Tracking/PickClock` (audio thread, fixed memory) keeps the input's peak per 32 samples; a pick =
  a peak 2x the highest of the ~27 ms before it, moved forward to where the rise reaches 10% of its top (real
  recordings swell slowly before the string is let go). No pick in the last 250 ms (hammer-on, slide) = no delay shown.
- **Look (`UI/Theme.h`, one `LookAndFeel` for all tabs):** rounded flat buttons and boxes, calm check boxes, a tab row
  where the open tab is bold and underlined. `theme::primary (button)` fills a button with the accent colour: use it
  only for the one or two main actions of a tab (Calibrate, Listen, Play, Reharmonize, Next...), so the eye finds them.
- **Every control needs a detailed tooltip.** First line = short title (shown bold), then plain-English lines
  that explain what it does and when to use it. Components that change by hover (fretboard, piano, tab view,
  chord cards) implement `getTooltip()` to describe what is under the mouse.
- In the Trainer tab, never show the scale layer or note names on the neck: it would give answers away.
  The chord analyser at the right of the tab row is empty there for the same reason.
- **Chord names (`nameChord`)** analyse the intervals above every possible root (3rd, 5th, 7th, 9/11/13 and
  alterations), spell each note by its degree (C7#9 has D#, Cdim7 has Bbb), and rank: root in the bass +25,
  plain triad/seventh +15, rootless -30, each alteration -8. Inversions of plain triads must beat odd altered
  names (C Eb Ab = Ab/C). `testChordNames` has ~50 cases and checks all 4095 note sets; add a case for any
  change. `parseChordName` is the reverse (symbol -> intervals + optional notes + slash bass); the round-trip
  test keeps both in step.
- **Two chord models:** `Chord` (`Theory/Chord.h`: root + one of 27 `ChordQuality` types; used by the Reharm Lab,
  Recommend, Roman numerals, `findVoicings`) and `ParsedChord` (`ChordFinder`: any symbol, slash bass; Chord Shapes).
  `Chord` also takes a slash `bass` ("G/B": the lowest note of its voicings, `romanLabel` "V/B") and any other symbol
  `parseChordName` reads (`custom` intervals + `suffix` as written, `quality` = `nearestQuality` so the reharm rules
  still work; the notes a guitarist may leave out are left out). "C6/9" is not a slash chord (the part after "/" must
  be a note name). Recommend offers first inversions (safe), second inversions and IV / V over the home note, and
  scores a bass that walks by a step. The reharm rules keep the bass line of slash chords (`keepBass`: same bass note
  if the new chord has it, else the same chord note; `leadInto`: an inserted chord walks by a step into the slash
  bass; passing dim7 = a half step below the BASS); plain chords never get a slash (tested). Both also SUGGEST rich
  symbols (`parseChordSymbol` of a root + suffix): Lydian maj7#11 on IV, 7#11 tritone sub / backdoor, 7alt before a
  minor chord, 13b9 and the Neapolitan in minor; a chord that is already rich (`custom`) gets no extensions.
  New `ChordQuality` values go at the END of the enum; each needs intervals, suffix, parse table, minor-family /
  dominant checks (Chord.cpp, Reharm.cpp, ChordSuggest.cpp) and the mapping in `chordsForReharm`. `testChordTypes`
  checks every type: name reads back, a shape exists, played notes come back as the same type.
- Voicing search: the **bass is the lowest pitch**, not the lowest string (an open A is below fret 14 on the
  low E). `findShapes` takes any pitch-class set; `findVoicings` is a wrapper for the Reharm Lab.
- **Presets (the whole setup):** `%APPDATA%\Guitar Lab\Calibrations\<name>.glcal` (old folder and extension kept, so
  old presets still show), `SetupPreset` text: `GLPRESET 1`, the tuning, the parameters in `kPresetParams`
  (`TrackerPanel.cpp`: all but metronome, tempo and host sync) and the calibration. Old files are a bare
  `Calibration::serialise()` and load as calibration only. Loading switches the instrument to the preset's tuning
  (through `InstrumentBar::applyTuning`). Add new setup parameters to `kPresetParams`.
  No pop-up windows in the plugin (some hosts handle them badly): the name box and the two-click Delete are
  in the tab itself.
- **Tab export (`Midi/TabExport`)**: `noteTabText` is THE tab notation (the tab view uses it too). Exports lay notes
  on a grid of 16ths (or triplets, only when notes really sit on triplets); the notes of one strummed chord (same
  `group`) are written in one column. The PDF is written by our own tiny writer (standard Helvetica fonts, lines,
  white boxes, text; no library): bars get the width their notes need and lines are stretched to the page; palm
  mute is "P.M. - - -" above the staff. Guitar Pro 3 (.gp3) is written by hand too (up to 7 strings, no palm mute in
  that format); the newer .gp format is not written.
- **Sheet music (`Midi/Notation`, `Midi/SheetMusic`, `Midi/MusicGlyphs`, `Midi/PdfWriter`)**: `notate` turns the phrase
  into standard notation (JUCE-free; `kBeat` ticks per quarter note = 48, or a multiple of 48 that `notate` picks so the
  phrase's written tuplets are whole ticks (`setBeatTicks`, `Score::beatTicks`; exports read it right after `notate`):
  write tick lengths as kHalf / kEighth / k16th / k32nd / k64th, never as numbers; in the phrase's time signature: `Meter` = its beats, e.g.
  6/8 = two dotted quarters, 7/8 = 2 + 2 + 3 8ths; triplets only in x/4); the sheet music PDF (`phraseToSheetMusicPdf`, with
  or without tab) and the MusicXML (two staves: notation, then tab with string/fret) are both drawn from it. Rules it
  keeps: each beat gets its own grid (16ths, 8th triplets, 32nds, 16th triplets, 64ths; the simplest that holds the
  notes exactly (written with the Step box), else the cheapest, never 64ths for played timing); **tuplets written with
  the Tuplet box** (`NoteEvent::tuplet` N, `tupletSpan` beats, `tupletFrom`: N notes in x beats of the time signature,
  written in the time of `tupletNormal (N, x)` = x * 2^k <= N: 7 in 2 = 7:4 8ths, 5 in 3 = 5:3 quarters, 2 in 3) are kept
  exactly (a `Block`) when the group lies in one bar, its notes sit on its places, no other note starts or ends inside
  it off its places, and it overlaps no other group; every edge or slide / release split inside a block goes on its
  places, a voice with such an edge gets the bracket too, and a beat a block covers only in part is straight-only;
  other groups are quantised like played notes (Guitar Pro 3 rounds tuplets to 64ths; text / PDF tab give them their
  own columns); the bracket shows "N" or "N:m" when the ratio is not the usual one; notes may
  not cross a stronger place in the bar than they start on (except q-h-q, e-q-e, s-e-s, s-e.); rests stricter (no
  dotted rests); quarter triplets per half bar; a note ringing a beat or more under later notes that are ALL higher
  goes to voice 2 (stems down), let ring never does; key = Krumhansl profiles + bass time, minus notes outside the
  scale, plus a little for the chords (power chords ignored) and the last bass note, per part: `Phrase::keys` sets a key
  (or Auto) from a bar on (Key box at the cursor); a change = double bar line + new signature (courtesy one at the line end); spelling on the line of fifths
  (key notes first, naturals before E#/Cb, a semitone up = sharp, down = flat, else closest to the notes around);
  signs last to the bar line, reminder signs in brackets; 8va for runs at or above A5 written that reach F6.
  Bends: grace note at the fretted pitch + main note at the bent pitch (release = a second note, split in half);
  SlideTo = two notes with a line + slur. The PDF draws every music symbol itself as vector paths (no music font, so
  no font licence); marks over the tab / notes are placed like a skyline (each as low as it fits).
  H / P with no note before it gets the letter alone (`Span::Letter`, also T); `NoteEvent::pick` (Pick box) = down / up
  stroke marks. `testNotation` checks the rules and 150 random phrases in 9 time signatures (every voice fills its bars, values match lengths); run it
  for any change here. To look at a page: `tools/screenshots` renders our PDF operators (`renderPdfPage`).
- **Step / grid / Tuplet (Play & Write):** Step = the length of the next note (the cursor moves by it). There is no Grid box:
  the grid follows the zoom (`TabView::lineStep`: the finest of 1/4 .. 1/64 with lines 24+ px apart), clicks snap to it and
  to written tuplet places (`TabView::snap`), Alt + click = no snapping. A Step change with 2+ notes selected by hand scales them by new / old Step
  from the selection's start (`scaleSelection`: strums keep their spread, the notes after it move along, one undo step).
  Tuplet (N, "in x beats") makes each written note one tuplet note (`markTuplet`: joins the group of the same kind that
  holds the place, else starts one); copy / paste / move carry `tupletFrom` along. There are no triplet Steps:
  triplets are Tuplet 3.
- **Time signatures per part (`Phrase::beatsPerBar` / `beatUnit` = bar 1, `Phrase::meters` = changes from a bar on,
  Time box at the cursor's bar):** positions stay in quarter notes and bars can have different lengths (7/8 = 3.5).
  Never use a fixed bar: `barStart (bar)`, `barAt (beat)`, `barBeats (bar)`, `meterAt (bar)`, `barCount()` (the panel's
  `barStartAt` / `barLengthAt` / `growToHold` / `addBar` / `growInPowersOfTwo` helpers). Used by the tab view (grid
  counted from each bar start, "7/8" in the ruler), Length, Step "1 bar", chord lengths, loop, count-in, recorder
  (`Settings::barStartOf`), chord timeline (2-beat windows inside each bar), all exports (sheet music / MusicXML: `Bar::
  beatsPerBar / beatUnit / ticks / meterChange`; GP3 measure headers; text / PDF tab "5 (7/8)"). `setMeterFrom` (Time box):
  the part's notes keep their time (it gets more bars when they no longer fit), later parts move along and keep their
  bars (with their meter and key changes); a change equal to the meter before it is dropped. Metronome: `phraseChanged`
  fills `meterParts` under `meterLock`, the audio thread copies them with a try-lock (`addPhraseClicks`; past the phrase
  end they repeat like playback); count-in uses `barBeats` / `clickBeats` of the start bar (`startCountIn`). 6/8 clicks
  dotted quarters, 7/8 8ths. Saved in the phrase text (`M` = bar 1, `T bar beats unit` = changes, `K` lines, pick at the
  end of `N`; old phrases still load, older versions ignore `T`).
  Meters: x/4 (1..9), x/2, x/8 (2..15), x/16; **groups** (`MeterChange::groups`, `Phrase::beatGroups` for bar 1; empty =
  usual, `beatGroups()` = in force; Groups box) set `Notation`'s Meter beats, the metronome clicks (`meterPartOf`: click
  patterns, accent on the first) and MusicXML `<beats>3+2+2</beats>`; written after the units on `M` / `T` lines.
  **Pickup** (`Phrase::pickupBeats`, `P` line, Pickup box, `setPickup` moves every note): bar 0 is only its end;
  `barStart` / `barAt` / `barBeats` know it; shown as "Pickup" / numbered 0 (`barNumber`); `Notation` builds bar 0 from
  where the full bar would start, then shifts it (`Bar::pickup`); MusicXML measure 0 implicit; GP3 a short bar; the
  metronome's first part starts before 0.
  **Tempo per section** (`Phrase::tempos`, `B bar bpm` lines, `bpmAt` / `setTempoFrom`; bar 1 = the internalBpm parameter):
  the tempo box / Tap set it at the cursor's bar; the processor copies `tempoParts` with the meters and its own Play uses
  `tempoAt` per audio block (the DAW's tempo when it plays with Sync on); the count-in uses the start bar's tempo; the
  renderer uses each note's tempo for vibrato Hz; ruler "Tempo 140" (orange); MIDI file, MusicXML and sheet music get the
  changes (GP3 does not).
- **Practice tools in the processor:** `setInternalPlaying (play, fromBeat)` starts Play there (Play & Write's "From cursor" switch:
  the cursor, else 0); Play & Write's tempo box (`tempoBox`, digits only) and **Tap** button / key T (`tapTempo`) sets `internalBpm` to the rounded average of the last
  taps (whole BPM, 40..300; a 2 s pause starts again); `loopStart` / `loopEnd` (beats, atomics) loop Guitar Lab's own Play;
  `startCountIn()` plays one bar of clicks, then starts Play at the given bar and (for Record guitar) sets
  `recordingGuitar` in the same block, so the recording uses the transport clock. The metronome is the
  `metronome` parameter; clicks are mixed into the audio output only (never MIDI).
- **Polyrhythm playback** runs on the audio thread with its own clock in cycles (`renderPolyrhythm`, every hit on its exact
  sample): each hit is a MIDI note (the layer's note) on `Polyrhythm::midiChannel` (default 10, 0 = off; note-off half a
  step later, `polyOffs`; the strings' channels are never used by default), and with the Built-in sound (`synthOn`) on, a
  `PercussionVoices` hit in the audio. Follow tempo (`followTempo`): Play & Write's / the DAW's tempo, and while either
  transport plays, cycles = its beat position / cycle length. The UI edits `proc.polyrhythm` (plain fixed-size data, saved as `polyrhythm` text
  in the project) and calls `proc.polyChanged()`; the audio thread copies it with a try-lock. The panel reads
  `polyPosition` / `polyPositionMs` / `polyCyclesPerMs` and moves on smoothly between blocks (`VBlankAttachment`).
  Play stops when the tab is hidden or the window is closed (like the Reharm Lab's Play).
- Ear quizzes (`QuizMode::Ear*`) hide every dot until answered. "Play it back" is answered by
  `TrainerPanel::heard()` (the editor passes the sounding notes each tick while the Trainer tab is open);
  `ignoreUntil` skips the question's own notes.
- Full calibration measures soft/hard per string (`stringSoft` / `stringHard`, saved as `D` lines);
  `velocityFromPeak (peak, string)` uses them when present. Old files without `D` lines still load.
- Plugin state (tuning, phrase, trainer stats, reharm input, keyswitches) is saved as plain text inside the
  `GuitarLabData` child of the parameter tree. Keep old fields readable when adding new ones.

## Versioning and releases

- Version = `git describe --tags --match "v[0-9]*"`, e.g. `v0.1.0` or `v0.1.0-2-gabc1234` (no tag: `dev`).
  CMake passes the number to `juce_add_plugin VERSION` and the full text as `GUITAR_LAB_VERSION`,
  shown at the right of the top bar.
- **No GitHub Actions** (the owner turned them off; the repo is public). Releases are built on this machine.
- **Licence:** JUCE is used under the **JUCE 9 Starter licence** (free up to $20,000 revenue or funding in 12 months,
  donations count), not the AGPLv3. Its rule 2.3: never put the code under an open-source licence that requires
  sharing source code or free redistribution (no GPL/AGPL; ask the owner before any licence change).
  Never put JUCE's own source or binaries in the repo (rule 1.17).
- **Every release ships an updated user manual.** Before tagging: update `docs/manual/index.html` for every
  feature change, run `tools\make-manual-images.bat` so the pictures match, and check that every `<img>` exists.
  `.gitattributes` keeps `*.pdf` binary (else Windows checkout breaks the example PDF in the manual).
- Release: `git tag vX.Y.Z`, then `powershell -ExecutionPolicy Bypass -File tools\make-release.ps1` (needs the tag on
  the current commit and no uncommitted changes) -> `build\release\` has `Guitar-Lab-vX.Y.Z.zip` (VST3 folder +
  standalone exe + manual), `Guitar-Lab-Setup-X.Y.Z.exe` and `notes.md` (add a short "What's new" at the top). Then
  `git push origin vX.Y.Z` and publish: `gh release create vX.Y.Z <setup exe> <zip> --repo kuzunlu/guitar-lab
  --title "Guitar Lab vX.Y.Z" --notes-file notes.md` (run in `build\release`).
  **Never push a tag or publish a release unless the owner asks.**
- `gh` (GitHub CLI) is installed and logged in as `kuzunlu` (since 2026-11-27; before that the API was blocked).

## Installer (installer/GuitarLab.iss)

Admin install. VST3 -> `{commoncf64}\VST3\Guitar Lab.vst3`; standalone app -> `{autopf}\Guitar Lab\`
with a Start menu shortcut (desktop shortcut optional, unchecked). The finish page can start the app
(unchecked by default). The uninstaller removes both. Keep `AppId` (`EC7CA7EC-AD0F-4735-B147-70B70766C9E9`)
unchanged forever: Windows uses it to recognise updates. Unsigned, so Windows SmartScreen will warn.

## Working with the owner

- Plain, simple English in replies and comments. Short sentences.
- Ask before: committing, pushing, running the app, or anything hard to undo.
- Commit messages and PR descriptions: one short title line, nothing else.
- Pin exact versions (JUCE tag, any new dependency). Never use floating versions.
- Bug fixes: change as few lines as possible. Suggest clean-ups separately.
