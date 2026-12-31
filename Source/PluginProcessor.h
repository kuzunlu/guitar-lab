#pragma once

#include "Audio/PercussionVoices.h"
#include "Audio/PluckSynth.h"
#include "Audio/SongPlayer.h"
#include "Midi/MidiRenderer.h"
#include "Midi/Phrase.h"
#include "Midi/Polyrhythm.h"
#include "Midi/RhythmTrack.h"
#include "Midi/SongTab.h"
#include "Theory/Instrument.h"
#include "Theory/Reharm.h"
#include "Theory/Trainer.h"
#include "Theory/Voicing.h"
#include "Tracking/NoteLearner.h"
#include "Tracking/GuitarTracker.h"
#include "Tracking/PickClock.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <thread>
#include <juce_audio_devices/juce_audio_devices.h>

#include <array>
#include <atomic>
#include <bitset>
#include <functional>
#include <memory>
#include <optional>

namespace ParamIDs
{
    inline constexpr auto bendRange      = "bendRange";
    inline constexpr auto firstChannel   = "firstChannel";
    inline constexpr auto sendMpe        = "sendMpe";
    inline constexpr auto syncToHost     = "syncToHost";
    inline constexpr auto internalBpm    = "internalBpm";
    inline constexpr auto synthOn        = "synthOn";
    inline constexpr auto synthVolume    = "synthVolume";
    inline constexpr auto synthTone      = "synthTone";
    inline constexpr auto legatoOverlap  = "legatoOverlap";
    inline constexpr auto legatoVelocity = "legatoVelocity";
    inline constexpr auto passThrough    = "passThrough";
    inline constexpr auto liveVelocity   = "liveVelocity";

    inline constexpr auto trackMode        = "trackMode";
    inline constexpr auto trackInput       = "trackInput";
    inline constexpr auto trackStability   = "trackStability";   // mono and hex (older projects: every mode)
    inline constexpr auto trackSensitivity = "trackSensitivity"; // mono and hex (older projects: every mode)
    inline constexpr auto trackBends       = "trackBends";
    inline constexpr auto trackMonitor     = "trackMonitor";
    inline constexpr auto trackHysteresis  = "trackHysteresis";
    inline constexpr auto metronome        = "metronome";
    inline constexpr auto trackStabilityPoly   = "trackStabilityPoly";   // poly's own Speed / safety
    inline constexpr auto trackSensitivityPoly = "trackSensitivityPoly"; // poly's own Sensitivity
    inline constexpr auto trackPitchWindow     = "trackPitchWindow";     // mono: waves the pitch detector looks at (8 = classic)
    inline constexpr auto trackWaitPoly        = "trackWaitPoly";        // poly: wait after a pick (Off, 11, 21, 43 ms)

    // Speed / safety and Sensitivity are kept per mode: the ids for a tracking mode (see gl::TrackMode).
    inline const char* stabilityFor (int mode)   { return mode == 3 ? trackStabilityPoly : trackStability; }
    inline const char* sensitivityFor (int mode) { return mode == 3 ? trackSensitivityPoly : trackSensitivity; }
}

