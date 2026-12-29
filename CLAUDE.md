# Guitar Lab

A VST3 audio effect plugin with MIDI output (plus a standalone app) for guitarists. Built with C++20 and JUCE.
Seven tabs share one 24-fret neck (6 to 9 strings, any tuning), a piano view at the bottom, and a
**chord analyser** in the header, right of the tabs (names the chord of whatever sounds: "Chord: Cmaj7/E").
Tab order (= the `Tab` enum in `PluginEditor.h`, = the `addTab` order):

1. **Guitar -> MIDI** (opens first) – real-time tracking of a real guitar (Mono / Poly / Hex), calibration wizard, presets.
2. **Play & Write** – play the neck live and write MIDI phrases as tab; record guitar; exports.
3. **Chord Shapes** – any chord symbol -> every playable shape for this tuning.
4. **Reharm Lab** – progressions, substitutions, Recommend, Tonnetz.
5. **Trainer** – note, interval and ear quizzes with a heat map.
6. **Polyrhythm & Polymeter** – layers of even steps, own lengths, step editor, writing into Play & Write.
7. **Song Chords** – a song file -> its chords as cards at their real times, play along, write into Play & Write.

**Read before working on:**
- a tab's features (what each control does, names in the code) -> `docs/dev/tabs.md`
- tracking, calibration, the tuner, presets -> `docs/dev/tracking.md`
- the phrase model, playback, Record guitar, time signatures / tempo / Step, tab and sheet music export -> `docs/dev/phrase-and-export.md`
- chord names, chord models, voicing search -> `docs/dev/chords.md`

When a feature changes, update the matching file there (not this one).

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
  the `addTab` order (Tracker, Play, Shapes, Reharm, Trainer, Polyrhythm, Song). That tab also has the **Built-in sound** switch (same `synthOn` parameter as in
  MIDI / Sound settings): on to practise with Guitar Lab's own sound, off when the MIDI plays another instrument.
- `COMPANY_NAME` is `Kursat` (the vendor name DAWs show), the same as the owner's stream-bridge plugin.
- Keep `PLUGIN_MANUFACTURER_CODE Kuzu` and `PLUGIN_CODE GtLb` unchanged: together they are the plugin's ID.
  Changing them makes DAWs see a new plugin, and saved projects lose their Guitar Lab.

## Code layout

