#include "Midi/TabExport.h"
#include "Midi/ChordTimeline.h"
#include "Midi/Notation.h"
#include "Midi/PdfWriter.h"
#include "Theory/Note.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <sstream>
#include <vector>

namespace gl
{
    std::string noteTabText (const NoteEvent& n, bool targetFollows)
    {
        std::string s;
        switch (n.technique)
        {
            case Technique::HammerOn:      s += "h"; break;
            case Technique::PullOff:       s += "p"; break;
            case Technique::Tap:           s += "t"; break;
            case Technique::PinchHarmonic: s += "PH"; break;
            default: break;
        }

        if (n.technique == Technique::DeadNote)             s += "x";
        else if (n.technique == Technique::NaturalHarmonic) s += "<" + std::to_string (n.fret) + ">";
        else                                                s += std::to_string (n.fret);

        if (! n.bend.empty())
        {
            // To the nearest half step, like tab. Recorded bends are never exact, so "pre-bend" and "release" need a
            // clear change (the stored curve keeps the exact values).
            double peak = 0;
            for (auto& b : n.bend) peak = std::max (peak, b.semitones);
            const double shown = std::max (0.5, std::round (peak * 2.0) / 2.0);
            const bool release = n.bend.back().semitones < peak - 0.5;
            auto amountText = [] (double v)
            {
                char amount[16];
                std::snprintf (amount, sizeof amount, v == std::floor (v) ? "%.0f" : "%.1f", v);
                return std::string (amount);
            };
            // A chain of moves (picked once): every turn of the curve, "b2r1b1.5" = up to 2, back to 1, up to 1.5.
            auto halfSteps = [] (double v) { return std::round (v * 2.0) / 2.0; };
            const double first = n.bend.front().semitones;
            std::vector<double> turns;
            double extreme = first;
            int dir = 0;
            for (const auto& b : n.bend)
            {
                const double v = b.semitones;
                if (dir == 0) { if (std::abs (v - first) > 0.4) { dir = v > first ? 1 : -1; extreme = v; } }
                else if ((v - extreme) * dir > 0.0) extreme = v;
                else if ((extreme - v) * dir > 0.4) { turns.push_back (extreme); dir = -dir; extreme = v; }
            }
            if (dir != 0) turns.push_back (extreme);
            if (turns.size() >= 2)
            {
                double before = halfSteps (first);
                if (before > 0.3) s += "pb" + amountText (before);
                for (double t : turns)
                {
                    const double v = halfSteps (t);
                    if (std::abs (v - before) < 0.25) continue;
                    s += v > before ? "b" + amountText (v) : "r" + (v <= 0.0 ? std::string() : amountText (v));
                    before = v;
                }
            }
            else
                s += (first > 0.3 ? "pb" : "b") + amountText (shown) + (release ? "r" : "");
        }

        switch (n.slide)
        {
            case SlideType::SlideTo:      s += (n.slideToFret >= n.fret ? "/" : "\\") + (targetFollows ? std::string() : std::to_string (n.slideToFret)); break;
            case SlideType::SlideInBelow: s = "/" + s; break;
            case SlideType::SlideInAbove: s = "\\" + s; break;
            case SlideType::SlideOutDown: s += "\\"; break;
            case SlideType::SlideOutUp:   s += "/"; break;
            case SlideType::None: break;
        }

        if (n.vibrato) s += "~";
        return s;
    }

    namespace
    {
        // Sections of notes with a mark (palm mute, let ring, tremolo picking): see markSections.
        template <typename Marked>
        std::vector<MarkSection> sectionsWhere (const Phrase& p, Marked marked);
    }

    std::vector<MarkSection> markSections (const Phrase& p, bool palmMute)
    {
        return sectionsWhere (p, [palmMute] (const NoteEvent& n) { return palmMute ? n.palmMute : n.letRing; });
    }

    namespace
    {
    template <typename Marked>
    std::vector<MarkSection> sectionsWhere (const Phrase& p, Marked marked)
    {
        std::vector<const NoteEvent*> notes;
        for (const auto& n : p.notes) notes.push_back (&n);
        std::stable_sort (notes.begin(), notes.end(), [] (auto* a, auto* b) { return a->start < b->start; });

        std::vector<MarkSection> out;
        bool open = false;
        double lastStart = 0.0;
        for (const auto* n : notes)
        {
            if (! marked (*n))
            {
                if (open && n->start > lastStart + 1e-6) open = false;   // an unmarked note in between
                continue;
            }
            if (open && n->start - out.back().end > 1.0 + 1e-6) open = false;
            if (! open) out.push_back ({ n->start, n->start + n->length });
            open = true;
            out.back().end = std::max (out.back().end, n->start + n->length);
            lastStart = n->start;
        }
        return out;
    }
    }

    namespace
    {
        const char* kLegend = "h = hammer-on, p = pull-off, t = tap, PM --- = palm mute, let ring --- = let ring, "
                              "TP --- = tremolo picking, x = dead note, "
                              "<12> = natural harmonic, PH = pinch harmonic, b2 = bend 2 half steps, pb = pre-bend, r = release, "
                              "/ \\ = slides, ~ = vibrato, |-3-| = tuplet (3 notes in the time of 2 ...), "
                              "D / U = down / up pick stroke (a chord: strummed that way), > = accent (louder)";

        // A bar's number, with its time signature where one starts ("5 (7/8)"; bar 1 only when it is not 4/4).
        std::string barLabel (const Phrase& p, int b)
        {
            const auto m = p.meterAt (b), before = p.meterAt (b - 1);
            const bool show = b == 0 ? ! m.sameAs (MeterChange {}) : ! m.sameAs (before);
            const std::string number = b == 0 && p.pickupBeats > 0.0 ? "pickup" : std::to_string (p.barNumber (b));
            return number + (show ? " (" + m.name() + ")" : "");
        }

        // The section (index in secs) a beat is in, or -1.
        int sectionAt (const std::vector<MarkSection>& secs, double beat)
        {
            for (size_t i = 0; i < secs.size(); ++i)
                if (beat >= secs[i].start - 1e-6 && beat < secs[i].end - 1e-6) return (int) i;
            return -1;
        }

        // Where a note is written: notes of one strummed chord share the chord's first start (a column in tab).
        double writtenStart (const Phrase& p, const NoteEvent& n)
        {
            double start = n.start;
            if (n.group >= 0)
                for (const auto& m : p.notes)
                    if (m.group == n.group) start = std::min (start, m.start);
            return start;
        }

        // Slots per beat (see below).
        int slotsPerBeat (const Phrase& p)
        {
            // 16ths, or 32nds / 64ths when notes sit exactly there (written with those Steps), times 3 for triplets.
            // Played timing that fits nothing exactly is rounded to 16ths.
            int straight = 4;
            bool triplets = false;
            auto off = [] (double b, int perBeat) { return std::abs (b * perBeat - std::round (b * perBeat)) / perBeat; };
            for (const auto& n : p.notes)
            {
                if (n.tuplet >= 2) continue;   // written tuplets get columns of their own
                const double b = writtenStart (p, n);
                if (off (b, 4) < 1.0e-3) continue;
                if (off (b, 8) < 1.0e-3)       straight = std::max (straight, 8);
                else if (off (b, 16) < 1.0e-3) straight = 16;
                else if (off (b, 3) < 0.01 && off (b, 4) > 0.04) triplets = true;
            }
            return triplets ? std::lcm (straight, 12) : straight;
        }

        std::vector<std::string> stringNames (const Instrument& inst, bool flats)
        {
            std::vector<std::string> names;
            const int count = inst.numStrings();
            for (int s = 0; s < count; ++s)
                names.push_back (pitchClassName (pitchClassOf (inst.tuning()[(size_t) s]), flats));
            // Usual tab habit: the high E is written as a small "e".
            if (count > 1 && names.front() == names.back())
                for (auto& c : names.front()) c = (char) std::tolower ((unsigned char) c);
            return names;
        }

        std::string tuningText (const Instrument& inst, bool flats)
        {
            std::string t;
            for (int s = inst.numStrings() - 1; s >= 0; --s)
                t += (t.empty() ? "" : " ") + midiNoteName (inst.tuning()[(size_t) s], flats);
            return t;
        }

        // [bar][column][string] -> text. Each bar has its own columns: the grid (16ths, 32nds, 64ths or triplets), plus
        // the exact places of tuplets written with the Tuplet box (7 in 2 beats ...).
        struct Grid
        {
            int perBeat = 4, gridPerBar = 16, bars = 1, strings = 6;   // gridPerBar: of the longest bar
            std::vector<std::vector<double>> times;   // [bar][column] beats from the bar start
            std::vector<std::vector<std::vector<std::string>>> cells;
            std::vector<std::vector<int>> picks;      // [bar][column] pick stroke there: 0 none, 1 down, 2 up
            std::vector<std::vector<bool>> accents;   // [bar][column] an accented note there
            struct Slide { int bar, column, string; bool up; };
            std::vector<Slide> slides;                // slides to the next note on the string (the cell ends in / or \)
            int columns (int bar) const { return (int) times[(size_t) bar].size(); }
        };

