# Phrase, playback and export

The phrase model, playback, recording, time and the exports. Moved from CLAUDE.md.

- **Accent** (`NoteEvent::accent`): `renderPhrase` multiplies the velocity by `accentVelocityScale` (1.5, 127 at most). A > in the tab
  view (and a lighter bar), text tab, PDF tab, sheet music and MusicXML; not in GP3. `buildMidiFile (false)` = the Export menu's
  "without accents": no accent in the phrase, nor in the rhythm track (`polyClearAccents`).
- **Palm mute is a switch, not a technique** (`NoteEvent::palmMute`, like `letRing`), so it goes with any technique (a
  palm-muted hammer-on). `Technique::PalmMute` stays only for old phrases (loads as Normal + palmMute) and as the palm
  mute keyswitch's index (it wins over the technique's keyswitch). Tab view, text tab and PDF tab show palm mute and let
  ring as sections above the strings (`markSections`: marked notes within a beat, an unmarked note in between ends it;
  `Notation`'s P.M. / let ring spans use the same rule); `noteTabText` never writes them. A palm-muted note still rings
  into a legato note written right after it (`MidiRenderer`).
  Text tab and PDF tab also write, above the strings: tremolo picking as a "TP ---" / "T.P. - - -" section
  (`sectionsWhere`, the same rule), every written tuplet group as a bracket with its number (`tupletMarks`, one row
  per level, the outer group on top) and pick strokes over their column (`Grid::picks`: text D / U, PDF the square
  and the V). The PDF gives each system only the rows it needs (`rowY`, `rowGap`).
- **Built-in sound (`PluckSynth`)**: every note-on is a new pluck from its own velocity. One that comes while the voice's
  note is still HELD and ringing (a legato note: hammer-on, pull-off, tap) is struck darker (0.6 x the brightness), not a
  glide: going on from the ringing string made every legato note of a run quieter and duller than the one before.
- **Strummed chords** (`Phrase::addChord`) are written with every note on the chord's spot; the strum is `NoteEvent::strumDelay`,
  added only by `renderPhrase` (the note sounds that much later and ends at the same place). Older phrases (notes written
  apart) are put back on one spot when loaded. The direction is the note's pick stroke (`pick` 2 = up strum, from the
  high string; none / down = from the low string): there is no separate strum switch. `strumChords` strums written
  chords again (a note brings the rest of its chord: same group, same spot) when the Pick box or the Strum slider
  changes with chords selected; the slider keeps each chord's direction.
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
  A pitch bend event also carries `MidiEvent::slide` (the semitones of it that are a slide or a chain fret, not a bend
  or vibrato; within the bend range). `emitPhrase` stores it in `soundingSlide`, so the fretboard moves the playing dot
  along the string for a slide and pushes it up only for the bend (`FretboardComponent::setSounding`, `testSlideParts`).
- **Record guitar:** while `proc.recordingGuitar` is true, every tracker MIDI message is stamped with a beat
  and sent through `recordFifo` to `PhrasePanel`, which feeds `PhraseRecorder`. The clock is chosen once when
  recording starts: DAW / Play position if running (notes keep their place in the bar), else a free clock at
  the current tempo. Notes are added on Stop with one undo step; recording starts at the first note.
- `PhraseRecorder` depends on the tracker's message order: on a legato change the tracker sends
  *bend (new note) -> note-on (new) -> note-off (old)* at the same time, so a bend with the same beat as a
  legato note-on belongs to the new note. A short single note that ends exactly where a chord with the same
  pitch starts is the tracker's chord swap and is dropped. Keep both in sync if the tracker changes.
