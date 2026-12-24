#pragma once

#include "Midi/Phrase.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace gl
{
    struct MidiSettings
    {
        // MIDI channel of the HIGHEST string (1..16). Lower strings use the next channels.
        // With MPE (lower zone) channel 1 is the "master" channel, so strings start on channel 2.
        int  firstChannel = 2;

        // Sends the MPE setup message on channel 1 when playback starts.
        bool sendMpeConfig = true;

        // Pitch bend range in semitones. MUST match the setting in your synth / sampler.
        int  bendRange = 12;

        // How often pitch bend is updated during bends, slides and vibrato (in beats). 1/64 = smooth.
        double bendStepBeats = 1.0 / 64.0;

        // Legato (hammer-on, pull-off, tap, slide target): new note starts a little before the old one ends,
        // so mono/legato patches glide instead of re-picking.
        bool   legatoOverlap = true;
        double legatoOverlapBeats = 0.03;

        double legatoVelocityScale = 0.65; // hammer-ons and pull-offs are softer than picked notes
        double accentVelocityScale = 1.5;  // an accented note (NoteEvent::accent), 127 at most
        double palmMuteLengthScale = 0.5;
        double palmMuteVelocityScale = 0.85;
        double deadNoteLengthBeats = 1.0 / 16.0;
        double deadNoteVelocityScale = 0.45;

        // Optional keyswitch note per technique (-1 = off). Many guitar libraries change sound this way.
        int keyswitch[(int) Technique::NumTechniques] = { -1, -1, -1, -1, -1, -1, -1, -1 };

        // Channel for keyswitches: 0 = same channel as the note, 1..16 = fixed channel.
        int keyswitchChannel = 0;

        // Optional CC sent while a palm-muted note plays (127 on, 0 off). -1 = off.
        int palmMuteCC = -1;

        int channelForString (int string) const { return std::min (16, firstChannel + string); }
    };

    struct MidiEvent
    {
        double  beat = 0.0;
        int     order = 0;     // same beat: lower order goes first (note-off before bend before note-on)
        uint8_t data[3] = { 0, 0, 0 };
        int     size = 3;
        float   slide = 0.0f;  // a pitch bend: how many semitones of it are a slide along the string (the fretboard shows it)
    };

    // Messages to send once before playback (MPE zone setup + pitch bend range for every string channel).
    std::vector<MidiEvent> setupMessages (const MidiSettings& settings, int numStrings);

    // Renders a phrase into sorted MIDI events. bpm is needed for strums and vibrato speed.
    std::vector<MidiEvent> renderPhrase (const Phrase& phrase, const Instrument& inst,
                                         const MidiSettings& settings, double bpm);

    // Pitch bend value (0..16383) for a number of semitones.
    int pitchBendValue (double semitones, int bendRange);

    // Where a note's slide glides (0..1 of the note): its start and end. Slide in: from 0; none: { 0, 0 }.
    std::pair<double, double> slideSpan (const NoteEvent& n, double lengthBeats);
    // The note's bends and slides at pos (0..1), in semitones; no vibrato (the curve strip draws this).
    double bendSlideAt (const NoteEvent& n, double pos, double lengthBeats);
    // The vibrato's width at pos (0..1): its drawn curve, else the Width setting faded in after the delay. Each wave
    // touches it (Up: the note + width, Down: the note - width, Around: half of it each way). 0 without vibrato.
    double vibratoWidthAt (const NoteEvent& n, double pos);
    // The vibrato at pos (0..1), in semitones, on top of the bends. secondsPerBeat: the tempo (for a speed in Hz).
    double vibratoAt (const NoteEvent& n, double pos, double secondsPerBeat);
}