        // Every written tuplet group once, each level of tuplets inside tuplets: a bracket with its number over the tab.
        struct TupletMark { int n = 0, level = 0; double from = 0.0, end = 0.0; };
        std::vector<TupletMark> tupletMarks (const Phrase& p)
        {
            std::vector<TupletMark> out;
            for (const auto& n : p.notes)
            {
                const auto chain = tupletChain (n);
                for (size_t level = 0; level < chain.size(); ++level)
                {
                    const TupletMark t { chain[level].n, (int) level, chain[level].from, chain[level].from + chain[level].span };
                    if (std::none_of (out.begin(), out.end(), [&t] (const TupletMark& o)
                            { return o.level == t.level && o.n == t.n && std::abs (o.from - t.from) < 1e-6 && std::abs (o.end - t.end) < 1e-6; }))
                        out.push_back (t);
                }
            }
            return out;
        }

        Grid buildGrid (const Phrase& p, const Instrument& inst)
        {
            Grid g;
            g.perBeat = slotsPerBeat (p);
            g.strings = inst.numStrings();
            g.bars = std::max (1, p.barAt (std::max (p.lengthBeats, p.endBeat()) - 1.0e-6) + 1);
            g.times.assign ((size_t) g.bars, {});
            g.gridPerBar = 0;
            for (int b = 0; b < g.bars; ++b)   // each bar by its own time signature
            {
                const int slots = (int) std::lround (g.perBeat * p.barBeats (b));
                g.gridPerBar = std::max (g.gridPerBar, slots);
                for (int k = 0; k < slots; ++k) g.times[(size_t) b].push_back ((double) k / g.perBeat);
            }

            // Where a note goes: a bar and a time in it (written tuplets exactly, everything else on the grid).
            auto placeOf = [&] (const NoteEvent& n)
            {
                const double s = writtenStart (p, n);
                int bar = p.barAt (s);
                double rel = s - p.barStart (bar);
                if (n.tuplet < 2) rel = std::round (rel * g.perBeat) / g.perBeat;
                if (rel >= p.barBeats (bar) - 1e-9) { ++bar; rel = 0.0; }
                return std::pair { bar, rel };
            };
            for (const auto& n : p.notes)
                if (n.tuplet >= 2)
                    if (const auto [bar, rel] = placeOf (n); bar >= 0 && bar < g.bars) g.times[(size_t) bar].push_back (rel);
            for (auto& t : g.times)
            {
                std::sort (t.begin(), t.end());
                t.erase (std::unique (t.begin(), t.end(), [] (double a, double b) { return std::abs (a - b) < 1e-6; }), t.end());
            }

            g.cells.resize ((size_t) g.bars);
            g.picks.resize ((size_t) g.bars);
            g.accents.resize ((size_t) g.bars);
            for (int b = 0; b < g.bars; ++b)
            {
                g.cells[(size_t) b].assign ((size_t) g.columns (b), std::vector<std::string> ((size_t) g.strings));
                g.picks[(size_t) b].assign ((size_t) g.columns (b), 0);
                g.accents[(size_t) b].assign ((size_t) g.columns (b), false);
            }
            for (const auto& n : p.notes)
            {
                if (n.string < 0 || n.string >= g.strings) continue;
                const auto [bar, rel] = placeOf (n);
                if (bar < 0 || bar >= g.bars) continue;
                const auto& t = g.times[(size_t) bar];
                const auto it = std::lower_bound (t.begin(), t.end(), rel - 1e-6);
                if (it == t.end() || std::abs (*it - rel) > 1e-6) continue;
                auto& cell = g.cells[(size_t) bar][(size_t) (it - t.begin())][(size_t) n.string];
                if (cell.empty())
                {
                    const bool slides = slideTargetFollows (p, n);
                    cell = noteTabText (n, slides);
                    if (slides) g.slides.push_back ({ bar, (int) (it - t.begin()), n.string, n.slideToFret > n.fret });
                }
                if (auto& pick = g.picks[(size_t) bar][(size_t) (it - t.begin())]; pick == 0) pick = n.pick;
                if (n.accent) g.accents[(size_t) bar][(size_t) (it - t.begin())] = true;
            }
            return g;
        }

        std::string number (double v, int decimals = 2)
        {
            char buf[32];
            std::snprintf (buf, sizeof buf, "%.*f", decimals, v);
            return buf;
        }
    }

