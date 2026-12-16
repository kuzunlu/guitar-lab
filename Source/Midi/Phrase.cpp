#include "Midi/Phrase.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace gl
{
    std::string techniqueName (Technique t)
    {
        switch (t)
        {
            case Technique::Normal:          return "Normal";
            case Technique::HammerOn:        return "Hammer-on";
            case Technique::PullOff:         return "Pull-off";
            case Technique::Tap:             return "Tap";
            case Technique::PalmMute:        return "Palm mute";
            case Technique::DeadNote:        return "Dead note";
            case Technique::NaturalHarmonic: return "Natural harmonic";
            case Technique::PinchHarmonic:   return "Pinch harmonic";
            case Technique::NumTechniques:   break;
        }
        return {};
    }

    std::string bendPresetName (BendPreset p)
    {
        switch (p)
        {
            case BendPreset::None:              return "No bend";
            case BendPreset::Bend:              return "Bend";
            case BendPreset::BendAndRelease:    return "Bend + release";
            case BendPreset::PreBend:           return "Pre-bend";
            case BendPreset::PreBendAndRelease: return "Pre-bend + release";
            case BendPreset::BendHold:          return "Slow bend + hold";
            case BendPreset::QuarterBend:       return "Quarter-tone bend";
        }
        return {};
    }

    std::vector<BendPoint> makeBend (BendPreset preset, double st)
    {
        switch (preset)
        {
            case BendPreset::None:              return {};
            case BendPreset::Bend:              return { { 0.0, 0 }, { 0.25, st }, { 1.0, st } };
            case BendPreset::BendAndRelease:    return { { 0.0, 0 }, { 0.25, st }, { 0.55, st }, { 0.8, 0 }, { 1.0, 0 } };
            case BendPreset::PreBend:           return { { 0.0, st }, { 1.0, st } };
            case BendPreset::PreBendAndRelease: return { { 0.0, st }, { 0.3, st }, { 0.6, 0 }, { 1.0, 0 } };
            case BendPreset::BendHold:          return { { 0.0, 0 }, { 0.6, st }, { 1.0, st } };
            case BendPreset::QuarterBend:       return { { 0.0, 0 }, { 0.2, 0.5 }, { 1.0, 0.5 } };
        }
        return {};
    }

    std::string slideTypeName (SlideType s)
    {
        switch (s)
        {
            case SlideType::None:         return "No slide";
            case SlideType::SlideTo:      return "Slide to fret";
            case SlideType::SlideInBelow: return "Slide in from below";
            case SlideType::SlideInAbove: return "Slide in from above";
            case SlideType::SlideOutDown: return "Slide out down";
            case SlideType::SlideOutUp:   return "Slide out up";
        }
        return {};
    }

    // -----------------------------------------------------------------------
    void Phrase::add (const NoteEvent& n)
    {
        notes.push_back (n);
        sort();
    }

    void Phrase::addChord (const Voicing& v, double start, double length, int velocity,
                           bool down, double strumMs, double bpm, Technique technique)
    {
        // Played strings from low (high index) to high (index 0).
        std::vector<int> strings;
        for (int s = (int) v.frets.size() - 1; s >= 0; --s)
            if (v.frets[(size_t) s] != kMuted)
                strings.push_back (s);

        if (! down)
            std::reverse (strings.begin(), strings.end());

        const double totalSpread = (strumMs / 1000.0) * (bpm / 60.0); // ms -> beats
        const int group = nextGroup++;
        const int count = (int) strings.size();

        for (int i = 0; i < count; ++i)
        {
            const double offset = count > 1 ? totalSpread * i / (count - 1) : 0.0;
            NoteEvent n;
            n.string    = strings[(size_t) i];
            n.fret      = v.frets[(size_t) n.string];
            n.start     = start;            // written together (one spot in the tab); the strum is heard on playback
            n.length    = length;
            n.strumDelay = offset;
            n.velocity  = std::clamp (velocity - i * 2, 1, 127); // later strings a little softer, like a real strum
            n.technique = technique;
            n.group     = group;
            notes.push_back (n);
        }
        sort();
    }

    void Phrase::removeAt (double beat, int string)
    {
        notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const NoteEvent& n)
        {
            return n.string == string && beat >= n.start && beat < n.start + n.length;
        }), notes.end());
    }

    void Phrase::clear()
    {
        notes.clear();
        nextGroup = 0;
    }

    void Phrase::sort()
    {
        std::stable_sort (notes.begin(), notes.end(), [] (const NoteEvent& a, const NoteEvent& b) { return a.start < b.start; });
    }

    double Phrase::endBeat() const
    {
        double end = 0;
        for (const auto& n : notes)
            end = std::max (end, n.start + n.length);
        return end;
    }

    int soundingNote (const NoteEvent& n, const Instrument& inst)
    {
        const int fretted = inst.noteAt ({ n.string, n.fret });
        const int open    = inst.noteAt ({ n.string, 0 });

        switch (n.technique)
        {
            case Technique::NaturalHarmonic:
                switch (n.fret)
                {
                    case 12: case 24:       return open + (n.fret == 24 ? 24 : 12);
                    case 7:  case 19:       return open + 19;
                    case 5:                 return open + 24;
                    case 4:  case 9: case 16: return open + 28;
                    case 3:                 return open + 31;
                    default:                return fretted + 12; // not a real node: act like a touch harmonic
                }

            case Technique::PinchHarmonic:
                return fretted + 19;

            default:
                return fretted;
        }
    }

    bool slideTargetFollows (const Phrase& p, const NoteEvent& n)
    {
        if (n.slide != SlideType::SlideTo || n.slideToFret == n.fret)
            return false;
        const double end = n.start + n.length;
        return std::any_of (p.notes.begin(), p.notes.end(), [&] (const NoteEvent& m)
        {
            return &m != &n && m.string == n.string && m.fret == n.slideToFret && std::abs (m.start - end) < 1.0e-3;
        });
    }

    int tupletNormal (int n, double spanBeats)
    {
        const int span = std::max (1, (int) std::lround (spanBeats));
        int m = span;
        while (m * 2 <= n) m *= 2;
        return m;
    }

    // -----------------------------------------------------------------------
    std::string phraseToText (const Phrase& p)
    {
        std::ostringstream out;
        out.precision (10);   // 64ths far into a long phrase stay exact (2048.0625)
        out << "L " << p.lengthBeats << ' ' << p.nextGroup << '\n';
        if (p.beatsPerBar != 4 || p.beatUnit != 4) out << "M " << p.beatsPerBar << ' ' << p.beatUnit << '\n';
        for (const auto& k : p.keys)
            out << "K " << k.bar << ' ' << k.fifths << ' ' << (int) k.minor << ' ' << (int) k.automatic << '\n';
        for (const auto& n : p.notes)
        {
            out << "N " << n.string << ' ' << n.fret << ' ' << n.start << ' ' << n.length << ' ' << n.velocity << ' '
                << (int) n.technique << ' ' << (int) n.slide << ' ' << n.slideToFret << ' ' << n.slideStart << ' '
                << n.slideDistance << ' ' << (int) n.vibrato << ' ' << n.vibratoDepth << ' ' << n.vibratoRateHz << ' '
                << n.vibratoDelay << ' ' << (int) n.letRing << ' ' << n.group << ' ' << n.bend.size();
            for (const auto& b : n.bend)
                out << ' ' << b.position << ' ' << b.semitones;
            out << ' ' << n.pick << ' ' << n.slideInLength << ' ' << (int) n.slidePicked
                << ' ' << n.tuplet << ' ' << n.tupletSpan << ' ' << n.tupletFrom
                << ' ' << n.vibratoShape << ' ' << n.vibratoPerBeat << ' ' << n.tremolo << ' ' << n.strumDelay << '\n';   // added later: older phrases end before them
        }
        return out.str();
    }

    Phrase phraseFromText (const std::string& text)
    {
        Phrase p;
        std::istringstream in (text);
        std::string line;
        std::vector<size_t> strummedApart;   // notes saved before strum delays existed

        while (std::getline (in, line))
        {
            std::istringstream ls (line);
            std::string tag;
            ls >> tag;

            if (tag == "L")
            {
                ls >> p.lengthBeats >> p.nextGroup;
            }
            else if (tag == "M")
            {
                int beats = 4, unit = 4;
                if (ls >> beats >> unit && beats >= 1 && beats <= 16 && (unit == 2 || unit == 4 || unit == 8))
                {
                    p.beatsPerBar = beats;
                    p.beatUnit = unit;
                }
            }
            else if (tag == "K")
            {
                KeyChange k;
                int minor = 0, automatic = 1;
                if (ls >> k.bar >> k.fifths >> minor >> automatic)
                {
                    k.fifths = std::clamp (k.fifths, -7, 7);
                    k.minor = minor != 0;
                    k.automatic = automatic != 0;
                    p.keys.push_back (k);
                }
            }
            else if (tag == "N")
            {
                NoteEvent n;
                int tech = 0, slide = 0, vib = 0, ring = 0;
                size_t bendCount = 0;
                ls >> n.string >> n.fret >> n.start >> n.length >> n.velocity >> tech >> slide >> n.slideToFret
                   >> n.slideStart >> n.slideDistance >> vib >> n.vibratoDepth >> n.vibratoRateHz >> n.vibratoDelay
                   >> ring >> n.group >> bendCount;

                if (! ls)
                    continue;

                n.technique = (Technique) std::clamp (tech, 0, (int) Technique::NumTechniques - 1);
                n.slide     = (SlideType) std::clamp (slide, 0, (int) SlideType::SlideOutUp);
                n.vibrato   = vib != 0;
                n.letRing   = ring != 0;

                for (size_t i = 0; i < bendCount && i < 64; ++i)
                {
                    BendPoint b;
                    if (ls >> b.position >> b.semitones)
                        n.bend.push_back (b);
                }
                if (int pick = 0; ls >> pick) n.pick = std::clamp (pick, 0, 2);
                if (double in = 0.0; ls >> in) n.slideInLength = std::clamp (in, 0.0, 1.0);
                if (int picked = 0; ls >> picked) n.slidePicked = picked != 0;
                if (int tup = 0; ls >> tup >> n.tupletSpan >> n.tupletFrom && tup >= 2 && tup <= 31 && n.tupletSpan > 0.0)
                    n.tuplet = tup;
                else
                    n.tuplet = 0;
                if (int shape = 0, trem = 0; ls >> shape >> n.vibratoPerBeat >> trem)
                {
                    n.vibratoShape = std::clamp (shape, 0, 2);
                    n.vibratoPerBeat = std::clamp (n.vibratoPerBeat, 0.0, 16.0);
                    n.tremolo = std::clamp (trem, 0, 16);
                }
                else
                {
                    // Older phrases: the depth was the swing each way around the note.
                    n.vibratoShape = 1;
                    n.vibratoPerBeat = 0.0;
                    n.vibratoDepth *= 2.0;
                }
                if (double delay = 0.0; ls >> delay) n.strumDelay = std::clamp (delay, 0.0, 1.0);
                else strummedApart.push_back (p.notes.size());
                p.notes.push_back (n);
            }
        }
        // Older phrases wrote a strummed chord's notes apart: put them on the chord's first spot, the strum as a delay.
        std::map<int, double> chordStart;
        for (size_t i : strummedApart)
            if (const auto& n = p.notes[i]; n.group >= 0)
                chordStart[n.group] = chordStart.count (n.group) ? std::min (chordStart[n.group], n.start) : n.start;
        for (size_t i : strummedApart)
            if (auto& n = p.notes[i]; n.group >= 0)
                if (const double delay = n.start - chordStart[n.group]; delay > 1.0e-9 && delay <= 0.25)
                {
                    n.start -= delay;
                    n.length += delay;
                    n.strumDelay = delay;
                }
        p.sort();
        std::sort (p.keys.begin(), p.keys.end(), [] (const KeyChange& a, const KeyChange& b) { return a.bar < b.bar; });
        return p;
    }

    KeyChange Phrase::keyAt (int bar) const
    {
        KeyChange k;
        for (const auto& c : keys)
            if (c.bar <= bar) k = c;
        return k;
    }
}
