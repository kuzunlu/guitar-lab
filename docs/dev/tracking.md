# Tracking and calibration

Guitar -> MIDI rules. Moved from CLAUDE.md.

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
- **Presets (the whole setup):** `%APPDATA%\Guitar Lab\Calibrations\<name>.glcal` (old folder and extension kept, so
  old presets still show), `SetupPreset` text: `GLPRESET 1`, the tuning, the parameters in `kPresetParams`
  (`TrackerPanel.cpp`: all but metronome, tempo and host sync) and the calibration. Old files are a bare
  `Calibration::serialise()` and load as calibration only. Loading switches the instrument to the preset's tuning
  (through `InstrumentBar::applyTuning`). Add new setup parameters to `kPresetParams`.
  No pop-up windows in the plugin (some hosts handle them badly): the name box and the two-click Delete are
  in the tab itself.
- Full calibration measures soft/hard per string (`stringSoft` / `stringHard`, saved as `D` lines);
  `velocityFromPeak (peak, string)` uses them when present. Old files without `D` lines still load.