    // =======================================================================
    // Text tab
    // =======================================================================
    std::string phraseToTextTab (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info)
    {
        auto g = buildGrid (phrase, inst);
        // A slide reads "5/7": the 7 stands right behind the 5, not at its own time. In the next bar: "/7" there.
        // From the last slide to the first, so a chain becomes "5/7\5".
        std::sort (g.slides.begin(), g.slides.end(), [] (const auto& a, const auto& b) { return std::pair (a.bar, a.column) > std::pair (b.bar, b.column); });
        for (const auto& sl : g.slides)
        {
            auto& from = g.cells[(size_t) sl.bar][(size_t) sl.column][(size_t) sl.string];
            const auto slash = from.find_last_of ("/\\");
            const std::string mark (1, from[slash]);
            bool found = false;
            for (int b = sl.bar; b < g.bars && ! found; ++b)
                for (int k = b == sl.bar ? sl.column + 1 : 0; k < g.columns (b) && ! found; ++k)
                    if (auto& to = g.cells[(size_t) b][(size_t) k][(size_t) sl.string]; ! to.empty())
                    {
                        found = true;
                        from.erase (slash, 1);
                        if (b == sl.bar) { from += mark + to; to.clear(); }
                        else to = mark + to;
                    }
        }
        const auto names = stringNames (inst, info.flats);
        const auto pmSections = markSections (phrase, true), ringSections = markSections (phrase, false);
        const auto tremoloSections = sectionsWhere (phrase, [] (const NoteEvent& n) { return n.tremolo > 0; });
        const auto tuplets = tupletMarks (phrase);
        int tupletLevels = 0;
        for (const auto& t : tuplets) tupletLevels = std::max (tupletLevels, t.level + 1);
        size_t nameW = 1;
        for (auto& n : names) nameW = std::max (nameW, n.size());

        const auto chords = info.chordNames ? chordTimeline (phrase, inst, info.flats) : std::vector<ChordSpan> {};
        std::ostringstream out;
        out << info.title << "\n"
            << "Tempo: " << (int) std::lround (info.bpm) << " BPM    Tuning (low to high): " << tuningText (inst, info.flats) << "\n\n";

        const int perLine = std::max (1, info.barsPerLine);
        for (int first = 0; first < g.bars; first += perLine)
        {
            const int last = std::min (g.bars, first + perLine);

            // Column widths: the widest text in each slot plus one dash; empty steps are one dash.
            std::vector<std::vector<size_t>> widths;
            for (int b = first; b < last; ++b)
            {
                std::vector<size_t> w ((size_t) g.columns (b), 1);
                for (int k = 0; k < g.columns (b); ++k)
                    for (int s = 0; s < g.strings; ++s)
                        w[(size_t) k] = std::max (w[(size_t) k], g.cells[(size_t) b][(size_t) k][(size_t) s].size() + 1);
                widths.push_back (w);
            }

            // Bar numbers above the bars
            std::string numbers (nameW + 1, ' ');
            for (int b = first; b < last; ++b)
            {
                size_t barLen = 0;
                for (auto w : widths[(size_t) (b - first)]) barLen += w;
                std::string label = barLabel (phrase, b);
                label.resize (barLen + 1, ' ');
                numbers += label;
            }
            out << numbers << "\n";

            // Chord names, each above the step where its chord starts
            std::string chordLine (numbers.size() + 8, ' ');
            bool anyChord = false;
            size_t pos = nameW + 1;
            for (int b = first; b < last; ++b)
            {
                for (int k = 0; k < g.columns (b); ++k)
                {
                    const double beat = phrase.barStart (b) + g.times[(size_t) b][(size_t) k];
                    for (const auto& c : chords)
                        if (std::abs (c.start - beat) < 1e-6)
                        {
                            if (chordLine.size() < pos + c.name.size()) chordLine.resize (pos + c.name.size(), ' ');
                            chordLine.replace (pos, c.name.size(), c.name);
                            anyChord = true;
                        }
                    pos += widths[(size_t) (b - first)][(size_t) k];
                }
                pos += 1;
            }
            if (anyChord)
            {
                chordLine.erase (chordLine.find_last_not_of (' ') + 1);
                out << chordLine << "\n";
            }

            // Let ring, palm mute and tremolo picking: "let ring-----" / "PM------" / "TP------" over their sections, like a
            // tab book.
            for (const int kind : { 0, 1, 2 })
            {
                const auto& secs = kind == 0 ? ringSections : kind == 1 ? pmSections : tremoloSections;
                const std::string label = kind == 0 ? "let ring" : kind == 1 ? "PM" : "TP";
                std::string markLine (nameW + 1, ' ');
                std::vector<size_t> labels;
                int shown = -1;
                for (int b = first; b < last; ++b)
                {
                    for (int k = 0; k < g.columns (b); ++k)
                    {
                        const int s = sectionAt (secs, phrase.barStart (b) + g.times[(size_t) b][(size_t) k]);
                        if (s >= 0 && s != shown) labels.push_back (markLine.size());
                        if (s >= 0) shown = s;
                        markLine.append (widths[(size_t) (b - first)][(size_t) k], s >= 0 ? '-' : ' ');
                    }
                    const int across = sectionAt (secs, phrase.barStart (b + 1));   // one section on both sides
                    markLine += across >= 0 && across == sectionAt (secs, phrase.barStart (b + 1) - 1e-3) ? '-' : ' ';
                }
                if (labels.empty()) continue;
                for (auto at : labels)
                {
                    if (markLine.size() < at + label.size()) markLine.resize (at + label.size(), ' ');
                    markLine.replace (at, label.size(), label);
                }
                markLine.erase (markLine.find_last_not_of (' ') + 1);
                out << markLine << "\n";
            }

            // Where each column starts on these lines (after the string names), so marks can sit over their notes.
            std::vector<std::vector<size_t>> colPos;
            size_t lineEnd = nameW + 1;
            for (int b = first; b < last; ++b)
            {
                colPos.emplace_back();
                for (auto w : widths[(size_t) (b - first)]) { colPos.back().push_back (lineEnd); lineEnd += w; }
                lineEnd += 1;   // the bar line
            }

            // Tuplets: "|--3--|" over their notes, one line per level (the outer group on top, groups inside below it).
            for (int level = 0; level < tupletLevels; ++level)
            {
                std::string tupletLine (lineEnd + 8, ' ');
                bool any = false;
                for (const auto& t : tuplets)
                {
                    if (t.level != level) continue;
                    size_t a = std::string::npos, z = 0;
                    for (int b = first; b < last; ++b)
                        for (int k = 0; k < g.columns (b); ++k)
                            if (const double beat = phrase.barStart (b) + g.times[(size_t) b][(size_t) k];
                                beat >= t.from - 1e-6 && beat < t.end - 1e-6)
                            {
                                a = std::min (a, colPos[(size_t) (b - first)][(size_t) k]);
                                z = std::max (z, colPos[(size_t) (b - first)][(size_t) k] + widths[(size_t) (b - first)][(size_t) k] - 1);
                            }
                    if (a == std::string::npos) continue;
                    any = true;
                    const std::string num = std::to_string (t.n);
                    z = std::max (z, a + num.size() + 1);
                    if (z >= tupletLine.size()) tupletLine.resize (z + 1, ' ');
                    for (size_t i = a; i <= z; ++i) tupletLine[i] = '-';
                    tupletLine[a] = '|';
                    tupletLine[z] = '|';
                    tupletLine.replace (a + (z - a + 1 - num.size()) / 2, num.size(), num);
                }
                if (! any) continue;
                tupletLine.erase (tupletLine.find_last_not_of (' ') + 1);
                out << tupletLine << "\n";
            }

            // Pick strokes: D (down) or U (up) over their notes.
            {
                std::string pickLine (lineEnd, ' ');
                bool any = false;
                for (int b = first; b < last; ++b)
                    for (int k = 0; k < g.columns (b); ++k)
                        if (const int pick = g.picks[(size_t) b][(size_t) k]; pick != 0)
                        {
                            pickLine[colPos[(size_t) (b - first)][(size_t) k]] = pick == 1 ? 'D' : 'U';
                            any = true;
                        }
                if (any)
                {
                    pickLine.erase (pickLine.find_last_not_of (' ') + 1);
                    out << pickLine << "\n";
                }
            }

            // Accents: > over their notes.
            {
                std::string accentLine (lineEnd, ' ');
                bool any = false;
                for (int b = first; b < last; ++b)
                    for (int k = 0; k < g.columns (b); ++k)
                        if (g.accents[(size_t) b][(size_t) k])
                        {
                            accentLine[colPos[(size_t) (b - first)][(size_t) k]] = '>';
                            any = true;
                        }
                if (any)
                {
                    accentLine.erase (accentLine.find_last_not_of (' ') + 1);
                    out << accentLine << "\n";
                }
            }

            for (int s = 0; s < g.strings; ++s)
            {
                std::string line = names[(size_t) s];
                line.resize (nameW, ' ');
                line += "|";
                for (int b = first; b < last; ++b)
                {
                    for (int k = 0; k < g.columns (b); ++k)
                    {
                        auto cell = g.cells[(size_t) b][(size_t) k][(size_t) s];
                        cell.resize (widths[(size_t) (b - first)][(size_t) k], '-');
                        line += cell;
                    }
                    line += "|";
                }
                out << line << "\n";
            }
            out << "\n";
        }
        out << kLegend << "\n";
        return out.str();
    }