- Recorded bends keep their exact curve (so the sound is faithful); the tab text rounds them to half steps.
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
  Rhythm... or the Polyrhythm tab** (`NoteEvent::tuplet` N, `tupletSpan` beats, `tupletFrom`: N notes in x beats of the time signature,
  written in the time of `tupletNormal (N, x)` = x * 2^k <= N: 7 in 2 = 7:4 8ths, 5 in 3 = 5:3 quarters, 2 in 3) are kept
  exactly (a `Block`) when the group lies in one bar and its notes sit on its places or their halves, quarters ... (down to
  a written 64th: `Block::fine`, a plain split inside a tuplet's note = triplet 16ths in the same bracket). A note of the
  group may END between those (a short note, 2/3 of a triplet 8th): the group stays and its written end is rounded to the
  finest part of the innermost group around it (the sound keeps the exact length). **Tuplets inside
  tuplets**: every level of a note's chain (`tupletChain`) is a `Block` with a `parent`; an inner one lies on its parent's
  places (or parts of them), its normal comes from its span in the parent's written places (`tupletNormalOf`), it is
  written when its outer one is, in the same voice; written ticks inside it = real ticks * `nn` / `mm` (all n / m around
  and of it); `exactPieces` cuts a stretch at the inner groups and writes each in its own written ticks; the events carry
  the inner levels in `Event::innerTuplets` (n, normal, start / stop); the PDF draws the inner brackets first, nearest the
  notes, each outer one above them; MusicXML: `time-modification` = the products (15:8), numbered `<tuplet>` with
  `tuplet-actual` / `tuplet-normal` per level. An outer span may be part of a beat (3 in an 8th). **Another rhythm against it** (notes
  that start or end inside it off its places: 8ths under a triplet, or a second group, 3 against 5) goes to the other voice
  (`Block::lane`, `laneOf`: the higher part stems up), when those notes are on other strings than the group's, on the
  64th grid or on the places of a group of that voice; else the group is rounded (two parts at most: a third rhythm, played
  timing). A group that counted on a later group going to the other voice is decided again when that one fails (rounds,
  `refused`). Notes in a set voice snap only to the groups of their voice (`onPlace` / `inBlock` with a lane); no held bass
  goes to voice 2 over them; a voice takes another group's bracket only where it has no group of its own
  (`testTupletVoices`, with 300 random two-rhythm phrases); every edge or slide / release split inside a block goes on its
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
  SlideTo = two notes with a line + slur (the tab PDF draws the line between the two numbers too, `Grid::slides`; the text tab writes "5/7", the 7 right behind the 5; over a bar line "/7" in the next bar). The PDF draws every music symbol itself as vector paths (no music font, so
  no font licence); marks over the tab / notes are placed like a skyline (each as low as it fits).
  H / P with no note before it gets the letter alone (`Span::Letter`, also T); `NoteEvent::pick` (Pick box) = down / up
  stroke marks. `testNotation` checks the rules and 150 random phrases in 9 time signatures (every voice fills its bars, values match lengths); run it
  for any change here. To look at a page: `tools/screenshots` renders our PDF operators (`renderPdfPage`).
- **Step / grid (Play & Write):** Step = the length of the next note (the cursor moves by it). There is no Grid box:
  the grid follows the zoom (`TabView::lineStep`: the finest of 1/4 .. 1/64 with lines 24+ px apart), clicks snap to it and
  to the places of every tuplet level (`TabView::snap`), Alt + click = no snapping. A Step change with 2+ notes selected by hand scales them by new / old Step
  from the selection's start (`scaleSelection`: strums keep their spread, the notes after it move along, one undo step).
  There are no triplet Steps and no Tuplet box (removed: Rhythm... does it all, see below).
  **Tuplets, also inside tuplets** (`Phrase.h`): `NoteEvent::tuplet` / `tupletSpan` / `tupletFrom` = its outer group,
  `innerTuplets` = the groups inside it, outer to inner (`TupletGroup` n / span / from); `tupletChain` / `setTupletChain`
  = all of them; saved after the bend shapes (count, then n span from; older phrases end before). Plain splits are no group.
  Anything that moves notes calls `shiftTuplets` (every level; copy / paste / moves / pickup / time signatures).
  `tupletNormal` counts a span that is part of a unit in halves first (3 in 0.5 = 3:2; 3 in 1.5 = plain);
  `tupletNormalOf` = a level's normal (inner: its span in the written places above), `tupletGroupAt` = a level's notes,
  `tupletDepth`, `tupletPlaceOf` (the innermost place: length drags, Shorter / Longer). UI: `TabView::tupletBoxes` = a box
  per group at every level over just its notes' string rows (`TupletBox::level` / `chain`; an inner box inside its outer
  one; its `tupletLabel` tag above the tags inside it); a click on the tag (`onTupletTag`) opens Rhythm... on its notes;
  `selectionBox` / `selectionTag` = "Rhythm..." on 2+ selected notes that are not one whole group.
  **Rhythm... (button, Ctrl + R, `PhrasePanel::showRhythmEditor`)**: the Polyrhythm tab's step editor (`UI/RhythmTreeView`,
  via a `RhythmTreeSource`) in a `CallOutBox` (`RhythmPopup`) pointing at the whole tab view (it opens above or below it;
  Ctrl + wheel over the tab view still zooms: a global mouse listener, `onWheelOutside`). `Midi/RhythmTree`:
  `rhythmOfNotes` = notes as a tree (steps of a beat, or as long as their longest tuplet / the Steps box 1..8 beats; split
  where notes start or end, tuplet groups as groups; leaf `PolyNode::tag` -> the notes that start there); `rhythmLeaves` =
  a tree's leaves with their chains (a group is a tuplet when n != its normal, the rule of `tupletNormalOf`);
  `writeRhythm` = the notes again on a changed tree: Notes in order (`inOrder`, default, kept while the app runs) = the
  columns onto the hits one after another, each as long as its hit, `leftOut` counted (this replaced Make tuplet); off =
  each block keeps its notes, split parts copy them, a note lasts to the first block that started at or after its old end.
  Up to 31 parts a group (`kMaxPolyGroup`, the same in the Polyrhythm tab). More / fewer steps on top move the notes after
  the selection (all strings, `RhythmPopup::write`). Every change is written at once from `base` (the notes as they were),
  one app Undo step for the pop-up, its own Undo / Redo / Reset; the panel cuts other notes ringing into the new ones.
  **With nothing selected** (or only the note just written): a rhythm to write into from the cursor (`startWriting`;
  `setWriteRhythm` -> `writeSlots` = its leaves, `slotSteps` / `slotFrom` / `slotStep` to open it again). `stepBeats` =
  the block at the cursor (`slotAt`); `writeNote` / Add chord (one step) give the note its block's length and chain;
  `slotAfter` moves the cursor to the next block (rests skipped; Enter = a block left empty, `nextStep`); after the last
  one the Step box again. `TabView::pendingSlots` draws the blocks still to fill. Tested in `testRhythmInOrder`,
  `testNestedTuplets`.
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
  `tempoAt` per audio block (the DAW's tempo when it plays with Sync on; Sync to host is OFF by default, because with it on the
  DAW's tempo rules even while the DAW is stopped, so the Tempo box does nothing); the count-in uses the start bar's tempo; the
  renderer uses each note's tempo for vibrato Hz; ruler "Tempo 140" (orange); MIDI file, MusicXML and sheet music get the
  changes (GP3 does not).
- **Practice tools in the processor:** `setInternalPlaying (play, fromBeat)` starts Play there (Play & Write's "From cursor" switch:
  `tab.playMark`, the last click on an empty place or a note, or the first note of a box selection (`tab.boxSelected`: Play gets `stopAt` = the selection end, `playStopAt` in the processor stops Play there by itself and turns off the loop section), kept in `work.phrasePlayMark`; writing moves the cursor but
  not the mark, drawn as a small triangle at the top; else 0); Play & Write's tempo box (`tempoBox`, digits only) and **Tap** button / key T (`tapTempo`) sets `internalBpm` to the rounded average of the last
  taps (whole BPM, 40..300; a 2 s pause starts again); `loopStart` / `loopEnd` (beats, atomics) loop Guitar Lab's own Play;
  `startCountIn()` plays one bar of clicks, then starts Play at the given bar and (for Record guitar) sets
  `recordingGuitar` in the same block, so the recording uses the transport clock. The metronome is the
  `metronome` parameter; clicks are mixed into the audio output only (never MIDI).
