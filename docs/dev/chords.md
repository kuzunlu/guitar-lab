# Chords

Chord names, the two chord models and the voicing search. Moved from CLAUDE.md.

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
