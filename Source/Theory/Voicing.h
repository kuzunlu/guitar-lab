#pragma once

#include "Theory/Chord.h"
#include "Theory/Instrument.h"

#include <vector>

namespace gl
{
    constexpr int kMuted = -1;

    // One fret per string (index 0 = highest string). kMuted = string not played.
    struct Voicing
    {
        std::vector<int> frets;

        int lowestFrettedFret() const; // ignores open strings; 0 if all open
        int highestFret() const;
        int span() const;              // highest - lowest fretted fret
        int numPlayed() const;
        std::vector<FretPos> positions() const;
        std::vector<MidiNote> notes (const Instrument& inst) const; // low to high

        bool isOpenChord() const;      // open strings, and the hand near the nut (up to fret 4)

        bool operator== (const Voicing&) const = default;
    };

    struct VoicingOptions
    {
        int  maxSpan          = 4;     // frets the hand must stretch (4 = normal, 5 = wide)
        int  minStrings       = 3;
        int  maxStrings       = 6;     // even on 8 strings, more than 6 notes gets muddy
        bool rootInBass       = true;  // lowest note must be the root
        bool allowOpenStrings = true;
        bool allowInnerMutes  = true;  // skip a string in the middle (jazz style)
        int  minFret          = 0;     // search only this part of the neck
        int  maxFret          = kNumFrets;
        bool dropFifthIfNeeded = true; // the 5th may be left out of 7th/9th chords
        bool easyFirst        = false; // the usual open chords first, then the usual barre shapes, then small stretches
    };

    // All playable voicings, best first. Every result has the root, 3rd and 7th (when the chord has one).
    std::vector<Voicing> findVoicings (const Chord& chord, const Instrument& inst, const VoicingOptions& options, int maxResults = 40);

    // For sorting a list to choose from (stable: equal ones stay as they were): open chords first, then the smallest
    // stretch, then the lowest place on the neck.
    bool easierToPlay (const Voicing& a, const Voicing& b);

    // Any set of notes: shapes that use only these pitch classes and contain all the required ones.
    struct ShapeRequest
    {
        PitchClass root = 0;
        std::vector<PitchClass> pitchClasses;   // root first, then 3rd... (the 2nd entry counts as the 3rd)
        std::vector<PitchClass> required;
        int bass = -1;                          // slash chord: this note must be the lowest (-1 = root, if rootInBass)
    };
    std::vector<Voicing> findShapes (const ShapeRequest& request, const Instrument& inst, const VoicingOptions& options, int maxResults = 40);

    // Picks one voicing per chord so the hand moves as little as possible.
    // startFret: the area of the neck to start near.
    std::vector<Voicing> voiceLead (const std::vector<Chord>& chords, const Instrument& inst,
                                    const VoicingOptions& options, int startFret = 3);

    // A chord was entered on the neck: the fingering to keep for it, at the same place. The usual shape the notes are part
    // of; else the notes as entered, when they are a complete and playable shape; else the nearest good shape.
    Voicing bestFingering (const Chord& chord, const Voicing& entered, const Instrument& inst);
    // It plays this chord: only chord notes, none of the needed ones missing.
    bool playsChord (const Voicing& v, const Chord& chord, const Instrument& inst);

    // Every voicing of a chord (up to maxResults), the one the hand reaches most easily from `previous` first
    // (the shape before it; empty frets = nothing before: the ones near startFret first).
    std::vector<Voicing> voicingsFrom (const Chord& chord, const Voicing& previous, const Instrument& inst,
                                       const VoicingOptions& options, int startFret = 3, int maxResults = 40);

    // Text like "x32010" (low to high). Frets above 9 are written in brackets: "x(10)(12)..."
    std::string voicingToText (const Voicing& v);
}