class GuitarLabProcessor : public juce::AudioProcessor,
                           private juce::AsyncUpdater,
                           private juce::AudioProcessorValueTreeState::Listener
{
public:
    GuitarLabProcessor();
    ~GuitarLabProcessor() override;

    // --- AudioProcessor ---
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Guitar Lab"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }

    int getNumPrograms() override    { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Snapshot files (.guitarlab): the whole plugin as a project saves it, to give to another Guitar Lab user.
    // The file leaves out the sender's calibration and Trainer scores; opening one keeps this player's own.
    juce::String snapshotText();
    bool loadSnapshot (const juce::String& xmlText);   // false: not a Guitar Lab snapshot (nothing changes)

    // --- Shared state (message thread) ---
    juce::AudioProcessorValueTreeState params;

    gl::Instrument instrument;      // edit on the message thread, then call phraseChanged()
    gl::Phrase     phrase;          // edit on the message thread, then call phraseChanged()
    gl::Trainer    trainer;
    gl::MidiSettings midiSettings;  // keyswitches etc; numbers from params are copied in by syncSettings()

    // Song Chords tab: the chords found in a song file (message thread; saved with the project). The audio itself is never
    // saved: songPath says where the file is (left out of snapshots).
    gl::SongAnalysis song;
    juce::String songPath, songName;
    gl::SongPlayer songPlayer;

    // Text fields that are saved with the project.
    juce::String reharmInput { "I V vi IV" };
    juce::String reharmShapes;   // the fingerings of its chords entered on the neck: "3,1,0,2,3,-1" (high string first) per chord, "|" between

    // Everything the window shows that is not a parameter (open tab, window size, the choices in every panel).
    // The window is deleted when a DAW hides it; the panels keep their state here (UI/UiMemory.h). Message thread only.
    juce::ValueTree uiState { "UiState" };

    // Work in progress in the panels (reharm result, trainer question, undo history...). Kept here so it is still
    // there when the window opens again; not saved in the project. The panels use these through references.
    struct PanelWork
    {
        // Reharm Lab
        juce::String reharmFor;                  // input, key and tuning the result below belongs to
        std::vector<gl::TimedChord> reharmResult;
        std::vector<gl::Voicing> reharmVoicings;
        gl::Voicing reharmShown;
        int  reharmShownRoot = -1;               // root of reharmShown when it is not the chosen card or idea (Tonnetz, Play)
        bool reharmSelectedInResult = true;
        int  reharmSelected = -1;
        unsigned reharmSeed = 1;
        std::vector<gl::TimedChord> reharmIdeas;  // "Recommend": ideas for the next chord
        unsigned reharmIdeaRound = 0;
        int reharmIdeaSelected = -1;
        std::vector<gl::TimedChord> reharmCopiedTop, reharmCopied;   // Ctrl + C: chords of the top row, and of the bottom row (from = place in the first)
        struct ReharmState   // the Reharm Lab before a change (its Undo)
        {
            juce::String input;
            int keyTonic = 0;
            bool keyMinor = false;
            std::vector<gl::TimedChord> result;
            std::vector<gl::Voicing> voicings;
            juce::String shapes;    // reharmShapes
        };

        // Trainer
        std::optional<gl::Question> question;
        std::vector<gl::FretPos> clicked, missed, wrong;
        bool answered = false;
        juce::String trainerFeedback;
        bool trainerFeedbackGood = true;
        // Questions asked before (the Trainer's Back button), oldest first, at most 50; trainerAt = the one shown.
        struct PastQuestion
        {
            gl::Question question;
            std::vector<gl::FretPos> clicked, missed, wrong;
            bool answered = false;
            juce::String feedback;
            bool good = true;
        };
        std::vector<PastQuestion> trainerHistory;
        int trainerAt = -1;

        // Calibration wizard (paused while the window is closed: it waits for Listen again)
        gl::CalibrationSession calSession;
        int  calPage = 0;                        // CalibrationWizard::Page
        bool calOpen = false;
        std::optional<gl::Calibration> calTryBackup; // "Try it": the calibration in use before the new one was tried
        gl::CalibrationAudio calAudio;           // Full calibration: the sound of every fret (Poly learns from it)

        // Poly learning this guitar's sound from calAudio (NoteLearner), on its own thread, after a Full calibration.
        struct NoteLearning
        {
            std::thread worker;
            std::atomic<double> progress { 0.0 };
            std::atomic<bool> cancel { false }, done { false };
            gl::NoteNet result;                  // read only after done
            ~NoteLearning() { cancel = true; if (worker.joinable()) worker.join(); }
        };
        std::unique_ptr<NoteLearning> calLearning;
        bool calConfirmed = false;               // the player said the last step was right (Finish): learning may start

        // Play & Write
        std::vector<gl::NoteEvent> clipboard;
        double phraseCursor = 0.0;
        double phrasePlayMark = 0.0;
        int phraseSelected = -1;
        std::vector<int> phraseSelection;
        float phraseZoom = 1.0f;
        bool phraseAutoFit = true;
        int phraseViewX = 0;
        std::vector<gl::TimedChord> phraseIdeas;  // "Recommend": ideas for the chord at the cursor
        unsigned phraseIdeaRound = 0;
        gl::Key phraseIdeaKey;

        // Song Chords
        std::vector<float> songPeaks;             // the song's loudness picture (SongPlayer::kPeaksPerSecond)
        juce::String songPeaksFor;                // ... of this file
        juce::String songProblem;                 // what went wrong with the last file
        int songSelected = -1;

        // Polyrhythm: polyCurrent = the tab after its last change (polyToText); a change after a pause (or a checkpoint)
        // starts a new Undo step, so one slider drag is one step.
        std::string polyCurrent;
        double polyLastChange = 0.0;

        // The whole app's Undo / Redo (Ctrl + Z / Ctrl + Y, and the Undo buttons). A step is how the work was before a
        // change: the phrase, the polyrhythm and the Reharm Lab together, and the tab it was made on, so a change that
        // crosses tabs (Re-time selection, Write to Play & Write, To Reharm Lab...) comes back in one step.
        struct AppStep { std::string phrase, poly, song; juce::String songPath, songName; ReharmState reharm; int tab = 0;
                         // The change moved the part that repeats (Polyrhythm tab): where it was, and where it went.
                         bool loopMoved = false; std::pair<double, double> loopWas, loopNow; };
        std::vector<AppStep> undoSteps, redoSteps;
    } work;
    int  reharmKeyTonic = 0;
    bool reharmKeyMinor = false;

    // Re-renders the phrase into MIDI events (call after any change to phrase, instrument or settings).
    void phraseChanged();
    void syncSettings();

    // Live notes from the fretboard / piano. Safe to call from the message thread.
    void liveNoteOn  (int string, int fret);
    void liveNoteOff (int string);
    void allLiveNotesOff();              // stops every string (before a new chord is played)

    // Undo (message thread): the work as it is now, as a step made on `tab` (polyBefore: the polyrhythm as it was before
    // a change already made); rememberStep adds it (Redo is cleared; nothing is added when nothing changed since the last
    // step); dropLastStep takes back the step just added when the change did not happen.
    PanelWork::AppStep currentStep (int tab, const std::string* polyBefore = nullptr) const;
    void rememberStep (int tab, const std::string* polyBefore = nullptr);
    void dropLastStep();
    void liveBend    (int string, double semitones);
    void liveRaw     (const juce::MidiMessage& m);

    // Notes at exact times from now (the Trainer's chords and intervals): the audio thread starts and stops them, so a
    // strum's spacing is the same every time (message-thread timers can be 10-15 ms late). A new call replaces what is
    // still waiting and stops the notes it started; an empty list just stops.
    struct TimedSpot { gl::FretPos pos; double onMs = 0.0, offMs = 0.0; };
    void playTimed (const std::vector<TimedSpot>& spots);

    // Internal transport (used when "sync to host" is off or the host is stopped).
    // fromBeat: where Play starts (beats); stopAt >= 0: Play stops there by itself (playing a selection once).
    void setInternalPlaying (bool shouldPlay, double fromBeat = 0.0, double stopAt = -1.0);
    bool isInternalPlaying() const { return internalPlaying.load(); }

    // Loop one section of the phrase while Guitar Lab's own Play runs (beats). loopEnd <= loopStart = whole phrase.
    std::atomic<double> loopStart { 0.0 }, loopEnd { 0.0 };

    // One bar of metronome clicks, then Play starts at startBeat; with thenRecord, Record guitar starts with it.
    void startCountIn (double startBeat, bool thenRecord);
    void cancelCountIn() { countingIn = false; }
    bool isCountingIn() const { return countingIn.load(); }
    std::atomic<int> countInBeat { 0 };  // 1, 2 ... while counting in (for the display)

    // Short sounds for the calibration wizard, mixed into the audio output only (never MIDI). Message thread.
    enum class Cue { None, Start, Ok, Problem };
    void playCue (Cue c) { pendingCue = (int) c; }

    // --- Read by the UI to draw what is sounding ---
    std::atomic<double> playheadBeat { -1.0 };
    std::array<std::atomic<int>,   gl::kMaxStrings> soundingFret {};  // -1 = silent
    std::array<std::atomic<float>, gl::kMaxStrings> soundingBend {};  // semitones
    std::array<std::atomic<float>, gl::kMaxStrings> soundingSlide {}; // semitones of soundingBend that slide along the string (phrase playback)
    std::array<std::atomic<bool>, 128> externalNotes {};              // notes coming in from the host

    std::function<void()> onStateLoaded; // the editor refreshes itself when a project is loaded

    // Tap rhythm (Play & Write): while set, Play plays this phrase instead (the rest of the phrase as backing, longer so
    // Play does not loop back). Message thread; call phraseChanged() after setting or clearing it.
    std::unique_ptr<gl::Phrase> playbackPhrase;
    std::atomic<double> playheadMs { 0.0 };   // when playheadBeat was last set (Time::getMillisecondCounterHiRes)
    std::atomic<bool> forceClicks { false };  // Tap rhythm: the metronome clicks even when its switch is off

    // --- Polyrhythm tab: its own clock; every hit is a MIDI note and (built-in sound on) a hit in the audio ---
    gl::Polyrhythm polyrhythm;           // message thread; saved with the project; call polyChanged() after editing it
    void polyChanged();                  // hands a copy to the audio thread
    void setPolyPlaying (bool play);     // Play starts at the start of a cycle
    bool isPolyPlaying() const { return polyPlaying.load(); }
    // Where it is: polyPosition beats since Play (-1 = stopped) at polyPositionMs (Time::getMillisecondCounterHiRes),
    // moving polyBeatsPerMs; polyBpmNow = the tempo now (Speed up changes it).
    // Loop part: only [polyLoopStart, polyLoopEnd) repeats (beats since Play), while the tab runs on its own clock (not with
    // Play & Write or the DAW). Speed up and Gaps then count the rounds. End <= start = off.
    // moved = the same notes at other times (something before them came or went): the sound goes on where it is in them.
    void setPolyLoop (double start, double end, bool moved = false) { polyLoopMoved = moved; polyLoopStart = start; polyLoopEnd = end; }
    std::atomic<bool> polyLoopMoved { false };
    std::atomic<double> polyLoopStart { 0.0 }, polyLoopEnd { 0.0 };
    std::atomic<bool>   polyLooping { false };   // it repeats a part now
    std::atomic<int>    polyRound { 0 };         // how many times round it has been
    static constexpr double kMinPolyLoop = 0.05;   // beats
    std::atomic<double> polyPosition { -1.0 }, polyPositionMs { 0.0 }, polyBeatsPerMs { 0.0 }, polyBpmNow { 0.0 };

    // The rhythms under the tab (Play & Write's Rhythm switch; the flags are in Phrase::rhythms): while Play or the DAW
    // plays the phrase, each rhythm plays with it from its flag to the next one's, and Play uses its tempo (not with its
    // Follow DAW tempo). `polyrhythm` is the open flag's rhythm. Message thread.
    void setRhythmLink (bool on, double at);    // with one flag (or none yet) it goes to `at`; more flags stay
    bool isRhythmLinked() const { return phrase.rhythmOn && ! phrase.rhythms.empty(); }
    double rhythmStart() const { return underParts.empty() ? rhythmLinkAt() : underParts.front().start; }   // the first flag, inside the phrase
    double rhythmLinkAt() const { return phrase.rhythms.empty() ? 0.0 : phrase.rhythms.front().at; }
    const std::vector<gl::RhythmPart>& rhythmParts() const { return underParts; }   // what plays now, part i = flag i
    int  rhythmPartAt (double beat) const { return gl::rhythmPartAt (underParts.data(), (int) underParts.size(), beat); }
    bool rhythmTempoAt (double beat) const;     // Play uses a rhythm's tempo at this beat of the phrase
    juce::String rhythmFlagName (int flag) const;
    void moveRhythm (int flag, double at);      // stays between its neighbours
    int  addRhythm (double at, const std::string& name, const std::string& text);   // its number, -1 = no room or one is there
    void removeRhythm (int flag);               // the last one: the switch goes off
    void setRhythmOf (int flag, const std::string& name, const std::string& text);
    void openRhythm (int flag);                 // into the Polyrhythm tab; the rhythm there goes back to its own flag
    void setRhythmBpm (int flag, double bpm);
    // The phrase with the tempos Play has (the rhythms' under the tab); firstBpm = bar 1's. For files (the DAW's tempo is not asked).
    gl::Phrase heardPhrase (double& firstBpm) const;
    std::atomic<float> rhythmLevel { 1.0f };    // Rhythm volume: only under the tab, on top of each rhythm's own; saved with the project

    // --- Autosave: a copy of the work once a minute while it changes, deleted when Guitar Lab closes normally. What is
    // left over is from a crash: the window offers it (message thread).
    void autosave();
    static juce::File& recoveryFolder();
    static juce::File findCrashedCopy();        // the newest copy whose Guitar Lab is gone; none = File()
    bool loadCrashedCopy (const juce::File& file);
    std::atomic<bool> polyWithPlay { false };   // the rhythm is running with Play now (polyPosition -1: before its start)
    double playBpmAt (double beat) const;       // the tempo Play has at a beat of the phrase (message thread)

    // Bars from (Play & Write): while the rhythm plays under the tab, the phrase has its time signatures and groups
    // (polyBarsUnderPhrase). -2 = its own bars, -1 = the rhythm's, 0.. = that layer's. phraseChanged() keeps them right.
    int rhythmBarsFrom = -2;              // message thread, saved with the project
    bool rhythmBarsPossible = true;       // false: the rhythm's bars are no time signatures, so the own ones are shown
    int barsVersion = 0;                  // goes up when they change (Play & Write shows them again)
    int rhythmVersion() const { return polyVersion.load(); }

    // --- Guitar-to-MIDI tracking ---
    gl::Calibration calibration;         // message thread; copied into the tracker by rebuildTracker()
    std::atomic<bool> calibrating { false }; // true while the wizard runs: tracker sends no MIDI
    void rebuildTracker();               // call after changing calibration, instrument or tracking settings
    void discardPendingUiEvents();       // start a new editor without replaying old notes into step input
    int  popFrames (gl::AnalysisFrame* dest, int maxFrames); // message thread: analysis frames for tuner + wizard
    int  numGuitarInputs() const { return getTotalNumInputChannels(); }

    // --- Recording tracked notes into the phrase ---
    struct RecordEvent
    {
        double  beat = 0.0;     // recording clock (DAW / Play position, or a free clock at the current tempo)
        bool    aligned = false;// true when the clock was the DAW / Play position (keep the place in the bar)
        uint8_t status = 0, data1 = 0, data2 = 0;
    };
    std::atomic<bool> recordingGuitar { false };
    std::atomic<bool> stepInputMono { false }; // Play & Write, Write mode (step input): Poly listens like Mono meanwhile

    // --- Every note the tracker sends (note log, "Try it", saved clips) ---
    struct TrackedEvent
    {
        juce::int64 sample = 0;   // audio samples since the plugin started
        uint8_t status = 0, data1 = 0, data2 = 0;
        juce::int64 pick = -1;    // note-on: the sample where its pick started (-1 = no pick found, e.g. a hammer-on)
    };
    int popTrackedEvents (TrackedEvent* dest, int maxEvents); // message thread

    // --- Lighthouse tuner: the raw guitar input, copied only while the tuner is open (or while calibrating) ---
    std::atomic<bool> tunerOn { false };
    void readTunerInput (float* dest, int count) const; // the newest `count` samples (count <= tunerRingSize()), message thread
    static constexpr int tunerRingSize() { return kTunerRing; }
    juce::int64 samplesSoFar() const { return samplesProcessed.load(); }
    int    popRecordEvents (RecordEvent* dest, int maxEvents); // message thread
    double currentBpm() const { return renderBpm(); }

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void handleAsyncUpdate() override;  // host tempo or a setting changed: re-render / rebuild the tracker
    void processPart (juce::AudioBuffer<float>&, juce::MidiBuffer&, int partOffset); // processBlock's work
    void parameterChanged (const juce::String& id, float) override;
    std::atomic<bool> trackerDirty { false };
    static const std::vector<const char*>& listenedParams();
    std::vector<int> trackerTuning;     // tuning the tracker was built for
    double renderBpm() const;

    void emitPhrase (juce::MidiBuffer& out, double ppqStart, double ppqEnd, double samplesPerBeat, int numSamples);

    // Metronome clicks (audio thread): short beeps, higher on the first beat of a bar.
    struct ClickPlan { int count = 0; std::array<int, 16> at {}; std::array<bool, 16> accent {}; };
    // The phrase's time signatures for the audio thread: from `start` (beats) on, bars of `bar` beats clicked at `clicks`
    // (quarter notes from the bar start; the first is accented). phraseChanged / startCountIn fill them under meterLock
    // and bump meterVersion; processBlock copies them with a try-lock when the version changed (no allocation).
    struct MeterPart { double start = 0.0, bar = 4.0; std::array<double, 16> clicks {}; int numClicks = 0; };
    static MeterPart meterPartOf (const gl::MeterChange& m, double start);
    // The metronome clicks in [fromBeat, toBeat) (past the loop length the parts repeat, like the phrase's playback).
    static void addPartClicks (ClickPlan& plan, const MeterPart* parts, int numParts, double loop,
                               double fromBeat, double toBeat, double samplesPerBeat);
    static constexpr int kMaxMeterParts = 513;   // a change in every bar (a rhythm's 7/8 9/8 ...)
    juce::SpinLock meterLock;
    std::array<MeterPart, kMaxMeterParts> meterParts {}, audioMeterParts {};
    int    numMeterParts = 1, audioNumMeterParts = 1;
    double meterLoop = 0.0, audioMeterLoop = 0.0;   // the phrase length when it has more than one part, else 0
    MeterPart countInPart, audioCountInPart;        // the count-in bar (the time signature where Play starts)
    // The phrase's tempo changes for the audio thread (copied with the time signatures): from `start` beats on, `bpm`.
    struct TempoPart { double start = 0.0, bpm = 120.0; };
    std::array<TempoPart, kMaxMeterParts> tempoParts {}, audioTempoParts {};
    int numTempoParts = 0, audioNumTempoParts = 0;
    double tempoAt (double beat, double firstBpm) const;   // audio thread: Play's tempo there (looped like the phrase)
    std::atomic<int> meterVersion { 0 };
    int audioMeterVersion = -1;
    void renderClicks (juce::AudioBuffer<float>& audio, const ClickPlan& plan);
    int    clickLeft = 0, clickTotal = 1;
    double clickPhase = 0.0, clickFreq = 1000.0;
    // Calibration cues (audio thread): up to two tones one after the other.
    void renderCue (juce::AudioBuffer<float>& audio);
    std::atomic<int> pendingCue { 0 };
    std::array<double, 2> cueFreq {};
    std::array<int, 2> cueLength {};
    int    cueTone = 2, cuePos = 0;
    double cuePhase = 0.0;
    std::atomic<bool> countingIn { false }, countInReset { false }, countInRecord { false };
    std::atomic<double> countInStart { 0.0 };
    double countInClock = 0.0;
    // Polyrhythm (audio thread): polyChanged() writes polyShared under polyLock; the audio thread copies it with a
    // try-lock when polyVersion changed.
    // Hits in this block: MIDI notes into out (note-offs half a step later, polyOffs), the built-in hits when `sound`.
    // transport / ppqStart / bpm = the DAW's or Guitar Lab's own Play (Follow DAW tempo and the Rhythm switch use them);
    // playEnd = where Play stops or jumps back in this block (the Rhythm switch).
    void renderPolyrhythm (juce::AudioBuffer<float>& audio, juce::MidiBuffer& out, bool transport, double ppqStart,
                           double playEnd, double bpm, bool sound);
    std::vector<gl::RhythmPart> underParts;   // message thread: the rhythms under the tab
    // The same for the audio thread (underShared under polyLock; copied with a try-lock when underVersion changed). All
    // places exist from the start, so copying never allocates.
    struct UnderTab { std::vector<gl::RhythmPart> parts { (size_t) gl::kMaxRhythmFlags }; int count = 0, open = 0; };
    UnderTab underShared, audioUnder;
    std::atomic<int> underVersion { 0 };
    int audioUnderVersion = -1;
    bool updateRhythmBars();              // makes the parts, and puts their bars on the phrase, or its own back; true = the bars changed
    gl::Phrase playedPhrase (const gl::Phrase& from) const;   // with the tempos Play has now
    std::vector<gl::Phrase::TempoChange> renderedTempos;      // the tempos the phrase was rendered at (and renderedBpm)

    // Autosave: the file is named by a lock this Guitar Lab holds, so another one can see whether it still runs.
    struct AutosaveTimer : juce::Timer
    {
        explicit AutosaveTimer (GuitarLabProcessor& p) : proc (p) { startTimer (60000); }
        void timerCallback() override { proc.autosave(); }
        GuitarLabProcessor& proc;
    };
    AutosaveTimer autosaveTimer { *this };
    juce::String autosaveId, autosavedWork;
    std::unique_ptr<juce::InterProcessLock> autosaveLock;
    juce::String workSignature() const;   // the music, as text: a copy is only written when it changed
    struct PolyOff { int channel = 0, note = 0, due = 0; };
    std::array<PolyOff, 128> polyOffs {};
    int numPolyOffs = 0;
    juce::SpinLock polyLock;
    gl::Polyrhythm polyShared, audioPoly;
    std::atomic<int> polyVersion { 0 };
    int audioPolyVersion = -1;
    std::atomic<bool> polyPlaying { false }, polyRestart { false };
    double polyClock = 0.0;               // beats since Play
    double polyLoopFrom = 0.0, polyLoopTo = 0.0;   // the part that repeats now (audio thread)
    uint32_t polyDice = 0x9e3779b9u;      // the dice for hits that play only sometimes (a small fixed generator)
    gl::PercussionVoices percussion;
    std::vector<float> polyMix;           // one block of the hits (mono), sized in prepareToPlay
    void allNotesOff (juce::MidiBuffer& out, int samplePos);
    void track (const juce::MidiMessage& m);

    gl::PluckSynth synth;
    juce::MidiMessageCollector liveCollector;

    // playTimed: the list waiting for the audio thread (under timedLock), and the one it plays (audio thread only).
    struct TimedNote { int channel = 1, note = 60, velocity = 100; double onMs = 0.0, offMs = 0.0; bool on = false, done = false; };
    static constexpr int kMaxTimed = 16;
    juce::SpinLock timedLock;
    std::array<TimedNote, kMaxTimed> timedWaiting;
    int numTimedWaiting = 0;
    bool timedNew = false;
    std::array<TimedNote, kMaxTimed> timedNotes;
    int numTimed = 0;
    double timedElapsedMs = 0.0;
    void renderTimed (juce::MidiBuffer& out, int numSamples);
    juce::MidiBuffer midiOutput;
    juce::MidiBuffer partMidi, wholeMidi; // only for a block bigger than prepareToPlay said (processBlock)

    juce::SpinLock eventsLock;
    std::shared_ptr<std::vector<gl::MidiEvent>> events = std::make_shared<std::vector<gl::MidiEvent>>();
    std::shared_ptr<std::vector<gl::MidiEvent>> setup  = std::make_shared<std::vector<gl::MidiEvent>>();
    double loopLength = 16.0;
    std::array<std::atomic<int>, gl::kMaxStrings> tuningCopy {};
    std::atomic<int> stringsCopy { 6 };
    std::atomic<int> firstChannelCopy { 2 };
    std::atomic<int> bendRangeCopy { 12 };
    std::atomic<double> hostBpm { 0.0 };   // 0 = host has not told us
    double renderedBpm = 120.0;

    std::array<int, gl::kMaxStrings> liveNotes = [] { std::array<int, gl::kMaxStrings> a; a.fill (-1); return a; }(); // message thread only

    std::atomic<bool> internalPlaying { false };
    std::atomic<double> playStopAt { -1.0 };   // where Guitar Lab's own Play stops by itself, -1 = it loops
    std::atomic<bool> needSetup { true };
    std::atomic<bool> needAllOff { false };
    bool   wasPlaying = false;
    double internalPpq = 0.0;
    double lastPpqEnd = -1.0;
    double currentSampleRate = 44100.0;

    std::array<std::bitset<128>, 16> active; // notes we have sent note-on for (audio thread only)

    // Tracking (swapped under trackerLock; old trackers are freed on the message thread)
    juce::SpinLock trackerLock;
    std::unique_ptr<gl::GuitarTracker> tracker;
    juce::AudioBuffer<float> inputCopy;
    int maxBlock = 512;
    juce::AbstractFifo frameFifo { 8192 };
    std::vector<gl::AnalysisFrame> frameStore = std::vector<gl::AnalysisFrame> (8192);

    // Recording (audio thread)
    juce::AbstractFifo recordFifo { 16384 };
    std::vector<RecordEvent> recordStore = std::vector<RecordEvent> (16384);
    bool   wasRecording = false;
    juce::AbstractFifo trackedFifo { 4096 };
    std::vector<TrackedEvent> trackedStore = std::vector<TrackedEvent> (4096);
    std::atomic<juce::int64> samplesProcessed { 0 };
    gl::PickClock pickClock;   // when the guitar was picked (audio thread): the note log shows each note's delay
    static constexpr int kTunerRing = 1 << 19; // ~11 s at 48 kHz: a Full calibration copies each fret and chord from it
    std::vector<float> tunerRing = std::vector<float> ((size_t) kTunerRing);
    std::atomic<int> tunerWrite { 0 };
    bool   recordUsesTransport = false;
    double recordClock = 0.0;

    JUCE_DECLARE_WEAK_REFERENCEABLE (GuitarLabProcessor)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuitarLabProcessor)
};
