#pragma once

#include "Midi/Phrase.h"
#include "Theory/Instrument.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace gl
{
    // The Polyrhythm tab: several layers of even steps over one shared cycle (3:2 = 3 even hits against 2 in the same
    // time). A step can be split: a group in brackets shares that one step's time evenly ("1 (2 3) 4 (5 6 7 8)" = 4 steps,
    // 8 hits), groups may hold groups. The audio thread's copies have room for the biggest layer from the start
    // (polyReserve), so copying into them never allocates.
    constexpr int kMaxPolyLayers = 16;
    constexpr int kMaxPolyPulses = 256;    // steps in one layer
    constexpr int kMaxPolyHits = 4096;     // hits in one layer, splits included
    constexpr int kMaxPolyPattern = 40960; // characters of a layer's pattern text
    constexpr int kMaxPolyGroup = 31;      // parts in one bracket group (as many as a tuplet in Play & Write)
    constexpr int kMaxPolyDepth = 8;       // groups inside groups
    // Lengths are counted in 1/240240 beat (1680 x 11 x 13): 16ths, triplets, 32nds and 5s, 7s, 11s and 13s in a beat
    // all fit exactly. Saved texts keep the older 1/1680 beat (a decimal for 11ths and 13ths), so old files read the same.
    constexpr int kPolyGrid = 240240;
    constexpr int kPolyGridSaved = 1680;
    constexpr double kMaxPolyBeats = 256.0;   // the cycle, a layer's own length, one bar
    constexpr int kMaxPolyLoops = 256;     // bars a layer plays in turn (each can be different: a fill in bar 4, 7/8 then 9/8)

    // One step (or part of a step) of a pattern: a hit, a rest, or a group that shares its time evenly among its parts.
    struct PolyNode
    {
        bool rest = false;
        int  chance = 100;                // a hit plays this often (1..100 %); "5?50" in the text
        std::vector<PolyNode> parts;      // empty = a hit or rest
        // Play & Write's step editor: the notes this block came from (RhythmSelection), copied into its parts when it is
        // split. -1 = none (the Polyrhythm tab). Not in the pattern text.
        int  tag = -1;
        bool accent = false;              // a hit with an accent of its own; "5!" in the text ("-!" = a silent one)
    };
    // Beats as people write them: 3, 1/2, 14 1/2, -1/8 (a decimal only when no fraction is that number). And back; "0.5" too.
    std::string polyBeatsText (double beats);
    double polyBeatsFromText (const std::string& text);
    // Reads a pattern: numbers or x = hits, - . _ r = rests, ( ) or [ ] = a group sharing one step's time; spaces or
    // commas between. "1 (2,3) 4 (5,6,7,8)". A hit with ?NN plays only NN % of the time: "3?50"; one with ! has an accent: "3!", "3!?50". false (and why, in plain words) when it cannot.
    bool parsePolyPattern (const std::string& text, std::vector<PolyNode>& steps, std::string* error = nullptr);
    // The pattern with its hits numbered: "1 (2 3) 4 (5 6 7 8)"; rests are "-".
    std::string polyPatternText (const std::vector<PolyNode>& steps);

    // The sound of a layer (built-in, audio output only). The first five follow the layer's note.
    enum class PolySound { Wood, Clave, Click, Bell, Beep, Kick, Snare, HiHat, HighTom, MidTom, LowTom, Crash, China,
                           NumSounds };   // saved as numbers: new ones go at the end
    std::string polySoundName (PolySound s);
    bool polySoundHasPitch (PolySound s);

    // The lengths of a layer's bars, 0 where none was set. On the heap: a rhythm must stay small enough for the stack.
    // polyReserve makes room for all of them, so a copy never allocates.
    struct PolyBarBeats
    {
        std::vector<double> v;
        double  operator[] (size_t b) const { return b < v.size() ? v[b] : 0.0; }
        double& operator[] (size_t b)       { if (b >= v.size()) v.resize (b + 1, 0.0); return v[b]; }
        void clear() { v.clear(); }
        bool operator== (const PolyBarBeats& o) const
        {
            for (size_t b = 0; b < std::max (v.size(), o.v.size()); ++b) if ((*this)[b] != o[b]) return false;
            return true;
        }
    };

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
        // Bars it plays in turn (1..kMaxPolyLoops; "loops" in the code). With 2 or more, the pattern is one top-level group
        // per bar ("(1 2 3 4 5) (6 7 8 9 10)"), so every bar can be edited on its own. Each is as long as the layer's
        // length (or the cycle); with ownBars each has its own length in beats (barBeats: 7/8 then 9/8 = 3.5, 4.5).
        // Only this layer changes. Set them with the polySetLoops / polyAddBar / polySetBarBeats functions.
        int       loops = 1;
        bool      ownBars = false;
        PolyBarBeats barBeats;
        std::bitset<kMaxPolyLoops> plainBars;   // bit b = the start of bar b has no accent (with "Accent bar starts" on)
        // Where "Re-time selection" puts its hits: 0 = the chords (the selected notes no string layer takes), 1..8 = the
        // selected notes on that string (1 = the highest), -1 = not used.
        int       target = 0;

        // The steps, as text ("1 (2 3) 4"). Change it only with polySetPattern / polySetSteps / the hit functions below:
        // they also fill in the hits.
        std::string pattern;
        int numHits = 0;                   // every hit (and rest) in time order; each list below has one entry per hit
        std::vector<double>   hitAt;       // where it starts: share of the cycle (offset not included)
        std::vector<double>   hitLength;   // how long: share of the cycle
        std::vector<uint16_t> hitStep;     // the step it is in
        std::vector<uint8_t>  hitRest;     // 1 = silent
        std::vector<uint8_t>  hitChance;   // how often it plays (1..100 %)
        std::vector<uint8_t>  hitAccent;   // 1 = it has an accent of its own (ask polyAccented: a bar start can be louder too)

        const std::string& patternText() const { return pattern; }
        bool hasSplits() const { return numHits != pulses; }
        bool operator== (const PolyLayer&) const = default;
    };

    // The layer's steps as a tree, and a changed tree back into the layer (false, nothing changes: over the limits or
    // no steps). The step editor works on the tree.
    std::vector<PolyNode> polyStepsOf (const PolyLayer& l);
    bool polyStoreSteps (PolyLayer& l, const std::vector<PolyNode>& steps);

    // A new pattern for a layer; false (nothing changes, `error` says why) when it cannot be read or is too big.
    bool polySetPattern (PolyLayer& l, const std::string& text, std::string* error = nullptr);
    // As polySetPattern, for text a person typed: a layer with several bars keeps them. The text has one ( ) per bar, or as
    // many steps as all bars together (they go into the bars as they are). Else false, nothing changes.
    bool polyTypePattern (PolyLayer& l, const std::string& text, std::string* error = nullptr);
    // Another number of steps: the steps that stay keep their splits and rests; new steps are plain hits.
    void polySetSteps (PolyLayer& l, int steps);   // steps in each loop (splits are kept)
    // Bars the layer plays in turn: more = copies of bar 1 at the end, fewer = the last ones go. false = too many hits.
    bool polySetLoops (PolyLayer& l, int loops);
    void polyCopyLoop (PolyLayer& l, int from);     // every bar gets the hits of bar `from` (0 = the first)
    int  polyLoopSteps (const PolyLayer& l);        // steps in one bar (its first)
    std::vector<int> polyStepsPerBar (const PolyLayer& l);
    // Where a bar starts and how long it is, as shares of the whole phrase.
    double polyLoopStart (const PolyLayer& l, int loop);
    double polyLoopShare (const PolyLayer& l, int loop);
    // Is this hit the first of its bar?
    inline bool polyStartsBar (const PolyLayer& l, int hit)
    {
        return hit == 0 || (l.loops > 1 && l.hitStep[(size_t) hit] != l.hitStep[(size_t) hit - 1]);
    }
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
        bool   accentFirst = true;       // the first hit of every bar of a layer is louder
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

        Polyrhythm();
        bool operator== (const Polyrhythm&) const = default;
    };
    // Room for the biggest rhythm: from then on, copying another one into this one never allocates (the audio thread).
    void polyReserve (Polyrhythm& p);

    // ---- A layer's bars ----
    double polyBaseBeats (const Polyrhythm& p, int layer);         // one bar when all are as long: its own length, else the cycle
    double polyBarBeats (const Polyrhythm& p, int layer, int bar); // how long this bar (0..loops - 1) of the layer is
    constexpr double kMinPolyBar = 0.25, kMaxPolyBar = kMaxPolyBeats;   // beats
    constexpr double kMinPolyPiece = 1.0 / 64.0;                        // a bar made by polyRemoveInTime may be this short
    bool polyAddBar (Polyrhythm& p, int layer, int after);         // a copy of bar `after`, right after it; false = no room
    // Where a part that repeats [from, to) (beats since Play) is after a change in a layer, so that it stays on the same notes:
    // at `at` (beats from the layer's start) `removed` beats went and `added` came. The layer started `offset` beats after Play
    // and was `length` beats long. A change at its very start or end stays outside; one inside makes it longer or shorter.
    std::pair<double, double> polyLoopAfter (double from, double to, double offset, double length, double at, double removed, double added);
    bool polyRemoveBar (Polyrhythm& p, int layer, int bar);        // false = it is the only one
    // Time at the end: a silent piece (one rest, `beats` long) right after bar `after`. Every hit of the layer keeps its time.
    bool polyAddRest (Polyrhythm& p, int layer, int after, double beats);
    // A new bar at the end: `count` hits, each 1/unit of a whole note (7, 8 = a 7/8 bar of 7 eighths). Nothing is copied.
    // false = no room, or shorter than kMinPolyBar.
    bool polyAppendBar (Polyrhythm& p, int layer, int count, int unit);
    // This bar becomes count/unit long, with `count` steps (as polyAppendBar). Steps as long as before keep their hits, a silent
    // bar stays silent; else they are new hits.
    bool polySetBarMeter (Polyrhythm& p, int layer, int bar, int count, int unit);
    // A layer that lasts a whole number of cycles goes (back) into the cycle, with a bar per cycle; it sounds the same. False,
    // nothing changes: it does not, a step goes over a cycle's end, or a bar of its own starts somewhere else.
    bool polyIntoCycle (Polyrhythm& p, int layer);
    bool polyReadMeter (const std::string& text, int& count, int& unit);   // "7/8" -> 7, 8; false = not a time signature
    // A new bar starts at this step (not the first of its bar) / this bar joins the one before it. No hit moves. False,
    // nothing changes: a bar would be too short, have over kMaxPolyPulses steps, be one too many, or (joining) the two have
    // steps of different sizes.
    bool polySplitBar (Polyrhythm& p, int layer, int bar, int step);
    bool polyJoinBar (Polyrhythm& p, int layer, int bar);
    // The accent of one hit goes on or off; no other accent and no bar changes. Off on a bar start that is loud because of
    // "Accent bar starts": that bar start stays plain (PolyLayer::plainBars); the last one off = the switch off.
    // False, nothing changes: no such hit, or the pattern has no room.
    bool polyToggleAccent (Polyrhythm& p, int layer, int hit);
    // The number of the first hit in a block of the step tree (path = its place at each level), -1 = no such block.
    int polyHitOfPath (const std::vector<PolyNode>& steps, const std::vector<int>& path);
    bool polyHasAccents (const Polyrhythm& p);      // is any hit accented?
    void polyClearAccents (Polyrhythm& p);          // none is
    // Writing in time ("Add in time"): the layer gets longer or shorter and every other hit keeps its length.
    // Add: a new step of `beats` right after this step (bar 0 .. / step in it; past the end = the last one).
    // Remove: the block at `path` (a step in the bar, then the part in it...; empty = the whole bar) goes with its time.
    // Steps of another length than their neighbours become a bar of their own, without an accent. A layer that follows
    // the cycle: alone, the cycle goes along; else it gets its own length. False, nothing changes: too much or nothing left.
    bool polyAddInTime (Polyrhythm& p, int layer, int bar, int step, double beats);
    bool polyRemoveInTime (Polyrhythm& p, int layer, int bar, std::vector<int> path);
    // Puts a piece of rhythm in at `at` (beats from the layer's start, up to its end); everything after it plays later by the
    // piece's length. `was` = the rhythm before the paste (its lengths), `p` = the one that gets the layer.
    // pieceIn (size): the piece as one bar in steps of `size` beats (empty = it does not fit them); size 0: as bars of any
    // steps. Inside a hit: the hit ends there and its rest is silent after the piece. False, nothing changes: too much.
    struct PolyPieceBar { std::vector<PolyNode> steps; double beats = 0.0; bool real = false; };   // real = a copied bar: it stays a bar
    bool polyInsertPiece (const Polyrhythm& was, Polyrhythm& p, int layer, double at, const std::function<std::vector<PolyPieceBar> (double size)>& pieceIn);
    // Takes [from, to) (beats from the layer's start) out with its time: what comes after it plays sooner. A hit that goes on
    // into it ends there; the rest of one that goes on after it is silent. False, nothing changes: too little is left.
    bool polyRemovePiece (const Polyrhythm& was, Polyrhythm& p, int layer, double from, double to);
    // Another length for one bar. Its steps keep their size: a longer bar gets more steps (rests when it has rests, else
    // hits), a shorter one loses its last ones. When that is no whole number of steps, the same steps share the new length.
    bool polySetBarBeats (Polyrhythm& p, int layer, int bar, double beats);
    void polyEqualBars (PolyLayer& l);                             // every bar as long as the layer's length again
    // The same length in every size of note: "26/4 = 26 beats = 104 16ths = 208 32nds = 416 64ths" (triplets when only they fit).
    std::string polyLengthText (double beats);
    std::string polyBeatsAsMeter (double beats);                   // 4 -> "4/4", 3.5 -> "7/8", 1.25 -> "5/16", else "1.1 beats"
    std::string polyBarsText (const PolyLayer& l);                 // "7/8 9/8" ("" when its bars are all as long)

    // Counts the rhythm in other beats, so one step of this layer (in its first bar) lasts `beats` beats. Every length, offset and
    // the tempo change together, so it sounds the same (17 steps in 13 beats at 128 BPM = 17 beats at 167.4). Speed up's goal
    // moves along, its step stays. false, nothing changes: a tempo outside 1 .. 300 BPM or a length out of range.
    bool polySetStepBeats (Polyrhythm& p, int layer, double beats);

    // ---- The rhythm's bars (= cycles: the cycle numbers, Gaps, Speed up, the time signatures written into Play & Write) ----
    // Every cycle is cycleBeats, or they follow the first heard layer with bars of different lengths.
    int    polyBarLayer (const Polyrhythm& p);                // that layer, -1 = none
    bool   polyHasBars (const Polyrhythm& p);
    double polySequenceBeats (const Polyrhythm& p);           // all its bars once (one cycle without them)
    double polyBarLength (const Polyrhythm& p, long long bar);   // bar 0 = when Play started; any bar, also negative
    double polyBarStart (const Polyrhythm& p, long long bar);
    long long polyBarAt (const Polyrhythm& p, double beat);   // the bar a beat is in

    double polyLayerBeats (const Polyrhythm& p, int layer);
    double polyHitPhase (const Polyrhythm& p, int layer, int hit);

    // Calls f (beat, hit, loop, beats) for every hit of a layer (rests too) that starts in [from, to): when, which hit,
    // which time round its phrase it is and how long it lasts; in time order. Only the hits in the range are looked at,
    // however many the layer has. No allocation (safe on the audio thread).
    template <typename Fn>
    void polyForEachHit (const Polyrhythm& p, int layer, double from, double to, Fn&& f)
    {
        const auto& l = p.layers[(size_t) layer];
        if (l.numHits <= 0 || to <= from) return;
        const double loop = polyLayerBeats (p, layer);
        const auto first = l.hitAt.begin(), last = first + l.numHits;   // in time order
        for (double m = std::floor ((from - l.offset) / loop - 1.0e-9); m * loop + l.offset < to - 1.0e-9; m += 1.0)
        {
            const double start = m * loop + l.offset;
            for (auto it = std::lower_bound (first, last, (from - start) / loop - 1.0e-9); it != last; ++it)
            {
                const double t = start + *it * loop;
                if (t >= to - 1.0e-9) return;
                if (t < from - 1.0e-9) continue;
                const int k = (int) (it - first);
                f (t, k, (long long) std::floor (t / loop + 1.0e-9), l.hitLength[(size_t) k] * loop);
            }
        }
    }

    // Is this hit louder? It has an accent of its own, or (Accent bar starts) it is the first hit of one of the layer's bars
    // (one bar: each time it starts again).
    inline bool polyAccented (const Polyrhythm& p, const PolyLayer& l, int hit)
    {
        return l.hitAccent[(size_t) hit] != 0
            || (p.accentFirst && polyStartsBar (l, hit) && ! l.plainBars[l.loops > 1 ? (size_t) l.hitStep[(size_t) hit] : 0]);
    }

    // Rolled once (Polyrhythm::rollOnce): does this hit play in this loop of its layer (loop = beats / loop length)?
    // The same answer every time for the same seed. Safe on the audio thread.
    bool polyRolledIn (const Polyrhythm& p, int layer, int hit, long long loop);

    // Is this layer heard (not muted; when any layer is soloed, only the soloed ones)?
    bool polyAudible (const Polyrhythm& p, int layer);
    // How long a layer's whole phrase lasts (beats): its own length, else the cycle, times its bars; with bars of
    // different lengths all of them together. (declared above)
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

    // ---- Under the tab (Play & Write's Rhythm switch) ----
    // The rhythm starts (beat 0) at `start` in the phrase, and starts again each time the phrase does (every `loop`
    // beats). Calls f (from, to, offset) for every part of Play's range [from, to) where it plays: from / to in the
    // rhythm's beats, offset = beats into the range. No allocation (safe on the audio thread).
    // `end`: it stops there in the phrase (the next rhythm's flag).
    template <typename Fn>
    void polyUnderPhrase (double from, double to, double start, double end, double loop, Fn&& f)
    {
        if (loop <= 0.0) return;
        for (double base = std::floor (from / loop) * loop; base < to; base += loop)
        {
            const double a = std::max (from, base + start), b = std::min (to, base + std::min (end, loop));
            if (b > a + 1.0e-12) f (a - base - start, b - base - start, a - from);
        }
    }
    template <typename Fn>
    void polyUnderPhrase (double from, double to, double start, double loop, Fn&& f)
    {
        polyUnderPhrase (from, to, start, loop, loop, f);
    }
    // One rhythm under the tab: from its flag to the next one's (beats of the phrase). See RhythmTrack.h.
    struct RhythmPart { double start = 0.0, end = 1.0e300; Polyrhythm rhythm; };
    // Its tempo at a beat of the phrase: before `start` the rhythm's first tempo, then Speed up counted from there.
    double polyBpmUnderPhrase (const Polyrhythm& p, double beat, double start);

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
    // octaves when it does not fit), one note per hit, as long as the hit. Even groups that do not fit
    // the beat are marked as tuplets (a split step: when its step is a whole number of beats). Returns the notes added;
    // `skipped` gets the layers with no free string.
    // Strings: each layer gets a free string of its own where its note fits (frets 0-15, then up to 24; moved by
    // octaves if it must); when none is left, it shares a string with layers that never start a hit at the same moment
    // (each note then ends where the next one on that string starts). `skipped` gets the layers still left out.
    // asHeard: Gaps and hits that play only sometimes are written as they sound (a hit with a chance: as rolled with
    // the seed, as with Roll once); else every hit of every cycle.
    // accents: when the rhythm has accents, those notes are accented (NoteEvent::accent) and the others softer; else all notes
    // are as loud.
    int writePolyrhythm (Phrase& phrase, const Instrument& inst, const Polyrhythm& p, double startBeat, int cycles,
                         std::vector<int>* skipped = nullptr, bool asHeard = false, bool accents = true);

    // Write to Play & Write: from the start of the bar the cursor is in (bar 1 when it is in a pickup), each cycle (or bar
    // of the layer the bars follow, polyBarLayer) becomes a bar of the phrase with its time signature (4 beats = 4/4, 3.5 = 7/8, 1.25 = 5/16), and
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
                                       double firstBpm, bool asHeard, bool accents = true);

    // One bar of the rhythm as a time signature. source: a layer (its bars), or -1 = the rhythm (polyBarLayer's bars, else the
    // first heard layer on the cycle; every heard layer has its own length: the first one's).
    // Groups: where that layer hits, in 8ths or 16ths, when some are threes ("1 - - 2 - - 3 -" over 4 beats = 8/8 3+3+2;
    // 2 hits in 3 beats = 6/8); else the usual ones. false = no such time signature (1/7 beat ...).
    bool polyBarAsMeter (const Polyrhythm& p, int source, long long bar, MeterChange& out);
    // The phrase gets the rhythm's bars from `start` on (notes stay where they are in time; before it its own bars, the
    // last one cut short there). Its own bars are kept in Phrase::rhythmBars; call it again after a change of the rhythm,
    // `start` or the phrase. `possible` = false: no such time signature, the own bars are shown. Returns whether the bars changed.
    bool polyBarsUnderPhrase (Phrase& phrase, const Polyrhythm& p, int source, double start, bool* possible = nullptr);
    // The same with several rhythms: each one's bars from its flag to the next (its last bar is cut short there).
    bool polyBarsUnderPhrase (Phrase& phrase, const std::vector<RhythmPart>& parts, int source, bool* possible = nullptr);
    void polyOwnBarsBack (Phrase& phrase);

    // "Re-time selection": the selected notes keep their pitches and move onto the hits of the layers aimed at them
    // (PolyLayer::target), for `cycles` cycles from where the earliest one starts. A layer aimed at a string takes the
    // selected notes on that string, one at a time; the layers on "Chords" take the others, a chord (the notes that start
    // together) at a time. The notes are used in order, again from the first when there are more hits. Each note rings
    // until the next hit of its target. Selected notes no layer is aimed at stay as they are. Returns the notes written
    // (`written` gets them). accents: when the rhythm has accents, the notes get the rhythm's accents instead of their own.
    int polyRetimeNotes (Phrase& phrase, const std::vector<int>& selection, const Polyrhythm& p, int cycles,
                         std::vector<NoteEvent>* written = nullptr, bool accents = false);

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
