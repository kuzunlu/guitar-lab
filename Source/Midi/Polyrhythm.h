#pragma once

#include "Midi/Phrase.h"
#include "Theory/Instrument.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace gl
{
    // The Polyrhythm tab: several layers of even steps over one shared cycle (3:2 = 3 even hits against 2 in the same
    // time). A step can be split: a group in brackets shares that one step's time evenly ("1 (2 3) 4 (5 6 7 8)" = 4 steps,
    // 8 hits), groups may hold groups. Fixed size and plain data, so the audio thread can copy it without allocating.
    constexpr int kMaxPolyLayers = 16;
    constexpr int kMaxPolyPulses = 64;     // steps in one layer
    constexpr int kMaxPolyHits = 128;      // hits in one layer, splits included
    constexpr int kMaxPolyPattern = 640;   // characters of a layer's pattern text
    constexpr int kMaxPolyGroup = 16;      // parts in one bracket group

    // One step (or part of a step) of a pattern: a hit, a rest, or a group that shares its time evenly among its parts.
    struct PolyNode
    {
        bool rest = false;
        std::vector<PolyNode> parts;      // empty = a hit or rest
    };
    // Reads a pattern: numbers or x = hits, - . _ r = rests, ( ) or [ ] = a group sharing one step's time; spaces or
    // commas between. "1 (2,3) 4 (5,6,7,8)". false (and why, in plain words) when it cannot.
    bool parsePolyPattern (const std::string& text, std::vector<PolyNode>& steps, std::string* error = nullptr);
    // The pattern with its hits numbered: "1 (2 3) 4 (5 6 7 8)"; rests are "-".
    std::string polyPatternText (const std::vector<PolyNode>& steps);

    // The sound of a layer (built-in, audio output only). The first five follow the layer's note.
    enum class PolySound { Wood, Clave, Click, Bell, Beep, Kick, Snare, HiHat, NumSounds };
    std::string polySoundName (PolySound s);
    bool polySoundHasPitch (PolySound s);

    struct PolyLayer
    {
        int       pulses = 3;            // even steps in one loop (1 .. kMaxPolyPulses); from the pattern
        double    offset = 0.0;          // beats this layer comes late (negative = early); any amount
        // Its own length in beats (5 sixteenths = 1.25): it loops on its own (a polymeter: 5 against 7 on 16ths).
        // 0 = the shared cycle.
        double    length = 0.0;
        PolySound sound = PolySound::Wood;
        int       note = 72;             // pitch of the sound, and the note written into the phrase
        float     volume = 0.8f;         // 0..1
        bool      muted = false;
        bool      solo = false;
        int       colour = 0;            // its colour (0..15), kept when the layer moves to another place

        // The steps, as text ("1 (2 3) 4"). Change it only with polySetPattern / polySetSteps / the hit functions below:
        // they also fill in the hits.
        std::array<char, kMaxPolyPattern> pattern {};
        int numHits = 0;                                // every hit (and rest) in time order
        std::array<double, kMaxPolyHits> hitAt {};      // where it starts: share of the cycle (offset not included)
        std::array<double, kMaxPolyHits> hitLength {};  // how long: share of the cycle
        std::array<uint8_t, kMaxPolyHits> hitStep {};   // the step it is in
        std::array<bool, kMaxPolyHits> hitRest {};      // silent

        std::string patternText() const { return std::string (pattern.data()); }
        bool hasSplits() const { return numHits != pulses; }
    };

    // The layer's steps as a tree, and a changed tree back into the layer (false, nothing changes: over the limits or
    // no steps). The step editor works on the tree.
    std::vector<PolyNode> polyStepsOf (const PolyLayer& l);
    bool polyStoreSteps (PolyLayer& l, const std::vector<PolyNode>& steps);

    // A new pattern for a layer; false (nothing changes, `error` says why) when it cannot be read or is too big.
    bool polySetPattern (PolyLayer& l, const std::string& text, std::string* error = nullptr);
    // Another number of steps: the steps that stay keep their splits and rests; new steps are plain hits.
    void polySetSteps (PolyLayer& l, int steps);
    void polyToggleRest (PolyLayer& l, int hit);   // a hit becomes silent, or sounds again
    // Splitting by hand (the lanes): own = false: the group the hit is in (a plain step: the step itself) gets `parts`
    // even parts (1 = one hit again; parts that stay keep what is inside them). own = true: the hit itself becomes a
    // group of `parts` (a group inside a group). Nothing changes when the result would be too big.
    void polySetParts (PolyLayer& l, int hit, int parts, bool own);
    int  polyPartsOf (const PolyLayer& l, int hit);   // parts of the group the hit is in (1 = a plain step)

    // The bracket groups of a layer (for drawing): where each starts and how long it is (shares of the cycle, offset
    // not included), its parts and how deep it sits (0 = it splits a step).
    struct PolyGroupSpan { double at = 0.0, length = 0.0; int parts = 2, depth = 0; };
    std::vector<PolyGroupSpan> polyGroups (const PolyLayer& l);

    struct Polyrhythm
    {
        std::array<PolyLayer, kMaxPolyLayers> layers {};
        int    numLayers = 2;
        double cycleBeats = 4.0;         // quarter notes one cycle lasts
        double bpm = 90.0;
        bool   accentFirst = true;       // each layer's first hit is louder
        float  volume = 0.8f;
        // Gaps (practice): 0 = off, 1 = every 2nd cycle silent, 2 = two cycles on, two off. Layer 1 always plays.
        int    gap = 0;
        // Speed up (practice): from bpm to rampTo, rampStep BPM more every rampEvery cycles.
        bool   rampOn = false;
        double rampTo = 140.0, rampStep = 5.0;
        int    rampEvery = 4;
        // Follow the tempo of Play & Write (or the DAW's with Sync) instead of bpm; while the DAW or Guitar Lab's own
        // Play runs, cycles are counted from its beat position (they line up with the bars). Speed up is not used then.
        bool   followTempo = false;
        int    midiChannel = 10;         // every hit is also a MIDI note (the layer's note) on this channel; 0 = no MIDI

        Polyrhythm();
    };

    // Is this layer heard (not muted; when any layer is soloed, only the soloed ones)?
    bool polyAudible (const Polyrhythm& p, int layer);
    // How long one loop of a layer lasts (beats): its own length, else the cycle.
    double polyLayerBeats (const Polyrhythm& p, int layer);
    // Where a layer's hit falls in its loop (0 <= phase < 1), offset included.
    double polyHitPhase (const Polyrhythm& p, int layer, int hit);
    // Where a layer's step starts in its loop (0 <= phase < 1), offset included.
    double polyStepPhase (const Polyrhythm& p, int layer, int step);
    // How long until every layer starts together again (beats; the cycle when no layer has its own length). 0 = not
    // within maxBeats.
    double polyPeriod (const Polyrhythm& p, double maxBeats = 1024.0);
    // Does this layer sound in this cycle (Gaps)? Layer 0 always does.
    bool polyCycleSounds (const Polyrhythm& p, int layer, long long cycle);
    // The tempo in a cycle (the speed-up included). Cycle 0 = when Play started.
    double polyBpmAt (const Polyrhythm& p, long long cycle);

    // "3:2", "7:5:3" (the audible layers' pulses, in layer order).
    std::string polyName (const Polyrhythm& p);

    // Places where two or more audible layers hit together, in the cycle that starts at `fromBeat` (layers with their
    // own length fall somewhere else in every cycle). phase = share of that cycle, beat = when (from Play's start).
    struct PolyLineUp
    {
        double phase = 0.0, beat = 0.0;
        std::vector<int> layers;
    };
    std::vector<PolyLineUp> polyLineUps (const Polyrhythm& p, double fromBeat = 0.0);

    // The smallest even grid (counts per polyPeriod, = per cycle without own lengths) that every audible hit falls on
    // (plain layers: the least common multiple of the steps). 0 = no such grid up to maxSteps (too fine to count).
    int polyCountingGrid (const Polyrhythm& p, int maxSteps = 48);
    // The grid steps (0-based) a layer hits on, for that grid.
    std::vector<int> polyGridHits (const Polyrhythm& p, int layer, int grid);

    // Plain-English help for the Learn box: what it is, where the layers meet, how to count it, exercises.
    struct PolyLesson
    {
        std::string what, meet, count, exercises;
    };
    PolyLesson polyLesson (const Polyrhythm& p);

    // Presets for the Presets box (pulses per layer).
    struct PolyPreset
    {
        std::string name;
        std::vector<int> pulses;
        // Polymeters: each layer's own length (beats, 0 = the cycle), pattern ("" = plain steps) and sound.
        std::vector<double> lengths;
        std::vector<std::string> patterns;
        std::vector<PolySound> sounds;
    };
    const std::vector<PolyPreset>& polyPresets();
    void polyApplyPreset (Polyrhythm& p, const PolyPreset& preset);   // tempo, cycle and practice settings stay
    // Layers with these pulses, with the usual notes and sounds; tempo, cycle and practice settings stay.
    void polySetPulses (Polyrhythm& p, const std::vector<int>& pulses);
    // A new layer's note and sound (they get lower with every layer).
    PolyLayer polyDefaultLayer (int index, int pulses);

    // Text save format (stored with the project).
    std::string polyToText (const Polyrhythm& p);
    Polyrhythm polyFromText (const std::string& text);

    // Writes `cycles` cycles from `startBeat` into the phrase: each audible layer on its own string (its note, moved by
    // octaves when it does not fit), one note per hit, as long as the hit, accents louder. Even groups that do not fit
    // the beat are marked as tuplets (a split step: when its step is a whole number of beats). Returns the notes added;
    // `skipped` gets the layers with no free string.
    int writePolyrhythm (Phrase& phrase, const Instrument& inst, const Polyrhythm& p, double startBeat, int cycles,
                         std::vector<int>* skipped = nullptr);
}
