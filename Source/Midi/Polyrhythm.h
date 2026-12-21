#pragma once

#include "Midi/Phrase.h"
#include "Theory/Instrument.h"

#include <algorithm>
#include <array>
#include <cmath>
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
    constexpr int kMaxPolyGroup = 31;      // parts in one bracket group (as many as a tuplet in Play & Write)
    constexpr int kMaxPolyDepth = 8;       // groups inside groups
    // Lengths are counted in 1/240240 beat (1680 x 11 x 13): 16ths, triplets, 32nds and 5s, 7s, 11s and 13s in a beat
    // all fit exactly. Saved texts keep the older 1/1680 beat (a decimal for 11ths and 13ths), so old files read the same.
    constexpr int kPolyGrid = 240240;
    constexpr int kPolyGridSaved = 1680;
    constexpr int kMaxPolyBars = 16;       // bars in a changing-meter list (7/8 9/8 ...)
    constexpr int kMaxPolyLoops = 8;       // loops in a layer's phrase (each can be different: a fill in loop 4)

    // One step (or part of a step) of a pattern: a hit, a rest, or a group that shares its time evenly among its parts.
    struct PolyNode
    {
        bool rest = false;
        int  chance = 100;                // a hit plays this often (1..100 %); "5?50" in the text
        std::vector<PolyNode> parts;      // empty = a hit or rest
        // Play & Write's step editor: the notes this block came from (RhythmSelection), copied into its parts when it is
        // split. -1 = none (the Polyrhythm tab). Not in the pattern text.
        int  tag = -1;
    };
    // Reads a pattern: numbers or x = hits, - . _ r = rests, ( ) or [ ] = a group sharing one step's time; spaces or
    // commas between. "1 (2,3) 4 (5,6,7,8)". A hit with ?NN plays only NN % of the time: "3?50". false (and why, in plain words) when it cannot.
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
        // The unit the own length was chosen in, in 1/kPolyGrid beat (kPolyGrid / 4 = sixteenths, / 5 = 16th quintuplets...; 0 = any), so
        // "6 sixteenths" stays "6 sixteenths" (not "3 eighths"). Only for showing it.
        int       lengthUnit = 0;
        // Loops in its phrase (1..kMaxPolyLoops). With 2 or more, the pattern is one top-level group per loop
        // ("(1 2 3 4 5) (6 7 8 9 10)"), each as long as one loop, so every loop can be edited on its own.
        int       loops = 1;
        // Where "Re-time selection" puts its hits: 0 = the chords (the selected notes no string layer takes), 1..8 = the
        // selected notes on that string (1 = the highest), -1 = not used.
        int       target = 0;

        // The steps, as text ("1 (2 3) 4"). Change it only with polySetPattern / polySetSteps / the hit functions below:
        // they also fill in the hits.
        std::array<char, kMaxPolyPattern> pattern {};
        int numHits = 0;                                // every hit (and rest) in time order
        std::array<double, kMaxPolyHits> hitAt {};      // where it starts: share of the cycle (offset not included)
        std::array<double, kMaxPolyHits> hitLength {};  // how long: share of the cycle
        std::array<uint8_t, kMaxPolyHits> hitStep {};   // the step it is in
        std::array<bool, kMaxPolyHits> hitRest {};      // silent
        std::array<uint8_t, kMaxPolyHits> hitChance {}; // how often it plays (1..100 %)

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
    void polySetSteps (PolyLayer& l, int steps);   // steps in each loop (splits are kept)
    // Loops in the layer's phrase: more = copies of loop 1 at the end, fewer = the last ones go. false = too many hits.
    bool polySetLoops (PolyLayer& l, int loops);
    void polyCopyLoop (PolyLayer& l, int from);     // every loop becomes like loop `from` (0 = the first)
    int  polyLoopSteps (const PolyLayer& l);        // steps in one loop (its first loop)
    void polyToggleRest (PolyLayer& l, int hit);   // a hit becomes silent, or sounds again
    void polySetChance (PolyLayer& l, int hit, int chance);   // how often the hit plays (1..100 %)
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
        // Hits that play only sometimes (a chance below 100 %): false = a new roll every time round; true = rolled once
        // (from rollSeed), so the same variation comes back every time until Re-roll.
        bool     rollOnce = false;
        uint32_t rollSeed = 1;
        // Changing meters: bar lengths in beats (7/8 = 3.5) played in turn, then again; 0 or 1 bars = every cycle is
        // cycleBeats. A "Cycle" layer spreads its steps over each bar (closer in a short bar); the cycle numbers,
        // Gaps and Speed up count bars.
        std::array<double, kMaxPolyBars> bars {};
        int numBars = 0;

        Polyrhythm();
    };

    // ---- Bars (cycles) ----
    bool   polyHasBars (const Polyrhythm& p);                 // 2 or more bars in the list
    double polySequenceBeats (const Polyrhythm& p);           // all bars once (one cycle without a list)
    double polyBarLength (const Polyrhythm& p, long long bar);   // bar 0 = when Play started; any bar, also negative
    double polyBarStart (const Polyrhythm& p, long long bar);
    long long polyBarAt (const Polyrhythm& p, double beat);   // the bar a beat is in
    // "7/8 9/8" -> bar lengths (also beats "3.5 4.5"; at most kMaxPolyBars, each 0.5 .. 64 beats). false = cannot read.
    bool polyParseBars (const std::string& text, std::vector<double>& out, std::string* error = nullptr);
    std::string polyBarsText (const Polyrhythm& p);           // "7/8 9/8" ("" without a list)

    double polyLayerBeats (const Polyrhythm& p, int layer);
    double polyHitPhase (const Polyrhythm& p, int layer, int hit);

    // Calls f (beat, hit, loop, beats) for every hit of a layer (rests too) that starts in [from, to): when, which hit,
    // which loop it is in (the bar for a "Cycle" layer with a bar list) and how long it lasts. No allocation (safe on
    // the audio thread).
    template <typename Fn>
    void polyForEachHit (const Polyrhythm& p, int layer, double from, double to, Fn&& f)
    {
        const auto& l = p.layers[(size_t) layer];
        if (l.length > 0.0 || ! polyHasBars (p))
        {
            const double loop = polyLayerBeats (p, layer);
            for (int k = 0; k < l.numHits; ++k)
            {
                const double in = polyHitPhase (p, layer, k) * loop;
                for (double m = std::floor ((from - in) / loop - 1.0e-9); ; m += 1.0)
                {
                    const double t = m * loop + in;
                    if (t >= to - 1.0e-9) break;
                    if (t >= from - 1.0e-9) f (t, k, (long long) m, l.hitLength[(size_t) k] * loop);
                }
            }
            return;
        }
        // A "Cycle" layer over changing bars: every bar plays it (with loops: loop bar % loops) over that bar's length.
        const int loops = std::max (1, l.loops);
        const double reach = std::abs (l.offset) + 1.0;
        for (long long bar = polyBarAt (p, from - reach); ; ++bar)
        {
            const double start = polyBarStart (p, bar), length = polyBarLength (p, bar);
            if (start > to + reach) break;
            const long long which = ((bar % loops) + loops) % loops;
            for (int k = 0; k < l.numHits; ++k)
            {
                const double phase = l.hitAt[(size_t) k] * loops;
                const int part = std::min (loops - 1, (int) std::floor (phase + 1.0e-9));
                if (part != which) continue;
                const double t = start + (phase - part) * length + l.offset;
                if (t >= from - 1.0e-9 && t < to - 1.0e-9) f (t, k, bar, l.hitLength[(size_t) k] * loops * length);
            }
        }
    }

    // Rolled once (Polyrhythm::rollOnce): does this hit play in this loop of its layer (loop = beats / loop length)?
    // The same answer every time for the same seed. Safe on the audio thread.
    bool polyRolledIn (const Polyrhythm& p, int layer, int hit, long long loop);

    // Is this layer heard (not muted; when any layer is soloed, only the soloed ones)?
    bool polyAudible (const Polyrhythm& p, int layer);
    // How long one loop of a layer lasts (beats): its own length, else the cycle (with a bar list: the first bar),
    // times its loops. With a bar list a "Cycle" layer follows the bars: use polyForEachHit for its times.
    // (declared above)
    // Where a layer's hit falls in its loop (0 <= phase < 1), offset included. (declared above)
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
    // Strings: each layer gets a free string of its own where its note fits (frets 0-15, then up to 24; moved by
    // octaves if it must); when none is left, it shares a string with layers that never start a hit at the same moment
    // (each note then ends where the next one on that string starts). `skipped` gets the layers still left out.
    // asHeard: Gaps and hits that play only sometimes are written as they sound (a hit with a chance: as rolled with
    // the seed, as with Roll once); else every hit of every cycle.
    int writePolyrhythm (Phrase& phrase, const Instrument& inst, const Polyrhythm& p, double startBeat, int cycles,
                         std::vector<int>* skipped = nullptr, bool asHeard = false);

    // Write to Play & Write: from the start of the bar the cursor is in (bar 1 when it is in a pickup), each cycle (or bar
    // of the bar list) becomes a bar of the phrase with its time signature (4 beats = 4/4, 3.5 = 7/8, 1.25 = 5/16), and
    // the polyrhythm's own tempo and Speed up become the phrase's tempo changes (not when it follows the app's tempo).
    // After the written bars, the time signature and tempo in force before come back. Then writePolyrhythm.
    struct PolyWriteResult
    {
        int added = 0;
        std::vector<int> skipped;             // layers left out (see writePolyrhythm)
        double start = 0.0, end = 0.0;        // what was written (beats)
        bool meters = false, tempos = false;  // time signatures / tempo changes were set
        bool metersImpossible = false;        // a cycle is no time signature (7/11 beat ...): the bars stayed as they were
        double firstBpm = 0.0;                // > 0: the Tempo setting (bar 1's tempo) must become this
    };
    PolyWriteResult writePolyrhythmAt (Phrase& phrase, const Instrument& inst, const Polyrhythm& p, double cursor, int cycles,
                                       double firstBpm, bool asHeard);

    // "Re-time selection": the selected notes keep their pitches and move onto the hits of the layers aimed at them
    // (PolyLayer::target), for `cycles` cycles from where the earliest one starts. A layer aimed at a string takes the
    // selected notes on that string, one at a time; the layers on "Chords" take the others, a chord (the notes that start
    // together) at a time. The notes are used in order, again from the first when there are more hits. Each note rings
    // until the next hit of its target. Selected notes no layer is aimed at stay as they are. Returns the notes written
    // (`written` gets them).
    int polyRetimeNotes (Phrase& phrase, const std::vector<int>& selection, const Polyrhythm& p, int cycles,
                         std::vector<NoteEvent>* written = nullptr);

    // "+ Layer from selection": a new layer (own length) with a hit where each selected note or chord starts, on the
    // coarsest grid that holds them all (16ths, 16th triplets, 32nds, 16th quintuplets or septuplets...), as long as whole
    // beats from the first note to the end of the last. perString: one layer per string instead (all as long, starting
    // with the first selected note), each aimed at its string (PolyLayer::target), so Re-time selection puts each
    // rhythm back on its string. Notes with tuplets (also inside tuplets), or on no such grid: the layer is their rhythm as
    // a tree (rhythmOfNotes, as Play & Write's Rhythm... shows it: beats split into groups), so writing it back gives the
    // same tuplets. false (and why; nothing added) when something does not fit.
    bool polyLayerFromNotes (Polyrhythm& p, const Phrase& phrase, const std::vector<int>& selection, std::string* error = nullptr,
                             bool perString = false);
}
