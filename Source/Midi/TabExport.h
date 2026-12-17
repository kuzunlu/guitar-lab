#pragma once

#include "Midi/Phrase.h"

#include <string>
#include <vector>

namespace gl
{
    // Short tab text for one note, as on screen: "h7", "<12>", "7b2r", "5/9", "7~", "x". Palm mute and let ring are not
    // in it: they are sections above the tab (markSections).
    std::string noteTabText (const NoteEvent& n, bool slideTargetFollows = false); // true: "10/", the 12 is its own note

    // Palm mute (or let ring) as sections over the tab, like a tab book ("P.M. - - -"), in beats: from the first marked
    // note to the end of the last, while the marked notes follow within a beat and no unmarked note starts in between.
    struct MarkSection { double start = 0.0, end = 0.0; };
    std::vector<MarkSection> markSections (const Phrase& p, bool palmMute);   // false = let ring

    struct TabExportInfo
    {
        std::string title = "Guitar Lab phrase";
        double bpm = 120.0;
        bool   flats = false;
        bool   chordNames = true;   // chord names above the tab (from the chord timeline)
        int    barsPerLine = 4;
    };

    // Plain text tab (e|--3--5--|), with a short legend of the symbols.
    std::string phraseToTextTab (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info);

    // A printable PDF (A4 pages): title, tempo, tuning, then tab lines with bar lines, bar numbers and symbols.
    // Returns the file's bytes.
    std::string phraseToPdf (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info);

    // Sheet music as a printable PDF (A4): standard notation (treble clef, written an octave above the sound, key
    // signature, rhythm by the beat, two voices when a bass rings under a melody), with the tab under it (withTab) or
    // alone. Guitar marks: slurs with H / P, slides, bends, vibrato, palm mute, let ring, harmonics. See Midi/Notation.h.
    std::string phraseToSheetMusicPdf (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info, bool withTab);

    // MusicXML 3.1 with a notation staff and a tab staff (string + fret for every note, bends, harmonics, hammer-ons /
    // pull-offs). Opens in MuseScore, Guitar Pro, Sibelius, Finale.
    std::string phraseToMusicXml (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info);

    // Guitar Pro 3 (.gp3): opens in Guitar Pro 3-8, TuxGuitar, MuseScore and Songsterr. Strings + frets, chords, rhythm,
    // bends, hammer-ons / pull-offs, slides, vibrato, natural harmonics, dead notes, let ring (no palm mute in GP3).
    // Up to 7 strings. Returns the file's bytes.
    std::string phraseToGuitarPro3 (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info);
}
