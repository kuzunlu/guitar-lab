#pragma once

#include "Theory/Instrument.h"
#include "Theory/Voicing.h"

#include <string>
#include <vector>

namespace gl
{
    enum class Technique
    {
        Normal,
        HammerOn,        // legato: no new pick attack, softer
        PullOff,         // legato: no new pick attack, softer
        Tap,             // legato, but strong
        PalmMute,        // short and a bit softer
        DeadNote,        // muted "chk" sound: very short, quiet
        NaturalHarmonic, // pitch comes from the harmonic node (12th = +12, 7th = +19, 5th = +24 ...)
        PinchHarmonic,   // fretted note + 19 semitones (octave + fifth)
        NumTechniques
    };

    std::string techniqueName (Technique t);

    // Bend shape: points over the note's length.
    struct BendPoint
    {
        double position  = 0.0; // 0 = note start, 1 = note end
        double semitones = 0.0; // 1 = half step, 2 = whole step
    };

    enum class BendPreset
    {
        None, Bend, BendAndRelease, PreBend, PreBendAndRelease, BendHold, QuarterBend
    };

    std::string bendPresetName (BendPreset p);
    std::vector<BendPoint> makeBend (BendPreset preset, double semitones);

    enum class SlideType
    {
        None,
        SlideTo,         // glide from this fret to slideToFret during the note (legato)
        SlideInBelow,    // start a few frets below and glide up into the note
        SlideInAbove,    // start a few frets above and glide down into the note
        SlideOutDown,    // fall off down the neck at the end
        SlideOutUp       // slide up the neck at the end
    };

    std::string slideTypeName (SlideType s);

    struct NoteEvent
    {
        int    string = 0;
        int    fret   = 0;
        double start  = 0.0;  // beats from the phrase start
        double length = 1.0;  // beats
        int    velocity = 100;

        Technique technique = Technique::Normal;

        std::vector<BendPoint> bend;   // empty = no bend

        SlideType slide = SlideType::None;
        int    slideToFret   = 0;      // used by SlideTo
        double slideStart    = 0.5;    // where in the note the slide begins (0..1), SlideTo / SlideOut
        int    slideDistance = 3;      // frets, for slide in/out
        double slideInLength = 0.0;    // slide in: share of the note (0..1) the glide takes; 0 = the short standard one
        bool   slidePicked = false;    // SlideTo: its target note is picked again ("shift slide"); off = it rings on into it
        int    tuplet = 0;             // written as a tuplet: one of `tuplet` notes filling tupletSpan beats (0 = no tuplet)
        double tupletSpan = 0.0;       // beats the group fills (1 .. 4)
        double tupletFrom = 0.0;       // where its group starts (beats from the phrase start)

        bool   vibrato = false;
        double vibratoDepth = 0.5;     // width in half steps, lowest to highest pitch (1 = half step, 2 = whole step)
        double vibratoRateHz = 5.5;
        double vibratoDelay = 0.3;     // 0..1 of note length before vibrato starts
        int    vibratoShape = 0;       // 0 = up (above the note, a guitar without a bar), 1 = around it, 2 = down (below)
        double vibratoPerBeat = 0.0;   // waves per beat, in time with the tempo (2 = one a 8th); 0 = vibratoRateHz

        int    tremolo = 0;            // tremolo picking: picks per beat (4 = 16ths, 6 = 16th triplets, 8 = 32nds); 0 = off

        bool   letRing = false;        // ring until the next note on the same string

        int    group = -1;             // notes of the same chord share a group number
        double strumDelay = 0.0;       // a strummed chord's note is written with the chord but sounds this many beats later

        int    pick = 0;               // pick stroke shown in the sheet music: 0 = none, 1 = down, 2 = up
    };

    // A key from a bar on (for the sheet music). automatic = guessed from the notes of that part.
    struct KeyChange
    {
        int  bar = 0;                  // 0 = the first bar
        int  fifths = 0;               // sharps (> 0) or flats (< 0) in the key signature
        bool minor = false;
        bool automatic = true;
    };

    struct Phrase
    {
        std::vector<NoteEvent> notes;
        double lengthBeats = 16.0;     // loop length in quarter notes (4 bars of 4/4)
        int    nextGroup = 0;

        // Time signature: beatsPerBar / beatUnit (4/4, 3/4, 6/8, 7/8 ...). Positions stay in quarter notes.
        int    beatsPerBar = 4;
        int    beatUnit = 4;
        double barBeats() const { return beatsPerBar * 4.0 / beatUnit; }   // quarter notes per bar

        std::vector<KeyChange> keys;   // sorted by bar; none = the key is guessed for the whole phrase

        // The key in force at a bar (automatic when nothing is set).
        KeyChange keyAt (int bar) const;

        void add (const NoteEvent& n);

        // Adds a chord shape. strumMs spreads the notes in time; down = low string first.
        void addChord (const Voicing& v, double start, double length, int velocity,
                       bool down, double strumMs, double bpm, Technique technique = Technique::Normal);

        void removeAt (double beat, int string);
        void clear();
        void sort();

        // The last beat used by any note.
        double endBeat() const;
    };

    // Sounding pitch for a note, including harmonics. Bends/slides are added on top as pitch bend.
    int soundingNote (const NoteEvent& n, const Instrument& inst);

    // A "slide to" note whose target is its own note: the next note on the same string starts where it ends, on the
    // target fret ("10/12" written as a 10 and a 12). Tab and sheet music then show the target once.
    bool slideTargetFollows (const Phrase& p, const NoteEvent& n);

    // A tuplet of n notes in spanBeats is written with the note value that normally fills the span m times (m = the
    // span times 1, 2, 4 ... and at most n; at least the span): 7 in 1 beat = 7:4 16ths, 7 in 2 = 7:4 8ths, 5 in 3 = 5:3
    // quarters, 2 in 3 = 2:3. n == m is no tuplet at all.
    int tupletNormal (int n, double spanBeats);

    // ---- Plain-text save format (stored in the plugin state) ----
    std::string phraseToText (const Phrase& p);
    Phrase phraseFromText (const std::string& text);
}
