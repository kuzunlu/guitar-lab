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

    void strumChords (Phrase& p, const std::vector<int>& indices, int pick, double strumMs, double firstBpm)
    {
        auto& notes = p.notes;
        std::map<long long, std::vector<size_t>> chords;   // by spot (in millionths of a beat)
        for (size_t k = 0; k < notes.size(); ++k)
            for (int i : indices)
                if (i >= 0 && i < (int) notes.size()
                    && (k == (size_t) i || (notes[(size_t) i].group >= 0 && notes[k].group == notes[(size_t) i].group
                                            && std::abs (notes[k].start - notes[(size_t) i].start) < 1.0e-9)))
                {
                    chords[std::llround (notes[k].start * 1.0e6)].push_back (k);
                    break;
                }

        for (auto& [spot, chord] : chords)
        {
            if (pick >= 0)
                for (size_t k : chord) notes[k].pick = pick;
            if (chord.size() < 2) continue;
            // Low string (high index) first. Kept direction: the chord's pick sign, else up when the highest string sounds
            // before the lowest (a strum time of 0 leaves no order, so the sign must win).
            std::sort (chord.begin(), chord.end(), [&] (size_t a, size_t b) { return notes[a].string > notes[b].string; });
            int sign = 0;
            for (size_t k : chord) if (notes[k].pick != 0) sign = notes[k].pick;
            const bool up = pick >= 0 ? pick == 2
                          : sign != 0 ? sign == 2 : notes[chord.back()].strumDelay < notes[chord.front()].strumDelay;
            if (up) std::reverse (chord.begin(), chord.end());
            const double bpm = p.bpmAt (p.barAt (notes[chord.front()].start), firstBpm);
            const double spread = strumMs / 1000.0 * bpm / 60.0;
            for (size_t i = 0; i < chord.size(); ++i)
                notes[chord[i]].strumDelay = std::clamp (spread * (double) i / (double) (chord.size() - 1), 0.0, 1.0);
        }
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

    int Phrase::sectionAt (double beat) const
    {
        int found = -1;
        for (int i = 0; i < (int) sections.size(); ++i)
            if (sections[(size_t) i].at <= beat + 1.0e-9) found = i;
        return found;
    }

    double Phrase::sectionEnd (int index) const
    {
        return index + 1 < (int) sections.size() ? std::min (lengthBeats, sections[(size_t) index + 1].at) : lengthBeats;
    }

    void Phrase::setSection (double at, const std::string& name)
    {
        for (auto& s : sections)
            if (std::abs (s.at - at) < 1.0e-6) { s.name = name; return; }
        sections.push_back ({ std::max (0.0, at), name });
        std::sort (sections.begin(), sections.end(), [] (const Section& a, const Section& b) { return a.at < b.at; });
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
        for (int k = 0; k < 6 && spanBeats > 1.0e-9 && std::abs (spanBeats - std::round (spanBeats)) > 1.0e-6; ++k) spanBeats *= 2.0;
        const int span = std::max (1, (int) std::lround (spanBeats));
        int m = span;
        while (m * 2 <= n) m *= 2;
        return m;
    }

    std::string tupletLabel (int n, int normal)
    {
        int usual = 1;
        while (usual * 2 < n) usual *= 2;
        return std::to_string (n) + (normal > 0 && normal != usual ? ":" + std::to_string (normal) : std::string());
    }

    namespace
    {
        // The same groups up to and including `level` (both chains reach it).
        bool sameUpTo (const std::vector<TupletGroup>& a, const std::vector<TupletGroup>& b, size_t level)
        {
            if (a.size() <= level || b.size() <= level) return false;
            for (size_t k = 0; k <= level; ++k)
                if (! sameTupletGroup (a[k], b[k])) return false;
            return true;
        }
    }

    std::vector<TupletGroup> tupletChain (const NoteEvent& n)
    {
        std::vector<TupletGroup> chain;
        if (n.tuplet < 2) return chain;
        chain.push_back ({ n.tuplet, n.tupletSpan, n.tupletFrom });
        chain.insert (chain.end(), n.innerTuplets.begin(), n.innerTuplets.end());
        return chain;
    }

    void setTupletChain (NoteEvent& n, const std::vector<TupletGroup>& chain)
    {
        n.tuplet = chain.empty() ? 0 : chain.front().n;
        n.tupletSpan = chain.empty() ? 0.0 : chain.front().span;
        n.tupletFrom = chain.empty() ? 0.0 : chain.front().from;
        n.innerTuplets.assign (chain.empty() ? chain.end() : chain.begin() + 1, chain.end());
    }

    bool sameTupletGroup (const TupletGroup& a, const TupletGroup& b)
    {
        return a.n == b.n && std::abs (a.span - b.span) < 1.0e-6 && std::abs (a.from - b.from) < 1.0e-6;
    }

    void shiftTuplets (NoteEvent& n, double beats)
    {
        if (n.tuplet < 2) return;
        n.tupletFrom += beats;
        for (auto& t : n.innerTuplets) t.from += beats;
    }

    int tupletNormalOf (const std::vector<TupletGroup>& chain, size_t level, int beatUnit, double* writtenPlace)
    {
        // Written lengths: the real ones times n / m of every group around them (a triplet 8th, 1/3 beat, is written 1/2).
        double factor = 1.0, place = 0.0;
        int m = 1;
        for (size_t k = 0; k <= level && k < chain.size(); ++k)
        {
            const double written = chain[k].span * factor;
            m = tupletNormal (chain[k].n, k == 0 ? written * beatUnit / 4.0 : written / place);
            place = written / m;
            factor *= (double) chain[k].n / m;
        }
        if (writtenPlace != nullptr) *writtenPlace = place;
        return m;
    }

    int tupletDepth (const NoteEvent& n) { return n.tuplet >= 2 ? 1 + (int) n.innerTuplets.size() : 0; }

    double tupletPlaceOf (const NoteEvent& n)
    {
        if (n.tuplet < 2 || n.tupletSpan <= 0.0) return 0.0;
        const auto& g = n.innerTuplets.empty() ? TupletGroup { n.tuplet, n.tupletSpan, n.tupletFrom } : n.innerTuplets.back();
        return g.span / std::max (1, g.n);
    }

    double shortestLengthOf (const NoteEvent& n, int beatUnit)
    {
        const double place = tupletPlaceOf (n);
        if (place <= 0.0) return 0.0625;
        const auto chain = tupletChain (n);
        double written = 0.0;
        tupletNormalOf (chain, chain.size() - 1, beatUnit, &written);
        int fine = 0;   // how often a place may be halved, like Notation's blocks
        while (written / (1 << (fine + 1)) >= 1.0 / 16.0 - 1.0e-9 && fine < 6) ++fine;
        return place / (1 << fine);
    }

    std::vector<int> tupletGroupAt (const Phrase& p, int note, int level)
    {
        std::vector<int> group;
        if (note < 0 || note >= (int) p.notes.size() || level < 0) return group;
        const auto chain = tupletChain (p.notes[(size_t) note]);
        if ((int) chain.size() <= level) return group;
        for (int i = 0; i < (int) p.notes.size(); ++i)
            if (sameUpTo (chain, tupletChain (p.notes[(size_t) i]), (size_t) level)) group.push_back (i);
        std::sort (group.begin(), group.end(), [&p] (int a, int b) { return p.notes[(size_t) a].start < p.notes[(size_t) b].start; });
        return group;
    }

    // -----------------------------------------------------------------------
    std::string phraseToText (const Phrase& p)
    {
        std::ostringstream out;
        out.precision (10);   // 64ths far into a long phrase stay exact (2048.0625)
        out << "L " << p.lengthBeats << ' ' << p.nextGroup << '\n';
        if (p.pickupBeats > 0.0) out << "P " << p.pickupBeats << '\n';   // a pickup bar of that many quarter notes
        // Time signatures, each with its groups at the end when they are not the usual ones ("T 4 7 8 3 2 2").
        auto groupsText = [] (const std::vector<int>& g) { std::string s; for (int x : g) s += ' ' + std::to_string (x); return s; };
        if (p.beatsPerBar != 4 || p.beatUnit != 4 || ! p.beatGroups.empty())
            out << "M " << p.beatsPerBar << ' ' << p.beatUnit << groupsText (p.beatGroups) << '\n';
        for (const auto& m : p.meters)
            out << "T " << m.bar << ' ' << m.beatsPerBar << ' ' << m.beatUnit << groupsText (m.groups) << '\n';
        for (const auto& t : p.tempos)
            out << "B " << t.bar << ' ' << t.bpm << '\n';   // a tempo from that bar on
        for (const auto& k : p.keys)
            out << "K " << k.bar << ' ' << k.fifths << ' ' << (int) k.minor << ' ' << (int) k.automatic << '\n';
        if (p.rhythmBars.on())   // the bars are the rhythm's: the phrase's own, line by line
        {
            out << "R " << p.rhythmBars.source << ' ' << p.rhythmBars.start << ' ' << p.rhythmBars.length << '\n';
            std::istringstream own (p.rhythmBars.own);
            for (std::string line; std::getline (own, line);) out << "O " << line << '\n';
        }
        // Rhythms under the tab ("W place name", then its text line by line) and named sections.
        if (! p.rhythms.empty()) out << "Y " << (int) p.rhythmOn << ' ' << p.openRhythm << '\n';
        for (const auto& r : p.rhythms)
        {
            out << "W " << r.at << ' ' << r.name << '\n';
            std::istringstream text (r.rhythm);
            for (std::string line; std::getline (text, line);) out << "w " << line << '\n';
        }
        for (const auto& s : p.sections) out << "S " << s.at << ' ' << s.name << '\n';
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
                << ' ' << n.vibratoShape << ' ' << n.vibratoPerBeat << ' ' << n.tremolo << ' ' << n.strumDelay
                << ' ' << (int) n.palmMute << ' ' << n.slideEnd << ' ' << n.slideShape;   // added later: older phrases end before them
            for (const auto& b : n.bend)
                out << ' ' << b.shape;
            out << ' ' << n.innerTuplets.size();   // tuplets inside its tuplet (added later)
            for (const auto& t : n.innerTuplets)
                out << ' ' << t.n << ' ' << t.span << ' ' << t.from;
            out << ' ' << n.vibratoWave << ' ' << n.vibratoCycles << ' ' << n.vibratoCurve.size();   // vibrato curve (added later)
            for (const auto& b : n.vibratoCurve)
                out << ' ' << b.position << ' ' << b.semitones << ' ' << b.shape;
            out << ' ' << (int) n.accent << '\n';   // added later
        }
        return out.str();
    }

    namespace
    {
        bool validMeter (int beats, int unit)
        {
            return beats >= 1 && beats <= 32 && (unit == 2 || unit == 4 || unit == 8 || unit == 16);
        }

        // The groups at the end of an M / T line; kept only when they add up to the bar.
        std::vector<int> readGroups (std::istringstream& ls, int beats)
        {
            std::vector<int> g;
            int x = 0, sum = 0;
            while (ls >> x && x >= 1 && x <= 16) { g.push_back (x); sum += x; }
            return sum == beats ? g : std::vector<int> {};
        }
    }

    double curveAt (int shape, double t)
    {
        t = std::clamp (t, 0.0, 1.0);
        switch (shape)
        {
            case 1:  return t;
            case 2:  return t * t;
            case 3:  return 1.0 - (1.0 - t) * (1.0 - t);
            default: return t * t * (3.0 - 2.0 * t);
        }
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
            else if (tag == "P")
            {
                double beats = 0.0;
                if (ls >> beats && beats > 0.0 && beats < 64.0) p.pickupBeats = beats;
            }
            else if (tag == "M")
            {
                int beats = 4, unit = 4;
                if (ls >> beats >> unit && validMeter (beats, unit))
                {
                    p.beatsPerBar = beats;
                    p.beatUnit = unit;
                    p.beatGroups = readGroups (ls, beats);
                }
            }
            else if (tag == "T")
            {
                MeterChange m;
                if (ls >> m.bar >> m.beatsPerBar >> m.beatUnit && m.bar >= 1 && validMeter (m.beatsPerBar, m.beatUnit))
                {
                    m.groups = readGroups (ls, m.beatsPerBar);
                    p.meters.push_back (m);
                }
            }
            else if (tag == "R")
            {
                ls >> p.rhythmBars.source >> p.rhythmBars.start >> p.rhythmBars.length;
            }
            else if (tag == "O" && line.size() > 2)
            {
                p.rhythmBars.own += line.substr (2, line.find_last_not_of ('\r') - 1) + '\n';
            }
            else if (tag == "Y")
            {
                int on = 0;
                ls >> on >> p.openRhythm;
                p.rhythmOn = on != 0;
            }
            else if (tag == "W" || tag == "S")
            {
                double at = 0.0;
                std::string name;
                if (! (ls >> at) || at < 0.0) continue;
                std::getline (ls >> std::ws, name);
                while (! name.empty() && name.back() == '\r') name.pop_back();
                if (tag == "W") p.rhythms.push_back ({ at, name, {} });
                else            p.sections.push_back ({ at, name });
            }
            else if (tag == "w" && line.size() > 2 && ! p.rhythms.empty())
            {
                p.rhythms.back().rhythm += line.substr (2, line.find_last_not_of ('\r') - 1) + '\n';
            }
            else if (tag == "B")
            {
                Phrase::TempoChange t;
                if (ls >> t.bar >> t.bpm && t.bar >= 1 && t.bpm >= 1.0 && t.bpm <= 400.0) p.tempos.push_back (t);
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
                if (n.technique == Technique::PalmMute) { n.technique = Technique::Normal; n.palmMute = true; } // older phrases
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
                if (int pm = 0; ls >> pm) n.palmMute = n.palmMute || pm != 0;
                if (double end = 0.0; ls >> end) n.slideEnd = std::clamp (end, 0.0, 1.0);
                if (int shape = 1; ls >> shape) n.slideShape = std::clamp (shape, 0, 3);
                for (auto& b : n.bend)
                    if (int shape = 0; ls >> shape) b.shape = std::clamp (shape, 0, 3);
                if (size_t inner = 0; ls >> inner)
                    for (size_t k = 0; k < inner && k < 8; ++k)   // read all of them, so the fields after them line up
                        if (TupletGroup t; ls >> t.n >> t.span >> t.from)
                        {
                            if (n.tuplet >= 2 && t.n >= 2 && t.n <= 31 && t.span > 0.0) n.innerTuplets.push_back (t);
                        }
                        else
                            break;
                if (int wave = 0, cycles = 0; ls >> wave >> cycles)
                {
                    n.vibratoWave = std::clamp (wave, 0, 2);
                    n.vibratoCycles = std::clamp (cycles, 0, 64);
                    if (size_t points = 0; ls >> points)
                        for (size_t k = 0; k < points && k < 64; ++k)
                            if (BendPoint b; ls >> b.position >> b.semitones >> b.shape)
                                n.vibratoCurve.push_back ({ std::clamp (b.position, 0.0, 1.0), std::clamp (b.semitones, 0.0, 12.0),
                                                            std::clamp (b.shape, 0, 3) });
                }
                if (int accent = 0; ls >> accent) n.accent = accent != 0;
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
        std::sort (p.meters.begin(), p.meters.end(), [] (const MeterChange& a, const MeterChange& b) { return a.bar < b.bar; });
        std::sort (p.tempos.begin(), p.tempos.end(), [] (const Phrase::TempoChange& a, const Phrase::TempoChange& b) { return a.bar < b.bar; });
        if (p.pickupBeats >= p.meterAt (0).barBeats() - 1.0e-9) p.pickupBeats = 0.0;   // a pickup is shorter than its bar
        return p;
    }

    std::vector<int> MeterChange::beatGroups() const
    {
        if (! groups.empty()) return groups;
        const int n = std::max (1, beatsPerBar);
        if (beatUnit <= 4) return std::vector<int> ((size_t) n, 1);
        if (n % 3 == 0) return std::vector<int> ((size_t) (n / 3), 3);
        if (n < 3) return { n };
        std::vector<int> g ((size_t) (n / 2), 2);
        if (n % 2 == 1) { g.pop_back(); g.push_back (3); }
        return g;
    }

    std::string MeterChange::name() const
    {
        std::string s = std::to_string (beatsPerBar) + "/" + std::to_string (beatUnit);
        if (groups.empty()) return s;
        s += " (";
        for (size_t i = 0; i < groups.size(); ++i) s += (i ? "+" : "") + std::to_string (groups[i]);
        return s + ")";
    }

    MeterChange Phrase::meterAt (int bar) const
    {
        MeterChange m { 0, beatsPerBar, beatUnit, beatGroups };
        for (const auto& c : meters)
        {
            if (c.bar > bar) break;
            m = c;
        }
        return m;
    }

    double Phrase::barBeats (int bar) const
    {
        return bar == 0 && pickupBeats > 0.0 ? pickupBeats : meterAt (bar).barBeats();
    }

    double Phrase::barStart (int bar) const
    {
        double at = 0.0, len = MeterChange { 0, beatsPerBar, beatUnit }.barBeats();
        int from = 0;
        for (const auto& c : meters)
        {
            if (c.bar >= bar) break;
            at += (c.bar - from) * len;
            from = c.bar;
            len = c.barBeats();
        }
        // A pickup: bar 0 is only its end, so every later bar starts that much earlier.
        const double missing = pickupBeats > 0.0 && bar >= 1 ? MeterChange { 0, beatsPerBar, beatUnit }.barBeats() - pickupBeats : 0.0;
        return at + (bar - from) * len - missing;
    }

    int Phrase::barAt (double beat) const
    {
        if (pickupBeats > 0.0)
        {
            if (beat >= -1.0e-9 && beat < pickupBeats - 1.0e-9) return 0;
            beat += MeterChange { 0, beatsPerBar, beatUnit }.barBeats() - pickupBeats;   // as if bar 0 were full
        }
        double at = 0.0, len = MeterChange { 0, beatsPerBar, beatUnit }.barBeats();
        int from = 0;
        for (const auto& c : meters)
        {
            const double end = at + (c.bar - from) * len;
            if (beat < end - 1.0e-9) break;
            at = end;
            from = c.bar;
            len = c.barBeats();
        }
        return from + (int) std::floor ((beat - at) / len + 1.0e-9);
    }

    int Phrase::barCount() const
    {
        return std::max (1, barAt (lengthBeats - 1.0e-6) + 1);
    }

    void Phrase::setMeterFrom (int bar, int n, int d, std::vector<int> groups)
    {
        bar = std::max (0, bar);
        const int total = std::max (barCount(), bar + 1);
        int next = total;   // where the next part starts (or the end)
        for (const auto& c : meters)
            if (c.bar > bar) { next = c.bar; break; }

        // Groups that do not add up to the bar, or are the usual ones anyway, are kept as "the usual".
        int sum = 0;
        for (int g : groups) sum += g;
        if (sum != n || groups == MeterChange { 0, n, d, {} }.beatGroups()) groups.clear();

        const MeterChange now { bar, n, d, groups };
        const double from = barStart (bar), oldEnd = barStart (next), len = now.barBeats();
        // A pickup stays a pickup (shorter than the new bar); the part's first bar is then only that long.
        const double pickup = bar == 0 && pickupBeats > 0.0 ? std::min (pickupBeats, len - 4.0 / d) : 0.0;
        auto partLength = [&] (int bars) { return pickup > 1.0e-9 ? pickup + (bars - 1) * len : bars * len; };
        // The notes of this part keep their place in time; it gets more bars when they no longer fit.
        int count = next - bar;
        for (const auto& x : notes)
            if (x.start >= from - 1.0e-9 && x.start < oldEnd - 1.0e-9)
            {
                const double in = x.start - from;
                const int need = pickup > 1.0e-9 ? (in < pickup - 1.0e-9 ? 1 : (int) std::floor ((in - pickup) / len + 1.0e-9) + 2)
                                                 : (int) std::floor (in / len + 1.0e-9) + 1;
                count = std::max (count, need);
            }
        const int moreBars = count - (next - bar);
        const double shift = from + partLength (count) - oldEnd;
        if (bar == 0) pickupBeats = pickup > 1.0e-9 ? pickup : 0.0;

        // The parts after it move along, so they keep their bars.
        for (auto& x : notes)
            if (x.start >= oldEnd - 1.0e-9)
            {
                x.start += shift;
                shiftTuplets (x, shift);
            }
        for (auto& r : rhythms)  if (r.at >= oldEnd - 1.0e-9) r.at += shift;
        for (auto& s : sections) if (s.at >= oldEnd - 1.0e-9) s.at += shift;
        for (auto& c : meters) if (c.bar >= next) c.bar += moreBars;
        for (auto& k : keys)   if (k.bar >= next) k.bar += moreBars;
        for (auto& t : tempos) if (t.bar >= next) t.bar += moreBars;

        if (bar == 0) { beatsPerBar = n; beatUnit = d; beatGroups = groups; }
        else
        {
            meters.erase (std::remove_if (meters.begin(), meters.end(), [bar] (const MeterChange& c) { return c.bar == bar; }), meters.end());
            meters.push_back (now);
            std::sort (meters.begin(), meters.end(), [] (const MeterChange& a, const MeterChange& b) { return a.bar < b.bar; });
        }
        // A change to the time signature already in force is no change.
        std::vector<MeterChange> kept;
        MeterChange before { 0, beatsPerBar, beatUnit, beatGroups };
        for (const auto& c : meters)
        {
            if (c.bar >= 1 && ! c.sameAs (before)) kept.push_back (c);
            if (c.bar >= 1) before = c;
        }
        meters = kept;
        lengthBeats = next >= total ? barStart (total + moreBars) : lengthBeats + shift;
    }

    double Phrase::bpmAt (int bar, double firstBpm) const
    {
        double bpm = firstBpm;
        for (const auto& t : tempos)
        {
            if (t.bar > bar) break;
            bpm = t.bpm;
        }
        return bpm;
    }

    void Phrase::setTempoFrom (int bar, double bpm, double firstBpm)
    {
        if (bar == 0) firstBpm = bpm;
        else
        {
            tempos.erase (std::remove_if (tempos.begin(), tempos.end(), [bar] (const TempoChange& t) { return t.bar == bar; }), tempos.end());
            tempos.push_back ({ bar, bpm });
            std::sort (tempos.begin(), tempos.end(), [] (const TempoChange& a, const TempoChange& b) { return a.bar < b.bar; });
        }
        std::vector<TempoChange> kept;
        double before = firstBpm;
        for (const auto& t : tempos)
        {
            if (t.bar >= 1 && std::abs (t.bpm - before) > 1.0e-6) kept.push_back (t);
            if (t.bar >= 1) before = t.bpm;
        }
        tempos = kept;
    }

    bool Phrase::setPickup (double beats)
    {
        const double full = MeterChange { 0, beatsPerBar, beatUnit }.barBeats();
        beats = beats >= full - 1.0e-9 ? 0.0 : std::max (0.0, beats);
        // Every note moves by how much bar 0 changes, so the music keeps its place from bar 1 on (a pickup is the
        // END of a bar: its notes stay just before bar 1).
        const double shift = (beats > 0.0 ? beats : full) - barBeats (0);
        for (const auto& x : notes)
            if (x.start + shift < -1.0e-9) return false;
        for (auto& x : notes)
        {
            x.start += shift;
            shiftTuplets (x, shift);
        }
        // Rhythms and sections go along (one at the very start stays there).
        for (auto& r : rhythms)  if (r.at > 1.0e-9) r.at = std::max (0.0, r.at + shift);
        for (auto& s : sections) if (s.at > 1.0e-9) s.at = std::max (0.0, s.at + shift);
        lengthBeats = std::max (beats > 0.0 ? beats : full, lengthBeats + shift);
        pickupBeats = beats;
        return true;
    }

    KeyChange Phrase::keyAt (int bar) const
    {
        KeyChange k;
        for (const auto& c : keys)
            if (c.bar <= bar) k = c;
        return k;
    }
}