    // =======================================================================
    // PDF
    // =======================================================================
    std::string phraseToPdf (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info)
    {
        const auto g = buildGrid (phrase, inst);
        const auto names = stringNames (inst, info.flats);
        PdfWriter pdf;

        const double left = 50.0, right = PdfWriter::W - 40.0, bottom = 60.0;
        const double lineGap = 8.0;                         // between tab lines
        const double tabX = left + 16.0;
        const double avail = right - tabX;
        const double systemH = 36.0 + (g.strings - 1) * lineGap + 22.0;
        const auto chords = info.chordNames ? chordTimeline (phrase, inst, info.flats) : std::vector<ChordSpan> {};
        const double fontSize = 7.5;
        const double minSlot = g.gridPerBar > 32 ? 1.8 : g.gridPerBar > 16 ? 3.6 : 5.5;   // an empty step (64ths: narrow)

        auto cellText = [&] (int b, int k, int s) { return g.cells[(size_t) b][(size_t) k][(size_t) s]; };
        // Palm mute and let ring are written above the staff ("P.M. - - -", "let ring - - -"), not in the notes; so are
        // tremolo picking ("T.P. - - -"), tuplet brackets with their numbers and pick strokes (rows of their own).
        const auto pmSections = markSections (phrase, true), ringSections = markSections (phrase, false);
        const auto tremoloSections = sectionsWhere (phrase, [] (const NoteEvent& n) { return n.tremolo > 0; });
        const auto tuplets = tupletMarks (phrase);
        constexpr double rowGap = 9.0;   // one extra row above the staff

        // Every step of a bar is as wide as its widest note (busy bars get more room), like a printed tab book.
        std::vector<std::vector<double>> colW ((size_t) g.bars);
        std::vector<double> barNatural ((size_t) g.bars, 0.0);
        for (int b = 0; b < g.bars; ++b)
        {
            colW[(size_t) b].assign ((size_t) g.columns (b), minSlot);
            for (int k = 0; k < g.columns (b); ++k)
                for (int s = 0; s < g.strings; ++s)
                {
                    const auto t = cellText (b, k, s);
                    if (! t.empty())
                        colW[(size_t) b][(size_t) k] = std::max (colW[(size_t) b][(size_t) k], PdfWriter::textWidth (t, fontSize) + 3.0);
                }
            barNatural[(size_t) b] = 6.0;
            for (double w : colW[(size_t) b]) barNatural[(size_t) b] += w;
        }

        int pageNo = 0;
        double y = 0.0;
        auto startPage = [&]
        {
            pdf.newPage();
            ++pageNo;
            y = PdfWriter::H - 56.0;
            if (pageNo == 1)
            {
                pdf.text (left, y, 18.0, true, info.title);
                y -= 18.0;
                pdf.text (left, y, 9.5, false, "Tempo: " + std::to_string ((int) std::lround (info.bpm)) + " BPM     Tuning (low to high): "
                                               + tuningText (inst, info.flats) + "     Made with Guitar Lab");
                y -= 16.0;
            }
            const auto label = "Page " + std::to_string (pageNo);
            pdf.text (PdfWriter::W / 2 - PdfWriter::textWidth (label, 8.0) / 2, 30.0, 8.0, false, label);
        };
        startPage();

        for (int first = 0; first < g.bars;)
        {
            // As many bars as fit (at most barsPerLine), then stretch them to fill the line.
            int last = first;
            double natural = 0.0;
            while (last < g.bars && last - first < std::max (1, info.barsPerLine)
                   && (last == first || natural + barNatural[(size_t) last] <= avail))
                natural += barNatural[(size_t) last++];
            const bool finalLine = last == g.bars;
            const double scale = std::max (finalLine ? std::min (1.6, avail / natural) : avail / natural, 0.2);

            // The rows these bars need above the staff: accents (nearest), pick strokes, tuplet levels (inner below outer), tremolo.
            const double from = phrase.barStart (first), to = phrase.barStart (last);
            int levels = 0;
            for (const auto& t : tuplets)
                if (t.from < to - 1e-6 && t.end > from + 1e-6) levels = std::max (levels, t.level + 1);
            bool picks = false, accents = false;
            for (int b = first; b < last; ++b)
            {
                for (int pick : g.picks[(size_t) b]) picks = picks || pick != 0;
                for (bool accent : g.accents[(size_t) b]) accents = accents || accent;
            }
            const bool tremolo = std::any_of (tremoloSections.begin(), tremoloSections.end(),
                                              [&] (const MarkSection& m) { return m.start < to - 1e-6 && m.end > from + 1e-6; });
            const int accentRows = accents ? 1 : 0, markRows = accentRows + (picks ? 1 : 0), rows = markRows + levels + (tremolo ? 1 : 0);
            const double extra = rows * rowGap;
            auto rowY = [&] (int r, double staffTop) { return staffTop + 13.0 + r * rowGap; };

            if (y - systemH - extra < bottom) startPage();
            const double top = y - 36.0 - extra;             // highest string's line
            const double bottomLine = top - (g.strings - 1) * lineGap;
            const double end = tabX + natural * scale;

            for (int s = 0; s < g.strings; ++s)
            {
                const double ly = top - s * lineGap;
                pdf.line (tabX, ly, end, ly, 0.5, 0.45);
                pdf.text (left, ly - 2.5, 7.0, true, names[(size_t) s]);
            }
            pdf.line (tabX, top, tabX, bottomLine, 0.8);

            struct Mark { int section; double x0, x1; };
            std::vector<Mark> palmMutes, rings, tremolos;
            std::vector<std::vector<double>> xs;   // [bar - first][column]: where each column is drawn
            std::vector<double> barRight;
            auto extend = [] (std::vector<Mark>& marks, int section, double x0, double x1)
            {
                if (section < 0) return;
                if (! marks.empty() && marks.back().section == section) marks.back().x1 = x1;
                else marks.push_back ({ section, x0, x1 });
            };

            double bx = tabX;
            for (int b = first; b < last; ++b)
            {
                const double bw = barNatural[(size_t) b] * scale;
                pdf.line (bx + bw, top, bx + bw, bottomLine, b == g.bars - 1 ? 2.0 : 0.8);
                pdf.text (bx + 2.0, top + 4.0, 6.5, false, barLabel (phrase, b));

                double x = bx + 3.0 * scale;
                xs.emplace_back();
                barRight.push_back (bx + bw);
                for (int k = 0; k < g.columns (b); ++k)
                {
                    xs.back().push_back (x);
                    const double beat = phrase.barStart (b) + g.times[(size_t) b][(size_t) k];
                    for (const auto& c : chords)
                        if (std::abs (c.start - beat) < 1e-6)
                            pdf.text (x, top + 22.0 + extra, 9.0, true, c.name);   // chord name, above everything else

                    double widest = 0.0;
                    for (int s = 0; s < g.strings; ++s)
                    {
                        auto t = cellText (b, k, s);
                        if (t.empty()) continue;
                        // A slide to the next note is a line between the two numbers (below), not a / behind the first one.
                        for (const auto& sl : g.slides)
                            if (sl.bar == b && sl.column == k && sl.string == s) t.erase (t.find_last_of ("/\\"), 1);
                        const double ly = top - s * lineGap;
                        const double w = PdfWriter::textWidth (t, fontSize) + 1.5;
                        pdf.whiteBox (x - 0.75, ly - fontSize * 0.45, w, fontSize * 0.9);
                        pdf.text (x, ly - fontSize * 0.35, fontSize, true, t);
                        widest = std::max (widest, w);
                    }
                    const double cw = colW[(size_t) b][(size_t) k] * scale;
                    extend (palmMutes, sectionAt (pmSections, beat), x, x + std::max (widest, cw * 0.8));
                    extend (rings, sectionAt (ringSections, beat), x, x + std::max (widest, cw * 0.8));
                    extend (tremolos, sectionAt (tremoloSections, beat), x, x + std::max (widest, cw * 0.8));
                    x += cw;
                }
                bx += bw;
            }

            // Slides: a line from the number to the next one on the string (to the end of the line when that is on the next line).
            for (const auto& sl : g.slides)
            {
                if (sl.bar < first || sl.bar >= last) continue;
                const double ly = top - sl.string * lineGap, rise = sl.up ? 2.2 : -2.2;
                const double x0 = xs[(size_t) (sl.bar - first)][(size_t) sl.column]
                                + PdfWriter::textWidth (cellText (sl.bar, sl.column, sl.string), fontSize) - 0.56 * fontSize + 1.0;   // without the slash
                double x1 = end - 2.0;
                bool found = false;
                for (int b = sl.bar; b < last && ! found; ++b)
                    for (int k = b == sl.bar ? sl.column + 1 : 0; k < g.columns (b) && ! found; ++k)
                        if (! cellText (b, k, sl.string).empty()) { x1 = xs[(size_t) (b - first)][(size_t) k] - 1.2; found = true; }
                pdf.line (x0, ly - rise, x1, ly + rise, 0.7);
            }

            // Accents over their notes: >
            if (accents)
                for (int b = first; b < last; ++b)
                    for (int k = 0; k < g.columns (b); ++k)
                        if (g.accents[(size_t) b][(size_t) k])
                        {
                            const double px = xs[(size_t) (b - first)][(size_t) k] + 0.5, py = rowY (0, top);
                            pdf.line (px, py + 4.0, px + 5.0, py + 2.0, 0.8);
                            pdf.line (px + 5.0, py + 2.0, px, py, 0.8);
                        }

            // Pick strokes over their notes: an open box (down) or a V (up), as in the sheet music.
            if (picks)
                for (int b = first; b < last; ++b)
                    for (int k = 0; k < g.columns (b); ++k)
                        if (const int pick = g.picks[(size_t) b][(size_t) k]; pick != 0)
                        {
                            const double px = xs[(size_t) (b - first)][(size_t) k] + 0.5, py = rowY (accentRows, top), s = 4.5;
                            if (pick == 1)
                            {
                                pdf.line (px, py, px, py + s, 0.7);
                                pdf.line (px, py + s, px + s, py + s, 1.2);
                                pdf.line (px + s, py + s, px + s, py, 0.7);
                            }
                            else
                            {
                                pdf.line (px, py + s, px + s / 2, py, 0.7);
                                pdf.line (px + s / 2, py, px + s, py + s, 0.7);
                            }
                        }

            // Tuplets: a bracket with its number over its notes, one row per level (groups inside under the outer one).
            for (const auto& t : tuplets)
            {
                if (t.level >= levels) continue;
                double x0 = -1.0, x1 = -1.0, lastRight = -1.0;
                for (int b = first; b < last; ++b)
                    for (int k = 0; k < g.columns (b); ++k)
                    {
                        const double beat = phrase.barStart (b) + g.times[(size_t) b][(size_t) k], cx = xs[(size_t) (b - first)][(size_t) k];
                        if (beat >= t.from - 1e-6 && beat < t.end - 1e-6) { if (x0 < 0.0) x0 = cx; lastRight = barRight[(size_t) (b - first)]; }
                        else if (beat >= t.end - 1e-6 && x1 < 0.0 && x0 >= 0.0) x1 = cx;
                    }
                if (x0 < 0.0) continue;
                x0 -= 1.0;
                x1 = (x1 >= 0.0 ? std::min (x1, lastRight) : lastRight) - 3.0;
                x1 = std::max (x1, x0 + 8.0);
                const double ry = rowY (markRows + (levels - 1 - t.level), top) + 4.0;
                pdf.line (x0, ry, x1, ry, 0.6);
                pdf.line (x0, ry, x0, ry - 3.0, 0.6);
                pdf.line (x1, ry, x1, ry - 3.0, 0.6);
                const auto num = std::to_string (t.n);
                const double w = PdfWriter::textWidth (num, 7.0), mid = (x0 + x1) / 2.0;
                pdf.whiteBox (mid - w / 2.0 - 1.5, ry - 3.0, w + 3.0, 7.0);
                pdf.text (mid - w / 2.0, ry - 2.5, 7.0, true, num);
            }

            // "T.P. - - -" over tremolo picking.
            for (const auto& m : tremolos)
            {
                const double ty = rowY (markRows + levels, top);
                pdf.text (m.x0, ty, 6.5, true, "T.P.");
                for (double dx = m.x0 + PdfWriter::textWidth ("T.P.", 6.5) + 3.0; dx + 2.0 <= m.x1; dx += 5.0)
                    pdf.line (dx, ty + 2.0, dx + 2.5, ty + 2.0, 0.6);
            }

            // "P.M. - - -" / "let ring - - -" above the staff over each section (markSections).
            const double my = top + 12.0 + extra;
            for (const auto& m : palmMutes)
            {
                pdf.text (m.x0, my, 6.5, true, "P.M.");
                for (double dx = m.x0 + PdfWriter::textWidth ("P.M.", 6.5) + 3.0; dx + 2.0 <= m.x1; dx += 5.0)
                    pdf.line (dx, my + 2.0, dx + 2.5, my + 2.0, 0.6);
            }
            for (const auto& m : rings)
            {
                pdf.text (m.x0, my, 6.5, false, "let ring");
                for (double dx = m.x0 + PdfWriter::textWidth ("let ring", 6.5) + 3.0; dx + 2.0 <= m.x1; dx += 5.0)
                    pdf.line (dx, my + 2.0, dx + 2.5, my + 2.0, 0.6);
            }

            y -= systemH + extra;
            first = last;
        }

        // Legend, wrapped to the page width.
        std::vector<std::string> lines;
        std::string current;
        std::istringstream words (kLegend);
        std::string word;
        while (words >> word)
        {
            const auto test = current.empty() ? word : current + " " + word;
            if (PdfWriter::textWidth (test, 6.5) > right - left && ! current.empty()) { lines.push_back (current); current = word; }
            else current = test;
        }
        if (! current.empty()) lines.push_back (current);
        if (y - 10.0 * (double) lines.size() - 10.0 < bottom) startPage();
        for (const auto& l : lines)
        {
            pdf.text (left, y - 6.0, 6.5, false, l);
            y -= 9.0;
        }
        return pdf.finish();
    }

