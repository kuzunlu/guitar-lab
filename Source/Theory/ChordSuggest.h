#pragma once

#include "Theory/Chord.h"

#include <string>
#include <vector>

namespace gl
{
    // A chord's name spelled for the key: flats for lowered degrees (Eb, not D#, for bIII in C major), sharps for the
    // raised 7th of minor keys (C#dim7 in D minor).
    std::string chordNameInKey (const Chord& chord, const Key& key);
    std::string noteNameInKey (PitchClass note, const Key& key);   // the same spelling for a single note

    // Roman numeral like romanLabel, but the raised 7th of minor keys is "viio7", not "bio7".
    std::string romanInKey (const Chord& chord, const Key& key);

    // How well a key explains a list of chords (higher = better).
    struct KeyGuess
    {
        Key key;
        double score = 0.0;
    };

    // All 24 keys, best first. Chords made of the key's notes count most (in minor also V and V7 with the
    // leading tone); a home chord at the start or the end counts extra.
    std::vector<KeyGuess> guessKeys (const std::vector<Chord>& chords);

    // A chord that could come next, with a short reason ("V in D minor: builds tension that wants to go home").
    struct ChordIdea
    {
        Chord chord;
        double score = 0.0;
        std::string reason;
        int colour = 0;     // 0 = a plain chord of the key; 1 = some colour (9th, sus, secondary dominant, most borrowed
                            // chords); 2 = bold (tritone sub, altered 7b9 / 7#9, bVI and bIII in major)
    };

    // Every chord that could follow `before` in this key, best first: the key's own chords (also as 9th and sus
    // chords), V and V7 in minor, secondary dominants, borrowed chords, altered dominants and the tritone sub.
    // Never the last chord again. Colourful chords score lower: pickIdeas' spice brings them up.
    std::vector<ChordIdea> nextChordIdeas (const std::vector<Chord>& before, const Key& key);

    // A few ideas to show, one per root. round 0 = the best ones; every later round (Shuffle) is another mix of
    // suitable ones (random, but the same round always gives the same mix), avoiding the chords of the round before.
    // spice (0..1) only changes the later rounds: 0 = plain chords of the key first, 1 = colourful chords first.
    std::vector<ChordIdea> pickIdeas (const std::vector<ChordIdea>& ideas, int count, unsigned round, double spice = 0.0);


    // A scale to play over a chord or a key.
    struct ScaleIdea
    {
        std::string name;               // "A Phrygian", "D minor pentatonic"
        std::vector<PitchClass> notes;  // from the root up
        std::vector<std::string> names; // the same notes, spelled for the scale ("A", "Bb", "C#"...)
        std::string why;                // "the notes of D minor, starting from A"
    };

    // Scales for soloing over the whole key (the key's own scale, then its pentatonic).
    std::vector<ScaleIdea> scalesForKey (const Key& key);

    // Scales rooted on the chord's root that hold every chord note and stay as close to the key as they can.
    // Best first, at most two.
    std::vector<ScaleIdea> scalesForChord (const Chord& chord, const Key& key);

    // A whole progression drawn as a walk over the Tonnetz, from the key's home chord: `length` major and minor
    // chords, each 1-3 P/L/R steps from the one before. Spice 0 = smooth steps that stay in the key; 0.5 = two-step
    // film moves too; 1 = far jumps (N, S, H) and runs round the hexatonic / octatonic cycles. The last chord leads
    // back to the first, so the walk can loop. The same seed gives the same walk.
    struct WalkStep
    {
        Chord chord;
        std::string move;   // how it got there: "R", "P then L", "S (slide)", "L (round the hexatonic cycle)"; "" = start
    };
    std::vector<WalkStep> tonnetzWalk (const Key& key, int length, double spice, unsigned seed);
}
