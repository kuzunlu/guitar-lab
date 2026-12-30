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
        PalmMute,        // old phrases only: loads as Normal + NoteEvent::palmMute (the number also keeps its keyswitch)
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
        int    shape = 0;       // the curve from the point before to this one (curveAt): 0 = smooth, like a finger
    };

    // Curve shapes for bends and slides, t = 0..1 of the move -> 0..1 of the way:
    // 0 = smooth (slow start and end), 1 = straight, 2 = slow start (late), 3 = fast start (early).
    double curveAt (int shape, double t);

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

    // A tuplet group: n even places in `span` beats, from `from` (beats from the phrase start).
    struct TupletGroup
    {
        int    n = 0;
        double span = 0.0, from = 0.0;
    };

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
        double slideEnd      = 0.0;    // where the glide ends (0..1), SlideTo / SlideOut; 0 = the usual (see slideSpan)
        int    slideShape    = 1;      // the glide's curve (curveAt), straight by default
        int    tuplet = 0;             // written as a tuplet: one of `tuplet` notes filling tupletSpan beats (0 = no tuplet)
        double tupletSpan = 0.0;       // beats the group fills (1 .. 4)
        double tupletFrom = 0.0;       // where its group starts (beats from the phrase start)
        // Tuplets inside that one, outer to inner (a 5 in one note of a triplet). Each lies on places of the group above
        // it (or their halves, quarters ...). Empty without a tuplet. Plain splits (2 in a triplet's note) are no group.
        std::vector<TupletGroup> innerTuplets;

        bool   vibrato = false;
        double vibratoDepth = 0.5;     // width in half steps, lowest to highest pitch (1 = half step, 2 = whole step)
        double vibratoRateHz = 5.5;
        double vibratoDelay = 0.3;     // 0..1 of note length before vibrato starts
        int    vibratoShape = 0;       // 0 = up (above the note, a guitar without a bar), 1 = around it, 2 = down (below)
        double vibratoPerBeat = 0.0;   // waves per beat, in time with the tempo (2 = one a 8th); 0 = vibratoRateHz
        int    vibratoWave = 0;        // 0 = smooth (sine), 1 = triangle, 2 = square (quick jumps, like a trill)
        int    vibratoCycles = 0;      // whole waves over the note; 0 = by the speed (Hz or in time)
        // The width over the note, drawn in the curve strip (position 0..1, semitones = the width there, shape = the move
        // into it): every wave touches it. Empty = vibratoDepth after a short delay (vibratoDelay), as before.
        std::vector<BendPoint> vibratoCurve;

        int    tremolo = 0;            // tremolo picking: picks per beat (4 = 16ths, 6 = 16th triplets, 8 = 32nds); 0 = off

        bool   letRing = false;        // ring until the next note on the same string
        bool   palmMute = false;       // short and a bit softer; goes with any technique (a palm-muted hammer-on)

        bool   accent = false;         // played harder than the notes around it (">" in the tab): MidiSettings::accentVelocityScale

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

    // A time signature from a bar on, until the next change (bar 0 = Phrase::beatsPerBar / beatUnit).
    struct MeterChange
    {
        int bar = 0;
        int beatsPerBar = 4;
        int beatUnit = 4;                 // 2, 4, 8 or 16
        std::vector<int> groups;          // how the bar is grouped, in beat units (7/8: 3 2 2); empty = the usual
        double barBeats() const { return beatsPerBar * 4.0 / beatUnit; }   // quarter notes per bar
        // The groups in force: as set, or the usual (x/8, x/16: threes when it divides by 3, else twos ending with a
        // three, 7/8 = 2 2 3; x/4, x/2: every beat).
        std::vector<int> beatGroups() const;
        bool sameAs (const MeterChange& o) const { return beatsPerBar == o.beatsPerBar && beatUnit == o.beatUnit && groups == o.groups; }
        std::string name() const;         // "7/8", "7/8 (3+2+2)"
    };

    constexpr int kMaxPhraseBars = 2048;   // the longest phrase (about 68 minutes of 4/4 at 120 BPM, 27 at 300)

    struct Phrase
    {
        std::vector<NoteEvent> notes;
        double lengthBeats = 16.0;     // loop length in quarter notes (4 bars of 4/4)
        int    nextGroup = 0;

        // Time signature of the first bar: beatsPerBar / beatUnit (4/4, 3/4, 6/8, 7/8 ...); later parts can have their
        // own (meters). Positions stay in quarter notes, so bars can have different lengths: use these, never a fixed bar.
        int    beatsPerBar = 4;
        int    beatUnit = 4;
        std::vector<int> beatGroups;       // bar 1's grouping (see MeterChange::groups)
        std::vector<MeterChange> meters;   // changes from a later bar on (bar >= 1), sorted by bar
        // A pickup (upbeat): bar index 0 is only its last pickupBeats quarter notes (0 = no pickup, a full bar). It is
        // numbered 0 where bars are shown; the first full bar is "bar 1" (barNumber).
        double pickupBeats = 0.0;
        MeterChange meterAt (int bar) const;                    // the time signature of a bar
        double barBeats (int bar) const;                        // quarter notes in that bar (a pickup: pickupBeats)
        int    barNumber (int bar) const { return pickupBeats > 0.0 ? bar : bar + 1; }   // as shown: a pickup is bar 0
        // A pickup of this many quarter notes (0 = none). Every note moves along by how much bar 0 got shorter or longer,
        // so the music stays in its bars; false (and nothing changes) when notes would have to start before 0.
        bool   setPickup (double beats);
        double barStart (int bar) const;                        // where a bar starts, in beats
        int    barAt (double beat) const;                       // the bar a beat is in
        int    barCount() const;                                // bars in the phrase (lengthBeats, rounded up)
        // A new time signature from a bar on, until the next change. The notes of that part keep their place in time
        // (it gets more bars when they no longer fit); the parts after it move along, so they keep their bars.
        void   setMeterFrom (int bar, int beatsPerBar, int beatUnit, std::vector<int> groups = {});

        // Tempos from a bar on, until the next change (bar >= 1, sorted). Bar 1's tempo is the Tempo setting, not stored here.
        struct TempoChange { int bar = 1; double bpm = 120.0; };
        std::vector<TempoChange> tempos;
        double bpmAt (int bar, double firstBpm) const;            // the tempo of a bar (firstBpm before the first change)
        // A tempo from a bar on (bar 0: only tidies up; the caller sets the Tempo setting to bpm). A change to the tempo
        // already in force is no change.
        void   setTempoFrom (int bar, double bpm, double firstBpm);

        std::vector<KeyChange> keys;   // sorted by bar; none = the key is guessed for the whole phrase

        // Bars taken from the Polyrhythm tab (polyBarsUnderPhrase): what they were made from, and the phrase's own bars,
        // keys and tempos (a phraseToText without notes; empty = the bars are its own). Saved with the phrase, so Undo
        // and projects bring both back.
        struct RhythmBars
        {
            int source = -1;               // -1 = the rhythm, 0.. = that layer
            double start = 0.0;            // where the rhythm starts
            double length = 0.0;           // the phrase length it gave (another length now = changed by hand)
            std::string own;
            bool on() const { return ! own.empty(); }
        } rhythmBars;

        // Rhythms under the tab (the Rhythm switch): each plays from its flag to the next one's (RhythmTrack.h). One of them
        // is open in the Polyrhythm tab: that tab holds it, and its `rhythm` here is empty. Sorted by place.
        struct RhythmFlag { double at = 0.0; std::string name, rhythm; };   // rhythm = polyToText; name "" = its numbers ("3:2")
        std::vector<RhythmFlag> rhythms;
        int  openRhythm = 0;
        bool rhythmOn = false;

        // Named parts of the song (Intro, Verse ...): each from its place to the next one's. Sorted by place.
        struct Section { double at = 0.0; std::string name; };
        std::vector<Section> sections;
        int    sectionAt (double beat) const;                   // the section a beat is in, -1 = none
        double sectionEnd (int index) const;
        void   setSection (double at, const std::string& name); // a new one, or a new name for the one that starts there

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

    // Strums the chords of the given notes again (a chord = the notes on one spot; a note brings the rest of its chord,
    // its group). pick 0 / 1 / 2 = none / down / up: the chords get that pick sign; up strums from the high string,
    // none and down from the low one. pick -1 keeps each chord's direction. strumMs = the time across all its strings.
    void strumChords (Phrase& p, const std::vector<int>& indices, int pick, double strumMs, double firstBpm);

    // Sounding pitch for a note, including harmonics. Bends/slides are added on top as pitch bend.
    int soundingNote (const NoteEvent& n, const Instrument& inst);

    // A "slide to" note whose target is its own note: the next note on the same string starts where it ends, on the
    // target fret ("10/12" written as a 10 and a 12). Tab and sheet music then show the target once.
    bool slideTargetFollows (const Phrase& p, const NoteEvent& n);

    // A tuplet of n notes in spanBeats is written with the note value that normally fills the span m times (m = the
    // span times 1, 2, 4 ... and at most n; at least the span): 7 in 1 beat = 7:4 16ths, 7 in 2 = 7:4 8ths, 5 in 3 = 5:3
    // quarters, 2 in 3 = 2:3. n == m is no tuplet at all.
    // A span that is part of a unit (half a beat, a dotted beat = 1.5) is counted in its halves, quarters ... first:
    // 3 in 0.5 = 3:2 (16ths), 3 in 1.5 = plain 8ths.
    int tupletNormal (int n, double spanBeats);
    // How a tuplet is labelled (tab view, sheet music): "3", "7" for the usual ratio (7 in the time of 4); "5:3", "2:3" else.
    std::string tupletLabel (int n, int normal);

    // ---- Tuplets inside tuplets. A note's groups, outer to inner, are its "chain" (level 0 = tuplet / tupletSpan /
    // tupletFrom, then innerTuplets). Two notes share a group of a level when their chains are the same up to it.
    std::vector<TupletGroup> tupletChain (const NoteEvent& n);
    void setTupletChain (NoteEvent& n, const std::vector<TupletGroup>& chain);
    bool sameTupletGroup (const TupletGroup& a, const TupletGroup& b);
    // The groups go along with a note that moves `beats` later.
    void shiftTuplets (NoteEvent& n, double beats);
    // The normal (m of n:m) of a level of a chain. Level 0: tupletNormal of its span in beats of the time signature
    // (beatUnit). An inner level: of its span counted in the written places of the level above (3 in one note of a
    // triplet = 3:2; 5 in it = 5:4). writtenPlace: one place's written length (quarter notes; a triplet 8th = 0.5).
    int tupletNormalOf (const std::vector<TupletGroup>& chain, size_t level, int beatUnit, double* writtenPlace = nullptr);
    // How deep a note sits in tuplets (0 = no tuplet), and the innermost group's places (0 when none).
    int tupletDepth (const NoteEvent& n);
    double tupletPlaceOf (const NoteEvent& n);
    // The shortest a note may be: a 64th (1/16 beat), or in a tuplet its places halved down to a written 64th
    // (a triplet 64th), as the sheet music can write it.
    double shortestLengthOf (const NoteEvent& n, int beatUnit);
    // The notes of a level's group this note is in (indices, by time); empty when it has no group there.
    std::vector<int> tupletGroupAt (const Phrase& p, int note, int level);

    // ---- Plain-text save format (stored in the plugin state) ----
    std::string phraseToText (const Phrase& p);
    Phrase phraseFromText (const std::string& text);
}