    // =======================================================================
    // MusicXML
    // =======================================================================
    namespace
    {
        constexpr int kDivisions = 48; // per beat: fits 64ths, 32nds and 8th / 16th / 32nd triplets

        struct Piece { int ticks; const char* type; bool dot; bool triplet; };
        const Piece kPieces[] = {
            { 192, "whole", false, false }, { 144, "half", true, false }, { 96, "half", false, false },
            { 72, "quarter", true, false }, { 48, "quarter", false, false }, { 36, "eighth", true, false },
            { 24, "eighth", false, false }, { 18, "16th", true, false }, { 16, "eighth", false, true },
            { 12, "16th", false, false }, { 8, "16th", false, true }, { 6, "32nd", false, false },
            { 4, "32nd", false, true }, { 3, "64th", false, false }, { 2, "64th", false, true },
        };

        std::vector<Piece> split (int ticks)
        {
            std::vector<Piece> out;
            while (ticks > 0)
            {
                const Piece* fit = nullptr;
                for (const auto& p : kPieces)
                    if (p.ticks <= ticks) { fit = &p; break; }
                if (fit == nullptr) break;   // a sliver under a 64th triplet (64ths mixed with triplets): left out
                out.push_back (*fit);
                ticks -= fit->ticks;
            }
            return out;
        }

        std::string xmlEscape (const std::string& s)
        {
            std::string e;
            for (char c : s)
                e += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string (1, c);
            return e;
        }

        std::string pitchXml (int midi, bool flats)
        {
            static const char* steps[] = { "C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B" };
            static const int sharpAlter[] = { 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0 };
            static const char* flatSteps[] = { "C", "D", "D", "E", "E", "F", "G", "G", "A", "A", "B", "B" };
            const int pc = ((midi % 12) + 12) % 12;
            const int octave = midi / 12 - 1;
            const std::string step = flats ? flatSteps[pc] : steps[pc];
            const int alter = sharpAlter[pc] ? (flats ? -1 : 1) : 0;
            return "<pitch><step>" + step + "</step>" + (alter ? "<alter>" + std::to_string (alter) + "</alter>" : "")
                 + "<octave>" + std::to_string (octave) + "</octave></pitch>";
        }

        // A chord symbol for MuseScore / Guitar Pro: <harmony> with root, kind and bass.
        std::string harmonyXml (const std::string& name, int offset)
        {
            size_t i = 0;
            auto readStep = [&] (std::string& step, int& alter)
            {
                step = name.substr (i, 1);
                ++i;
                alter = 0;
                while (i < name.size() && (name[i] == '#' || name[i] == 'b')) alter += name[i++] == '#' ? 1 : -1;
            };
            std::string step, bassStep;
            int alter = 0, bassAlter = 0;
            readStep (step, alter);
            std::string rest = name.substr (i);
            const auto slash = rest.rfind ('/');
            bool hasBass = false;
            if (slash != std::string::npos && slash + 1 < rest.size() && std::isupper ((unsigned char) rest[slash + 1]))
            {
                const std::string b = rest.substr (slash + 1);
                rest = rest.substr (0, slash);
                size_t j = 0;
                bassStep = b.substr (0, 1);
                for (j = 1; j < b.size(); ++j) bassAlter += b[j] == '#' ? 1 : (b[j] == 'b' ? -1 : 0);
                hasBass = true;
            }
            static const std::pair<const char*, const char*> kinds[] = {
                { "", "major" }, { "m", "minor" }, { "7", "dominant" }, { "maj7", "major-seventh" }, { "m7", "minor-seventh" },
                { "dim", "diminished" }, { "dim7", "diminished-seventh" }, { "m7b5", "half-diminished" }, { "aug", "augmented" },
                { "sus2", "suspended-second" }, { "sus4", "suspended-fourth" }, { "6", "major-sixth" }, { "m6", "minor-sixth" },
                { "9", "dominant-ninth" }, { "maj9", "major-ninth" }, { "m9", "minor-ninth" }, { "11", "dominant-11th" },
                { "m11", "minor-11th" }, { "13", "dominant-13th" }, { "maj13", "major-13th" }, { "m13", "minor-13th" },
                { "5", "power" }, { "m(maj7)", "major-minor" }, { "7#5", "augmented-seventh" },
            };
            std::string kind = "other";
            for (const auto& k : kinds) if (rest == k.first) kind = k.second;

            std::string x = "<harmony><root><root-step>" + step + "</root-step>"
                          + (alter ? "<root-alter>" + std::to_string (alter) + "</root-alter>" : "") + "</root>"
                          + "<kind text=\"" + xmlEscape (rest) + "\">" + kind + "</kind>";
            if (hasBass)
                x += "<bass><bass-step>" + bassStep + "</bass-step>" + (bassAlter ? "<bass-alter>" + std::to_string (bassAlter) + "</bass-alter>" : "") + "</bass>";
            if (offset > 0) x += "<offset>" + std::to_string (offset) + "</offset>";
            return x + "</harmony>";
        }

        struct XmlNote
        {
            bool rest = false, chord = false, tieStart = false, tieStop = false;
            int midi = 0, string = 1, fret = 0;
            Piece piece {};
            const NoteEvent* source = nullptr;
            std::string hpStart, hpStop;  // "hammer-on" / "pull-off"
            bool first = true;            // first piece of its note (techniques go here)
        };
    }

    namespace
    {
        // The phrase as bars of notes and rests (shared by MusicXML and Guitar Pro): one "chord" per onset, each with a
        // standard length; long notes are split into tied pieces; hammer-ons / pull-offs marked on both notes.
        std::vector<std::vector<XmlNote>> layoutBars (const Phrase& phrase, const Instrument& inst, int& barsOut)
        {
            const int strings = inst.numStrings();
            const int bars = std::max (1, phrase.barAt (std::max (phrase.lengthBeats, phrase.endBeat()) - 1.0e-6) + 1);
            barsOut = bars;

            const int perBeat = slotsPerBeat (phrase);
            std::vector<std::vector<XmlNote>> measures ((size_t) bars);

            for (int m = 0; m < bars; ++m)
            {
                // Each bar by its own time signature.
                const int measureTicks = (int) std::lround (phrase.barBeats (m) * kDivisions);
                const int barTick = (int) std::lround (phrase.barStart (m) * kDivisions);
                std::vector<std::pair<int, const NoteEvent*>> starts;
                for (const auto& n : phrase.notes)
                {
                    if (n.string < 0 || n.string >= strings) continue;
                    // Same grid as the tab (16ths, 32nds or 64ths, or triplets): small timing differences do not make tiny notes.
                    // Guitar Pro 3 cannot store most tuplets (5:3, 7:4 in 2 beats ...): written tuplets go to the nearest 64th.
                    const int grid = n.tuplet >= 2 ? 16 : perBeat;
                    const int tick = (int) std::lround (writtenStart (phrase, n) * grid) * (kDivisions / grid);
                    if (tick >= barTick && tick < barTick + measureTicks)
                        starts.push_back ({ tick - barTick, &n });
                }
                std::sort (starts.begin(), starts.end(), [] (auto& a, auto& b) { return a.first < b.first || (a.first == b.first && a.second->string > b.second->string); });

                auto& out = measures[(size_t) m];
                int at = 0;
                for (size_t i = 0; i < starts.size();)
                {
                    const int onset = starts[i].first;
                    size_t j = i;
                    while (j < starts.size() && starts[j].first == onset) ++j;
                    if (onset > at)
                        for (auto pc : split (onset - at)) { XmlNote r; r.rest = true; r.piece = pc; out.push_back (r); }
                    const int next = j < starts.size() ? starts[j].first : measureTicks;
                    const auto pieces = split (std::max (1, next - onset));

                    for (size_t k = 0; k < pieces.size(); ++k)
                    {
                        bool firstInChord = true;
                        for (size_t q = i; q < j; ++q)
                        {
                            const auto* n = starts[q].second;
                            if (q > i && n->string == starts[q - 1].second->string) continue; // one note per string
                            XmlNote x;
                            x.chord = ! firstInChord;
                            firstInChord = false;
                            x.midi = soundingNote (*n, inst);
                            x.string = n->string + 1;
                            x.fret = n->fret;
                            x.piece = pieces[k];
                            x.source = n;
                            x.first = k == 0;
                            x.tieStart = k + 1 < pieces.size();
                            x.tieStop = k > 0;
                            out.push_back (x);
                        }
                    }
                    at = next;
                    i = j;
                }
                if (starts.empty())
                    for (auto pc : split (measureTicks))
                    {
                        XmlNote r;
                        r.rest = true;
                        r.piece = pc;
                        out.push_back (r);
                    }
            }

            // Hammer-ons / pull-offs: the slur starts on the note before, on the same string.
            std::vector<XmlNote*> lastOnString ((size_t) strings, nullptr);
            for (auto& m : measures)
                for (auto& x : m)
                {
                    if (x.rest || x.source == nullptr) continue;
                    if (x.first && (x.source->technique == Technique::HammerOn || x.source->technique == Technique::PullOff))
                        if (auto* before = lastOnString[(size_t) (x.string - 1)])
                        {
                            const std::string kind = x.source->technique == Technique::HammerOn ? "hammer-on" : "pull-off";
                            before->hpStart = kind;
                            x.hpStop = kind;
                        }
                    lastOnString[(size_t) (x.string - 1)] = &x;
                }
            return measures;
        }
    }

