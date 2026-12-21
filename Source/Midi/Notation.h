#pragma once

#include "Midi/Phrase.h"

#include <string>
#include <vector>

// Standard music notation for a phrase. The sheet music exports (PDF and MusicXML) are drawn from it.
// Guitar music is written in the treble clef one octave above the sound (the small 8 under the clef), in the phrase's
// time signature (4/4, 3/4, 6/8, 7/8 ...).
// It follows the usual engraving rules (Gould, "Behind Bars"; the Hal Leonard guitar notation legend):
//  - rhythm: notes and rests show the beats and the middle of the bar, longer notes become tied pieces; triplets per
//    beat (8ths, 16ths) or per half bar (quarters); a held bass under a melody becomes a second voice (stems down);
//  - pitch: a key signature from the notes; each note spelled for the key and the notes around it (G# leads up to A,
//    Ab falls to G); signs last until the bar line, reminder signs in brackets; 8va over very high passages;
//  - beams by the beat (four 8ths per half bar), stems by the notes' place on the staff;
//  - guitar marks: slurs with H / P, T for taps, slides, bends (a grace note at the fretted pitch slurred to the bent
//    pitch), vibrato, palm mute, let ring, harmonics (diamond heads), dead notes (x heads).
namespace gl::notation
{
    // Ticks per quarter note. 48 fits 64ths, 32nds and triplets; notate() makes it a multiple of 48 that also fits the
    // tuplets written in the phrase (7 in 2 beats, 5 in 3 ...). It stays as set until the next notate() (the exports
    // read it right after), and is in Score::beatTicks.
    inline thread_local int kBeat = 48;
    constexpr int kNoSign = 99;         // Note::accidental when no sign is shown

    // A written pitch: letter (0 = C .. 6 = B), flat / sharp (-1, 0, 1) and octave, as written (an octave above the sound).
    struct Spelling
    {
        int step = 0, alter = 0, octave = 4;

        // Lines and spaces up from the bottom line of the treble staff: E4 = 0, F4 = 1, middle line B4 = 4, top line F5 = 8.
        int position() const { return octave * 7 + step - (4 * 7 + 2); }
    };

    enum class Head { Normal, Cross, Diamond };

    // A place in the score: bar, voice, event in that voice, note in that event (-1 = the whole event).
    struct Ref
    {
        int bar = -1, voice = 0, event = 0, note = -1;
        bool valid() const { return bar >= 0; }
    };

    struct Note
    {
        int midi = 0;                   // the pitch it sounds (a bent note: the pitch it is bent to)
        Spelling pitch;                 // as written, after any 8va
        int accidental = kNoSign;       // the sign shown: -1 flat, 0 natural, 1 sharp
        bool cautionary = false;        // a reminder sign, shown in brackets
        Head head = Head::Normal;

        int string = 0, fret = 0;       // tab (string 0 = the highest)
        bool tieStart = false, tieStop = false;
        int id = -1;                    // the same for all tied pieces of one written note

        const NoteEvent* source = nullptr;  // the phrase note it comes from (techniques)
        bool firstPiece = true;         // the first of its tied pieces: tab number and marks go here
        double bend = 0.0;              // semitones bent up (tab arrow); 0 = no bend
        bool preBend = false;           // bent before it is picked
        bool releaseLater = false;      // the bend comes down within this note (too short to show a release note)
        bool release = false;           // this note is the release of the bend before it: the tab shows (fret)
        int slideIn = 0, slideOut = 0;  // -1 = from below / down, 1 = from above / up
    };

    struct Event
    {
        enum Beam { None, Begin, Continue, End, HookForward, HookBack };

        int start = 0, ticks = 0;       // ticks from the bar start, and how long it lasts
        int value = 4;                  // 1 = whole, 2 = half, 4 = quarter, 8, 16, 32, 64
        int dots = 0;
        int tuplet = 0;                 // 0, or N of a tuplet: N notes in the time of tupletNormal (3:2, 6:4, 7:4, 5:3 ...)
        int tupletNormal = 0;
        bool tupletStart = false, tupletStop = false;
        // Tuplets inside that one, outer to inner (a 5 in one note of a triplet): each its own bracket inside the one
        // above. The written value is the real length times all their n / m.
        struct InnerTuplet { int n = 0, normal = 0; bool start = false, stop = false; };
        std::vector<InnerTuplet> innerTuplets;
        bool rest = false;
        bool hidden = false;            // a filler rest of the second voice: not drawn
        bool stemUp = true;
        bool octaveShift = false;       // under an 8va line (written an octave lower)
        std::vector<Note> notes;        // low to high
        std::vector<Note> graces;       // bends: the fretted pitch as a grace note before the main note
        Beam beam[4] = { None, None, None, None };  // the 8th, 16th, 32nd and 64th beams
    };

    struct Voice
    {
        std::vector<Event> events;
    };

    struct ChordSymbol
    {
        int tick = 0;                   // from the bar start
        std::string name;               // spelled like the notes ("Ab", not "G#", when the notes say Ab)
    };

    struct Bar
    {
        std::vector<Voice> voices;      // 1 or 2; with 2, the first has its stems up and the second down
        std::vector<ChordSymbol> chords;
        int fifths = 0;                 // key signature in this bar: sharps (> 0) or flats (< 0)
        bool minor = false;
        bool keyChange = false;         // a new key starts here (not the first bar)
        int beatsPerBar = 4, beatUnit = 4;   // this bar's time signature
        int ticks = 4 * kBeat;          // its length
        bool meterChange = false;       // a new time signature (or grouping) starts here (not the first bar)
        std::vector<int> beatGroups;    // its groups when set by hand (7/8 = 3 2 2), else empty
        bool pickup = false;            // bar 0 is a pickup: only the end of a bar (ticks = its length), numbered 0
    };

    // A mark over one or more notes.
    struct Span
    {
        enum Kind
        {
            Slur,           // a legato run (hammer-ons, pull-offs, taps, slides, bend releases)
            Legato,         // one hammer-on or pull-off in it: label "H" / "P" (tab arcs)
            SlideLine,      // a legato slide: a straight line between the two notes
            Vibrato,        // a wavy line over the note
            PalmMute,       // "P.M. - - -"
            LetRing,        // "let ring - - -"
            Harmonic,       // "N.H."
            PinchHarmonic,  // "P.H."
            Letter,         // "T" for a tap; "H" / "P" for a hammer-on / pull-off with no note before it to slur from
            Octave          // "8va - - -": the notes are written an octave lower
        };

        Kind kind = Slur;
        Ref from, to;                   // notes (Slur, Legato, SlideLine) or events (the others)
        std::string label;
    };

    struct Score
    {
        int fifths = 0;                 // key signature of the first bar: number of sharps (> 0) or flats (< 0)
        bool minor = false;
        int beatsPerBar = 4, beatUnit = 4;
        int barTicks = 4 * kBeat;
        int beatTicks = kBeat;          // kBeat for this score
        std::vector<Bar> bars;
        std::vector<Span> spans;

        const Event& event (const Ref& r) const { return bars[(size_t) r.bar].voices[(size_t) r.voice].events[(size_t) r.event]; }
        const Note& note (const Ref& r) const { return event (r).notes[(size_t) r.note]; }

        // The event after this one in the same voice (it may be in the next bar), or an invalid Ref.
        Ref nextEvent (const Ref& r) const;
    };

    Score notate (const Phrase& phrase, const Instrument& inst);

    // Bend size as guitarists write it: 1 = "1/2", 2 = "full", 3 = "1 1/2", 0.5 = "1/4".
    std::string bendLabel (double semitones);
}
