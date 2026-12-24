#include "Midi/TabExport.h"
#include "Midi/MusicGlyphs.h"
#include "Midi/Notation.h"
#include "Midi/PdfWriter.h"
#include "Theory/Note.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

// The sheet music PDF: lays out the score from Midi/Notation as systems (a notation staff, and the tab staff under
// it), justified to the page width, and draws every symbol itself (Midi/MusicGlyphs).
namespace gl
{
    namespace
    {
        using namespace notation;
        namespace gx = glyphs;
        using Font = PdfWriter::Font;

        constexpr double kSp       = 5.2;    // staff space in points (staff height 20.8 pt, about 7.3 mm)
        constexpr double kTabGap   = 7.6;    // between tab lines
        constexpr double kTabFont  = 7.2;
        constexpr double kGrace    = 0.62;   // grace notes are this much smaller
        constexpr double kLeft = 48.0, kRight = PdfWriter::W - 40.0, kTop = PdfWriter::H - 46.0, kBottom = 52.0;
        constexpr double kStaffLine = 0.13 * kSp, kLedger = 0.18 * kSp, kThinBar = 0.16 * kSp, kStem = gx::kStemWidth * kSp;
        constexpr double kHead = gx::kHeadWidth * kSp;

        std::string num (double v) { return PdfWriter::number (v); }
        double yOf (int position) { return position * kSp / 2.0; }   // up from the bottom staff line

        // Drawing in a system's own coordinates (x = page x, y = up from the notation staff's bottom line). It remembers
        // how far up and down it drew, so the system can be placed on the page afterwards.
        struct Canvas
        {
            std::string ops;
            double top = 4 * kSp, bottom = 0.0;

            void extent (double a, double b) { top = std::max ({ top, a, b }); bottom = std::min ({ bottom, a, b }); }
            void path (const std::string& p, double y0, double y1) { ops += p; extent (y0, y1); }
            void line (double x1, double y1, double x2, double y2, double width)
            {
                ops += num (width) + " w " + num (x1) + " " + num (y1) + " m " + num (x2) + " " + num (y2) + " l S\n";
                extent (y1, y2);
            }
            void rect (double x, double y, double w, double h)
            {
                ops += num (x) + " " + num (y) + " " + num (w) + " " + num (h) + " re f\n";
                extent (y, y + h);
            }
            void white (double x, double y, double w, double h)
            {
                ops += "1 g " + num (x) + " " + num (y) + " " + num (w) + " " + num (h) + " re f 0 g\n";
            }
            void text (Font f, double x, double y, double size, const std::string& s)
            {
                ops += PdfWriter::textOp (f, x, y, size, s);
                extent (y - 0.22 * size, y + 0.72 * size);
            }
            void textCentred (Font f, double x, double y, double size, const std::string& s)
            {
                text (f, x - PdfWriter::textWidth (f, s, size) / 2, y, size, s);
            }
            // A stroked cubic curve.
            void curveLine (double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3, double width)
            {
                ops += num (width) + " w " + num (x0) + " " + num (y0) + " m " + num (x1) + " " + num (y1) + " " + num (x2) + " "
                     + num (y2) + " " + num (x3) + " " + num (y3) + " c S\n";
                extent (std::min (y0, y3), std::max (y0, y3));
                extent (std::min (y1, y2), std::max (y1, y2));
            }
            void dashed (double x0, double x1, double y, double width)
            {
                for (double x = x0; x + 1.0 < x1; x += 4.5)
                    line (x, y, std::min (x + 2.4, x1), y, width);
            }
            void wavy (double x0, double x1, double y)
            {
                if (x1 - x0 < 3.0) x1 = x0 + 3.0;
                std::string p = "0.8 w " + num (x0) + " " + num (y) + " m ";
                const double period = 4.4, amp = 1.3;
                for (double x = x0 + period / 4; x < x1; x += period / 2)
                {
                    const int k = (int) std::lround ((x - x0) / (period / 2) - 0.5);
                    p += num (x) + " " + num (y + (k % 2 == 0 ? amp : -amp)) + " l ";
                }
                ops += "1 j " + p + "S 0 j\n";
                extent (y - amp, y + amp);
            }
        };

        // ===================================================================
        // Shapes: where the parts of one event go, measured from its column (the left edge of its normal heads).
        // ===================================================================
        struct Shape
        {
            double headW = kHead;
            std::vector<double> headX;          // left edge of each head
            std::vector<double> accX;           // left edge of each note's sign
            std::vector<double> graceX;         // left edge of each grace head
            std::vector<double> graceAccX;
            double dotX = 0.0;
            double left = 0.0, right = 0.0;     // extent (left <= 0)
        };

        // Heads beside the stem: the upper note of a second goes right of an up stem, the lower one left of a down stem.
        std::vector<int> headSides (const Event& e)
        {
            std::vector<int> side (e.notes.size(), 0);
            int prev = e.stemUp || e.value == 1 ? -99 : 99;
            bool moved = false;
            if (e.stemUp || e.value == 1)
                for (size_t i = 0; i < e.notes.size(); ++i)
                {
                    const int p = e.notes[i].pitch.position();
                    moved = p - prev <= 1 && ! moved;
                    side[i] = moved ? 1 : 0;
                    prev = p;
                }
            else
                for (size_t i = e.notes.size(); i-- > 0;)
                {
                    const int p = e.notes[i].pitch.position();
                    moved = prev - p <= 1 && ! moved;
                    side[i] = moved ? -1 : 0;
                    prev = p;
                }
            return side;
        }

        // Signs of a chord in columns from the heads leftwards: top, bottom, next from the top ... each in the first
        // column where it does not touch another sign (6 lines and spaces apart). Returns the left edge of each sign.
        std::vector<double> placeSigns (const std::vector<Note>& notes, double rightEdge, double scale, double& leftMost)
        {
            std::vector<double> x (notes.size(), 0.0);
            std::vector<int> with;
            for (size_t i = 0; i < notes.size(); ++i)
                if (notes[i].accidental != kNoSign) with.push_back ((int) i);
            std::vector<int> order;
            for (size_t a = 0, b = with.size(); a < b;)
            {
                order.push_back (with[--b]);
                if (a < b) order.push_back (with[a++]);
            }
            std::vector<std::vector<int>> columns;
            std::vector<int> columnOf (notes.size(), 0);
            for (int i : order)
            {
                size_t c = 0;
                for (; c < columns.size(); ++c)
                {
                    bool free = true;
                    for (int j : columns[c])
                        if (std::abs (notes[(size_t) i].pitch.position() - notes[(size_t) j].pitch.position()) < 6) free = false;
                    if (free) break;
                }
                if (c == columns.size()) columns.emplace_back();
                columns[c].push_back (i);
                columnOf[(size_t) i] = (int) c;
            }
            leftMost = rightEdge;
            double edge = rightEdge - 0.22 * kSp * scale;
            for (const auto& col : columns)
            {
                double w = 0.0;
                for (int i : col)
                    w = std::max (w, (gx::accidentalWidth (notes[(size_t) i].accidental) + (notes[(size_t) i].cautionary ? 0.9 : 0.0)) * kSp * scale);
                for (int i : col)
                {
                    const auto& n = notes[(size_t) i];
                    const double aw = gx::accidentalWidth (n.accidental) * kSp * scale;
                    x[(size_t) i] = edge - aw - (n.cautionary ? 0.45 * kSp * scale : 0.0);
                }
                edge -= w + 0.12 * kSp * scale;
            }
            leftMost = edge;
            return x;
        }

        Shape shapeOf (const Event& e)
        {
            Shape s;
            if (e.rest)
            {
                const double rw = gx::restWidth (e.value) * kSp;
                s.left = std::min (0.0, (kHead - rw) / 2);
                s.right = std::max (kHead, (kHead + rw) / 2);
                if (e.dots) s.right += 0.4 * kSp + e.dots * 0.5 * kSp;
                return s;
            }
            s.headW = e.value == 1 ? gx::kWholeWidth * kSp : kHead;
            const auto sides = headSides (e);
            double lo = 0.0, hi = s.headW;
            for (int side : sides)
            {
                const double hx = side > 0 ? s.headW - kStem : side < 0 ? -s.headW + kStem : 0.0;
                s.headX.push_back (hx);
                lo = std::min (lo, hx);
                hi = std::max (hi, hx + s.headW);
            }
            double signsLeft = lo;
            s.accX = placeSigns (e.notes, lo, 1.0, signsLeft);
            s.left = signsLeft;
            s.right = hi;
            if (e.dots) { s.dotX = hi + 0.45 * kSp; s.right = s.dotX + e.dots * 0.5 * kSp; }
            if (e.beam[0] == Event::None && e.value >= 8 && e.stemUp) s.right = std::max (s.right, s.headW + 0.9 * kSp);
            for (const auto& n : e.notes)
            {
                if (n.slideIn != 0) s.left = std::min (s.left, lo - 1.7 * kSp);
                if (n.slideOut != 0) s.right = std::max (s.right, hi + 1.7 * kSp);
            }
            if (! e.graces.empty())
            {
                // A small chord of grace notes, left of the signs, with its own signs.
                const double gw = kHead * kGrace;
                const double gx0 = s.left - 0.35 * kSp - 0.75 * kSp - gw;
                s.graceX.assign (e.graces.size(), gx0);
                double gl = gx0;
                s.graceAccX = placeSigns (e.graces, gx0, kGrace, gl);
                s.left = gl;
            }
            return s;
        }

        // Tab text of a note: fret, <12> for a harmonic, x for a dead note, (7) for a bend release or a tied note
        // shown again at the start of a line.
        std::string tabText (const Note& n, bool again)
        {
            std::string t = n.head == Head::Cross ? "x" : std::to_string (n.fret);
            if (n.head == Head::Diamond) t = "<" + t + ">";
            if (n.release || again) t = "(" + t + ")";
            return t;
        }

