# Phrase, playback and export

The phrase model, playback, recording, time and the exports. Moved from CLAUDE.md.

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
  `tempoAt` per audio block (the DAW's tempo when it plays with Sync on; Sync to host is OFF by default, because with it on the
  DAW's tempo rules even while the DAW is stopped, so the Tempo box does nothing); the count-in uses the start bar's tempo; the
  renderer uses each note's tempo for vibrato Hz; ruler "Tempo 140" (orange); MIDI file, MusicXML and sheet music get the
  changes (GP3 does not).
- **Practice tools in the processor:** `setInternalPlaying (play, fromBeat)` starts Play there (Play & Write's "From cursor" switch:
  the cursor, else 0); Play & Write's tempo box (`tempoBox`, digits only) and **Tap** button / key T (`tapTempo`) sets `internalBpm` to the rounded average of the last
  taps (whole BPM, 40..300; a 2 s pause starts again); `loopStart` / `loopEnd` (beats, atomics) loop Guitar Lab's own Play;
  `startCountIn()` plays one bar of clicks, then starts Play at the given bar and (for Record guitar) sets
  `recordingGuitar` in the same block, so the recording uses the transport clock. The metronome is the
  `metronome` parameter; clicks are mixed into the audio output only (never MIDI).
