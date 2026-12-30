#pragma once

#include "Theory/Note.h"

#include <optional>
#include <string>
#include <vector>

namespace gl
{
    enum class ChordQuality
    {
        Major, Minor, Diminished, Augmented,
        Major7, Minor7, Dominant7, HalfDiminished7, Diminished7,
        Sus2, Sus4, Dominant9, Minor9, Major9, Dominant7b9, Dominant7Sharp9,
        // Added later (keep the order: new types only at the end)
        Major6, Minor6, Add9, MinorAdd9, SixNine, Dominant11, Dominant13, Dominant7Sus4, MinorMajor7, Augmented7, Minor11
    };

    struct Chord
    {
        PitchClass   root = 0;
        ChordQuality quality = ChordQuality::Major;    // for other symbols: the nearest type (the rules use it)
        PitchClass   bass = -1;                        // slash chord: this note is the lowest ("G/B"); -1 = none
        std::vector<int> custom;                       // other symbols ("7#11", "maj7#11", "alt"): their intervals
        std::string  suffix;                           // ... and their suffix as written; both empty = the quality's

        // Intervals above the root, in semitones (root = 0 is included). Without the slash bass.
        std::vector<int> intervals() const;
        // The notes, root first; a slash bass that is not a chord note comes last.
        std::vector<PitchClass> pitchClasses() const;

        // "Cmaj7", "F#m7b5", "Bb7", "G/B", "C7#11" ...
        std::string name (bool preferFlats = false) const;
        // The same chord without its slash bass.
        Chord withoutBass() const { auto c = *this; c.bass = -1; return c; }

        bool operator== (const Chord&) const = default;
    };

    std::string qualitySuffix (ChordQuality q);

    // The nearest of the types above for intervals mod 12 (0 = root; 2 = 9th, 5 = 11th / 4th, 9 = 6th / 13th).
    ChordQuality nearestQuality (const std::vector<int>& intervalsMod12);

    // Parses a chord symbol like "C", "Am7", "F#m7b5", "Bbmaj7", "G7b9", "Edim7", "Dsus4", a slash chord ("G/B",
    // "Am7/G") or any other symbol the chord finder reads ("C7#11", "Ebmaj7#11", "G7alt": custom intervals).
    // Notes without a chord name are written with dots, the lowest first: "C.E.F#" (custom intervals too).
    std::optional<Chord> parseChordSymbol (const std::string& text);

    // A key: tonic + major or minor (natural minor for diatonic chords).
    struct Key
    {
        PitchClass tonic = 0;
        bool minor = false;

        std::string name() const;
        bool prefersFlats() const { return keyPrefersFlats (tonic, minor); }

        // Scale notes, degree 0..6.
        std::vector<PitchClass> scale() const;

        // Diatonic chord on a degree (0..6). sevenths = add the 7th.
        Chord diatonicChord (int degree, bool sevenths) const;
    };

    // Parses Roman numerals relative to a key: "I", "vi", "IV", "V7", "bVII", "ii7", "viio", "iiø7", "V/V".
    std::optional<Chord> parseRomanNumeral (const std::string& text, const Key& key);

    // Parses a whole progression. Tokens split by spaces, commas, dashes or "|".
    // Each token can be a Roman numeral or a chord symbol.
    std::vector<Chord> parseProgression (const std::string& text, const Key& key, std::string* errorOut = nullptr);

    // Roman numeral label for a chord in a key ("bVII7", "V/ii" not tried — plain degree only).
    std::string romanLabel (const Chord& chord, const Key& key);
}