        // A chord symbol with real sharp and flat signs: "Bb7" is B, a flat sign, 7.
        double chordSymbol (Canvas* c, double x, double y, const std::string& name)
        {
            const double size = 8.6;
            const auto font = PdfWriter::HelveticaBold;
            double at = x;
            std::string run;
            auto flush = [&]
            {
                if (c != nullptr && ! run.empty()) c->text (font, at, y, size, run);
                at += PdfWriter::textWidth (font, run, size);
                run.clear();
            };
            for (size_t i = 0; i < name.size(); ++i)
            {
                const char ch = name[i];
                const bool sign = ch == '#' || (ch == 'b' && i > 0);
                if (! sign) { run += ch; continue; }
                flush();
                const double s = size * 0.3;
                const int a = ch == '#' ? 1 : -1;
                if (c != nullptr)
                {
                    std::string g;
                    gx::accidental (g, a, at + 0.4, y + (a > 0 ? 0.38 : 0.2) * size, s);
                    c->path (g, y, y + size);
                }
                at += gx::accidentalWidth (a) * s + 1.0;
            }
            flush();
            return at - x;
        }
    }

    std::string phraseToSheetMusicPdf (const Phrase& phrase, const Instrument& inst, const TabExportInfo& info, bool withTab)
    {
        Score score = notate (phrase, inst);
        if (! info.chordNames)
            for (auto& bar : score.bars) bar.chords.clear();
        const int bars = (int) score.bars.size();
        const int strings = inst.numStrings();
        const double tg = kTabGap;

        auto key = [] (int b, int v, int e) { return ((long long) b * 4 + v) * 100000 + e; };
        auto refKey = [&] (const Ref& r) { return key (r.bar, r.voice, r.event); };

        // ---- 1. Shapes, columns (one per start time in a bar) and their room
        struct Column
        {
            int tick = 0;
            double left = 0.0, right = kHead;   // room needed around the column x
            double x = 0.0;
        };
        std::map<long long, Shape> shapes;
        std::map<long long, double> voiceShift;   // second-voice heads moved right when they would touch the first
        std::vector<std::vector<Column>> columns ((size_t) bars);
        for (int b = 0; b < bars; ++b)
        {
            const auto& bar = score.bars[(size_t) b];
            std::map<int, Column> byTick;
            for (int v = 0; v < (int) bar.voices.size(); ++v)
                for (int e = 0; e < (int) bar.voices[(size_t) v].events.size(); ++e)
                {
                    const auto& ev = bar.voices[(size_t) v].events[(size_t) e];
                    if (ev.hidden) continue;
                    auto s = shapeOf (ev);
                    if (v == 1 && ! ev.rest)
                        for (const auto& other : bar.voices[0].events)
                            if (other.start == ev.start && ! other.rest)
                            {
                                const int low = other.notes.front().pitch.position(), high = ev.notes.back().pitch.position();
                                if (low - high <= 1)
                                {
                                    const double shift = kHead - kStem;
                                    voiceShift[key (b, v, e)] = shift;
                                    s.right += shift;
                                }
                            }
                    auto& c = byTick[ev.start];
                    c.tick = ev.start;
                    c.left = std::min (c.left, s.left);
                    c.right = std::max (c.right, s.right);
                    if (withTab && ! ev.rest)
                        for (const auto& n : ev.notes)
                        {
                            const double w = PdfWriter::textWidth (PdfWriter::HelveticaBold, tabText (n, false), kTabFont);
                            c.left = std::min (c.left, kHead / 2 - w / 2 - 1.0);
                            c.right = std::max (c.right, kHead / 2 + w / 2 + 1.0);
                            if (n.bend > 0.0 && n.firstPiece) c.right = std::max (c.right, kHead / 2 + (n.releaseLater ? 3.6 : 2.2) * kTabGap);
                        }
                    shapes[key (b, v, e)] = s;
                }
            for (const auto& ch : bar.chords)
                if (byTick.count (ch.tick) == 0) byTick[ch.tick].tick = ch.tick;
            for (auto& [t, c] : byTick) columns[(size_t) b].push_back (c);
        }

        // ---- 2. Spacing: each column gets room by how long it lasts (a quarter about 3.6 staff spaces, each halving
        // about 0.65 of that), never less than its symbols need; whole lines are stretched to the page width.
        auto spaceFor = [] (int ticks) { return kSp * 3.6 * std::pow (std::max (1, ticks) / (double) kBeat, 0.62); };
        auto chordWidth = [&] (int b, int tick)
        {
            for (const auto& ch : score.bars[(size_t) b].chords)
                if (ch.tick == tick) return chordSymbol (nullptr, 0, 0, ch.name) + 0.7 * kSp;
            return 0.0;
        };
        // A key signature, and the room a key change takes (naturals first when the new key has no signs).
        auto sigWidth = [] (int fifths) { return fifths == 0 ? 0.0 : std::abs (fifths) * (fifths > 0 ? 1.1 : 0.95) * kSp + 0.6 * kSp; };
        auto changeWidth = [&] (int b)
        {
            if (b <= 0 || b >= bars || ! score.bars[(size_t) b].keyChange) return 0.0;
            const int before = score.bars[(size_t) b - 1].fifths, now = score.bars[(size_t) b].fifths;
            return (now == 0 ? std::abs (before) * 0.8 * kSp + 0.6 * kSp : 0.0) + sigWidth (now) + 0.4 * kSp;
        };
        const std::string timeTop = std::to_string (score.beatsPerBar), timeBottom = std::to_string (score.beatUnit);
        const double timeSize = 2.95 * kSp;
        const double timeWidth = std::max (PdfWriter::textWidth (PdfWriter::TimesBold, timeTop, timeSize),
                                           PdfWriter::textWidth (PdfWriter::TimesBold, timeBottom, timeSize));
        // A new time signature at the start of a bar (after a key change there): its width, with room around it.
        auto meterWidth = [&] (int b)
        {
            if (b <= 0 || b >= bars || ! score.bars[(size_t) b].meterChange) return 0.0;
            const auto& bar = score.bars[(size_t) b];
            return std::max (PdfWriter::textWidth (PdfWriter::TimesBold, std::to_string (bar.beatsPerBar), timeSize),
                             PdfWriter::textWidth (PdfWriter::TimesBold, std::to_string (bar.beatUnit), timeSize)) + 0.8 * kSp;
        };
        // lineStart: the bar starts a line (a key change is then in the line's own key signature)
        auto barWidth = [&] (int b, double stretch, bool place, double x0, bool lineStart)
        {
            auto& cols = columns[(size_t) b];
            double x = x0 + 1.1 * kSp - cols.front().left + (lineStart ? 0.0 : changeWidth (b)) + meterWidth (b);
            double lastChordX = -1e9, lastChordW = 0.0;
            for (size_t i = 0; i < cols.size(); ++i)
            {
                const double cw = chordWidth (b, cols[i].tick);
                if (cw > 0.0)
                {
                    x = std::max (x, lastChordX + lastChordW);   // chord symbols must not run into each other
                    lastChordX = x;
                    lastChordW = cw;
                }
                if (place) cols[i].x = x;
                const int next = i + 1 < cols.size() ? cols[i + 1].tick : score.bars[(size_t) b].ticks;
                const double minGap = i + 1 < cols.size() ? cols[i].right - cols[i + 1].left + 0.45 * kSp : cols[i].right + 0.9 * kSp;
                x += std::max (minGap, stretch * spaceFor (next - cols[i].tick));
            }
            return x - x0;
        };
        auto headerWidth = [&] (bool first, int bar)
        {
            double w = 0.6 * kSp + gx::kClefWidth * kSp + 0.9 * kSp + sigWidth (score.bars[(size_t) bar].fifths);
            if (first) w += 0.6 * kSp + timeWidth + 0.8 * kSp;
            return w;
        };

        struct System { int first = 0, last = 0; double barsX = 0.0; std::vector<double> barX, barW; };
        std::vector<System> systems;
        {
            const int maxBars = std::max (1, info.barsPerLine);
            int b = 0;
            while (b < bars)
            {
                System s;
                s.first = b;
                // A key change at the start of the next line is announced at the end of this one.
                const double fullWidth = kRight - kLeft - headerWidth (systems.empty(), b);
                double used = 0.0;
                int e = b;
                while (e < bars && e - b < maxBars)
                {
                    const double w = barWidth (e, 1.0, false, 0.0, e == b);
                    if (e > b && used + w + changeWidth (e + 1) > fullWidth) break;
                    used += w;
                    ++e;
                }
                s.last = e;
                const double avail = fullWidth - changeWidth (e);
                // Stretch (or squeeze) to the line; the last line is not stretched when it is short.
                auto total = [&] (double st) { double t = 0.0; for (int k = b; k < e; ++k) t += barWidth (k, st, false, 0.0, k == b); return t; };
                double lo = 0.0, hi = 6.0;
                for (int it = 0; it < 40; ++it)
                {
                    const double mid = (lo + hi) / 2;
                    (total (mid) > avail ? hi : lo) = mid;
                }
                double stretch = lo;
                if (e == bars && used < avail * 0.7) stretch = std::min (stretch, 1.0);
                s.barsX = kLeft + headerWidth (systems.empty(), b);
                double x = s.barsX;
                for (int k = b; k < e; ++k)
                {
                    const double w = barWidth (k, stretch, true, x, k == b);
                    s.barX.push_back (x);
                    s.barW.push_back (w);
                    x += w;
                }
                systems.push_back (s);
                b = e;
            }
        }
        std::vector<int> systemOf ((size_t) bars, 0);
        for (int si = 0; si < (int) systems.size(); ++si)
            for (int b = systems[(size_t) si].first; b < systems[(size_t) si].last; ++b) systemOf[(size_t) b] = si;

        auto barStart = [&] (int b) { const auto& s = systems[(size_t) systemOf[(size_t) b]]; return s.barX[(size_t) (b - s.first)]; };
        auto barEnd = [&] (int b) { const auto& s = systems[(size_t) systemOf[(size_t) b]]; return s.barX[(size_t) (b - s.first)] + s.barW[(size_t) (b - s.first)]; };
        auto columnX = [&] (int b, int tick)
        {
            const auto& cols = columns[(size_t) b];
            if (tick >= score.bars[(size_t) b].ticks) return barEnd (b);
            for (size_t i = 0; i < cols.size(); ++i)
            {
                if (cols[i].tick == tick) return cols[i].x;
                if (cols[i].tick > tick)
                {
                    if (i == 0) return cols[0].x;
                    const double f = (tick - cols[i - 1].tick) / (double) (cols[i].tick - cols[i - 1].tick);
                    return cols[i - 1].x + f * (cols[i].x - cols[i - 1].x);
                }
            }
            const auto& last = cols.back();
            const double f = (tick - last.tick) / (double) (score.bars[(size_t) b].ticks - last.tick);
            return last.x + f * (barEnd (b) - 1.0 * kSp - last.x);
        };

        // ---- 3. Geometry of every event: heads, stems (beams set their length)
        struct Geo
        {
            int system = 0;
            double x = 0.0;                    // column x (+ second-voice shift)
            std::vector<double> headX, headY;
            double headW = kHead;
            bool stem = false, up = true;
            double stemX = 0.0, stemFrom = 0.0, stemTo = 0.0;
            double endX = 0.0;                 // where its time ends
            double top = 0.0, bottom = 0.0;    // heads and stem
        };
        std::map<long long, Geo> geo;
        for (int b = 0; b < bars; ++b)
        {
            const auto& bar = score.bars[(size_t) b];
            for (int v = 0; v < (int) bar.voices.size(); ++v)
            {
                const auto& events = bar.voices[(size_t) v].events;
                for (int e = 0; e < (int) events.size(); ++e)
                {
                    const auto& ev = events[(size_t) e];
                    Geo g;
                    g.system = systemOf[(size_t) b];
                    const auto shift = voiceShift.find (key (b, v, e));
                    g.x = columnX (b, ev.start) + (shift != voiceShift.end() ? shift->second : 0.0);
                    g.endX = columnX (b, ev.start + ev.ticks);
                    if (! ev.rest && ! ev.hidden)
                    {
                        const auto& s = shapes[key (b, v, e)];
                        g.headW = s.headW;
                        for (size_t i = 0; i < ev.notes.size(); ++i)
                        {
                            g.headX.push_back (g.x + s.headX[i]);
                            g.headY.push_back (yOf (ev.notes[i].pitch.position()));
                        }
                        g.up = ev.stemUp;
                        g.stem = ev.value >= 2;
                        const double lowY = g.headY.front(), highY = g.headY.back();
                        g.top = highY + kSp / 2;
                        g.bottom = lowY - kSp / 2;
                        if (g.stem)
                        {
                            const double extra = ev.beam[0] == Event::None ? (ev.value == 16 ? 0.3 : ev.value == 32 ? 1.0 : ev.value == 64 ? 1.85 : 0.0) * kSp : 0.0;
                            if (g.up)
                            {
                                g.stemX = g.x + g.headW - kStem;
                                g.stemFrom = lowY + 0.2 * kSp;
                                g.stemTo = std::max (highY + 3.5 * kSp + extra, yOf (4));
                            }
                            else
                            {
                                g.stemX = g.x;
                                g.stemFrom = highY - 0.2 * kSp;
                                g.stemTo = std::min (lowY - 3.5 * kSp - extra, yOf (4));
                            }
                        }
                    }
                    geo[key (b, v, e)] = g;
                }

                // Beams: a straight line from the first stem to the last, sloping with the notes but at most one
                // staff space, flat when an inner note sticks out; every stem at least 2.5 staff spaces (more with
                // more beams), and reaching the middle line.
                for (int e = 0; e < (int) events.size(); ++e)
                {
                    if (events[(size_t) e].beam[0] != Event::Begin) continue;
                    int z = e;
                    while (z < (int) events.size() && events[(size_t) z].beam[0] != Event::End) ++z;
                    if (z >= (int) events.size()) continue;
                    std::vector<Geo*> gs;
                    int levels = 1;
                    for (int k = e; k <= z; ++k)
                    {
                        gs.push_back (&geo[key (b, v, k)]);
                        const int val = events[(size_t) k].value;
                        levels = std::max (levels, val == 16 ? 2 : val == 32 ? 3 : val == 64 ? 4 : 1);
                    }
                    const bool up = gs.front()->up;
                    auto inner = [&] (const Geo* g) { return up ? g->headY.back() : g->headY.front(); };
                    const double d = up ? 1.0 : -1.0;
                    const double x1 = gs.front()->stemX, x2 = gs.back()->stemX;
                    double rise = (inner (gs.back()) - inner (gs.front()));
                    rise = std::clamp (rise, -kSp, kSp);
                    for (size_t k = 1; k + 1 < gs.size(); ++k)
                        if (d * inner (gs[k]) >= std::max (d * inner (gs.front()), d * inner (gs.back()))) rise = 0.0;
                    const double slope = x2 > x1 ? rise / (x2 - x1) : 0.0;
                    double y1 = inner (gs.front()) + d * 3.5 * kSp;
                    const double minLen = (2.5 + 0.75 * (levels - 1)) * kSp;
                    double need = -1e9;
                    for (auto* g : gs)
                    {
                        const double at = y1 + slope * (g->stemX - x1);
                        const double want = up ? std::max (inner (g) + minLen, yOf (4)) : std::min (inner (g) - minLen, yOf (4));
                        need = std::max (need, d * (want - at));
                    }
                    y1 += d * std::max (need, -0.75 * kSp);
                    for (auto* g : gs) g->stemTo = y1 + slope * (g->stemX - x1);
                }
            }
        }

        // ---- 4. Drawing one system
        std::vector<Canvas> canvases;
        std::vector<double> tabTops ((size_t) systems.size(), 0.0);

        auto tieCurve = [] (Canvas& c, double x1, double x2, double y, bool above)
        {
            const double len = x2 - x1;
            const double h = std::clamp (len * 0.12, 0.35 * kSp, 0.9 * kSp) * (above ? 1.0 : -1.0);
            std::string p;
            gx::curve (p, x1, y, x2, y, h, 0.17 * kSp);
            c.path (p, y, y + h);
        };

        for (int si = 0; si < (int) systems.size(); ++si)
        {
            const auto& sys = systems[(size_t) si];
            Canvas c;
            const bool firstSystem = si == 0;
            struct Box { double x0, x1, y0, y1; };
            std::vector<Box> drawnAbove;   // tuplet numbers, slurs and 8va lines drawn so far (8va lines and marks go over them)
            std::vector<Box> taken;   // where the marks are (over the tab, or over the notes without tab)
            const double lastBar = sys.barX.back() + sys.barW.back();
            const double endX = lastBar + changeWidth (sys.last);   // room for a key change announced at the line end
            static const int sharpPos[7] = { 8, 5, 9, 6, 3, 7, 4 };
            static const int flatPos[7] = { 4, 7, 3, 6, 2, 5, 1 };
            // A key signature from x; with cancel, naturals for the signs of the key before (when going to no signs).
            auto drawKey = [&] (double x, int before, int now, bool cancel)
            {
                std::string g;
                if (cancel && now == 0)
                {
                    for (int i = 0; i < std::abs (before); ++i)
                    {
                        gx::accidental (g, 0, x, yOf (before > 0 ? sharpPos[i] : flatPos[i]), kSp);
                        x += 0.8 * kSp;
                    }
                    x += 0.6 * kSp;
                }
                for (int i = 0; i < std::abs (now); ++i)
                {
                    gx::accidental (g, now > 0 ? 1 : -1, x, yOf (now > 0 ? sharpPos[i] : flatPos[i]), kSp);
                    x += (now > 0 ? 1.1 : 0.95) * kSp;
                }
                c.path (g, 0, 4 * kSp);
                return x;
            };

            // Staff, clef, key signature, time signature
            for (int k = 0; k < 5; ++k) c.line (kLeft, k * kSp, endX, k * kSp, kStaffLine);
            {
                std::string g;
                const double cx = kLeft + 0.6 * kSp;
                gx::trebleClef (g, cx, yOf (2), kSp);
                c.path (g, yOf (2) - 2.7 * kSp, yOf (2) + 4.4 * kSp);
                c.textCentred (PdfWriter::TimesBold, cx + 1.05 * kSp, yOf (2) - 4.1 * kSp, 1.7 * kSp, "8");
                const int lineKey = score.bars[(size_t) sys.first].fifths;
                double x = drawKey (cx + gx::kClefWidth * kSp + 0.9 * kSp, 0, lineKey, false) + (lineKey != 0 ? 0.6 * kSp : 0.0);
                if (firstSystem)
                {
                    x += 0.6 * kSp;
                    c.textCentred (PdfWriter::TimesBold, x + timeWidth / 2, yOf (4) + 0.02 * kSp, timeSize, timeTop);
                    c.textCentred (PdfWriter::TimesBold, x + timeWidth / 2, yOf (0) + 0.02 * kSp, timeSize, timeBottom);
                }
                else
                    c.text (PdfWriter::TimesItalic, kLeft + 0.2 * kSp, 6.0 * kSp, 7.5, std::to_string (score.bars.front().pickup ? sys.first : sys.first + 1));
            }

            // Bar lines (a double line before a key change), and the key changes themselves
            auto barLines = [&] (double y0, double y1)
            {
                for (int b = sys.first; b < sys.last; ++b)
                {
                    const double x = barEnd (b);
                    if (b == bars - 1)
                    {
                        c.rect (x - 0.5 * kSp, y0, 0.5 * kSp, y1 - y0);
                        c.line (x - 0.95 * kSp, y0, x - 0.95 * kSp, y1, kThinBar);
                        continue;
                    }
                    c.line (x - kThinBar / 2, y0, x - kThinBar / 2, y1, kThinBar);
                    if (score.bars[(size_t) b + 1].keyChange) c.line (x - 0.5 * kSp, y0, x - 0.5 * kSp, y1, kThinBar);
                }
            };
            barLines (0.0, 4 * kSp);
            for (int b = sys.first; b <= sys.last && b < bars; ++b)
                if (score.bars[(size_t) b].keyChange && (b > sys.first || b == sys.last))
                    drawKey ((b == sys.last ? lastBar : barStart (b)) + 0.4 * kSp, score.bars[(size_t) b - 1].fifths, score.bars[(size_t) b].fifths, true);
            // New time signatures, at the start of their bar (after a key change in that bar)
            for (int b = sys.first; b < sys.last; ++b)
                if (const double mw = meterWidth (b); mw > 0.0)
                {
                    const auto& bar = score.bars[(size_t) b];
                    const double x = barStart (b) + (b > sys.first ? changeWidth (b) : 0.0) + 0.4 * kSp + (mw - 0.8 * kSp) / 2;
                    c.textCentred (PdfWriter::TimesBold, x, yOf (4) + 0.02 * kSp, timeSize, std::to_string (bar.beatsPerBar));
                    c.textCentred (PdfWriter::TimesBold, x, yOf (0) + 0.02 * kSp, timeSize, std::to_string (bar.beatUnit));
                }

            // Notes, rests, stems, beams
            for (int b = sys.first; b < sys.last; ++b)
            {
                const auto& bar = score.bars[(size_t) b];
                const bool twoVoices = bar.voices.size() > 1;
                for (int v = 0; v < (int) bar.voices.size(); ++v)
                {
                    const auto& events = bar.voices[(size_t) v].events;
                    for (int e = 0; e < (int) events.size(); ++e)
                    {
                        const auto& ev = events[(size_t) e];
                        if (ev.hidden) continue;
                        auto& g = geo[key (b, v, e)];
                        const auto& s = shapes[key (b, v, e)];
                        std::string p;
                        if (ev.rest)
                        {
                            const bool wholeBar = ev.ticks == bar.ticks;
                            const double rw = gx::restWidth (ev.value) * kSp;
                            const double x = wholeBar ? (barStart (b) + barEnd (b)) / 2 - rw / 2 : g.x + (kHead - rw) / 2;
                            double y = yOf (4);
                            if (twoVoices)
                                y += (v == 0 ? 1.0 : -1.0) * (ev.value <= 2 ? (v == 0 ? 1.0 : 2.0) : 2.0) * kSp;
                            gx::rest (p, ev.value, x, y, kSp);
                            c.path (p, y - 2.0 * kSp, y + 1.8 * kSp);
                            for (int d = 0; d < ev.dots; ++d)
                            {
                                std::string dp;
                                gx::dot (dp, x + rw + 0.45 * kSp + d * 0.5 * kSp, y + 0.5 * kSp, 0.2 * kSp);
                                c.path (dp, y, y + kSp);
                            }
                            continue;
                        }

                        // Ledger lines
                        const int lowPos = ev.notes.front().pitch.position(), highPos = ev.notes.back().pitch.position();
                        double hx0 = 1e9, hx1 = -1e9;
                        for (double hx : g.headX) { hx0 = std::min (hx0, hx); hx1 = std::max (hx1, hx + g.headW); }
                        for (int lp = 10; lp <= highPos; lp += 2) c.line (hx0 - 0.35 * kSp, yOf (lp), hx1 + 0.35 * kSp, yOf (lp), kLedger);
                        for (int lp = -2; lp >= lowPos; lp -= 2) c.line (hx0 - 0.35 * kSp, yOf (lp), hx1 + 0.35 * kSp, yOf (lp), kLedger);

                        // Heads, signs, dots
                        std::set<int> dotted;
                        for (size_t i = 0; i < ev.notes.size(); ++i)
                        {
                            const auto& n = ev.notes[i];
                            const double hx = g.headX[i], hy = g.headY[i];
                            if (n.head == Head::Cross) gx::crossHead (p, hx, hy, kSp);
                            else if (n.head == Head::Diamond) gx::diamondHead (p, hx, hy, kSp, ev.value >= 4);
                            else if (ev.value == 1) gx::wholeHead (p, hx, hy, kSp);
                            else if (ev.value == 2) gx::halfHead (p, hx, hy, kSp);
                            else gx::blackHead (p, hx, hy, kSp);
                            if (n.accidental != kNoSign)
                            {
                                const double ax = g.x + s.accX[i];
                                gx::accidental (p, n.accidental, ax, hy, kSp);
                                if (n.cautionary)
                                {
                                    const double aw = gx::accidentalWidth (n.accidental) * kSp;
                                    gx::curve (p, ax - 0.12 * kSp, hy - 1.1 * kSp, ax - 0.12 * kSp, hy + 1.1 * kSp, 0.32 * kSp, 0.1 * kSp);
                                    gx::curve (p, ax + aw + 0.12 * kSp, hy + 1.1 * kSp, ax + aw + 0.12 * kSp, hy - 1.1 * kSp, 0.32 * kSp, 0.1 * kSp);
                                }
                            }
                            if (ev.dots > 0)
                            {
                                const int pos = n.pitch.position();
                                const int dotPos = pos % 2 == 0 ? pos + (twoVoices && v == 1 ? -1 : 1) : pos;
                                if (dotted.insert (dotPos).second)
                                    for (int d = 0; d < ev.dots; ++d)
                                        gx::dot (p, g.x + s.dotX + d * 0.5 * kSp, yOf (dotPos), 0.2 * kSp);
                            }
                        }
                        c.path (p, g.bottom, g.top);

                        // Stem and flags
                        if (g.stem)
                        {
                            c.rect (g.stemX, std::min (g.stemFrom, g.stemTo), kStem, std::abs (g.stemTo - g.stemFrom));
                            if (ev.beam[0] == Event::None && ev.value >= 8)
                            {
                                std::string f;
                                gx::flags (f, ev.value == 8 ? 1 : ev.value == 16 ? 2 : ev.value == 32 ? 3 : 4, g.up, g.stemX, g.stemTo, kSp);
                                c.path (f, g.stemTo - 3.5 * kSp, g.stemTo + 3.5 * kSp);
                            }
                        }

                        // Tremolo picking: slashes across the stem; with the flags / beams they make the picking speed's
                        // note value (8th triplets are drawn like 8ths, 16th triplets like 16ths).
                        int tremolo = 0;
                        for (const auto& n : ev.notes) if (n.source != nullptr) tremolo = std::max (tremolo, n.source->tremolo);
                        if (tremolo > 0)
                        {
                            auto strokes = [] (int value) { int count = 0; for (int x = 8; x <= value; x *= 2) ++count; return count; };
                            const int pickValue = tremolo <= 3 ? 8 : tremolo <= 6 ? 16 : tremolo <= 8 ? 32 : 64;
                            const int slashes = strokes (pickValue) - strokes (ev.value);
                            const double sx = g.stem ? g.stemX + kStem / 2 : g.x + g.headW / 2;
                            const double mid = g.stem ? (g.stemFrom + g.stemTo) / 2 : g.top + 1.2 * kSp + (slashes - 1) * 0.4 * kSp;
                            const double w = 0.6 * kSp, rise = 0.3 * kSp, thick = 0.3 * kSp;
                            for (int k = 0; k < slashes; ++k)
                            {
                                const double y = mid + (k - (slashes - 1) / 2.0) * 0.8 * kSp;
                                std::string sp = num (sx - w) + " " + num (y - rise) + " m " + num (sx + w) + " " + num (y + rise) + " l "
                                               + num (sx + w) + " " + num (y + rise + thick) + " l " + num (sx - w) + " " + num (y - rise + thick) + " l h f\n";
                                c.path (sp, y - rise, y + rise + thick);
                            }
                        }

                        // Grace notes (bends): small, stem up (down in the second voice), a flag and a slash, slurred
                        // to the main note.
                        if (! ev.graces.empty())
                        {
                            const double gs = kSp * kGrace, gw = kHead * kGrace;
                            const bool up = ! (twoVoices && v == 1);
                            const double gx0 = g.x + s.graceX.front();
                            double low = 1e9, high = -1e9;
                            std::string gp;
                            for (size_t i = 0; i < ev.graces.size(); ++i)
                            {
                                const auto& n = ev.graces[i];
                                const double gy = yOf (n.pitch.position());
                                low = std::min (low, gy);
                                high = std::max (high, gy);
                                gx::blackHead (gp, gx0, gy, gs);
                                if (n.accidental != kNoSign) gx::accidental (gp, n.accidental, g.x + s.graceAccX[i], gy, gs);
                                for (int lp = 10; lp <= n.pitch.position(); lp += 2) c.line (gx0 - 0.25 * kSp, yOf (lp), gx0 + gw + 0.25 * kSp, yOf (lp), kLedger);
                                for (int lp = -2; lp >= n.pitch.position(); lp -= 2) c.line (gx0 - 0.25 * kSp, yOf (lp), gx0 + gw + 0.25 * kSp, yOf (lp), kLedger);
                            }
                            const double sx = up ? gx0 + gw - kStem * kGrace : gx0;
                            const double from = up ? low + 0.15 * kSp : high - 0.15 * kSp;
                            const double to = up ? high + 2.6 * kSp : low - 2.6 * kSp;
                            c.rect (sx, std::min (from, to), kStem * 0.8, std::abs (to - from));
                            gx::flags (gp, 1, up, sx, to, gs);
                            c.path (gp, low - kSp, high + kSp);
                            const double d = up ? 1.0 : -1.0;
                            c.line (sx - 0.55 * kSp, to - d * 1.75 * kSp, sx + 0.9 * kSp, to - d * 0.75 * kSp, 0.11 * kSp);
                            // the slur from the grace note to the main note, on the side away from the grace stem
                            const double y0 = (up ? low : high) - d * 0.55 * kSp;
                            const double y1 = (up ? g.headY.front() : g.headY.back()) - d * 0.55 * kSp;
                            std::string sl;
                            gx::curve (sl, gx0 + gw * 0.5, y0, g.headX.front() + g.headW * 0.4, y1, -d * 0.4 * kSp, 0.13 * kSp);
                            c.path (sl, std::min (y0, y1) - kSp, std::max (y0, y1) + kSp);
                        }

                        // Slides into and out of the note
                        for (size_t i = 0; i < ev.notes.size(); ++i)
                        {
                            const auto& n = ev.notes[i];
                            const double hy = g.headY[i];
                            if (n.slideIn != 0)
                            {
                                const double x1 = std::min (g.headX[i], g.x + s.accX[i]) - 0.3 * kSp;
                                c.line (x1 - 1.4 * kSp, hy + n.slideIn * 0.9 * kSp, x1, hy, 0.13 * kSp);
                            }
                            if (n.slideOut != 0)
                            {
                                const double x0 = g.headX[i] + g.headW + 0.3 * kSp;
                                c.line (x0, hy, x0 + 1.4 * kSp, hy + n.slideOut * 0.9 * kSp, 0.13 * kSp);
                            }
                        }
                    }

                    // Beams
                    for (int e = 0; e < (int) events.size(); ++e)
                    {
                        if (events[(size_t) e].beam[0] != Event::Begin) continue;
                        int z = e;
                        while (z < (int) events.size() && events[(size_t) z].beam[0] != Event::End) ++z;
                        if (z >= (int) events.size()) continue;
                        const auto& ga = geo[key (b, v, e)];
                        const auto& gz = geo[key (b, v, z)];
                        const double x1 = ga.stemX, x2 = gz.stemX + kStem;
                        const double slope = (x2 - kStem) > x1 ? (gz.stemTo - ga.stemTo) / (x2 - kStem - x1) : 0.0;
                        const double d = ga.up ? -1.0 : 1.0;   // towards the heads
                        const double thick = 0.5 * kSp;
                        auto beamAt = [&] (double from, double to, int level)
                        {
                            const double off = d * level * 0.75 * kSp;
                            const double ya = ga.stemTo + slope * (from - x1) + off, yb = ga.stemTo + slope * (to - x1) + off;
                            std::string bp = num (from) + " " + num (ya) + " m " + num (to) + " " + num (yb) + " l " + num (to) + " "
                                           + num (yb + d * thick) + " l " + num (from) + " " + num (ya + d * thick) + " l h f\n";
                            c.path (bp, std::min (ya, yb + d * thick), std::max (ya, yb + d * thick));
                        };
                        beamAt (x1, x2, 0);
                        for (int level = 1; level < 4; ++level)
                            for (int k = e; k <= z; ++k)
                            {
                                const auto beam = events[(size_t) k].beam[level];
                                const auto& gk = geo[key (b, v, k)];
                                if (beam == Event::Begin)
                                {
                                    int m = k + 1;
                                    while (m <= z && events[(size_t) m].beam[level] != Event::End) ++m;
                                    if (m <= z) beamAt (gk.stemX, geo[key (b, v, m)].stemX + kStem, level);
                                }
                                else if (beam == Event::HookForward) beamAt (gk.stemX, gk.stemX + 1.1 * kSp, level);
                                else if (beam == Event::HookBack) beamAt (gk.stemX + kStem - 1.1 * kSp, gk.stemX + kStem, level);
                            }
                    }

                    // Tuplets: the number on the stem side; a bracket unless the notes are exactly one beam group. Groups
                    // inside groups first (nearest the notes, always with a bracket), each outer one above those in it.
                    int deepest = 0;
                    for (const auto& ev : events) deepest = std::max (deepest, (int) ev.innerTuplets.size());
                    std::vector<std::pair<double, double>> tupletEdges;   // x span of each drawn bracket, packed as (xa, xz)
                    std::vector<double> tupletYs;                         // and its outer edge (y)
                    for (int level = deepest; level >= 0; --level)
                    for (int e = 0; e < (int) events.size(); ++e)
                    {
                        auto starts = [level] (const Event& ev)
                        {
                            return level == 0 ? ev.tupletStart : (int) ev.innerTuplets.size() >= level && ev.innerTuplets[(size_t) level - 1].start;
                        };
                        auto stops = [level] (const Event& ev)
                        {
                            return level == 0 ? ev.tupletStop : (int) ev.innerTuplets.size() >= level && ev.innerTuplets[(size_t) level - 1].stop;
                        };
                        if (! starts (events[(size_t) e])) continue;
                        int z = e;
                        while (z < (int) events.size() && ! stops (events[(size_t) z])) ++z;
                        if (z >= (int) events.size()) continue;
                        bool oneBeam = level == 0 && events[(size_t) e].beam[0] == Event::Begin && events[(size_t) z].beam[0] == Event::End;
                        int ups = 0, downs = 0;
                        for (int k = e; k <= z; ++k)
                        {
                            const auto& ev = events[(size_t) k];
                            if (ev.rest) { oneBeam = false; continue; }
                            (ev.stemUp ? ups : downs)++;
                            if (k > e && k < z && (ev.beam[0] == Event::Begin || ev.beam[0] == Event::End)) oneBeam = false;
                        }
                        const bool above = twoVoices ? v == 0 : ups >= downs;
                        const double d = above ? 1.0 : -1.0;
                        double edge = above ? 4.0 * kSp : 0.0;
                        double xa = geo[key (b, v, e)].x, xz = geo[key (b, v, z)].x + kHead;
                        for (int k = e; k <= z; ++k)
                        {
                            const auto& gk = geo[key (b, v, k)];
                            if (events[(size_t) k].rest) continue;
                            const double ext = gk.stem && gk.up == above ? gk.stemTo : (above ? gk.top : gk.bottom);
                            edge = above ? std::max (edge, ext) : std::min (edge, ext);
                            if (gk.stem && gk.up == above) { xa = std::min (xa, gk.stemX); xz = std::max (xz, gk.stemX + kStem); }
                        }
                        // Above the brackets of the groups inside it.
                        for (size_t k = 0; k < tupletEdges.size(); ++k)
                            if (tupletEdges[k].first < xz && xa < tupletEdges[k].second)
                                edge = above ? std::max (edge, tupletYs[k]) : std::min (edge, tupletYs[k]);
                        const double y = edge + d * 0.8 * kSp;
                        // "7" when it is the usual ratio (7 in the time of 4); "5:3", "2:3" when it is not.
                        const int tn = level == 0 ? events[(size_t) e].tuplet : events[(size_t) e].innerTuplets[(size_t) level - 1].n;
                        const int tm = level == 0 ? events[(size_t) e].tupletNormal : events[(size_t) e].innerTuplets[(size_t) level - 1].normal;
                        int usual = 1;
                        while (usual * 2 < tn) usual *= 2;
                        const std::string label = std::to_string (tn) + (tm > 0 && tm != usual ? ":" + std::to_string (tm) : std::string());
                        const double size = 1.9 * kSp;
                        const double mid = (xa + xz) / 2;
                        const double ty = above ? y + 0.1 * kSp : y - 0.75 * size;
                        c.textCentred (PdfWriter::TimesBoldItalic, mid, ty, size, label);
                        drawnAbove.push_back ({ xa, xz, ty - 0.3 * size, ty + 0.8 * size });
                        tupletEdges.push_back ({ xa, xz });
                        tupletYs.push_back (above ? ty + 0.75 * size : ty - 0.3 * size);
                        if (! oneBeam)
                        {
                            const double tw = PdfWriter::textWidth (PdfWriter::TimesBoldItalic, label, size) / 2 + 0.4 * kSp;
                            const double by = above ? y + 0.55 * kSp : y - 0.25 * kSp;
                            c.line (xa, by - d * 0.6 * kSp, xa, by, 0.1 * kSp);
                            c.line (xa, by, mid - tw, by, 0.1 * kSp);
                            c.line (mid + tw, by, xz, by, 0.1 * kSp);
                            c.line (xz, by, xz, by - d * 0.6 * kSp, 0.1 * kSp);
                        }
                    }
                }
            }

            // Ties: from each tied note to its next piece, away from the stem (in a chord: upper notes up, lower down).
            for (int b = sys.first; b < sys.last; ++b)
            {
                const auto& bar = score.bars[(size_t) b];
                const bool twoVoices = bar.voices.size() > 1;
                for (int v = 0; v < (int) bar.voices.size(); ++v)
                    for (int e = 0; e < (int) bar.voices[(size_t) v].events.size(); ++e)
                    {
                        const auto& ev = bar.voices[(size_t) v].events[(size_t) e];
                        const auto& g = geo[key (b, v, e)];
                        const Ref next = score.nextEvent ({ b, v, e, -1 });
                        for (size_t i = 0; i < ev.notes.size(); ++i)
                        {
                            const auto& n = ev.notes[i];
                            const bool above = twoVoices ? v == 0
                                             : ev.notes.size() == 1 ? ! ev.stemUp
                                             : (i * 2 + 1 > ev.notes.size() || (i * 2 + 1 == ev.notes.size() && ! ev.stemUp));
                            const double dy = (above ? 0.5 : -0.5) * kSp;
                            if (n.tieStart && next.valid())
                            {
                                const auto& ne = score.event (next);
                                const auto& ng = geo[refKey (next)];
                                size_t j = 0;
                                while (j < ne.notes.size() && ne.notes[j].id != n.id) ++j;
                                if (j == ne.notes.size()) continue;
                                const double x1 = g.headX[i] + g.headW + 0.1 * kSp;
                                if (ng.system == si)
                                    tieCurve (c, x1, ng.headX[j] - 0.1 * kSp, g.headY[i] + dy, above);
                                else
                                    tieCurve (c, x1, endX + 0.3 * kSp, g.headY[i] + dy, above);
                            }
                            if (n.tieStop && b == sys.first && e == 0)
                                tieCurve (c, sys.barsX - 0.8 * kSp, g.headX[i] - 0.1 * kSp, g.headY[i] + dy, above);
                        }
                    }
            }

            // Slurs (legato runs), slide lines; H and P letters by the slur when there is no tab.
            struct DrawnSlur { double x1, y1, x2, y2, bulge; };
            std::vector<DrawnSlur> drawnSlurs;
            for (const auto& sp : score.spans)
            {
                if (sp.kind != Span::Slur && sp.kind != Span::SlideLine) continue;
                const auto& ga = geo[refKey (sp.from)];
                const auto& gz = geo[refKey (sp.to)];
                if (ga.system > si || gz.system < si) continue;
                const auto& ea = score.event (sp.from);
                const auto& ez = score.event (sp.to);
                const int na = std::max (0, sp.from.note), nz = std::max (0, sp.to.note);
                if (sp.kind == Span::SlideLine)
                {
                    if (ga.system != si || gz.system != si) continue;
                    const double x1 = ga.headX[(size_t) na] + ga.headW + 0.3 * kSp;
                    double x2 = gz.headX[(size_t) nz] - 0.3 * kSp;
                    if (ez.notes[(size_t) nz].accidental != kNoSign) x2 = gz.x + shapes[refKey (sp.to)].accX[(size_t) nz] - 0.2 * kSp;
                    c.line (x1, ga.headY[(size_t) na], std::max (x1 + kSp, x2), gz.headY[(size_t) nz], 0.13 * kSp);
                    continue;
                }
                const bool twoVoices = score.bars[(size_t) sp.from.bar].voices.size() > 1;
                const bool above = twoVoices ? sp.from.voice == 0 : ! (ea.stemUp && ez.stemUp);
                const double d = above ? 1.0 : -1.0;
                auto end = [&] (const Geo& g, int i)
                {
                    const bool stemSide = g.stem && g.up == above;
                    return std::make_pair (g.headX[(size_t) i] + g.headW * 0.5 + (stemSide ? 0.3 * kSp * d : 0.0),
                                           stemSide ? g.stemTo + d * 0.5 * kSp : g.headY[(size_t) i] + d * 0.75 * kSp);
                };
                auto [x1, y1] = ga.system == si ? end (ga, na) : std::make_pair (sys.barsX - 0.5 * kSp, gz.headY[(size_t) nz] + d * 1.2 * kSp);
                auto [x2, y2] = gz.system == si ? end (gz, nz) : std::make_pair (endX + 0.3 * kSp, ga.headY[(size_t) na] + d * 1.2 * kSp);
                // High enough to clear the notes in between.
                double bulge = std::clamp ((x2 - x1) * 0.08, 0.6 * kSp, 2.0 * kSp);
                for (const auto& [k, g] : geo)
                {
                    if (g.system != si || g.headY.empty() || g.x <= x1 + 0.5 || g.x >= x2 - 0.5) continue;
                    const double t = (g.x + kHead / 2 - x1) / (x2 - x1);
                    const double lineY = y1 + (y2 - y1) * t;
                    const double obstacle = above ? std::max (g.top, g.stem && g.up ? g.stemTo : g.top) + 0.4 * kSp
                                                  : std::min (g.bottom, g.stem && ! g.up ? g.stemTo : g.bottom) - 0.4 * kSp;
                    const double needed = d * (obstacle - lineY) / std::max (0.15, 4 * t * (1 - t));
                    bulge = std::max (bulge, std::min (needed, 4.0 * kSp));
                }
                std::string p;
                gx::curve (p, x1, y1, x2, y2, d * bulge, 0.2 * kSp);
                c.path (p, std::min (y1, y2) - bulge, std::max (y1, y2) + bulge);
                drawnSlurs.push_back ({ x1, y1, x2, y2, d * bulge });
                drawnAbove.push_back ({ x1, x2, std::min (y1, y2) - 0.3 * kSp, std::max (y1, y2) + std::max (0.0, d * bulge) + 0.3 * kSp });
            }

            // ---- Above the staff: 8va lines, then chord symbols and the tempo
            auto spanX = [&] (const Span& sp, double& x0, double& x1, bool& startsHere, bool& endsHere)
            {
                const auto& ga = geo[refKey (sp.from)];
                const auto& gz = geo[refKey (sp.to)];
                if (ga.system > si || gz.system < si) return false;
                startsHere = ga.system == si;
                endsHere = gz.system == si;
                x0 = startsHere ? ga.x : sys.barsX;
                x1 = endsHere ? std::max (gz.endX - 0.6 * kSp, gz.x + kHead) : endX;
                return true;
            };
            for (const auto& sp : score.spans)
            {
                if (sp.kind != Span::Octave) continue;
                double x0, x1;
                bool starts, ends;
                if (! spanX (sp, x0, x1, starts, ends)) continue;
                double top = 4 * kSp;
                for (const auto& [k, g] : geo)
                    if (g.system == si && g.x >= x0 - 1 && g.x <= x1 + 1 && ! g.headY.empty())
                        top = std::max (top, g.stem && g.up ? g.stemTo : g.top);
                for (const auto& b : drawnAbove)
                    if (b.x0 < x1 && b.x1 > x0) top = std::max (top, b.y1);
                const double y = top + 1.4 * kSp;
                const std::string label = starts ? "8va" : "(8va)";
                c.text (PdfWriter::TimesBoldItalic, x0, y, 9.0, label);
                const double tx = x0 + PdfWriter::textWidth (PdfWriter::TimesBoldItalic, label, 9.0) + 1.5;
                c.dashed (tx, x1, y + 3.0, 0.6);
                if (ends) c.line (x1, y + 3.0, x1, y - 2.0, 0.6);
                drawnAbove.push_back ({ x0, x1, y - 2.5, y + 9.0 });
            }

            // Guitar marks, each put as low as it fits (like a skyline): above the tab staff, or above the notes when
            // there is no tab. H / P arcs (tab only), vibrato, palm mute, let ring, harmonics, taps, and without tab the
            // bend sizes; then H / P letters by the slurs.
            auto place = [&] (double x0, double x1, double h, double from)
            {
                double y = from;
                for (bool moved = true; moved;)
                {
                    moved = false;
                    for (const auto& b : taken)
                        if (x0 < b.x1 && x1 > b.x0 && y < b.y1 && y + h > b.y0) { y = b.y1; moved = true; }
                }
                taken.push_back ({ x0, x1, y, y + h });
                return y;
            };
            struct Mark { double x0, x1, h; std::function<void (double)> draw; double y = 0.0; };
            std::vector<Mark> marks;
            auto tabX = [&] (const Ref& r) { return columnX (r.bar, score.event (r).start) + kHead / 2; };

            if (withTab)
                for (const auto& sp : score.spans)
                {
                    if (sp.kind != Span::Legato || geo[refKey (sp.from)].system != si || geo[refKey (sp.to)].system != si) continue;
                    const double ax = tabX (sp.from), zx = tabX (sp.to);
                    const std::string label = sp.label;
                    marks.push_back ({ ax + 2.0, zx - 2.0, 1.3 * tg, [&c, ax, zx, label, tg] (double y)
                    {
                        std::string a;
                        gx::curve (a, ax, y + 0.1 * tg, zx, y + 0.1 * tg, 0.4 * tg, 0.09 * tg);
                        c.path (a, y, y + 0.5 * tg);
                        c.textCentred (PdfWriter::HelveticaBold, (ax + zx) / 2, y + 0.62 * tg, 6.6, label);
                    } });
                }
            for (const auto& sp : score.spans)
            {
                if (sp.kind != Span::Vibrato) continue;
                double x0, x1;
                bool starts, ends;
                if (! spanX (sp, x0, x1, starts, ends)) continue;
                const double from = x0 + (starts ? 0.3 * kSp : 0.0);
                marks.push_back ({ from, std::max (x1, from + 3.0), 0.75 * tg, [&c, from, x1, tg] (double y) { c.wavy (from, x1, y + 0.35 * tg); } });
            }
            static const std::pair<Span::Kind, const char*> textKinds[] = { { Span::PalmMute, "P.M." }, { Span::LetRing, "let ring" },
                                                                             { Span::Harmonic, "N.H." }, { Span::PinchHarmonic, "P.H." },
                                                                             { Span::Letter, "T" } };
            for (const auto& [kind, text] : textKinds)
                for (const auto& sp : score.spans)
                {
                    if (sp.kind != kind) continue;
                    double x0, x1;
                    bool starts, ends;
                    if (! spanX (sp, x0, x1, starts, ends)) continue;
                    const bool dashes = kind == Span::PalmMute || kind == Span::LetRing;
                    const Font font = kind == Span::LetRing ? PdfWriter::TimesItalic : PdfWriter::HelveticaBold;
                    const double size = kind == Span::LetRing ? 8.6 : 7.0;
                    const std::string label = starts ? (sp.label.empty() ? std::string (text) : sp.label) : "";
                    const double tw = label.empty() ? 0.0 : PdfWriter::textWidth (font, label, size) + 1.5;
                    const bool oneNote = sp.from.bar == sp.to.bar && sp.from.voice == sp.to.voice && sp.from.event == sp.to.event;
                    const bool line = dashes ? x1 - x0 - tw > 4.0 : ! oneNote && x1 - x0 - tw > 6.0;
                    const bool hook = line && ends && dashes;
                    marks.push_back ({ x0, std::max (x1, x0 + tw), 1.15 * tg, [&c, x0, x1, tw, label, font, size, line, hook, tg] (double y)
                    {
                        const double base = y + 0.2 * tg;
                        if (! label.empty()) c.text (font, x0, base, size, label);
                        if (line) c.dashed (x0 + tw, x1, base + 2.2, 0.6);
                        if (hook) c.line (x1, base + 2.2, x1, base - 1.5, 0.6);
                    } });
                }

            // Accents: >
            for (int b = sys.first; b < sys.last; ++b)
                for (const auto& voice : score.bars[(size_t) b].voices)
                    for (const auto& ev : voice.events)
                    {
                        if (std::none_of (ev.notes.begin(), ev.notes.end(), [] (const auto& n) { return n.firstPiece && n.source != nullptr && n.source->accent; })) continue;
                        const double x = columnX (b, ev.start) + kHead / 2;
                        marks.push_back ({ x - 0.7 * kSp, x + 0.7 * kSp, 0.9 * kSp + 2.5, [&c, x] (double y)
                        {
                            const double w = 0.65 * kSp, y0 = y + 1.2, y1 = y0 + 0.9 * kSp;
                            c.line (x - w, y1, x + w, (y0 + y1) / 2, 0.7);
                            c.line (x + w, (y0 + y1) / 2, x - w, y0, 0.7);
                        } });
                    }

            // Pick strokes: a down stroke is an open square (like a bracket), an up stroke a V.
            for (int b = sys.first; b < sys.last; ++b)
                for (const auto& voice : score.bars[(size_t) b].voices)
                    for (const auto& ev : voice.events)
                    {
                        int pick = 0;
                        for (const auto& n : ev.notes)
                            if (n.firstPiece && n.source != nullptr && n.source->pick != 0) pick = n.source->pick;
                        if (pick == 0) continue;
                        const double x = columnX (b, ev.start) + kHead / 2;
                        marks.push_back ({ x - 0.7 * kSp, x + 0.7 * kSp, 1.25 * kSp + 2.5, [&c, x, pick] (double y)
                        {
                            const double w = 0.55 * kSp, h = 1.0 * kSp, y0 = y + 1.2;
                            if (pick == 1)
                            {
                                c.rect (x - w, y0 + h - 0.3 * kSp, 2 * w, 0.3 * kSp);
                                c.rect (x - w, y0, 0.13 * kSp, h);
                                c.rect (x + w - 0.13 * kSp, y0, 0.13 * kSp, h);
                            }
                            else
                            {
                                c.line (x - 0.8 * w, y0 + 1.15 * h, x, y0, 0.12 * kSp);
                                c.line (x, y0, x + 0.8 * w, y0 + 1.15 * h, 0.12 * kSp);
                            }
                        } });
                    }

            if (! withTab)
            {
                for (int b = sys.first; b < sys.last; ++b)
                    for (int v = 0; v < (int) score.bars[(size_t) b].voices.size(); ++v)
                        for (int e = 0; e < (int) score.bars[(size_t) b].voices[(size_t) v].events.size(); ++e)
                            for (const auto& n : score.bars[(size_t) b].voices[(size_t) v].events[(size_t) e].notes)
                                if (n.bend > 0.0 && n.firstPiece)
                                {
                                    const double x = geo[key (b, v, e)].x + kHead / 2;
                                    const std::string label = (n.preBend ? "pre " : "") + bendLabel (n.bend) + (n.releaseLater ? " + rel." : "");
                                    const double w = PdfWriter::textWidth (PdfWriter::Helvetica, label, 7.0);
                                    marks.push_back ({ x - w / 2, x + w / 2, 1.1 * tg, [&c, x, label, tg] (double y)
                                    {
                                        c.textCentred (PdfWriter::Helvetica, x, y + 0.2 * tg, 7.0, label);
                                    } });
                                }
                // Above the notes: start from what the notes, stems, beams and slurs take.
                for (const auto& [k, g] : geo)
                    if (g.system == si && ! g.headY.empty())
                        taken.push_back ({ g.x - 0.3 * kSp, g.x + g.headW + 0.3 * kSp, g.bottom,
                                           std::max (g.top, g.stem ? std::max (g.stemTo, g.stemFrom) : g.top) + 0.3 * kSp });
                taken.insert (taken.end(), drawnAbove.begin(), drawnAbove.end());
                for (auto& m : marks) m.draw (place (m.x0, m.x1, m.h, 4.6 * kSp));

                for (const auto& sp : score.spans)
                {
                    if (sp.kind != Span::Legato) continue;
                    const auto& ga = geo[refKey (sp.from)];
                    const auto& gz = geo[refKey (sp.to)];
                    if (ga.system != si || gz.system != si) continue;
                    const double mid = (ga.x + gz.x + kHead) / 2;
                    for (const auto& s : drawnSlurs)
                        if (mid > s.x1 && mid < s.x2)
                        {
                            const double t = (mid - s.x1) / (s.x2 - s.x1);
                            const double sy = s.y1 + (s.y2 - s.y1) * t + s.bulge * 4 * t * (1 - t);
                            c.textCentred (PdfWriter::HelveticaBold, mid, s.bulge > 0 ? sy + 0.6 * kSp : sy - 0.6 * kSp - 6.0, 6.6, sp.label);
                            break;
                        }
                }
            }

            const auto& chordsAbove = [&]
            {
                double top = c.top + 1.1 * kSp;
                bool any = false;
                for (int b = sys.first; b < sys.last; ++b)
                    any = any || ! score.bars[(size_t) b].chords.empty();
                if (any)
                {
                    const double y = std::max (top, 5.6 * kSp);
                    for (int b = sys.first; b < sys.last; ++b)
                        for (const auto& ch : score.bars[(size_t) b].chords)
                            chordSymbol (&c, columnX (b, ch.tick), y, ch.name);
                    top = y + 10.0;
                }
                if (firstSystem)
                {
                    // Tempo: a quarter note = bpm, over the start of the line.
                    const double y = std::max (top + 2.0, 6.0 * kSp);
                    const double x = sys.barsX - 2.6 * kSp;
                    std::string q;
                    const double s = kSp * 0.8;
                    gx::blackHead (q, x, y + 0.5 * s, s);
                    c.path (q, y, y + 4 * s);
                    c.rect (x + gx::kHeadWidth * s - gx::kStemWidth * s, y + 0.6 * s, gx::kStemWidth * s, 3.0 * s);
                    c.text (PdfWriter::TimesBold, x + gx::kHeadWidth * s + 2.5, y, 9.5, "= " + std::to_string ((int) std::lround (info.bpm)));
                }
                // Tempo changes: the same mark over the start of their bar.
                for (const auto& t : phrase.tempos)
                    if (t.bar >= sys.first && t.bar < sys.last)
                    {
                        const double y = std::max (top + 2.0, 6.0 * kSp);
                        const double x = barStart (t.bar) + 0.6 * kSp;
                        std::string q;
                        const double s = kSp * 0.8;
                        gx::blackHead (q, x, y + 0.5 * s, s);
                        c.path (q, y, y + 4 * s);
                        c.rect (x + gx::kHeadWidth * s - gx::kStemWidth * s, y + 0.6 * s, gx::kStemWidth * s, 3.0 * s);
                        c.text (PdfWriter::TimesBold, x + gx::kHeadWidth * s + 2.5, y, 9.5, "= " + std::to_string ((int) std::lround (t.bpm)));
                    }
            };
            chordsAbove();

            // ---- The tab staff
            if (withTab)
            {
                // The marks above the tab: bends at a fixed height, the rest as low as they fit; then the staff, under
                // the notation with room for them.
                for (int b = sys.first; b < sys.last; ++b)
                    for (const auto& voice : score.bars[(size_t) b].voices)
                        for (const auto& ev : voice.events)
                            for (const auto& n : ev.notes)
                            {
                                const double cx = columnX (b, ev.start) + kHead / 2;
                                if (n.bend > 0.0 && n.firstPiece) taken.push_back ({ cx - 3.0, cx + (n.releaseLater ? 3.6 : 2.0) * tg + 6.0, 0.0, 2.8 * tg });
                                if (n.release && n.firstPiece) taken.push_back ({ cx - 2.2 * tg, cx, 0.0, 2.8 * tg });
                            }
                for (auto& m : marks) m.y = place (m.x0, m.x1, m.h, 0.4 * tg);
                double lanes = 0.0;
                for (const auto& b : taken) lanes = std::max (lanes, b.y1);
                const double gapTop = std::min (c.bottom - 1.0 * kSp, -2.0 * kSp);
                const double tabTop = std::min (gapTop - lanes - (lanes > 0 ? 0.3 * tg : 0.9 * tg), -4.5 * kSp);
                const double tabBottom = tabTop - (strings - 1) * tg;
                tabTops[(size_t) si] = tabTop;
                auto lineY = [&] (int s) { return tabTop - s * tg; };

                for (int s = 0; s < strings; ++s) c.line (kLeft, lineY (s), lastBar, lineY (s), 0.11 * kSp);
                const double letter = std::min (1.25 * tg, 10.0);
                const double midY = (tabTop + tabBottom) / 2;
                c.textCentred (PdfWriter::HelveticaBold, kLeft + 1.6 * kSp, midY + 0.95 * letter, letter, "T");
                c.textCentred (PdfWriter::HelveticaBold, kLeft + 1.6 * kSp, midY - 0.36 * letter, letter, "A");
                c.textCentred (PdfWriter::HelveticaBold, kLeft + 1.6 * kSp, midY - 1.67 * letter, letter, "B");
                c.line (kLeft, 4 * kSp, kLeft, tabBottom, kThinBar);   // the line that joins the two staves
                barLines (tabBottom, tabTop);

                // Fret numbers (a tied note only at the start of a line, in brackets)
                std::map<long long, std::vector<std::pair<double, double>>> numberAt;   // event -> (x centre, half width) per note
                for (int b = sys.first; b < sys.last; ++b)
                {
                    const auto& bar = score.bars[(size_t) b];
                    for (int v = 0; v < (int) bar.voices.size(); ++v)
                        for (int e = 0; e < (int) bar.voices[(size_t) v].events.size(); ++e)
                        {
                            const auto& ev = bar.voices[(size_t) v].events[(size_t) e];
                            if (ev.rest) continue;
                            auto& list = numberAt[key (b, v, e)];
                            const double cx = columnX (b, ev.start) + kHead / 2;
                            for (const auto& n : ev.notes)
                            {
                                const bool again = n.tieStop && b == sys.first && e == 0;
                                const std::string t = tabText (n, again);
                                const double w = PdfWriter::textWidth (PdfWriter::HelveticaBold, t, kTabFont);
                                list.push_back ({ cx, w / 2 });
                                if (n.tieStop && ! again) continue;
                                if (n.string < 0 || n.string >= strings) continue;
                                const double y = lineY (n.string);
                                c.white (cx - w / 2 - 0.6, y - kTabFont * 0.42, w + 1.2, kTabFont * 0.84);
                                c.text (PdfWriter::HelveticaBold, cx - w / 2, y - kTabFont * 0.36, kTabFont, t);
                            }
                        }
                }

                // Bends: an arrow from the number up over the staff with the size; a release arrow back down.
                const double bendTop = tabTop + 1.75 * tg;
                for (int b = sys.first; b < sys.last; ++b)
                {
                    const auto& bar = score.bars[(size_t) b];
                    for (int v = 0; v < (int) bar.voices.size(); ++v)
                        for (int e = 0; e < (int) bar.voices[(size_t) v].events.size(); ++e)
                        {
                            const auto& ev = bar.voices[(size_t) v].events[(size_t) e];
                            const auto& g = geo[key (b, v, e)];
                            for (size_t i = 0; i < ev.notes.size(); ++i)
                            {
                                const auto& n = ev.notes[i];
                                if (n.string < 0 || n.string >= strings) continue;
                                const auto [cx, hw] = numberAt[key (b, v, e)][i];
                                const double y = lineY (n.string);
                                if (n.bend > 0.0 && n.firstPiece)
                                {
                                    const double room = std::max (2.0 * tg, g.endX - cx - 2.0);
                                    const double xTop = n.preBend ? cx : cx + std::min (1.7 * tg, room * 0.6);
                                    if (n.preBend)
                                        c.line (cx, y + kTabFont * 0.55, cx, bendTop - 2.5, 0.6);
                                    else
                                        c.curveLine (cx + hw + 0.8, y + 1.0, xTop - 0.5, y + 1.0, xTop, y + (bendTop - y) * 0.45, xTop, bendTop - 2.5, 0.6);
                                    std::string a;
                                    gx::arrowHead (a, xTop, bendTop, 0, 1, 3.0);
                                    c.path (a, bendTop - 3, bendTop);
                                    c.textCentred (PdfWriter::Helvetica, xTop, bendTop + 1.8, 6.6, bendLabel (n.bend));
                                    if (n.releaseLater)
                                    {
                                        const double xEnd = xTop + std::min (1.6 * tg, room * 0.4);
                                        c.curveLine (xTop + 0.5, bendTop, xEnd - 0.5, bendTop, xEnd, y + (bendTop - y) * 0.45, xEnd, y + 4.5, 0.6);
                                        std::string r;
                                        gx::arrowHead (r, xEnd, y + 2.0, 0, -1, 3.0);
                                        c.path (r, y, y + 3);
                                    }
                                }
                                if (n.release && n.firstPiece)
                                {
                                    // From the top of the bend before (on the same string) down to this number.
                                    double xFrom = cx - 2.0 * tg;
                                    for (int k = e - 1; k >= 0; --k)
                                    {
                                        const auto& pe = bar.voices[(size_t) v].events[(size_t) k];
                                        bool found = false;
                                        for (size_t j = 0; j < pe.notes.size(); ++j)
                                            if (pe.notes[j].string == n.string && pe.notes[j].bend > 0.0)
                                            {
                                                const auto& pg = geo[key (b, v, k)];
                                                const auto [px, phw] = numberAt[key (b, v, k)][j];
                                                xFrom = px + std::min (1.7 * tg, std::max (2.0 * tg, pg.endX - px - 2.0) * 0.6);
                                                found = true;
                                            }
                                        if (found || ! pe.rest) break;
                                    }
                                    c.curveLine (xFrom + 0.5, bendTop, cx - hw - 3.0, bendTop, cx - hw - 1.0, y + (bendTop - y) * 0.5, cx - hw - 1.0, y + 4.5, 0.6);
                                    std::string r;
                                    gx::arrowHead (r, cx - hw - 1.0, y + 2.0, 0, -1, 3.0);
                                    c.path (r, y, y + 3);
                                }
                                // Slides into / out of the note
                                if (n.slideIn != 0 && n.firstPiece)
                                    c.line (cx - hw - 7.0, y + n.slideIn * 2.6, cx - hw - 1.2, y - n.slideIn * 0.4, 0.6);
                                if (n.slideOut != 0 && ! n.tieStart)
                                    c.line (cx + hw + 1.2, y - n.slideOut * 0.4, cx + hw + 7.0, y + n.slideOut * 2.6, 0.6);
                            }
                        }
                }
                // Legato slides: a line between the two numbers.
                for (const auto& sp : score.spans)
                {
                    if (sp.kind != Span::SlideLine) continue;
                    const auto& ga = geo[refKey (sp.from)];
                    const auto& gz = geo[refKey (sp.to)];
                    if (ga.system != si || gz.system != si) continue;
                    const auto& na = score.note (sp.from);
                    const auto& nz = score.note (sp.to);
                    if (na.string < 0 || na.string >= strings) continue;
                    const auto [ax, ahw] = numberAt[refKey (sp.from)][(size_t) sp.from.note];
                    const auto [zx, zhw] = numberAt[refKey (sp.to)][(size_t) sp.to.note];
                    const double y = lineY (na.string), dir = nz.fret > na.fret ? 1.0 : -1.0;
                    const double from = na.tieStart ? ga.x + kHead / 2 : ax + ahw + 1.2;
                    c.line (from, y - dir * 2.2, zx - zhw - 1.2, y + dir * 2.2, 0.6);
                }

                for (auto& m : marks) m.draw (tabTop + m.y);
            }
            canvases.push_back (c);
        }

        // ---- 5. Pages: the title on the first page, systems from the top, spread out on full pages
        PdfWriter pdf;
        auto tuningText = [&]
        {
            std::string t;
            for (int s = strings - 1; s >= 0; --s)
                t += (t.empty() ? "" : " ") + midiNoteName (inst.tuning()[(size_t) s], score.fifths < 0);
            return t;
        };
        const double gap = 3.2 * kSp;
        std::vector<std::vector<int>> pages;
        {
            double y = kTop - 50.0;
            pages.emplace_back();
            for (int si = 0; si < (int) canvases.size(); ++si)
            {
                const double h = canvases[(size_t) si].top - canvases[(size_t) si].bottom;
                if (! pages.back().empty() && y - h < kBottom)
                {
                    pages.emplace_back();
                    y = kTop;
                }
                pages.back().push_back (si);
                y -= h + gap;
            }
        }
        for (size_t pi = 0; pi < pages.size(); ++pi)
        {
            pdf.newPage();
            double y = kTop;
            if (pi == 0)
            {
                pdf.text (PdfWriter::TimesBold, PdfWriter::W / 2 - PdfWriter::textWidth (PdfWriter::TimesBold, info.title, 20.0) / 2,
                          y - 16.0, 20.0, info.title);
                const std::string tuning = "Tuning (low to high): " + tuningText();
                pdf.text (PdfWriter::Helvetica, kLeft, y - 38.0, 8.5, tuning);
                const std::string made = "Made with Guitar Lab";
                pdf.text (PdfWriter::TimesItalic, kRight - PdfWriter::textWidth (PdfWriter::TimesItalic, made, 8.5), y - 38.0, 8.5, made);
                y -= 50.0;
            }
            // Spread the systems over a full page (not the last one), at most twice the normal gap.
            double used = 0.0;
            for (int si : pages[pi]) used += canvases[(size_t) si].top - canvases[(size_t) si].bottom;
            const int n = (int) pages[pi].size();
            double extra = 0.0;
            if (pi + 1 < pages.size() && n > 1)
                extra = std::clamp ((y - kBottom - used - gap * (n - 1)) / (n - 1), 0.0, 2.0 * gap);
            for (int si : pages[pi])
            {
                const auto& c = canvases[(size_t) si];
                const double staffY = y - c.top;
                pdf.raw ("q 1 0 0 1 0 " + num (staffY) + " cm 0 g 0 G\n" + c.ops + "Q\n");
                y = staffY + c.bottom - gap - extra;
            }
            const std::string label = "Page " + std::to_string (pi + 1) + " of " + std::to_string (pages.size());
            pdf.text (PdfWriter::Helvetica, PdfWriter::W / 2 - PdfWriter::textWidth (PdfWriter::Helvetica, label, 8.0) / 2, 30.0, 8.0, label);
        }
        return pdf.finish();
    }
}