| Folder | What | Depends on JUCE? |
|---|---|---|
| `Source/Theory/` | Notes, instrument + tunings, chords + Roman numerals, reharm engine, voicing search (`findVoicings`, `findShapes` for any note set), trainer logic, `ChordFinder` (notes -> chord names, chord symbol -> notes), `ChordSuggest` (key guess, next-chord ideas, scales), `Tonnetz` (P/L/R moves, the grid) | **No** |
| `Source/Midi/` | `Phrase` (the note/technique model), `MidiRenderer` (phrase -> MIDI events), `PhraseRecorder` (tracked MIDI -> phrase notes), `TabExport` (tab text for a note; text tab, PDF, MusicXML and GP3 files), `ChordTimeline` (phrase -> chord names over time), `Notation` (phrase -> standard notation), `SheetMusic` (the sheet music PDF), `MusicGlyphs` (clef, notes, rests... as PDF paths), `PdfWriter`, `Polyrhythm` (the Polyrhythm tab's layers, line-ups, counting grid, lessons, writing into a phrase), `PolyPart` (a stretch of time on some layers of a polyrhythm: copy, paste, silent), `RhythmTrack` (the rhythms under the tab: flags -> parts, tempos, notes), `RhythmTree` (a rhythm tree <-> notes with tuplets inside tuplets, shared by the Polyrhythm tab and Play & Write's Rhythm...), `SongTab` (a song's chords: edits, text, -> phrase) | **No** |
| `Source/Tracking/` | `PitchDetector` (YIN on a downsampled copy), `Spectrum` (FFT, tone colour, chroma), `Calibration` + `CalibrationSession` (wizard logic), `GuitarTracker` (audio -> notes/bends/velocity/chords; runs `PolyTracker` in poly mode), `SongChords` (a whole recording -> chords, beats, bars; offline) | **No** |
| `Source/Audio/` | `PluckSynth`: small built-in plucked-string sound (one voice per MIDI channel); `PercussionVoices`: the Polyrhythm tab's hits (sine + noise; crash and china = recordings in `Audio/Samples`, CC BY 4.0: keep the credit; a new hit ends the old one on the same drum); `SongPlayer`: plays a song file, reads it on a thread | Yes |
| `Source/UI/` | Fretboard, piano, top bar, the seven tab panels (`ShapesPanel` = Chord Shapes, `PolyrhythmPanel`, `SongPanel`), `RhythmTreeView` (the step editor, shared), `IntonationView`, theme + tooltip look, `Tooltip.h` (tooltips wait 1 s; a component with the property "tipOutside", like the Play & Write tab view, gets its tips above or below it, never over it), `StillPicture.h` (the part of a moving view that stands still, kept as a picture), `UiMemory.h` (panel state that survives closing the window). The top bar's **Manual** button opens `Manual/index.html` next to the app, else the latest GitHub release | Yes |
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
- **Audio thread safety:** the UI edits `proc.phrase` / `proc.instrument` on the message thread and then
  calls `proc.phraseChanged()`, which renders new events and swaps them in under a `SpinLock`.
  The audio thread only uses `ScopedTryLock` and never allocates or frees the event vectors.
  Live notes from the UI go through `juce::MidiMessageCollector`.
- After changing anything that affects MIDI output, call `proc.phraseChanged()`.
- **One Undo for the whole app** (`proc.work.undoSteps` / `redoSteps`, run by `GuitarLabEditor::undoStep` / `redoStep`,
  Ctrl + Z / Ctrl + Y on every tab): a step = the phrase, the polyrhythm, the Reharm Lab and the song's chords as they were + the tab. Before a
  change, call the tab's `pushUndo()` / `checkpoint()` (they call `proc.rememberStep (tab)`); `dropLastStep()` when the
  change did not happen. Undo puts back what differs and opens that tab. Tuning, tracker settings and the Shapes tab are
  not in it yet.
- **The window can be deleted at any time** (DAWs delete the editor when they hide it). Nothing may live only in a
  panel: control settings are remembered with `UiMemory` (`memory.remember (control, "key")`, saved in
  `proc.uiState` and in the project); work in progress (reharm result, trainer question, undo history, the
  calibration session) lives in `proc.work` and panels use it through references. `UiMemory` must be the LAST
  member of a panel. Open tab and window size are in `proc.uiState` too. Add new controls to the memory.
- **One scroll bar for the whole page** (`GuitarLabEditor::layoutPage`). Panels do not scroll up/down by themselves:
  a panel with a growing list reports `heightFor (width)` and calls `onHeightChanged`; the editor makes the page
  taller. Only the Play & Write tab view and the Song Chords view scroll sideways.
- **Look ("Studio Dark", `UI/Theme.h`, one `LookAndFeel` for all tabs):** dark flat colours, rounded buttons and boxes,
  every ToggleButton drawn as a switch (it slides between off and on with an ease in and out, `toggleAnimation`). Component properties pick other looks: `look="pill"` (rounded toggle, the
  Play & Write transport), `look="round"` (+ `icon="record"`: round Play / Stop / Record buttons), `look="icon"` +
  `icon="manual" | "settings" | "snapshot"` (line icons in the header). The tabs are `HeaderTabs` in the header
  (`InstrumentBar` draws the header, `kHeaderHeight`); the TabbedComponent's own bar is hidden and both are kept in step. The open tab's amber block slides to a clicked tab
  (`HeaderTabs` timer, `tabPill` in the look). In a narrow window they get short names (`layoutPage`). `theme::primary (button)` fills a button with the accent colour: use it
  only for the one or two main actions of a tab (Calibrate, Listen, Play, Reharmonize, Next...), so the eye finds them.
- **Every control needs a detailed tooltip.** First line = short title (shown bold), then plain-English lines
  that explain what it does and when to use it. Components that change by hover (fretboard, piano, tab view,
  chord cards) implement `getTooltip()` to describe what is under the mouse.
- In the Trainer tab, never show the scale layer or note names on the neck: it would give answers away.
  The chord analyser in the header is empty there for the same reason.
- Plugin state (tuning, phrase, trainer stats, reharm input, keyswitches) is saved as plain text inside the
  `GuitarLabData` child of the parameter tree. Keep old fields readable when adding new ones.
- **Snapshots** (header button, `proc.snapshotText()` / `proc.loadSnapshot()`): a `.guitarlab` file = the whole state
  XML, without `calibration`, `calibrationDraft` and `trainer` (they belong to the person) and `songPath` (a folder). Opening one keeps the
  receiver's own values for those. A new personal field goes into `kPersonalState` in `PluginProcessor.cpp`.

- **Autosave** (`proc.autosave()`, once a minute when the work changed): a copy in `%APPDATA%/Guitar Lab/Recovery`, deleted when
  Guitar Lab closes normally. A copy whose lock nobody holds is from a crash: the next window offers it
  (`findCrashedCopy`, `offerCrashedCopy`). Tests must set `GuitarLabProcessor::recoveryFolder()` to a folder of their own.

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
