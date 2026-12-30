// Plain tests for the music logic. No test framework: run the exe, it prints failures and returns 1.

#include "Midi/MidiRenderer.h"
#include "Midi/Notation.h"
#include "Midi/PhraseRecorder.h"
#include "Midi/Polyrhythm.h"
#include "Midi/PolyPart.h"
#include "Midi/RhythmTrack.h"
#include "Midi/RhythmTree.h"
#include "Midi/SongTab.h"
#include "Midi/TabExport.h"
#include "Midi/ChordTimeline.h"
#include "Theory/ChordFinder.h"
#include "Theory/ChordSuggest.h"
#include "Theory/Tonnetz.h"
#include "Theory/Reharm.h"
#include "Theory/Trainer.h"
#include "Theory/Voicing.h"
#include "Tracking/GuitarTracker.h"
#include "Tracking/NoteLearner.h"
#include "Tracking/PickClock.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <string>
#include <tuple>

namespace
{
    int failures = 0;

    void check (bool ok, const std::string& what)
    {
        if (! ok)
        {
            ++failures;
            std::printf ("FAIL: %s\n", what.c_str());
        }
    }

    template <typename A, typename B>
    void checkEq (const A& a, const B& b, const std::string& what)
    {
        check (a == b, what);
    }

    // Every voice of every staff in each measure lasts exactly one bar (4 * kBeat divisions in 4/4); grace notes take no time.
    bool musicXmlBarsAreFull (const std::string& xml, int measuresExpected, int barTicks = 4 * gl::notation::kBeat)
    {
        int measures = 0;
        bool ok = true;
        size_t pos = 0;
        while ((pos = xml.find ("<measure number=", pos)) != std::string::npos)
        {
            const auto end = xml.find ("</measure>", pos);
            const auto body = xml.substr (pos, end - pos);
            std::map<std::string, int> totals;
            size_t q = 0;
            while ((q = body.find ("<note", q)) != std::string::npos)
            {
                if (body.compare (q, 6, "<note>") != 0 && body.compare (q, 6, "<note ") != 0) { q += 5; continue; }
                const auto noteEnd = body.find ("</note>", q);
                const auto n = body.substr (q, noteEnd - q);
                q = noteEnd;
                if (n.find ("<grace") != std::string::npos || n.find ("<chord/>") != std::string::npos) continue;
                auto value = [&] (const char* tag)
                {
                    const auto a = n.find (std::string ("<") + tag + ">") + std::strlen (tag) + 2;
                    return n.substr (a, n.find (std::string ("</") + tag + ">") - a);
                };
                totals[value ("staff") + "/" + value ("voice")] += std::stoi (value ("duration"));
            }
            for (const auto& [voice, total] : totals) ok = ok && total == barTicks;
            ok = ok && ! totals.empty();
            ++measures;
            pos = end;
        }
        return ok && measures == measuresExpected;
    }
}

using namespace gl;

static void testNotes()
{
    checkEq (parsePitchClass ("C").value_or (-1), 0, "C = 0");
    checkEq (parsePitchClass ("Bb").value_or (-1), 10, "Bb = 10");
    checkEq (parsePitchClass ("F#").value_or (-1), 6, "F# = 6");
    checkEq (parseMidiNote ("E2").value_or (-1), 40, "E2 = 40");
    checkEq (parseMidiNote ("C4").value_or (-1), 60, "C4 = 60");
    checkEq (parseMidiNote ("Cb4").value_or (-1), 59, "Cb4 = 59");
    checkEq (midiNoteName (64), std::string ("E4"), "64 = E4");
    check (! parsePitchClass ("H").has_value(), "H is not a note");
}

static void testInstrument()
{
    Instrument g;
    checkEq (g.numStrings(), 6, "default 6 strings");
    checkEq (g.noteAt ({ 5, 0 }), 40, "low E open = E2");
    checkEq (g.noteAt ({ 0, 24 }), 88, "high E 24th fret = E6");
    checkEq (g.tuningLabel(), std::string ("E A D G B E"), "standard label");

    g.setNumStrings (8);
    checkEq (g.numStrings(), 8, "8 strings");
    checkEq (g.noteAt ({ 7, 0 }), 30, "8-string low F#1");

    g.setNumStrings (7);
    checkEq (g.noteAt ({ 6, 0 }), 35, "7-string low B1");

    checkEq ((int) g.positionsOf (64).size(), 6, "E4 appears on 6 strings of a 7-string (24 frets)");

    g.setNumStrings (9);
    checkEq (g.numStrings(), 9, "9 strings");
    checkEq (g.noteAt ({ 8, 0 }), 25, "9-string low C#1");

    // Transposing keeps the tuning's shape and stops at MIDI's ends (lowest string 0, highest fret 24 = 127).
    g.setNumStrings (6);
    g.transposeAll (-100);
    checkEq (g.noteAt ({ 5, 0 }), 0, "transposed down to MIDI note 0");
    checkEq (g.noteAt ({ 0, 0 }), 24, "the top string keeps its distance (E A D G B E shape)");
    g.transposeAll (200);
    checkEq (g.noteAt ({ 0, 24 }), 127, "transposed up until fret 24 of the top string is 127");
    checkEq (g.noteAt ({ 5, 0 }), 79, "the low string keeps its distance");
}

static void testChordNames()
{
    auto best = [] (std::vector<int> notes) { auto m = nameChord (notes); return m.empty() ? std::string ("-") : m[0].name; };
    auto offers = [] (std::vector<int> notes, const std::string& name)
    {
        for (const auto& m : nameChord (notes)) if (m.name == name) return true;
        return false;
    };
    auto meaningHas = [] (std::vector<int> notes, const std::string& text)
    {
        auto m = nameChord (notes);
        return ! m.empty() && m[0].meaning.find (text) != std::string::npos;
    };
    // MIDI: C3 = 48. Lowest note = bass.
    struct Case { std::vector<int> notes; const char* name; };
    const std::vector<Case> cases {
        // Triads and their inversions
        { { 48, 52, 55 }, "C" },          { { 52, 55, 60 }, "C/E" },        { { 55, 60, 64 }, "C/G" },
        { { 48, 51, 55 }, "Cm" },         { { 48, 51, 54 }, "Cdim" },       { { 48, 52, 56 }, "Caug" },
        { { 48, 53, 55 }, "Csus4" },      { { 48, 50, 55 }, "Csus2" },      { { 48, 51, 56 }, "Ab/C" },
        { { 43, 47, 52 }, "Em/G" },       { { 48, 52, 55, 60, 64 }, "C" },  { { 45, 52, 57, 60, 64 }, "Am" },
        // Sevenths
        { { 48, 52, 55, 58 }, "C7" },     { { 48, 52, 55, 59 }, "Cmaj7" },  { { 48, 51, 55, 58 }, "Cm7" },
        { { 48, 51, 54, 58 }, "Cm7b5" },  { { 48, 51, 54, 57 }, "Cdim7" },  { { 48, 51, 55, 59 }, "Cm(maj7)" },
        { { 48, 52, 56, 58 }, "C7#5" },   { { 48, 52, 56, 59 }, "Cmaj7#5" },{ { 48, 53, 55, 58 }, "C7sus4" },
        { { 43, 47, 53 }, "G7" },         { { 43, 47, 50, 53 }, "G7" },     { { 47, 50, 53, 57 }, "Bm7b5" },
        { { 43, 45, 48, 52 }, "Am7/G" },  { { 45, 48, 52, 55 }, "Am7" },    { { 48, 53, 58 }, "C7sus4" },
        // Sixths, add chords, extensions
        { { 48, 52, 55, 57 }, "C6" },     { { 48, 51, 55, 57 }, "Cm6" },    { { 48, 52, 55, 57, 62 }, "C6/9" },
        { { 48, 52, 55, 62 }, "Cadd9" },  { { 48, 51, 55, 62 }, "Cmadd9" }, { { 48, 50, 52, 55 }, "Cadd9" },
        { { 48, 52, 55, 58, 62 }, "C9" }, { { 48, 52, 55, 59, 62 }, "Cmaj9" }, { { 48, 51, 55, 58, 62 }, "Cm9" },
        { { 48, 51, 58, 62, 65 }, "Cm11" }, { { 40, 45, 50, 55, 59 }, "Em11" }, // "So What" voicing
        { { 48, 52, 58, 62, 69 }, "C13" }, { { 48, 52, 59, 62, 69 }, "Cmaj13" },
        // Altered
        { { 48, 52, 58, 61 }, "C7b9" },   { { 48, 52, 55, 58, 63 }, "C7#9" }, { { 40, 47, 52, 56, 62, 67 }, "E7#9" },
        { { 48, 52, 59, 66 }, "Cmaj7(#11)" }, { { 48, 52, 58, 62, 66, 69 }, "C13#11" },
        { { 48, 52, 58, 61, 63, 68 }, "C7(b9,#9,b13)" }, { { 48, 52, 54, 58 }, "C7b5" },
        // Over a bass note, power chords, two notes
        { { 43, 53, 57, 60 }, "G9sus4" }, { { 48, 50, 54, 57 }, "D7/C" },
        { { 45, 52 }, "A5" },             { { 48, 55, 60 }, "C5" },         { { 43, 48 }, "C5/G" },
        { { 48, 52 }, "C + E" },
    };
    for (const auto& c : cases)
        check (best (c.notes) == c.name, std::string ("chord name: ") + c.name + " (got " + best (c.notes) + ")");

    check (offers ({ 43, 53, 57, 60 }, "F/G"), "chord name: G F A C is also offered as F/G");
    check (offers ({ 48, 50, 54, 57 }, "D/C"), "chord name: C D F# A is also offered as D/C");
    check (offers ({ 52, 55, 58, 62 }, "C9") || best ({ 52, 55, 58, 62 }) == "Em7b5", "chord name: rootless C9 reads as Em7b5 first");
    check (meaningHas ({ 48, 51, 54, 57 }, "Bbb = diminished 7th"), "chord name: Cdim7 spells its 7th as Bbb");
    check (meaningHas ({ 48, 52, 55, 58, 63 }, "D# = sharp 9th"), "chord name: C7#9 spells the #9 as D#, not Eb");
    check (meaningHas ({ 52, 55, 60 }, "E in the bass"), "chord name: inversions say which note is in the bass");
    checkEq (best ({ 48, 60 }), std::string ("-"), "chord name: an octave is not a chord");
    check (nameChord ({ 48, 51, 54, 57 }).size() >= 4, "chord name: dim7 can be named from any of its notes");
    checkEq (nameChord ({ 49, 53, 56 }, true)[0].name, std::string ("Db"), "chord name: flats when asked (Db, not C#)");
    checkEq (nameChord ({ 49, 52, 56 })[0].name, std::string ("C#m"), "chord name: C#m (not Dbm)");

    // Every possible set of note names gets a name (no crash, never empty).
    int unnamed = 0;
    for (unsigned mask = 1; mask < 4096; ++mask)
    {
        std::vector<int> notes;
        for (int pc = 0; pc < 12; ++pc) if (mask & (1u << pc)) notes.push_back (48 + pc);
        const auto m = nameChord (notes);
        if (notes.size() >= 2 && (m.empty() || m[0].name.empty())) ++unnamed;
    }
    checkEq (unnamed, 0, "chord name: all 4095 note sets get a name");
}

static void testTabExport()
{
    Instrument g;
    Phrase p;
    p.lengthBeats = 8.0;
    auto note = [&] (int s, int f, double start, Technique t = Technique::Normal)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = 0.5; n.technique = t;
        p.notes.push_back (n);
        return &p.notes.back();
    };
    note (5, 0, 0.0);                                   // low E open
    note (3, 5, 1.0);
    note (3, 7, 1.5, Technique::HammerOn);
    auto* b = note (2, 7, 2.0);
    b->bend = makeBend (BendPreset::BendAndRelease, 2.0);
    note (0, 12, 4.0, Technique::NaturalHarmonic);
    p.sort();

    TabExportInfo info;
    info.title = "Test (riff)";
    const auto text = phraseToTextTab (p, g, info);
    check (text.find ("e|") != std::string::npos && text.find ("E|0") != std::string::npos, "text tab: string names, open low E at the start");
    check (text.find ("h7") != std::string::npos && text.find ("7b2r") != std::string::npos && text.find ("<12>") != std::string::npos,
           "text tab: hammer-on, bend + release and harmonic symbols");
    check (text.find ("Tuning (low to high): E2 A2 D3 G3 B3 E4") != std::string::npos, "text tab: tuning line");

    const auto pdf = phraseToPdf (p, g, info);
    check (pdf.rfind ("%PDF-1.4", 0) == 0 && pdf.find ("%%EOF") != std::string::npos && pdf.find ("xref") != std::string::npos,
           "pdf: header, cross-reference table and end marker");
    check (pdf.find ("(Test \\(riff\\)) Tj") != std::string::npos, "pdf: title written, brackets escaped");
    check (pdf.find ("(7b2r) Tj") != std::string::npos, "pdf: tab symbols written");
    {
        // The cross-reference offsets must point at the objects.
        const auto xref = pdf.find ("xref\n0 ");
        const auto firstEntry = pdf.find ("0000000000 65535 f \n", xref) + 20;
        const size_t obj1 = (size_t) std::stoul (pdf.substr (firstEntry, 10));
        check (pdf.compare (obj1, 8, "1 0 obj\n") == 0, "pdf: object offsets are right");
    }

    const auto xml = phraseToMusicXml (p, g, info);
    check (xml.find ("<sign>TAB</sign>") != std::string::npos && xml.find ("<staff-lines>6</staff-lines>") != std::string::npos,
           "musicxml: tab staff with 6 lines");
    check (xml.find ("<string>6</string><fret>0</fret>") != std::string::npos, "musicxml: low E open as string 6, fret 0");
    check (xml.find ("<hammer-on type=\"start\">H</hammer-on>") != std::string::npos
           && xml.find ("<hammer-on type=\"stop\"/>") != std::string::npos, "musicxml: hammer-on from fret 5 to 7");
    check (xml.find ("<bend-alter>2.0</bend-alter><release/>") != std::string::npos, "musicxml: bend with release");
    check (xml.find ("<harmonic><natural/></harmonic>") != std::string::npos, "musicxml: natural harmonic");
    check (xml.find ("<staves>2</staves>") != std::string::npos
           && xml.find ("<sign>G</sign><line>2</line><clef-octave-change>-1</clef-octave-change>") != std::string::npos,
           "musicxml: a notation staff (treble clef, an octave above the sound) over the tab staff");
    check (musicXmlBarsAreFull (xml, 2), "musicxml: 2 measures, every voice of both staves exactly 4 beats long");
}

static void testPalmMute()
{
    Instrument g;
    auto note = [] (int s, int f, double start, Technique t = Technique::Normal, bool pm = false)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = 0.5; n.technique = t; n.palmMute = pm;
        return n;
    };

    // Old phrases: technique 4 (the old "Palm mute") loads as a normal note with palm mute on.
    const auto old = phraseFromText ("L 4 0\nN 4 5 0 0.5 100 4 0 0 0.5 3 0 0.5 5.5 0.3 0 -1 0\n");
    check (old.notes.size() == 1 && old.notes[0].technique == Technique::Normal && old.notes[0].palmMute,
           "palm mute: old 'Palm mute' technique loads as Normal + palm mute");

    // A palm-muted hammer-on keeps both, through save and load.
    Phrase p;
    p.lengthBeats = 4.0;
    p.notes.push_back (note (4, 5, 0.0, Technique::Normal, true));
    p.notes.push_back (note (4, 7, 0.5, Technique::HammerOn, true));
    const auto back = phraseFromText (phraseToText (p));
    check (back.notes.size() == 2 && back.notes[1].technique == Technique::HammerOn && back.notes[1].palmMute && back.notes[0].palmMute,
           "palm mute: a palm-muted hammer-on is saved and loaded");

    // MIDI: the hammer-on is legato (starts before the first note ends) and palm-muted (half as long, softer).
    MidiSettings s;
    const auto ev = renderPhrase (p, g, s, 120.0);
    double firstOff = -1.0, hammerOn = -1.0, hammerOff = -1.0;
    int hammerVel = 0;
    for (const auto& e : ev)
    {
        const int st = e.data[0] & 0xF0;
        if (st == 0x80 && e.data[1] == 50) firstOff = e.beat;
        if (st == 0x90 && e.data[1] == 52) { hammerOn = e.beat; hammerVel = e.data[2]; }
        if (st == 0x80 && e.data[1] == 52) hammerOff = e.beat;
    }
    check (hammerOn >= 0.0 && firstOff > hammerOn, "palm mute: a palm-muted hammer-on still overlaps the note before (legato)");
    check (std::abs (hammerOff - 0.75) < 1e-6, "palm mute: a palm-muted hammer-on is half as long");
    check (hammerVel == (int) std::lround (100 * s.legatoVelocityScale * s.palmMuteVelocityScale),
           "palm mute: a palm-muted hammer-on is softer (legato and palm mute)");

    // Sections: chug, open chord, chug = two sections; chugs in a row = one.
    Phrase riff;
    riff.lengthBeats = 4.0;
    riff.notes.push_back (note (4, 5, 0.0, Technique::Normal, true));
    riff.notes.push_back (note (3, 7, 0.5));
    riff.notes.push_back (note (4, 5, 1.0, Technique::Normal, true));
    riff.notes.push_back (note (4, 5, 1.5, Technique::Normal, true));
    riff.sort();
    const auto secs = markSections (riff, true);
    check (secs.size() == 2 && std::abs (secs[0].end - 0.5) < 1e-9 && std::abs (secs[1].start - 1.0) < 1e-9 && std::abs (secs[1].end - 2.0) < 1e-9,
           "palm mute: an unmarked note between palm-muted ones ends the section");
    check (markSections (riff, false).empty(), "palm mute: no let ring sections without let ring notes");

    // Text tab: no "PM" on the notes, a "PM---" line above them.
    const auto text = phraseToTextTab (riff, g, TabExportInfo {});
    check (noteTabText (riff.notes[0]) == "5", "palm mute: not in the note's tab text");
    check (text.find ("\n  PM-") != std::string::npos && text.find ("PM5") == std::string::npos, "palm mute: text tab has a PM line");

    // Sheet music: two "P.M." spans, like the sections.
    const auto sc = notation::notate (riff, g);
    int pmSpans = 0;
    for (const auto& sp : sc.spans) pmSpans += sp.kind == notation::Span::PalmMute ? 1 : 0;
    check (pmSpans == 2, "palm mute: sheet music has a P.M. span per section");
}

static void testMeterChanges()
{
    Instrument g;
    auto note = [] (int s, int f, double start, double length = 0.5)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = length;
        return n;
    };

    // Bars of different lengths: 4/4, 4/4, then 7/8 to the end.
    Phrase p;
    p.lengthBeats = 16.0;
    p.setMeterFrom (2, 7, 8);
    check (p.meters.size() == 1 && std::abs (p.barStart (3) - 11.5) < 1e-9 && std::abs (p.lengthBeats - 15.0) < 1e-9 && p.barCount() == 4,
           "meters: 7/8 from bar 3 to the end (4 bars stay 4 bars)");
    check (p.barAt (11.4) == 2 && p.barAt (11.5) == 3 && p.barAt (3.99) == 0 && std::abs (p.barBeats (3) - 3.5) < 1e-9,
           "meters: the bar a beat is in, with bars of different lengths");

    // A part in the middle changes: the part after it keeps its bars.
    Phrase q;
    q.lengthBeats = 16.0;
    q.setMeterFrom (2, 3, 4);   // bars 3-4 in 3/4
    q.setMeterFrom (3, 4, 4);   // bar 4 back to 4/4
    q.notes.push_back (note (0, 5, q.barStart (3)));   // on bar 4's first beat
    q.setMeterFrom (1, 3, 4);   // bar 2 to 3/4 as well: it joins bar 3's part
    check (q.meters.size() == 2 && q.meters[0].bar == 1 && q.meters[1].bar == 3, "meters: the same time signature twice in a row is one part");
    check (std::abs (q.notes[0].start - q.barStart (3)) < 1e-9 && std::abs (q.barStart (3) - 10.0) < 1e-9 && std::abs (q.lengthBeats - 14.0) < 1e-9,
           "meters: a later part keeps its bars (its note stays on bar 4's first beat)");

    // A part that gets shorter keeps its notes in time and gets more bars when they no longer fit.
    Phrase r;
    r.lengthBeats = 8.0;
    r.notes.push_back (note (0, 3, 0.0));
    r.notes.push_back (note (0, 5, 7.0));
    r.setMeterFrom (0, 3, 4);
    check (r.beatsPerBar == 3 && r.meters.empty() && std::abs (r.notes[1].start - 7.0) < 1e-9 && r.barCount() == 3 && std::abs (r.lengthBeats - 9.0) < 1e-9,
           "meters: a shorter part keeps its notes in time and gets a bar more");

    // Saved and loaded.
    const auto back = phraseFromText (phraseToText (q));
    check (back.meters.size() == 2 && back.meters[0].beatsPerBar == 3 && back.meters[1].bar == 3 && back.meters[1].beatsPerBar == 4,
           "meters: time signature changes are saved and loaded");

    // Sheet music and exports: 4/4 then 7/8; every voice fills its bar.
    Phrase m;
    m.lengthBeats = 8.0;
    m.setMeterFrom (1, 7, 8);
    for (double t = 0.0; t < m.lengthBeats - 1e-9; t += 0.5) m.notes.push_back (note (1, 5, t));
    const auto score = notation::notate (m, g);
    bool full = score.bars.size() == 2;
    for (const auto& bar : score.bars)
        for (const auto& v : bar.voices)
        {
            int ticks = 0;
            for (const auto& e : v.events) ticks += e.ticks;
            full = full && ticks == bar.ticks;
        }
    check (full && score.bars[1].meterChange && score.bars[1].beatsPerBar == 7 && score.bars[1].ticks == 7 * notation::kBeat / 2
           && ! score.bars[0].meterChange, "meters: sheet music bars have their own time signature and are full");
    const auto xml = phraseToMusicXml (m, g, TabExportInfo {});
    check (xml.find ("<time><beats>7</beats><beat-type>8</beat-type></time>") != std::string::npos, "meters: MusicXML writes the new time signature");
    check (phraseToTextTab (m, g, TabExportInfo {}).find ("2 (7/8)") != std::string::npos, "meters: text tab marks where 7/8 starts");
    const auto timeline = chordTimeline (m, g);
    bool inside = true;
    for (const auto& c : timeline) inside = inside && m.barAt (c.start) == m.barAt (c.end - 1e-6);
    check (inside, "meters: chord names never span two bars");

    // Groupings: set by hand (3+2+2), the usual one is kept as "usual", saved and loaded, written to MusicXML.
    check (MeterChange { 0, 7, 8, {} }.beatGroups() == std::vector<int> { 2, 2, 3 } && MeterChange { 0, 9, 8, {} }.beatGroups() == std::vector<int> { 3, 3, 3 }
           && MeterChange { 0, 5, 4, {} }.beatGroups().size() == 5 && MeterChange { 0, 7, 16, {} }.beatGroups() == std::vector<int> { 2, 2, 3 },
           "groups: the usual groupings");
    Phrase gr;
    gr.lengthBeats = 7.0;
    gr.setMeterFrom (0, 7, 8, { 3, 2, 2 });
    check (gr.beatGroups == std::vector<int> { 3, 2, 2 } && gr.meterAt (0).name() == "7/8 (3+2+2)" && std::abs (gr.barBeats (0) - 3.5) < 1e-9,
           "groups: 7/8 as 3+2+2");
    gr.setMeterFrom (1, 7, 8, { 2, 2, 3 });   // the usual: a change from 3+2+2, kept as "usual"
    check (gr.meters.size() == 1 && gr.meters[0].groups.empty(), "groups: a grouping that is the usual one is stored as usual");
    gr.setMeterFrom (0, 7, 8, { 4, 4 });     // does not add up to 7: usual
    check (gr.beatGroups.empty(), "groups: groups that do not add up are ignored");
    gr.setMeterFrom (0, 7, 8, { 3, 2, 2 });
    gr.setMeterFrom (1, 7, 8, {});            // bar 2 back to the usual 2+2+3 (that change was dropped while bar 1 was usual)
    const auto grBack = phraseFromText (phraseToText (gr));
    check (grBack.beatGroups == std::vector<int> { 3, 2, 2 } && grBack.meters.size() == 1 && grBack.meters[0].groups.empty(),
           "groups: saved and loaded");
    for (double t = 0.0; t < gr.lengthBeats - 1e-9; t += 0.5) gr.notes.push_back (note (1, 5, t));
    const auto grScore = notation::notate (gr, g);
    check (! grScore.bars.empty() && grScore.bars[0].beatGroups == std::vector<int> { 3, 2, 2 } && grScore.bars[1].meterChange,
           "groups: the sheet music knows the grouping and where it changes");
    check (phraseToMusicXml (gr, g, TabExportInfo {}).find ("<beats>3+2+2</beats><beat-type>8</beat-type>") != std::string::npos,
           "groups: MusicXML writes 3+2+2 / 8");

    // x/16: 7/16 bars are 1.75 beats and the sheet music fills them.
    Phrase sx;
    sx.lengthBeats = 3.5;
    sx.setMeterFrom (0, 7, 16);
    for (double t = 0.0; t < sx.lengthBeats - 1e-9; t += 0.25) sx.notes.push_back (note (1, 5, t));
    const auto sxScore = notation::notate (sx, g);
    bool sxFull = sxScore.bars.size() == 2;
    for (const auto& bar : sxScore.bars)
        for (const auto& v : bar.voices)
        {
            int ticks = 0;
            for (const auto& e : v.events) ticks += e.ticks;
            sxFull = sxFull && ticks == bar.ticks && bar.ticks == 7 * notation::kBeat / 4;
        }
    check (sxFull && phraseFromText (phraseToText (sx)).beatUnit == 16, "meters: 7/16 bars are full and saved");

    // Pickup: a lead-in at the end of bar 1 becomes a pickup of 1 beat; the music after it keeps its bars.
    Phrase pu;
    pu.lengthBeats = 8.0;
    pu.notes.push_back (note (1, 3, 3.0));   // the lead-in (beat 4)
    pu.notes.push_back (note (1, 5, 4.0, 1.0));   // bar 2's first beat
    check (pu.setPickup (1.0) && std::abs (pu.notes[0].start) < 1e-9 && std::abs (pu.notes[1].start - 1.0) < 1e-9
           && std::abs (pu.lengthBeats - 5.0) < 1e-9 && pu.barCount() == 2, "pickup: the lead-in becomes a 1-beat pickup");
    check (pu.barAt (0.5) == 0 && pu.barAt (1.0) == 1 && std::abs (pu.barStart (1) - 1.0) < 1e-9 && std::abs (pu.barBeats (0) - 1.0) < 1e-9
           && std::abs (pu.barBeats (1) - 4.0) < 1e-9 && pu.barNumber (1) == 1, "pickup: bar math, and the first full bar is bar 1");
    const auto puBack = phraseFromText (phraseToText (pu));
    check (std::abs (puBack.pickupBeats - 1.0) < 1e-9, "pickup: saved and loaded");
    Phrase busy;
    busy.lengthBeats = 4.0;
    busy.notes.push_back (note (1, 3, 0.0));
    check (! busy.setPickup (1.0) && busy.pickupBeats == 0.0 && std::abs (busy.notes[0].start) < 1e-9,
           "pickup: refused when notes would start before 0");
    const auto puScore = notation::notate (pu, g);
    bool puFull = ! puScore.bars.empty() && puScore.bars[0].pickup && puScore.bars[0].ticks == notation::kBeat;
    for (const auto& v : puScore.bars[0].voices)
    {
        int ticks = 0;
        for (const auto& e : v.events) ticks += e.ticks;
        puFull = puFull && ticks == notation::kBeat && ! v.events.empty() && v.events.front().start == 0;
    }
    check (puFull, "pickup: the sheet music's first bar is the 1-beat pickup");
    check (phraseToMusicXml (pu, g, TabExportInfo {}).find ("<measure number=\"0\" implicit=\"yes\">") != std::string::npos,
           "pickup: MusicXML measure 0, not counted");
    check (phraseToTextTab (pu, g, TabExportInfo {}).find ("pickup") != std::string::npos, "pickup: the text tab marks it");

    // Tempo per section: a change from bar 3, the same as the one before is dropped, later parts keep it, saved and loaded.
    Phrase tm;
    tm.lengthBeats = 16.0;
    tm.setTempoFrom (2, 140.0, 100.0);
    tm.setTempoFrom (3, 140.0, 100.0);   // the same tempo again: no change
    check (tm.tempos.size() == 1 && tm.bpmAt (1, 100.0) == 100.0 && tm.bpmAt (2, 100.0) == 140.0 && tm.bpmAt (3, 100.0) == 140.0,
           "tempo: a change from a bar on, an equal one is no change");
    tm.setTempoFrom (0, 140.0, 140.0);   // bar 1 becomes 140 too: the change is no change any more
    check (tm.tempos.empty(), "tempo: a change equal to bar 1's tempo is dropped");
    tm.setTempoFrom (2, 90.0, 140.0);
    tm.setMeterFrom (1, 3, 4);           // bars 2+ in 3/4: bar 3 keeps its tempo change
    const auto tmBack = phraseFromText (phraseToText (tm));
    check (tmBack.tempos.size() == 1 && tmBack.tempos[0].bar == 2 && tmBack.tempos[0].bpm == 90.0, "tempo: saved and loaded");
    check (phraseToMusicXml (tm, g, TabExportInfo {}).find ("<sound tempo=\"90\"/>") != std::string::npos, "tempo: MusicXML writes the change");
}

static void testNotation()
{
    using namespace notation;
    Instrument g;
    auto note = [] (int s, int f, double start, double len, Technique t = Technique::Normal)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = len; n.technique = t;
        return n;
    };
    // "8 4. r16 8/3~" = 8th, dotted quarter, 16th rest, a triplet 8th tied on
    auto rhythm = [] (const Voice& v)
    {
        std::string r;
        for (const auto& e : v.events)
        {
            if (! r.empty()) r += " ";
            if (e.rest) r += "r";
            r += std::to_string (e.value) + std::string ((size_t) e.dots, '.');
            if (e.tuplet) r += "/" + std::to_string (e.tuplet);
            if (! e.rest && e.notes.front().tieStart) r += "~";
        }
        return r;
    };
    // "D#5*" = written D sharp 5 with its sign shown; "D5(*)" = a reminder sign
    auto names = [] (const Voice& v)
    {
        std::string r;
        for (const auto& e : v.events)
            for (const auto& n : e.notes)
            {
                if (! r.empty()) r += " ";
                r += std::string (1, "CDEFGAB"[n.pitch.step]) + (n.pitch.alter > 0 ? "#" : n.pitch.alter < 0 ? "b" : "") + std::to_string (n.pitch.octave);
                if (n.accidental != kNoSign) r += n.cautionary ? "(*)" : "*";
            }
        return r;
    };

    // Rhythm in 4/4: beats and the middle of the bar stay visible, the usual syncopations stay one note.
    {
        Phrase p;
        p.lengthBeats = 4;
        p.notes = { note (1, 1, 0, 0.5), note (1, 3, 0.5, 1), note (1, 5, 1.5, 0.5), note (1, 1, 2, 2.5) };
        const auto s = notate (p, g);
        checkEq (s.bars.size(), (size_t) 2, "notation: a note over the bar line adds a bar");
        checkEq (rhythm (s.bars[0].voices[0]), std::string ("8 4 8 2~"), "notation: 8th-quarter-8th, then a half tied over the bar line");
        checkEq (rhythm (s.bars[1].voices[0]), std::string ("8 r8 r4 r2"), "notation: rests by the beat");
        Phrase q;
        q.lengthBeats = 4;
        q.notes = { note (1, 1, 1, 3) };
        checkEq (rhythm (notate (q, g).bars[0].voices[0]), std::string ("r4 4~ 2"), "notation: beat 3 stays visible");
        Phrase r;
        r.lengthBeats = 4;
        r.notes = { note (2, 2, 0, 0.75), note (2, 4, 0.75, 0.25), note (2, 5, 1.25, 0.25), note (2, 7, 1.5, 0.5), note (2, 9, 3, 0.25) };
        const auto rs = notate (r, g);
        checkEq (rhythm (rs.bars[0].voices[0]), std::string ("8. 16 r16 16 8 r4 16 r16 r8"), "notation: 16ths, dotted 8th, rests by the 8th");
        const auto& ev = rs.bars[0].voices[0].events;
        check (ev[0].beam[0] == Event::Begin && ev[1].beam[0] == Event::End && ev[1].beam[1] == Event::HookBack,
               "notation: dotted 8th + 16th beamed, the 16th's short beam points back");
    }

    // Triplets; played timing is quantised to each beat's grid.
    {
        Phrase p;
        p.lengthBeats = 4;
        for (int i = 0; i < 3; ++i) p.notes.push_back (note (2, 2 + i, i / 3.0, 1 / 3.0));
        for (int i = 0; i < 3; ++i) p.notes.push_back (note (2, 5 + i, 2 + i * 2 / 3.0, 2 / 3.0));
        const auto s = notate (p, g);
        checkEq (rhythm (s.bars[0].voices[0]), std::string ("8/3 8/3 8/3 r4 4/3 4/3 4/3"), "notation: 8th-note triplets, quarter-note triplets");
        check (s.bars[0].voices[0].events[0].tupletStart && s.bars[0].voices[0].events[2].tupletStop, "notation: a triplet opens and closes");

        Phrase played;
        played.lengthBeats = 4;
        const double jitter[] = { 0.02, -0.03, 0.01, 0.04, -0.02, 0.03, -0.04, 0.0 };
        for (int i = 0; i < 8; ++i) played.notes.push_back (note (1, i, std::max (0.0, i * 0.5 + jitter[i]), 0.47));
        checkEq (rhythm (notate (played, g).bars[0].voices[0]), std::string ("8 8 8 8 8 8 8 8"), "notation: played timing reads as plain 8ths");
    }

    // Voices: a bass held under a melody is a second voice (stems down); a let-ring arpeggio stays one voice.
    {
        Phrase p;
        p.lengthBeats = 4;
        p.notes.push_back (note (5, 3, 0, 4));
        for (int i = 0; i < 8; ++i) p.notes.push_back (note (1, i % 2 ? 3 : 0, i * 0.5, 0.5));
        p.sort();
        const auto s = notate (p, g);
        check (s.bars[0].voices.size() == 2 && rhythm (s.bars[0].voices[1]) == "1" && rhythm (s.bars[0].voices[0]) == "8 8 8 8 8 8 8 8",
               "notation: held bass in a second voice, the melody in the first");
        check (s.bars[0].voices[0].events[0].stemUp && ! s.bars[0].voices[1].events[0].stemUp, "notation: first voice stems up, second down");
        check (s.bars[0].voices[0].events[0].beam[0] == Event::Begin && s.bars[0].voices[0].events[3].beam[0] == Event::End,
               "notation: four plain 8ths beamed per half bar");

        Phrase a;
        a.lengthBeats = 4;
        const int strings[] = { 4, 3, 2, 1 }, frets[] = { 3, 2, 0, 1 };
        for (int i = 0; i < 4; ++i)
        {
            auto n = note (strings[i], frets[i], i * 0.5, 2.0 - i * 0.5);
            n.letRing = true;
            a.notes.push_back (n);
        }
        const auto sa = notate (a, g);
        bool letRing = false;
        for (const auto& sp : sa.spans) letRing = letRing || sp.kind == Span::LetRing;
        check (sa.bars[0].voices.size() == 1 && rhythm (sa.bars[0].voices[0]) == "8 8 8 8 r2" && letRing,
               "notation: let ring is written up to the next note, with a let ring mark");
    }

    // Key signature and spelling
    {
        auto strums = [&] (std::vector<std::vector<int>> shapes)
        {
            Phrase p;
            p.lengthBeats = 4.0 * (double) shapes.size();
            for (size_t i = 0; i < shapes.size(); ++i)
            {
                Voicing v { std::vector<int> (6, kMuted) };
                for (int s = 0; s < 6; ++s) v.frets[(size_t) s] = shapes[i][(size_t) (5 - s)];
                p.addChord (v, 4.0 * (double) i, 4, 90, true, 15, 120);
            }
            return p;
        };
        const int X = kMuted;
        auto key = [&] (const Phrase& p) { const auto s = notate (p, g); return std::to_string (s.fifths) + (s.minor ? "m" : ""); };
        checkEq (key (strums ({ { X, X, 0, 2, 3, 2 }, { X, 0, 2, 2, 2, 0 }, { X, 2, 4, 4, 3, 2 }, { 3, 2, 0, 0, 0, 3 } })), std::string ("2"),
                 "notation: D A Bm G has 2 sharps");
        checkEq (key (strums ({ { X, 1, 3, 3, 3, 1 }, { X, 6, 8, 8, 8, 6 }, { 1, 3, 3, 2, 1, 1 }, { X, 1, 3, 3, 3, 1 } })), std::string ("-2"),
                 "notation: Bb Eb F Bb has 2 flats");
        const auto e7am = notate (strums ({ { 0, 2, 0, 1, 0, 0 }, { X, 0, 2, 2, 1, 0 } }), g);
        check (e7am.fifths == 0 && e7am.minor && names (e7am.bars[0].voices[0]) == "E3 B3 D4 G#4* B4 E5",
               "notation: E7 Am is A minor, the E7 has G# (got " + names (e7am.bars[0].voices[0]) + ")");

        // Up a semitone: sharp; down: flat. A sign lasts to the bar line; a reminder sign in the next bar.
        auto line = strums ({ { X, 3, 2, 0, 1, 0 } });
        line.lengthBeats = 12;
        const int up[] = { 1, 3, 4, 5, 4, 3, 1 };
        for (int i = 0; i < 7; ++i) line.notes.push_back (note (1, up[i], 4 + i * 0.5, 0.5));
        line.notes.push_back (note (1, 3, 8, 1));
        line.sort();
        const auto sl = notate (line, g);
        checkEq (names (sl.bars[1].voices[0]), std::string ("C5 D5 D#5* E5 Eb5* D5* C5"), "notation: D# going up, Eb coming down, D natural after D#");
        checkEq (names (sl.bars[2].voices[0]), std::string ("D5(*)"), "notation: a reminder natural in the bar after");
    }

    // Guitar techniques
    {
        Phrase p;
        p.lengthBeats = 4;
        auto b = note (2, 7, 0, 1);                       // D4 bent up a whole step to E4 and back
        b.bend = makeBend (BendPreset::BendAndRelease, 2.0);
        p.notes.push_back (b);
        auto sl = note (3, 5, 1, 1);                      // slide from fret 5 to 7
        sl.slide = SlideType::SlideTo;
        sl.slideToFret = 7;
        p.notes.push_back (sl);
        p.notes.push_back (note (1, 5, 2, 0.5));
        p.notes.push_back (note (1, 7, 2.5, 0.5, Technique::HammerOn));
        p.notes.push_back (note (0, 12, 3, 1, Technique::NaturalHarmonic));
        p.sort();
        const auto s = notate (p, g);
        const auto& ev = s.bars[0].voices[0].events;
        checkEq (rhythm (s.bars[0].voices[0]), std::string ("8 8 8 8 8 8 4"), "notation: a bend + release and a legato slide are two notes each");
        check (ev[0].graces.size() == 1 && ev[0].graces[0].midi == 62 && ev[0].notes[0].midi == 64 && ev[0].notes[0].bend == 2.0,
               "notation: a bend is a grace note at the fretted pitch and the main note at the bent pitch");
        check (ev[1].notes[0].release && ev[1].notes[0].midi == 62, "notation: the release goes back to the fretted pitch");
        check (ev[2].notes[0].fret == 5 && ev[3].notes[0].fret == 7, "notation: the slide's target fret is its own note");
        check (ev[6].notes[0].head == Head::Diamond && ev[6].notes[0].midi == 76, "notation: a natural harmonic at its sounding pitch, diamond head");
        int slurs = 0, slides = 0, hammers = 0;
        for (const auto& sp : s.spans)
        {
            slurs += sp.kind == Span::Slur;
            slides += sp.kind == Span::SlideLine;
            hammers += sp.kind == Span::Legato && sp.label == "H";
        }
        check (slurs == 3 && slides == 1 && hammers == 1, "notation: slurs over the release, the slide and the hammer-on (H)");

        // Exports of the same phrase
        TabExportInfo info;
        info.title = "Sheet (test)";
        for (bool tab : { true, false })
        {
            const auto pdf = phraseToSheetMusicPdf (p, g, info, tab);
            check (pdf.rfind ("%PDF-1.4", 0) == 0 && pdf.find ("%%EOF") != std::string::npos, "sheet pdf: a complete file");
            check (pdf.find ("(Sheet \\(test\\)) Tj") != std::string::npos, "sheet pdf: title");
            check (pdf.find ("nan") == std::string::npos && pdf.find ("inf") == std::string::npos, "sheet pdf: no broken numbers");
            check ((pdf.find ("(T) Tj") != std::string::npos) == tab, "sheet pdf: the tab staff only when asked");
            const auto xref = pdf.find ("xref\n0 ");
            const auto firstEntry = pdf.find ("0000000000 65535 f \n", xref) + 20;
            const size_t obj1 = (size_t) std::stoul (pdf.substr (firstEntry, 10));
            check (pdf.compare (obj1, 8, "1 0 obj\n") == 0, "sheet pdf: object offsets are right");
        }
        const auto xml = phraseToMusicXml (p, g, info);
        check (xml.find ("<grace slash=\"yes\"/><pitch><step>D</step><octave>4</octave></pitch>") != std::string::npos,
               "musicxml: the bend's grace note at the fretted pitch (sounding octave)");
        check (xml.find ("<notehead filled=\"yes\">diamond</notehead>") != std::string::npos, "musicxml: diamond head for the harmonic");
        check (musicXmlBarsAreFull (xml, 1), "musicxml: the bar is full in every voice");
    }

    // Other time signatures: the beats of 3/4, 6/8 (two groups of three 8ths) and 7/8 (2 + 2 + 3) stay visible.
    {
        auto meter = [&] (int beats, int unit, std::vector<NoteEvent> notes)
        {
            Phrase p;
            p.beatsPerBar = beats;
            p.beatUnit = unit;
            p.lengthBeats = p.barBeats (0);
            p.notes = notes;
            p.sort();
            return notate (p, g);
        };
        const auto waltz = meter (3, 4, { note (1, 1, 0, 1), note (1, 3, 1, 2) });
        check (waltz.barTicks == 3 * kBeat && rhythm (waltz.bars[0].voices[0]) == "4 2", "notation: 3/4 quarter + half");
        checkEq (rhythm (meter (3, 4, { note (1, 1, 0, 1) }).bars[0].voices[0]), std::string ("4 r4 r4"), "notation: 3/4 rests by the beat");
        std::vector<NoteEvent> six;
        for (int i = 0; i < 6; ++i) six.push_back (note (1, i, i * 0.5, 0.5));
        const auto sixScore = meter (3, 4, six);
        const auto& ev = sixScore.bars[0].voices[0].events;
        check (ev[0].beam[0] == Event::Begin && ev[5].beam[0] == Event::End, "notation: six plain 8ths of 3/4 under one beam");
        const auto jig = meter (6, 8, { note (1, 1, 0, 1.5), note (1, 3, 1.5, 0.5), note (1, 5, 2, 0.5), note (1, 3, 2.5, 0.5) });
        check (jig.barTicks == 3 * kBeat && rhythm (jig.bars[0].voices[0]) == "4. 8 8 8"
               && jig.bars[0].voices[0].events[1].beam[0] == Event::Begin, "notation: 6/8 dotted quarter + three beamed 8ths");
        checkEq (rhythm (meter (6, 8, { note (1, 1, 0, 0.5) }).bars[0].voices[0]), std::string ("8 r8 r8 r4."), "notation: 6/8 rests (dotted for a whole beat)");
        checkEq (rhythm (meter (7, 8, { note (1, 1, 0, 3.5) }).bars[0].voices[0]), std::string ("4~ 4~ 4."), "notation: 7/8 shows 2 + 2 + 3");
    }

    // Key set by hand from a bar on; H with no note before it; pick strokes; the phrase keeps all of it.
    {
        Phrase p;
        p.lengthBeats = 8;
        p.notes = { note (1, 1, 0, 1), note (3, 3, 1, 1), note (4, 2, 2, 1), note (2, 0, 3, 1),            // C F B G
                    note (3, 4, 4, 1), note (2, 2, 5, 3, Technique::HammerOn) };                             // F#, A
        p.notes[4].pick = 1;
        p.keys.push_back ({ 1, 2, false, false });   // bar 2: D major
        p.sort();
        const auto s = notate (p, g);
        check (s.bars[0].fifths == 0 && s.bars[1].fifths == 2 && s.bars[1].keyChange && ! s.bars[0].keyChange,
               "notation: bar 1 guessed (C), bar 2 in D major as set");
        check (s.bars[1].voices[0].events[0].notes[0].accidental == kNoSign, "notation: F# needs no sign in D major");
        bool h = false;
        for (const auto& sp : s.spans) h = h || (sp.kind == Span::Letter && sp.label == "H");
        check (h, "notation: H over a hammer-on with no note before it");
        const auto xml = phraseToMusicXml (p, g, TabExportInfo {});
        check (xml.find ("<down-bow/>") != std::string::npos && xml.find ("<key><fifths>2</fifths>") != std::string::npos,
               "musicxml: pick stroke and the key change");

        Phrase w = p;
        w.beatsPerBar = 6;
        w.beatUnit = 8;
        const auto back = phraseFromText (phraseToText (w));
        check (back.beatsPerBar == 6 && back.beatUnit == 8 && back.keys.size() == 1 && back.keys[0].fifths == 2 && ! back.keys[0].automatic
               && back.notes[4].pick == 1, "phrase: time signature, keys and pick strokes are saved");
        check (phraseFromText ("L 16 0\nN 1 3 0 1 100 0 0 0 0.5 3 0 0.4 5.5 0.3 0 -1 0\n").notes.size() == 1,
               "phrase: an older phrase (no pick) still loads");
        Phrase si;
        auto in = note (1, 5, 0, 1);
        in.slide = SlideType::SlideInBelow;
        in.slideInLength = 0.6;
        si.notes.push_back (in);
        check (std::abs (phraseFromText (phraseToText (si)).notes[0].slideInLength - 0.6) < 1e-9, "phrase: a slow slide in is saved");

        // Curves: a bend part's shape, a slide's end and shape are saved and change the pitch.
        check (curveAt (0, 0.5) == 0.5 && curveAt (1, 0.25) == 0.25 && curveAt (2, 0.5) == 0.25 && curveAt (3, 0.5) == 0.75
               && curveAt (2, 1.0) == 1.0 && curveAt (3, 0.0) == 0.0 && curveAt (0, 2.0) == 1.0, "curve shapes");
        Phrase cv;
        auto b = note (1, 7, 0, 2);
        b.bend = { { 0.0, 0.0 }, { 0.5, 2.0, 2 }, { 1.0, 2.0, 1 } };
        auto sl = note (2, 5, 2, 2);
        sl.slide = SlideType::SlideTo;
        sl.slideToFret = 9;
        sl.slideStart = 0.25;
        sl.slideEnd = 0.75;
        sl.slideShape = 3;
        cv.notes = { b, sl };
        const auto cvBack = phraseFromText (phraseToText (cv));
        check (cvBack.notes[0].bend.size() == 3 && cvBack.notes[0].bend[1].shape == 2 && cvBack.notes[0].bend[2].shape == 1
               && cvBack.notes[1].slideEnd == 0.75 && cvBack.notes[1].slideShape == 3, "phrase: bend shapes, slide end and shape are saved");
        check (std::abs (bendSlideAt (b, 0.25, 2.0) - 0.5) < 1e-9, "bend: slow start = a quarter of the way at half the time");
        check (std::abs (bendSlideAt (sl, 0.25, 2.0)) < 1e-9 && std::abs (bendSlideAt (sl, 0.5, 2.0) - 3.0) < 1e-9
               && std::abs (bendSlideAt (sl, 0.8, 2.0) - 4.0) < 1e-9, "slide: starts, fast start shape, ends where set");
        auto plain = sl;
        plain.slideEnd = 0.0;
        plain.slideShape = 1;
        check (slideSpan (plain, 2.0).second == 1.0 && std::abs (bendSlideAt (plain, 0.625, 2.0) - 2.0) < 1e-9,
               "slide: no end set = up to the end of the note, straight");
        check (phraseFromText ("L 16 0\nN 1 3 0 1 100 0 1 5 0.5 3 0 0.4 5.5 0.3 0 -1 0\n").notes[0].slideShape == 1,
               "phrase: an older slide loads straight");
    }

    // A slide whose target is its own note (Slide up / down, recorded slides): the target is written once.
    {
        Phrase p;
        p.lengthBeats = 4;
        auto a = note (3, 10, 0, 1);
        a.slide = SlideType::SlideTo;
        a.slideToFret = 12;
        a.slideStart = 0.25;
        p.notes.push_back (a);
        p.notes.push_back (note (3, 12, 1, 1));
        p.sort();
        check (slideTargetFollows (p, p.notes[0]) && ! slideTargetFollows (p, p.notes[1]), "slide: the target note is found");
        checkEq (noteTabText (p.notes[0], true) + " " + noteTabText (p.notes[1]), std::string ("10/ 12"), "slide: tab shows 10/ then 12");
        check (phraseToTextTab (p, g, {}).find ("|10/12-") != std::string::npos, "text tab: a slide reads 10/12");
        {
            // A chain, a slide in a chord, and one over the bar line (the 9 stays in its own bar).
            Phrase c;
            c.lengthBeats = 8;
            auto slide = [&] (int string, int fret, double start, double length, int to)
            {
                auto n = note (string, fret, start, length);
                if (to >= 0) { n.slide = SlideType::SlideTo; n.slideToFret = to; }
                c.notes.push_back (n);
            };
            slide (3, 5, 0, 1, 7); slide (3, 7, 1, 1, 5); slide (3, 5, 2, 1, -1); slide (4, 3, 0, 1, 5); slide (4, 5, 1, 1, -1);
            slide (3, 7, 3, 1, 9); slide (3, 9, 4, 1, -1);
            c.sort();
            const auto t = phraseToTextTab (c, g, {});
            check (t.find ("|5/7\\5-") != std::string::npos && t.find ("|3/5-") != std::string::npos, "text tab: a chain of slides 5/7\\5, and two strings together");
            check (t.find ("-7-") != std::string::npos && t.find ("|/9-") != std::string::npos, "text tab: a slide over the bar line, the 9 in its own bar");
        }
        const auto tabPdf = phraseToPdf (p, g, {});
        check (tabPdf.find ("(10) Tj") != std::string::npos && tabPdf.find ("(12) Tj") != std::string::npos && tabPdf.find ("(10/) Tj") == std::string::npos
               && tabPdf.find (" 0.70 w ") != std::string::npos, "pdf tab: a slide is a line from 10 to 12, no / behind the 10");
        const auto s = notate (p, g);
        checkEq (rhythm (s.bars[0].voices[0]), std::string ("4 4 r2"), "slide: two written notes, the target not doubled");
        int slides = 0, slurs = 0;
        for (const auto& sp : s.spans) { slides += sp.kind == Span::SlideLine; slurs += sp.kind == Span::Slur; }
        check (slides == 1 && slurs == 1, "slide: one slide line and one slur to the target note");
        p.notes[1].start = 2.0;   // not right after it: the slide keeps its own target note
        check (! slideTargetFollows (p, p.notes[0]), "slide: a later note on that fret is not the target");
    }

    // Chord names in 3/4 stay inside their bars.
    {
        Phrase p;
        p.beatsPerBar = 3;
        p.lengthBeats = 6;
        Voicing c { { 0, 1, 0, 2, 3, kMuted } }, gm { { 3, 0, 0, 0, 2, 3 } };
        p.addChord (c, 0, 3, 90, true, 15, 120);
        p.addChord (gm, 3, 3, 90, true, 15, 120);
        const auto spans = chordTimeline (p, g);
        check (spans.size() == 2 && spans[0].name == "C" && spans[1].name == "G" && std::abs (spans[1].start - 3.0) < 1e-9,
               "chord timeline: 3/4 bars of C and G");
    }

    // Very high passages go under 8va.
    {
        Phrase p;
        p.lengthBeats = 4;
        const int frets[] = { 17, 19, 20, 22, 20, 19, 17, 15 };
        for (int i = 0; i < 8; ++i) p.notes.push_back (note (0, frets[i], i * 0.5, 0.5));
        const auto s = notate (p, g);
        bool octave = false;
        for (const auto& sp : s.spans) octave = octave || sp.kind == Span::Octave;
        check (octave && s.bars[0].voices[0].events[0].octaveShift && s.bars[0].voices[0].events[0].notes[0].pitch.position() == 10,
               "notation: a very high passage is written an octave lower under 8va");
    }

    // Random phrases (written and played-looking, 6-8 strings, every technique): every voice fills each bar, every
    // note value matches its length, beams and triplets open and close.
    {
        std::mt19937 rng (7);
        std::uniform_real_distribution<double> u (0.0, 1.0);
        int bad = 0;
        for (int round = 0; round < 150; ++round)
        {
            Instrument inst;
            const int strings = 6 + round % 3;
            inst.setNumStrings (strings);
            Phrase p;
            static const int meters[][2] = { { 4, 4 }, { 3, 4 }, { 2, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 12, 8 }, { 2, 2 }, { 3, 8 } };
            const auto& meter = meters[round % 9];
            p.beatsPerBar = meter[0];
            p.beatUnit = meter[1];
            p.lengthBeats = p.barBeats (0) * (1 + (int) (u (rng) * 4));
            const double steps[] = { 0.25, 0.5, 1.0 / 3.0, 1.0, 2.0, 1.0 / 6.0, 0.125, 0.75, 0.0625 };
            double t = 0.0;
            for (int i = 0, count = (int) (u (rng) * 30); i < count; ++i)
            {
                t += u (rng) < 0.2 ? 0.0 : steps[(size_t) (u (rng) * 9)];
                NoteEvent n;
                n.string = (int) (u (rng) * strings);
                n.fret = (int) (u (rng) * 25);
                n.start = std::max (0.0, t + (round % 2 ? (u (rng) - 0.5) * 0.08 : 0.0));
                n.length = round % 2 ? 0.05 + u (rng) * 2.5 : steps[(size_t) (u (rng) * 9)] * (1 + (int) (u (rng) * 3));
                n.technique = (Technique) (int) (u (rng) * (int) Technique::NumTechniques);
                if (u (rng) < 0.15) n.bend = makeBend ((BendPreset) (1 + (int) (u (rng) * 6)), 0.5 + (int) (u (rng) * 4) * 0.5);
                if (u (rng) < 0.15) { n.slide = (SlideType) (1 + (int) (u (rng) * 5)); n.slideToFret = (int) (u (rng) * 25); }
                n.vibrato = u (rng) < 0.15;
                n.letRing = u (rng) < 0.1;
                if (u (rng) < 0.2) n.group = (int) (u (rng) * 5);
                p.notes.push_back (n);
            }
            // Now and then a tuplet written with the Tuplet box: N notes (some left out) in x beats of the time signature.
            if (round % 3 == 0)
            {
                static const int counts[] = { 3, 5, 6, 7, 11, 13, 2, 4 };
                const int count = counts[(size_t) (u (rng) * 8)], x = 1 + (int) (u (rng) * 3);
                NoteEvent t;
                t.tuplet = count;
                t.tupletSpan = x * 4.0 / p.beatUnit;
                t.tupletFrom = std::floor (u (rng) * p.lengthBeats * 4.0) / 4.0;
                t.string = (int) (u (rng) * strings);
                for (int k = 0; k < count; ++k)
                    if (u (rng) < 0.8)
                    {
                        t.start = t.tupletFrom + k * t.tupletSpan / count;
                        t.length = t.tupletSpan / count * (u (rng) < 0.8 ? 1 : 2);
                        t.fret = (int) (u (rng) * 25);
                        p.notes.push_back (t);
                    }
            }
            p.sort();
            const auto s = notate (p, inst);
            for (const auto& bar : s.bars)
                for (const auto& voice : bar.voices)
                {
                    int at = 0, beam = 0, tuplet = 0;
                    for (const auto& e : voice.events)
                    {
                        int ticks = 4 * kBeat / e.value, add = ticks;
                        for (int d = 0; d < e.dots; ++d) ticks += (add /= 2);
                        if (e.tuplet) ticks = (int) ((long long) ticks * e.tupletNormal / e.tuplet);
                        if (e.start != at || e.ticks != ticks || e.rest != e.notes.empty()) ++bad;
                        at += e.ticks;
                        if (e.beam[0] == Event::Begin) { bad += beam; beam = 1; }
                        if (e.beam[0] == Event::End) { bad += 1 - beam; beam = 0; }
                        if (e.tupletStart) { bad += tuplet; tuplet = 1; }
                        if (e.tupletStop) { bad += 1 - tuplet; tuplet = 0; }
                    }
                    if (at != s.barTicks || beam || tuplet) ++bad;
                }
            if (round % 10 == 0)
            {
                const auto pdf = phraseToSheetMusicPdf (p, inst, TabExportInfo {}, round % 20 == 0);
                if (pdf.find ("nan") != std::string::npos || pdf.find ("%%EOF") == std::string::npos) ++bad;
                if (! musicXmlBarsAreFull (phraseToMusicXml (p, inst, TabExportInfo {}), (int) s.bars.size(), s.barTicks)) ++bad;
            }
        }
        checkEq (bad, 0, "notation: random phrases are always written correctly");
    }

    // Tuplets written with the Tuplet box: N notes in x beats, any N and x.
    {
        auto group = [&] (int count, double span, double from, int string, double barBeats, int beatsPerBar, int unit)
        {
            Phrase p;
            p.beatsPerBar = beatsPerBar;
            p.beatUnit = unit;
            p.lengthBeats = barBeats;
            for (int k = 0; k < count; ++k)
            {
                auto n = note (string, 5 + k % 7, from + k * span / count, span / count);
                n.tuplet = count;
                n.tupletSpan = span;
                n.tupletFrom = from;
                p.notes.push_back (n);
            }
            p.sort();
            return p;
        };
        auto tupletRun = [] (const Voice& v, int count, int normal)
        {
            int inside = 0, starts = 0;
            for (const auto& e : v.events)
            {
                if (e.tuplet == count && e.tupletNormal == normal) ++inside;
                starts += e.tupletStart;
            }
            return std::pair { inside, starts };
        };

        const auto seven = group (7, 2.0, 0.0, 1, 4.0, 4, 4);
        const auto s7 = notate (seven, g);
        checkEq (rhythm (s7.bars[0].voices[0]), std::string ("8/7 8/7 8/7 8/7 8/7 8/7 8/7 r2"), "tuplet: 7 in 2 beats = seven 8ths");
        check (tupletRun (s7.bars[0].voices[0], 7, 4) == std::pair { 7, 1 }, "tuplet: 7 in the time of 4, one bracket");
        const auto& e7 = s7.bars[0].voices[0].events;
        check (e7[0].beam[0] == Event::Begin && e7[6].beam[0] == Event::End, "tuplet: 7 in 2 beats is one beam group across the beat");
        const auto x7 = phraseToMusicXml (seven, g, TabExportInfo {});
        check (musicXmlBarsAreFull (x7, 1) && x7.find ("<actual-notes>7</actual-notes><normal-notes>4</normal-notes>") != std::string::npos,
               "musicxml: 7:4 and full bars");
        const auto t7 = phraseToTextTab (seven, g, TabExportInfo {});
        check (t7.find ("|5--6--7--8--9--10--11-") != std::string::npos, "text tab: each of the 7 has its own column");

        const auto five = group (5, 3.0, 0.0, 1, 4.0, 4, 4);
        const auto s5 = notate (five, g);
        checkEq (rhythm (s5.bars[0].voices[0]), std::string ("4/5 4/5 4/5 4/5 4/5 r4"), "tuplet: 5 in 3 beats = five quarters");
        check (tupletRun (s5.bars[0].voices[0], 5, 3).first == 5, "tuplet: 5 in the time of 3");

        const auto thirteen = group (13, 1.0, 1.0, 2, 4.0, 4, 4);
        const auto s13 = notate (thirteen, g);
        check (tupletRun (s13.bars[0].voices[0], 13, 8).first == 13 && rhythm (s13.bars[0].voices[0]).rfind ("r4 32/13", 0) == 0,
               "tuplet: 13 in 1 beat = 32nds in the time of 8");

        const auto quad = group (4, 1.5, 0.0, 1, 3.0, 6, 8);   // 6/8: four in a dotted quarter (three 8ths)
        const auto sq = notate (quad, g);
        checkEq (rhythm (sq.bars[0].voices[0]), std::string ("8/4 8/4 8/4 8/4 r4."), "tuplet: 4 in 3 eighths (6/8)");
        check (tupletRun (sq.bars[0].voices[0], 4, 3).first == 4 && musicXmlBarsAreFull (phraseToMusicXml (quad, g, TabExportInfo {}), 1, sq.barTicks),
               "tuplet: 4:3 in 6/8, full bars");

        // Across the bar line it cannot be written as one group: the notes are rounded, and the bars stay whole.
        auto across = group (5, 2.0, 3.0, 1, 8.0, 4, 4);
        const auto sa = notate (across, g);
        int bad = 0;
        for (const auto& bar : sa.bars)
            for (const auto& voice : bar.voices)
            {
                int at = 0;
                for (const auto& e : voice.events) { if (e.start != at) ++bad; at += e.ticks; }
                if (at != sa.barTicks) ++bad;
            }
        checkEq (bad, 0, "tuplet: a group across the bar line falls back to rounding, bars stay full");

        const auto back = phraseFromText (phraseToText (seven));
        check (back.notes[3].tuplet == 7 && std::abs (back.notes[3].tupletSpan - 2.0) < 1e-9 && std::abs (back.notes[3].start - 6.0 / 7.0) < 1e-9,
               "phrase: tuplets are saved");
        const auto pdf = phraseToSheetMusicPdf (five, g, TabExportInfo {}, true);
        check (pdf.find ("(5:3)") != std::string::npos || pdf.find ("5:3") != std::string::npos, "sheet music: the 5:3 bracket number");
    }

    // 64ths and 32nds written with the Step box: exact rhythm, four beams, and every export keeps every note.
    {
        Phrase p;
        p.lengthBeats = 4;
        for (int i = 0; i < 4; ++i) p.notes.push_back (note (1, 5 + i, i * 0.0625, 0.0625));      // four 64ths
        for (int i = 0; i < 2; ++i) p.notes.push_back (note (1, 9 + i, 0.25 + i * 0.125, 0.125));   // two 32nds
        p.notes.push_back (note (1, 12, 0.5, 0.5));
        p.sort();
        const auto s = notate (p, g);
        checkEq (rhythm (s.bars[0].voices[0]), std::string ("64 64 64 64 32 32 8 r4 r2"), "notation: 64ths and 32nds written exactly");
        const auto& ev = s.bars[0].voices[0].events;
        check (ev[0].beam[3] == Event::Begin && ev[3].beam[3] == Event::End && ev[4].beam[3] == Event::None,
               "notation: 64ths get a fourth beam");
        const auto xml = phraseToMusicXml (p, g, TabExportInfo {});
        check (xml.find ("<type>64th</type>") != std::string::npos && musicXmlBarsAreFull (xml, 1), "musicxml: 64th notes, full bar");
        const auto text = phraseToTextTab (p, g, TabExportInfo {});
        check (text.find ("|5-6-7-8-9-") != std::string::npos && text.find ("10") != std::string::npos && text.find ("12") != std::string::npos,
               "text tab: every 64th and 32nd note has its own column");
        const auto gp = phraseToGuitarPro3 (p, g, TabExportInfo {});
        check (gp.size() > 100, "gp3: written with 64ths");
        const auto pdf = phraseToSheetMusicPdf (p, g, TabExportInfo {}, true);
        check (pdf.find ("%%EOF") != std::string::npos && pdf.find ("nan") == std::string::npos, "sheet music: 64ths drawn");
        Phrase late;
        late.lengthBeats = 2052;
        late.notes.push_back (note (1, 5, 2048.0625, 0.0625));
        check (std::abs (phraseFromText (phraseToText (late)).notes[0].start - 2048.0625) < 1e-6, "phrase: a 64th late in a long phrase is saved exactly");
    }
}

static void testChordSymbols()
{
    auto ivs = [] (const char* text)
    {
        auto c = parseChordName (text);
        if (! c) return std::string ("none");
        auto v = c->intervals;
        std::sort (v.begin(), v.end());
        std::string s;
        for (int i : v) s += std::to_string (i) + " ";
        return s;
    };
    checkEq (ivs ("C"), std::string ("0 4 7 "), "symbol: C");
    checkEq (ivs ("Cmaj7"), std::string ("0 4 7 11 "), "symbol: Cmaj7");
    checkEq (ivs ("CM7"), std::string ("0 4 7 11 "), "symbol: CM7 = Cmaj7");
    checkEq (ivs ("C\xCE\x94" "7"), std::string ("0 4 7 11 "), "symbol: C(delta)7 = Cmaj7");
    checkEq (ivs ("C-7"), std::string ("0 3 7 10 "), "symbol: C-7 = Cm7");
    checkEq (ivs ("Cm7b5"), std::string ("0 3 6 10 "), "symbol: Cm7b5");
    checkEq (ivs ("C\xC3\xB8"), std::string ("0 3 6 10 "), "symbol: C(o-slash) = half-diminished");
    checkEq (ivs ("Cdim7"), std::string ("0 3 6 9 "), "symbol: Cdim7");
    checkEq (ivs ("Cm(maj7)"), std::string ("0 3 7 11 "), "symbol: Cm(maj7)");
    checkEq (ivs ("C7#9"), std::string ("0 3 4 7 10 "), "symbol: C7#9");
    checkEq (ivs ("C7b9"), std::string ("0 1 4 7 10 "), "symbol: C7b9 has no natural 9");
    checkEq (ivs ("C13"), std::string ("0 2 4 7 9 10 "), "symbol: C13");
    checkEq (ivs ("C6/9"), std::string ("0 2 4 7 9 "), "symbol: C6/9 (the /9 is not a bass note)");
    checkEq (ivs ("Csus2"), std::string ("0 2 7 "), "symbol: Csus2");
    checkEq (ivs ("C7sus4"), std::string ("0 5 7 10 "), "symbol: C7sus4");
    checkEq (ivs ("Cadd9"), std::string ("0 2 4 7 "), "symbol: Cadd9");
    checkEq (ivs ("C5"), std::string ("0 7 "), "symbol: C5 power chord");
    checkEq (ivs ("C+"), std::string ("0 4 8 "), "symbol: C+ = augmented");
    checkEq (ivs ("C7(no3)"), std::string ("0 7 10 "), "symbol: C7(no3)");
    checkEq (ivs ("Cmaj7#11"), std::string ("0 4 6 7 11 "), "symbol: Cmaj7#11");
    checkEq (ivs ("Hm7"), std::string ("none"), "symbol: H is not a note name");
    checkEq (ivs ("Cxyz"), std::string ("none"), "symbol: nonsense is refused");
    {
        auto d = parseChordName ("D/F#");
        check (d && d->root == 2 && d->bass == 6, "symbol: D/F# has F# in the bass");
        auto bb = parseChordName ("Bbm7");
        check (bb && bb->root == 10, "symbol: Bbm7 root is Bb");
    }

    // Round trip: symbol -> notes -> name gives the same symbol back.
    for (const char* name : { "C", "Cm", "C7", "Cmaj7", "Cm7", "Cm7b5", "Cdim7", "Caug", "Csus4", "Csus2", "C6", "Cm6",
                              "C9", "Cmaj9", "Cm9", "C13", "C7b9", "C7#9", "C7sus4", "Cadd9", "C6/9", "F#m7", "Bb7", "Ebmaj7" })
    {
        auto c = parseChordName (name);
        std::vector<int> notes;
        if (c) for (int iv : c->intervals) notes.push_back (48 + c->root + iv);
        const auto named = nameChord (notes);
        check (! named.empty() && named[0].name == name,
               std::string ("symbol round trip: ") + name + " (got " + (named.empty() ? "-" : named[0].name) + ")");
    }

    // Shapes for typed chords.
    Instrument g;
    VoicingOptions opt;
    opt.minStrings = 3;
    auto shapes = [&] (const char* name, bool rootInBass = true)
    {
        auto o = opt;
        o.rootInBass = rootInBass;
        std::vector<std::string> out;
        for (const auto& v : findShapes (shapeRequestFor (*parseChordName (name)), g, o, 500)) out.push_back (voicingToText (v));
        return out;
    };
    auto contains = [] (const std::vector<std::string>& v, const char* s) { return std::find (v.begin(), v.end(), s) != v.end(); };
    check (contains (shapes ("C"), "x32010"), "shapes: open C is found");
    check (contains (shapes ("C"), "x35553"), "shapes: barre C at the 3rd fret is found");
    check (contains (shapes ("D/F#"), "2x0232"), "shapes: D/F# with F# on the low E string is found");
    check (contains (shapes ("Cmaj7"), "x32000"), "shapes: open Cmaj7 is found");
    {
        const auto e = shapes ("E7#9");
        std::string some;
        for (size_t i = 0; i < e.size() && i < 12; ++i) some += e[i] + " ";
        check (contains (e, "x7678x"), "shapes: the 'Hendrix' E7#9 is found (" + std::to_string (e.size()) + " found: " + some + ")");
    }
    check (shapes ("C").size() > 20, "shapes: many C shapes all over the neck");

    // The fingering most guitarists play comes first.
    struct Usual { const char* chord; const char* shape; };
    for (const auto& u : std::vector<Usual> {
             { "E", "022100" }, { "A", "x02220" }, { "C", "x32010" }, { "G", "320003" }, { "D", "xx0232" },
             { "Am", "x02210" }, { "Em", "022000" }, { "Dm", "xx0231" }, { "F", "133211" }, { "Bm", "x24432" },
             { "Bb", "x13331" }, { "F#m", "244222" }, { "Cm", "x35543" }, { "C#m", "x46654" },
             { "E7", "020100" }, { "A7", "x02020" }, { "B7", "x21202" }, { "Am7", "x02010" }, { "Cmaj7", "x32000" },
             { "Bb7", "x13131" }, { "Cm7", "x35343" }, { "Asus4", "x02230" }, { "E5", "022xxx" } })
    {
        const auto c = commonShapes (*parseChordName (u.chord), g);
        const std::string first = c.empty() ? "-" : voicingToText (c.front().voicing);
        check (first == u.shape, std::string ("usual fingering first: ") + u.chord + " = " + u.shape + " (got " + first + ")");
    }
    {
        const auto e = commonShapes (*parseChordName ("E"), g);
        check (e.size() >= 3 && e[0].kind == "Open chord" && e[1].kind.rfind ("Barre", 0) == 0,
               "usual fingerings: open E first, then the barre shapes up the neck");
    }
    {
        auto o = opt;
        int wrong = 0;
        for (const auto& v : findShapes (shapeRequestFor (*parseChordName ("D/F#")), g, o, 200))
        {
            const auto n = v.notes (g);
            if (pitchClassOf (*std::min_element (n.begin(), n.end())) != 6) ++wrong;
        }
        checkEq (wrong, 0, "shapes: every D/F# shape has F# as its lowest note");
    }
}

static void testChords()
{
    Key c { 0, false };
    auto prog = parseProgression ("I-V-vi-IV", c);
    checkEq ((int) prog.size(), 4, "I-V-vi-IV parses to 4 chords");
    if (prog.size() == 4)
    {
        checkEq (prog[0].name(), std::string ("C"),  "I = C");
        checkEq (prog[1].name(), std::string ("G"),  "V = G");
        checkEq (prog[2].name(), std::string ("Am"), "vi = Am");
        checkEq (prog[3].name(), std::string ("F"),  "IV = F");
    }

    auto mixed = parseProgression ("Cmaj7 | Am7 | Dm7 G7", c);
    checkEq ((int) mixed.size(), 4, "chord symbols parse");

    auto minus = parseProgression ("C-7 F7", c);
    checkEq ((int) minus.size(), 2, "C-7 is one chord");
    if (minus.size() == 2) checkEq (minus[0].quality, ChordQuality::Minor7, "C-7 = Cm7");

    auto sec = parseRomanNumeral ("V/V", c);
    check (sec && sec->root == 2 && sec->quality == ChordQuality::Major, "V/V in C = D");

    auto bvii = parseRomanNumeral ("bVII7", c);
    check (bvii && bvii->root == 10 && bvii->quality == ChordQuality::Dominant7, "bVII7 = Bb7");

    checkEq (romanLabel ({ 10, ChordQuality::Major }, c), std::string ("bVII"), "Bb label in C = bVII");
    checkEq (romanLabel ({ 9, ChordQuality::Minor7 }, c), std::string ("vi7"), "Am7 label = vi7");

    std::string err;
    auto bad = parseProgression ("I V xyz", c, &err);
    check (bad.empty() && ! err.empty(), "bad token gives an error");

    checkEq (c.diatonicChord (4, true).quality, ChordQuality::Dominant7, "V7 in C is dominant");
    checkEq (c.diatonicChord (6, true).quality, ChordQuality::HalfDiminished7, "vii in C is m7b5");
}

static void testReharm()
{
    Key c { 0, false };
    auto prog = toTimed (parseProgression ("I V vi IV", c));
    auto subs = findSuggestions (prog, c);
    check (! subs.empty(), "suggestions exist");

    bool tritone = false, borrowedIv = false, passingDim = false;
    for (auto& s : subs)
    {
        if (s.kind == SubKind::TritoneSub && s.index == 1 && s.replacement[0].chord.root == 1) tritone = true;
        if (s.kind == SubKind::BorrowedChord && s.index == 3 && s.replacement[0].chord.quality == ChordQuality::Minor) borrowedIv = true;
        if (s.kind == SubKind::PassingDiminished) passingDim = true;
    }
    check (tritone, "G -> Db7 tritone sub found");
    for (auto& s : subs)
        check (s.explanation.find (chordNameInKey (s.replacement[0].chord, c)) != std::string::npos, "the reason spells the chord like its card: " + s.explanation);
    check (borrowedIv, "F -> Fm borrowed found");
    check (passingDim, "passing diminished found");

    // No chord's length ever changes: an inserted chord brings its own time (as long as the chord before it).
    for (auto& s : subs)
    {
        auto result = applySuggestion (prog, s);
        double total = 0;
        for (auto& t : result) total += t.beats;
        check (std::abs (total - (s.insertsBefore ? 20.0 : 16.0)) < 1e-9, "no other length changes after " + subKindName (s.kind));
    }

    // One chord at a time: no suggestion brings two chords. The whole ii-V is two insertions, one after the other.
    for (const char* text : { "I V vi IV", "Dm7 G7 Cmaj7", "Am Dm E7 Am", "C F G7 C", "C:2 G:1 Am F/A", "Bdim C Bb7 Eb" })
        for (bool minor : { false, true })
            for (auto& s : findSuggestions (parseTimedProgression (text, { 0, minor }), { 0, minor }))
                check (s.replacement.size() == 1, "one chord per suggestion: " + s.explanation);
    {
        auto insert = [&] (const std::vector<TimedChord>& p, int before, const std::string& name)
        {
            for (auto& s : findSuggestions (p, c))
                if (s.insertsBefore && s.index == before && s.replacement[0].chord.name() == name) return applySuggestion (p, s);
            check (false, "insert " + name);
            return p;
        };
        auto two = insert (parseTimedProgression ("F C", c), 1, "Dm7");
        two = insert (two, 2, "G7");
        checkEq (progressionToText (two, false), std::string ("F Dm7 G7 C"), "a ii-V in two separate insertions");
        checkEq (progressionToText (insert (parseTimedProgression ("C G7", c), 1, "Dm7"), false), std::string ("C Dm7 G7"), "the ii before a dominant");
        checkEq (progressionToText (insert (parseTimedProgression ("C:2 G7", c), 1, "Dm7"), false), std::string ("C:2 Dm7:2 G7"), "an inserted chord is as long as the one before it");
        // A chord replaced and another inserted after it, together.
        const auto dg = parseTimedProgression ("Dm7 G7 Cmaj7", c);
        std::vector<Suggestion> both;
        for (auto& s : findSuggestions (dg, c))
            if ((s.kind == SubKind::TritoneSub && s.index == 1) || (s.kind == SubKind::PassingDiminished && s.index == 0)) both.push_back (s);
        checkEq ((int) both.size(), 2, "a replacement and an insertion found");
        checkEq (progressionToText (applySuggestions (dg, both), true), std::string ("Dm7 Db7 Cmaj7 Dbdim7"), "both applied at once");
    }

    ReharmOptions all;
    all.amount = 1.0;
    auto full = reharmonize (prog, c, all);
    check (full.size() >= prog.size(), "full reharm has at least as many chords");

    ReharmOptions none;
    none.amount = 0.0;
    auto same = reharmonize (prog, c, none);
    checkEq ((int) same.size(), 4, "amount 0 changes nothing");

    // Slash chords keep the bass line; plain chords never get a slash.
    auto find = [] (const std::vector<Suggestion>& list, SubKind kind, int index) -> const Suggestion*
    {
        for (auto& s : list)
            if (s.kind == kind && s.index == index) return &s;
        return nullptr;
    };
    {
        const auto list = findSuggestions (toTimed (parseProgression ("C G7/B C", c)), c);
        const auto* t = find (list, SubKind::TritoneSub, 1);
        check (t && t->replacement[0].chord.root == 1 && t->replacement[0].chord.bass == 11, "slash reharm: G7/B -> Db7/B keeps B in the bass");
    }
    {
        bool fmOverAb = false;
        for (auto& s : findSuggestions (toTimed (parseProgression ("C F/A G", c)), c))
            if (s.kind == SubKind::BorrowedChord && s.index == 1 && s.replacement[0].chord.quality == ChordQuality::Minor)
                fmOverAb = s.replacement[0].chord.bass == 8;
        check (fmOverAb, "slash reharm: F/A -> Fm/Ab (the 3rd stays in the bass)");
    }
    {
        const auto list = findSuggestions (toTimed (parseProgression ("C Dm/F", c)), c);
        const auto* v = find (list, SubKind::SecondaryDominant, 1);
        check (v && v->replacement[0].chord.root == 9 && v->replacement[0].chord.bass == 4, "slash reharm: A7/E walks into Dm/F");
        const auto* d = find (list, SubKind::PassingDiminished, 1);
        check (d && d->replacement[0].chord.root == 4, "slash reharm: passing Edim7 a half step below the bass F");
        const auto* e = find (list, SubKind::Extension, 1);
        check (e && e->replacement[0].chord.bass == 5, "slash reharm: an extension keeps the bass (Dm7/F)");
    }
    for (auto& s : subs)
        for (auto& r : s.replacement)
            check (r.chord.bass < 0, "plain reharm: no slash chords from " + subKindName (s.kind));

    // Rich colours beyond the 27 types; an already rich chord keeps its colour.
    auto hasExtension = [&] (const char* progression, int index, const std::string& name)
    {
        for (auto& s : findSuggestions (toTimed (parseProgression (progression, c)), c))
            if (s.kind == SubKind::Extension && s.index == index && s.replacement[0].chord.name() == name) return true;
        return false;
    };
    check (hasExtension ("C F G C", 1, "Fmaj7#11"), "rich reharm: F (IV) -> Fmaj7#11 (Lydian)");
    check (hasExtension ("C A7 Dm", 1, "A7alt"), "rich reharm: A7 before Dm -> A7alt");
    {
        const auto list = findSuggestions (toTimed (parseProgression ("C7#11 F", c)), c);
        check (std::none_of (list.begin(), list.end(), [] (const Suggestion& s) { return s.kind == SubKind::Extension && s.index == 0; }),
               "rich reharm: C7#11 keeps its colour (no extensions)");
    }
}

static void testChordTypes()
{
    // Every chord type: its name reads back, it has a playable shape, and played notes come back as the same type.
    const Instrument guitar;
    for (int q = 0; q <= (int) ChordQuality::Minor11; ++q)
        for (int root = 0; root < 12; ++root)
            for (bool flats : { false, true })
            {
                const Chord c { root, (ChordQuality) q };
                const auto back = parseChordSymbol (c.name (flats));
                check (back && *back == c, "chord type: " + c.name (flats) + " reads back");
                if (! flats)
                {
                    VoicingOptions any;
                    any.rootInBass = false;
                    check (! findVoicings (c, guitar, any, 1).empty(), "chord type: " + c.name() + " has a shape");
                }
            }

    for (int q = 0; q <= (int) ChordQuality::Minor11; ++q)
    {
        const Chord c { 0, (ChordQuality) q };
        std::vector<int> notes;
        for (int i : c.intervals()) notes.push_back (48 + i);
        const auto named = nameChord (notes);
        const std::string token = named.empty() ? "" : chordsForReharm ({ ChordSpan { 0.0, 4.0, named.front().name, {} } });
        const auto back = parseChordSymbol (token);
        auto sorted = [] (std::vector<PitchClass> v) { std::sort (v.begin(), v.end()); return v; };
        check (back && sorted (back->pitchClasses()) == sorted (c.pitchClasses()),
               "chord type: played " + c.name() + " (named " + (named.empty() ? "-" : named.front().name) + ") comes back as " + token);
    }

    // Slash chords and other symbols.
    const Key c { 0, false };
    const auto gOverB
 = parseChordSymbol ("G/B");
    check (gOverB && gOverB->root == 7 && gOverB->bass == 11 && gOverB->quality == ChordQuality::Major, "slash chord: G/B");
    checkEq (gOverB->name(), std::string ("G/B"), "slash chord: name G/B");
    if (const auto v = findVoicings (*gOverB, guitar, VoicingOptions {}, 1); ! v.empty())
        checkEq (pitchClassOf (v.front().notes (guitar).front()), 11, "slash chord: B is the lowest note of G/B");
    else
        check (false, "slash chord: G/B has a shape");
    const auto sixNine = parseChordSymbol ("C6/9");
    check (sixNine && sixNine->quality == ChordQuality::SixNine && sixNine->bass < 0, "slash chord: C6/9 is not a slash chord");
    const auto amOverG = parseChordSymbol ("Am7/G");
    check (amOverG && amOverG->quality == ChordQuality::Minor7 && amOverG->bass == 7, "slash chord: Am7/G");
    check (! parseChordSymbol ("C/H"), "slash chord: C/H is not a chord");

    const auto sharp11 = parseChordSymbol ("C7#11");
    check (sharp11 && sharp11->quality == ChordQuality::Dominant7 && sharp11->name() == "C7#11", "other symbol: C7#11 (a dominant 7th for the rules)");
    check (sharp11 && std::find (sharp11->pitchClasses().begin(), sharp11->pitchClasses().end(), 6) != sharp11->pitchClasses().end(),
           "other symbol: C7#11 has F#");
    for (const char* symbol : { "C7#11", "Ebmaj7#11", "G7alt", "Cmaj13", "Am7b9", "F7b5", "C5", "Bbm(add11)" })
    {
        const auto chord = parseChordSymbol (symbol);
        VoicingOptions any;
        any.rootInBass = false;
        check (chord && chord->name (true).find (symbol + 1) != std::string::npos, std::string ("other symbol: ") + symbol + " reads back");
        check (chord && ! findVoicings (*chord, guitar, any, 1).empty(), std::string ("other symbol: ") + symbol + " has a shape");
    }

    checkEq (romanLabel (*gOverB, c), std::string ("V/B"), "slash chord: V/B in C");
    checkEq ((int) parseProgression ("C G/B Am C/G F", c).size(), 5, "slash chord: a walking bass progression reads");
    checkEq (chordsForReharm ({ ChordSpan { 0.0, 4.0, "C/E", {} }, ChordSpan { 4.0, 8.0, "Cmaj7#11", {} } }), std::string ("C/E Cmaj7#11"),
             "slash chord: kept for the Reharm Lab");
    const auto walk = nextChordIdeas (parseProgression ("C G/B", c), c);
    check (std::any_of (walk.begin(), walk.end(), [] (const ChordIdea& i)
           { return i.chord == Chord { 9, ChordQuality::Minor } && i.reason.find ("walks down") != std::string::npos; }),
           "slash chord: after C G/B, Am walks the bass down");
    check (std::any_of (walk.begin(), walk.end(), [] (const ChordIdea& i) { return i.chord.bass >= 0; }), "slash chord: slash ideas exist");

    checkEq (parseRomanNumeral ("ii11", c)->quality, ChordQuality::Minor11, "chord type: ii11");
    checkEq (parseRomanNumeral ("V13", c)->quality, ChordQuality::Dominant13, "chord type: V13");
    checkEq (parseRomanNumeral ("I6", c)->quality, ChordQuality::Major6, "chord type: I6");
    checkEq (romanLabel ({ 2, ChordQuality::Minor6 }, c), std::string ("ii6"), "chord type: Dm6 = ii6");
}

static void testTonnetz()
{
    const Chord cMaj { 0, ChordQuality::Major }, am { 9, ChordQuality::Minor };
    checkEq (tonnetzMove (cMaj, 'P'), (Chord { 0, ChordQuality::Minor }), "tonnetz: C -P-> Cm");
    checkEq (tonnetzMove (cMaj, 'R'), am, "tonnetz: C -R-> Am");
    checkEq (tonnetzMove (cMaj, 'L'), (Chord { 4, ChordQuality::Minor }), "tonnetz: C -L-> Em");
    checkEq (tonnetzMove (am, 'R'), cMaj, "tonnetz: Am -R-> C");
    checkEq (tonnetzMove (Chord { 4, ChordQuality::Minor }, 'L'), cMaj, "tonnetz: Em -L-> C");

    checkEq (tonnetzMoves (cMaj, am).value_or ("?"), std::string ("R"), "tonnetz: C to Am is one step");
    checkEq (tonnetzMoves (cMaj, { 0, ChordQuality::Dominant7 }).value_or ("?"), std::string (), "tonnetz: C7 is on the C triangle");
    checkEq ((int) tonnetzMoves (cMaj, { 8, ChordQuality::Major }).value_or ("????").size(), 2, "tonnetz: C to Ab is two steps");
    checkEq ((int) tonnetzMoves (cMaj, { 4, ChordQuality::Major }).value_or ("????").size(), 2, "tonnetz: C to E is two steps");
    check (! tonnetzMoves (cMaj, { 11, ChordQuality::Diminished }), "tonnetz: a dim chord is not a triangle");
    checkEq (tonnetzMoves (Chord { 0, ChordQuality::Major, 4 }, am).value_or ("?"), std::string ("R"), "tonnetz: C/E counts as C");

    // The grid the view shows holds every major and minor chord, and each triangle is the chord it says.
    for (int root = 0; root < 12; ++root)
        for (auto q : { ChordQuality::Major, ChordQuality::Minor })
        {
            const auto cells = tonnetzCells ({ root, q }, -3, 9, -1, 2);
            check (! cells.empty(), "tonnetz: " + Chord { root, q }.name() + " is on the grid");
            for (auto& cell : cells)
            {
                const auto notes = tonnetzChordAt (cell).pitchClasses();
                std::vector<PitchClass> corners = cell.major
                    ? std::vector<PitchClass> { tonnetzNote (cell.fifths, cell.thirds), tonnetzNote (cell.fifths + 1, cell.thirds), tonnetzNote (cell.fifths, cell.thirds + 1) }
                    : std::vector<PitchClass> { tonnetzNote (cell.fifths, cell.thirds + 1), tonnetzNote (cell.fifths + 1, cell.thirds), tonnetzNote (cell.fifths + 1, cell.thirds + 1) };
                std::sort (corners.begin(), corners.end());
                auto sortedNotes = notes;
                std::sort (sortedNotes.begin(), sortedNotes.end());
                check (corners == sortedNotes, "tonnetz: the corners of a triangle are its chord's notes");
            }
        }

    // Recommend: one step is named, two steps are new bold ideas.
    const Key c { 0, false };
    const auto ideas = nextChordIdeas ({ cMaj }, c);
    check (std::any_of (ideas.begin(), ideas.end(), [] (const ChordIdea& i)
           { return i.chord == Chord { 9, ChordQuality::Minor } && i.reason.find ("Tonnetz step (R)") != std::string::npos; }),
           "tonnetz: after C, Am is one Tonnetz step");
    check (std::any_of (ideas.begin(), ideas.end(), [] (const ChordIdea& i)
           { return i.chord == Chord { 4, ChordQuality::Major } && i.colour == 2 && i.reason.find ("Tonnetz") != std::string::npos; }),
           "tonnetz: after C, E major is a bold two-step idea");

    // Rich ideas beyond the 27 types, all playable.
    check (std::any_of (ideas.begin(), ideas.end(), [] (const ChordIdea& i) { return i.chord.name() == "Fmaj7#11" && i.colour == 1; }),
           "rich ideas: Fmaj7#11 (Lydian IV) after C");
    const Key dMinor { 2, true };
    const auto minorIdeas = nextChordIdeas (parseProgression ("Dm", dMinor), dMinor);
    check (std::any_of (minorIdeas.begin(), minorIdeas.end(), [] (const ChordIdea& i) { return i.chord.name() == "A7alt"; }),
           "rich ideas: A7alt in D minor");
    check (std::any_of (minorIdeas.begin(), minorIdeas.end(), [] (const ChordIdea& i) { return i.chord == Chord { 3, ChordQuality::Major }; }),
           "rich ideas: the Neapolitan Eb in D minor");
    const Instrument guitar;
    for (const auto* list : { &ideas, &minorIdeas })
        for (auto& i : *list)
            if (! i.chord.custom.empty())
            {
                VoicingOptions any;
                any.rootInBass = false;
                check (! findVoicings (i.chord, guitar, any, 1).empty(), "rich ideas: " + i.chord.name() + " has a shape");
            }

    // The named bigger moves: each is three P/L/R steps, and goes back the same way.
    const Chord cm { 0, ChordQuality::Minor };
    checkEq (tonnetzMove (cMaj, 'N'), (Chord { 5, ChordQuality::Minor }), "tonnetz: C -N-> Fm");
    checkEq (tonnetzMove (cMaj, 'S'), (Chord { 1, ChordQuality::Minor }), "tonnetz: C -S-> C#m");
    checkEq (tonnetzMove (cMaj, 'H'), (Chord { 8, ChordQuality::Minor }), "tonnetz: C -H-> Abm");
    checkEq (tonnetzMove (cm, 'N'), (Chord { 7, ChordQuality::Major }), "tonnetz: Cm -N-> G");
    checkEq (tonnetzMove (cm, 'S'), (Chord { 11, ChordQuality::Major }), "tonnetz: Cm -S-> B");
    checkEq (tonnetzMove (cm, 'H'), (Chord { 4, ChordQuality::Major }), "tonnetz: Cm -H-> E");
    for (int root = 0; root < 12; ++root)
        for (auto q : { ChordQuality::Major, ChordQuality::Minor })
            for (char m : { 'N', 'S', 'H' })
            {
                const Chord from { root, q }, to = tonnetzMove (from, m);
                checkEq (tonnetzMove (to, m), from, "tonnetz: " + std::string (1, m) + " goes back the same way");
                checkEq ((int) tonnetzMoves (from, to, 6).value_or ("").size(), 3, "tonnetz: " + std::string (1, m) + " is three steps");
                checkEq (tonnetzJump (from, to).value_or ('?'), m, "tonnetz: the jump is named");
            }
    check (! tonnetzJump (cMaj, am), "tonnetz: C -> Am is no named jump");
    checkEq (tonnetzJump (Chord { 0, ChordQuality::Major7 }, Chord { 1, ChordQuality::Minor7 }).value_or ('?'), 'S', "tonnetz: Cmaj7 -> C#m7 is a slide");

    // The cycles: 6 chords (hexatonic) and 8 (octatonic), each one P, L/R step from the one before, and round again.
    const auto hexatonic = tonnetzCycle (cMaj, 'L'), octatonic = tonnetzCycle (cMaj, 'R');
    checkEq ((int) hexatonic.size(), 6, "tonnetz: the hexatonic cycle has 6 chords");
    checkEq ((int) octatonic.size(), 8, "tonnetz: the octatonic cycle has 8 chords");
    checkEq (hexatonic[2], (Chord { 8, ChordQuality::Major }), "tonnetz: C Cm Ab ...");
    checkEq (octatonic[2], (Chord { 3, ChordQuality::Major }), "tonnetz: C Cm Eb ...");
    for (const auto* cycle : { &hexatonic, &octatonic })
        for (size_t i = 0; i < cycle->size(); ++i)
            checkEq ((int) tonnetzMoves ((*cycle)[i], (*cycle)[(i + 1) % cycle->size()], 3).value_or ("??").size(), 1,
                     "tonnetz: a cycle goes one step at a time");

    // Any chord as notes on the grid: triads are their triangle, 7ths two triangles or a triangle and a note,
    // dim / aug / sus chords a line.
    auto shapeOf = [] (const char* symbol)
    {
        const auto chord = parseChordSymbol (symbol);
        check (chord.has_value(), std::string ("tonnetz shape: reads ") + symbol);
        return tonnetzShape (chord.value_or (Chord {}), -6, 8, -1, 2, 0.0, 0.0);
    };
    auto inLine = [] (const std::vector<TonnetzPoint>& p, int df, int dt)
    {
        for (size_t i = 0; i < p.size(); ++i)
            for (size_t j = 0; j < p.size(); ++j)
                if (i != j && (p[j].fifths - p[i].fifths) * dt != (p[j].thirds - p[i].thirds) * df) return false;
        return true;
    };
    checkEq ((int) tonnetzFilled (shapeOf ("C")).size(), 1, "tonnetz shape: C is one triangle");
    checkEq ((int) tonnetzFilled (shapeOf ("Cmaj7")).size(), 2, "tonnetz shape: Cmaj7 is two triangles");
    checkEq ((int) tonnetzFilled (shapeOf ("Am7")).size(), 2, "tonnetz shape: Am7 is two triangles");
    const auto g7 = shapeOf ("G7");
    checkEq ((int) g7.size(), 4, "tonnetz shape: G7 has 4 points");
    checkEq ((int) tonnetzFilled (g7).size(), 1, "tonnetz shape: G7 is one triangle and a note");
    check (std::count_if (g7.begin(), g7.end(), [&] (const TonnetzPoint& p)
           { return std::any_of (g7.begin(), g7.end(), [&] (const TonnetzPoint& q) { return tonnetzTouch (p, q); }); }) == 4,
           "tonnetz shape: the 7th of G7 touches its triangle");
    check (inLine (shapeOf ("Bdim"), 1, -1) && inLine (shapeOf ("Cdim7"), 1, -1), "tonnetz shape: dim chords are a line of minor thirds");
    check (inLine (shapeOf ("Caug"), 0, 1), "tonnetz shape: an aug chord is a line of major thirds");
    check (inLine (shapeOf ("Csus4"), 1, 0) && inLine (shapeOf ("Csus2"), 1, 0), "tonnetz shape: sus chords are a line of fifths");
    checkEq ((int) shapeOf ("Cdim7").size(), 4, "tonnetz shape: Cdim7 has 4 points");
    for (const char* big : { "C13", "Cmaj7#11", "G7alt" })
    {
        auto notes = parseChordSymbol (big).value_or (Chord {}).pitchClasses();
        std::sort (notes.begin(), notes.end());
        notes.erase (std::unique (notes.begin(), notes.end()), notes.end());
        checkEq (shapeOf (big).size(), notes.size(), std::string ("tonnetz shape: ") + big + " has all its notes");
    }
    for (const auto& p : shapeOf ("F#m7b5"))
        check (p.fifths >= -6 && p.fifths <= 8 && p.thirds >= -1 && p.thirds <= 2, "tonnetz shape: inside the grid");

    // The Tonnetz walk: from home, 1-3 steps each, the same seed = the same walk, spice makes it wilder.
    double stepsAt[2] = { 0, 0 };
    int inKeyAt[2] = { 0, 0 }, named = 0, count = 0;
    std::vector<Chord> cTriads;
    for (int d = 0; d < 7; ++d)
        if (auto t = tonnetzTriad (c.diatonicChord (d, false))) cTriads.push_back (*t);
    for (unsigned seed = 0; seed < 30; ++seed)
        for (int s = 0; s < 2; ++s)
        {
            const auto walk = tonnetzWalk (c, 8, s == 0 ? 0.0 : 1.0, seed);
            checkEq ((int) walk.size(), 8, "tonnetz walk: 8 chords");
            checkEq (walk.front().chord, cMaj, "tonnetz walk: starts at home");
            check (! (walk.back().chord == cMaj), "tonnetz walk: does not end on the first chord (it loops back to it)");
            for (size_t i = 1; i < walk.size(); ++i)
            {
                const auto n = tonnetzMoves (walk[i - 1].chord, walk[i].chord, 3);
                check (n && ! n->empty(), "tonnetz walk: each chord is 1-3 steps from the one before");
                stepsAt[s] += n ? (double) n->size() : 9.0;
                inKeyAt[s] += std::find (cTriads.begin(), cTriads.end(), walk[i].chord) != cTriads.end() ? 1 : 0;
                check (! walk[i].move.empty(), "tonnetz walk: every move is named");
                if (s == 1 && (walk[i].move.find ("(") != std::string::npos || walk[i].move == "N")) ++named;
            }
            if (s == 0) count += 7;
        }
    check (stepsAt[0] < stepsAt[1] * 0.7, "tonnetz walk: spice 0 takes shorter steps than spice 1");
    check (inKeyAt[0] >= count * 8 / 10, "tonnetz walk: spice 0 stays mostly in the key");
    check (inKeyAt[1] < inKeyAt[0], "tonnetz walk: spice 1 leaves the key more");
    check (named >= 10, "tonnetz walk: spice 1 uses N/S/H jumps and cycles");
    check (tonnetzWalk (c, 6, 0.5, 3)[3].chord == tonnetzWalk (c, 6, 0.5, 3)[3].chord, "tonnetz walk: the same seed, the same walk");
    std::printf ("  tonnetz walk: steps per move %.2f at 0%%, %.2f at 100%%; in key %d/%d at 0%%, %d/%d at 100%%; named %d\n",
                 stepsAt[0] / count, stepsAt[1] / count, inKeyAt[0], count, inKeyAt[1], count, named);

    // Recommend goes on round a cycle and names the jumps.
    const auto afterP = nextChordIdeas (parseProgression ("C Cm", c), c);
    auto findIdea = [] (const std::vector<ChordIdea>& list, const Chord& chord, const char* text)
    {
        return std::any_of (list.begin(), list.end(), [&] (const ChordIdea& i) { return i.chord == chord && i.reason.find (text) != std::string::npos; });
    };
    check (findIdea (afterP, { 8, ChordQuality::Major }, "hexatonic cycle (C Cm Ab Abm E Em)"), "tonnetz: after C Cm, Ab goes on round the hexatonic cycle");
    check (findIdea (afterP, { 3, ChordQuality::Major }, "octatonic cycle"), "tonnetz: after C Cm, Eb goes on round the octatonic cycle");
    const auto afterL = nextChordIdeas (parseProgression ("C Em", c), c);
    check (findIdea (afterL, { 4, ChordQuality::Major }, "hexatonic cycle (C Em E Abm Ab Cm)"), "tonnetz: after C Em, E goes on the other way round");
    check (findIdea (ideas, { 1, ChordQuality::Minor }, "slide (S)"), "tonnetz: after C, C#m is named the slide");
    check (findIdea (ideas, { 8, ChordQuality::Minor }, "hexatonic pole (H)"), "tonnetz: after C, Abm is named the hexatonic pole");
}

static void testChordSuggest()
{
    const Key cMajor { 0, false }, aMinor { 9, true }, dMinor { 2, true }, fMajor { 5, false };
    auto chords = [] (const char* text) { return parseProgression (text, Key {}); };
    auto same = [] (const Key& a, const Key& b) { return a.tonic == b.tonic && a.minor == b.minor; };

    // Names spelled for the key: flats for borrowed chords, sharps for a diminished chord leading up a half step.
    checkEq (chordNameInKey ({ 10, ChordQuality::Minor }, cMajor), std::string ("Bbm"), "spelling: Bbm in C");
    checkEq (chordNameInKey ({ 8, ChordQuality::Major }, cMajor), std::string ("Ab"), "spelling: Ab (bVI) in C");
    checkEq (chordNameInKey ({ 8, ChordQuality::Diminished7 }, cMajor), std::string ("G#dim7"), "spelling: G#dim7 into Am in C");
    checkEq (chordNameInKey ({ 1, ChordQuality::Diminished7 }, cMajor), std::string ("C#dim7"), "spelling: C#dim7 into Dm in C");
    checkEq (chordNameInKey ({ 8, ChordQuality::Diminished7 }, fMajor), std::string ("G#dim7"), "spelling: G#dim7 into Am in F");
    checkEq (chordNameInKey ({ 1, ChordQuality::Diminished7 }, dMinor), std::string ("C#dim7"), "spelling: C#dim7 in D minor");

    // The key.
    check (same (guessKeys (chords ("C G Am F")).front().key, cMajor), "C G Am F is in C major");
    check (same (guessKeys (chords ("Am Dm E7 Am")).front().key, aMinor), "Am Dm E7 Am is in A minor");
    const auto phrygian = guessKeys (chords ("Am F Gm")).front().key;
    check (same (phrygian, dMinor) || same (phrygian, fMajor), "Am F Gm is in D minor or F major");
    check (same (guessKeys (chords ("Am F Gm C")).front().key, fMajor), "Am F Gm C is in F major (Gm is not the V of C)");

    // Next chords: after a V7 the home chord comes first; after ii, V.
    checkEq (nextChordIdeas (chords ("C Am F G7"), cMajor).front().chord.root, 0, "after G7 in C: C first");
    checkEq (nextChordIdeas (chords ("Dm7"), cMajor).front().chord.root, 7, "after Dm7 in C: G first");
    const auto ideas = nextChordIdeas (chords ("Am F Gm"), dMinor);
    check (! ideas.empty() && ! ideas.front().reason.empty(), "ideas have a reason");
    check (std::none_of (ideas.begin(), ideas.end(), [] (const ChordIdea& i) { return i.chord == Chord { 7, ChordQuality::Minor }; }),
           "the last chord is never suggested again");
    checkEq (nextChordIdeas ({}, cMajor).front().chord, (Chord { 0, ChordQuality::Major }), "nothing yet: start at home");

    // Shuffle: one chord per root, other chords than the round before, always from the ideas.
    const auto first = pickIdeas (ideas, 4, 0), second = pickIdeas (ideas, 4, 1);
    checkEq ((int) first.size(), 4, "four ideas shown");
    checkEq ((int) second.size(), 4, "four ideas after shuffle");
    for (const auto* shown : { &first, &second })
    {
        std::set<int> roots;
        for (auto& i : *shown) roots.insert (i.chord.root);
        checkEq (roots.size(), shown->size(), "one idea per root");
    }
    check (std::none_of (second.begin(), second.end(), [&] (const ChordIdea& s)
           { return std::any_of (first.begin(), first.end(), [&] (const ChordIdea& f) { return f.chord == s.chord; }); }),
           "shuffle shows other chords");
    const auto spicy = pickIdeas (ideas, 4, 1, 1.0);
    check (std::none_of (spicy.begin(), spicy.end(), [&] (const ChordIdea& s)
           { return std::any_of (first.begin(), first.end(), [&] (const ChordIdea& f) { return f.chord.root == s.chord.root; }); }),
           "a spicy shuffle shows other roots");
    check (pickIdeas (ideas, 4, 5).size() == 4 && pickIdeas (ideas, 4, 5)[0].chord == pickIdeas (ideas, 4, 5)[0].chord,
           "the same round gives the same chords");

    // Spice: Shuffle gets more colourful; Recommend itself (round 0) stays the safe best.
    auto colourful = [&] (double spice)   // cards with some colour in 10 shuffles (40 cards)
    {
        int n = 0;
        for (unsigned r = 1; r <= 10; ++r)
            for (auto& i : pickIdeas (ideas, 4, r, spice)) n += i.colour > 0 ? 1 : 0;
        return n;
    };
    std::printf ("  spice: colourful cards in 40: %d at 0%%, %d at 50%%, %d at 100%%\n", colourful (0.0), colourful (0.5), colourful (1.0));
    check (colourful (1.0) > colourful (0.0) + 10, "more spice = more colourful shuffles");
    check (colourful (0.0) < 20, "no spice = mostly plain chords");
    for (auto& i : pickIdeas (ideas, 4, 0, 1.0))
        checkEq (i.colour, 0, "Recommend shows plain chords at any spice");

    // Scales.
    checkEq (scalesForChord ({ 9, ChordQuality::Minor }, dMinor).front().name, std::string ("A Phrygian"), "Am in D minor: A Phrygian");
    checkEq (scalesForChord ({ 9, ChordQuality::Dominant7 }, dMinor).front().name, std::string ("A Phrygian dominant"), "A7 in D minor");
    checkEq (scalesForChord ({ 7, ChordQuality::Dominant7 }, cMajor).front().name, std::string ("G Mixolydian"), "G7 in C: Mixolydian");
    checkEq (scalesForChord ({ 2, ChordQuality::Minor7 }, cMajor).front().name, std::string ("D Dorian"), "Dm7 in C: Dorian");
    checkEq (scalesForKey (dMinor).back().name, std::string ("D minor pentatonic"), "D minor pentatonic");
}

static void testTimedProgression()
{
    Key c { 0, false };
    auto beatsOf = [&] (const std::string& text)
    {
        std::string s;
        for (auto& tc : parseTimedProgression (text, c))
            s += tc.chord.name() + ":" + std::to_string ((int) std::lround (tc.beats * 100)) + " ";
        return s;
    };
    checkEq (beatsOf ("C G Am F"), std::string ("C:400 G:400 Am:400 F:400 "), "no lengths: one bar each");
    checkEq (beatsOf ("C:2 G:2 Am F:8"), std::string ("C:200 G:200 Am:400 F:800 "), "typed lengths");
    checkEq (beatsOf ("| C G | Am | F |"), std::string ("C:200 G:200 Am:400 F:400 "), "two chords in a bar share it");
    checkEq (beatsOf ("|C:3 G|Am7 D7 G|"), std::string ("C:300 G:100 Am7:133 D7:133 G:133 "), "bar: typed length first, the rest shares");
    checkEq (beatsOf ("I-V:2 vi:1.5"), std::string ("C:200 G:200 Am:150 "), "length on a dashed word and a numeral");
    checkEq (beatsOf ("C-7:2 F7"), std::string ("Cm7:200 F7:400 "), "C-7 with a length");

    std::string err;
    check (parseTimedProgression ("C:x G", c, &err).empty() && err.find ("C:x") != std::string::npos, "bad length is an error");
    check (parseTimedProgression ("C:0", c).empty(), "zero length is an error");
    check (parseTimedProgression ("I V xyz", c, &err).empty() && ! err.empty(), "bad chord is an error");

    // Back to text: typed names are kept, 4 beats is not written.
    checkEq (progressionToText (parseTimedProgression ("vi:1.5 IV Cmaj7:2", c), false), std::string ("vi:1.5 IV Cmaj7:2"), "text round trip");
    checkEq (progressionToText (parseTimedProgression ("| C G | F |", c), false), std::string ("C:2 G:2 F"), "bars written as lengths");
    auto subs = toTimed ({ Chord { 1, ChordQuality::Dominant7 } }, 2.25);
    checkEq (progressionToText (subs, true), std::string ("Db7:2.25"), "engine chord written by name");
}

static void testVoicings()
{
    Instrument g;
    VoicingOptions opt;
    auto cMajor = findVoicings ({ 0, ChordQuality::Major }, g, opt);
    check (! cMajor.empty(), "C major voicings found");

    bool openC = false;
    for (auto& v : cMajor)
        if (voicingToText (v) == "x32010") openC = true;
    check (openC, "open C shape x32010 is found");

    for (auto& v : cMajor)
    {
        check (v.span() <= opt.maxSpan, "span within limit");
        auto notes = v.notes (g);
        check (! notes.empty() && pitchClassOf (notes.front()) == 0, "root in bass");
    }

    Instrument eight;
    eight.setNumStrings (8);
    auto g7 = findVoicings ({ 7, ChordQuality::Dominant7 }, eight, opt);
    check (! g7.empty(), "G7 voicings on 8-string");

    Key c { 0, false };
    // Easy first (Reharm Lab): the open chord, then the usual barre shapes. Also in a row next to a barre chord.
    {
        auto easy = VoicingOptions {};
        easy.easyFirst = true;
        easy.maxFret = 10;
        for (const auto& [name, shape] : std::vector<std::pair<const char*, const char*>> {
                 { "C", "x32010" }, { "G", "320003" }, { "Am", "x02210" }, { "F", "133211" }, { "Bm", "x24432" }, { "G7", "320001" }, { "C/E", "032013" } })
            checkEq (voicingToText (findVoicings (parseTimedProgression (name, c).front().chord, g, easy, 1).front()), std::string (shape), std::string ("easy first: ") + name);
        std::string row;
        std::vector<Chord> chords;
        for (const auto& tc : parseTimedProgression ("C Fm7 Bb7 C", c)) chords.push_back (tc.chord);
        for (const auto& v : voiceLead (chords, g, easy, 3)) row += voicingToText (v) + " ";
        checkEq (row, std::string ("x32010 131111 x13131 x32010 "), "easy first: open chords stay open next to barre chords");

        std::vector<Voicing> list { { { 8, 8, 9, 10, 10, 8 } }, { { 0, 2, 2, 2, 0, kMuted } }, { { 5, 5, 6, 7, kMuted, kMuted } } };
        std::stable_sort (list.begin(), list.end(), easierToPlay);
        checkEq (voicingToText (list.front()), std::string ("x02220"), "chord shapes: the open chord first");
    }
    // Commas inside ( ), and notes without a chord name.
    {
        checkEq (progressionToText (parseTimedProgression ("C(b9,no3), G7(b9,b13):2 Am", c), false), std::string ("C(b9,no3) G7(b9,b13):2 Am"), "a comma in a chord name");
        const auto own = parseTimedProgression ("C.E.F#:2 G.B Am", c);
        checkEq ((int) own.size(), 3, "notes with dots are one chord");
        if (own.size() == 3)
        {
            check (own[0].chord.root == 0 && own[0].chord.intervals() == std::vector<int> { 0, 4, 6 } && own[0].beats == 2.0, "C.E.F#: its notes");
            checkEq (own[0].chord.name(), std::string ("C.E.F#"), "its name");
            checkEq (romanLabel (own[1].chord, c), std::string ("V"), "its degree");
            check (! findVoicings (own[0].chord, g, VoicingOptions {}, 4).empty(), "it has shapes");
        }
        for (const char* bad : { "C.", "C.X", "C..E", "C.C" }) check (parseTimedProgression (bad, c).empty(), "not notes with dots");
    }
    // A chord entered on the neck: the better shape at the same place.
    {
        auto entered = [&] (const char* name, std::vector<int> highToLow)
        {
            return voicingToText (bestFingering (parseTimedProgression (name, c).front().chord, { highToLow }, g));
        };
        const int x = kMuted;
        checkEq (entered ("C", { x, 1, 0, 2, 3, x }), std::string ("x32010"), "entered: a part of the open C becomes the whole one");
        checkEq (entered ("C", { x, 5, 5, 5, 3, x }), std::string ("x35553"), "entered: a part of a barre C becomes the whole one, at the same place");
        checkEq (entered ("C", { 8, 8, 9, 10, 10, 8 }), std::string ("8(10)(10)988"), "entered: a usual shape stays");
        const auto far = bestFingering (parseTimedProgression ("C", c).front().chord, { { x, x, x, 10, 7, x } }, g);
        check (playsChord (far, parseTimedProgression ("C", c).front().chord, g) && far.lowestFrettedFret() >= 5 && far.highestFret() <= 12,
               "entered: notes missing -> a complete chord near them (" + voicingToText (far) + ")");
    }

    auto led = voiceLead (parseProgression ("ii7 V7 Imaj7", c), g, opt);
    checkEq ((int) led.size(), 3, "voice leading returns one voicing per chord");
}

static void testGuitarPro3()
{
    Instrument g;
    Phrase p;
    p.lengthBeats = 8.0;
    auto add = [&] (int s, int f, double start, double len, Technique t = Technique::Normal)
    {
        NoteEvent n; n.string = s; n.fret = f; n.start = start; n.length = len; n.technique = t;
        p.notes.push_back (n);
    };
    add (5, 0, 0.0, 0.5);
    add (3, 5, 0.5, 0.5);
    add (3, 7, 1.0, 0.5, Technique::HammerOn);
    add (2, 7, 2.0, 2.0);
    p.notes.back().bend = makeBend (BendPreset::Bend, 2.0);
    add (1, 5, 4.0, 1.0); add (0, 5, 4.0, 1.0);             // a two-note chord
    add (4, 3, 5.0 + 1.0 / 3.0, 1.0 / 3.0);                 // a triplet note
    p.sort();

    const auto f = phraseToGuitarPro3 (p, g, {});

    // A small reader, the way Guitar Pro reads the file.
    size_t at = 0;
    bool ok = true;
    auto u8 = [&] { if (at >= f.size()) { ok = false; return 0; } return (int) (unsigned char) f[at++]; };
    auto i8 = [&] { return (int) (signed char) u8(); };
    auto i32 = [&] { int v = 0; for (int k = 0; k < 4; ++k) v |= u8() << (8 * k); return v; };
    auto skip = [&] (size_t n) { at += n; if (at > f.size()) ok = false; };

    const int vlen = u8();
    check (vlen == 24 && f.compare (1, 24, "FICHIER GUITAR PRO v3.00") == 0, "gp3: version string");
    at = 31;
    for (int k = 0; k < 8; ++k) { const int len = i32(); skip ((size_t) len); }   // info strings
    const int notice = i32();
    check (notice == 0, "gp3: no notice lines");
    u8(); const int tempo = i32(); i32();
    checkEq (tempo, 120, "gp3: tempo");
    skip (64 * 12);
    const int measures = i32(), tracks = i32();
    check (measures == 2 && tracks == 1, "gp3: 2 measures, 1 track");
    for (int m = 0; m < measures; ++m) { const int fl = u8(); if (fl & 1) i8(); if (fl & 2) i8(); }
    u8(); skip (41); const int strings = i32();
    checkEq (strings, 6, "gp3: 6 strings");
    std::vector<int> tuning;
    for (int k = 0; k < 7; ++k) tuning.push_back (i32());
    check (tuning[0] == 64 && tuning[5] == 40 && tuning[6] == 0, "gp3: tuning, highest string first");
    i32(); i32(); i32(); const int frets = i32(); i32(); skip (4);
    checkEq (frets, 24, "gp3: 24 frets");

    int hammers = 0, bends = 0, chordBeats = 0, wrongBars = 0;
    for (int m = 0; m < measures && ok; ++m)
    {
        const int beats = i32();
        double length = 0.0;
        for (int b = 0; b < beats && ok; ++b)
        {
            const int fl = u8();
            if (fl & 0x40) u8();
            const int code = i8();
            double beatsLong = 4.0 / std::pow (2.0, code + 2);   // -2 = whole (4 beats) ... 2 = 16th
            if (fl & 0x01) beatsLong *= 1.5;
            if (fl & 0x20) { const int t = i32(); beatsLong *= 2.0 / t; }
            if (fl & 0x08) u8();
            length += beatsLong;
            const int sf = u8();
            int count = 0;
            for (int s = 1; s <= 7; ++s)
                if (sf & (1 << (7 - s)))
                {
                    ++count;
                    const int nf = u8();
                    if (nf & 0x20) u8();
                    if (nf & 0x20) i8();
                    if (nf & 0x08)
                    {
                        const int ef = u8();
                        if (ef & 0x02) ++hammers;
                        if (ef & 0x01)
                        {
                            ++bends;
                            i8(); i32();
                            const int points = i32();
                            for (int q = 0; q < points; ++q) { i32(); i32(); u8(); }
                        }
                    }
                }
            if (count == 2) ++chordBeats;
        }
        if (std::abs (length - 4.0) > 1e-6) ++wrongBars;
    }
    const int end = i32();
    check (ok && end == 0 && at == f.size(), "gp3: the whole file reads back to its exact end");
    checkEq (wrongBars, 0, "gp3: every bar is exactly 4 beats");
    check (hammers == 1 && bends >= 1 && chordBeats >= 1, "gp3: hammer-on, bend and the two-note chord are there");
}

static void testChordTimeline()
{
    Instrument g;
    Phrase p;
    p.lengthBeats = 16.0;
    auto strum = [&] (const char* shape, double beat)
    {
        Voicing v { std::vector<int> (6, kMuted) };
        for (int i = 0; i < 6; ++i) v.frets[(size_t) (5 - i)] = shape[i] == 'x' ? kMuted : shape[i] - '0';
        p.addChord (v, beat, 4.0, 90, true, 15.0, 120.0);
    };
    strum ("x02210", 0.0);   // Am
    strum ("xx3211", 4.0);   // F
    strum ("x32010", 8.0);   // C
    // Bar 4: G as an arpeggio, one note per 8th, letting ring
    const int g6[] = { 3, 2, 0, 0, 0, 3 };
    for (int i = 0; i < 6; ++i)
    {
        NoteEvent n;
        n.string = 5 - i; n.fret = g6[i]; n.start = 12.0 + i * 0.5; n.length = 0.5; n.letRing = true;
        p.notes.push_back (n);
    }
    p.sort();

    const auto spans = chordTimeline (p, g);
    std::string names;
    for (const auto& s : spans) names += s.name + " ";
    checkEq (names, std::string ("Am F C G "), "chord timeline: strummed chords and an arpeggio (got " + names + ")");
    check (spans.size() == 4 && spans[1].start == 4.0 && spans[3].end == 16.0, "chord timeline: chords start and end on their bars");
    checkEq (chordsForReharm (spans), std::string ("Am F C G"), "chord timeline: line for the Reharm Lab");
    {
        std::vector<ChordSpan> uneven { { 0, 2, "Am", {} }, { 2, 4, "Am7", {} }, { 4, 6, "F", {} }, { 6, 8, "F", {} }, { 8, 9.5, "G", {} } };
        checkEq (chordsForReharm (uneven), std::string ("Am:2 Am7:2 F G:1.5"), "chord timeline: lengths for the Reharm Lab");
    }

    // A single-note melody has no chords.
    Phrase melody;
    for (int i = 0; i < 8; ++i) { NoteEvent n; n.string = 1; n.fret = i % 3 * 2; n.start = i * 0.5; n.length = 0.5; melody.notes.push_back (n); }
    check (chordTimeline (melody, g).empty(), "chord timeline: a melody gives no chords");

    // Exports carry the chord names.
    TabExportInfo info;
    const auto text = phraseToTextTab (p, g, info);
    check (text.find ("Am") != std::string::npos && text.find ("\n  1") != std::string::npos, "text tab: chord names line");
    const auto xml = phraseToMusicXml (p, g, info);
    check (xml.find ("<root-step>A</root-step></root><kind text=\"m\">minor</kind>") != std::string::npos, "musicxml: Am chord symbol");
    check (phraseToPdf (p, g, info).find ("(Am) Tj") != std::string::npos, "pdf: chord names");
}

static void testEarTraining()
{
    Trainer t (11);
    Instrument g;
    t.setInstrument (g);
    QuizFocus f;
    f.strings.assign (6, true);
    f.minFret = 0;
    f.maxFret = 12;
    t.setFocus (f);

    for (int i = 0; i < 30; ++i)
    {
        const auto q = t.next (QuizMode::EarInterval);
        const int d = q.shown.size() == 2 ? g.noteAt (q.shown[1]) - g.noteAt (q.shown[0]) : -1;
        check (d >= 1 && d <= 12 && d == q.interval && ! q.playTogether, "ear interval: two notes, low then high, up to an octave");
        check (t.answerInterval (q, q.interval % 12, 1.0), "ear interval: the right answer counts (octave = button 0)");
    }

    int seen = 0;
    for (int i = 0; i < 40; ++i)
    {
        const auto q = t.next (QuizMode::EarChord);
        std::set<int> heard, wanted;
        for (auto p : q.shown) heard.insert (pitchClassOf (g.noteAt (p)));
        for (auto pc : q.chord.pitchClasses()) wanted.insert (pc);
        bool inside = true;
        for (int pc : heard) inside = inside && wanted.count (pc) > 0;
        check (q.shown.size() >= 3 && inside && q.playTogether, "ear chord: a real shape, only chord notes, strummed");
        check (pitchClassOf (g.noteAt (q.shown.back())) == q.chord.root || q.shown.size() < 3, "ear chord: the lowest note is the root");
        check (t.answerChordQuality (q, q.chord.quality, 1.0), "ear chord: the right type counts");
        check (! t.answerChordQuality (q, q.chord.quality == ChordQuality::Major ? ChordQuality::Minor : ChordQuality::Major, 1.0),
               "ear chord: a wrong type does not count");
        seen += (int) heard.size();
    }

    // Ear chord: only the ticked ways of playing are asked; nothing ticked = top to bottom.
    {
        auto f = t.focus();
        std::set<ChordStrum> ways;
        f.chordTogether = false; f.chordTopDown = false; f.chordBottomUp = true;
        t.setFocus (f);
        for (int i = 0; i < 20; ++i) ways.insert (t.next (QuizMode::EarChord).strum);
        check (ways == std::set<ChordStrum> { ChordStrum::BottomUp }, "ear chord: only bottom to top when only that is ticked");
        ways.clear();
        f.chordTogether = true; f.chordTopDown = true;
        t.setFocus (f);
        for (int i = 0; i < 60; ++i) ways.insert (t.next (QuizMode::EarChord).strum);
        check (ways.size() == 3, "ear chord: all ticked ways are asked");
        f.chordTogether = false; f.chordTopDown = false; f.chordBottomUp = false;
        t.setFocus (f);
        check (t.next (QuizMode::EarChord).strum == ChordStrum::TopDown, "ear chord: nothing ticked plays top to bottom");
        f.chordTopDown = true;
        t.setFocus (f);
    }

    const auto q = t.next (QuizMode::EarPlayBack);
    check (q.shown.size() == 1 && t.answerPitchClass (q, q.targetPc, 1.0), "ear play-back: the played note name is the answer");
    check (isEarQuiz (QuizMode::EarChord) && ! isEarQuiz (QuizMode::NameTheNote), "ear quizzes are marked");

    f.strings = { true, false, false, false, false, false };
    f.minFret = f.maxFret = kNumFrets;
    t.setFocus (f);
    const auto high = t.next (QuizMode::EarInterval);
    check (high.shown.size() == 2 && high.shown.back() == FretPos { 0, kNumFrets }
           && g.isValid (high.shown.front()) && high.interval >= 1 && high.interval <= 12
           && high.interval == g.noteAt (high.shown.back()) - g.noteAt (high.shown.front()),
           "ear interval at the highest fret still has two different pitches");
}

static void testTrainer()
{
    Trainer t (7);
    Instrument g;
    t.setInstrument (g);

    QuizFocus f;
    f.strings = { false, false, true, false, false, false }; // only the G string
    f.minFret = 0; f.maxFret = 12;
    t.setFocus (f);

    auto q = t.next (QuizMode::NameTheNote);
    check (q.shown.size() == 1 && q.shown[0].string == 2, "question uses the chosen string");

    check (t.answerPitchClass (q, q.targetPc, 1.0), "right answer is right");
    checkEq (t.streak(), 1, "streak counts");

    auto find = t.next (QuizMode::FindTheNote);
    auto correct = t.correctPositions (find);
    check (t.answerPositions (find, correct, 2.0), "clicking all correct spots passes");

    auto saved = t.serialise();
    Trainer t2;
    t2.deserialise (saved);
    checkEq (t2.totalAsked(), t.totalAsked(), "stats survive save/load");
}

static void testMidi()
{
    Instrument g;
    MidiSettings s;
    s.bendRange = 12;

    Phrase p;
    p.lengthBeats = 4;

    NoteEvent bent;
    bent.string = 1; bent.fret = 15; bent.start = 0; bent.length = 2;
    bent.bend = makeBend (BendPreset::Bend, 2.0);
    p.add (bent);

    NoteEvent hammer;
    hammer.string = 1; hammer.fret = 17; hammer.start = 2; hammer.length = 1;
    hammer.technique = Technique::HammerOn;
    p.add (hammer);

    auto events = renderPhrase (p, g, s, 120);

    int onCount = 0, bendCount = 0;
    bool rightChannel = true;
    for (auto& e : events)
    {
        const int status = e.data[0] & 0xF0, ch = (e.data[0] & 0x0F) + 1;
        if (status == 0x90) { ++onCount; if (ch != 3) rightChannel = false; }
        if (status == 0xE0) ++bendCount;
    }
    checkEq (onCount, 2, "two note-ons");
    check (rightChannel, "B string (index 1) plays on channel 3");
    check (bendCount > 5, "bend makes many pitch bend messages");

    checkEq (pitchBendValue (0, 12), 8192, "no bend = centre");
    checkEq (pitchBendValue (12, 12), 16383, "full bend clamps to max");
    checkEq (pitchBendValue (-12, 12), 0, "full down = 0");

    // Legato: hammer-on starts before the bent note ends.
    double bentOff = -1, hammerOn = -1;
    for (auto& e : events)
    {
        if ((e.data[0] & 0xF0) == 0x80 && e.data[1] == 59 + 15) bentOff = e.beat;
        if ((e.data[0] & 0xF0) == 0x90 && e.data[1] == 59 + 17) hammerOn = e.beat;
    }
    check (hammerOn >= 0 && bentOff > hammerOn, "legato overlap: next note-on before previous note-off");

    // A slide into its own target note: one pick, the pitch glides there and stays (re-picked only when asked).
    {
        Phrase sl;
        sl.lengthBeats = 4;
        NoteEvent a;
        a.string = 2; a.fret = 10; a.start = 0; a.length = 1;
        a.slide = SlideType::SlideTo; a.slideToFret = 12; a.slideStart = 0.5;
        sl.add (a);
        NoteEvent b;
        b.string = 2; b.fret = 12; b.start = 1; b.length = 1;
        sl.add (b);
        auto ons = [&]
        {
            int on = 0;
            bool reached = false;
            double off = -1.0;
            for (auto& e : renderPhrase (sl, g, s, 120))
            {
                const int status = e.data[0] & 0xF0;
                if (status == 0x90) ++on;
                if (status == 0x80) off = e.beat;
                if (status == 0xE0 && (e.data[1] | (e.data[2] << 7)) == pitchBendValue (2.0, s.bendRange)) reached = true;
            }
            return std::tuple { on, off, reached };
        };
        const auto [on1, off1, reached1] = ons();
        check (on1 == 1 && off1 >= 2.0 - 1e-9, "slide into its target: one note-on, it rings to the target's end");
        check (reached1, "slide into its target: the pitch reaches the target fret");
        sl.notes[0].slidePicked = true;
        const auto [on2, off2, reached2] = ons();
        checkEq (on2, 2, "slide with a re-picked target: two note-ons");
        {
            // The re-picked note sounds at its own fret: the bend is back at the middle after its note-on.
            int lastBend = 8192;
            for (const auto& e : renderPhrase (sl, g, s, 120.0))
                if ((e.data[0] & 0xF0) == 0xE0 && e.beat <= 1.5) lastBend = e.data[1] | (e.data[2] << 7);
            checkEq (lastBend, 8192, "slide with a re-picked target: the new note is not left bent");
        }
        Phrase back = phraseFromText (phraseToText (sl));
        check (back.notes[0].slidePicked && ! back.notes[1].slidePicked, "slide: re-pick is saved");

        // 10 slid up to 12, then a pull-off back to 10: the slide's note-off (same MIDI note) must not stop the 10.
        sl.notes[0].slidePicked = false;
        NoteEvent c;
        c.string = 2; c.fret = 10; c.start = 2; c.length = 1; c.technique = Technique::PullOff;
        sl.add (c);
        const int ten = soundingNote (c, g);
        double pulledOn = -1.0, firstOff = -1.0;   // the first note-off after the pull-off's note-on
        for (const auto& e : renderPhrase (sl, g, s, 120.0))
            if (e.data[1] == ten && (e.data[0] & 0xF0) == 0x90 && e.beat == 2.0) pulledOn = e.beat;
            else if (e.data[1] == ten && (e.data[0] & 0xF0) == 0x80 && pulledOn >= 0.0 && firstOff < 0.0) firstOff = e.beat;
        check (pulledOn == 2.0 && firstOff >= 3.0 - 1e-9, "pull-off to the slide's first note: it rings its full length");
    }

    // A strummed chord: written on one spot, heard strummed.
    {
        Phrase cp;
        cp.lengthBeats = 4;
        Voicing am { { 0, 1, 2, 2, 0, kMuted } };
        cp.addChord (am, 1.0, 2.0, 90, true, 20.0, 120.0);
        check (std::all_of (cp.notes.begin(), cp.notes.end(), [] (const NoteEvent& n) { return n.start == 1.0 && n.length == 2.0; }),
               "chord: every note written on the chord's spot, same length");
        std::vector<double> ons, offs;
        for (const auto& e : renderPhrase (cp, g, s, 120.0))
        {
            if ((e.data[0] & 0xF0) == 0x90) ons.push_back (e.beat);
            if ((e.data[0] & 0xF0) == 0x80) offs.push_back (e.beat);
        }
        std::sort (ons.begin(), ons.end());
        check (ons.size() == 5 && ons.front() == 1.0 && ons.back() > 1.03 && ons.back() < 1.05,
               "chord: heard strummed (20 ms over the 5 strings)");
        check (std::all_of (offs.begin(), offs.end(), [] (double b) { return std::abs (b - 3.0) < 1e-9; }), "chord: every note ends together");
        const auto back = phraseFromText (phraseToText (cp));
        check (back.notes.size() == 5 && back.notes.back().strumDelay > 0.0 && back.notes.back().start == 1.0, "chord: strum delay saved");
        // Saved before strum delays: the notes were written apart. They come back on one spot.
        const auto old = phraseFromText ("L 4 1\nN 4 0 1 2 90 0 0 0 0.5 3 0 0.4 5.5 0.3 0 0 0\nN 3 2 1.02 1.98 88 0 0 0 0.5 3 0 0.4 5.5 0.3 0 0 0\n");
        check (old.notes.size() == 2 && old.notes[0].start == 1.0 && old.notes[1].start == 1.0
               && std::abs (old.notes[1].strumDelay - 0.02) < 1e-9 && std::abs (old.notes[1].length - 2.0) < 1e-9,
               "chord: an older strummed chord is put back on one spot");

        // Up on one note of it: the whole chord strums from the high string and gets the sign; the slider keeps it up.
        auto lowest = [&] { int s = -1; double d = 0; for (auto& n : cp.notes) if (n.string > s) { s = n.string; d = n.strumDelay; } return d; };
        auto highest = [&] { int s = 99; double d = 0; for (auto& n : cp.notes) if (n.string < s) { s = n.string; d = n.strumDelay; } return d; };
        check (lowest() == 0.0 && highest() > 0.0, "strum: down = the low string first");
        strumChords (cp, { 0 }, 2, 20.0, 120.0);
        check (highest() == 0.0 && std::abs (lowest() - 0.04) < 1e-9, "strum: up = the high string first, 20 ms across");
        check (std::all_of (cp.notes.begin(), cp.notes.end(), [] (const NoteEvent& n) { return n.pick == 2; }), "strum: the whole chord gets the up sign");
        strumChords (cp, { 0 }, -1, 40.0, 120.0);
        check (highest() == 0.0 && std::abs (lowest() - 0.08) < 1e-9, "strum: a new strum time keeps the direction");
        strumChords (cp, { 0 }, -1, 0.0, 120.0);   // the slider dragged through 0 ms and back
        strumChords (cp, { 0 }, -1, 20.0, 120.0);
        check (highest() == 0.0 && std::abs (lowest() - 0.04) < 1e-9, "strum: through 0 ms and back, an up strum stays up");
        strumChords (cp, { 0 }, 0, 40.0, 120.0);
        check (lowest() == 0.0 && cp.notes[0].pick == 0, "strum: no sign = a down strum");
    }

    // The shortest length: a 64th; a triplet 8th note down to a triplet 64th (1/24 beat), as the sheet music writes it.
    {
        NoteEvent plain;
        plain.length = 1.0;
        check (std::abs (shortestLengthOf (plain, 4) - 0.0625) < 1e-12, "shortest: a plain note = a 64th");
        NoteEvent trip;
        trip.tuplet = 3; trip.tupletSpan = 1.0; trip.tupletFrom = 0.0; trip.length = 1.0 / 3.0;
        check (std::abs (shortestLengthOf (trip, 4) - 1.0 / 24.0) < 1e-12, "shortest: a triplet 8th = a triplet 64th");
    }

    // A drawn vibrato curve: a count of waves, each touching the curve; around = half of it each way; saved.
    {
        NoteEvent v;
        v.string = 0; v.fret = 5; v.start = 0.0; v.length = 2.0;
        v.vibrato = true;
        v.vibratoCycles = 3;
        v.vibratoCurve = { { 0.0, 1.0, 1 }, { 1.0, 1.0, 1 } };
        auto extent = [&v] (int& peaks)
        {
            double high = -9.0, low = 9.0, prev = 0.0, prevSlope = 0.0;
            peaks = 0;
            for (int k = 1; k <= 3000; ++k)
            {
                const double x = vibratoAt (v, k / 3000.0, 0.5);
                high = std::max (high, x);
                low = std::min (low, x);
                if (prevSlope > 0.0 && x - prev <= 0.0) ++peaks;
                prevSlope = x - prev;
                prev = x;
            }
            return std::pair { low, high };
        };
        int peaks = 0;
        auto [low, high] = extent (peaks);
        check (peaks == 3 && std::abs (high - 1.0) < 1e-3 && low > -1e-9, "vibrato curve: 3 waves, each up to the curve");
        check (std::abs (vibratoAt (v, 1.0, 0.5)) < 1e-9, "vibrato curve: ends on the note");
        v.vibratoShape = 1;
        std::tie (low, high) = extent (peaks);
        check (std::abs (high - 0.5) < 1e-3 && std::abs (low + 0.5) < 1e-3, "vibrato curve: around = half the width each way");
        v.vibratoShape = 2;
        std::tie (low, high) = extent (peaks);
        check (std::abs (low + 1.0) < 1e-3 && high < 1e-9, "vibrato curve: down = below the note");
        v.vibratoShape = 0;
        v.vibratoCurve = { { 0.0, 0.0, 1 }, { 1.0, 2.0, 1 } };   // growing: the 2nd wave's top is at half the note, width 1
        for (int wave : { 0, 1, 2 })
        {
            v.vibratoWave = wave;
            check (std::abs (vibratoAt (v, 0.5, 0.5) - 1.0) < 1e-9, "vibrato curve: smooth, triangle and square touch the curve");
        }
        Phrase vp;
        vp.lengthBeats = 4.0;
        vp.add (v);
        const auto back = phraseFromText (phraseToText (vp));
        check (back.notes.size() == 1 && back.notes[0].vibratoCurve.size() == 2 && back.notes[0].vibratoWave == 2
               && back.notes[0].vibratoCycles == 3 && std::abs (back.notes[0].vibratoCurve[1].semitones - 2.0) < 1e-9,
               "vibrato curve: saved");
    }

    // Vibrato up / around / down, tremolo picking, chained bends.
    {
        Phrase vp;
        vp.lengthBeats = 4;
        NoteEvent v;
        v.string = 1; v.fret = 7; v.start = 0; v.length = 2;
        v.vibrato = true; v.vibratoDepth = 2.0; v.vibratoDelay = 0.0;
        vp.add (v);
        auto bendRange = [&] (int shape)
        {
            vp.notes[0].vibratoShape = shape;
            int lo = 8192, hi = 8192;
            for (const auto& e : renderPhrase (vp, g, s, 120.0))
                if ((e.data[0] & 0xF0) == 0xE0) { const int b = e.data[1] | (e.data[2] << 7); lo = std::min (lo, b); hi = std::max (hi, b); }
            return std::pair { lo, hi };
        };
        const int whole = pitchBendValue (2.0, s.bendRange) - 8192;
        const auto up = bendRange (0), around = bendRange (1), down = bendRange (2);
        check (up.first >= 8192 && up.second > 8192 + whole * 0.9, "vibrato up: only above the note, a whole step wide");
        check (down.second <= 8192 && down.first < 8192 - whole * 0.9, "vibrato down: only below the note");
        check (around.first < 8192 - whole * 0.4 && around.second > 8192 + whole * 0.4 && around.second < 8192 + whole * 0.6,
               "vibrato around: half the width each way");
        for (int shape : { 0, 1, 2 })
            for (double hz : { 5.3, 4.7, 7.1 })
            {
                // Any speed: it ends on the note's own pitch (whole waves fit the note).
                vp.notes[0].vibratoShape = shape;
                vp.notes[0].vibratoRateHz = hz;
                int lastBend = 8192;
                for (const auto& e : renderPhrase (vp, g, s, 120.0))
                    if ((e.data[0] & 0xF0) == 0xE0 && e.beat < 2.0 - 1e-9) lastBend = e.data[1] | (e.data[2] << 7);
                check (std::abs (lastBend - 8192) < 60, "vibrato ends on the note's own pitch");
            }
        vp.notes[0].vibratoRateHz = 5.5;

        vp.notes[0].vibrato = false;
        vp.notes[0].tremolo = 4;
        int ons = 0;
        for (const auto& e : renderPhrase (vp, g, s, 120.0)) ons += (e.data[0] & 0xF0) == 0x90;
        checkEq (ons, 8, "tremolo 1/16 on a half note: 8 picks");
        check (phraseToMusicXml (vp, g, TabExportInfo {}).find ("<tremolo type=\"single\">2</tremolo>") != std::string::npos,
               "musicxml: tremolo 16ths on a half note = 2 slashes");

        vp.notes[0].vibratoShape = 2; vp.notes[0].vibratoPerBeat = 4.0;
        const auto back = phraseFromText (phraseToText (vp));
        check (back.notes[0].tremolo == 4 && back.notes[0].vibratoShape == 2 && back.notes[0].vibratoPerBeat == 4.0, "phrase: tremolo and vibrato kind saved");
        const auto old = phraseFromText ("L 4 0\nN 1 7 0 1 100 0 0 0 0.5 3 1 0.4 5.5 0.3 0 -1 0\n");
        check (old.notes.size() == 1 && old.notes[0].vibratoShape == 1 && std::abs (old.notes[0].vibratoDepth - 0.8) < 1e-9,
               "phrase: an older vibrato (0.4 each way) loads as 0.8 wide, around the note");

        NoteEvent chain = v;
        chain.vibrato = false;
        chain.bend = { { 0.0, 0.0 }, { 0.1, 2.0 }, { 0.3, 2.0 }, { 0.4, 1.0 }, { 0.6, 1.0 }, { 0.7, 1.5 }, { 1.0, 1.5 } };
        checkEq (noteTabText (chain), std::string ("7b2r1b1.5"), "tab: a chain of bend moves shows every move");
        chain.bend = makeBend (BendPreset::BendAndRelease, 2.0);
        checkEq (noteTabText (chain), std::string ("7b2r"), "tab: bend and release stays b2r");
        chain.bend = { { 0.0, 2.0 }, { 0.2, 0.0 }, { 0.5, 0.0 }, { 0.7, 2.0 }, { 1.0, 2.0 } };
        checkEq (noteTabText (chain), std::string ("7pb2rb2"), "tab: pre-bend, release, bend again");
    }

    auto setup = setupMessages (s, 6);
    check (setup.size() >= 6 * 7, "setup has RPN for every string");

    auto text = phraseToText (p);
    auto back = phraseFromText (text);
    checkEq ((int) back.notes.size(), 2, "phrase survives save/load");
    if (back.notes.size() == 2) checkEq ((int) back.notes[0].bend.size(), 3, "bend points saved");
}

// ---------------------------------------------------------------------------
// Tracking
// ---------------------------------------------------------------------------
namespace
{
    constexpr double kRate = 48000.0;

    // Guitar-like test tone: sawtooth (rich in harmonics) with a decay. freqAt(t) allows bends.
    template <typename FreqFn>
    std::vector<float> pluck (double seconds, FreqFn freqAt, double amp = 0.5, double decay = 1.5)
    {
        std::vector<float> out ((size_t) (seconds * kRate));
        double phase = 0.0;
        for (size_t i = 0; i < out.size(); ++i)
        {
            const double t = i / kRate;
            phase += freqAt (t) / kRate;
            phase -= std::floor (phase);
            out[i] = (float) ((2.0 * phase - 1.0) * amp * std::exp (-t * decay));
        }
        return out;
    }

    std::vector<float> silenceOf (double seconds) { return std::vector<float> ((size_t) (seconds * kRate), 0.0f); }

    void append (std::vector<float>& a, const std::vector<float>& b) { a.insert (a.end(), b.begin(), b.end()); }

    struct Captured { int offset; int status; int d1; int d2; };

    std::vector<Captured> runTracker (GuitarTracker& t, const std::vector<float>& audio)
    {
        std::vector<Captured> out;
        int base = 0;
        for (size_t pos = 0; pos < audio.size(); pos += 512)
        {
            const int n = (int) std::min<size_t> (512, audio.size() - pos);
            const float* chans[1] = { audio.data() + pos };
            t.process (chans, 1, n,
                       [&] (int off, uint8_t s, uint8_t a, uint8_t b) { out.push_back ({ base + off, s, a, b }); },
                       [] (const AnalysisFrame&) {});
            base += n;
        }
        return out;
    }

    int count (const std::vector<Captured>& ev, int statusHigh)
    {
        int c = 0;
        for (auto& e : ev) if ((e.status & 0xF0) == statusHigh && (statusHigh != 0x90 || e.d2 > 0)) ++c;
        return c;
    }
}

static void testPitchDetector()
{
    for (double hz : { 46.25, 82.41, 110.0, 196.0, 329.63, 1318.5 })
    {
        PitchDetector d;
        d.prepare (kRate, 40.0, 1500.0);
        auto audio = pluck (0.3, [hz] (double) { return hz; }, 0.5, 0.5);
        PitchDetector::Result last;
        d.process (audio.data(), (int) audio.size(), [&] (int, const PitchDetector::Result& r) { last = r; });
        const double centsOff = 1200.0 * std::log2 (last.hz / hz);
        check (std::abs (centsOff) < 10.0, "pitch of " + std::to_string (hz) + " Hz found within 10 cents (got "
                                             + std::to_string (last.hz) + ")");
    }

    checkEq ((int) std::lround (hzToMidi (440.0)), 69, "440 Hz = A4 = 69");
    check (std::abs (midiToHz (40) - 82.4069) < 0.01, "E2 = 82.41 Hz");
}

static void testTracker()
{
    Instrument g;
    Calibration cal;
    cal.valid = true;
    cal.noiseFloor = 0.001f;
    cal.softPeak = 0.05f;
    cal.hardPeak = 0.5f;

    TrackerSettings s;
    s.mode = TrackMode::Mono;
    s.monoInput = 0;

    // One plucked A2 (MIDI 45), then silence.
    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto audio = pluck (0.6, [] (double) { return 110.0; });
        append (audio, silenceOf (0.3));
        auto ev = runTracker (t, audio);

        checkEq (count (ev, 0x90), 1, "one pluck = one note-on");
        checkEq (count (ev, 0x80), 1, "silence = note-off");
        for (auto& e : ev)
            if ((e.status & 0xF0) == 0x90)
            {
                checkEq (e.d1, 45, "plucked note is A2 (45)");
                check (e.offset < (int) (0.06 * kRate), "note starts within 60 ms");
            }
    }

    // Pitch window (mono): a high E picked right after a low E is read sooner with 4 waves than with the classic
    // window (which must first fill with the new note), and still as the right note.
    {
        auto audio = pluck (0.4, [] (double) { return 82.41; });
        append (audio, pluck (0.4, [] (double) { return 329.63; }));
        auto startOfE4 = [&] (double waves)
        {
            TrackerSettings w = s;
            w.pitchWindow = waves;
            GuitarTracker t;
            t.prepare (kRate, 512, g, cal, w);
            for (const auto& e : runTracker (t, audio))
                if ((e.status & 0xF0) == 0x90 && e.d1 == 64) return (e.offset - 0.4 * kRate) / kRate;
            return -1.0;
        };
        const double classic = startOfE4 (0.0), fast = startOfE4 (4.0);
        check (classic > 0.0 && fast > 0.0, "pitch window: the high E is found with both windows");
        check (fast < classic - 0.008, "pitch window: 4 waves find the high E at least 8 ms sooner (classic "
                                       + std::to_string ((int) (classic * 1000)) + " ms, 4 waves " + std::to_string ((int) (fast * 1000)) + " ms)");
    }

    // A whole-step bend: pitch bend messages, no second note.
    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto audio = pluck (0.8, [] (double tm) { return tm < 0.2 ? 110.0 : 110.0 * std::pow (2.0, std::min (1.0, (tm - 0.2) / 0.3) * 2.0 / 12.0); }, 0.5, 0.8);
        auto ev = runTracker (t, audio);
        checkEq (count (ev, 0x90), 1, "a bend does not start new notes");
        check (count (ev, 0xE0) > 10, "a bend sends pitch bend");
    }

    // Hammer-on: sudden jump A2 -> B2 without a new pluck = second (legato) note.
    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto audio = pluck (0.7, [] (double tm) { return tm < 0.3 ? 110.0 : 123.47; }, 0.5, 0.8);
        auto ev = runTracker (t, audio);
        checkEq (count (ev, 0x90), 2, "hammer-on gives a second note");
        bool gotB2 = false;
        for (auto& e : ev) if ((e.status & 0xF0) == 0x90 && e.d1 == 47) gotB2 = true;
        check (gotB2, "hammer-on note is B2 (47)");
    }

    // An overtone heard for a moment (A3 for 20 ms inside a ringing A2 = 2 readings) is not a new note...
    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto audio = pluck (0.7, [] (double tm) { return tm >= 0.3 && tm < 0.32 ? 220.0 : 110.0; }, 0.5, 0.8);
        auto ev = runTracker (t, audio);
        checkEq (count (ev, 0x90), 1, "a short overtone blip inside a note starts no new note");
    }

    // ...but a real big jump (a tap from A2 to A3) still is.
    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto audio = pluck (0.7, [] (double tm) { return tm < 0.3 ? 110.0 : 220.0; }, 0.5, 0.8);
        auto ev = runTracker (t, audio);
        bool gotA3 = false;
        for (auto& e : ev) if ((e.status & 0xF0) == 0x90 && e.d1 == 57) gotA3 = true;
        check (gotA3, "a tap an octave up gives the new note A3 (57)");
    }

    // Hex mode: string index 1 (B string) on input channel 1 plays on MIDI channel 3.
    {
        TrackerSettings hs = s;
        hs.mode = TrackMode::Hex;
        GuitarTracker t;
        Calibration hc = cal;
        t.prepare (kRate, 512, g, hc, hs);

        auto b = pluck (0.4, [] (double) { return 246.94; }); // B3, open B string
        std::vector<std::vector<float>> chans (6, std::vector<float> (b.size(), 0.0f));
        chans[1] = b;

        std::vector<Captured> ev;
        for (size_t pos = 0; pos < b.size(); pos += 512)
        {
            const int n = (int) std::min<size_t> (512, b.size() - pos);
            const float* ptrs[6];
            for (int c = 0; c < 6; ++c) ptrs[c] = chans[(size_t) c].data() + pos;
            t.process (ptrs, 6, n, [&] (int off, uint8_t st, uint8_t a, uint8_t bb) { ev.push_back ({ off, st, a, bb }); },
                       [] (const AnalysisFrame&) {});
        }
        bool ok = false;
        for (auto& e : ev) if ((e.status & 0xF0) == 0x90 && (e.status & 0x0F) == 2 && e.d1 == 59) ok = true;
        check (ok, "hex: B string note on MIDI channel 3");
    }
}

static void testCalibration()
{
    Instrument g;
    CalibrationSession cs;
    cs.start (g, false, 1);
    const double hop = 0.005;
    const AnalysisFrame quiet { 0, 0.0f, 0.0f, 0.0004f, 0.0005f };
    // The player presses Listen, the strings are quiet for a moment, then the note comes.
    auto listen = [&] { cs.listen(); for (int i = 0; i < 3; ++i) cs.feed (quiet, hop); };
    auto play = [&] (double midi, int frames = 300)
    {
        for (int i = 0; i < frames && cs.isListening(); ++i)
            cs.feed ({ 0, (float) midiToHz (midi), 0.97f, 0.1f, 0.3f }, hop);
    };

    // Nothing happens before Listen is pressed.
    for (int i = 0; i < 700; ++i) cs.feed ({ 0, 0.0f, 0.0f, 0.0005f, 0.001f }, hop);
    check (cs.step() == CalibrationSession::Step::Silence && cs.phase() == CalibrationSession::Phase::Ready,
           "calibration waits for Listen");

    // Silence
    cs.listen();
    for (int i = 0; i < 700 && cs.step() == CalibrationSession::Step::Silence; ++i)
        cs.feed ({ 0, 0.0f, 0.0f, 0.0005f, 0.001f }, hop);
    check (cs.step() == CalibrationSession::Step::OpenString, "silence step finishes");
    check (cs.phase() == CalibrationSession::Phase::Ready, "after OK the next item waits for Listen");

    // A note that still rings from before is not taken: only a new pick attack counts.
    {
        const double ringing = cs.expectedNote() + 5.0; // the wrong note, still sounding when Listen is pressed
        cs.listen();
        for (int i = 0; i < 300; ++i) cs.feed ({ 0, (float) midiToHz (ringing), 0.97f, 0.1f, 0.3f * std::pow (0.995f, (float) i) }, hop);
        check (cs.isListening() && cs.step() == CalibrationSession::Step::OpenString && cs.status().find ("That") == std::string::npos,
               "a note still ringing after Listen is ignored");
        cs.stop();
    }

    // Open strings: play every string 10 cents flat.
    int guard = 0;
    while (cs.step() == CalibrationSession::Step::OpenString && guard++ < 20)
    {
        listen();
        play (cs.expectedNote() - 0.10);
    }
    check (cs.step() == CalibrationSession::Step::TwelfthFret, "all open strings measured");
    check (std::abs (cs.result().strings[5].centsOffset + 10.0) < 1.0, "low E measured as 10 cents flat");

    // Back: the high E is forgotten and measured again, 20 cents flat this time.
    cs.back();
    check (cs.step() == CalibrationSession::Step::OpenString && cs.currentString() == 0 && ! cs.result().strings[0].measured,
           "Back returns to the item before and forgets its result");
    check (cs.result().strings[5].measured, "Back keeps the items before it");
    listen();
    play (cs.expectedNote() - 0.20);
    check (cs.step() == CalibrationSession::Step::TwelfthFret && std::abs (cs.result().strings[0].centsOffset + 20.0) < 1.0,
           "the item is measured again after Back");

    // 12th fret, low string: play it 80 cents sharp -> needs a decision.
    {
        listen();
        play (cs.expectedNote() + 0.8);
        check (cs.waitingForUser(), "badly out-of-tune note asks the player");
        cs.skip();
    }

    // 12th fret on the high E, in tune -> accepted, next step.
    {
        const int before = cs.stepNumber();
        listen();
        play (64 + 12); // correct: high E 12th fret
        check (cs.stepNumber() == before + 1, "12th fret on the high string accepted");
    }

    // Nothing played for more than 10 seconds: back to Ready.
    {
        cs.listen();
        for (int i = 0; i < 2200; ++i) cs.feed (quiet, hop);
        check (! cs.isListening() && cs.status().find ("Nothing clear") != std::string::npos, "listening stops after 10 s of nothing");
    }

    // Soft and hard: 4 plucks each.
    auto hits = [&] (float peak)
    {
        listen();
        for (int h = 0; h < 4; ++h)
        {
            for (int i = 0; i < 20; ++i) cs.feed ({ 0, 196.0f, 0.95f, peak * 0.5f, i < 3 ? peak : peak * 0.4f }, hop);
            for (int i = 0; i < 20; ++i) cs.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop);
        }
    };
    hits (0.04f);
    check (cs.step() == CalibrationSession::Step::Hard, "soft step done after 4 plucks");
    hits (0.5f);
    check (cs.finished(), "calibration finished");
    check (cs.result().valid, "result is valid");
    check (cs.result().velocityFromPeak (0.04f) < 45 && cs.result().velocityFromPeak (0.5f) > 100, "velocity follows soft/hard");

    Calibration copy;
    copy.deserialise (cs.result().serialise());
    check (copy.valid && std::abs (copy.strings[5].centsOffset - cs.result().strings[5].centsOffset) < 0.01,
           "calibration survives save/load");
}

// ---------------------------------------------------------------------------
// Full calibration: spectrum, every note, chords
// ---------------------------------------------------------------------------
namespace
{
    // Several sawtooth notes together (a strummed chord), decaying.
    std::vector<float> chordAudio (const std::vector<int>& notes, double seconds, double amp = 0.15)
    {
        std::vector<float> out ((size_t) (seconds * kRate), 0.0f);
        for (int n : notes)
        {
            const double hz = midiToHz (n);
            double phase = 0.0;
            for (size_t i = 0; i < out.size(); ++i)
            {
                phase += hz / kRate;
                phase -= std::floor (phase);
                out[i] += (float) ((2.0 * phase - 1.0) * amp * std::exp (-(i / kRate) * 1.2));
            }
        }
        return out;
    }

    // Runs a tracker with features on and returns the frames that carry features.
    std::vector<AnalysisFrame> featureFrames (const Instrument& g, const std::vector<float>& audio)
    {
        Calibration none;
        TrackerSettings fs;
        fs.mode = TrackMode::Mono;
        fs.monoInput = 0;
        fs.features = true;
        GuitarTracker t;
        t.prepare (kRate, 512, g, none, fs);

        std::vector<AnalysisFrame> frames;
        for (size_t pos = 0; pos < audio.size(); pos += 512)
        {
            const int n = (int) std::min<size_t> (512, audio.size() - pos);
            const float* chans[1] = { audio.data() + pos };
            t.process (chans, 1, n, [] (int, uint8_t, uint8_t, uint8_t) {},
                       [&] (const AnalysisFrame& f) { if (f.hasFeatures) frames.push_back (f); });
        }
        return frames;
    }
}

static void testSpectrum()
{
    constexpr double rate = 24000.0;
    std::vector<float> triad (4096, 0.0f);
    for (int n : { 48, 52, 55 }) // C3 E3 G3
    {
        double phase = 0.0;
        for (auto& s : triad)
        {
            phase += midiToHz (n) / rate;
            phase -= std::floor (phase);
            s += (float) (2.0 * phase - 1.0) * 0.2f;
        }
    }

    Spectrum spec;
    spec.prepare (4096);
    spec.compute (triad.data());
    const auto c = spec.chroma (rate, 0.0);

    std::vector<int> order (12);
    for (int i = 0; i < 12; ++i) order[(size_t) i] = i;
    std::sort (order.begin(), order.end(), [&] (int a, int b) { return c[(size_t) a] > c[(size_t) b]; });
    std::vector<int> top { order[0], order[1], order[2] };
    std::sort (top.begin(), top.end());
    check (top == std::vector<int> ({ 0, 4, 7 }), "C major chord: strongest note names are C, E, G");

    // Tone colour: a sawtooth has strong harmonics, a sine has none.
    std::vector<float> saw (2048), sine (2048);
    double ph = 0.0;
    for (size_t i = 0; i < saw.size(); ++i)
    {
        ph += 220.0 / rate; ph -= std::floor (ph);
        saw[i]  = (float) (2.0 * ph - 1.0);
        sine[i] = (float) std::sin (2.0 * 3.14159265358979 * 220.0 * i / rate);
    }
    Spectrum ts;
    ts.prepare (2048);
    ts.compute (saw.data());
    const auto tSaw = ts.timbre (220.0, rate);
    ts.compute (sine.data());
    const auto tSine = ts.timbre (220.0, rate);
    check (std::abs (tSaw[0] + 1.0f) < 0.4f, "sawtooth 2nd harmonic is about half the fundamental");
    check (timbreDistance (tSaw, tSine) > 3.0f, "sawtooth and sine have very different tone colour");
    check (chromaSimilarity (c, c) > 0.999f, "a chord is similar to itself");
}

static void testFullCalibration()
{
    Instrument g;
    CalibrationSession cs;
    cs.start (g, false, 1, true);
    const double hop = 0.005;
    auto listen = [&] { cs.listen(); for (int i = 0; i < 3; ++i) cs.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop); };

    cs.listen();
    for (int i = 0; i < 700 && cs.step() == CalibrationSession::Step::Silence; ++i)
        cs.feed ({ 0, 0.0f, 0.0f, 0.0005f, 0.001f }, hop);

    // Every note. Each string gets its own made-up tone colour. Fret 3 of the low E is first played wrong.
    bool wrongFretTested = false, endTested = false;
    int guard = 0;
    while (cs.step() == CalibrationSession::Step::EveryNote && guard++ < 400)
    {
        const int s = cs.currentString();
        const int fret = cs.expectedFret();

        if (s == 4 && fret == 23 && ! endTested) // "my guitar has 22 frets", said on the A string
        {
            cs.noMoreFrets();
            endTested = true;
            continue;
        }

        int note = cs.expectedNote();
        if (s == 5 && fret == 3 && ! wrongFretTested)
            note += 1; // wrong fret

        AnalysisFrame f { 0, (float) midiToHz (note), 0.97f, 0.1f, 0.3f };
        f.hasFeatures = true;
        f.timbre.fill (-0.5f * (float) s);
        f.hasOvertones = true; // the tracker sends the attack's overtones while calibrating
        for (int k = 0; k < kOvertones; ++k) f.overtones[(size_t) k] = -0.3f * (float) k - 0.1f * (float) s;

        listen();
        for (int i = 0; i < 200; ++i)
        {
            cs.feed (f, hop);
            if (s == 5 && fret == 3 && ! wrongFretTested && cs.status().find ("That was fret 4") != std::string::npos)
            {
                wrongFretTested = true;
                break;
            }
            if (cs.expectedFret() != fret || cs.currentString() != s || cs.waitingForUser() || ! cs.isListening()) break;
        }
        // Let the note stop, so the next one is a new pluck.
        for (int i = 0; i < 3; ++i) cs.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop);
    }
    check (wrongFretTested, "every note: a wrong fret is noticed");
    check (endTested, "every note: 'my guitar ends here' works");
    check (cs.step() == CalibrationSession::Step::Chord, "every note done, chord step next (mono)");
    checkEq (cs.result().lastFret[0], 22, "22-fret guitar remembered for all strings");
    check (cs.result().positions[5][7].measured && cs.result().positions[5][7].hasTimbre, "low E fret 7 measured with tone colour");
    check (std::abs (cs.result().positions[2][5].timbre[0] + 1.0f) < 0.01f, "tone colour stored per string");

    // Chords: strum each shown shape 3 times; fingerprints match the shape.
    const auto shapes = CalibrationSession::chordShapesFor (g);
    check (shapes.size() >= 30, "full calibration asks for 30+ chords (open, 7ths, sus, barre, power chords)");
    {
        bool power = false, barre = false, seventh = false;
        for (const auto& sh : shapes)
        {
            if (sh.name == "E5") power = true;
            if (sh.name == "F") barre = std::find (sh.frets.begin(), sh.frets.end(), 0) == sh.frets.end();
            if (sh.name == "B7") seventh = true;
        }
        check (power && barre && seventh, "chord list has power chords, a barre F and B7");
    }
    guard = 0;
    while (cs.step() == CalibrationSession::Step::Chord && guard++ < 200)
    {
        const auto* ch = cs.currentChord();
        Chroma ideal {};
        for (int s = 0; s < (int) ch->frets.size(); ++s)
            if (ch->frets[(size_t) s] >= 0) ideal[(size_t) pitchClassOf (g.tuning()[(size_t) s] + ch->frets[(size_t) s])] += 0.5f;

        AnalysisFrame f { 0, 0.0f, 0.3f, 0.1f, 0.3f };
        f.hasFeatures = true;
        f.chroma = ideal;
        listen();
        for (int strum = 0; strum < 3; ++strum)
        {
            for (int i = 0; i < 40; ++i) cs.feed (f, hop);
            for (int i = 0; i < 5; ++i)  cs.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop);
        }
    }
    check (cs.step() == CalibrationSession::Step::Soft, "all chords learned");
    checkEq ((int) cs.result().chords.size(), (int) shapes.size(), "one fingerprint per chord shape");

    // Soft and hard picking on every string; the high strings are picked a little louder here.
    for (int step = 0; step < 12 && ! cs.finished(); ++step)
    {
        const int s = cs.currentString();
        const float peak = (cs.step() == CalibrationSession::Step::Soft ? 0.04f : 0.5f) * (s < 3 ? 1.5f : 1.0f);
        listen();
        for (int h = 0; h < 4; ++h)
        {
            for (int i = 0; i < 20; ++i) cs.feed ({ 0, 196.0f, 0.95f, peak * 0.5f, i < 3 ? peak : peak * 0.4f }, hop);
            for (int i = 0; i < 20; ++i) cs.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop);
        }
    }
    check (cs.finished(), "full calibration: soft and hard picking asked on every string, then done");
    check (cs.result().stringSoft[0] > cs.result().stringSoft[5] && cs.result().stringHard[5] > 0.0f,
           "full calibration: each string has its own soft and hard level");
    check (cs.result().velocityFromPeak (0.08f, 0) + 8 < cs.result().velocityFromPeak (0.08f, 5),
           "the same pick strength is softer on a string that is louder by nature");

    auto copy = Calibration {};
    copy.deserialise (cs.result().serialise());
    check (copy.positions[5][7].measured && copy.chords.size() == cs.result().chords.size() && copy.lastFret[3] == 22
           && copy.stringSoft[0] == cs.result().stringSoft[0], "full calibration survives save/load");

    // Poly's attack fingerprints: measured at every fret, and kept through save/load.
    const auto& spot = cs.result().positions[5][7];
    check (spot.hasAttack, "full calibration: low E fret 7 has an attack fingerprint");
    check (copy.positions[5][7].hasAttack && std::abs (copy.positions[5][7].attack[0] - spot.attack[0]) < 1.0e-3f
           && std::abs (copy.positions[5][7].attack[kOvertones - 1] - spot.attack[kOvertones - 1]) < 1.0e-3f,
           "attack fingerprints survive save/load");
}

static void testCalibrationAudio()
{
    // The wizard copies 2 s around each fret: the tail of the fret before, the pick, the note, maybe the next pick.
    auto audio = pluck (0.7, [] (double) { return 110.0; }, 0.05, 4.0);  // quiet tail of the note before
    append (audio, pluck (1.0, [] (double) { return 123.47; }, 0.5, 1.5)); // the pick at 0.7 s
    append (audio, pluck (0.3, [] (double) { return 130.81; }, 0.5, 1.5)); // the next pick at 1.7 s
    CalibrationAudio ca;
    ca.put (5, 2, audio.data(), (int) audio.size(), kRate);
    const auto* r = ca.find (5, 2);
    check (r != nullptr && std::abs (ca.rate - 24000.0) < 1.0, "calibration audio: stored at ~24 kHz");
    if (r != nullptr)
    {
        const double seconds = r->samples.size() / ca.rate;
        check (seconds > 0.9 && seconds < 1.05, "calibration audio: from just before the pick to the next pick (got "
                                                 + std::to_string (seconds) + " s)");
        float early = 0.0f, later = 0.0f;
        for (size_t i = 0; i < (size_t) (0.015 * ca.rate); ++i) early = std::max (early, std::abs (r->samples[i]));
        for (size_t i = (size_t) (0.02 * ca.rate); i < (size_t) (0.04 * ca.rate); ++i) later = std::max (later, std::abs (r->samples[i]));
        check (later > 3.0f * early, "calibration audio: the pick is ~20 ms in");
    }

    const auto first = r != nullptr ? r->samples : std::vector<float> {};
    ca.put (5, 2, audio.data(), (int) audio.size(), kRate); // r is gone now (replaced)
    checkEq ((int) ca.notes.size(), 1, "calibration audio: one recording per string and fret");
    const auto quiet = silenceOf (2.0);
    ca.put (4, 0, quiet.data(), (int) quiet.size(), kRate);
    check (ca.find (4, 0) == nullptr, "calibration audio: no pick, nothing stored");

    const auto file = std::filesystem::temp_directory_path() / "guitar-lab-test.glaudio";
    CalibrationAudio back;
    check (ca.save (file) && back.load (file), "calibration audio: saves and loads");
    check (back.notes.size() == 1 && back.notes[0].samples.size() == first.size() && std::abs (back.rate - ca.rate) < 1e-9,
           "calibration audio: same notes after loading");
    float worst = first.empty() ? 1.0f : 0.0f;
    for (size_t i = 0; ! back.notes.empty() && i < back.notes[0].samples.size() && i < first.size(); ++i)
        worst = std::max (worst, std::abs (back.notes[0].samples[i] - first[i]));
    check (worst < 1.0e-3f, "calibration audio: 16-bit samples are close");
    std::filesystem::remove (file);
    check (! back.load (file), "calibration audio: a missing file does not load");
}

static void testSetupPreset()
{
    // A preset holds the settings, the tuning and the calibration; old preset files are a bare calibration.
    Calibration cal;
    cal.valid = true;
    cal.globalCents = 3.5;
    cal.tuning = { 62, 57, 53, 48, 43, 38 };

    SetupPreset p;
    p.settings = { { "trackMode", 3.0f }, { "trackSensitivity", 1.25f } };
    p.tuning = cal.tuning;
    p.cal = cal;
    SetupPreset back;
    check (back.deserialise (p.serialise()), "preset: loads");
    check (! back.calibrationOnly && back.settings == p.settings && back.tuning == p.tuning, "preset: settings and tuning survive");
    check (back.cal.valid && std::abs (back.cal.globalCents - 3.5) < 1e-6 && back.cal.tuning == cal.tuning, "preset: calibration survives");

    SetupPreset noCal;
    noCal.settings = { { "trackMode", 1.0f } };
    check (back.deserialise (noCal.serialise()) && ! back.cal.valid && back.settings.size() == 1, "preset: without a calibration");

    check (back.deserialise (cal.serialise()) && back.calibrationOnly && back.cal.valid && back.settings.empty()
           && back.tuning.empty(), "preset: an old file (bare calibration) loads as calibration only");
    check (! back.deserialise ("rubbish"), "preset: other text is refused");
}

static void testCalibrationDraft()
{
    // An unfinished Full calibration is saved as a draft and goes on after loading, at the same step.
    Instrument g;
    g.setTuning ({ 62, 57, 53, 48, 43, 38 }); // D standard: the draft must bring its own tuning
    CalibrationSession cs;
    cs.start (g, false, 1, true);
    const double hop = 0.005;
    cs.listen();
    for (int i = 0; i < 700 && cs.step() == CalibrationSession::Step::Silence; ++i)
        cs.feed ({ 0, 0.0f, 0.0f, 0.0005f, 0.001f }, hop);
    auto playFret = [&] (CalibrationSession& s)
    {
        AnalysisFrame f { 0, (float) midiToHz (s.expectedNote()), 0.97f, 0.1f, 0.3f };
        f.hasFeatures = true;
        s.listen();
        for (int i = 0; i < 3; ++i) s.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop);
        for (int i = 0; i < 200 && s.isListening(); ++i) s.feed (f, hop);
        for (int i = 0; i < 3; ++i) s.feed ({ 0, 0.0f, 0.0f, 0.0004f, 0.0005f }, hop);
    };
    for (int k = 0; k < 3; ++k) playFret (cs);
    checkEq (cs.expectedFret(), 3, "draft: three frets of the low string done");

    CalibrationSession back;
    check (! back.loadDraft ("not a draft"), "draft: other text is refused");
    check (back.loadDraft (cs.saveDraft()), "draft: loads");
    checkEq (back.stepNumber(), cs.stepNumber(), "draft: same step");
    checkEq (back.totalSteps(), cs.totalSteps(), "draft: same plan");
    checkEq (back.expectedNote(), cs.expectedNote(), "draft: same note to play (its own tuning)");
    check (back.result().positions[5][2].measured && ! back.result().valid, "draft: measured frets kept, not finished");
    check (std::abs (back.result().noiseFloor - cs.result().noiseFloor) < 1.0e-6f, "draft: noise level kept");
    check (! back.canGoBack(), "draft: Back cannot go before the loaded step");
    playFret (back);
    checkEq (back.expectedFret(), 4, "draft: goes on with the next fret");
    check (back.canGoBack(), "draft: Back works for steps after loading");
}

static void testCalibrationHints()
{
    // A note that fades before the bar is full: the wizard says so, keeps what it has, and a second pick finishes it.
    Instrument g;
    CalibrationSession cs;
    cs.start (g, false, 1, false);
    const double hop = 0.005;
    cs.listen();
    for (int i = 0; i < 700 && cs.step() == CalibrationSession::Step::Silence; ++i)
        cs.feed ({ 0, 0.0f, 0.0f, 0.0005f, 0.001f }, hop);
    const AnalysisFrame quiet { 0, 0.0f, 0.0f, 0.0004f, 0.0005f };
    const AnalysisFrame note { 0, (float) midiToHz (cs.expectedNote()), 0.97f, 0.1f, 0.3f };
    const int step = cs.stepNumber();

    cs.listen();
    for (int i = 0; i < 3; ++i) cs.feed (quiet, hop);
    for (int i = 0; i < 50; ++i) cs.feed (note, hop);   // 0.25 s: not enough for an open string (0.6 s)
    for (int i = 0; i < 3; ++i) cs.feed (quiet, hop);
    check (cs.status().find ("faded too soon") != std::string::npos, "hint: a note that faded too soon is named");
    check (cs.stepProgress() > 0.1 && cs.stepProgress() < 1.0 && cs.isListening(), "hint: the bar keeps what it has");

    for (int i = 0; i < 150 && cs.stepNumber() == step; ++i) cs.feed (note, hop);
    checkEq (cs.stepNumber(), step + 1, "hint: a second pick finishes the step");
}

static void testTimbreString()
{
    Instrument g;

    // D3 (50) can be played on: D string open (index 3), A string fret 5 (index 4), low E fret 10 (index 5).
    auto audio = pluck (0.5, [] (double) { return midiToHz (50); });
    const auto frames = featureFrames (g, audio);
    check (! frames.empty(), "features are measured while calibrating");
    if (frames.empty()) return;

    Timbre real = frames[frames.size() / 2].timbre;
    Timbre dark; dark.fill (-8.0f);

    Calibration cal;
    cal.valid = true;
    cal.noiseFloor = 0.001f; cal.softPeak = 0.05f; cal.hardPeak = 0.5f;
    cal.typicalLevel = 0.3f;
    auto setSpot = [&] (int s, int f, const Timbre& t) { auto& p = cal.positions[(size_t) s][(size_t) f]; p.measured = true; p.hasTimbre = true; p.timbre = t; p.level = 0.3f; };
    setSpot (3, 0, dark);
    setSpot (4, 5, dark);
    setSpot (5, 10, real); // the sound matches the low E string, although the hand is near fret 5

    TrackerSettings s;
    s.mode = TrackMode::Mono;
    s.monoInput = 0;
    GuitarTracker t;
    t.prepare (kRate, 512, g, cal, s);
    auto ev = runTracker (t, audio);

    int channel = -1;
    for (auto& e : ev) if ((e.status & 0xF0) == 0x90) { channel = (e.status & 0x0F) + 1; break; }
    checkEq (channel, 7, "tone colour picks the low E string (channel 7) instead of the closest fret");
}

static void testChordTracking()
{
    Instrument g;
    // Open E major, low to high: 0 2 2 1 0 0  ->  index 5..0
    const std::vector<int> frets { 0, 0, 1, 2, 2, 0 };
    std::vector<int> notes;
    for (int s = 0; s < 6; ++s) notes.push_back (g.tuning()[(size_t) s] + frets[(size_t) s]);

    auto audio = chordAudio (notes, 0.8);
    append (audio, silenceOf (0.3));

    // Teach the chord, the same way the calibration does (frames 80..600 ms after the strum).
    const auto frames = featureFrames (g, audio);
    std::vector<Chroma> used;
    for (size_t i = 0; i < frames.size(); ++i)
        if (i >= 4 && i < 30) used.push_back (frames[i].chroma);
    Chroma avg {};
    for (auto& c : used) for (int k = 0; k < 12; ++k) avg[(size_t) k] += c[(size_t) k];
    float len = 0; for (float v : avg) len += v * v; len = std::sqrt (len);
    for (auto& v : avg) v /= len;

    Calibration cal;
    cal.valid = true;
    cal.noiseFloor = 0.001f; cal.softPeak = 0.05f; cal.hardPeak = 0.5f;
    cal.chords.push_back ({ "E", frets, avg });

    TrackerSettings s;
    s.mode = TrackMode::Mono;
    s.monoInput = 0;

    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto ev = runTracker (t, audio);

        // Count notes still sounding after the chord was recognised.
        std::array<int, 16> sounding {};
        sounding.fill (-1);
        int maxTogether = 0;
        for (auto& e : ev)
        {
            const int ch = e.status & 0x0F;
            if ((e.status & 0xF0) == 0x90) sounding[(size_t) ch] = e.d1;
            if ((e.status & 0xF0) == 0x80 && sounding[(size_t) ch] == e.d1) sounding[(size_t) ch] = -1;
            int together = 0;
            for (int n : sounding) if (n >= 0) ++together;
            maxTogether = std::max (maxTogether, together);
        }
        checkEq (maxTogether, 6, "taught E chord: all 6 strings sound together");

        bool lowE = false;
        for (auto& e : ev) if ((e.status & 0xF0) == 0x90 && (e.status & 0x0F) == 6 && e.d1 == 40) lowE = true;
        check (lowE, "chord: low E string note on its own channel (7)");
    }

    // A single A2 note must stay a single note, even with the E chord taught.
    {
        GuitarTracker t;
        t.prepare (kRate, 512, g, cal, s);
        auto single = pluck (0.5, [] (double) { return 110.0; });
        auto ev = runTracker (t, single);
        checkEq (count (ev, 0x90), 1, "single note is not mistaken for the taught chord");
    }
}

// ---------------------------------------------------------------------------
// Poly mode: several notes at once from one cable
// ---------------------------------------------------------------------------
namespace
{
    // Karplus-Strong plucked string: noise burst in a feedback delay line. More like a real string than a
    // sawtooth: random harmonic strengths, and the high harmonics die faster. semisAt(t) bends the note.
    template <typename BendFn>
    std::vector<float> ksString (int midi, double seconds, double amp, unsigned seed, BendFn semisAt)
    {
        std::vector<float> out ((size_t) (seconds * kRate), 0.0f);
        unsigned state = seed * 2654435761u + 12345u;
        auto noise = [&state] { state = state * 1664525u + 1013904223u; return (double) (state >> 8) / (1 << 24) * 2.0 - 1.0; };

        // The pick pulls the string into a triangle; where it is picked changes the harmonics (different per seed).
        const double period0 = kRate / midiToHz (midi);
        const int burst = (int) period0;
        const double pickAt = 0.1 + 0.2 * std::fmod (seed * 0.618034, 1.0);
        for (int i = 0; i < burst && i < (int) out.size(); ++i)
        {
            const double u = (double) i / burst;
            const double shape = u < pickAt ? u / pickAt : (1.0 - u) / (1.0 - pickAt);
            out[(size_t) i] = (float) ((shape - 0.5 + 0.1 * noise()) * amp * 2.0);
        }
        auto at = [&out] (double pos)
        {
            if (pos < 0.0) return 0.0;
            const auto k = (size_t) pos;
            const double t = pos - (double) k;
            return out[k] * (1.0 - t) + out[k + 1] * t;
        };
        for (size_t n = (size_t) burst; n < out.size(); ++n)
        {
            const double period = kRate / midiToHz (midi + semisAt (n / kRate));
            const double d = (double) n - (period - 0.5);
            out[n] = (float) (0.996 * 0.5 * (at (d) + at (d - 1.0)));
        }
        return out;
    }

    std::vector<float> ksString (int midi, double seconds, double amp = 0.3, unsigned seed = 1)
    {
        return ksString (midi, seconds, amp, seed, [] (double) { return 0.0; });
    }

    void mixAt (std::vector<float>& into, const std::vector<float>& add, double atSeconds)
    {
        const auto start = (size_t) (atSeconds * kRate);
        if (into.size() < start + add.size()) into.resize (start + add.size(), 0.0f);
        for (size_t i = 0; i < add.size(); ++i) into[start + i] += add[i];
    }

    // Strum low string to high string, 12 ms apart.
    std::vector<float> strum (const std::vector<int>& lowToHigh, double seconds, double gap = 0.012)
    {
        std::vector<float> out;
        for (size_t i = 0; i < lowToHigh.size(); ++i)
            mixAt (out, ksString (lowToHigh[i], seconds, 0.22, (unsigned) (i + 3)), i * gap);
        return out;
    }

    Calibration polyTestCalibration()
    {
        Calibration cal;
        cal.valid = true;
        cal.noiseFloor = 0.001f; cal.softPeak = 0.05f; cal.hardPeak = 0.5f;
        return cal;
    }

    std::vector<Captured> runPoly (const std::vector<float>& audio, const Instrument& g = Instrument(), double hysteresis = 0.0)
    {
        TrackerSettings s;
        s.mode = TrackMode::Poly;
        s.monoInput = 0;
        s.hysteresis = hysteresis;
        GuitarTracker t;
        t.prepare (kRate, 512, g, polyTestCalibration(), s);
        return runTracker (t, audio);
    }

    std::vector<int> pitchesStarted (const std::vector<Captured>& ev, int fromSample = 0, int toSample = 1 << 30)
    {
        std::vector<int> p;
        for (auto& e : ev)
            if ((e.status & 0xF0) == 0x90 && e.d2 > 0 && e.offset >= fromSample && e.offset < toSample) p.push_back (e.d1);
        std::sort (p.begin(), p.end());
        p.erase (std::unique (p.begin(), p.end()), p.end()); // a note that moved to another string counts once
        return p;
    }

    std::string listOf (const std::vector<int>& v)
    {
        std::string s;
        for (int n : v) s += std::to_string (n) + " ";
        return s;
    }

    // Channel of the last note-on of this pitch (notes of a strum may move to their final string).
    int channelOfNote (const std::vector<Captured>& ev, int note)
    {
        int ch = -1;
        for (auto& e : ev) if ((e.status & 0xF0) == 0x90 && e.d2 > 0 && e.d1 == note) ch = (e.status & 0x0F) + 1;
        return ch;
    }
}

static void testNoteLearner()
{
    // The learned scorer is part of the calibration text.
    {
        Calibration cal;
        cal.valid = true;
        NoteNet& net = cal.net;
        net.inputs = PolyTracker::kNumNoteFeatures;
        net.hidden = 2;
        net.mean.assign ((size_t) net.inputs, 0.5f);
        net.scale.assign ((size_t) net.inputs, 2.0f);
        net.w1.resize ((size_t) (net.inputs * net.hidden));
        for (size_t i = 0; i < net.w1.size(); ++i) net.w1[i] = 0.01f * (float) ((int) (i % 7) - 3);
        net.b1 = { 0.1f, -0.2f };
        net.w2 = { 1.5f, -0.75f };
        net.b2 = 0.25f;
        net.offset = 1.0f;
        std::vector<float> f ((size_t) net.inputs);
        for (size_t i = 0; i < f.size(); ++i) f[i] = (float) i * 0.1f;
        Calibration back;
        back.deserialise (cal.serialise());
        check (back.net.usable() && std::abs (back.net.score (f.data()) - net.score (f.data())) < 1.0e-3f,
               "note scorer: saved with the calibration, same score after loading");
        Calibration none;
        none.deserialise (Calibration {}.serialise());
        check (! none.net.usable(), "note scorer: a calibration without one has none");
    }

    // Learning from recorded frets (plucks for every fret up to 12 on every string).
    Instrument g;
    CalibrationAudio audio;
    for (int str = 0; str < g.numStrings(); ++str)
        for (int fret = 0; fret <= 12; ++fret)
        {
            const double hz = midiToHz (g.tuning()[(size_t) str] + fret);
            auto a = silenceOf (0.3);
            append (a, pluck (1.2, [hz] (double) { return hz; }, 0.4, 2.0 + 0.1 * fret));
            audio.put (str, fret, a.data(), (int) a.size(), kRate);
        }
    checkEq ((int) audio.notes.size(), 6 * 13, "note learner: every fret recorded");

    const auto mix = makeLearnMix (audio, g, 5u, 20.0);
    check (! mix.truth.empty() && mix.audio.size() > (size_t) (19.0 * mix.rate), "note learner: a mix with known notes");
    bool truthOk = true;
    for (const auto& n : mix.truth) if (n.pitch != g.tuning()[(size_t) n.string] + n.fret || n.offset <= n.onset) truthOk = false;
    check (truthOk, "note learner: the mix's notes are right");

    LearnSettings quick;
    quick.mixSeconds = 20.0;
    quick.checkSeconds = 8.0;
    quick.epochs = 3;
    quick.hidden = 8;
    double lastProgress = 0.0;
    const auto net = learnNoteNet (audio, g, polyTestCalibration(), [&] (double p) { lastProgress = p; return true; }, quick);
    check (net.usable() && net.hidden == 8 && net.inputs == PolyTracker::kNumNoteFeatures, "note learner: learns a usable scorer");
    check (std::abs (lastProgress - 1.0) < 1.0e-9, "note learner: progress reaches 100%");

    const auto stopped = learnNoteNet (audio, g, polyTestCalibration(), [] (double p) { return p < 0.3; }, quick);
    check (! stopped.usable(), "note learner: stopping gives no scorer");

    CalibrationAudio few;
    few.rate = audio.rate;
    few.notes.assign (audio.notes.begin(), audio.notes.begin() + 10);
    check (! learnNoteNet (few, g, polyTestCalibration(), {}, quick).usable(), "note learner: too few frets, no scorer");
}

static void testPolyPractice()
{
    // Poly practice shapes: two notes, the right interval, learned from only (never a taught chord).
    Instrument g;
    const auto extras = CalibrationSession::polyExtraShapesFor (g);
    check (extras.size() >= 30, "poly practice: about 40 shapes (got " + std::to_string (extras.size()) + ")");
    bool allOk = true;
    for (const auto& x : extras)
    {
        std::vector<int> notes;
        for (int s = 0; s < (int) x.frets.size(); ++s)
            if (x.frets[(size_t) s] >= 0) notes.push_back (g.tuning()[(size_t) s] + x.frets[(size_t) s]);
        std::sort (notes.begin(), notes.end());
        const int d = notes.size() == 2 ? notes[1] - notes[0] : -1;
        if (! x.learnOnly || ! (d == 12 || d == 7 || d == 19 || d == 3 || d == 4 || d == 8 || d == 9)) allOk = false;
    }
    check (allOk, "poly practice: two notes each, an octave / fifth / 12th / third / sixth, learn only");

    CalibrationSession plain, more;
    plain.start (g, false, 1, true);
    more.start (g, false, 1, true, true);
    checkEq (more.totalSteps() - plain.totalSteps(), (int) extras.size(), "poly practice: the switch adds its steps");
    CalibrationSession hex;
    hex.start (g, true, 6, true, true);
    CalibrationSession hexPlain;
    hexPlain.start (g, true, 6, true);
    checkEq (hex.totalSteps(), hexPlain.totalSteps(), "poly practice: not for a hex pickup");
    CalibrationSession back;
    check (back.loadDraft (more.saveDraft()) && back.totalSteps() == more.totalSteps(), "poly practice: a draft keeps the steps");

    // A recorded chord step: three strums of the shape become examples with known notes.
    std::vector<int> frets { 0, 1, 0, 2, 3, -1 }; // C major, high string first
    std::vector<float> audio = silenceOf (0.3);
    for (int k = 0; k < 3; ++k)
    {
        std::vector<float> strumAudio = silenceOf (1.0);
        for (int s = 0; s < 6; ++s)
            if (frets[(size_t) s] >= 0)
            {
                const double hz = midiToHz (g.tuning()[(size_t) s] + frets[(size_t) s]);
                const auto one = pluck (1.0, [hz] (double) { return hz; }, 0.12, 2.0);
                for (size_t i = 0; i < one.size(); ++i) strumAudio[i] += one[i];
            }
        append (audio, strumAudio);
    }
    CalibrationAudio ca;
    ca.putShape (frets, audio.data(), (int) audio.size(), kRate);
    ca.putShape (frets, audio.data(), (int) audio.size(), kRate);
    checkEq ((int) ca.shapes.size(), 1, "poly practice: one recording per shape");
    const auto file = std::filesystem::temp_directory_path() / "guitar-lab-test-shapes.glaudio";
    CalibrationAudio loaded;
    check (ca.save (file) && loaded.load (file) && loaded.shapes.size() == 1 && loaded.shapes[0].frets == frets,
           "poly practice: shape recordings save and load");
    std::filesystem::remove (file);
    const auto mixes = shapeMixes (loaded, g);
    check (mixes.size() == 1 && mixes[0].truth.size() == 3 * 5, "poly practice: 3 strums x 5 notes found (got "
           + std::to_string (mixes.empty() ? 0 : (int) mixes[0].truth.size()) + ")");
}

static void testPolyTracking()
{
    // Single note: one note, then a note-off in the silence.
    {
        auto audio = ksString (45, 1.0);
        append (audio, silenceOf (0.4));
        const auto ev = runPoly (audio);
        checkEq (listOf (pitchesStarted (ev)), listOf ({ 45 }), "poly: single A2 gives one note A2");
        checkEq (count (ev, 0x80), 1, "poly: single A2 ends in the silence");
    }

    // Single notes whose 2nd overtone is twice as loud as the root (common on real guitars): still one note.
    // The one-note detector hears one clear note, so its overtones are not taken for a chord.
    for (int note : { 45, 50, 55, 59 })
    {
        std::vector<float> audio ((size_t) (0.8 * kRate));
        const double f = midiToHz (note), twoPi = 2.0 * std::acos (-1.0);
        for (size_t i = 0; i < audio.size(); ++i)
        {
            const double t = i / kRate;
            double v = 0.0;
            for (int h = 1; h <= 12; ++h)
                v += (h == 2 ? 2.0 : h == 3 ? 1.2 : 1.0 / h) * std::sin (twoPi * f * h * t) * std::exp (-t * (1.5 + 0.4 * h));
            audio[i] = (float) (0.15 * v);
        }
        checkEq (listOf (pitchesStarted (runPoly (audio))), listOf ({ note }),
                 "poly: note " + std::to_string (note) + " with a loud 2nd overtone gives one note");
    }

    // Open chords: every note, nothing else, each on its own string.
    struct ChordCase { const char* name; std::vector<int> lowToHigh; std::vector<int> channels; };
    const std::vector<ChordCase> chords {
        { "C major (x32010)",  { 48, 52, 55, 60, 64 },     { 6, 5, 4, 3, 2 } },
        { "E minor (022000)",  { 40, 47, 52, 55, 59, 64 }, { 7, 6, 5, 4, 3, 2 } },
        { "G major (320003)",  { 43, 47, 50, 55, 59, 67 }, { 7, 6, 5, 4, 3, 2 } },
        { "A minor (x02210)",  { 45, 52, 57, 60, 64 },     { 6, 5, 4, 3, 2 } },
        { "F barre (133211)",  { 41, 48, 53, 57, 60, 65 }, { 7, 6, 5, 4, 3, 2 } },
        { "Power chord A5",    { 45, 52 },                 {} }, // open (x02) or 5th fret (57): both fine
    };
    for (const auto& c : chords)
    {
        auto audio = strum (c.lowToHigh, 1.5);
        append (audio, silenceOf (0.3));
        const auto ev = runPoly (audio);
        auto want = c.lowToHigh;
        std::sort (want.begin(), want.end());
        const auto early = pitchesStarted (ev, 0, (int) (0.25 * kRate));
        const auto all = pitchesStarted (ev);
        check (listOf (early) == listOf (want), std::string ("poly: ") + c.name + " found within 250 ms (got " + listOf (early) + ")");
        check (listOf (all) == listOf (want), std::string ("poly: ") + c.name + " has no extra notes (got " + listOf (all) + ")");
        for (size_t i = 0; i < c.channels.size(); ++i)
            checkEq (channelOfNote (ev, c.lowToHigh[i]), c.channels[i],
                     std::string ("poly: ") + c.name + " note " + std::to_string (c.lowToHigh[i]) + " on its string's channel");
    }

    // Barre chords whose octave strings are quiet: hidden in the harmonics of the lower notes, so chord completion
    // fills them in. It must not wait: every note within 130 ms of the first string, each on its own string.
    {
        struct Hidden { const char* name; std::vector<int> lowToHigh; std::vector<int> channels; };
        const std::vector<Hidden> hidden {
            { "F barre (133211)",  { 41, 48, 53, 57, 60, 65 }, { 7, 6, 5, 4, 3, 2 } },
            { "Bb barre (x13331)", { 46, 53, 58, 62, 65 },     { 6, 5, 4, 3, 2 } },
        };
        for (const auto& c : hidden)
        {
            std::vector<float> audio;
            for (size_t i = 0; i < c.lowToHigh.size(); ++i)
            {
                bool octave = false;
                for (size_t k = 0; k < i; ++k) if ((c.lowToHigh[i] - c.lowToHigh[k]) % 12 == 0) octave = true;
                mixAt (audio, ksString (c.lowToHigh[i], 1.0, octave ? 0.03 : 0.22, (unsigned) (i + 3)), i * 0.02);
            }
            const auto ev = runPoly (audio);
            const auto early = pitchesStarted (ev, 0, (int) (0.13 * kRate));
            check (listOf (early) == listOf (c.lowToHigh), std::string ("poly: ") + c.name + " with quiet octaves complete within 130 ms (got "
                                                          + listOf (early) + ")");
            check (listOf (pitchesStarted (ev)) == listOf (c.lowToHigh), std::string ("poly: ") + c.name + " with quiet octaves has no extra notes");
            for (size_t i = 0; i < c.channels.size(); ++i)
                checkEq (channelOfNote (ev, c.lowToHigh[i]), c.channels[i],
                         std::string ("poly: ") + c.name + " with quiet octaves, note " + std::to_string (c.lowToHigh[i]) + " on its string's channel");
        }
    }

    // Arpeggio: one note every 150 ms, all ringing. Each note starts soon after its pluck.
    {
        const std::vector<int> arp { 45, 52, 57, 60, 64 };
        std::vector<float> audio;
        for (size_t i = 0; i < arp.size(); ++i)
            mixAt (audio, ksString (arp[i], 1.4 - i * 0.15, 0.25, (unsigned) (i + 11)), i * 0.15);
        const auto ev = runPoly (audio);
        std::vector<int> order;
        double worst = 0.0;
        for (size_t i = 0; i < arp.size(); ++i)
            for (auto& e : ev)
                if ((e.status & 0xF0) == 0x90 && e.d2 > 0 && e.d1 == arp[i])
                {
                    order.push_back (e.d1);
                    worst = std::max (worst, e.offset / kRate - i * 0.15);
                    break;
                }
        checkEq (listOf (order), listOf (arp), "poly: arpeggio, every note found");
        check (listOf (pitchesStarted (ev)) == listOf ({ 45, 52, 57, 60, 64 }), "poly: arpeggio has no extra notes (got "
                                                                                  + listOf (pitchesStarted (ev)) + ")");
        check (worst < 0.1, "poly: arpeggio notes start within 100 ms (worst " + std::to_string ((int) (worst * 1000)) + " ms)");
    }

    // Latency of single notes across the neck.
    {
        double worst = 0.0;
        std::string all;
        for (int midi : { 40, 45, 50, 55, 59, 64, 69, 76, 84 })
        {
            const auto ev = runPoly (ksString (midi, 0.6, 0.3, (unsigned) midi));
            double t = -1.0;
            for (auto& e : ev) if ((e.status & 0xF0) == 0x90 && e.d2 > 0) { t = e.offset / kRate; break; }
            check (t >= 0.0 && pitchesStarted (ev) == std::vector<int> { midi },
                   "poly: single note " + std::to_string (midi) + " found alone (got " + listOf (pitchesStarted (ev)) + ")");
            worst = std::max (worst, t);
            all += std::to_string (midi) + ":" + std::to_string ((int) (t * 1000)) + "ms ";
        }
        std::printf ("  poly latency: %s\n", all.c_str());
        check (worst < 0.08, "poly: single notes start within 80 ms (worst " + std::to_string ((int) (worst * 1000)) + " ms)");
    }

    // Hysteresis: new notes need more energy while louder notes ring. A single note, a ringing arpeggio and an
    // open chord must still come out complete with it turned up.
    for (double h : { 0.5, 1.0 })
    {
        const std::string tag = "poly, hysteresis " + std::to_string (h).substr (0, 3) + ": ";
        auto single = ksString (45, 1.0);
        append (single, silenceOf (0.4));
        checkEq (listOf (pitchesStarted (runPoly (single, Instrument(), h))), listOf ({ 45 }), tag + "single A2 gives one note A2");

        const std::vector<int> arp { 45, 52, 57, 60, 64 };
        std::vector<float> audio;
        for (size_t i = 0; i < arp.size(); ++i)
            mixAt (audio, ksString (arp[i], 1.4 - i * 0.15, 0.25, (unsigned) (i + 11)), i * 0.15);
        const auto got = listOf (pitchesStarted (runPoly (audio, Instrument(), h)));
        check (got == listOf (arp), tag + "arpeggio, every note and nothing else (got " + got + ")");

        auto chord = strum ({ 48, 52, 55, 60, 64 }, 1.5);
        append (chord, silenceOf (0.3));
        checkEq (listOf (pitchesStarted (runPoly (chord, Instrument(), h))), listOf ({ 48, 52, 55, 60, 64 }), tag + "C major complete");
    }

    // Same note picked twice = two notes.
    {
        auto audio = ksString (50, 0.5, 0.3, 4);
        mixAt (audio, ksString (50, 0.6, 0.3, 5), 0.5);
        const int ons = count (runPoly (audio), 0x90);
        check (ons == 2, "poly: picking the same note again starts it again (got " + std::to_string (ons) + " note-ons)");
    }

    // Double stop with a bend: D3 holds, A3 bends up a whole step. The bend is pitch bend, not new notes.
    {
        auto audio = ksString (50, 1.2, 0.25, 6);
        mixAt (audio, ksString (57, 1.2, 0.25, 7, [] (double t) { return t < 0.3 ? 0.0 : std::min (1.0, (t - 0.3) / 0.3) * 2.0; }), 0.0);
        const auto ev = runPoly (audio);
        check (listOf (pitchesStarted (ev)) == listOf ({ 50, 57 }), "poly: bent double stop starts only its two notes (got " + listOf (pitchesStarted (ev)) + ")");
        const int ch = channelOfNote (ev, 57);
        int maxBend = 8192;
        for (auto& e : ev)
            if ((e.status & 0xF0) == 0xE0 && (e.status & 0x0F) + 1 == ch) maxBend = std::max (maxBend, e.d1 | (e.d2 << 7));
        const double semis = (maxBend - 8192) / 8192.0 * 12.0;
        check (semis > 1.6 && semis < 2.4, "poly: whole-step bend sent as pitch bend (got " + std::to_string (semis) + " semitones)");
    }

    // Quiet noise: no notes.
    {
        std::vector<float> audio ((size_t) kRate, 0.0f);
        unsigned st = 99;
        for (auto& v : audio) { st = st * 1664525u + 1013904223u; v = ((float) (st >> 8) / (1 << 24) - 0.5f) * 0.002f; }
        checkEq ((int) pitchesStarted (runPoly (audio)).size(), 0, "poly: hiss gives no notes");
    }
}

// ---------------------------------------------------------------------------
// Recording tracked notes into the phrase
// ---------------------------------------------------------------------------
namespace
{
    struct Rec
    {
        PhraseRecorder r;
        Instrument g;
        explicit Rec (PhraseRecorder::Settings s = {}) { r.start (g, s); }

        // string index -> channel (first channel 2)
        void on (double b, int string, int note, int vel = 100) { r.add (b, (uint8_t) (0x90 | (string + 1)), (uint8_t) note, (uint8_t) vel); }
        void off (double b, int string, int note)               { r.add (b, (uint8_t) (0x80 | (string + 1)), (uint8_t) note, 0); }
        void bend (double b, int string, double semis)
        {
            const int v = pitchBendValue (semis, 12);
            r.add (b, (uint8_t) (0xE0 | (string + 1)), (uint8_t) (v & 0x7F), (uint8_t) (v >> 7));
        }
    };
}

static void testRecorder()
{
    // Single note goes to the cursor (startAt), on the right string and fret.
    {
        PhraseRecorder::Settings s; s.startAt = 2.0;
        Rec t (s);
        t.on (10.0, 5, 45);
        t.off (10.5, 5, 45);
        auto notes = t.r.finish (11.0);
        check (notes.size() == 1 && notes[0].string == 5 && notes[0].fret == 5, "recorded A2 = low E string, fret 5");
        if (notes.size() == 1)
        {
            check (std::abs (notes[0].start - 2.0) < 1e-9, "first note placed at the cursor");
            check (std::abs (notes[0].length - 0.5) < 1e-9, "length kept");
        }
    }

    // Hammer-on and pull-off (new note-on before the old note-off, same string).
    {
        Rec t;
        t.on (0.0, 2, 62);
        t.bend (1.0, 2, 0.05); t.on (1.0, 2, 64); t.off (1.0, 2, 62);
        t.bend (2.0, 2, -0.03); t.on (2.0, 2, 62); t.off (2.0, 2, 64);
        t.off (2.5, 2, 62);
        auto n = t.r.finish (3.0);
        check (n.size() == 3, "hammer/pull: three notes");
        if (n.size() == 3)
        {
            checkEq (n[1].technique, Technique::HammerOn, "higher legato note = hammer-on");
            checkEq (n[2].technique, Technique::PullOff, "lower legato note = pull-off");
            check (n[0].bend.empty() && n[0].slide == SlideType::None, "the new note's bend did not leak into the old note");
        }
    }

    // A bend up a whole step, held.
    {
        Rec t;
        t.on (0.0, 1, 66);
        for (int i = 0; i <= 40; ++i) t.bend (0.02 * i, 1, std::min (2.0, 2.0 * i / 12.0));
        t.off (1.0, 1, 66);
        auto n = t.r.finish (1.0);
        double peak = 0;
        if (! n.empty()) for (auto& b : n[0].bend) peak = std::max (peak, b.semitones);
        check (! n.empty() && ! n[0].bend.empty() && std::abs (peak - 2.0) < 0.15, "whole-step bend recorded (peak ~2)");
        check (! n.empty() && n[0].bend.size() <= 6, "bend curve simplified to a few points");
    }

    // Vibrato: 5.5 Hz, 0.4 semitones, at 120 bpm (1 beat = 0.5 s).
    {
        PhraseRecorder::Settings s; s.bpm = 120.0;
        Rec t (s);
        t.on (0.0, 2, 64);
        for (int i = 0; i <= 200; ++i)
        {
            const double beat = 0.01 * i, sec = beat * 0.5;
            t.bend (beat, 2, 0.4 * std::sin (2.0 * 3.14159265 * 5.5 * sec));
        }
        t.off (2.0, 2, 64);
        auto n = t.r.finish (2.0);
        check (! n.empty() && n[0].vibrato, "vibrato recognised");
        if (! n.empty())
        {
            check (std::abs (n[0].vibratoRateHz - 5.5) < 1.0, "vibrato speed about 5.5 Hz");
            check (n[0].vibratoDepth > 0.4 && n[0].vibratoDepth < 1.2 && n[0].vibratoShape == 1, "vibrato width about 0.8, around the note");
            check (n[0].bend.empty(), "vibrato is not saved as a bend");
        }
    }

    // Slide into the next note: pitch glides +2, then the next note starts there.
    {
        Rec t;
        t.on (0.0, 4, 57);
        for (int i = 0; i <= 10; ++i) t.bend (0.5 + 0.05 * i, 4, 0.2 * i);
        t.bend (1.0, 4, 0.02); t.on (1.0, 4, 59); t.off (1.0, 4, 57);
        t.off (2.0, 4, 59);
        auto n = t.r.finish (2.0);
        check (n.size() == 2 && n[0].slide == SlideType::SlideTo && n[0].slideToFret == n[0].fret + 2, "slide into the next note");
        check (n.size() == 2 && n[1].technique == Technique::Normal, "slide target is not a hammer-on");
    }

    // Chord: the single note sent first is dropped, the chord is one group.
    {
        Rec t;
        t.on (0.0, 5, 45);
        t.off (0.12, 5, 45);
        t.on (0.12, 5, 45); t.on (0.12, 4, 52); t.on (0.12, 3, 57);
        t.off (1.0, 5, 45); t.off (1.0, 4, 52); t.off (1.0, 3, 57);
        auto n = t.r.finish (1.0);
        checkEq ((int) n.size(), 3, "chord: 3 notes, the swapped single note is gone");
        bool sameGroup = n.size() == 3 && n[0].group >= 0 && n[0].group == n[1].group && n[1].group == n[2].group;
        check (sameGroup, "chord notes share one group");
    }

    // Snap to 1/8 and keep the place in the bar when the DAW was playing.
    {
        PhraseRecorder::Settings s; s.snapBeats = 0.5; s.startAt = 4.3; s.alignToBars = true;
        Rec t (s);
        t.on (9.47, 2, 64); t.off (9.9, 2, 64);   // bar 3 (beats 8..12), 1.47 beats in
        auto n = t.r.finish (10.0);
        check (n.size() == 1 && std::abs (n[0].start - 5.5) < 1e-9, "aligned to the bar and snapped: 4 + 1.5 = 5.5");
    }

    // End to end: guitar audio -> tracker -> recorder. A2 then a hammer-on to B2.
    {
        Instrument g;
        Calibration cal;
        cal.valid = true; cal.noiseFloor = 0.001f; cal.softPeak = 0.05f; cal.hardPeak = 0.5f;
        TrackerSettings ts; ts.mode = TrackMode::Mono; ts.monoInput = 0;
        GuitarTracker tracker;
        tracker.prepare (kRate, 512, g, cal, ts);

        PhraseRecorder rec;
        rec.start (g, {});
        const double samplesPerBeat = kRate * 0.5; // 120 bpm

        auto audio = pluck (0.7, [] (double tm) { return tm < 0.3 ? 110.0 : 123.47; }, 0.5, 0.8);
        append (audio, silenceOf (0.3));
        int base = 0;
        for (size_t pos = 0; pos < audio.size(); pos += 512)
        {
            const int n = (int) std::min<size_t> (512, audio.size() - pos);
            const float* chans[1] = { audio.data() + pos };
            tracker.process (chans, 1, n,
                [&] (int off, uint8_t s, uint8_t a, uint8_t b) { rec.add ((base + off) / samplesPerBeat, s, a, b); },
                [] (const AnalysisFrame&) {});
            base += n;
        }
        auto notes = rec.finish (base / samplesPerBeat);
        check (notes.size() == 2, "end to end: two notes recorded");
        if (notes.size() == 2)
        {
            check (notes[0].string == 5 && notes[0].fret == 5, "end to end: A2 on the low E string, fret 5");
            check (notes[1].fret == 7 && notes[1].technique == Technique::HammerOn, "end to end: B2 as a hammer-on at fret 7");
        }
    }
}

// The note log's delay: where the pick started, from the input alone.
// A rhythm as an older version saved it, with one bar list for all its layers ("2 3.5 4.5" = 7/8 9/8).
static Polyrhythm withOldBars (const Polyrhythm& p, const std::string& list)
{
    auto text = polyToText (p);
    text.insert (text.find ("\nM ") + 1, "B " + list + "\n");
    return polyFromText (text);
}

static void testOldBarList()
{
    // An older file with one bar list for the whole rhythm (7/8 9/8): a "Cycle" layer of 3 steps spread over each bar, a
    // beat layer kept going. Now the layer has these bars itself, and it sounds the same.
    Polyrhythm old;
    polySetSteps (old.layers[0], 3);
    polySetSteps (old.layers[1], 1);
    old.layers[1].length = 1.0;   // the beat
    const auto bars = withOldBars (old, "2 3.5 4.5");
    check (bars.layers[0].ownBars && bars.layers[0].loops == 2 && ! bars.layers[1].ownBars && bars.layers[1].loops == 1,
           "old bar list: only the Cycle layer gets the bars");
    check (polyBarsText (bars.layers[0]) == "7/8 9/8" && polySequenceBeats (bars) == 8.0 && polyBarLayer (bars) == 0, "poly bars: text and length");
    check (polyBarAt (bars, 3.4) == 0 && polyBarAt (bars, 3.5) == 1 && polyBarAt (bars, 8.0) == 2 && polyBarStart (bars, 3) == 11.5
           && polyBarAt (bars, -0.5) == -1 && polyBarStart (bars, -1) == -4.5, "poly bars: which bar");
    std::vector<double> times;
    polyForEachHit (bars, 0, 0.0, 8.0, [&] (double t, int, long long, double) { times.push_back (t); });
    std::sort (times.begin(), times.end());
    check (times.size() == 6 && std::abs (times[1] - 3.5 / 3.0) < 1.0e-9 && times[3] == 3.5 && std::abs (times[4] - 5.0) < 1.0e-9,
           "old bar list: the layer spreads over each bar, as before");
    check (polyAccented (bars, bars.layers[0], 0) && polyAccented (bars, bars.layers[0], 3) && ! polyAccented (bars, bars.layers[0], 4),
           "poly bars: the first hit of every bar is louder");
    {
        // Bars as long as each other too, also in the MIDI file's rhythm track.
        RhythmPart part;
        polySetPulses (part.rhythm, { 4 });
        polySetLoops (part.rhythm.layers[0], 2);
        Phrase phrase;
        phrase.lengthBeats = 8.0;
        part.end = 8.0;
        const auto notes = rhythmNotes (phrase, { part }, 1.0f);
        bool good = notes.size() == 8;
        for (size_t k = 0; good && k < notes.size(); ++k)
            good = (notes[k].velocity == notes[0].velocity) == (k % 4 == 0) && polyAccented (part.rhythm, part.rhythm.layers[0], (int) k) == (k % 4 == 0);
        check (good, "accent bar starts: the first hit of 2 equal bars, in the MIDI file too");
    }
    check (std::abs (polyPeriod (bars) - 8.0) < 1.0e-9, "poly bars: the period is all the bars");
    const auto barUps = polyLineUps (bars, 3.5);
    check (barUps.size() == 1 && std::abs (barUps[0].beat - 5.0) < 1.0e-9, "poly bars: in bar 2 (from 3.5) they meet on beat 5");
    check (polyToText (polyFromText (polyToText (bars))) == polyToText (bars), "poly bars: saved");
    // With loops, the old list played loop bar % loops: 3 loops over 2 bars = 6 bars before it repeats.
    auto oldLoops = old;
    polySetLoops (oldLoops.layers[0], 3);
    polyToggleRest (oldLoops.layers[0], 3);   // loop 2 starts with a rest
    const auto six = withOldBars (oldLoops, "2 3.5 4.5").layers[0];
    check (six.loops == 6 && six.numHits == 18 && six.hitRest[3] && six.hitRest[12] && ! six.hitRest[6] && six.barBeats[4] == 3.5,
           "old bar list: with loops");
}

static void testLayerBars()
{
    // Bars of one layer: 7 eighths, then a second bar made 9/8 long: the steps keep their size, the other layer stays.
    Polyrhythm mine;
    polySetPattern (mine.layers[0], "1 - - 2 - 3 -");
    mine.layers[0].length = 3.5;
    const auto other = mine.layers[1];
    check (polyAddBar (mine, 0, 0) && mine.layers[0].loops == 2 && ! mine.layers[0].ownBars && polyLayerBeats (mine, 0) == 7.0
           && polyBarLayer (mine) == -1, "layer bars: a second bar, as long as the first");
    check (polySetBarBeats (mine, 0, 1, 4.5) && mine.layers[0].ownBars && polyLayerBeats (mine, 0) == 8.0, "layer bars: 7/8 then 9/8");
    checkEq (mine.layers[0].patternText(), std::string ("(1 - - 4 - 6 -) (8 - - 11 - 13 - - -)"), "layer bars: the longer bar gets two more steps");
    bool even = true;
    for (int k = 0; k < 16; ++k) even = even && std::abs (mine.layers[0].hitAt[(size_t) k] * 8.0 - k * 0.5) < 1.0e-9
                                             && std::abs (mine.layers[0].hitLength[(size_t) k] * 8.0 - 0.5) < 1.0e-9;
    check (even, "layer bars: every step is still an eighth");
    check (mine.layers[1].patternText() == other.patternText() && polyLayerBeats (mine, 1) == mine.cycleBeats, "layer bars: the other layer does not change");
    polyToggleRest (mine.layers[0], 8);   // a click keeps the bars' lengths
    check (! mine.layers[0].hitRest[8] && std::abs (mine.layers[0].hitAt[8] - 0.5) < 1.0e-9 && polyLoopSteps (mine.layers[0]) == 7,
           "layer bars: a hit changed in bar 2");
    polySetSteps (mine.layers[0], 14);
    check (polyStepsPerBar (mine.layers[0]) == std::vector<int> ({ 14, 18 }), "layer bars: twice the steps in both");
    polySetSteps (mine.layers[0], 7);
    polyCopyLoop (mine.layers[0], 0);
    checkEq (mine.layers[0].patternText(), std::string ("(1 - - 4 - 6 -) (8 - - 11 - 13 - - -)"), "layer bars: the same hits in every bar");
    const auto mineBack = polyFromText (polyToText (mine));
    check (mineBack.layers[0].ownBars && mineBack.layers[0].barBeats[1] == 4.5 && mineBack.layers[0].hitAt[9] == mine.layers[0].hitAt[9], "layer bars: saved");
    MeterChange one, two;
    check (polyBarAsMeter (mine, -1, 0, one) && polyBarAsMeter (mine, -1, 3, two) && one.name() == "7/8 (3+2+2)" && two.beatsPerBar == 9 && two.beatUnit == 8,
           "layer bars: as time signatures");
    check (polyAddBar (mine, 0, 1) && polyLayerBeats (mine, 0) == 12.5 && polyRemoveBar (mine, 0, 0) && polyLayerBeats (mine, 0) == 9.0,
           "layer bars: a bar added and one removed");
    check (polySetBarBeats (mine, 0, 0, 3.5) && polySetBarBeats (mine, 0, 1, 3.5) && ! mine.layers[0].ownBars && mine.layers[0].length == 3.5,
           "layer bars: all as long again = no lengths of their own");
    check (polyRemoveBar (mine, 0, 1) && ! polyRemoveBar (mine, 0, 0) && mine.layers[0].loops == 1 && mine.layers[0].pulses == 7, "layer bars: back to one bar");
    // A length that is no whole number of steps: the same steps share it.
    Polyrhythm three;
    polyAddBar (three, 0, 0);
    check (polySetBarBeats (three, 0, 1, 4.5) && polyStepsPerBar (three.layers[0]) == std::vector<int> ({ 3, 3 })
           && std::abs (three.layers[0].hitAt[4] * 8.5 - 5.5) < 1.0e-9, "layer bars: 3 steps shared over a longer bar");
}

// The biggest rhythm: 256 beats, 256 steps, 1024 hits in a layer; and the audio thread's copies never need new memory.
// Copy and paste a stretch of time: it goes in between, what comes after it plays later, nothing is lost.
static void testPolyPart()
{
    using namespace gl;
    auto hitsOf = [] (const Polyrhythm& p, int layer, double from, double to)
    {
        std::vector<std::pair<double, int>> out;
        polyForEachHit (p, layer, from, to, [&] (double t, int k, long long, double)
        {
            if (! p.layers[(size_t) layer].hitRest[(size_t) k]) out.push_back ({ t, p.layers[(size_t) layer].hitChance[(size_t) k] });
        });
        return out;
    };
    auto same = [] (const std::vector<std::pair<double, int>>& a, const std::vector<std::pair<double, int>>& b)
    {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) if (std::abs (a[i].first - b[i].first) > 1.0e-6 || a[i].second != b[i].second) return false;
        return true;
    };
    auto rhythm = [] (const char* a, const char* b)
    {
        Polyrhythm p;
        p.numLayers = 2;
        p.cycleBeats = 6.0;
        p.accentFirst = false;
        for (auto& l : p.layers) { l.offset = 0.0; l.length = 0.0; l.loops = 1; }
        check (polySetPattern (p.layers[0], a) && polySetPattern (p.layers[1], b), "poly part: patterns");
        return p;
    };

    auto put = [] (Polyrhythm& q, int layer, double at, const PolyPart& part) { return polyInsertPart (q, { { layer, at } }, part); };
    auto piece = [] (const Polyrhythm& q, int layer, double from, double to) { return PolyPart { to - from, { polyPartOf (q, layer, from, to) } }; };
    // Whole steps go in as they are: one step more, only this layer gets longer.
    auto p = rhythm ("(1 2 3 - - - - - -) (1 2) 3 4 5 6", "1 2 3 4 5 6");
    check (put (p, 0, 4.0, piece (p, 0, 0.0, 1.0)) && p.layers[0].patternText() == "(1 2 3 - - - - - -) (10 11) 12 13 (14 15 16 - - - - - -) 23 24"
           && polyLayerBeats (p, 0) == 7.0 && p.layers[0].loops == 1 && p.cycleBeats == 6.0 && polyLayerBeats (p, 1) == 6.0, ("poly part: a step between steps: " + p.layers[0].patternText()).c_str());
    check (put (p, 1, 0.0, piece (p, 0, 0.0, 2.0)) && p.layers[1].patternText() == "(1 2 3 - - - - - -) (10 11) 12 13 14 15 16 17", ("poly part: at the start: " + p.layers[1].patternText()).c_str());
    check (put (p, 1, 8.0, piece (p, 0, 1.0, 2.0)) && p.layers[1].patternText() == "(1 2 3 - - - - - -) (10 11) 12 13 14 15 16 17 (18 19)", ("poly part: at the end: " + p.layers[1].patternText()).c_str());
    // On Cycle a paste works with ratios: the notes share the same time again, the cycle and the layer never get longer.
    {
        std::pair<double, double> at;
        auto row = [&] (int layer, double from, double to) { return polyPartOf (p, layer, from, to); };
        auto is = [&] (const char* pattern, double from, double to, const char* what)
        {
            const auto& l = p.layers[0];
            check (l.patternText() == pattern && std::abs (at.first - from) < 1.0e-9 && std::abs (at.second - to) < 1.0e-9 && l.length == 0.0 && p.cycleBeats == 6.0,
                   (std::string ("poly ratio: ") + what + ": " + l.patternText() + " at " + std::to_string (at.first) + " to " + std::to_string (at.second)).c_str());
        };
        p = rhythm ("1 2 - 4", "1 2 3 4 5 6");
        const auto other = p.layers[1];
        check (polyShareIn (p, 0, 0.0, 6.0, true, row (0, 0.0, 6.0), at), "poly ratio: all of it");
        is ("1 2 - 4 5 6 - 8", 3.0, 6.0, "the whole layer twice = twice as fast");
        check (polyShareOut (p, 0, 3.0, 6.0), "poly ratio: out again");
        is ("1 2 - 4", 3.0, 6.0, "taken out = as before");
        check (polyShareIn (p, 0, 0.0, 1.5, true, row (0, 3.0, 4.5), at), "poly ratio: a rest");
        is ("1 - 3 - 5", 1.2, 2.4, "4 notes and 1 = 5 even ones");
        p = rhythm ("1 (2 3 4) 5", "1 2 3 4 5 6");
        check (polyShareIn (p, 0, 2.0, 2.0 + 2.0 / 3.0, false, row (0, 0.0, 2.0), at), "poly ratio: in a group");
        is ("1 (2 3 4 5) 6", 2.0, 2.5, "before a part: the group shares its time");
        check (polyShareIn (p, 0, 2.0, 4.0, false, row (0, 0.0, 2.0), at), "poly ratio: beside a group");
        is ("1 2 (3 4 5 6) 7", 1.5, 3.0, "before the group");
        p = rhythm ("1 (2! 3 4 5) 6", "1 2 3 4 5 6");
        check (polyShareIn (p, 0, 4.0, 6.0, true, row (0, 2.0, 3.5), at), "poly ratio: short ones");
        is ("1 (2! 3 4 5) 6 (7! 8 9)", 4.5, 6.0, "3 short notes stay together, with the accent");
        p = rhythm ("(1 2) 3 4", "1 2 3 4 5 6");
        check (polyShareIn (p, 0, 4.0, 6.0, true, row (0, 1.0, 4.0), at), "poly ratio: short and long");
        is ("(1 2) 3 4 5 6 -", 3.0, 6.0, "a short and a long note keep their ratio");
        // Bars: the paste goes into the bar there, no bar more; a whole bar taken out goes.
        p = rhythm ("(1 2) (3 4)", "1 2 3 4 5 6");
        p.layers[0].loops = 2;
        check (polyShareIn (p, 0, 0.0, 6.0, true, row (0, 0.0, 3.0), at) && p.layers[0].loops == 2 && polyLayerBeats (p, 0) == 12.0, "poly ratio: into a bar");
        is ("(1 2 3) (4 5)", 4.0, 6.0, "a bar shares its time");
        check (polyShareOut (p, 0, 6.0, 12.0) && p.layers[0].length == 0.0 && p.layers[0].loops == 1 && polyLayerBeats (p, 0) == 6.0 && p.layers[0].numHits == 3, ("poly ratio: a bar out: " + p.layers[0].patternText()).c_str());
        check (! polyShareOut (p, 0, 0.0, 6.0), "poly ratio: something stays");
        check (p.layers[1] == other, "poly ratio: the other layer stays");
        // Anything goes anywhere: never longer, never broken.
        std::mt19937 dice (7);
        auto pick = [&] (double most) { return std::floor (std::uniform_real_distribution<double> (0.0, most) (dice) * 12.0) / 12.0; };
        p = rhythm ("1 (2 3 (4 -)) - 5!", "(1 2 3) 4 (5 6)");
        int in = 0, out = 0;
        for (int k = 0; k < 3000; ++k)
        {
            const int to = k % 2;
            const double a = pick (5.5), b = a + 0.25 + pick (5.75 - a), c = pick (5.5), d = c + 0.25 + pick (5.75 - c);
            const auto was = p;
            const auto piece = polyPartOf (p, 1 - to, a, b);
            if (p.layers[(size_t) to].numHits < 60 && polyShareIn (p, to, c, d, k % 3 != 0, piece, at))
            {
                ++in;
                check (at.first > -1.0e-9 && at.second > at.first && at.second < 6.0 + 1.0e-9, "poly ratio: where it went");
            }
            else if (polyShareOut (p, to, c, d)) ++out;
            else check (p == was, "poly ratio: not done = nothing changed");
            const auto& l = p.layers[(size_t) to];
            if (! (l.length == 0.0 && l.loops == 1 && p.cycleBeats == 6.0 && l.numHits > 0 && p.layers[(size_t) (1 - to)] == was.layers[(size_t) (1 - to)] && polyFromText (polyToText (p)) == p))
            { check (false, ("poly ratio: anything anywhere: " + l.patternText()).c_str()); break; }
        }
        check (in > 300 && out > 300, "poly ratio: both ways were tried");
    }
    // One layer only, but it lasts whole cycles: it stays in the cycle, a bar per cycle, and nothing sounds different.
    {
        p = rhythm ("1", "(- 2 3 4 5) -");
        p.cycleBeats = 1.0;
        p.accentFirst = true;
        const auto whole = piece (p, 1, 0.0, 1.0), half = piece (p, 1, 0.0, 0.5);
        const auto one = p;
        for (int times = 2; times <= 4; ++times)
            check (put (p, 1, times - 1.0, whole) && p.layers[1].length == 0.0 && ! p.layers[1].ownBars && p.layers[1].loops == times && polyLayerBeats (p, 1) == times && p.cycleBeats == 1.0
                   && p.layers[0] == one.layers[0] && same (hitsOf (p, 1, 0.0, 12.0), hitsOf (one, 1, 0.0, 12.0)), ("poly part: a whole cycle pasted stays in the cycle: " + p.layers[1].patternText()).c_str());
        check (polyFromText (polyToText (p)) == p, "poly part: in the cycle, saved and read again");
        check (polyRemovePart (p, { { 1, 0.0 } }, 1.0) && p.layers[1].length == 0.0 && p.layers[1].loops == 3 && ! p.layers[1].ownBars, "poly part: a cycle taken out, still in the cycle");
        p = one;
        check (put (p, 1, 1.0, half) && p.layers[1].length == 1.5 && put (p, 1, 1.5, half) && p.layers[1].length == 0.0 && p.layers[1].loops == 2, "poly part: half a cycle has its own length, two halves are in the cycle again");
        p = one;
        p.layers[1].length = 1.0;
        p.layers[1].lengthUnit = kPolyGrid;   // picked by hand: beats
        check (put (p, 1, 1.0, whole) && p.layers[1].length == 2.0, "poly part: a length picked by hand stays one");
    }
    // Half a beat between beats: a bar of its own, the beats stay beats.
    p = rhythm ("(1 2 3 4) 2 3 4 5 6", "1 2 3 4 5 6");
    check (put (p, 0, 1.0, piece (p, 0, 0.0, 0.5)) && p.layers[0].patternText() == "(1 2 3 4) (5 6) (7 8 9 10 11)" && polyBarBeats (p, 0, 1) == 0.5 && polyLayerBeats (p, 0) == 6.5,
           ("poly part: half a beat: " + p.layers[0].patternText()).c_str());
    // Next to a bar as long: a new bar like it, with its accent.
    p = rhythm ("(1 2 3 4 5 6 7) (1 2 3 4 5 6 7 8 9)", "1 2 3 4 5 6");
    p.accentFirst = true;
    p.layers[0].loops = 2;
    p.layers[0].ownBars = true;
    p.layers[0].barBeats[0] = 3.5;
    p.layers[0].barBeats[1] = 4.5;
    check (polySetPattern (p.layers[0], p.layers[0].patternText()) && put (p, 0, 3.5, piece (p, 0, 0.0, 3.5)) && p.layers[0].loops == 3 && polyBarBeats (p, 0, 1) == 3.5 && polyBarBeats (p, 0, 2) == 4.5
           && polyAccented (p, p.layers[0], 7) && polyAccented (p, p.layers[0], 14), "poly part: a whole bar is a new bar");
    // The first beat is loud (Accent bar starts): so is its copy. A silent one gets no accent.
    p = rhythm ("(1 2) 3 4 5 6 7", "- 2 3 4 5 6");
    p.accentFirst = true;
    check (put (p, 0, 2.0, piece (p, 0, 0.0, 1.0)) && put (p, 1, 2.0, piece (p, 1, 0.0, 1.0)) && p.layers[0].patternText() == "(1 2) 3 (4! 5) 6 7 8 9" && p.layers[1].patternText() == "- 2 - 4 5 6 7",
           ("poly part: a loud start stays loud: " + p.layers[0].patternText() + " | " + p.layers[1].patternText()).c_str());
    // Taken out with its time: a step, a part of a step, on every layer, over the end, everything.
    p = rhythm ("1 (2 3 4 5) 6 7 8 9", "1 2 3 4 5 6");
    check (polyRemovePart (p, { { 0, 2.0 } }, 2.0) && p.layers[0].patternText() == "1 (2 3 4 5) 6 7" && polyLayerBeats (p, 0) == 4.0 && p.cycleBeats == 6.0 && polyLayerBeats (p, 1) == 6.0,
           ("poly part: two steps out: " + p.layers[0].patternText()).c_str());
    check (polyRemovePart (p, { { 0, 1.5 } }, 0.5) && p.layers[0].patternText() == "1 (2 3) (4 5)" && polyLayerBeats (p, 0) == 3.5, ("poly part: half a step out: " + p.layers[0].patternText()).c_str());
    p = rhythm ("1 2 3 4 5 6", "1 2 (3 4) 5 6 7");
    check (polyRemovePart (p, { { 0, 0.0 }, { 1, 0.0 } }, 2.0) && p.cycleBeats == 6.0 && p.layers[0].length == 4.0 && p.layers[1].length == 4.0 && p.layers[1].patternText() == "(1 2) 3 4 5",
           "poly part: out of two layers, the cycle stays");
    check (polyRemovePart (p, { { 1, 3.0 } }, 2.0) && p.layers[1].patternText() == "1 2" && polyLayerBeats (p, 1) == 2.0, ("poly part: out over the end: " + p.layers[1].patternText()).c_str());
    {
        const auto old = p;
        check (! polyRemovePart (p, { { 0, 0.0 } }, 4.0) && ! polyRemovePart (p, { { 1, 0.0 } }, 3.0) && p == old, "poly part: a layer is never emptied");
    }
    // The part that repeats stays on its notes: a layer of 8 beats, beats 4 to 6 repeat.
    auto loop = [] (double from, double to, double at, double removed, double added, double offset = 0.0)
    {
        const auto [a, b] = polyLoopAfter (from, to, offset, 8.0, at, removed, added);
        return polyBeatsText (a) + " to " + polyBeatsText (b);
    };
    checkEq (loop (4, 6, 1, 0, 1), std::string ("5 to 7"), "loop: a beat before it");
    checkEq (loop (4, 6, 4, 0, 1), std::string ("5 to 7"), "loop: a beat right before it stays outside");
    checkEq (loop (4, 6, 6, 0, 1), std::string ("4 to 6"), "loop: a beat right after it");
    checkEq (loop (4, 6, 7, 0, 1), std::string ("4 to 6"), "loop: a beat later on");
    checkEq (loop (4, 6, 5, 0, 1), std::string ("4 to 7"), "loop: a beat inside it");
    checkEq (loop (4, 6, 1, 0.5, 0), std::string ("3 1/2 to 5 1/2"), "loop: half a beat out before it");
    checkEq (loop (4, 6, 6, 2, 0), std::string ("4 to 6"), "loop: what comes after it goes");
    checkEq (loop (4, 6, 3, 2, 0), std::string ("3 to 4"), "loop: its first beat goes too");
    checkEq (loop (4, 6, 4, 2, 0), std::string ("4 to 4"), "loop: all of it goes");
    checkEq (loop (4, 8, 8, 0, 1), std::string ("4 to 8"), "loop: up to the end, a beat more there");
    checkEq (loop (0, 8, 0, 0, 1), std::string ("1 to 9"), "loop: from the start, a beat more before it");
    checkEq (loop (12, 14, 1, 0, 1), std::string ("14 to 16"), "loop: in the second time round");
    checkEq (loop (4.5, 6.5, 1, 0, 1, 0.5), std::string ("5 1/2 to 7 1/2"), "loop: a layer with an offset");
    // Too much: nothing changes.
    p = rhythm ("1 2 3 4 5 6", "1 2 3 4 5 6");
    {
        PolyPart big { 100.0, { {} } };
        for (int k = 0; k < 5000; ++k) big.rows[0].push_back ({ PolyNode {}, 0.02 });
        const auto old = p;
        check (! put (p, 0, 2.0, big) && p == old, "poly part: too much, nothing changes");
    }
    p = rhythm ("(1 2 3 - - - - - -) 2 3 4 5 6", "(1 2 3 4 5 6) 2 3 4 5 6");
    // Silent, and the text.
    const auto before = p;
    check (polySilencePart (p, 1, 1.0, 3.0) && hitsOf (p, 1, 1.0, 3.0).empty() && same (hitsOf (p, 1, 3.0, 6.0), hitsOf (before, 1, 3.0, 6.0))
           && ! polySilencePart (p, 1, 1.0, 3.0), "poly part: silent");
    PolyPart part { 2.0, { polyPartOf (before, 0, 0.0, 2.0), polyPartOf (before, 1, 0.0, 2.0) } }, read;
    // A copy is exact: silent blocks stay silent, with the same parts.
    for (const char* block : { "-", "(- -)", "(- - (- -))", "((- - -) - 1!)", "(1 (- -) -)", "((1 -) (- - -) 4?50 -!)", "(- (- (- 1)))" })
    {
        auto q = rhythm ((std::string (block) + " 2 3 4 5 6").c_str(), "1 2 3 4 5 6");
        auto blockAt = [&] (int layer, size_t k) { return polyPatternText ({ polyStepsOf (q.layers[(size_t) layer])[k] }); };
        std::vector<PolyNode> one;
        parsePolyPattern (block, one);
        const auto want = polyPatternText (one);
        PolyPart back;
        check (polyPartFromText (polyPartToText (piece (q, 0, 0.0, 1.0)), back) && put (q, 1, 2.0, back) && put (q, 0, 6.0, back)
               && blockAt (1, 2) == want && blockAt (0, 6) == want && blockAt (0, 0) == want, (std::string ("poly part: an exact copy of ") + block + ": " + q.layers[1].patternText()).c_str());
    }
    check (polyPartFromText (polyPartToText (part), read) && polyPartToText (read) == polyPartToText (part) && read.rows.size() == 2, "poly part: text and back");
    for (const char* bad : { "", "hello", "PART 2", "PART 2\nB 2\n", "PART 2\nB nan\nR\n", "PART 2\nB 1\nR\nS 5 0 1\n", "PART 2\nB 1\nR\nS x\n", "PART 2\nB 1\nR\nS 1 0 1 2\n", "PART 2\nB 1\nR\n", "POLY 1\nL 3" })
        check (! polyPartFromText (bad, read), "poly part: other text is not taken");

    // Any piece of one random layer into another, at any start or end of a hit, or inside one: its hits come at the copy's times,
    // those before it stay, those after it play later. Every hit keeps its length and chance.
    std::mt19937 dice (7);
    auto roll = [&] (int n) { return (int) (dice() % (unsigned) n); };
    int done = 0, refused = 0;
    for (int round = 0; round < 3000; ++round)
    {
        auto randomPattern = [&]
        {
            std::string t;
            for (int s = 0, steps = 1 + roll (8); s < steps; ++s)
            {
                const int parts = 1 + roll (9);
                t += parts == 1 ? "" : "(";
                for (int k = 0; k < parts; ++k) t += roll (4) == 0 ? "- " : roll (6) == 0 && parts > 1 ? "(1 2 3) " : roll (8) == 0 ? "1?50 " : roll (9) == 0 && parts > 1 ? "(- - (- 1!)) " : "1 ";
                t += parts == 1 ? "" : ") ";
            }
            return t;
        };
        auto q = rhythm (randomPattern().c_str(), randomPattern().c_str());
        if (roll (3) == 0) q.layers[1].offset = 0.25 * roll (5) - 0.5;
        if (roll (4) == 0) polySetLoops (q.layers[1], 2);
        const double length = polyLayerBeats (q, 1), offset = q.layers[1].offset;
        std::vector<double> from, to { 0.0, length };
        polyForEachHit (q, 0, 0.0, 6.0, [&] (double t, int, long long, double) { from.push_back (t); });
        for (double t : q.layers[1].hitAt) to.push_back (t * length);
        const double a = from[(size_t) roll ((int) from.size())];
        double at = to[(size_t) roll ((int) to.size())];
        if (roll (5) == 0) at = std::min (length, at + 0.125);
        double b = roll (2) == 0 ? 6.0 : from[(size_t) roll ((int) from.size())];
        if (b <= a) b = 6.0;
        const double beats = b - a;
        const auto old = q;
        // One time through a layer, from its own start, every hit and rest: when, how long, silent, chance, accent.
        auto once = [] (const Polyrhythm& r, int layer)
        {
            std::vector<std::array<double, 5>> out;
            const auto& l = r.layers[(size_t) layer];
            const double all = polyLayerBeats (r, layer);
            for (size_t k = 0; k < l.hitAt.size(); ++k) out.push_back ({ l.hitAt[k] * all, l.hitLength[k] * all, (double) l.hitRest[k], (double) l.hitChance[k], (double) l.hitAccent[k] });
            return out;
        };
        const auto part = piece (q, 0, a, b);
        if (! put (q, 1, at, part)) { ++refused; check (q == old, "poly part: refused = nothing changes"); continue; }
        ++done;
        std::vector<std::array<double, 5>> want, rest;
        for (const auto& h : once (old, 1))
        {
            if (h[0] > at - 1.0e-7) continue;
            want.push_back ({ h[0], std::min (h[1], at - h[0]), h[2], h[3], h[4] });   // a hit it goes into ends there
            if (h[0] + h[1] > at + 1.0e-7) rest.push_back ({ at + beats, h[0] + h[1] - at, 1.0, 100.0, 0.0 });   // and is silent after it
        }
        for (const auto& h : once (old, 0)) if (h[0] > a - 1.0e-7 && h[0] < b - 1.0e-7) want.push_back ({ h[0] + at - a, h[1], h[2], h[3], h[4] });
        want.insert (want.end(), rest.begin(), rest.end());
        for (const auto& h : once (old, 1)) if (h[0] > at - 1.0e-7) want.push_back ({ h[0] + beats, h[1], h[2], h[3], h[4] });
        const auto got = once (q, 1);
        bool good = got.size() == want.size() && std::abs (polyLayerBeats (q, 1) - length - beats) < 1.0e-6;
        for (size_t k = 0; good && k < got.size(); ++k) for (size_t v = 0; v < 5; ++v) good = good && std::abs (got[k][v] - want[k][v]) < 1.0e-6;
        check (good, ("poly part: every hit in its place (" + std::to_string (round) + "): " + old.layers[1].patternText() + " -> " + q.layers[1].patternText()).c_str());
        check (q.layers[0] == old.layers[0] && q.layers[1].offset == offset && q.cycleBeats == old.cycleBeats, "poly part: the other layer stays");
        // Taken out again (Backspace): what was there before, at its times.
        auto listSame = [] (const std::vector<std::array<double, 5>>& x, const std::vector<std::array<double, 5>>& y)
        {
            bool all = x.size() == y.size();
            for (size_t k = 0; all && k < x.size(); ++k) for (size_t v = 0; v < 5; ++v) all = all && std::abs (x[k][v] - y[k][v]) < 1.0e-6;
            return all;
        };
        if (rest.empty())
        {
            auto back = q;
            check (polyRemovePart (back, { { 1, at } }, beats) && listSame (once (back, 1), once (old, 1)) && std::abs (polyLayerBeats (back, 1) - length) < 1.0e-6 && back.layers[0] == old.layers[0],
                   ("poly part: taken out again (" + std::to_string (round) + "): " + back.layers[1].patternText()).c_str());
        }
        if (round % 10 == 0) check (polyFromText (polyToText (q)).layers[1].patternText() == q.layers[1].patternText(), "poly part: saved and read");
    }
    std::printf ("  poly part: %d put in, %d refused (a block shorter than 1/64 beat)\n", done, refused);
    check (done > 2850, "poly part: nearly every piece goes in");   // refused: a block would get shorter than 1/64 beat
}

// Beats are shown as fractions; time added at the end moves no hit.
static void testPolyFractions()
{
    using namespace gl;
    const std::pair<double, const char*> shown[] = { { 14.5, "14 1/2" }, { 4.0, "4" }, { 0.0, "0" }, { 0.5, "1/2" }, { -0.125, "-1/8" }, { -1.5, "-1 1/2" }, { 1.0 / 3.0, "1/3" },
                                                     { 0.725, "29/40" }, { 14.5 / 20.0 / 9.0, "29/360" }, { 256.0, "256" }, { 4.25, "4 1/4" }, { 255.0 + 2.0 / 7.0, "255 2/7" } };
    const std::pair<double, const char*> lengths[] = { { 26.0, "26/4 = 26 beats = 104 16ths = 208 32nds = 416 64ths" }, { 0.75, "3/16 = 3/4 beat = 3 16ths = 6 32nds = 12 64ths" },
        { 0.25, "1/16 = 1/4 beat = 1 16th = 2 32nds = 4 64ths" }, { 0.125, "1/32 = 1/8 beat = 1 32nd = 2 64ths" }, { 1.0 / 3.0, "1/3 beat = 1 8th triplet = 2 16th triplets = 4 32nd triplets" },
        { 4.0 + 1.0 / 3.0, "4 1/3 beats = 13 8th triplets = 26 16th triplets = 52 32nd triplets" }, { 0.2, "1/5 beat = 1 16th quintuplet = 2 32nd quintuplets = 4 64th quintuplets" }, { 1.0 / 9.0, "1/9 beat" } };
    for (const auto& [v, text] : lengths) checkEq (polyLengthText (v), std::string (text), "a length in every size of note");
    for (const auto& [v, text] : shown)
    {
        checkEq (polyBeatsText (v), std::string (text), "beats as a fraction");
        check (std::abs (polyBeatsFromText (text) - v) < 1.0e-9, (std::string ("beats from ") + text).c_str());
    }
    check (polyBeatsFromText ("29/2") == 14.5 && polyBeatsFromText ("14.5 beats") == 14.5 && polyBeatsFromText ("- 1/2") == -0.5 && polyBeatsFromText ("7 1/2 beats") == 7.5
           && polyBeatsFromText ("") == 0.0 && polyBeatsFromText ("beats") == 0.0 && polyBeatsFromText ("1/0") == 0.0, "beats from typed text");

    Polyrhythm p;
    p.numLayers = 2;
    p.cycleBeats = 14.5;
    std::string twenty;
    for (int i = 0; i < 20; ++i) twenty += "(1 2 3 - -) ";
    check (polySetPattern (p.layers[0], twenty) && polySetPattern (p.layers[1], "1 2 3"), "add time: patterns");
    const auto old = p;
    auto times = [] (const Polyrhythm& q, double from, double to)
    {
        std::vector<double> out;
        polyForEachHit (q, 0, from, to, [&] (double t, int k, long long, double) { if (! q.layers[0].hitRest[(size_t) k]) out.push_back (t); });
        return out;
    };
    check (polyAddRest (p, 0, 0, 0.5) && std::abs (polyLayerBeats (p, 0) - 15.0) < 1.0e-9 && p.layers[1] == old.layers[1], "add time: 14 1/2 + 1/2 = 15 beats, the other layer stays");
    const auto a = times (old, 0.0, 14.5), b = times (p, 0.0, 15.0), again = times (p, 15.0, 30.0);
    bool same = a.size() == 60 && b.size() == 60 && again.size() == 60;
    for (size_t i = 0; same && i < a.size(); ++i) same = std::abs (a[i] - b[i]) < 1.0e-9 && std::abs (a[i] + 15.0 - again[i]) < 1.0e-9;
    check (same, "add time: every hit keeps its time, the next round starts later");
    check (polyBeatsAsMeter (polyBarBeats (p, 0, 0)) == "29/8" && polyBeatsAsMeter (polyBarBeats (p, 0, 1)) == "1/8", "add time: a 29/8 bar and a 1/8 bar");
    check (polyRemoveBar (p, 0, 1) && times (p, 0.0, 14.5) == a, "add time: taken away again");
    {
        auto q = p;
        const int bars = q.layers[0].loops;
        const double before = polyLayerBeats (q, 0);
        int n = 0, unit = 0;
        check (polyReadMeter (" 7 / 8", n, unit) && n == 7 && unit == 8, "new bar: 7/8 is read");
        for (const char* bad : { "", "7", "/8", "7/", "0/4", "7/0", "7/8/2", "x/4", "3/17", "99999/4" }) check (! polyReadMeter (bad, n, unit), bad);
        check (polyAppendBar (q, 0, 7, 8) && q.layers[0].loops == bars + 1 && std::abs (polyBarBeats (q, 0, bars) - 3.5) < 1.0e-9
               && polyStepsPerBar (q.layers[0])[(size_t) bars] == 7 && std::abs (polyLayerBeats (q, 0) - before - 3.5) < 1.0e-9 && q.layers[1] == p.layers[1],
               "new bar: 7/8 at the end = 7 steps, 3 1/2 beats, the other layer stays");
        for (int b = 0; b < bars; ++b) check (std::abs (polyBarBeats (q, 0, b) - polyBarBeats (p, 0, b)) < 1.0e-9, "new bar: the bars before it keep their length");
        check (polyAppendBar (q, 0, 3, 16) && polyBarBeats (q, 0, bars + 1) == 0.75 && polyFromText (polyToText (q)) == q, "new bar: 3/16, and it is saved");
        {
            auto r = q;
            const int last = bars + 1;   // the 3/16 bar
            check (polySetBarMeter (r, 0, last, 7, 8) && polyBarBeats (r, 0, last) == 3.5 && polyStepsPerBar (r.layers[0])[(size_t) last] == 7
                   && polyBarBeats (r, 0, bars) == 3.5 && r.layers[0].loops == q.layers[0].loops, "typed bar: 3/16 becomes 7/8 with 7 steps, the others stay");
            polyToggleRest (r.layers[0], r.layers[0].numHits - 7);   // its first step is silent
            check (polySetBarMeter (r, 0, last, 5, 8) && polyBarBeats (r, 0, last) == 2.5 && r.layers[0].hitRest[(size_t) (r.layers[0].numHits - 5)], "typed bar: steps as long as before keep what they were");
            polyAddRest (r, 0, last, 1.0);
            const int hits = r.layers[0].numHits;
            check (polySetBarMeter (r, 0, last + 1, 3, 8) && r.layers[0].numHits == hits + 2 && r.layers[0].hitRest[(size_t) (hits + 1)] && r.layers[0].hitRest[(size_t) hits - 1], "typed bar: a silent bar stays silent");
            const auto same = r;
            check (! polySetBarMeter (r, 0, 999, 7, 8) && ! polySetBarMeter (r, 0, 0, 1, 32) && r == same, "typed bar: a wrong one changes nothing");
        }
        const auto full = q;
        check (! polyAppendBar (q, 0, 1, 32) && ! polyAppendBar (q, 9, 4, 4) && ! polyAppendBar (q, 0, 300, 4) && q == full, "new bar: a wrong one changes nothing");
    }
    check (! polyAddRest (p, 0, 0, 0.1) && ! polyAddRest (p, 5, 0, 1.0), "add time: not too short, no wrong layer");

    // New bars inside a layer: no hit moves; joined again = as before.
    p = old;
    check (polySplitBar (p, 0, 0, 7) && polySplitBar (p, 0, 1, 7), "accents: on steps 8 and 15");
    check (p.layers[0].loops == 3 && std::abs (polyBarBeats (p, 0, 0) - 0.725 * 7) < 1.0e-9 && std::abs (polyBarBeats (p, 0, 2) - 0.725 * 6) < 1.0e-9
           && std::abs (polyLayerBeats (p, 0) - 14.5) < 1.0e-9 && p.layers[1] == old.layers[1], "accents: bars of 7, 7 and 6 steps, as long as before");
    auto close = [] (const std::vector<double>& x, const std::vector<double>& y)
    {
        bool ok = x.size() == y.size();
        for (size_t i = 0; ok && i < x.size(); ++i) ok = std::abs (x[i] - y[i]) < 1.0e-7;
        return ok;
    };
    check (close (times (p, 0.0, 29.0), times (old, 0.0, 29.0)), "accents: every hit keeps its time");
    int louder = 0;
    p.accentFirst = true;
    for (int k = 0; k < p.layers[0].numHits; ++k) louder += polyAccented (p, p.layers[0], k) ? 1 : 0;
    check (louder == 3, "accents: three louder hits");
    p.accentFirst = old.accentFirst;
    const auto saved = polyFromText (polyToText (p));
    check (saved.layers[0].loops == 3 && close (times (saved, 0.0, 14.5), times (old, 0.0, 14.5)), "accents: saved and read again");
    check (polyJoinBar (p, 0, 2) && polyJoinBar (p, 0, 1) && p.layers[0] == old.layers[0],
           "accents: both taken away = as before");
    check (polySplitBar (p, 0, 0, 1) && polyJoinBar (p, 0, 1) && p.layers[0].patternText() == old.layers[0].patternText(), "accents: a bar of one step joins as one step again");
    check (! polySplitBar (p, 0, 0, 0) && ! polySplitBar (p, 0, 0, 20) && ! polySplitBar (p, 0, 1, 1) && ! polyJoinBar (p, 0, 0), "accents: not on the first step or outside");
    // One accent at a time: the owner's layers, a bar of 14 1/2 beats and one of 1/2 with other steps.
    auto two = polyFromText ("POLY 1\nC 12.5 82 1 0.8 0 0 160 5 4\nL 30 0 2 79 0.8 0 0 0 7.5 1 420 1 0\nP 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30\n"
                             "L 2 0 5 76 0.8 0 0 0 0 2 0 2 0\nP (1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20) (21 22 23)\nN 14.5 0.5\n");
    auto marks = [] (const Polyrhythm& q)
    {
        std::string out;
        for (int i = 0; i < q.numLayers; ++i)
            for (int k = 0; k < q.layers[(size_t) i].numHits; ++k)
                if (polyAccented (q, q.layers[(size_t) i], k)) out += std::to_string (i + 1) + ":" + std::to_string (k + 1) + " ";
        return out;
    };
    const auto before = two;
    check (marks (two) == "1:1 2:1 2:21 ", "one accent: all bar starts at first");
    check (polyToggleAccent (two, 1, 0) && marks (two) == "1:1 2:21 ", "one accent: bar 1 off, the others stay");
    check (polyToggleAccent (two, 1, 20) && marks (two) == "1:1 " && two.layers[1].loops == 2, "one accent: bar 2 off; it stays a bar");
    check (polyFromText (polyToText (two)) == two, "one accent: saved and read again");
    check (polyToggleAccent (two, 1, 0) && marks (two) == "1:1 2:1 " && two.layers[1] != before.layers[1] && polyToggleAccent (two, 1, 0), "one accent: a bar start on again");
    check (polyToggleAccent (two, 0, 0) && ! two.accentFirst && marks (two).empty() && ! polyHasAccents (two), "one accent: the last one off = the switch off");
    check (polyToggleAccent (two, 1, 7) && marks (two) == "2:8 " && two.layers[1].loops == 2 && ! two.accentFirst, "one accent: on step 8, and no new bar");
    check (two.layers[1].patternText() == "(1 2 3 4 5 6 7 8! 9 10 11 12 13 14 15 16 17 18 19 20) (21 22 23)", "one accent: a ! in the text");
    check (polyToggleAccent (two, 1, 21) && marks (two) == "2:8 2:22 " && polyFromText (polyToText (two)) == two, "one accent: inside a short bar, saved and read again");
    check (polyAddBar (two, 1, 0) && marks (two) == "2:8 2:28 2:42 ", "one accent: a copied bar copies its accents");
    check (polyRemoveBar (two, 1, 0) && marks (two) == "2:8 2:22 ", "one accent: a removed bar leaves the others alone");
    two.accentFirst = true;   // the switch: the bar starts too
    check (marks (two) == "1:1 2:1 2:8 2:21 2:22 ", "one accent: the switch adds the bar starts");
    check (polySplitBar (two, 1, 0, 7) && polyToggleAccent (two, 1, 7) && marks (two) == "1:1 2:1 2:21 2:22 ", "one accent: a bar start with its own accent goes off at once");
    check (polyJoinBar (two, 1, 1) && marks (two) == "1:1 2:1 2:21 2:22 " && two.layers[1].loops == 2, "one accent: joined, the others stay");
    polyClearAccents (two);
    check (marks (two).empty() && two.layers[1].patternText() == before.layers[1].patternText(), "one accent: all cleared");
    check (! polyToggleAccent (two, 1, 23) && ! polyToggleAccent (two, 1, -1) && ! polyToggleAccent (two, 7, 0), "one accent: nothing outside");
    {
        // On a part inside a step; it stays on its note when the note is divided, silenced or copied.
        Polyrhythm q;
        q.numLayers = 1; q.cycleBeats = 4.0; q.accentFirst = false;
        polySetPattern (q.layers[0], "1 (2 3 (4 5)) 6 7");
        const auto tree = polyStepsOf (q.layers[0]);
        check (polyHitOfPath (tree, { 1 }) == 1 && polyHitOfPath (tree, { 1, 2 }) == 3 && polyHitOfPath (tree, { 1, 2, 1 }) == 4 && polyHitOfPath (tree, { 3 }) == 6
               && polyHitOfPath (tree, { 4 }) == -1 && polyHitOfPath (tree, { 0, 0 }) == -1 && polyHitOfPath (tree, {}) == -1, "own accent: which hit a block is");
        check (polyToggleAccent (q, 0, 4) && marks (q) == "1:5 " && q.layers[0].patternText() == "1 (2 3 (4 5!)) 6 7", "own accent: on a part inside a part");
        polySetChance (q.layers[0], 4, 50);
        check (q.layers[0].patternText() == "1 (2 3 (4 5!?50)) 6 7" && polyFromText (polyToText (q)) == q, "own accent: with a chance");
        polyToggleRest (q.layers[0], 4);
        check (q.layers[0].patternText() == "1 (2 3 (4 -!)) 6 7", "own accent: a silent note keeps it");
        polyToggleRest (q.layers[0], 4);
        polySetParts (q.layers[0], 4, 3, true);
        check (q.layers[0].patternText() == "1 (2 3 (4 (5! 6 7))) 8 9" && marks (q) == "1:5 ", "own accent: divided, the first part has it");
        polySetParts (q.layers[0], 4, 1, false);
        check (q.layers[0].patternText() == "1 (2 3 (4 5!)) 6 7", "own accent: one note again, still there");
        check (polyBarBeats (q, 0, 0) == 4.0 && q.layers[0].loops == 1, "own accent: no bar was made");
        // A stretch copied to another place, also as text.
        PolyPart part, back;
        part.beats = 1.0;
        part.rows = { polyPartOf (q, 0, 1.0, 2.0) };
        check (polyPartFromText (polyPartToText (part), back) && polyInsertPart (q, { { 0, 2.0 } }, back) && marks (q) == "1:5 1:9 ", "own accent: a copied stretch has it too");
        check (! polyPartFromText ("PART 1\nB 1\nR\nH 0 1 0 100\n", back), "own accent: text of another version is not taken");
        // Written into the tab: only those notes are accented.
        Phrase phrase;
        Instrument inst;
        phrase.lengthBeats = 16.0;
        writePolyrhythm (phrase, inst, q, 0.0, 1);
        std::string loud;
        for (const auto& n : phrase.notes) loud += n.accent ? '!' : '.';
        check (std::count (loud.begin(), loud.end(), '!') == 2, "own accent: written into the tab");
        polyClearAccents (q);
        phrase.notes.clear();
        writePolyrhythm (phrase, inst, q, 0.0, 1);
        check (! phrase.notes.empty() && phrase.notes[0].velocity == 100, "own accent: none = every note as loud");
    }
    {
        // A layer that is as long as the cycle again after a change goes back to the cycle.
        auto c = polyFromText ("POLY 1\nC 4 120 0 0.8 0 0 160 5 1\nM 0 10 0 1\nL 4 0 5 36 0.8 0 0 0 0 0 0 1 0\nP 1 2 3 4\nL 3 0 5 36 0.8 0 0 0 0 1 0 1 0\nP 1 2 3\n");
        const auto start = c;
        check (polyAddInTime (c, 0, 0, 3, 1.0) && c.layers[0].length == 5.0 && c.cycleBeats == 4.0, "back to the cycle: one beat more = its own length");
        check (polyRemoveInTime (c, 0, 0, { 4 }) && c == start, "back to the cycle: the beat away = in the cycle, as before");
        check (polySetBarBeats (c, 0, 0, 3.5) && c.layers[0].length == 3.5 && polySetBarBeats (c, 0, 0, 4.0) && c.layers[0].length == 0.0, "back to the cycle: a bar as long as the cycle");
        check (polyAppendBar (c, 0, 4, 4) && polyRemoveBar (c, 0, 1) && c.layers[0].length == 0.0, "back to the cycle: a bar added and removed");
    }
    // Writing in time: beats added and parts taken away; every other hit keeps its time.
    {
        Polyrhythm w;
        w.numLayers = 1;
        w.cycleBeats = 1.0;
        w.bpm = 113.0;
        polySetSteps (w.layers[0], 1);
        auto text = [&w] { std::string s = w.layers[0].patternText() + " |"; for (int b = 0; b < w.layers[0].loops; ++b) s += " " + polyBeatsText (polyBarBeats (w, 0, b)); return s; };
        auto is = [&] (const char* want, const char* what) { check (text() == want, (std::string ("in time: ") + what + ": " + text()).c_str()); };
        auto divide = [&w] (std::vector<int> path, int parts)
        {
            auto tree = polyStepsOf (w.layers[0]);
            auto* n = &tree[(size_t) path[0]];
            for (size_t k = 1; k < path.size(); ++k) n = &n->parts[(size_t) path[k]];
            n->parts.assign ((size_t) parts, PolyNode {});
            check (polyStoreSteps (w.layers[0], tree), "in time: divided");
        };
        check (polyAddInTime (w, 0, 0, 0, 1.0) && polyAddInTime (w, 0, 0, 1, 1.0), "in time: two beats more");
        is ("1 2 3 | 3", "three beats, the cycle goes along");
        check (w.cycleBeats == 3.0 && w.layers[0].length == 0.0 && w.bpm == 113.0, "in time: the tempo stays");
        divide ({ 2 }, 8);
        const auto was = times (w, 0.0, 3.0);
        for (int k = 0; k < 5; ++k) check (polyRemoveInTime (w, 0, k == 0 ? 0 : 1, k == 0 ? std::vector<int> { 2, 7 } : std::vector<int> { 7 - k }), "in time: a part away");
        is ("(1 2) (3 4 5) | 2 3/8", "8 parts minus 5 = 3 fast hits");
        auto now = times (w, 0.0, 2.375);
        check (now.size() == 5 && std::equal (now.begin(), now.end(), was.begin(), [] (double a, double b) { return std::abs (a - b) < 1.0e-9; }), "in time: the other hits keep their times");
        check (std::abs (times (w, 2.375, 2.4).at (0) - 2.375) < 1.0e-9, "in time: then it starts again at once");
        check (polyFromText (polyToText (w)) == w, "in time: saved and read again");
        w.accentFirst = true;
        check (marks (w) == "1:1 ", "in time: the new bar has no accent");
        check (polyAddInTime (w, 0, 1, 2, 1.0) && polyAddInTime (w, 0, 2, 0, 1.0), "in time: beats after the fast hits");
        is ("(1 2) (3 4 5) (6 7) | 2 3/8 2", "beats after the fast hits share a bar");
        check (polyAddInTime (w, 0, 1, 2, 1.0), "in time: before beats");
        is ("(1 2) (3 4 5) (6 7 8) | 2 3/8 3", "a beat before beats goes into their bar");
        divide ({ 2, 0 }, 4);
        check (polyAddInTime (w, 0, 2, 0, 1.0), "in time: after a divided beat");
        is ("(1 2) (3 4 5) ((6 7 8 9) 10 11 12) | 2 3/8 4", "after a divided beat");
        check (polyRemoveInTime (w, 0, 1, {}) && polyRemoveInTime (w, 0, 1, { 3 }), "in time: a bar and a beat away");
        is ("(1 2) ((3 4 5 6) 7 8) | 2 3", "a bar and a beat away");
        // One divided beat alone, then a beat more: the divided one is one step again.
        polySetPattern (w.layers[0], "(1 2 3 4)");
        w.layers[0].loops = 1; w.layers[0].ownBars = false; w.layers[0].barBeats.clear(); w.layers[0].plainBars.reset(); w.cycleBeats = 1.0;
        check (polyAddInTime (w, 0, 0, 0, 1.0), "in time: after one divided beat");
        is ("(1 2 3 4) 5 | 2", "one divided beat and a beat");
        check (polyRemoveInTime (w, 0, 0, { 1 }) && polyRemoveInTime (w, 0, 0, { 0 }) == false, "in time: the last step stays");
        // The owner's layer: steps of 29/40 beat, and other layers. A beat more has its own bar; only this layer gets longer.
        auto o = old;
        const auto before2 = times (o, 0.0, 14.5);
        check (polyAddInTime (o, 0, 0, 19, 1.0) && o.layers[0].loops == 2 && std::abs (polyLayerBeats (o, 0) - 15.5) < 1.0e-9 && o.layers[1] == old.layers[1] && o.cycleBeats == old.cycleBeats
               && close (times (o, 0.0, 14.5), before2), "in time: a beat after steps of another length");
        check (polyAddInTime (o, 0, 0, 4, 1.0) && o.layers[0].loops == 4 && std::abs (polyLayerBeats (o, 0) - 16.5) < 1.0e-9, "in time: a beat in the middle of them");
        // Long: more than the 16 bars and 1024 hits of before.
        Polyrhythm big;
        big.numLayers = 1;
        big.cycleBeats = 1.0;
        polySetSteps (big.layers[0], 1);
        bool room = true;
        for (int k = 0; k < 100 && room; ++k)
        {
            const int last = big.layers[0].loops - 1;
            room = polyAddInTime (big, 0, last, kMaxPolyPulses, 1.0) && polyAddInTime (big, 0, big.layers[0].loops - 1, kMaxPolyPulses, 0.75);
        }
        check (room && big.layers[0].loops == 200 && std::abs (polyLayerBeats (big, 0) - 176.0) < 1.0e-6 && polyFromText (polyToText (big)) == big, "in time: 200 bars");
        std::string many;
        for (int k = 0; k < 250; ++k) many += "(1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16) ";
        check (polySetPattern (big.layers[0], many) && big.layers[0].numHits == 4000, "poly limits: 4000 hits");
    }
    Polyrhythm tiny;
    tiny.numLayers = 1;
    tiny.cycleBeats = 1.0;
    check (polySetPattern (tiny.layers[0], "1 2 3 4 5 6 7 8") && ! polySplitBar (tiny, 0, 0, 1) && polySplitBar (tiny, 0, 0, 2), "accents: no bar under a 16th");
}

static void testPolyLimits()
{
    using namespace gl;
    auto p = std::make_unique<Polyrhythm>();
    polySetPulses (*p, { 256, 3 });
    p->cycleBeats = 256.0;
    std::vector<PolyNode> steps (256);
    for (auto& n : steps) n.parts.resize (16);
    steps[200].parts[2].rest = true;
    check (polyStoreSteps (p->layers[0], steps) && p->layers[0].pulses == 256 && p->layers[0].numHits == 4096 && p->layers[0].hitStep[4095] == 255,
           "poly limits: 256 steps, 4096 hits");
    auto more = steps;
    more[0].parts.resize (17);
    check (! polyStoreSteps (p->layers[0], more) && p->layers[0].numHits == 4096, "poly limits: 4097 hits are not taken");
    auto drift = std::make_unique<Polyrhythm> (*p);
    drift->layers[1].length = 1.25;
    check (polyLesson (*drift).what.find ("e+") == std::string::npos, "poly limits: big numbers are written out in Learn");
    std::string error;
    std::string text;
    for (int k = 0; k < 257; ++k) text += "x ";
    check (! polySetPattern (p->layers[1], text, &error) && error == "256 steps at most.", "poly limits: 257 steps are not taken");
    auto back = std::make_unique<Polyrhythm> (polyFromText (polyToText (*p)));
    check (back->cycleBeats == 256.0 && back->layers[0] == p->layers[0], "poly limits: the biggest layer is saved");

    // The hits of a part of time: the same as looking at every hit, also with an offset, an own length and a start before 0.
    p->layers[0].length = 7.0;
    for (double offset : { 0.0, 0.3, -0.45, 9.5 })
    {
        p->layers[0].offset = offset;
        const auto& l = p->layers[0];
        bool good = true;
        for (double from = -8.0; from < 15.0; from += 1.37)
        {
            const double to = from + 1.37;
            std::vector<std::tuple<double, int, long long>> expect, got;
            for (int k = 0; k < l.numHits; ++k)
                for (int m = -5; m < 5; ++m)
                    if (const double t = (l.hitAt[(size_t) k] + m) * 7.0 + offset; t >= from - 1.0e-9 && t < to - 1.0e-9)
                        expect.push_back ({ t, k, (long long) std::floor (t / 7.0 + 1.0e-9) });
            std::sort (expect.begin(), expect.end());
            polyForEachHit (*p, 0, from, to, [&] (double t, int k, long long loop, double) { got.push_back ({ t, k, loop }); });
            good = good && got.size() == expect.size();
            for (size_t i = 0; good && i < got.size(); ++i)
                good = std::abs (std::get<0> (got[i]) - std::get<0> (expect[i])) < 1.0e-9 && std::get<1> (got[i]) == std::get<1> (expect[i])
                       && std::get<2> (got[i]) == std::get<2> (expect[i]);
        }
        check (good, "poly limits: the hits of a part of time, in order");
    }

    auto room = std::make_unique<Polyrhythm>();
    polyReserve (*room);
    const auto* at = room->layers[0].hitAt.data();
    const auto* pattern = room->layers[0].pattern.data();
    *room = *p;
    const bool same = *room == *p;
    *room = Polyrhythm();
    *room = *p;
    check (same && *room == *p && room->layers[0].hitRest.capacity() >= (size_t) kMaxPolyHits, "poly limits: a copy is the same rhythm");
    polyReserve (*room);
    at = room->layers[0].hitAt.data();
    pattern = room->layers[0].pattern.data();
    const auto small = std::make_unique<Polyrhythm>();
    *room = *small;
    *room = *p;
    check (room->layers[0].hitAt.data() == at && room->layers[0].pattern.data() == pattern, "poly limits: copying needs no new memory");

    p->layers[0].length = p->layers[0].offset = 0.0;
    check (polyLineUps (*p).size() == 1, "poly limits: 4096 against 3 meet once");
    Phrase phrase;
    const auto w = writePolyrhythmAt (phrase, Instrument(), *p, 0.0, 1, 120.0, false);
    check (w.added == 4098, "poly limits: 4095 + 3 notes written (got " + std::to_string (w.added) + ")");
}

// Accents from the rhythm into the tab, and from the tab into the MIDI and the files.
static void testAccents()
{
    using namespace gl;
    const Instrument guitar;
    Polyrhythm p;
    polySetPulses (p, { 4 });
    polySetLoops (p.layers[0], 2);
    auto accentsOf = [] (const Phrase& phrase)
    {
        std::string s;
        for (const auto& n : phrase.notes) s += n.accent ? '>' : '.';
        return s;
    };
    auto velocities = [&] (const Phrase& phrase)
    {
        std::vector<int> v;
        for (const auto& e : renderPhrase (phrase, guitar, MidiSettings {}, 120.0))
            if ((e.data[0] & 0xF0) == 0x90 && e.data[2] > 0) v.push_back (e.data[2]);
        return v;
    };
    Phrase kept, plain;
    writePolyrhythm (kept, guitar, p, 0.0, 2);
    writePolyrhythm (plain, guitar, p, 0.0, 2, nullptr, false, false);
    checkEq (accentsOf (kept), std::string (">...>..."), "accents: the first hit of every bar is accented in the tab");
    checkEq (accentsOf (plain), std::string ("........"), "accents: not kept when not wanted");
    const auto loud = velocities (kept), even = velocities (plain);
    check (loud.size() == 8 && loud[0] == 120 && loud[1] == 80 && loud[4] == 120, "accents: clearly louder in the MIDI");
    check (even.size() == 8 && std::all_of (even.begin(), even.end(), [] (int v) { return v == 100; }), "accents: without them every note is as loud");
    p.accentFirst = false;
    Phrase off;
    writePolyrhythm (off, guitar, p, 0.0, 2);
    checkEq (accentsOf (off), std::string ("........"), "accents: Accent bar starts off = none");
    p.accentFirst = true;

    // One bar of split steps goes another way through the writing: accents there too.
    Polyrhythm one;
    polySetPulses (one, { 3 });
    polySetPattern (one.layers[0], "1 (2 3) 4");
    Phrase split;
    writePolyrhythm (split, guitar, one, 0.0, 2);
    checkEq (accentsOf (split), std::string (">...>..."), "accents: each time a layer of one bar starts again");

    checkEq (accentsOf (phraseFromText (phraseToText (kept))), accentsOf (kept), "accents: saved");
    {
        // A phrase from before accents: its note lines end one field earlier.
        std::istringstream lines (phraseToText (kept));
        std::string older;
        for (std::string line; std::getline (lines, line);) older += (line.rfind ("N ", 0) == 0 ? line.substr (0, line.rfind (' ')) : line) + "\n";
        const auto old = phraseFromText (older);
        check (old.notes.size() == 8 && accentsOf (old) == "........" && old.notes[5].velocity == 80 && old.notes[5].start == kept.notes[5].start,
               "accents: older phrases open as before, without accents");
    }
    kept.lengthBeats = 8.0;
    TabExportInfo info;
    const auto text = phraseToTextTab (kept, guitar, info);
    const auto row = text.substr (0, text.find ('|', text.find ("Tuning")));
    check (std::count (row.begin(), row.end(), '>') == 2, "accents: > in the text tab");
    const auto xml = phraseToMusicXml (kept, guitar, info);
    check (xml.find ("<accent/>") != std::string::npos && phraseToMusicXml (plain, guitar, info).find ("<accent/>") == std::string::npos, "accents: in MusicXML");
    check (phraseToPdf (kept, guitar, info) != phraseToPdf (plain, guitar, info)
           && phraseToSheetMusicPdf (kept, guitar, info, true) != phraseToSheetMusicPdf (plain, guitar, info, true), "accents: in the PDFs");

    // Re-time selection: the rhythm's accents, or the notes keep their own.
    Phrase riff;
    for (int k = 0; k < 4; ++k)
    {
        NoteEvent n;
        n.string = 2; n.fret = k; n.start = k; n.accent = k == 1;
        riff.notes.push_back (n);
    }
    p.layers[0].target = 0;
    Phrase own = riff;
    check (polyRetimeNotes (riff, { 0, 1, 2, 3 }, p, 2, nullptr, true) == 8 && accentsOf (riff) == ">...>...", "accents: re-timed notes get the rhythm's");
    check (polyRetimeNotes (own, { 0, 1, 2, 3 }, p, 2) == 8 && accentsOf (own) == ".>...>..", "accents: or keep their own");
}

static void testStepBeats()
{
    // Counted in other beats, a rhythm sounds the same: every hit at the same second.
    auto seconds = [] (const Polyrhythm& p, int layer, double beats)
    {
        std::vector<double> out;
        polyForEachHit (p, layer, 0.0, beats, [&] (double t, int, long long, double) { out.push_back (t * 60.0 / p.bpm); });
        std::sort (out.begin(), out.end());
        return out;
    };
    auto p = std::make_unique<Polyrhythm>();
    polySetPulses (*p, { 17, 4, 3 });
    p->cycleBeats = 13.0;
    p->bpm = 128.0;
    p->layers[1].length = 2.0;
    p->layers[1].offset = 0.25;
    polyAddBar (*p, 2, 0);
    polySetBarBeats (*p, 2, 1, 6.5);
    auto q = std::make_unique<Polyrhythm> (*p);
    check (polySetStepBeats (*q, 0, 1.0) && q->cycleBeats == 17.0 && std::abs (q->bpm - 128.0 * 17.0 / 13.0) < 1.0e-9, "1 step = 1 beat: 17 steps are 17 beats");
    bool same = true;
    for (int i = 0; i < 3; ++i)
    {
        const auto a = seconds (*p, i, 39.0), b = seconds (*q, i, 51.0);
        same = same && a.size() == b.size() && a.size() > 3;
        for (size_t k = 0; same && k < a.size(); ++k) same = std::abs (a[k] - b[k]) < 1.0e-6;
    }
    check (same, "1 step = 1 beat: every layer sounds the same");
    check (polySetStepBeats (*q, 0, 0.5) && q->cycleBeats == 8.5 && polySetStepBeats (*q, 0, 13.0 / 17.0) && std::abs (q->bpm - 128.0) < 1.0e-9
           && std::abs (q->cycleBeats - 13.0) < 1.0e-9, "1 step = an 8th, and back again");
    const auto before = polyToText (*q);
    check (! polySetStepBeats (*q, 0, 4.0) && polyToText (*q) == before, "1 step = ...: out of range changes nothing");
}

static void testPolyrhythm()
{
    // 3:2 over 4 beats: they meet once, on the counting grid of 6 (3 on 1 3 5, 2 on 1 4).
    Polyrhythm p;
    polySetPulses (p, { 3, 2 });
    checkEq (polyName (p), std::string ("3:2"), "poly: name");
    auto ups = polyLineUps (p);
    check (ups.size() == 1 && ups[0].phase == 0.0 && ups[0].layers.size() == 2, "poly: 3:2 meet once, at the start");
    checkEq (polyCountingGrid (p), 6, "poly: 3:2 counts in 6");
    check (polyGridHits (p, 0, 6) == std::vector<int> { 0, 2, 4 } && polyGridHits (p, 1, 6) == std::vector<int> { 0, 3 },
           "poly: 3:2 grid hits");
    const auto lesson = polyLesson (p);
    check (lesson.count.find ("not dif-fi-cult") != std::string::npos, "poly: 3:2 lesson has the spoken rhythm");
    check (lesson.meet.find ("together once a cycle") != std::string::npos, "poly: 3:2 lesson says where they meet");

    // 4:6 meet twice; 7:11 is too fine to count; an offset of half a step needs a finer grid.
    polySetPulses (p, { 4, 6 });
    checkEq ((int) polyLineUps (p).size(), 2, "poly: 4 and 6 meet twice");
    polySetPulses (p, { 7, 11 });
    checkEq (polyCountingGrid (p), 0, "poly: 7:11 has no countable grid");
    polySetPulses (p, { 3, 2 });
    p.layers[1].offset = 1.0;   // the 2 (one hit every 2 beats) comes 1 beat late
    checkEq (polyCountingGrid (p), 12, "poly: half a step late = grid of 12");
    check (polyLineUps (p).empty(), "poly: with that offset they never meet");
    check (std::abs (polyHitPhase (p, 1, 1) - 0.75) < 1.0e-9, "poly: offset moves the hits");

    // Mute and solo.
    polySetPulses (p, { 3, 2, 5 });
    p.layers[2].muted = true;
    checkEq (polyName (p), std::string ("3:2"), "poly: a muted layer is not heard");
    p.layers[1].solo = true;
    check (! polyAudible (p, 0) && polyAudible (p, 1), "poly: solo");

    // Speed up and Gaps.
    p.bpm = 60.0; p.rampOn = true; p.rampTo = 80.0; p.rampStep = 5.0; p.rampEvery = 2;
    check (polyBpmAt (p, 0) == 60.0 && polyBpmAt (p, 1) == 60.0 && polyBpmAt (p, 2) == 65.0 && polyBpmAt (p, 100) == 80.0,
           "poly: speed up in steps up to the goal");
    p.rampTo = 40.0;
    check (polyBpmAt (p, 4) == 50.0 && polyBpmAt (p, 100) == 40.0, "poly: a lower goal slows down");
    p.gap = 1;
    check (polyCycleSounds (p, 1, 0) && ! polyCycleSounds (p, 1, 1) && polyCycleSounds (p, 0, 1), "poly: gaps (layer 1 keeps playing)");
    p.gap = 2;
    check (polyCycleSounds (p, 1, 1) && ! polyCycleSounds (p, 1, 2) && ! polyCycleSounds (p, 1, 3) && polyCycleSounds (p, 1, 4), "poly: 2 on, 2 off");

    // Save and load.
    p.layers[0].offset = 1.0 / 3.0;
    polyToggleRest (p.layers[0], 1);
    p.layers[0].sound = PolySound::Bell;
    p.layers[2].sound = PolySound::China;   // the last sound of the list
    p.followTempo = true;
    p.midiChannel = 11;
    const auto back = polyFromText (polyToText (p));
    check (back.numLayers == 3 && std::abs (back.layers[0].offset - 1.0 / 3.0) < 1.0e-9 && back.layers[0].hitRest[1] && ! back.layers[0].hitRest[0]
           && back.layers[0].sound == PolySound::Bell && back.layers[2].sound == PolySound::China && back.layers[2].muted && back.layers[1].solo && back.gap == 2
           && back.rampOn && back.rampTo == 40.0 && back.bpm == 60.0 && back.followTempo && back.midiChannel == 11,
           "poly: text round trip");
    check (polyFromText ("").numLayers == 2, "poly: empty text = the default");
    {
        // Typing a pattern keeps the bars.
        Polyrhythm q = polyFromText ("");
        q.cycleBeats = 4.0;
        auto& l = q.layers[0];
        polySetPattern (l, "x x x x x x x x");
        check (polySplitBar (q, 0, 0, 3) && l.loops == 2 && polyBarBeats (q, 0, 0) == 1.5, "poly typed: two bars");
        check (polyTypePattern (l, "x - x x (x x) - x x") && l.loops == 2 && l.ownBars && polyBarBeats (q, 0, 0) == 1.5 && polyBarBeats (q, 0, 1) == 2.5
               && l.patternText() == "(1 - 3) (4 (5 6) - 8 9)", "poly typed: all steps in a row go into the bars: " + l.patternText());
        check (polyTypePattern (l, "(x x x x) (x x)") && l.loops == 2 && polyBarBeats (q, 0, 0) == 1.5 && polyStepsPerBar (l) == std::vector<int> ({ 4, 2 }), "poly typed: one ( ) per bar");
        const auto was = q;
        std::string error;
        check (! polyTypePattern (l, "x x x x", &error) && q == was && error.find ("2 bars") != std::string::npos && error.find ("6 steps") != std::string::npos,
               "poly typed: another number of steps never joins the bars");
        check (! polyTypePattern (l, "(x x) (x x) (x x)") && q == was, "poly typed: three groups for two bars change nothing");
    }
    {
        Polyrhythm aimed = p;
        aimed.layers[1].target = 3;
        aimed.layers[2].target = -1;
        const auto t = polyFromText (polyToText (aimed));
        check (t.layers[0].target == 0 && t.layers[1].target == 3 && t.layers[2].target == -1, "poly: To tab saved");
    }

    // Re-time selection: a riff's pitches onto a rhythm's hits; a string layer takes only its string's notes.
    {
        Phrase riff;
        auto add = [&riff] (int string, int fret, double start)
        {
            NoteEvent n;
            n.string = string; n.fret = fret; n.start = start; n.length = 0.5;
            riff.notes.push_back (n);
        };
        add (5, 3, 2.0);   // low string: three notes
        add (5, 5, 2.5);
        add (5, 7, 3.0);
        add (1, 1, 2.0);   // a C chord on strings 1 and 2 ...
        add (0, 0, 2.0);
        add (1, 3, 3.0);   // ... and a D chord
        add (0, 2, 3.0);
        Polyrhythm r;
        polySetPulses (r, { 4, 3 });   // cycle 4 beats
        r.layers[0].target = 6;        // the 4 on string 6 (index 5)
        r.layers[1].target = 0;        // the 3 on the chords
        std::vector<int> all { 0, 1, 2, 3, 4, 5, 6 };
        std::vector<NoteEvent> written;
        checkEq (polyRetimeNotes (riff, all, r, 1, &written), 4 + 3 * 2, "poly re-time: 4 single notes + 3 chords of 2");
        std::vector<std::pair<double, int>> low, high;
        for (const auto& n : riff.notes)
            (n.string == 5 ? low : high).push_back ({ n.start, n.fret });
        std::sort (low.begin(), low.end());
        std::sort (high.begin(), high.end());
        check (low.size() == 4 && low[0] == std::make_pair (2.0, 3) && low[1] == std::make_pair (3.0, 5)
               && low[2] == std::make_pair (4.0, 7) && low[3] == std::make_pair (5.0, 3), "poly re-time: string 6 on the 4, its notes in order, looping");
        check (high.size() == 6 && std::abs (high[2].first - (2.0 + 4.0 / 3.0)) < 1.0e-9 && std::abs (high[4].first - (2.0 + 8.0 / 3.0)) < 1.0e-9
               && (high[4].second == 0 || high[4].second == 1), "poly re-time: the chords on the 3, the C again on the 3rd hit");
        bool rings = true;
        for (const auto& n : riff.notes) rings = rings && (n.string == 5 ? std::abs (n.length - 1.0) < 1.0e-9 : std::abs (n.length - 4.0 / 3.0) < 1.0e-9);
        check (rings, "poly re-time: each note rings until the next hit");
        const int g = written[4].group;
        check (g >= 0 && written[5].group == g, "poly re-time: a chord's notes share a group");

        // And back: the low string's timings as a new layer (quarter notes over 4 beats = 4 steps of a beat).
        Polyrhythm back2;
        polySetPulses (back2, { 3 });
        std::vector<int> lows;
        for (int i = 0; i < (int) riff.notes.size(); ++i) if (riff.notes[(size_t) i].string == 5) lows.push_back (i);
        std::string why2;
        check (polyLayerFromNotes (back2, riff, lows, &why2) && back2.numLayers == 2 && back2.layers[1].length == 4.0
               && back2.layers[1].pulses == 4 && back2.layers[1].patternText() == "1 2 3 4", "poly from notes: four quarter notes");
        Polyrhythm odd;
        polySetPulses (odd, { 3 });
        Phrase swing;
        NoteEvent a; a.start = 0.0; a.length = 0.25; swing.notes.push_back (a);
        NoteEvent b; b.start = 2.0 / 3.0; b.length = 0.25; swing.notes.push_back (b);
        NoteEvent c; c.start = 1.75; c.length = 0.25; swing.notes.push_back (c);
        check (polyLayerFromNotes (odd, swing, { 0, 1, 2 }) && odd.layers[1].lengthUnit == kPolyGrid / 12 && odd.layers[1].pulses == 24
               && odd.layers[1].length == 2.0, "poly from notes: triplets and 16ths together = 32nd-triplet grid");
        check (! polyLayerFromNotes (odd, swing, {}, &why2) && ! why2.empty(), "poly from notes: nothing selected = why");

        // One layer per string: the low string's 4 and the chords' 3 stay apart, each aimed at its string, same length.
        Polyrhythm split;
        polySetPulses (split, { 3 });
        std::vector<int> everything;
        for (int i = 0; i < (int) riff.notes.size(); ++i) everything.push_back (i);
        check (polyLayerFromNotes (split, riff, everything, &why2, true) && split.numLayers == 4, "poly from notes per string: 3 strings = 3 layers");
        const auto& top = split.layers[1];
        const auto& lowLayer = split.layers[3];
        check (top.target == 1 && split.layers[2].target == 2 && lowLayer.target == 6 && top.length == 4.0 && lowLayer.length == 4.0
               && lowLayer.patternText() == "1 2 3 4" && top.pulses == 12 && top.patternText() == "1 - - - 5 - - - 9 - - -",
               "poly from notes per string: each string's rhythm, aimed back at it");
        Polyrhythm full16;
        polySetPulses (full16, { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 });
        check (! polyLayerFromNotes (full16, riff, everything, &why2, true) && full16.numLayers == 14, "poly from notes per string: too many layers = nothing added");
    }

    // Writing 3:2 (one 4/4 bar): the 3 as a tuplet (3 in 4 beats) on one string, the 2 as half notes on another.
    Instrument guitar;
    Polyrhythm w;
    polySetPulses (w, { 3, 2 });
    Phrase phrase;
    phrase.lengthBeats = 4.0;
    std::vector<int> skipped;
    checkEq (writePolyrhythm (phrase, guitar, w, 0.0, 1, &skipped), 5, "poly write: 5 notes");
    check (skipped.empty(), "poly write: nothing left out");
    int threes = 0, twos = 0;
    std::set<int> strings3, strings2;
    for (const auto& n : phrase.notes)
    {
        if (n.tuplet == 3 && std::abs (n.tupletSpan - 4.0) < 1.0e-9 && n.tupletFrom == 0.0) { ++threes; strings3.insert (n.string); }
        if (n.tuplet == 0 && std::abs (n.length - 2.0) < 1.0e-9) { ++twos; strings2.insert (n.string); }
    }
    check (threes == 3 && twos == 2 && strings3.size() == 1 && strings2.size() == 1 && strings3 != strings2,
           "poly write: tuplet layer and plain layer on their own strings");
    check (guitar.noteAt ({ *strings3.begin(), phrase.notes.front().fret }) % 12 == 0, "poly write: the 3 keeps its note (a C)");
    check (phrase.notes.front().accent && ! phrase.notes.back().accent, "poly write: the first hit is accented");
    TabExportInfo info;
    check (musicXmlBarsAreFull (phraseToMusicXml (phrase, guitar, info), 1), "poly write: the sheet music bar is full");

    // Rests stay rests; 7 layers on 6 strings leaves one out.
    polyToggleRest (w.layers[0], 2);
    Phrase rests;
    checkEq (writePolyrhythm (rests, guitar, w, 0.0, 2, nullptr), 8, "poly write: a rest is not written (2 cycles)");
    polySetPulses (w, { 2, 3, 4, 5, 6, 7, 8 });
    Phrase many;
    skipped.clear();
    writePolyrhythm (many, guitar, w, 0.0, 1, &skipped);
    checkEq ((int) skipped.size(), 1, "poly write: one layer more than strings is left out");

    // Split steps: "1 (2,3) 4 (5,6,7,8)" = 4 steps, the 2nd in 2 and the 4th in 4, still one cycle.
    PolyLayer l = polyDefaultLayer (0, 4);
    check (polySetPattern (l, "1 (2,3) 4 (5,6,7,8)"), "poly pattern: read");
    checkEq (l.patternText(), std::string ("1 (2 3) 4 (5 6 7 8)"), "poly pattern: written back numbered");
    check (l.pulses == 4 && l.numHits == 8 && l.hasSplits(), "poly pattern: 4 steps, 8 hits");
    const double expect[] { 0.0, 0.25, 0.375, 0.5, 0.75, 0.8125, 0.875, 0.9375 };
    bool placed = true;
    for (int k = 0; k < 8; ++k) placed = placed && std::abs (l.hitAt[(size_t) k] - expect[k]) < 1.0e-12;
    check (placed && std::abs (l.hitLength[1] - 0.125) < 1.0e-12 && l.hitStep[7] == 3, "poly pattern: hit places and lengths");
    PolyLayer nested = l;
    check (polySetPattern (nested, "1 (2 (3 4)) 5 - x") && nested.pulses == 5 && nested.numHits == 7 && nested.hitRest[5],
           "poly pattern: groups in groups, rests and x");
    checkEq (nested.patternText(), std::string ("1 (2 (3 4)) 5 - 7"), "poly pattern: rests keep their number");
    std::string why;
    for (const char* bad : { "1 (2", "1 2)", "()", "", "1 (2 (3 (4 (5 (6 (7 (8 (9 (10 11)))))))))" })
        check (! polySetPattern (nested, bad, &why) && ! why.empty() && nested.numHits == 7, std::string ("poly pattern: refused ") + bad);
    {
        PolyLayer deep = l;   // 8 brackets inside each other are fine
        check (polySetPattern (deep, "1 (2 (3 (4 (5 (6 (7 (8 (9 10))))))))") && deep.numHits == 10, "poly pattern: 8 levels of groups");
    }

    // Steps, splitting by hand, brackets.
    PolyLayer grown = l;
    polySetSteps (grown, 6);
    checkEq (grown.patternText(), std::string ("1 (2 3) 4 (5 6 7 8) 9 10"), "poly steps: more steps keep the splits");
    polySetSteps (grown, 2);
    checkEq (grown.patternText(), std::string ("1 (2 3)"), "poly steps: fewer steps");
    PolyLayer hand = polyDefaultLayer (0, 3);
    polySetParts (hand, 1, 3, false);
    checkEq (hand.patternText(), std::string ("1 (2 3 4) 5"), "poly split: a plain step into 3");
    checkEq (polyPartsOf (hand, 2), 3, "poly split: parts of the group");
    polySetParts (hand, 2, 2, false);
    checkEq (hand.patternText(), std::string ("1 (2 3) 4"), "poly split: the group gets fewer parts");
    polySetParts (hand, 2, 2, true);
    checkEq (hand.patternText(), std::string ("1 (2 (3 4)) 5"), "poly split: one part on its own (a group in a group)");
    auto groups = polyGroups (hand);
    check (groups.size() == 2 && groups[0].parts == 2 && groups[0].depth == 0 && groups[1].depth == 1
           && std::abs (groups[1].at - 0.5) < 1.0e-12, "poly split: the brackets");
    polySetParts (hand, 1, 1, false);
    checkEq (hand.patternText(), std::string ("1 2 3"), "poly split: one hit again");

    // The counting grid holds the splits; a split step of one beat is written as a tuplet in that beat.
    Polyrhythm split;
    split.numLayers = 1;
    split.layers[0] = polyDefaultLayer (0, 4);
    polySetPattern (split.layers[0], "1 (2 3 4) 5 6");
    checkEq (polyCountingGrid (split), 12, "poly split: counting grid of 12");
    Phrase tup;
    checkEq (writePolyrhythm (tup, guitar, split, 0.0, 1, nullptr), 6, "poly split write: 6 notes");
    int inTuplet = 0;
    for (const auto& n : tup.notes)
        if (n.tuplet == 3 && std::abs (n.tupletSpan - 1.0) < 1.0e-9 && std::abs (n.tupletFrom - 1.0) < 1.0e-9
            && std::abs (n.length - 1.0 / 3.0) < 1.0e-9) ++inTuplet;
    checkEq (inTuplet, 3, "poly split write: a triplet in beat 2");
    tup.lengthBeats = 4.0;
    TabExportInfo splitInfo;
    check (musicXmlBarsAreFull (phraseToMusicXml (tup, guitar, splitInfo), 1), "poly split write: the sheet music bar is full");

    // Saved with the project; older text (bits for rests) still loads.
    const auto again = polyFromText (polyToText (split));
    checkEq (again.layers[0].patternText(), std::string ("1 (2 3 4) 5 6"), "poly split: text round trip");
    const auto old = polyFromText ("POLY 1\nL 4 0 0 72 0.8 0 0 2\n");
    checkEq (old.layers[0].patternText(), std::string ("1 - 3 4"), "poly: older saved rests load");
    check (old.layers[0].length == 0.0, "poly: older text has no own length");

    // Own lengths (a polymeter): a hit every 5 sixteenths against one every 7, over the beat in a 4-beat cycle.
    Polyrhythm meter;
    for (const auto& preset : polyPresets())
        if (preset.name == "5 vs 7 on 16ths (own lengths)") polyApplyPreset (meter, preset);
    check (meter.numLayers == 3 && meter.layers[0].length == 1.25 && meter.layers[1].length == 1.75
           && meter.layers[0].patternText() == "1 - - - -", "polymeter: the preset");
    check (polyLayerBeats (meter, 2) == 4.0 && polyLayerBeats (meter, 0) == 1.25, "polymeter: each layer's loop");
    {
        auto withUnit = meter;   // "6 sixteenths" keeps its unit (not "3 eighths")
        withUnit.layers[0].length = 1.5;
        withUnit.layers[0].lengthUnit = kPolyGrid / 4;
        const auto text = polyToText (withUnit);
        const auto back = polyFromText (text);
        check (back.layers[0].length == 1.5 && back.layers[0].lengthUnit == kPolyGrid / 4, "polymeter: the length's unit is saved");
        // Saved in 1/1680 beat as before (so older texts read the same).
        check (text.find (" 420 1 ") != std::string::npos, "polymeter: units are saved in 1/1680 beat, as before");
    }
    {
        // Only the layers you hear count for the full period; 5s and 7s in a beat fit the grid.
        auto alone = meter;
        alone.layers[2].muted = true;
        check (std::abs (polyPeriod (alone) - 8.75) < 1.0e-9, "polymeter: 5 against 7 sixteenths alone = 35 sixteenths");
        alone.layers[0].length = 3.0 / 5.0;   // 3 16th quintuplets
        alone.layers[1].length = 1.0;
        check (std::abs (polyPeriod (alone) - 3.0) < 1.0e-9, "polymeter: quintuplet lengths have a period");
    }
    {
        // A hit with a chance: "3?50" plays half the time; the text keeps it.
        PolyLayer maybe;
        check (polySetPattern (maybe, "1 2?50 3 (4 5?25)") && maybe.hitChance[1] == 50 && maybe.hitChance[4] == 25
               && maybe.hitChance[0] == 100 && maybe.patternText() == "1 2?50 3 (4 5?25)", "poly pattern: a chance per hit");
        std::string why;
        check (! polySetPattern (maybe, "1 2?x", &why) && ! why.empty(), "poly pattern: a bad chance is refused");
        // Rolled once: the same answer each time; about half of 400 loops play a 50 % hit; the seed is saved.
        Polyrhythm dice;
        polySetPattern (dice.layers[0], "1?50");
        dice.rollOnce = true;
        dice.rollSeed = 77;
        int plays = 0;
        for (int loop = 0; loop < 400; ++loop) plays += polyRolledIn (dice, 0, 0, loop) ? 1 : 0;
        check (plays > 150 && plays < 250 && polyRolledIn (dice, 0, 0, 5) == polyRolledIn (dice, 0, 0, 5), "poly dice: rolled once, about half");
        const auto again = polyFromText (polyToText (dice));
        check (again.rollOnce && again.rollSeed == 77, "poly dice: the mode and seed are saved");
    }
    {
        // Loops: a phrase of 4 loops, each can differ; the layer's loop is 4 times as long.
        auto phrase = meter;   // layer 0 = a hit every 5 sixteenths
        check (polySetLoops (phrase.layers[0], 4) && phrase.layers[0].loops == 4 && phrase.layers[0].pulses == 4
               && polyLoopSteps (phrase.layers[0]) == 5 && std::abs (polyLayerBeats (phrase, 0) - 5.0) < 1.0e-9,
               "poly loops: 4 loops of 5 steps, 5 beats long");
        checkEq (phrase.layers[0].patternText(), std::string ("(1 - - - -) (6 - - - -) (11 - - - -) (16 - - - -)"), "poly loops: copies of loop 1");
        polyToggleRest (phrase.layers[0], 18);   // loop 4, 3rd step: a hit there
        check (! phrase.layers[0].hitRest[18] && phrase.layers[0].hitRest[13], "poly loops: one loop changes alone");
        polySetSteps (phrase.layers[0], 3);
        check (phrase.layers[0].loops == 4 && polyLoopSteps (phrase.layers[0]) == 3 && phrase.layers[0].numHits == 12,
               "poly loops: Steps sets every loop");
        const auto saved = polyFromText (polyToText (phrase));
        check (saved.layers[0].loops == 4 && saved.layers[0].patternText() == phrase.layers[0].patternText(), "poly loops: saved");
        polyCopyLoop (phrase.layers[0], 0);
        check (polySetLoops (phrase.layers[0], 1) && phrase.layers[0].loops == 1 && phrase.layers[0].pulses == 3,
               "poly loops: back to one loop");
    }
    check (std::abs (polyPeriod (meter) - 140.0) < 1.0e-9, "polymeter: everything starts together every 140 beats");
    auto first = polyLineUps (meter, 0.0), second = polyLineUps (meter, 4.0);
    check (first.size() == 1 && first[0].beat == 0.0 && first[0].layers.size() == 3, "polymeter: cycle 1 meets on the 1");
    check (second.size() == 2 && std::abs (second[0].beat - 5.0) < 1.0e-9 && std::abs (second[1].beat - 7.0) < 1.0e-9,
           "polymeter: in cycle 2 the 5 meets the beat on beat 2, the 7 on beat 4");
    Phrase meterPhrase;
    checkEq (writePolyrhythm (meterPhrase, guitar, meter, 0.0, 1, nullptr), 11, "polymeter write: 4 + 3 + 4 notes in one cycle");
    const auto meterBack = polyFromText (polyToText (meter));
    check (meterBack.layers[0].length == 1.25 && meterBack.layers[1].length == 1.75 && meterBack.layers[2].length == 0.0,
           "polymeter: own lengths are saved");
}

static void testPickClock()
{
    // Low E picked at 0.2 s, picked again (louder) at 0.8 s while it still rings.
    auto audio = silenceOf (0.2);
    mixAt (audio, ksString (40, 1.2, 0.2, 3), 0.2);
    mixAt (audio, ksString (40, 0.6, 0.6, 5), 0.8);

    // Fed in odd block sizes like a DAW, up to the note-on; then: where was the pick?
    auto pickFor = [] (const std::vector<float>& a, double noteSeconds, int channels = 1)
    {
        PickClock clock;
        const auto end = std::min (a.size(), (size_t) ((noteSeconds + 0.005) * kRate));
        std::vector<float> silent (113, 0.0f);
        for (size_t i = 0; i < end; i += 113)
        {
            const int n = (int) std::min<size_t> (113, end - i);
            const float* ch[] { silent.data(), a.data() + i }; // with 2 channels the guitar is on the second
            clock.feed (channels == 2 ? ch : ch + 1, channels, n, (int64_t) i);
        }
        const auto pick = clock.pickBefore ((int64_t) (noteSeconds * kRate), (int64_t) (0.25 * kRate));
        return pick < 0 ? -1.0 : (double) pick / kRate;
    };
    auto near = [] (double got, double want) { return got >= 0.0 && std::abs (got - want) < 0.0015; };

    check (near (pickFor (audio, 0.23), 0.2), "pick clock: a pick after silence is found to the millisecond");
    check (pickFor (audio, 0.6) < 0.0, "pick clock: a ringing note is not a pick");
    check (near (pickFor (audio, 0.825), 0.8), "pick clock: a louder re-pick over a ringing string is found");
    check (near (pickFor (audio, 0.23, 2), 0.2), "pick clock: hex input, a pick on any channel counts");

    // A hammer-on: the pitch jumps from E2 to A2 at 0.5 s, the loudness does not.
    auto legato = silenceOf (0.1);
    append (legato, pluck (0.6, [] (double t) { return t < 0.4 ? 82.41 : 110.0; }, 0.4, 0.5));
    check (near (pickFor (legato, 0.13), 0.1), "pick clock: the sawtooth's pick is found");
    check (pickFor (legato, 0.52) < 0.0, "pick clock: a hammer-on has no pick (no delay shown)");

    // Real recordings: the sound often swells slowly for ~40 ms (the pick pressing the string) before the
    // string is let go. The pick is the sharp jump, not the start of the swell.
    auto swell = silenceOf (0.1);
    for (int i = 0; i < (int) (0.04 * kRate); ++i)
        swell.push_back ((float) (0.003 * std::pow (10.0, i / (0.04 * kRate)) * ((i / 40) % 2 ? 1.0 : -1.0)));
    append (swell, ksString (45, 0.3, 0.5, 7));
    check (near (pickFor (swell, 0.17), 0.14), "pick clock: a slow swell before the pick is not the pick");
}

// 11ths and 13ths of a beat (the 1/240240 beat grid). Its own function: Polyrhythm objects are big, and testPolyrhythm
// already holds many of them on the stack.
static void testPolyElevens()
{
    Polyrhythm meter;
    for (const auto& preset : polyPresets())
        if (preset.name == "5 vs 7 on 16ths (own lengths)") polyApplyPreset (meter, preset);
    {
        // 11ths and 13ths are saved as decimals (1/1680 beat) and come back exactly; they have a full period.
        auto elevens = meter;
        elevens.layers[0].length = 7.0 / 11.0;   // 7 elevenths of a beat
        elevens.layers[0].lengthUnit = kPolyGrid / 11;
        elevens.layers[1].length = 1.0;
        elevens.layers[2].muted = true;
        const auto back11 = polyFromText (polyToText (elevens));
        check (back11.layers[0].lengthUnit == kPolyGrid / 11 && std::abs (back11.layers[0].length - 7.0 / 11.0) < 1.0e-9,
               "polymeter: an 11ths unit is saved");
        check (std::abs (polyPeriod (elevens) - 7.0) < 1.0e-9, "polymeter: 7 elevenths against a beat meet again after 7 beats");
        elevens.layers[0].length = 5.0 / 13.0;
        check (std::abs (polyPeriod (elevens) - 5.0) < 1.0e-9, "polymeter: 5 thirteenths against a beat meet after 5 beats");
    }
    {
        // + Layer from selection: notes in 11ths and 13ths of a beat fit a grid now.
        Polyrhythm p11;
        polySetPulses (p11, { 3 });
        Phrase run;
        for (int k : { 0, 3, 5, 10 }) { NoteEvent n; n.start = k / 11.0; n.length = 1.0 / 11.0; run.notes.push_back (n); }
        std::string why;
        check (polyLayerFromNotes (p11, run, { 0, 1, 2, 3 }, &why) && p11.layers[1].lengthUnit == kPolyGrid / 11
               && p11.layers[1].pulses == 11, "poly from notes: 11ths of a beat (" + why + ")");
        Phrase run13;
        for (int k : { 0, 6, 12 }) { NoteEvent n; n.start = k / 13.0; n.length = 1.0 / 13.0; run13.notes.push_back (n); }
        Polyrhythm p13;
        polySetPulses (p13, { 3 });
        check (polyLayerFromNotes (p13, run13, { 0, 1, 2 }, &why) && p13.layers[1].lengthUnit == kPolyGrid / 13
               && p13.layers[1].pulses == 13, "poly from notes: 13ths of a beat (" + why + ")");
    }
}

// A written tuplet against another rhythm in the same beat: two voices, each exact (not rounded).
static void testTupletVoices()
{
    using namespace notation;
    const Instrument guitar;
    auto note = [] (int s, int f, double start, double length, int tuplet = 0, double span = 0.0, double from = 0.0)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = length;
        n.tuplet = tuplet; n.tupletSpan = span; n.tupletFrom = from;
        return n;
    };
    auto tupletNotes = [] (const Voice& v, int count)
    {
        int k = 0;
        for (const auto& e : v.events) k += ! e.rest && e.tuplet == count ? 1 : 0;
        return k;
    };
    auto plainNotes = [] (const Voice& v, int value)
    {
        int k = 0;
        for (const auto& e : v.events) k += ! e.rest && e.tuplet == 0 && e.value == value ? 1 : 0;
        return k;
    };
    TabExportInfo info;

    // A triplet on the high E against two 8ths on the low E: triplet up (voice 1), 8ths down (voice 2).
    Phrase p;
    p.lengthBeats = 4.0;
    for (int k = 0; k < 3; ++k) p.notes.push_back (note (0, 5 + k, k / 3.0, 1.0 / 3.0, 3, 1.0, 0.0));
    p.notes.push_back (note (5, 0, 0.0, 0.5));
    p.notes.push_back (note (5, 3, 0.5, 0.5));
    p.sort();
    auto s = notate (p, guitar);
    check (s.bars[0].voices.size() == 2 && tupletNotes (s.bars[0].voices[0], 3) == 3 && plainNotes (s.bars[0].voices[1], 8) == 2,
           "tuplet voices: 3 against 2 = a triplet up, two 8ths down");
    { const auto xml = phraseToMusicXml (p, guitar, info); check (musicXmlBarsAreFull (xml, 1), "tuplet voices: 3 against 2, full bars"); }

    // The triplet low, the 8ths high: the triplet goes down.
    Phrase low;
    low.lengthBeats = 4.0;
    for (int k = 0; k < 3; ++k) low.notes.push_back (note (5, k, k / 3.0, 1.0 / 3.0, 3, 1.0, 0.0));
    low.notes.push_back (note (0, 12, 0.0, 0.5));
    low.notes.push_back (note (0, 10, 0.5, 0.5));
    low.sort();
    s = notate (low, guitar);
    check (s.bars[0].voices.size() == 2 && tupletNotes (s.bars[0].voices[1], 3) == 3 && plainNotes (s.bars[0].voices[0], 8) == 2,
           "tuplet voices: the lower part stems down");

    // 3 against 5 in a beat: two groups, one per voice.
    Phrase both;
    both.lengthBeats = 4.0;
    for (int k = 0; k < 3; ++k) both.notes.push_back (note (0, 5 + k, k / 3.0, 1.0 / 3.0, 3, 1.0, 0.0));
    for (int k = 0; k < 5; ++k) both.notes.push_back (note (3, 2 + k, k / 5.0, 1.0 / 5.0, 5, 1.0, 0.0));
    both.sort();
    s = notate (both, guitar);
    check (s.bars[0].voices.size() == 2 && tupletNotes (s.bars[0].voices[0], 3) == 3 && tupletNotes (s.bars[0].voices[1], 5) == 5,
           "tuplet voices: 3 against 5, a bracket in each voice");
    { const auto xml = phraseToMusicXml (both, guitar, info); check (musicXmlBarsAreFull (xml, 1), "tuplet voices: 3 against 5, full bars"); }

    // A third rhythm (8ths too) does not fit two voices: still written, with full bars.
    auto three = both;
    three.notes.push_back (note (5, 0, 0.0, 0.5));
    three.notes.push_back (note (5, 3, 0.5, 0.5));
    three.sort();
    { const auto xml = phraseToMusicXml (three, guitar, info); check (musicXmlBarsAreFull (xml, 1), "tuplet voices: a third rhythm still gives full bars"); }

    // A held bass under a written triplet alone stays as before (one group, the bass in voice 2).
    Phrase held;
    held.lengthBeats = 4.0;
    for (int k = 0; k < 3; ++k) held.notes.push_back (note (0, 5 + k, k / 3.0, 1.0 / 3.0, 3, 1.0, 0.0));
    held.notes.push_back (note (5, 0, 0.0, 2.0));
    held.sort();
    { const auto xml = phraseToMusicXml (held, guitar, info); check (musicXmlBarsAreFull (xml, 1), "tuplet voices: a held bass under a triplet"); }

    // Random: a group against straight notes or against a second group, on other strings. Every voice of every bar
    // adds up, brackets and beams open and close, the PDF and MusicXML are whole.
    std::mt19937 rng (7);
    std::uniform_real_distribution<double> u (0.0, 1.0);
    int bad = 0, twoGroups = 0;
    for (int round = 0; round < 300; ++round)
    {
        Phrase r;
        r.lengthBeats = 8.0;
        static const int counts[] = { 3, 5, 6, 7, 11, 13 };
        const double from = (int) (u (rng) * 3);   // beat 1, 2 or 3 of bar 1
        auto group = [&] (int string)
        {
            const int count = counts[(size_t) (u (rng) * 6)], x = 1 + (int) (u (rng) * 2);
            for (int k = 0; k < count; ++k)
                if (u (rng) < 0.85)
                    r.notes.push_back (note (string, (int) (u (rng) * 20), from + k * (double) x / count, (double) x / count, count, x, from));
        };
        group ((int) (u (rng) * 3));
        if (round % 2 == 1) group (3 + (int) (u (rng) * 3));
        else
            for (double t = from; t < from + 2.0; t += 0.25 * (1 + (int) (u (rng) * 2)))
                r.notes.push_back (note (3 + (int) (u (rng) * 3), (int) (u (rng) * 20), t, 0.25));
        r.sort();
        const auto sc = notate (r, guitar);
        for (const auto& bar : sc.bars)
        {
            int groupsHere = 0;
            for (const auto& voice : bar.voices)
            {
                int at = 0, beam = 0, tuplet = 0;
                for (const auto& e : voice.events)
                {
                    int ticks = 4 * kBeat / e.value, add = ticks;
                    for (int d = 0; d < e.dots; ++d) ticks += (add /= 2);
                    if (e.tuplet) ticks = (int) ((long long) ticks * e.tupletNormal / e.tuplet);
                    if (e.start != at || e.ticks != ticks || e.rest != e.notes.empty()) ++bad;
                    at += e.ticks;
                    if (e.beam[0] == Event::Begin) { bad += beam; beam = 1; }
                    if (e.beam[0] == Event::End) { bad += 1 - beam; beam = 0; }
                    if (e.tupletStart) { bad += tuplet; tuplet = 1; ++groupsHere; }
                    if (e.tupletStop) { bad += 1 - tuplet; tuplet = 0; }
                }
                if (at != bar.ticks || beam || tuplet) ++bad;
            }
            if (bar.voices.size() == 2 && groupsHere >= 2) ++twoGroups;
        }
        const int barTicks = sc.barTicks, bars = (int) sc.bars.size();
        const auto xml = phraseToMusicXml (r, guitar, info);
        if (! musicXmlBarsAreFull (xml, bars, barTicks)) ++bad;
        if (round % 10 == 0)
        {
            const auto pdf = phraseToSheetMusicPdf (r, guitar, info, true);
            if (pdf.find ("nan") != std::string::npos || pdf.find ("%%EOF") == std::string::npos) ++bad;
        }
    }
    checkEq (bad, 0, "tuplet voices: random groups against other rhythms are always written correctly");
    check (twoGroups > 50, "tuplet voices: many random bars have a group in each voice (" + std::to_string (twoGroups) + ")");
}

// The fretboard during playback: a pitch bend says how much of it is a slide (the dot moves along the string).
static void testSlideParts()
{
    const Instrument g;
    MidiSettings s;
    Phrase p;
    NoteEvent slide;
    slide.string = 0; slide.fret = 5; slide.start = 0.0; slide.length = 2.0;
    slide.slide = SlideType::SlideTo; slide.slideToFret = 9;
    p.add (slide);
    NoteEvent bend;
    bend.string = 1; bend.fret = 5; bend.start = 0.0; bend.length = 2.0;
    bend.bend = makeBend (BendPreset::Bend, 2.0);
    p.add (bend);
    float slideMost = 0.0f, bendSlideMost = 0.0f;
    int bendEvents = 0, slideValue = 0;
    for (const auto& e : renderPhrase (p, g, s, 120.0))
    {
        if ((e.data[0] & 0xF0) != 0xE0 || e.beat <= 0.0) continue;
        const int ch = (e.data[0] & 0x0F) + 1;
        if (ch == s.channelForString (0) && e.beat < 2.0)
        {
            slideMost = std::max (slideMost, e.slide);
            slideValue = e.data[1] | (e.data[2] << 7);
        }
        if (ch == s.channelForString (1)) { bendSlideMost = std::max (bendSlideMost, std::abs (e.slide)); ++bendEvents; }
    }
    check (std::abs (slideMost - 4.0f) < 0.05f, "slide parts: a slide 5 -> 9 moves 4 frets along the string");
    check (slideValue == pitchBendValue (4.0, s.bendRange), "slide: at the end of its note it is exactly on fret 9");
    check (bendEvents > 0 && bendSlideMost < 1.0e-6f, "slide parts: a bend is no slide");

    // A tap sounds like a hammer-on: the same legato velocity.
    Phrase legato;
    for (int k = 0; k < 4; ++k)
    {
        NoteEvent n;
        n.string = 0; n.fret = 5 + k; n.start = k * 0.5; n.length = 0.5; n.velocity = 100;
        n.technique = k == 1 ? Technique::HammerOn : k == 3 ? Technique::Tap : Technique::Normal;
        legato.add (n);
    }
    std::vector<int> velocities;
    for (const auto& e : renderPhrase (legato, g, s, 120.0))
        if ((e.data[0] & 0xF0) == 0x90) velocities.push_back (e.data[2]);
    check (velocities.size() == 4 && velocities[1] == velocities[3] && velocities[1] < velocities[0],
           "legato velocity: a tap is as soft as a hammer-on");
}

// Write to Play & Write as a whole (writePolyrhythmAt): bars and tempo come along, layers share strings, As heard.
static void testPolyUnderPhrase()
{
    // The rhythm under the tab: 4 hits in a 4-beat cycle, from beat 6 of a 16-beat phrase, played in small blocks over
    // two rounds of the phrase: every hit once, none before beat 6, the pattern from its first hit each round.
    Polyrhythm p;
    polySetPulses (p, { 4 });
    std::vector<double> heard;
    std::vector<int> which;
    const double block = 0.0137;
    for (double from = 0.0; from < 32.0 - 1.0e-9; from += block)
    {
        const double to = std::min (32.0, from + block);
        polyUnderPhrase (from, to, 6.0, 16.0, [&] (double a, double b, double offset)
        {
            polyForEachHit (p, 0, a, b, [&] (double t, int k, long long, double) { heard.push_back (from + offset + t - a); which.push_back (k); });
        });
    }
    check (heard.size() == 20, "rhythm under the tab: every hit once");
    for (size_t i = 0; i < heard.size() && i < 20; ++i)
    {
        check (std::abs (heard[i] - (i < 10 ? 6.0 + (double) i : 22.0 + (double) i - 10.0)) < 1.0e-6, "rhythm under the tab: a hit's time");
        check (which[i] == (int) (i % 10) % 4, "rhythm under the tab: from its first hit each round");
    }
    // One block over the phrase's end: the end of one round and nothing before the start point of the next.
    int spans = 0;
    polyUnderPhrase (15.5, 17.0, 6.0, 16.0, [&] (double a, double b, double offset)
                     { ++spans; check (std::abs (a - 9.5) < 1.0e-9 && std::abs (b - 10.0) < 1.0e-9 && std::abs (offset) < 1.0e-9, "rhythm under the tab: a block over the phrase's end"); });
    check (spans == 1, "rhythm under the tab: one part at the phrase's end");
    // Started after the start point: the right place in the pattern.
    polyUnderPhrase (9.0, 9.1, 6.0, 16.0, [&] (double a, double, double) { check (std::abs (a - 3.0) < 1.0e-9, "rhythm under the tab: joins at the right place"); });
    // The tempo: the rhythm's own everywhere, Speed up from the start point on.
    p.bpm = 80.0; p.rampOn = true; p.rampTo = 100.0; p.rampStep = 5.0; p.rampEvery = 1;
    check (std::abs (polyBpmUnderPhrase (p, 0.0, 6.0) - 80.0) < 1.0e-9, "rhythm under the tab: tempo before the start");
    check (std::abs (polyBpmUnderPhrase (p, 9.9, 6.0) - 80.0) < 1.0e-9, "rhythm under the tab: tempo in cycle 1");
    check (std::abs (polyBpmUnderPhrase (p, 10.0, 6.0) - 85.0) < 1.0e-9, "rhythm under the tab: Speed up from the start");
}

static void testRhythmTrack()
{
    // 8 bars of 4/4 (32 beats): 7/8 at 140 from beat 8, 4 hits a bar at 90 from beat 22, one that follows the tab from 28.
    Polyrhythm open, seven, follow;
    polySetPulses (open, { 4 });
    open.bpm = 90.0;
    polySetPulses (seven, { 7 });
    seven.cycleBeats = 3.5;
    seven.bpm = 140.0;
    polySetPulses (follow, { 4 });
    follow.followTempo = true;
    Phrase phrase;
    phrase.lengthBeats = 32.0;
    phrase.setTempoFrom (3, 200.0, 120.0);
    phrase.rhythms = { { 8.0, "Verse groove", polyToText (seven) }, { 22.0, "", "" }, { 28.0, "x", polyToText (follow) } };
    phrase.openRhythm = 1;
    check (rhythmParts (phrase, open).empty(), "rhythms: none with the switch off");
    phrase.rhythmOn = true;
    phrase.setSection (8.0, "Verse");
    phrase.setSection (0.0, "Intro");
    phrase.setSection (22.0, "Solo two");

    // Saved and read back.
    const auto back = phraseFromText (phraseToText (phrase));
    check (phraseToText (back) == phraseToText (phrase), "rhythms and sections: saved with the phrase");
    check (back.rhythmOn && back.openRhythm == 1 && back.rhythms.size() == 3 && back.rhythms[0].name == "Verse groove"
           && back.rhythms[0].rhythm == polyToText (seven) && back.rhythms[1].name.empty() && back.rhythms[1].rhythm.empty(), "rhythms: read back");
    check (back.sections.size() == 3 && back.sections[0].name == "Intro" && back.sections[2].name == "Solo two", "sections: sorted, names with spaces");
    check (back.sectionAt (7.9) == 0 && back.sectionAt (8.0) == 1 && std::abs (back.sectionEnd (1) - 22.0) < 1.0e-9
           && std::abs (back.sectionEnd (2) - 32.0) < 1.0e-9, "sections: from one to the next");

    const auto parts = rhythmParts (phrase, open);
    check (parts.size() == 3 && std::abs (parts[0].end - 22.0) < 1.0e-9 && std::abs (parts[1].rhythm.bpm - 90.0) < 1.0e-9, "rhythms: from flag to flag, the open one from the tab");
    check (rhythmPartAt (parts.data(), 3, 2.0) == 0 && rhythmPartAt (parts.data(), 3, 22.0) == 1 && rhythmPartAt (parts.data(), 3, 31.0) == 2
           && rhythmPartAt (parts.data(), 0, 1.0) == -1, "rhythms: which one plays at a beat");

    // Tempos: the first rhythm's from the start, each its own, then the tab's own where the rhythm follows it.
    const auto tempos = heardTempos (phrase, parts, 120.0, true);
    check (tempos.size() == 3 && std::abs (tempos[0].bpm - 140.0) < 1.0e-9 && std::abs (tempos[1].beat - 22.0) < 1.0e-9
           && std::abs (tempos[1].bpm - 90.0) < 1.0e-9 && std::abs (tempos[2].beat - 28.0) < 1.0e-9 && std::abs (tempos[2].bpm - 200.0) < 1.0e-9, "rhythms: the tempos");
    const auto heard = atHeardTempos (phrase, parts, 120.0);
    check (heard.tempos.size() == 2 && heard.tempos[0].bar == 6 && std::abs (heard.tempos[0].bpm - 90.0) < 1.0e-9 && heard.tempos[1].bar == 7, "rhythms: the tempos by bar");
    // Speed up counts from the flag.
    auto ramp = parts;
    ramp.resize (1);
    ramp[0].end = 1.0e300;
    ramp[0].rhythm.rampOn = true;
    ramp[0].rhythm.rampTo = 160.0;
    ramp[0].rhythm.rampStep = 10.0;
    ramp[0].rhythm.rampEvery = 2;
    const auto faster = heardTempos (phrase, ramp, 120.0, true);
    check (faster.size() == 3 && std::abs (faster[1].beat - 15.0) < 1.0e-9 && std::abs (faster[2].bpm - 160.0) < 1.0e-9, "rhythms: Speed up in the tempos");

    // The hits as notes: 7 a bar over 14 beats, then 6 beats of 4 a bar, then 4.
    const auto notes = rhythmNotes (phrase, parts, 1.0f);
    int first = 0, second = 0, third = 0;
    bool inside = true;
    for (size_t i = 0; i < notes.size(); ++i)
    {
        const auto& n = notes[i];
        (n.beat < 22.0 - 1.0e-6 ? first : n.beat < 28.0 - 1.0e-6 ? second : third)++;
        inside = inside && n.beat >= 8.0 - 1.0e-9 && n.beat + n.length <= 32.0 + 1.0e-6 && n.channel == 10 && (i == 0 || n.beat >= notes[i - 1].beat);
    }
    check (first == 28 && second == 6 && third == 4 && inside, "rhythms: every hit as a note");
    check (rhythmNotes (phrase, parts, 0.5f)[0].velocity < notes[0].velocity && rhythmNotes (phrase, parts, 0.0f).empty(), "rhythms: Rhythm volume");

    // Played in small blocks, each rhythm stops at the next flag.
    int played = 0;
    for (double from = 0.0; from < 64.0 - 1.0e-9; from += 0.03125)
        for (const auto& part : parts)
            polyUnderPhrase (from, from + 0.03125, part.start, part.end, 32.0, [&] (double a, double b, double)
            { polyForEachHit (part.rhythm, 0, a, b, [&] (double, int, long long, double) { ++played; }); });
    check (played == 2 * (28 + 6 + 4), "rhythms: played, two rounds");

    // Their bars: 7/8 from bar 3 on, 4/4 at the second flag, and the own bars back.
    auto bars = phrase;
    bool possible = false;
    polyBarsUnderPhrase (bars, parts, -1, &possible);
    check (possible && bars.meterAt (2).name() == "7/8" && std::abs (bars.barStart (6) - 22.0) < 1.0e-9 && bars.meterAt (6).name() == "4/4", "rhythms: each one's bars");
    check (bars.barAt (28.0) == 8 && std::abs (bars.barStart (8) - 28.0) < 1.0e-9 && bars.meterAt (7).name() == "2/4", "rhythms: a bar cut short at the next flag");
    polyOwnBarsBack (bars);
    check (phraseToText (bars) == phraseToText (phrase), "rhythms: the own bars back");

    // A new time signature moves what comes after it, a pickup moves everything but the start.
    auto moved = phrase;
    moved.meters = { { 1, 5, 4, {} }, { 2, 4, 4, {} } };   // bar 2 = 5/4: bar 3 starts at 9
    moved.setMeterFrom (1, 3, 4);                          // now 3/4: what comes after it is 2 beats earlier
    check (std::abs (moved.rhythms[1].at - 20.0) < 1.0e-9 && std::abs (moved.sections[2].at - 20.0) < 1.0e-9, "rhythms and sections: go along with the bars after a new time signature");
    auto part = phrase;
    part.setPickup (1.0);
    check (std::abs (part.rhythms[0].at - 5.0) < 1.0e-9 && std::abs (part.sections[0].at) < 1.0e-9 && std::abs (part.sections[1].at - 5.0) < 1.0e-9, "rhythms and sections: a pickup");
    // Shorter than the first flag: it plays from the last bar.
    auto cut = phrase;
    cut.lengthBeats = 8.0;
    const auto last = rhythmParts (cut, open);
    check (last.size() == 1 && std::abs (last[0].start - 4.0) < 1.0e-9, "rhythms: a phrase that ends before the first flag");
}

static void testPolyBarsUnderPhrase()
{
    // One bar of a rhythm as a time signature, with its groups.
    auto meter = [] (double cycle, const std::string& pattern, double length = 0.0)
    {
        Polyrhythm p;
        polySetPulses (p, { 4 });
        p.cycleBeats = cycle;
        polySetPattern (p.layers[0], pattern);
        p.layers[0].length = length;
        MeterChange m;
        return polyBarAsMeter (p, -1, 0, m) ? m.name() : std::string ("none");
    };
    checkEq (meter (4.0, "1 2 3 4"), std::string ("4/4"), "bars from: 4 even hits");
    checkEq (meter (4.0, "1 2 3 4 5 6 7 8"), std::string ("4/4"), "bars from: 8 even hits");
    checkEq (meter (4.0, "1 - - 2 - - 3 -"), std::string ("8/8 (3+3+2)"), "bars from: 3+3+2");
    checkEq (meter (3.5, "1 - - 2 - 3 -"), std::string ("7/8 (3+2+2)"), "bars from: 7/8 with its groups");
    checkEq (meter (3.5, "1 - 2 - 3 - -"), std::string ("7/8"), "bars from: the usual 7/8");
    checkEq (meter (3.0, "1 2"), std::string ("6/8"), "bars from: 2 hits in 3 beats");
    checkEq (meter (3.0, "1"), std::string ("3/4"), "bars from: one hit in 3 beats");
    checkEq (meter (4.5, "1 - - - - - 2 - -"), std::string ("9/8"), "bars from: 6 + 3 is the usual 9/8");
    checkEq (meter (4.5, "1"), std::string ("9/8"), "bars from: one hit in 9/8");
    checkEq (meter (4.0, "1 2 3"), std::string ("4/4"), "bars from: 3 over 4 beats is on no grid");
    checkEq (meter (4.0, "1 - - 2 -", 1.25), std::string ("5/16 (3+2)"), "bars from: a layer with its own length");
    checkEq (meter (4.0, "1", 1.0 / 7.0), std::string ("none"), "bars from: no time signature");

    // The phrase: 4 bars of 4/4 with a key and a tempo in bar 3; the rhythm's 7/8 from beat 6 (inside bar 2).
    Polyrhythm p;
    polySetPulses (p, { 4 });
    p.cycleBeats = 3.5;
    polySetPattern (p.layers[0], "1 - - 2 - 3 -");
    Phrase a;
    for (double at : { 0.0, 5.0, 6.0, 9.5, 15.0 }) { NoteEvent n; n.start = at; a.notes.push_back (n); }
    KeyChange key; key.bar = 2; key.fifths = 2; key.automatic = false;
    a.keys = { key };
    a.setTempoFrom (2, 90.0, 120.0);
    const std::string before = phraseToText (a);
    bool possible = false;
    check (polyBarsUnderPhrase (a, p, -1, 6.0, &possible) && possible, "bars under the tab: changed");
    checkEq (a.meterAt (0).name() + " " + a.meterAt (1).name() + " " + a.meterAt (2).name(), std::string ("4/4 2/4 7/8 (3+2+2)"),
             "bars under the tab: own bars, a short one up to the start, the rhythm's");
    check (std::abs (a.barStart (2) - 6.0) < 1.0e-9 && std::abs (a.barStart (3) - 9.5) < 1.0e-9, "bars under the tab: bar lines on the rhythm");
    check (std::abs (a.lengthBeats - 16.5) < 1.0e-9, "bars under the tab: whole bars");
    check (std::abs (a.notes[3].start - 9.5) < 1.0e-9 && std::abs (a.notes[4].start - 15.0) < 1.0e-9, "bars under the tab: the notes stay in time");
    check (a.keys.size() == 1 && a.keys[0].bar == 2 && std::abs (a.bpmAt (2, 120.0) - 90.0) < 1.0e-9, "bars under the tab: key and tempo move along");
    check (! polyBarsUnderPhrase (a, p, -1, 6.0), "bars under the tab: the same again changes nothing");
    check (phraseToText (phraseFromText (phraseToText (a))) == phraseToText (a), "bars under the tab: saved with the phrase");
    // Another rhythm (a layer with 7/8 and 9/8), then the own bars back: exactly as before.
    polySetPattern (p.layers[0], "1");
    p = withOldBars (p, "2 3.5 4.5");
    polyBarsUnderPhrase (a, p, -1, 8.0);
    checkEq (a.meterAt (2).name() + " " + a.meterAt (3).name(), std::string ("7/8 9/8"), "bars under the tab: a bar list");
    // No time signature: the own bars are shown.
    Polyrhythm odd = p;
    polySetLoops (odd.layers[0], 1); odd.cycleBeats = 1.1;
    Phrase shown = a;
    polyBarsUnderPhrase (shown, odd, -1, 8.0, &possible);
    check (! possible && shown.meters.empty() && std::abs (shown.lengthBeats - 16.0) < 1.0e-9, "bars under the tab: impossible bars");
    Phrase longer = a;
    polyOwnBarsBack (a);
    checkEq (phraseToText (a), before, "bars under the tab: the own bars come back");
    // Written on past the end meanwhile: the own bars grow to hold it.
    longer.lengthBeats = 24.0;
    NoteEvent late; late.start = 21.0;
    longer.notes.push_back (late);
    polyBarsUnderPhrase (longer, p, -1, 8.0);
    check (longer.lengthBeats >= 24.0 - 1.0e-9, "bars under the tab: a longer phrase stays longer");
    polyOwnBarsBack (longer);
    check (std::abs (longer.lengthBeats - 24.0) < 1.0e-9 && longer.meters.empty(), "bars under the tab: longer own bars");
    // A pickup stays; a start at 0 is bar 1.
    Phrase up;
    up.setPickup (1.0);
    polyBarsUnderPhrase (up, p, -1, 1.0);
    check (std::abs (up.pickupBeats - 1.0) < 1.0e-9 && up.meterAt (1).name() == "7/8" && std::abs (up.barStart (1) - 1.0) < 1.0e-9,
           "bars under the tab: after a pickup");
    Phrase zero;
    polyBarsUnderPhrase (zero, p, -1, 0.0);
    checkEq (zero.meterAt (0).name() + " " + zero.meterAt (1).name(), std::string ("7/8 9/8"), "bars under the tab: from the first beat");
}

static void testPolyWriteAt()
{
    Instrument guitar;
    {
        // Bars 7/8 9/8 -> the phrase's bars; after them 4/4 again. Written from the cursor's bar line.
        Polyrhythm p;
        polySetPulses (p, { 2 });
        p = withOldBars (p, "2 3.5 4.5");
        p.followTempo = true;
        Phrase phrase;
        phrase.lengthBeats = 16.0;
        const auto r = writePolyrhythmAt (phrase, guitar, p, 2.5, 2, 120.0, false);
        check (r.meters && r.start == 0.0 && std::abs (r.end - 8.0) < 1.0e-9, "poly write at: from the bar line, 2 bars");
        check (std::abs (phrase.barBeats (0) - 3.5) < 1.0e-9 && std::abs (phrase.barBeats (1) - 4.5) < 1.0e-9
               && std::abs (phrase.barBeats (2) - 4.0) < 1.0e-9, "poly write at: 7/8 9/8, then 4/4 again");
        check (phrase.meterAt (1).beatUnit == 8 && phrase.meterAt (1).beatsPerBar == 9, "poly write at: the second bar is 9/8");
        check (! r.tempos && r.firstBpm == 0.0, "poly write at: Follow DAW tempo writes no tempo");
    }
    {
        // A 3-beat cycle in 4/4 -> 3/4 bars; its own tempo and Speed up -> tempo changes, then the old tempo again.
        Polyrhythm p;
        polySetPulses (p, { 3 });
        p.cycleBeats = 3.0;
        p.followTempo = false;
        p.bpm = 100.0;
        p.rampOn = true;
        p.rampTo = 120.0;
        p.rampStep = 10.0;
        p.rampEvery = 1;
        Phrase phrase;
        phrase.lengthBeats = 16.0;
        const auto r = writePolyrhythmAt (phrase, guitar, p, 0.0, 3, 90.0, false);
        check (r.meters && std::abs (phrase.barBeats (0) - 3.0) < 1.0e-9 && std::abs (phrase.barBeats (3) - 4.0) < 1.0e-9,
               "poly write at: a 3-beat cycle is a 3/4 bar");
        check (r.tempos && r.firstBpm == 100.0, "poly write at: bar 1 gets the rhythm's tempo (the Tempo setting)");
        check (phrase.bpmAt (1, 100.0) == 110.0 && phrase.bpmAt (2, 100.0) == 120.0 && phrase.bpmAt (3, 100.0) == 90.0,
               "poly write at: Speed up bar by bar, then the old tempo");
        check (r.added == 9, "poly write at: 3 hits in 3 cycles");
    }
    {
        // Long cycles: 32 beats is still one bar; 64 beats is no time signature: 16 bars of 4/4 each, and Speed up and the
        // old tempo come where the cycles are.
        Polyrhythm p;
        polySetPulses (p, { 16 });
        p.cycleBeats = 32.0;
        p.followTempo = true;
        Phrase one;
        const auto r = writePolyrhythmAt (one, guitar, p, 0.0, 1, 120.0, false);
        check (r.meters && std::abs (one.barBeats (0) - 32.0) < 1.0e-9 && std::abs (phraseFromText (phraseToText (one)).barBeats (0) - 32.0) < 1.0e-9,
               "poly write at: a 32-beat cycle is one bar, also when saved");
        p = polyFromText (polyToText (p));
        p.cycleBeats = 64.0;
        check (polyFromText (polyToText (p)).cycleBeats == 64.0, "a 64-beat cycle is saved");
        p.followTempo = false;
        p.bpm = 100.0;
        p.rampOn = true; p.rampTo = 120.0; p.rampStep = 10.0; p.rampEvery = 1;
        Phrase two;
        const auto w = writePolyrhythmAt (two, guitar, p, 0.0, 2, 90.0, false);
        check (w.metersImpossible && w.end == 128.0 && w.added == 32 && two.notes.back().start == 124.0 && two.barBeats (0) == 4.0, "poly write at: 64-beat cycles over 4/4 bars");
        check (two.bpmAt (15, 100.0) == 100.0 && two.bpmAt (16, 100.0) == 110.0 && two.bpmAt (31, 100.0) == 110.0 && two.bpmAt (32, 100.0) == 90.0,
               "poly write at: the tempo changes with the 64-beat cycles");
    }
    {
        // 7 layers on 6 strings: the one that never hits with another shares its string; notes there end at the next one.
        Polyrhythm p;
        polySetPulses (p, { 2, 2, 2, 2, 2, 2, 2 });
        p.layers[6].offset = 0.5;
        Phrase phrase;
        std::vector<int> skipped;
        const int added = writePolyrhythm (phrase, guitar, p, 0.0, 1, &skipped);
        check (skipped.empty() && added == 14, "poly write: a 7th layer shares a string when it never hits together");
        bool cut = false;
        for (const auto& n : phrase.notes) cut = cut || std::abs (n.length - 0.5) < 1.0e-9;
        check (cut, "poly write: on a shared string a note ends where the next starts");
    }
    {
        // As heard: Gaps leave cycles empty; chance hits as rolled.
        Polyrhythm p;
        polySetPulses (p, { 3, 2 });
        p.gap = 1;   // every other cycle, layers after the first are silent
        Phrase every, heard;
        checkEq (writePolyrhythm (every, guitar, p, 0.0, 2, nullptr, false), 10, "poly write: every hit (2 cycles)");
        checkEq (writePolyrhythm (heard, guitar, p, 0.0, 2, nullptr, true), 8, "poly write: as heard, the gap cycle is empty");
        p.gap = 0;
        polySetPattern (p.layers[0], "1 2?50 3");
        int expected = 0;
        for (long long loop = 0; loop < 8; ++loop)
            for (int k = 0; k < 3; ++k) expected += polyRolledIn (p, 0, k, loop) ? 1 : 0;
        Phrase rolled;
        writePolyrhythm (rolled, guitar, p, 0.0, 8, nullptr, true);
        int firstLayer = 0;
        for (const auto& n : rolled.notes) firstLayer += n.length > 1.0 && n.length < 1.5 ? 1 : 0;   // 3 in 4 beats: 1.33 each
        checkEq (firstLayer, expected, "poly write: as heard, chance hits as rolled");
        check (expected > 8 && expected < 24, "poly write: some chance hits play, some do not");
    }
}

static void testRhythmInOrder()
{
    // Rhythm... with Notes in order: the notes go onto the hits one after another (the step editor replaces Make tuplet).
    auto note = [] (int s, int f, double start, double length)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = length;
        return n;
    };
    auto near = [] (double a, double b) { return std::abs (a - b) < 1.0e-9; };
    Phrase p;
    p.lengthBeats = 4.0;
    for (int k = 0; k < 4; ++k) p.notes.push_back (note (0, 1 + k, k * 0.25, 0.25));   // four 16ths
    p.notes.push_back (note (0, 5, 1.0, 1.0));                                         // and a quarter
    p.notes.push_back (note (5, 0, 0.0, 2.0));                                         // a bass note, not selected
    p.sort();
    std::vector<int> five;
    for (int i = 0; i < (int) p.notes.size(); ++i) if (p.notes[(size_t) i].string == 0) five.push_back (i);
    RhythmSelection sel;
    check (rhythmOfNotes (p, five, sel) && sel.steps.size() == 2 && sel.steps[0].parts.size() == 4, "in order: 4 16ths and a quarter");

    // Beat 1 gets a 5th part: the quarter moves in, a quintuplet; beat 2 stays empty.
    auto steps = sel.steps;
    steps[0].parts.push_back (PolyNode {});
    auto q = p;
    int leftOut = -1;
    checkEq ((int) writeRhythm (q, sel, steps, true, &leftOut).size(), 5, "in order: 5 notes");
    int inFive = 0;
    for (const auto& n : q.notes)
        if (n.string == 0 && n.tuplet == 5 && near (n.tupletSpan, 1.0) && near (n.tupletFrom, 0.0) && near (n.length, 0.2)
            && near (n.start, (n.fret - 1) * 0.2)) ++inFive;
    check (inFive == 5 && leftOut == 0, "in order: frets 1..5 as a quintuplet in beat 1");
    check (std::none_of (q.notes.begin(), q.notes.end(), [] (const NoteEvent& n) { return n.string == 0 && n.start >= 1.0 - 1.0e-9; }),
           "in order: beat 2 is empty now");
    check (std::any_of (q.notes.begin(), q.notes.end(), [&] (const NoteEvent& n) { return n.string == 5 && near (n.length, 2.0); }),
           "in order: the other string does not change");

    // Beat 1 as a triplet: 3 notes fit there, the 4th goes to beat 2, the 5th is left out.
    steps = sel.steps;
    steps[0].parts.resize (3);
    auto t = p;
    checkEq ((int) writeRhythm (t, sel, steps, true, &leftOut).size(), 4, "in order triplet: 4 notes");
    check (leftOut == 1, "in order triplet: one note left out");

    // Off: a split block plays its own note in each part (a note repeated as a triplet).
    steps = sel.steps;
    steps[1].parts.assign (3, PolyNode {});
    for (auto& part : steps[1].parts) part.tag = sel.steps[1].tag;
    auto r = p;
    checkEq ((int) writeRhythm (r, sel, steps, false).size(), 7, "copies: the quarter played 3 times");
    int fives = 0;
    for (const auto& n : r.notes) fives += n.fret == 5 && n.tuplet == 3 ? 1 : 0;
    checkEq (fives, 3, "copies: as a triplet");
}

// Tuplets inside tuplets: the model and its save format, the sheet music, Play & Write's step editor (a tree of the notes'
// rhythm and back) and the Polyrhythm tab writing nested splits.
static void testNestedTuplets()
{
    using namespace notation;
    const Instrument guitar;
    const TabExportInfo info;
    auto near = [] (double a, double b) { return std::abs (a - b) < 1.0e-9; };
    auto note = [] (int s, int f, double start, double length, std::vector<TupletGroup> chain)
    {
        NoteEvent n;
        n.string = s; n.fret = f; n.start = start; n.length = length;
        setTupletChain (n, chain);
        return n;
    };
    const double t = 1.0 / 3.0, t9 = 1.0 / 9.0;
    const TupletGroup outer { 3, 1.0, 0.0 }, inner { 3, t, t };

    // A triplet in beat 1 whose middle note is a triplet again, then a note on beat 2.
    Phrase p;
    p.lengthBeats = 4.0;
    p.notes = { note (0, 5, 0.0, t, { outer }), note (0, 7, t, t9, { outer, inner }), note (0, 8, t + t9, t9, { outer, inner }),
                note (0, 9, t + 2 * t9, t9, { outer, inner }), note (0, 10, 2 * t, t, { outer }), note (0, 12, 1.0, 1.0, {}) };
    double place = 0.0;
    checkEq (tupletNormalOf ({ outer, inner }, 1, 4, &place), 2, "nested: 3 in a triplet's note = 3:2");
    check (near (place, 0.25), "nested: written as 16ths");
    checkEq (tupletNormalOf ({ outer, TupletGroup { 5, t, t } }, 1, 4, &place), 4, "nested: 5 in a triplet's note = 5:4");
    check (near (place, 0.125), "nested: written as 32nds");

    const auto back = phraseFromText (phraseToText (p));
    check (back.notes.size() == 6 && back.notes[2].innerTuplets.size() == 1 && back.notes[2].innerTuplets[0].n == 3
           && std::abs (back.notes[2].innerTuplets[0].span - t) < 1.0e-6 && back.notes[0].innerTuplets.empty(),
           "nested: saved and loaded");
    checkEq (tupletGroupAt (p, 2, 1), std::vector<int> { 1, 2, 3 }, "nested: the inner group's notes");

    {
        const auto s = notate (p, guitar);
        const auto& e = s.bars[0].voices[0].events;
        check (e.size() >= 5 && e[0].value == 8 && e[0].tuplet == 3 && e[0].tupletNormal == 2 && e[0].innerTuplets.empty() && e[0].tupletStart,
               "nested notation: the triplet's first note");
        bool innerOk = e.size() >= 5;
        for (int k = 1; k <= 3 && innerOk; ++k)
            innerOk = e[(size_t) k].value == 16 && e[(size_t) k].tuplet == 3 && e[(size_t) k].innerTuplets.size() == 1
                   && e[(size_t) k].innerTuplets[0].n == 3 && e[(size_t) k].innerTuplets[0].normal == 2;
        check (innerOk && e[1].innerTuplets[0].start && e[3].innerTuplets[0].stop && ! e[2].innerTuplets[0].start,
               "nested notation: three 16ths in a bracket inside the triplet");
        check (e.size() >= 5 && e[4].value == 8 && e[4].tupletStop && e[4].innerTuplets.empty(), "nested notation: the triplet's last note");
        const auto xml = phraseToMusicXml (p, guitar, info);
        check (musicXmlBarsAreFull (xml, 1, s.barTicks), "nested notation: MusicXML bar is full");
        check (xml.find ("<actual-notes>9</actual-notes><normal-notes>4</normal-notes>") != std::string::npos
               && xml.find ("<tuplet type=\"start\" number=\"2\"") != std::string::npos, "nested notation: MusicXML nested brackets");
        check (phraseToSheetMusicPdf (p, guitar, info, true).size() > 1000, "nested notation: sheet music PDF");
    }

    // A plain split inside a triplet's note: two triplet 16ths in the same bracket (not rounded).
    {
        Phrase h;
        h.lengthBeats = 4.0;
        h.notes = { note (0, 5, 0.0, t, { outer }), note (0, 7, t, t / 2, { outer }), note (0, 8, t * 1.5, t / 2, { outer }),
                    note (0, 9, 2 * t, t, { outer }), note (0, 12, 1.0, 1.0, {}) };
        const auto s = notate (h, guitar);
        const auto& e = s.bars[0].voices[0].events;
        check (e.size() >= 4 && e[0].value == 8 && e[1].value == 16 && e[2].value == 16 && e[3].value == 8
               && e[1].tuplet == 3 && e[2].tuplet == 3 && e[1].innerTuplets.empty() && e[0].tupletStart && e[3].tupletStop,
               "split in a triplet: 8 16 16 8 in one triplet bracket");
        check (musicXmlBarsAreFull (phraseToMusicXml (h, guitar, info), 1, s.barTicks), "split in a triplet: MusicXML bar is full");
    }

    // Short notes in a quintuplet (2/3 of one of its notes, a 64th): still a quintuplet, their written lengths rounded.
    {
        const double f = 0.2;
        const TupletGroup five { 5, 1.0, 0.0 };
        Phrase h;
        h.lengthBeats = 4.0;
        h.notes = { note (0, 5, 0.0, f * 2.0 / 3.0, { five }), note (0, 7, f, 0.0625, { five }), note (0, 9, 2 * f, f, { five }),
                    note (0, 10, 3 * f, f, { five }), note (0, 11, 4 * f, f, { five }), note (0, 12, 1.0, 1.0, {}) };
        const auto s = notate (h, guitar);
        const auto& e = s.bars[0].voices[0].events;
        check (! e.empty() && e[0].tuplet == 5 && e[0].tupletStart, "short notes in a quintuplet: still a quintuplet");
        check (musicXmlBarsAreFull (phraseToMusicXml (h, guitar, info), 1, s.barTicks), "short notes in a quintuplet: MusicXML bar is full");
    }

    // Text tab and PDF tab: tuplet brackets (every level), pick strokes, tremolo picking.
    {
        Phrase h;
        h.lengthBeats = 4.0;
        h.notes = { note (0, 5, 0.0, t, { outer }), note (0, 7, t, t9, { outer, inner }), note (0, 8, t + t9, t9, { outer, inner }),
                    note (0, 9, t + 2 * t9, t9, { outer, inner }), note (0, 10, 2 * t, t, { outer }), note (1, 12, 1.0, 1.0, {}),
                    note (2, 3, 2.0, 2.0, {}) };
        h.notes[0].pick = 1;
        h.notes[4].pick = 2;
        h.notes[6].tremolo = 4;
        const auto text = phraseToTextTab (h, guitar, info);
        std::istringstream lines (text);
        std::string line, tupletLines, pickLine;
        while (std::getline (lines, line))
        {
            if (line.find ('|') != std::string::npos && line.find ("-3-") != std::string::npos && line.find_first_not_of (" |-3") == std::string::npos)
                tupletLines += line + "\n";
            if (line.find ('D') != std::string::npos && line.find ('U') != std::string::npos && line.find_first_not_of (" DU") == std::string::npos)
                pickLine = line;
        }
        check (std::count (tupletLines.begin(), tupletLines.end(), '\n') == 2, "text tab: a bracket line for the triplet and one for the triplet inside it");
        check (! pickLine.empty() && pickLine.find ('D') < pickLine.find ('U'), "text tab: pick strokes D then U over their notes");
        check (text.find ("TP-") != std::string::npos, "text tab: tremolo picking section");
        const auto pdf = phraseToPdf (h, guitar, info);
        check (pdf.find ("(T.P.) Tj") != std::string::npos && pdf.find ("(3) Tj") != std::string::npos, "pdf tab: tremolo and tuplet numbers");
    }

    // The step editor: the notes as a tree and back unchanged; then the last note split into a quintuplet.
    {
        RhythmSelection sel;
        check (rhythmOfNotes (p, { 0, 1, 2, 3, 4 }, sel), "rhythm tree: made");
        check (sel.steps.size() == 1 && near (sel.stepBeats, 1.0) && sel.steps[0].parts.size() == 3 && sel.steps[0].parts[1].parts.size() == 3,
               "rhythm tree: a triplet with a triplet inside");
        auto same = p;
        checkEq ((int) writeRhythm (same, sel, sel.steps).size(), 5, "rhythm tree: written back, 5 notes");
        bool equal = same.notes.size() == p.notes.size();
        for (size_t i = 0; equal && i < p.notes.size(); ++i)
            equal = same.notes[i].fret == p.notes[i].fret && near (same.notes[i].start, p.notes[i].start)
                 && near (same.notes[i].length, p.notes[i].length) && tupletDepth (same.notes[i]) == tupletDepth (p.notes[i]);
        check (equal, "rhythm tree: written back unchanged");

        auto steps = sel.steps;
        PolyNode part;
        part.tag = steps[0].parts[2].tag;
        steps[0].parts[2].parts.assign (5, part);
        auto five = p;
        checkEq ((int) writeRhythm (five, sel, steps).size(), 9, "rhythm tree: a quintuplet in the last note");
        int quint = 0;
        for (const auto& n : five.notes)
            if (tupletDepth (n) == 2 && n.innerTuplets[0].n == 5 && n.fret == 10 && near (n.length, t / 5)) ++quint;
        checkEq (quint, 5, "rhythm tree: the last note played 5 times in its place");
        const auto s = notate (five, guitar);
        check (musicXmlBarsAreFull (phraseToMusicXml (five, guitar, info), 1, s.barTicks), "rhythm tree: MusicXML bar is full");

        // A rest: the block's notes go, the note before rings on into it.
        auto rested = sel.steps;
        rested[0].parts[2].rest = true;
        auto rr = p;
        checkEq ((int) writeRhythm (rr, sel, rested).size(), 4, "rhythm tree: a rest takes its note out");
    }

    // + Layer from selection on nested tuplets: the layer is the tree, and writing it back gives the same tuplets.
    {
        Polyrhythm only;
        only.numLayers = 0;
        only.cycleBeats = 1.0;
        std::string why;
        check (polyLayerFromNotes (only, p, { 0, 1, 2, 3, 4 }, &why) && only.numLayers == 1, "nested to layer: one layer (" + why + ")");
        Phrase out;
        checkEq (writePolyrhythm (out, guitar, only, 0.0, 1, nullptr), 5, "nested to layer and back: 5 notes");
        int deep = 0;
        for (const auto& n : out.notes)
            if (tupletDepth (n) == 2 && sameTupletGroup (n.innerTuplets[0], inner) && n.tuplet == 3 && near (n.tupletSpan, 1.0)) ++deep;
        checkEq (deep, 3, "nested to layer and back: the triplet inside the triplet");
    }

    // The Polyrhythm tab writes splits inside splits with every level.
    {
        Polyrhythm nest;
        nest.numLayers = 1;
        nest.layers[0] = polyDefaultLayer (0, 4);
        polySetPattern (nest.layers[0], "(1 (2 3 4) 5) 6 7 8");
        Phrase out;
        checkEq (writePolyrhythm (out, guitar, nest, 0.0, 1, nullptr), 8, "poly nested write: 8 notes");
        int deep = 0, triplet = 0;
        for (const auto& n : out.notes)
        {
            if (tupletDepth (n) == 2 && sameTupletGroup (n.innerTuplets[0], inner)) ++deep;
            if (tupletDepth (n) >= 1 && n.tuplet == 3 && near (n.tupletFrom, 0.0) && near (n.tupletSpan, 1.0)) ++triplet;
        }
        check (deep == 3 && triplet == 5, "poly nested write: a triplet with a triplet inside");
        out.lengthBeats = 4.0;
        const auto s = notate (out, guitar);
        check (musicXmlBarsAreFull (phraseToMusicXml (out, guitar, info), 1, s.barTicks), "poly nested write: MusicXML bar is full");
    }
}

// Song Chords: a made-up song (guitar-like chords, a bass, drums) with a tempo that moves, then edits and the tab.
static void testSongChords()
{
    constexpr double rate = 44100.0, tau = 6.283185307179586;
    struct Part { const char* name; std::vector<int> notes; int beats; };
    const std::vector<Part> parts { { "C", { 36, 48, 52, 55, 60, 64 }, 4 }, { "Am", { 33, 45, 52, 57, 60, 64 }, 4 }, { "F", { 29, 41, 48, 53, 57, 60 }, 4 },
                                    { "G", { 31, 43, 47, 50, 55, 59 }, 4 }, { "E5", { 28, 40, 47, 52 }, 2 }, { "Dm", { 38, 50, 57, 62, 65 }, 2 }, { "G", { 31, 43, 47, 50, 55, 59 }, 4 } };
    std::vector<float> x ((size_t) (rate * 60.0), 0.0f);
    std::vector<double> beats;
    std::vector<std::pair<double, std::string>> truth;
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    double t = 1.0;
    for (int round = 0; round < 3; ++round)
        for (auto& part : parts)
        {
            truth.push_back ({ t, part.name });
            for (int b = 0; b < part.beats; ++b)
            {
                const double len = 60.0 / (100.0 + 0.15 * (double) beats.size());   // from 100 up to 110 BPM
                beats.push_back (t);
                const size_t from = (size_t) (t * rate), n = (size_t) (len * rate);
                for (int note : part.notes)
                {
                    const double hz = 440.0 * std::pow (2.0, (note - 69) / 12.0);
                    for (size_t i = 0; i < n; ++i)
                        for (int h = 1; h <= 6; ++h)
                            x[from + i] += (float) (0.05 * std::sin (tau * hz * h * (double) i / rate) / h * std::exp (-2.0 * (double) i / rate));
                }
                for (size_t i = 0; i < 4000; ++i) x[from + i] += 0.25f * noise (rng) * std::exp (-(float) i / 700.0f);
                t += len;
            }
        }
    x.resize ((size_t) ((t + 0.5) * rate));

    auto song = analyseSong (x.data(), x.size(), rate);
    double right = 0.0, all = 0.0;
    for (double at = beats.front(); at < t; at += 0.01)
    {
        std::string want;
        for (auto& [s, n] : truth) if (s <= at) want = n;
        const int i = songChordAt (song, at);
        all += 1.0;
        right += i >= 0 && song.chords[(size_t) i].name == want;
    }
    check (right > 0.93 * all, "song chords: the right chord at the right time (" + std::to_string (right / all) + ")");
    check (std::abs (song.bpm - 105.0) < 4.0 && song.beatsPerBar == 4, "song chords: tempo and bars (" + std::to_string (song.bpm) + ")");
    int close = 0;
    for (double b : beats) for (double f : song.beats) if (std::abs (f - b) < 0.05) { ++close; break; }
    check (close >= (int) beats.size() - 2, "song chords: the beats are found");
    check (! song.chords.empty() && song.chords.front().name.empty() && song.chords.front().end > 0.7, "song chords: silence before the song is no chord");
    for (size_t i = 1; i < song.chords.size(); ++i) check (std::abs (song.chords[i].start - song.chords[i - 1].end) < 1.0e-9, "song chords: no gaps");
    check (analyseSong (x.data(), x.size(), rate, {}, [] (float p) { return p < 0.3f; }).beats.empty(), "song chords: stopped = nothing");
    check (analyseSong (x.data(), 1000, rate).beats.empty(), "song chords: too short = nothing");
    const std::vector<float> silent ((size_t) (rate * 5.0), 0.0f);
    const auto quiet = analyseSong (silent.data(), silent.size(), rate);
    for (auto& c : quiet.chords) check (c.name.empty(), "song chords: silence has no chord");

    // Saved and read back.
    const auto text = songToText (song);
    check (songToText (songFromText (text)) == text, "song chords: text round trip");
    check (songToText ({}).empty() && songFromText ("").beats.empty() && songFromText ("S x\nB 1\nC 3 2").beats.empty(), "song chords: no song, broken text");

    // As tab: every chord starts at its real time, although the band gets faster.
    const Instrument guitar;
    const auto tab = songToPhrase (song, guitar);
    check (tab.leftOut == 0 && tab.written > 10, "song tab: every chord is written");
    auto secondsOf = [&] (const SongPhrase& s, double beat)     // the real time Play reaches a beat of the phrase
    {
        double at = 0.0;
        for (int bar = 0; s.phrase.barStart (bar) < beat; ++bar)
            at += (std::min (beat, s.phrase.barStart (bar + 1)) - s.phrase.barStart (bar)) * 60.0 / s.phrase.bpmAt (bar, s.firstBpm);
        return at;
    };
    double worst = 0.0;
    for (auto& c : song.chords)
        if (! c.name.empty() && c.start >= song.beats.front())
            worst = std::max (worst, std::abs (song.beats.front() + secondsOf (tab, std::round (songBeatAt (song, c.start) * 2.0) / 2.0) - c.start));
    check (worst < 0.06, "song tab: the real times are kept (" + std::to_string (worst) + " s)");
    check (tab.phrase.tempos.size() >= 2 && tab.phrase.tempos.size() < 15, "song tab: the tempo follows the band");
    check (tab.phrase.notes.size() > 40 && phraseToText (phraseFromText (phraseToText (tab.phrase))) == phraseToText (tab.phrase), "song tab: a normal phrase");

    // An even tempo: one tempo, no changes, also over a long song. A pickup before the first 1.
    SongAnalysis even;
    for (int i = 0; i < 1000; ++i) even.beats.push_back (0.25 + i * 60.0 / 121.37 + 0.008 * std::sin (i * 1.7));
    even.bpm = 121.37;
    even.seconds = even.beats.back();
    even.firstDownbeat = 2;
    even.chords = { { 0.0, even.beats[2], "G", 1.0f, {} }, { even.beats[2], even.beats[900], "Cmaj7", 0.5f, { "C", "Em" } }, { even.beats[900], even.seconds, "zzz", 1.0f, {} } };
    const auto one = songToPhrase (even, guitar);
    check (one.phrase.tempos.size() <= 1 && one.phrase.pickupBeats == 2.0, "song tab: a steady song has one tempo");
    check (std::abs (0.25 + secondsOf (one, 900.0) - even.beats[900]) < 0.04, "song tab: no drift over a long song");
    check (one.written == 2 && one.leftOut == 1, "song tab: a name that is no chord is left out");
    check (songToPhrase (even, guitar, 8).phrase.barCount() <= 8, "song tab: at most so many bars");
    {
        // The longest phrase: its last 64th is saved, read and played at exactly its place.
        Phrase p;
        p.lengthBeats = p.barStart (kMaxPhraseBars);
        NoteEvent n;
        n.string = 2; n.fret = 7; n.start = p.lengthBeats - 1.0 / 16.0; n.length = 1.0 / 16.0;
        p.notes.push_back (n);
        const auto back = phraseFromText (phraseToText (p));
        check (kMaxPhraseBars == 2048 && back.barCount() == 2048 && back.notes.size() == 1 && back.notes[0].start == 8191.9375, "longest phrase: saved and read exactly");
        const auto events = renderPhrase (back, guitar, MidiSettings {}, 300.0);
        check (std::any_of (events.begin(), events.end(), [] (const MidiEvent& e) { return (e.data[0] & 0xF0) == 0x90 && e.data[2] > 0 && e.beat == 8191.9375; }),
               "longest phrase: its last note plays at its place");
    }

    // Changes by hand.
    auto e = even;
    songRename (e, 1, "G", false);
    check (e.chords.size() == 2 && e.chords[0].name == "G" && e.chords[0].end == even.beats[900], "song edit: the same names join");
    e = even;
    songSplit (e, 1, 10.1);
    check (e.chords.size() == 4 && std::abs (e.chords[2].start - even.beats[10]) < 1.0e-9 && e.chords[2].name == "Cmaj7", "song edit: split");
    songRename (e, 2, "Em", false);
    check (e.chords[2].name == "Em" && e.chords[2].others.front() == "Cmaj7", "song edit: the old name stays a choice");
    songMoveEdge (e, 1, 12.0);
    check (std::abs (e.chords[1].end - even.beats[12]) < 1.0e-9 && e.chords[2].start == e.chords[1].end, "song edit: move an edge");
    songMoveEdge (e, 1, -50.0);
    check (e.chords[1].end > e.chords[1].start && e.chords[2].end > e.chords[2].start, "song edit: an edge stops at the chord's start");
    auto twice = even;
    check (songDouble (twice, true) && twice.beats.size() == 1999 && songDouble (twice, false) && twice.beats.size() == 1000 && twice.firstDownbeat == even.firstDownbeat % 2 + 0,
           "song edit: twice as fast and back");
    for (int i = 0; i < 20; ++i) songDouble (twice, true);
    check (twice.bpm <= 300.0, "song edit: never faster than 300 BPM");

    for (const char* n : { "C", "Am", "F", "G5", "Bb", "F#m7b5", "C/E", "Dsus4", "Baug", "G#dim7", "Ebmaj7" })
        check (! songShape (n, guitar).frets.empty(), std::string ("song shape: ") + n);
    for (int strings = 6; strings <= 9; ++strings)
    {
        Instrument g;
        g.setNumStrings (strings);
        check (! songShape ("Am7", g).frets.empty(), "song shape on " + std::to_string (strings) + " strings");
    }
    check (songShape ("hello", guitar).frets.empty(), "song shape: not a chord");
    check (chordsForReharm (songSpans (song)).find ("Am") != std::string::npos, "song chords for the Reharm Lab");
}

int main()
{
    testSongChords();
    testPolyrhythm();
    testOldBarList();
    testLayerBars();
    testPolyLimits();
    testAccents();
    testStepBeats();
    testPickClock();
    testChordNames();
    testChordSymbols();
    testTabExport();
    testPalmMute();
    testMeterChanges();
    testNotation();
    testEarTraining();
    testChordTimeline();
    testGuitarPro3();
    testPolyTracking();
    testRecorder();
    testSpectrum();
    testFullCalibration();
    testCalibrationDraft();
    testSetupPreset();
    testCalibrationAudio();
    testNoteLearner();
    testPolyPractice();
    testCalibrationHints();
    testTimbreString();
    testChordTracking();
    testPitchDetector();
    testTracker();
    testCalibration();
    testNotes();
    testInstrument();
    testChords();
    testReharm();
    testChordTypes();
    testTonnetz();
    testChordSuggest();

    testTimedProgression();
    testVoicings();
    testTrainer();
    testMidi();
    // These leave notation::kBeat changed (finer ticks for their tuplets): after the others.
    testRhythmInOrder();
    testPolyPart();
    testPolyFractions();
    testPolyElevens();
    testPolyUnderPhrase();
    testRhythmTrack();
    testPolyBarsUnderPhrase();
    testPolyWriteAt();
    testTupletVoices();
    testSlideParts();
    testNestedTuplets();

    if (failures == 0)
        std::printf ("All tests passed.\n");
    return failures == 0 ? 0 : 1;
}