    namespace
    {
        // The top number of a time signature: "7", or its groups "3+2+2" when they were set by hand.
        std::string xmlBeats (const notation::Bar& bar)
        {
            if (bar.beatGroups.empty()) return std::to_string (bar.beatsPerBar);
            std::string s;
            for (size_t i = 0; i < bar.beatGroups.size(); ++i) s += (i ? "+" : "") + std::to_string (bar.beatGroups[i]);
            return s;
        }
    }

    std::string phraseToMusicXml (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info)
    {
        // One part with two staves, like a guitar book: notation (treble clef, an octave above the sound) and tab.
        using namespace notation;
        const auto score = notate (phrase, inst);
        const int strings = inst.numStrings();
        const bool flats = score.fifths < 0;

        static const char* types[] = { "", "whole", "half", "", "quarter", "", "", "", "eighth", "", "", "", "", "", "", "", "16th",
                                       "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "32nd" };
        auto typeOf = [] (int value) { return value >= 64 ? std::string ("64th") : std::string (types[std::clamp (value, 1, 32)]); };
        auto spelled = [] (const Note& n, bool shifted)
        {
            const int alter = n.pitch.alter;
            return "<pitch><step>" + std::string (1, "CDEFGAB"[n.pitch.step]) + "</step>"
                 + (alter ? "<alter>" + std::to_string (alter) + "</alter>" : "")
                 + "<octave>" + std::to_string (n.pitch.octave - 1 + (shifted ? 1 : 0)) + "</octave></pitch>";
        };
        auto refEq = [] (const Ref& a, int b, int v, int e) { return a.bar == b && a.voice == v && a.event == e; };

        std::ostringstream o;
        o << "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n"
             "<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 3.1 Partwise//EN\" \"http://www.musicxml.org/dtds/partwise.dtd\">\n"
             "<score-partwise version=\"3.1\">\n"
             "  <work><work-title>" << xmlEscape (info.title) << "</work-title></work>\n"
             "  <identification><encoding><software>Guitar Lab</software></encoding></identification>\n"
             "  <part-list><score-part id=\"P1\"><part-name>Guitar</part-name></score-part></part-list>\n"
             "  <part id=\"P1\">\n";

        const int bars = (int) score.bars.size();
        for (int m = 0; m < bars; ++m)
        {
            const auto& bar = score.bars[(size_t) m];
            const bool pickup = score.bars.front().pickup;   // a pickup is measure 0 ("implicit": not counted)
            o << "    <measure number=\"" << (pickup ? m : m + 1) << "\"" << (pickup && m == 0 ? " implicit=\"yes\"" : "") << ">\n";
            if (m == 0)
            {
                o << "      <attributes><divisions>" << score.beatTicks << "</divisions><key><fifths>" << score.fifths << "</fifths><mode>"
                  << (score.minor ? "minor" : "major") << "</mode></key><time><beats>" << xmlBeats (score.bars.front()) << "</beats><beat-type>" << score.beatUnit << "</beat-type></time>"
                     "<staves>2</staves>"
                     "<clef number=\"1\"><sign>G</sign><line>2</line><clef-octave-change>-1</clef-octave-change></clef>"
                     "<clef number=\"2\"><sign>TAB</sign><line>5</line></clef>"
                     "<staff-details number=\"2\"><staff-lines>" << strings << "</staff-lines>";
                for (int line = 1; line <= strings; ++line) // line 1 = lowest string
                {
                    const int open = inst.tuning()[(size_t) (strings - line)];
                    const auto p = pitchXml (open, info.flats);
                    std::string step = p.substr (p.find ("<step>") + 6, 1);
                    o << "<staff-tuning line=\"" << line << "\"><tuning-step>" << step << "</tuning-step>";
                    if (p.find ("<alter>") != std::string::npos)
                        o << "<tuning-alter>" << (info.flats ? -1 : 1) << "</tuning-alter>";
                    o << "<tuning-octave>" << (open / 12 - 1) << "</tuning-octave></staff-tuning>";
                }
                o << "</staff-details></attributes>\n"
                     "      <direction placement=\"above\"><direction-type><metronome><beat-unit>quarter</beat-unit><per-minute>"
                  << (int) std::lround (info.bpm) << "</per-minute></metronome></direction-type><staff>1</staff><sound tempo=\""
                  << (int) std::lround (info.bpm) << "\"/></direction>\n";
            }
            for (const auto& t : phrase.tempos)   // a tempo change from this bar on
                if (t.bar == m)
                    o << "      <direction placement=\"above\"><direction-type><metronome><beat-unit>quarter</beat-unit><per-minute>"
                      << (int) std::lround (t.bpm) << "</per-minute></metronome></direction-type><staff>1</staff><sound tempo=\""
                      << (int) std::lround (t.bpm) << "\"/></direction>\n";

            if (bar.keyChange || bar.meterChange)
            {
                o << "      <attributes>";
                if (bar.keyChange)
                    o << "<key><fifths>" << bar.fifths << "</fifths><mode>" << (bar.minor ? "minor" : "major") << "</mode></key>";
                if (bar.meterChange)
                    o << "<time><beats>" << xmlBeats (bar) << "</beats><beat-type>" << bar.beatUnit << "</beat-type></time>";
                o << "</attributes>\n";
            }
            if (info.chordNames)
                for (const auto& c : bar.chords)
                    o << "      " << harmonyXml (c.name, c.tick) << "\n";

            for (int staff = 1; staff <= 2; ++staff)
                for (int v = 0; v < (int) bar.voices.size(); ++v)
                {
                    if (staff > 1 || v > 0) o << "      <backup><duration>" << bar.ticks << "</duration></backup>\n";
                    const auto& events = bar.voices[(size_t) v].events;
                    const int voice = (staff == 1 ? 1 : 5) + v;
                    for (int e = 0; e < (int) events.size(); ++e)
                    {
                        const auto& ev = events[(size_t) e];

                        // Marks that start here: 8va, and the words of palm mute, let ring and harmonics (with dashes).
                        if (staff == 1)
                            for (const auto& sp : score.spans)
                            {
                                if (! refEq (sp.from, m, v, e)) continue;
                                if (sp.kind == Span::Octave)
                                    o << "      <direction placement=\"above\"><direction-type><octave-shift type=\"down\" size=\"8\" number=\"1\"/>"
                                         "</direction-type><voice>" << voice << "</voice><staff>1</staff></direction>\n";
                                if (sp.kind == Span::PalmMute || sp.kind == Span::LetRing || sp.kind == Span::Harmonic || sp.kind == Span::PinchHarmonic)
                                    o << "      <direction placement=\"above\"><direction-type><words>" << xmlEscape (sp.label) << "</words></direction-type>"
                                         "<direction-type><dashes type=\"start\" number=\"" << (2 + (int) sp.kind) << "\"/></direction-type><voice>"
                                      << voice << "</voice><staff>1</staff></direction>\n";
                            }

                        // Grace notes (bends): the picked pitch, slurred to the main note.
                        if (staff == 1)
                            for (size_t i = 0; i < ev.graces.size(); ++i)
                            {
                                const auto& g = ev.graces[i];
                                o << "      <note><grace slash=\"yes\"/>" << (i > 0 ? "<chord/>" : "") << spelled (g, ev.octaveShift)
                                  << "<voice>" << voice << "</voice><type>eighth</type>";
                                if (g.accidental != kNoSign)
                                    o << "<accidental>" << (g.accidental > 0 ? "sharp" : g.accidental < 0 ? "flat" : "natural") << "</accidental>";
                                o << "<stem>" << (v == 0 ? "up" : "down") << "</stem><staff>1</staff>"
                                  << "<notations>" << (i == 0 ? "<slur type=\"start\" number=\"3\"/>" : "") << "<technical><string>"
                                  << g.string + 1 << "</string><fret>" << g.fret << "</fret></technical></notations></note>\n";
                            }

                        const size_t count = ev.rest ? 1 : ev.notes.size();
                        for (size_t i = 0; i < count; ++i)
                        {
                            o << "      <note" << (ev.hidden ? " print-object=\"no\"" : "") << ">";
                            if (i > 0) o << "<chord/>";
                            const Note* n = ev.rest ? nullptr : &ev.notes[i];
                            // The tab staff carries the fretted note: a bend and its release are one note there.
                            const bool releaseInTab = staff == 2 && n != nullptr && n->release;
                            bool bendReleased = false;
                            if (staff == 2 && n != nullptr && n->bend > 0.0)
                                if (const auto next = score.nextEvent ({ m, v, e, -1 }); next.valid())
                                    for (const auto& r : score.event (next).notes)
                                        if (r.release && r.string == n->string) bendReleased = true;
                            if (n == nullptr)
                                o << (ev.ticks == bar.ticks ? "<rest measure=\"yes\"/>" : "<rest/>");
                            else if (staff == 1)
                                o << spelled (*n, ev.octaveShift);
                            else
                                o << pitchXml (n->head == Head::Diamond ? n->midi : inst.noteAt ({ n->string, n->fret }), flats);
                            o << "<duration>" << ev.ticks << "</duration>";
                            const bool tieStop = n != nullptr && (n->tieStop || releaseInTab);
                            const bool tieStart = n != nullptr && (n->tieStart || bendReleased);
                            if (tieStop)  o << "<tie type=\"stop\"/>";
                            if (tieStart) o << "<tie type=\"start\"/>";
                            o << "<voice>" << voice << "</voice><type>" << typeOf (ev.value) << "</type>";
                            for (int d = 0; d < ev.dots; ++d) o << "<dot/>";
                            if (staff == 1 && n != nullptr && n->accidental != kNoSign)
                                o << "<accidental" << (n->cautionary ? " cautionary=\"yes\" parentheses=\"yes\"" : "") << ">"
                                  << (n->accidental > 0 ? "sharp" : n->accidental < 0 ? "flat" : "natural") << "</accidental>";
                            if (ev.tuplet)
                            {
                                // Tuplets inside tuplets: the time changes by all of them (3:2 with 5:4 inside = 15:8).
                                long long actual = ev.tuplet, normal = ev.tupletNormal;
                                for (const auto& t : ev.innerTuplets) { actual *= t.n; normal *= t.normal; }
                                o << "<time-modification><actual-notes>" << actual << "</actual-notes><normal-notes>"
                                  << normal << "</normal-notes></time-modification>";
                            }
                            if (n != nullptr && ev.value >= 2) o << "<stem>" << (ev.stemUp ? "up" : "down") << "</stem>";
                            if (n != nullptr && n->head == Head::Cross) o << "<notehead>x</notehead>";
                            if (n != nullptr && n->head == Head::Diamond && staff == 1)
                                o << "<notehead filled=\"" << (ev.value >= 4 ? "yes" : "no") << "\">diamond</notehead>";
                            o << "<staff>" << staff << "</staff>";
                            if (n != nullptr && i == 0)
                            {
                                static const char* beamNames[] = { "", "begin", "continue", "end", "forward hook", "backward hook" };
                                for (int l = 0; l < 4; ++l)
                                    if (ev.beam[l] != Event::None) o << "<beam number=\"" << (l + 1) << "\">" << beamNames[ev.beam[l]] << "</beam>";
                            }

                            std::string nt, tech, orn, art;
                            if (ev.innerTuplets.empty())
                            {
                                if (i == 0 && ev.tupletStart) nt += "<tuplet type=\"start\"/>";
                                if (i == 0 && ev.tupletStop) nt += "<tuplet type=\"stop\"/>";
                            }
                            else if (i == 0)
                            {
                                // Each level its own bracket (number 1 = the outer one) with its own numbers.
                                auto tupletXml = [] (int number, int n, int normal)
                                {
                                    return "<tuplet type=\"start\" number=\"" + std::to_string (number) + "\" bracket=\"yes\"><tuplet-actual><tuplet-number>"
                                         + std::to_string (n) + "</tuplet-number></tuplet-actual><tuplet-normal><tuplet-number>"
                                         + std::to_string (normal) + "</tuplet-number></tuplet-normal></tuplet>";
                                };
                                if (ev.tupletStart) nt += tupletXml (1, ev.tuplet, ev.tupletNormal);
                                for (size_t k = 0; k < ev.innerTuplets.size(); ++k)
                                    if (ev.innerTuplets[k].start) nt += tupletXml ((int) k + 2, ev.innerTuplets[k].n, ev.innerTuplets[k].normal);
                                for (size_t k = ev.innerTuplets.size(); k-- > 0;)
                                    if (ev.innerTuplets[k].stop) nt += "<tuplet type=\"stop\" number=\"" + std::to_string (k + 2) + "\"/>";
                                if (ev.tupletStop) nt += "<tuplet type=\"stop\" number=\"1\"/>";
                            }
                            if (n != nullptr)
                            {
                                if (tieStop)  nt += "<tied type=\"stop\"/>";
                                if (tieStart) nt += "<tied type=\"start\"/>";
                                for (const auto& sp : score.spans)
                                {
                                    const bool from = refEq (sp.from, m, v, e) && sp.from.note == (int) i;
                                    const bool to = refEq (sp.to, m, v, e) && sp.to.note == (int) i;
                                    if (! from && ! to) continue;
                                    if (sp.kind == Span::Slur && staff == 1)
                                        nt += std::string ("<slur type=\"") + (from ? "start" : "stop") + "\" number=\"" + std::to_string (v + 1) + "\"/>";
                                    if (sp.kind == Span::SlideLine)
                                        nt += std::string ("<slide type=\"") + (from ? "start" : "stop") + "\" line-type=\"solid\" number=\"1\"/>";
                                    if (sp.kind == Span::Legato)
                                    {
                                        const std::string kind = sp.label == "H" ? "hammer-on" : "pull-off";
                                        tech += from ? "<" + kind + " type=\"start\">" + sp.label + "</" + kind + ">" : "<" + kind + " type=\"stop\"/>";
                                    }
                                }
                                if (staff == 1 && i == 0 && ! ev.graces.empty()) nt += "<slur type=\"stop\" number=\"3\"/>";
                                if (n->firstPiece && ! releaseInTab)
                                {
                                    const auto t = n->source != nullptr ? n->source->technique : Technique::Normal;
                                    if (n->head == Head::Diamond) tech += "<harmonic><natural/></harmonic>";
                                    if (t == Technique::PinchHarmonic) tech += "<harmonic><artificial/></harmonic>";
                                    if (t == Technique::Tap) tech += "<tap/>";
                                    if (n->source != nullptr && n->source->pick == 1) tech = "<down-bow/>" + tech;
                                    if (n->source != nullptr && n->source->pick == 2) tech = "<up-bow/>" + tech;
                                    if (n->source != nullptr && n->source->palmMute && staff == 2) tech += "<other-technical>P.M.</other-technical>";
                                    if (staff == 2 && n->bend > 0.0)
                                        tech += "<bend><bend-alter>" + number (n->bend, 1) + "</bend-alter>" + (n->preBend ? "<pre-bend/>" : "")
                                              + (n->releaseLater || bendReleased ? "<release/>" : "") + "</bend>";
                                    if (i == 0 && std::any_of (ev.notes.begin(), ev.notes.end(), [] (const auto& x) { return x.source != nullptr && x.source->accent; }))
                                        art += "<accent/>";   // once for a chord
                                    if (n->slideIn < 0) art += "<scoop/>";
                                    if (n->slideIn > 0) art += "<plop/>";
                                    if (n->source != nullptr && n->source->vibrato) orn += "<other-ornament>vibrato</other-ornament>";
                                }
                                if (n->source != nullptr && n->source->tremolo > 0 && i == 0)
                                {
                                    // Tremolo picking: slashes that, with the flags, make the picking speed's note value.
                                    auto strokes = [] (int value) { int count = 0; for (int x = 8; x <= value; x *= 2) ++count; return count; };
                                    const int t = n->source->tremolo;
                                    const int marks = strokes (t <= 3 ? 8 : t <= 6 ? 16 : t <= 8 ? 32 : 64) - strokes (ev.value);
                                    if (marks > 0) orn += "<tremolo type=\"single\">" + std::to_string (marks) + "</tremolo>";
                                }
                                if (n->slideOut < 0) art += "<falloff/>";
                                if (n->slideOut > 0) art += "<doit/>";
                                if (! orn.empty()) nt += "<ornaments>" + orn + "</ornaments>";
                                nt += "<technical>" + tech + "<string>" + std::to_string (n->string + 1) + "</string><fret>"
                                    + std::to_string (n->fret) + "</fret></technical>";
                                if (! art.empty()) nt += "<articulations>" + art + "</articulations>";
                            }
                            if (! nt.empty()) o << "<notations>" << nt << "</notations>";
                            o << "</note>\n";
                        }

                        // Marks that end here.
                        if (staff == 1)
                            for (const auto& sp : score.spans)
                            {
                                if (! refEq (sp.to, m, v, e)) continue;
                                if (sp.kind == Span::Octave)
                                    o << "      <direction><direction-type><octave-shift type=\"stop\" size=\"8\" number=\"1\"/></direction-type>"
                                         "<voice>" << voice << "</voice><staff>1</staff></direction>\n";
                                if (sp.kind == Span::PalmMute || sp.kind == Span::LetRing || sp.kind == Span::Harmonic || sp.kind == Span::PinchHarmonic)
                                    o << "      <direction><direction-type><dashes type=\"stop\" number=\"" << (2 + (int) sp.kind)
                                      << "\"/></direction-type><voice>" << voice << "</voice><staff>1</staff></direction>\n";
                            }
                    }
                }
            o << "    </measure>\n";
        }
        o << "  </part>\n</score-partwise>\n";
        return o.str();
    }

    // =======================================================================
    // Guitar Pro 3 (.gp3)
    // =======================================================================
    namespace
    {
        // Little-endian writer for the Guitar Pro file format.
        struct GpWriter
        {
            std::string out;
            void u8 (int v)  { out += (char) (unsigned char) (v & 0xFF); }
            void i8 (int v)  { u8 (v); }
            void boolean (bool b) { u8 (b ? 1 : 0); }
            void i32 (int v)
            {
                const auto u = (uint32_t) v;
                for (int k = 0; k < 4; ++k) u8 ((int) ((u >> (8 * k)) & 0xFF));
            }
            void zeros (int n) { for (int k = 0; k < n; ++k) u8 (0); }
            // 1 byte length, then exactly `size` bytes (padded with 0).
            void byteSizeString (std::string text, int size)
            {
                if ((int) text.size() > size) text.resize ((size_t) size);
                u8 ((int) text.size());
                out += text;
                zeros (size - (int) text.size());
            }
            // int (length + 1), byte (length), text.
            void intByteSizeString (std::string text)
            {
                if (text.size() > 255) text.resize (255);
                i32 ((int) text.size() + 1);
                u8 ((int) text.size());
                out += text;
            }
        };

        int gpDurationCode (const Piece& p)
        {
            const std::string t = p.type;
            return t == "whole" ? -2 : t == "half" ? -1 : t == "quarter" ? 0 : t == "eighth" ? 1 : t == "16th" ? 2 : t == "32nd" ? 3 : 4;
        }
    }

    std::string phraseToGuitarPro3 (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info)
    {
        const int strings = std::min (inst.numStrings(), 7); // GP3 knows up to 7 strings
        int bars = 1;
        const auto measures = layoutBars (phrase, inst, bars);
        GpWriter w;

        w.byteSizeString ("FICHIER GUITAR PRO v3.00", 30);

        // Song information: title, subtitle, artist, album, author, copyright, tab by, instructions; no notice lines.
        for (const auto& text : { info.title, std::string(), std::string(), std::string(), std::string(), std::string(),
                                  std::string ("Guitar Lab"), std::string() })
            w.intByteSizeString (text);
        w.i32 (0);

        w.boolean (false);                          // triplet feel
        w.i32 ((int) std::lround (info.bpm));       // tempo
        w.i32 (0);                                  // key: C

        // 64 MIDI channels: program, then volume, balance, chorus, reverb, phaser, tremolo (in GP's short form).
        for (int c = 0; c < 64; ++c)
        {
            w.i32 (c < 2 ? 27 : 0);                 // channel 1/2: clean electric guitar (GM program 28)
            const int volume = 104, balance = 64;
            auto shortForm = [] (int v) { return std::min (std::max ((v >> 3) - 1, -128), 127) + 1; };
            w.i8 (shortForm (volume));
            w.i8 (shortForm (balance));
            w.i8 (0); w.i8 (0); w.i8 (0); w.i8 (0);
            w.zeros (2);
        }

        w.i32 (bars);                               // measures
        w.i32 (1);                                  // tracks

        // Measure headers: the time signature on the first bar and where it changes.
        for (int m = 0; m < bars; ++m)
        {
            const auto now = phrase.meterAt (m), before = phrase.meterAt (m - 1);
            int num = now.beatsPerBar, den = now.beatUnit;
            if (m == 0 && phrase.pickupBeats > 0.0)   // a pickup: a short bar of its own (1/4, 3/8 ...)
                for (int d : { now.beatUnit, 8, 16, 32 })
                    if (const double units = phrase.pickupBeats * d / 4.0; std::abs (units - std::round (units)) < 1e-9)
                    {
                        num = (int) std::lround (units);
                        den = d;
                        break;
                    }
            if (m <= 1 || now.beatsPerBar != before.beatsPerBar || now.beatUnit != before.beatUnit)
            {
                w.u8 (0x01 | 0x02);
                w.i8 (num);
                w.i8 (den);
            }
            else w.u8 (0);
        }

        // The track
        w.u8 (0);
        w.byteSizeString ("Guitar", 40);
        w.i32 (strings);
        for (int s = 0; s < 7; ++s)                 // string 1 (the highest) first, MIDI note numbers
            w.i32 (s < strings ? inst.tuning()[(size_t) s] : 0);
        w.i32 (1);                                  // MIDI port
        w.i32 (1);                                  // channel 1
        w.i32 (2);                                  // effects channel 2
        w.i32 (kNumFrets);
        w.i32 (0);                                  // capo
        w.u8 (255); w.u8 (0); w.u8 (0); w.zeros (1); // colour

        // Measures: beats (one per onset; tied pieces for long notes)
        for (int m = 0; m < bars; ++m)
        {
            const auto& notes = measures[(size_t) m];
            // Group the notes into beats: a beat starts at every note that is not "chord".
            std::vector<std::pair<size_t, size_t>> beats;
            for (size_t i = 0; i < notes.size();)
            {
                size_t j = i + 1;
                while (j < notes.size() && notes[j].chord) ++j;
                beats.push_back ({ i, j });
                i = j;
            }
            w.i32 ((int) beats.size());

            for (auto [a, b] : beats)
            {
                const auto& head = notes[a];
                bool vibrato = false, harmonic = false;
                for (size_t k = a; k < b; ++k)
                    if (! notes[k].rest && notes[k].first)
                    {
                        vibrato = vibrato || notes[k].source->vibrato;
                        harmonic = harmonic || notes[k].source->technique == Technique::NaturalHarmonic;
                    }

                int flags = 0;
                if (head.piece.dot) flags |= 0x01;
                if (vibrato || harmonic) flags |= 0x08;
                if (head.piece.triplet) flags |= 0x20;
                if (head.rest) flags |= 0x40;
                w.u8 (flags);
                if (head.rest) w.u8 (2);            // rest
                w.i8 (gpDurationCode (head.piece));
                if (head.piece.triplet) w.i32 (3);
                if (flags & 0x08) w.u8 ((vibrato ? 0x01 : 0) | (harmonic ? 0x04 : 0));

                // Notes: which strings sound (bit 7 - string number), then each note, string 1 first.
                std::vector<const XmlNote*> chord;
                if (! head.rest)
                    for (size_t k = a; k < b; ++k)
                        if (notes[k].string <= strings) chord.push_back (&notes[k]);
                std::sort (chord.begin(), chord.end(), [] (auto* x, auto* y) { return x->string < y->string; });
                int stringFlags = 0;
                for (auto* x : chord) stringFlags |= 1 << (7 - x->string);
                w.u8 (stringFlags);

                for (auto* x : chord)
                {
                    const auto& n = *x->source;
                    const bool tied = x->tieStop;
                    const bool dead = n.technique == Technique::DeadNote;
                    const bool bend = x->first && ! n.bend.empty();
                    const bool hammer = ! x->hpStart.empty();
                    const bool slide = x->first && n.slide != SlideType::None;
                    const bool ring = n.letRing;
                    const bool effects = bend || hammer || slide || ring;

                    w.u8 (0x20 | (effects ? 0x08 : 0));
                    w.u8 (tied ? 2 : dead ? 3 : 1);  // normal, tied, dead
                    w.i8 (tied ? 0 : n.fret);
                    if (effects)
                    {
                        w.u8 ((bend ? 0x01 : 0) | (hammer ? 0x02 : 0) | (slide ? 0x04 : 0) | (ring ? 0x08 : 0));
                        if (bend)
                        {
                            double peak = 0.0;
                            for (const auto& bp : n.bend) peak = std::max (peak, bp.semitones);
                            w.i8 (1);                                     // bend
                            w.i32 ((int) std::lround (peak * 50.0));      // 100 = a whole step
                            w.i32 ((int) n.bend.size() + (n.bend.front().position > 0.0 ? 1 : 0));
                            if (n.bend.front().position > 0.0) { w.i32 (0); w.i32 (0); w.boolean (false); }
                            for (const auto& bp : n.bend)
                            {
                                w.i32 ((int) std::lround (bp.position * 60.0));   // 0..60 over the note
                                w.i32 ((int) std::lround (bp.semitones * 25.0));  // 25 = a half step
                                w.boolean (false);
                            }
                        }
                    }
                }
            }
        }
        w.i32 (0);
        return w.out;
    }
}
