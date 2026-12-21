#include "Midi/Notation.h"
#include "Midi/ChordTimeline.h"
#include "Theory/ChordFinder.h"
#include "Theory/ChordSuggest.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <functional>
#include <map>
#include <tuple>
#include <numeric>
#include <set>

namespace gl::notation
{
    std::string bendLabel (double semitones)
    {
        // In quarters of a whole step: 1 = "1/4" (a quarter tone), 2 = "1/2" (a half step), 4 = "full".
        const int q = std::max (1, (int) std::lround (semitones * 2.0));
        if (q == 4) return "full";
        static const char* parts[] = { "", "1/4", "1/2", "3/4" };
        if (q < 4) return parts[q];
        return std::to_string (q / 4) + (q % 4 ? " " + std::string (parts[q % 4]) : std::string());
    }

    Ref Score::nextEvent (const Ref& r) const
    {
        const auto& voice = bars[(size_t) r.bar].voices[(size_t) r.voice];
        if (r.event + 1 < (int) voice.events.size()) return { r.bar, r.voice, r.event + 1, -1 };
        if (r.bar + 1 < (int) bars.size() && r.voice < (int) bars[(size_t) r.bar + 1].voices.size())
            return { r.bar + 1, r.voice, 0, -1 };
        return {};
    }

    namespace
    {
        int floorDiv (int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

        // Where a note is written: the notes of one strummed chord share the chord's first start.
        double writtenStart (const Phrase& p, const NoteEvent& n)
        {
            double start = n.start;
            if (n.group >= 0)
                for (const auto& m : p.notes)
                    if (m.group == n.group) start = std::min (start, m.start);
            return start;
        }

        // =======================================================================
        // Quantising: each beat gets the simplest grid that fits its notes (16ths, 8th-note triplets, 32nds or
        // 16th-note triplets), so played timing becomes readable rhythm and written timing stays exact.
        // =======================================================================
        // Note lengths in ticks.
        thread_local int kHalf = 2 * kBeat, kEighth = kBeat / 2, k16th = kBeat / 4, k32nd = kBeat / 8, k64th = kBeat / 16;

        enum Grid { Straight16, Triplet8, Straight32, Triplet16, Straight64, NumGrids };
        thread_local int kGridTicks[NumGrids] = { k16th, kBeat / 3, k32nd, kBeat / 6, k64th };

        void setBeatTicks (int ticks)   // a multiple of 48
        {
            kBeat = ticks;
            kHalf = 2 * kBeat; kEighth = kBeat / 2; k16th = kBeat / 4; k32nd = kBeat / 8; k64th = kBeat / 16;
            const int grids[NumGrids] = { k16th, kBeat / 3, k32nd, kBeat / 6, k64th };
            std::copy (std::begin (grids), std::end (grids), std::begin (kGridTicks));
        }
        constexpr double kGridCost[NumGrids] = { 0.0, 0.02, 0.03, 0.04, 0.05 };   // per note, in beats: simpler grids win close calls

        struct Quantiser
        {
            std::map<int, Grid> grids;   // per beat from the phrase start
            bool triplets = true;        // off in 6/8, 7/8 ... (8ths are the beat's own parts there)
            std::set<int> straightOnly;  // beats a written tuplet covers only in part: the rest of the beat is straight

            static double snapIn (double ticks, int beat, Grid g)
            {
                const double step = kGridTicks[g];
                const double local = std::round ((ticks - beat * kBeat) / step) * step;
                return beat * kBeat + std::clamp (local, 0.0, (double) kBeat);
            }

            static int beatOf (double ticks) { return floorDiv ((int) std::lround (ticks), kBeat); }

            // points: (beats from the phrase start, weight)
            void choose (const std::vector<std::pair<double, double>>& points)
            {
                // Written notes (Step box) sit exactly on a grid: the simplest grid that holds them all exactly wins.
                // Played timing fits nothing exactly: the cheapest grid (never 64ths, they would show every wobble).
                std::map<int, std::array<double, NumGrids>> cost;
                std::map<int, std::array<bool, NumGrids>> exact;
                for (auto [pos, weight] : points)
                {
                    const double ticks = pos * kBeat;
                    if ((int) std::lround (ticks) % kBeat == 0 && std::abs (ticks - std::round (ticks)) < 0.1) continue;   // on a beat: every grid has it
                    const int beat = beatOf (ticks);
                    auto& c = cost[beat];
                    auto& x = exact.try_emplace (beat, std::array<bool, NumGrids> { true, true, true, true, true }).first->second;
                    for (int g = 0; g < NumGrids; ++g)
                    {
                        const double err = std::abs (ticks - snapIn (ticks, beat, (Grid) g));
                        c[(size_t) g] += weight * (err / kBeat + kGridCost[g]);
                        if (err > 0.1) x[(size_t) g] = false;
                    }
                }
                for (auto& [beat, c] : cost)
                {
                    const bool noTriplets = ! triplets || straightOnly.count (beat) > 0;
                    if (noTriplets) c[Triplet8] = c[Triplet16] = 1e9;
                    auto x = exact[beat];
                    if (noTriplets) x[Triplet8] = x[Triplet16] = false;
                    int pick = -1;
                    for (int g = 0; g < NumGrids && pick < 0; ++g)
                        if (x[(size_t) g]) pick = g;
                    if (pick < 0)
                    {
                        c[Straight64] = 1e9;
                        pick = (int) (std::min_element (c.begin(), c.end()) - c.begin());
                    }
                    grids[beat] = (Grid) pick;
                }
            }

            Grid gridAt (int beat) const
            {
                const auto it = grids.find (beat);
                return it == grids.end() ? Straight16 : it->second;
            }

            int tick (double beats) const
            {
                const double ticks = beats * kBeat;
                const int beat = beatOf (ticks);
                return (int) std::lround (snapIn (ticks, beat, gridAt (beat)));
            }

            // The smallest step of the grid at this tick.
            int unitAt (int tick) const { return kGridTicks[gridAt (floorDiv (tick, kBeat))]; }
        };

        // =======================================================================
        // Rhythm: how a stretch of time in a bar is written as note values (with ties) or rests.
        // =======================================================================
        bool noteValue (int ticks, int& value, int& dots)
        {
            // Whole .. 64th, and dotted ones down to the dotted 32nd.
            for (int v : { 1, 2, 4, 8, 16, 32, 64 })
            {
                const int plain = 4 * kBeat / v;
                if (ticks == plain) { value = v; dots = 0; return true; }
                if (v <= 32 && ticks == plain * 3 / 2) { value = v; dots = 1; return true; }
            }
            return false;
        }

        // The beats of a bar: 4/4 = four quarters (the middle stronger), 3/4 = three, 6/8 = two dotted quarters,
        // 12/8 = four (the middle stronger), 7/8 = 2 + 2 + 3 8ths, 5/8 = 2 + 3, 2/2 = two halves.
        struct Meter
        {
            int num = 4, den = 4, bar = 4 * kBeat;
            bool compound = false;          // beats of three 8ths
            std::vector<int> beats;         // where the beats start
            std::vector<int> groups;        // stronger places inside the bar

            // m: the phrase's time signature with its groups (MeterChange::beatGroups: the usual ones, or as set).
            explicit Meter (const MeterChange& m) : num (m.beatsPerBar), den (m.beatUnit), bar (m.beatsPerBar * 4 * kBeat / m.beatUnit)
            {
                const int unit = 4 * kBeat / den;   // ticks of one beat unit (an 8th in x/8)
                const auto g = m.beatGroups();
                compound = den >= 8 && std::all_of (g.begin(), g.end(), [] (int x) { return x == 3; });
                int at = 0;
                for (int x : g) { beats.push_back (at); at += x * unit; }
                if (m.groups.empty())
                {
                    if (den == 4 && (num == 4 || num == 6 || num == 5)) groups.push_back (num == 4 ? kHalf : 3 * kBeat);
                    if (den == 8 && num == 12) groups.push_back (3 * kBeat);
                }
            }

            int beatStart (int t) const
            {
                int s = 0;
                for (int b : beats) if (b <= t) s = b;
                return s;
            }
            int beatLength (int t) const
            {
                const int s = beatStart (t);
                for (int b : beats) if (b > s) return b - s;
                return bar - s;
            }
            bool quarterBeats() const { return den == 4; }   // triplets only here

            // How strong a place is: 0 = bar start, 1 = a stronger place inside the bar (the middle of 4/4),
            // 2 = beat, then the beat's halves (thirds in 6/8: 8ths), 16ths, 32nds, 64ths.
            int level (int t) const
            {
                if (t % bar == 0) return 0;
                if (std::find (groups.begin(), groups.end(), t) != groups.end()) return 1;
                const int s = beatStart (t);
                if (t == s) return 2;
                const int len = beatLength (t);
                const int halves[] = { kBeat, kEighth, k16th, k32nd, k64th };
                int lvl = 3;
                for (int d : halves)
                {
                    if (d >= len || len % d != 0) continue;   // 6/8: thirds of the beat, not halves
                    if ((t - s) % d == 0) return lvl;
                    ++lvl;
                }
                return lvl;
            }
        };

        // A note may not cross a place stronger than the one it starts on (so beats and the middle of the bar stay
        // visible), except the syncopations everyone reads: quarter-half-quarter in 4/4 (and 2/2), 8th-quarter-8th
        // inside a half bar of quarter beats, 16th-8th-16th inside a beat, and 16th + dotted 8th. Rests are stricter:
        // no beat inside a rest unless it fills a half bar or bar, dotted rests only for a whole beat of three 8ths, the whole
        // rest only for a whole bar, and every shorter rest on a place of its own size.
        bool fitsStraight (const Meter& m, int s, int d, bool rest)
        {
            int value = 0, dots = 0;
            if (! noteValue (d, value, dots)) return false;
            const int e = s + d;
            int crossed = 99;
            for (int p = s + k64th; p < e; p += k64th)
                crossed = std::min (crossed, m.level (p));
            const int bs = m.beatStart (s), bl = m.beatLength (s);
            if (rest)
            {
                if (d == m.bar) return s == 0;
                if (dots && ! (d % (3 * kEighth) == 0 && s == bs && (m.compound || bl == 3 * kEighth))) return false;   // a whole beat of three 8ths
                if (crossed <= 2) return m.level (s) <= 1 && (e == m.bar || m.level (e) <= 1);
                return d >= bl || (s - bs) % d == 0;
            }
            if (crossed == 99 || m.level (s) <= crossed) return true;
            if (((m.num == 4 && m.den == 4) || (m.num == 2 && m.den == 2)) && d == m.bar / 2 && s == m.bar / 4) return true;
            if (m.den == 4 && d == kBeat && s - bs == kEighth && crossed >= 2) return true;
            if (d == kEighth && (s - bs) % kEighth == k16th && e <= bs + bl) return true;
            if (d == 3 * k16th && s - bs == k16th && bl == kBeat) return true;
            return false;
        }

        // Inside a triplet (in "written" ticks: a beat of 8th triplets is 36 = three 8ths, a half bar of quarter
        // triplets is 72 = three quarters).
        int tripletLevel (int t, int regionTicks)
        {
            const int big = regionTicks == 3 * kBeat ? kBeat : kEighth;
            return t == 0 ? 0 : t % big == 0 ? 1 : t % (big / 2) == 0 ? 2 : 3;
        }

        bool fitsTriplet (int s, int d, bool rest, int regionTicks)
        {
            int value = 0, dots = 0;
            if (! noteValue (d, value, dots) || (rest && dots)) return false;
            int crossed = 99;
            for (int p = s + k16th; p < s + d; p += k16th)
                crossed = std::min (crossed, tripletLevel (p, regionTicks));
            return crossed == 99 || tripletLevel (s, regionTicks) <= crossed;
        }

        // Splits [s, e) at its strongest inner place until every piece fits.
        void splitSpan (int s, int e, int unit, const std::function<int (int)>& level,
                        const std::function<bool (int, int)>& fits, std::vector<std::pair<int, int>>& out)
        {
            if (fits (s, e - s)) { out.push_back ({ s, e - s }); return; }
            int best = -1, bestLevel = 99;
            for (int p = s + unit; p < e; p += unit)
                if (level (p) < bestLevel) { bestLevel = level (p); best = p; }
            if (best < 0) { out.push_back ({ s, e - s }); return; }
            splitSpan (s, best, unit, level, fits, out);
            splitSpan (best, e, unit, level, fits, out);
        }

        // =======================================================================
        // Pitch spelling on the line of fifths: F = -1, C = 0, G = 1 ... B = 5; a sharp adds 7, a flat takes 7.
        // =======================================================================
        constexpr int kNaturalPc[7] = { 0, 2, 4, 5, 7, 9, 11 };

        Spelling spellingOf (int midi, int fifthsPos)
        {
            static const int stepOfFifth[7] = { 3, 0, 4, 1, 5, 2, 6 };   // F C G D A E B
            const int base = ((fifthsPos + 1) % 7 + 7) % 7 - 1;          // -1 .. 5
            Spelling s;
            s.step = stepOfFifth[base + 1];
            s.alter = (fifthsPos - base) / 7;
            const int written = midi + 12;                                // guitar: written an octave above the sound
            s.octave = (written - kNaturalPc[s.step] - s.alter) / 12 - 1;
            return s;
        }

        // The ways to write a pitch class with at most one sharp or flat (low = flat side first).
        std::vector<int> spellings (int pc)
        {
            std::vector<int> c;
            for (int q = -8; q <= 12; ++q)
                if (((q * 7) % 12 + 12) % 12 == pc) c.push_back (q);
            return c;
        }

        int keyAlter (int step, int fifths)
        {
            static const int sharpOrder[7] = { 3, 0, 4, 1, 5, 2, 6 };   // F C G D A E B
            static const int flatOrder[7]  = { 6, 2, 5, 1, 4, 0, 3 };   // B E A D G C F
            for (int i = 0; i < std::min (7, std::abs (fifths)); ++i)
                if ((fifths > 0 ? sharpOrder : flatOrder)[i] == step) return fifths > 0 ? 1 : -1;
            return 0;
        }

        // Key from the notes: Krumhansl-Kessler key profiles (hist = how much each pitch class is played), plus a
        // little for the key the chords point to (chordKey, -1 = none; minor keys + 12) and for the home note being the
        // last bass note (lastBass) or the bass most of the time (mainBass; -1 = none), minus the share of notes
        // outside the key's scale (a key signature that needs many signs is the wrong one; the raised 6th and 7th of
        // a minor key count as inside).
        void chooseKey (const std::array<double, 12>& hist, int chordKey, int lastBass, int mainBass, int& fifths, bool& minor)
        {
            static const int majorScale[7] = { 0, 2, 4, 5, 7, 9, 11 }, minorScale[9] = { 0, 2, 3, 5, 7, 8, 9, 10, 11 };
            double total = 0.0;
            for (double h : hist) total += h;
            static const double majorProfile[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
            static const double minorProfile[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
            static const int majorFifths[12] = { 0, -5, 2, -3, 4, -1, -6, 1, -4, 3, -2, 5 };   // C Db D Eb E F Gb G Ab A Bb B
            fifths = 0;
            minor = false;
            double mean = 0;
            for (double h : hist) mean += h / 12.0;
            double var = 0;
            for (double h : hist) var += (h - mean) * (h - mean);
            if (var <= 1e-9) return;

            double best = -2.0;
            for (int m = 0; m < 2; ++m)
                for (int tonic = 0; tonic < 12; ++tonic)
                {
                    const double* prof = m ? minorProfile : majorProfile;
                    double pm = 0;
                    for (int i = 0; i < 12; ++i) pm += prof[i] / 12.0;
                    double num = 0, pv = 0;
                    for (int i = 0; i < 12; ++i)
                    {
                        const double a = hist[(size_t) ((i + tonic) % 12)] - mean, b = prof[i] - pm;
                        num += a * b;
                        pv += b * b;
                    }
                    double r = num / std::sqrt (var * pv);
                    if (chordKey == tonic + 12 * m) r += 0.15;
                    if (lastBass == tonic) r += 0.1;
                    if (mainBass == tonic) r += 0.1;
                    double outside = total;
                    for (int i = 0; i < (m ? 9 : 7); ++i) outside -= hist[(size_t) ((tonic + (m ? minorScale[i] : majorScale[i])) % 12)];
                    r -= 2.0 * outside / total;
                    if (r > best + 1e-9)
                    {
                        best = r;
                        minor = m == 1;
                        fifths = majorFifths[(tonic + (m ? 3 : 0)) % 12];
                    }
                }
        }

        // A note to write, after quantising (one per phrase note, or two when a slide or a bend release is split).
        struct Written
        {
            const NoteEvent* src = nullptr;
            int string = 0, fret = 0;
            int midi = 0;                 // pitch shown
            int start = 0, end = 0;       // ticks from the phrase start
            Head head = Head::Normal;
            int voice = 0;
            int id = 0;
            int legatoFrom = -1;          // id of the note it is slurred from
            std::string legatoLabel;      // "H", "P" or "" (tap, slide, release)
            bool slideLine = false;       // a straight line from that note (legato slide)
            bool noSlur = false;          // the slide's target is picked again: the line without a slur
            bool firstOfSource = true;    // the first written note of its phrase note
            int graceMidi = -1;           // bend: the picked pitch, written as a grace note
            double bend = 0.0;
            bool preBend = false, releaseLater = false, release = false;
            int slideIn = 0, slideOut = 0;
            int fifthsPos = 0, graceFifthsPos = 0;
            int block = -1;               // a tuplet group written with the Tuplet box (kept exactly)
        };

        // A tuplet group written with the Tuplet box: n notes in span beats from `from`, written n in the time of m. A group
        // inside another (parent) lies on the parent's places or their halves ...; its notes are inside both brackets.
        struct Block
        {
            double from = 0.0, span = 0.0;
            int n = 0, m = 0;
            bool ok = true;
            int lane = 0;                 // its voice (0 = stems up); notes of another rhythm against it go to the other
            int fromTick = 0, endTick = 0;
            int parent = -1, level = 0;   // the group it is in (-1 = none) and how deep (0 = outer)
            double writtenPlace = 0.0;    // one place's written length (quarter notes): a triplet 8th = 0.5
            int fine = 0;                 // its places may split in halves this often (to a written 64th at most)
            long long nn = 1, mm = 1;     // written ticks = real ticks * nn / mm (its n's and m's and those around it)
            int place() const { return (endTick - fromTick) / n; }   // ticks of one tuplet note
            int sub() const   { return place() >> fine; }            // ticks of its finest part of a place
            int unit() const  { return (int) std::llround (writtenPlace * kBeat); }   // its written length in ticks
        };

        // The denominator of x as a fraction (1/3 -> 3, 0.4 -> 5), up to a million; 0 when it is none.
        long long denominatorOf (double x)
        {
            long long p0 = 0, q0 = 1, p1 = 1, q1 = 0;
            double r = x;
            for (int i = 0; i < 32; ++i)
            {
                const double a = std::floor (r);
                const long long p2 = (long long) a * p1 + p0, q2 = (long long) a * q1 + q0;
                if (q2 > 1000000) return 0;
                if (std::abs (x - (double) p2 / (double) q2) < 1.0e-9 * std::max (1.0, std::abs (x))) return q2;
                p0 = p1; q0 = q1; p1 = p2; q1 = q2;
                if (r - a < 1.0e-12) return q2;
                r = 1.0 / (r - a);
            }
            return 0;
        }

        struct VoiceChord
        {
            int start = 0, end = 0;
            std::vector<int> notes;       // indices into the written notes, low to high
        };

        struct Seg
        {
            int start = 0, end = 0;
            int chord = -1;               // -1 = rest
            bool before = false, after = false;   // goes on from the bar before / into the next bar
        };
    }

    Score notate (const Phrase& phrase, const Instrument& inst)
    {
        Score score;
        const int strings = inst.numStrings();

        std::vector<const NoteEvent*> source;
        for (const auto& n : phrase.notes)
            if (n.string >= 0 && n.string < strings) source.push_back (&n);

        // ---- 0. Tuplets written with the Tuplet box are kept exactly (not quantised). A group is used when it lies in one
        // bar, every note of it sits on one of its places, no other note starts or ends inside it, and it does not
        // overlap another group; the tick unit becomes fine enough for it. Other groups are quantised like any note.
        auto unitOf = [] (const MeterChange& m) { return m.beatUnit == 2 || m.beatUnit == 8 || m.beatUnit == 16 ? m.beatUnit : 4; };
        std::vector<Block> blocks;                // outer groups and the groups inside them (parents first)
        std::map<const NoteEvent*, int> blockOf;  // a note's outer group
        std::map<const NoteEvent*, std::vector<int>> chainOf;   // all its groups, outer to inner
        std::map<const NoteEvent*, int> laneOf;   // the voice a note must be in: a written tuplet and a rhythm against it
        auto onGrid = [] (double t, double from, double step)
        {
            const double k = (t - from) / step;
            return std::abs (k - std::round (k)) < 1.0e-6;
        };
        {
            for (auto* n : source)
            {
                int parent = -1;
                for (const auto& g : tupletChain (*n))
                {
                    if (g.n < 2 || g.span <= 0.0) break;
                    int found = -1;
                    for (size_t b = 0; b < blocks.size(); ++b)
                        if (blocks[b].parent == parent && blocks[b].n == g.n && std::abs (blocks[b].span - g.span) < 1.0e-6
                            && std::abs (blocks[b].from - g.from) < 1.0e-6)
                            found = (int) b;
                    if (found < 0)
                    {
                        Block b;
                        b.from = g.from;
                        b.span = g.span;
                        b.n = g.n;
                        b.parent = parent;
                        if (parent < 0)
                        {
                            const int barOfBlock = phrase.barAt (b.from);
                            // The span in beats of its bar's time signature: whole beats, or halves, quarters ... of one.
                            const double beatsOfMeter = b.span * unitOf (phrase.meterAt (barOfBlock)) / 4.0;
                            b.m = tupletNormal (b.n, beatsOfMeter);
                            b.writtenPlace = b.span / b.m;
                            b.ok = onGrid (beatsOfMeter * 16.0, 0.0, 1.0) && b.m != b.n && b.writtenPlace >= 1.0 / 16.0 - 1.0e-9
                                && onGrid (b.from, 0.0, 1.0 / 16.0) && barOfBlock == phrase.barAt (b.from + b.span - 1.0e-6);
                        }
                        else
                        {
                            // Inside its parent, on the parent's places or their parts; counted in the parent's written places.
                            const auto& pa = blocks[(size_t) parent];
                            b.level = pa.level + 1;
                            const double above = (double) pa.nn * pa.n / ((double) pa.mm * pa.m);
                            b.m = tupletNormal (b.n, b.span * above / pa.writtenPlace);
                            b.writtenPlace = b.span * above / b.m;
                            const double paSub = pa.span / pa.n / (1 << pa.fine);
                            b.ok = pa.ok && b.m != b.n && b.writtenPlace >= 1.0 / 16.0 - 1.0e-9
                                && b.from > pa.from - 1.0e-6 && b.from + b.span < pa.from + pa.span + 1.0e-6
                                && onGrid (b.from, pa.from, paSub) && onGrid (b.from + b.span, pa.from, paSub);
                            b.nn = pa.nn * pa.n;
                            b.mm = pa.mm * pa.m;
                            if (b.nn > 10000000 || b.mm > 10000000) b.ok = false;   // too deep to count in whole ticks
                        }
                        while (b.writtenPlace / (1 << (b.fine + 1)) >= 1.0 / 16.0 - 1.0e-9 && b.fine < 6) ++b.fine;
                        blocks.push_back (b);
                        found = (int) blocks.size() - 1;
                    }
                    if (parent < 0) blockOf[n] = found;
                    chainOf[n].push_back (found);
                    parent = found;
                }
            }
            // A block's own nn / mm count the block itself too (written ticks inside it).
            for (auto& b : blocks) { b.nn *= b.n; b.mm *= b.m; }
            // An edge of another note inside a group: on one of its places (a note of another rhythm is not).
            auto onPlace = [] (const Block& b, double t)
            {
                const double k = (t - b.from) / (b.span / b.n);
                return std::abs (k - std::round (k)) < 1.0e-6;
            };
            // An edge of one of its own notes: on a place or a part of one, or inside a group in it, on that one's.
            std::function<bool (int, double)> fitsIn = [&] (int bi, double t)
            {
                for (size_t c = 0; c < blocks.size(); ++c)
                    if (blocks[c].parent == bi && blocks[c].ok && t > blocks[c].from + 1.0e-6 && t < blocks[c].from + blocks[c].span - 1.0e-6)
                        return fitsIn ((int) c, t);
                const auto& b = blocks[(size_t) bi];
                return onGrid (t, b.from, b.span / b.n / (1 << b.fine));
            };
            // Another rhythm against a group (straight 8ths on another string under a triplet, or a second group: 3
            // against 5) goes to the other voice: the higher part stems up, the lower stems down. Two parts at most: a
            // note that fits neither voice (a third rhythm, played timing off the 64th grid) makes the group rounded.
            auto overlaps = [] (const Block& a, const Block& c)
            {
                return a.from < c.from + c.span - 1.0e-6 && c.from < a.from + a.span - 1.0e-6;
            };
            auto inside = [] (const Block& a, double t) { return t > a.from + 1.0e-6 && t < a.from + a.span - 1.0e-6; };
            auto pitchOf = [&inst] (const std::vector<const NoteEvent*>& notes)
            {
                double sum = 0.0;
                for (auto* n : notes) sum += inst.noteAt ({ n->string, n->fret });
                return notes.empty() ? 0.0 : sum / (double) notes.size();
            };
            // A group may count on a later group's notes going to the other voice; when that later group fails after all,
            // everything is decided again with it out (its notes are then plain notes).
            std::vector<bool> okAtFirst, refused (blocks.size(), false);
            for (const auto& b : blocks) okAtFirst.push_back (b.ok);
            std::vector<std::vector<const NoteEvent*>> againstOf (blocks.size());
            for (bool again = true; again;)
            {
            again = false;
            laneOf.clear();
            for (size_t bi = 0; bi < blocks.size(); ++bi)
            {
                blocks[bi].ok = okAtFirst[bi] && ! refused[bi];
                blocks[bi].lane = 0;
                againstOf[bi].clear();
            }
            for (size_t bi = 0; bi < blocks.size(); ++bi)
            {
                auto& b = blocks[bi];
                if (! b.ok || b.parent >= 0) continue;   // groups inside groups go with their outer group
                std::vector<const NoteEvent*> members, against;
                for (auto* n : source)
                {
                    const bool member = blockOf.count (n) && blockOf[n] == (int) bi;
                    const double s = writtenStart (phrase, *n), e = n->start + n->length;
                    bool off = false;
                    // A note of the group may end between its places (a short note): its written end is rounded below.
                    if (inside (b, s) && ! (member ? fitsIn ((int) bi, s) : onPlace (b, s))) off = true;
                    if (inside (b, e) && ! member && ! onPlace (b, e)) off = true;
                    if (member && (off || s < b.from - 1.0e-6 || s > b.from + b.span - 1.0e-6)) b.ok = false;
                    if (member) members.push_back (n);
                    else if (off) against.push_back (n);
                }
                if (! b.ok) continue;
                // A note against it on one of its strings would cut its notes (a string sounds one note at a time).
                for (auto* n : against)
                    for (auto* m : members)
                        if (m->string == n->string) b.ok = false;
                if (! b.ok) continue;
                b.ok = false;
                const int firstLane = ! against.empty() && pitchOf (members) < pitchOf (against) ? 1 : 0;
                for (int lane : { firstLane, 1 - firstLane })
                {
                    bool fits = true;
                    for (auto* n : members)
                        if (laneOf.count (n) && laneOf[n] != lane) fits = false;
                    for (size_t o = 0; o < bi; ++o)
                        if (blocks[o].ok && blocks[o].parent < 0 && overlaps (blocks[o], b) && blocks[o].lane == lane) fits = false;
                    for (auto* n : against)
                    {
                        if (! fits) break;
                        if (laneOf.count (n) && laneOf[n] == lane) { fits = false; break; }
                        const int nb = blockOf.count (n) ? blockOf[n] : -1;
                        if (nb >= 0 && blocks[(size_t) nb].ok)
                        {
                            if (nb < (int) bi && blocks[(size_t) nb].lane == lane) fits = false;
                            continue;   // a note of another group: that group is checked on its own
                        }
                        // A plain note in the other voice: its edges on the 64th grid, and on the places of a group there.
                        const double s = writtenStart (phrase, *n), e = n->start + n->length;
                        for (double t : { s, e })
                        {
                            bool there = false;
                            for (size_t o = 0; o < bi; ++o)
                                if (blocks[o].ok && blocks[o].parent < 0 && blocks[o].lane == 1 - lane && inside (blocks[o], t))
                                {
                                    there = true;
                                    if (! onPlace (blocks[o], t)) fits = false;
                                }
                            if (! there && std::abs (t * 16.0 - std::round (t * 16.0)) > 1.0e-6) fits = false;
                        }
                    }
                    if (! fits) continue;
                    b.ok = true;
                    b.lane = lane;
                    for (auto* n : members) laneOf[n] = lane;
                    for (auto* n : against) laneOf[n] = 1 - lane;
                    againstOf[bi] = against;
                    break;
                }
            }
            for (size_t bi = 0; bi < blocks.size(); ++bi)
                if (blocks[bi].ok)
                    for (auto* n : againstOf[bi])
                        if (const auto f = blockOf.find (n); f != blockOf.end() && f->second > (int) bi
                            && ! blocks[(size_t) f->second].ok && ! refused[(size_t) f->second])
                        {
                            refused[(size_t) f->second] = true;   // counted on as a group, but it failed: a plain note
                            again = true;
                        }
            }
            // A group inside another is written when the outer one is, in the same voice.
            for (auto& b : blocks)
                if (b.parent >= 0)
                {
                    b.ok = b.ok && blocks[(size_t) b.parent].ok;
                    b.lane = blocks[(size_t) b.parent].lane;
                }
            // The tick unit: 48 a beat, times what the groups need so that their places, the parts of them and their
            // written lengths are whole ticks.
            long long ticks = 48;
            for (const auto& b : blocks)
                if (b.ok)
                    for (double d : { b.span / b.n / (1 << b.fine), b.writtenPlace / (1 << b.fine), b.span / b.m })
                    {
                        const long long q = denominatorOf (d);
                        ticks = q > 0 && ticks < (1LL << 31) ? std::lcm (ticks, q) : 1LL << 40;   // no fraction: too fine (below)
                    }
            const double lastBeat = std::max (phrase.lengthBeats, phrase.endBeat()) + 64.0;
            if ((double) ticks * lastBeat > 2.0e9)   // too fine for whole numbers: those tuplets are rounded instead
            {
                for (auto& b : blocks) b.ok = false;
                ticks = 48;
            }
            setBeatTicks ((int) ticks);
            for (auto& b : blocks)
            {
                b.fromTick = (int) std::llround (b.from * kBeat);
                b.endTick = (int) std::llround ((b.from + b.span) * kBeat);
            }
        }
        score.beatTicks = kBeat;

        // The bars, each by its own time signature (Phrase::meterAt), in ticks.
        std::map<std::tuple<int, int, std::vector<int>>, Meter> meterCache;
        auto meterOf = [&] (int bar) -> const Meter&
        {
            auto m = phrase.meterAt (bar);
            m.beatsPerBar = std::clamp (m.beatsPerBar, 1, 16);
            m.beatUnit = unitOf (m);
            const auto key = std::make_tuple (m.beatsPerBar, m.beatUnit, m.groups);
            auto it = meterCache.find (key);
            if (it == meterCache.end()) it = meterCache.emplace (key, Meter (m)).first;
            return it->second;
        };
        auto barTick = [&] (int bar) { return (int) std::llround (phrase.barStart (bar) * kBeat); };

        // ---- 1. Quantise onto each beat's grid
        const Meter& firstMeter = meterOf (0);
        score.beatsPerBar = firstMeter.num;
        score.beatUnit = firstMeter.den;
        score.barTicks = firstMeter.bar;
        Quantiser q;
        // Triplets only in bars of quarter-note beats that start on a quarter note (6/8, 7/8 ...: 8ths are the beat's parts).
        for (int b = 0, last = phrase.barAt (std::max (phrase.lengthBeats, phrase.endBeat())) + 1; b <= last; ++b)
            if (! meterOf (b).quarterBeats() || barTick (b) % kBeat != 0)
                for (int beat = floorDiv (barTick (b), kBeat); beat * kBeat < barTick (b + 1); ++beat)
                    q.straightOnly.insert (beat);
        for (const auto& b : blocks)
            if (b.ok)
            {
                if (b.fromTick % kBeat != 0) q.straightOnly.insert (floorDiv (b.fromTick, kBeat));
                if (b.endTick % kBeat != 0) q.straightOnly.insert (floorDiv (b.endTick, kBeat));
            }
        {
            std::vector<std::pair<double, double>> points;
            for (auto* n : source)
            {
                const auto bl = blockOf.find (n);
                if (bl != blockOf.end() && blocks[(size_t) bl->second].ok)
                {
                    const auto& b = blocks[(size_t) bl->second];
                    if (n->start + n->length > b.from + b.span + 1.0e-6) points.push_back ({ n->start + n->length, 0.5 });
                    continue;   // its places are exact
                }
                points.push_back ({ writtenStart (phrase, *n), 1.0 });
                points.push_back ({ n->start + n->length, 0.5 });
            }
            q.choose (points);
        }

        // Inside a written tuplet every edge sits on one of its places (also edges of other notes, and where a slide or a
        // bend release splits a note), so the group can be written.
        // A note in a set voice (laneOf: a rhythm against a group) only goes by the groups of its own voice.
        auto laneOfNote = [&laneOf] (const NoteEvent* n) { const auto f = laneOf.find (n); return f == laneOf.end() ? -1 : f->second; };
        auto onPlace = [&] (int t, int lane)
        {
            for (const auto& b : blocks)
                if (b.ok && b.parent < 0 && (lane < 0 || b.lane == lane) && t > b.fromTick && t < b.endTick)
                    return b.fromTick + (int) std::lround ((double) (t - b.fromTick) / b.place()) * b.place();
            return t;
        };
        auto inBlock = [&] (double beats, int lane)
        {
            for (const auto& b : blocks)
                if (b.ok && b.parent < 0 && (lane < 0 || b.lane == lane) && beats > b.from + 1.0e-6 && beats < b.from + b.span - 1.0e-6) return true;
            return false;
        };

        std::vector<Written> w;
        for (auto* n : source)
        {
            Written x;
            x.src = n;
            x.string = n->string;
            x.fret = n->fret;
            const auto bl = blockOf.find (n);
            if (bl != blockOf.end() && blocks[(size_t) bl->second].ok)
            {
                const auto& b = blocks[(size_t) bl->second];
                x.block = bl->second;
                for (int c : chainOf[n])   // the innermost group it is written in
                    if (blocks[(size_t) c].ok) x.block = c;
                x.start = (int) std::llround (writtenStart (phrase, *n) * kBeat);
                const double end = n->start + n->length;
                x.end = std::max (q.tick (end), b.endTick);
                if (end <= b.from + b.span + 1.0e-6)
                {
                    // On the finest parts of the innermost group around its end (a short note ending between them: rounded).
                    const Block* g = &b;
                    for (int c : chainOf[n])
                        if (const auto& cb = blocks[(size_t) c]; cb.ok && end > cb.from + 1.0e-6 && end <= cb.from + cb.span + 1.0e-6) g = &cb;
                    const int sub = std::max (1, g->sub());
                    x.end = g->fromTick + (int) std::lround ((end * kBeat - g->fromTick) / sub) * sub;
                }
                x.end = std::max (x.end, x.start + blocks[(size_t) x.block].sub());
            }
            else
            {
                const double s = writtenStart (phrase, *n), e = n->start + n->length;
                const int lane = laneOfNote (n);
                x.start = std::max (0, inBlock (s, lane) ? (int) std::llround (s * kBeat) : q.tick (s));
                x.end = inBlock (e, lane) ? (int) std::llround (e * kBeat) : std::max (q.tick (e), onPlace (x.start + q.unitAt (x.start), lane));
                if (x.end <= x.start) x.end = x.start + q.unitAt (x.start);
            }
            w.push_back (x);
        }
        std::stable_sort (w.begin(), w.end(), [] (const Written& a, const Written& b) { return a.start < b.start; });

        // One note per string at a time: a new note on a string stops the one before (a second one at the same time is dropped).
        {
            std::vector<Written> kept;
            std::vector<int> last ((size_t) strings, -1);
            for (const auto& x : w)
            {
                int& l = last[(size_t) x.string];
                if (l >= 0 && kept[(size_t) l].start == x.start) continue;
                if (l >= 0) kept[(size_t) l].end = std::min (kept[(size_t) l].end, x.start);
                l = (int) kept.size();
                kept.push_back (x);
            }
            w = kept;
        }

        // ---- 2. Pitch, note heads, slides and bends (a legato slide and a bend release become two written notes)
        {
            std::vector<Written> out;
            int nextId = 0;
            for (auto x : w)
            {
                const auto& n = *x.src;
                const int fretted = inst.noteAt ({ n.string, n.fret });
                x.midi = n.technique == Technique::NaturalHarmonic ? soundingNote (n, inst) : fretted;
                x.head = n.technique == Technique::DeadNote ? Head::Cross
                       : n.technique == Technique::NaturalHarmonic ? Head::Diamond : Head::Normal;
                x.slideIn  = n.slide == SlideType::SlideInBelow ? -1 : n.slide == SlideType::SlideInAbove ? 1 : 0;
                x.slideOut = n.slide == SlideType::SlideOutDown ? -1 : n.slide == SlideType::SlideOutUp ? 1 : 0;
                x.id = nextId++;

                // A tuplet note splits on its group's places; others on their beat's grid.
                auto unitAt = [&] (int t)
                {
                    return x.block >= 0 && t < blocks[(size_t) x.block].endTick ? blocks[(size_t) x.block].place() : q.unitAt (t);
                };
                auto tickAt = [&] (double beats)
                {
                    if (x.block < 0 || beats * kBeat >= blocks[(size_t) x.block].endTick) return onPlace (q.tick (beats), laneOfNote (x.src));
                    const auto& b = blocks[(size_t) x.block];
                    return b.fromTick + (int) std::lround ((beats * kBeat - b.fromTick) / b.place()) * b.place();
                };
                auto splitAt = [&] (int mid) { return mid - x.start >= unitAt (x.start) && x.end - mid >= unitAt (mid); };

                if (n.slide == SlideType::SlideTo && n.slideToFret != n.fret && ! slideTargetFollows (phrase, n))
                {
                    const double from = x.start / (double) kBeat, len = (x.end - x.start) / (double) kBeat;
                    const int mid = tickAt (from + std::clamp (n.slideStart, 0.0, 1.0) * len);
                    if (splitAt (mid))
                    {
                        Written b = x;
                        x.end = mid;
                        b.start = mid;
                        b.fret = n.slideToFret;
                        b.midi = inst.noteAt ({ n.string, n.slideToFret });
                        b.slideIn = 0;
                        b.id = nextId++;
                        b.legatoFrom = x.id;
                        b.slideLine = true;
                        b.firstOfSource = false;
                        out.push_back (x);
                        out.push_back (b);
                        continue;
                    }
                    x.slideOut = n.slideToFret > n.fret ? 1 : -1;   // no room for the target note: a slide line out
                }

                if (! n.bend.empty() && x.head != Head::Cross)
                {
                    double peak = 0.0;
                    for (const auto& b : n.bend) peak = std::max (peak, b.semitones);
                    const double shown = std::round (peak * 2.0) / 2.0;
                    if (shown >= 0.5)
                    {
                        x.bend = shown;
                        x.preBend = n.bend.front().semitones > 0.3;
                        const int up = (int) std::lround (peak);
                        if (up >= 1)
                        {
                            x.graceMidi = x.midi;
                            x.midi += up;
                        }
                        if (n.bend.back().semitones < peak - 0.5)
                        {
                            const int mid = tickAt ((x.start + x.end) / 2.0 / kBeat);
                            if (up >= 1 && splitAt (mid))
                            {
                                Written r = x;
                                x.end = mid;
                                x.slideOut = 0;
                                r.start = mid;
                                r.midi = x.graceMidi;
                                r.graceMidi = -1;
                                r.bend = 0.0;
                                r.preBend = false;
                                r.release = true;
                                r.slideIn = 0;
                                r.id = nextId++;
                                r.legatoFrom = x.id;
                                r.firstOfSource = false;
                                out.push_back (x);
                                out.push_back (r);
                                continue;
                            }
                            x.releaseLater = true;
                        }
                    }
                }
                out.push_back (x);
            }
            w = out;
        }

        // Sorted by time, then low to high; ids become indices.
        std::stable_sort (w.begin(), w.end(), [] (const Written& a, const Written& b)
        {
            return a.start < b.start || (a.start == b.start && (a.midi < b.midi || (a.midi == b.midi && a.string > b.string)));
        });
        {
            std::vector<int> indexOf (w.size(), -1);
            for (size_t i = 0; i < w.size(); ++i) indexOf[(size_t) w[i].id] = (int) i;
            for (auto& x : w)
                if (x.legatoFrom >= 0) x.legatoFrom = indexOf[(size_t) x.legatoFrom];
            for (size_t i = 0; i < w.size(); ++i) w[i].id = (int) i;
        }

        // Hammer-ons, pull-offs and taps are slurred from the note before on the same string, when it ends close by.
        // So is the target of a slide that is its own note (with the slide line).
        {
            std::vector<int> lastOn ((size_t) strings, -1);
            for (size_t i = 0; i < w.size(); ++i)
            {
                auto& x = w[i];
                const auto t = x.src->technique;
                const int before = lastOn[(size_t) x.string];
                if (x.firstOfSource && x.legatoFrom < 0 && before >= 0)
                {
                    const auto& b = *w[(size_t) before].src;
                    if (b.slide == SlideType::SlideTo && b.slideToFret == x.src->fret && std::abs (b.start + b.length - x.src->start) < 1.0e-3)
                    {
                        x.legatoFrom = before;
                        x.slideLine = true;
                        x.noSlur = b.slidePicked;
                    }
                }
                if (x.firstOfSource && x.legatoFrom < 0 && before >= 0 && x.start - w[(size_t) before].end <= kBeat / 2
                    && (t == Technique::HammerOn || t == Technique::PullOff || t == Technique::Tap))
                {
                    x.legatoFrom = before;
                    x.legatoLabel = t == Technique::HammerOn ? "H" : t == Technique::PullOff ? "P" : "";
                }
                lastOn[(size_t) x.string] = (int) i;
            }
        }

        int maxEnd = 0;
        for (const auto& x : w) maxEnd = std::max (maxEnd, x.end);
        const int bars = std::max ({ 1, phrase.barCount(), phrase.barAt ((maxEnd - 1) / (double) kBeat) + 1 });
        std::vector<int> barStarts ((size_t) bars + 1);
        for (int b = 0; b <= bars; ++b) barStarts[(size_t) b] = barTick (b);
        const int total = barStarts[(size_t) bars];
        auto barOf = [&] (int tick)
        {
            const auto it = std::upper_bound (barStarts.begin(), barStarts.end(), tick);
            return (size_t) std::clamp ((int) (it - barStarts.begin()) - 1, 0, bars - 1);
        };

        // ---- 3. Voices: a note that rings on under the next notes, all of them higher (a held bass under a melody),
        // goes to a second voice with its stems down. Everything else is one voice. A written tuplet and a rhythm against
        // it are in the voices step 0 gave them (and then no held note goes to voice 2 over them).
        {
            for (auto& x : w)
                if (const auto f = laneOf.find (x.src); f != laneOf.end()) x.voice = f->second;
            auto voice2Busy = [&w, &laneOf] (int from, int to)
            {
                for (const auto& y : w)
                    if (laneOf.count (y.src) && y.start < to && from < y.end) return true;
                return false;
            };
            int v2FreeAt = INT_MIN;
            for (size_t i = 0; i < w.size();)
            {
                size_t j = i;
                while (j < w.size() && w[j].start == w[i].start) ++j;
                const int t = w[i].start;
                if (j < w.size() && t >= v2FreeAt)
                {
                    const int next = w[j].start;
                    int freeAt = v2FreeAt;
                    for (size_t k = i; k < j; ++k)
                    {
                        auto& x = w[k];
                        if (x.src->letRing || x.end < next + kBeat || laneOf.count (x.src) || voice2Busy (x.start, x.end)) continue;
                        bool under = true;
                        for (size_t m = j; m < w.size() && w[m].start < x.end && under; ++m)
                            under = w[m].midi > x.midi;
                        if (! under) continue;
                        x.voice = 1;
                        freeAt = std::max (freeAt, x.end);
                    }
                    v2FreeAt = freeAt;
                }
                i = j;
            }
        }

        std::vector<VoiceChord> chords[2];
        for (int v = 0; v < 2; ++v)
        {
            std::map<int, VoiceChord> byStart;
            for (int i = 0; i < (int) w.size(); ++i)
                if (w[(size_t) i].voice == v)
                {
                    auto& c = byStart[w[(size_t) i].start];
                    c.start = w[(size_t) i].start;
                    c.notes.push_back (i);
                }
            for (auto& [s, c] : byStart) chords[v].push_back (c);
            for (size_t k = 0; k < chords[v].size(); ++k)
            {
                auto& c = chords[v][k];
                const bool hasNext = k + 1 < chords[v].size();
                const int next = hasNext ? chords[v][k + 1].start : total;
                bool ring = false;
                int end = c.start;
                for (int i : c.notes)
                {
                    end = std::max (end, w[(size_t) i].end);
                    ring = ring || w[(size_t) i].src->letRing;
                }
                // Let ring is written up to the next note (the "let ring" mark says the rest).
                c.end = std::min (ring && hasNext ? next : end, std::min (next, total));
            }
        }

        // ---- 4. Key and spelling. Each part has its key: set by hand from a bar on, or guessed from that part's notes.
        const auto timeline = chordTimeline (phrase, inst, false);
        // Guesses the key of the notes starting in [from, to) ticks; false when there are none.
        auto guessKey = [&] (int from, int to, int& fifths, bool& minor)
        {
            auto inside = [&] (const Written& x) { return x.head != Head::Cross && x.start >= from && x.start < to; };
            // Each note counts once, plus a little for its length (a long chord must not drown the melody).
            std::array<double, 12> hist {};
            int lastStart = -1;
            for (const auto& x : w)
            {
                if (! inside (x)) continue;
                hist[(size_t) (x.midi % 12)] += 1.0 + 0.5 * std::min (1.0, (x.end - x.start) / (double) kBeat);
                lastStart = std::max (lastStart, x.start);
            }
            if (lastStart < 0) return false;
            int lastBass = -1;   // the lowest note still sounding when the last note starts
            for (const auto& x : w)
                if (inside (x) && x.end > lastStart && x.start <= lastStart && (lastBass < 0 || x.midi < lastBass))
                    lastBass = x.midi;
            // The pitch class that is the lowest note for the longest time (the bass says most about the key).
            std::array<double, 12> bassTime {};
            for (const auto& x : w)
            {
                if (! inside (x)) continue;
                std::vector<std::pair<int, int>> under;   // when a lower note sounds over x
                for (const auto& y : w)
                    if (y.head != Head::Cross && y.midi < x.midi && y.start < x.end && y.end > x.start)
                        under.push_back ({ std::max (x.start, y.start), std::min (x.end, y.end) });
                std::sort (under.begin(), under.end());
                int at = x.start, alone = 0;
                for (auto [a, b] : under)
                {
                    if (a > at) alone += a - at;
                    at = std::max (at, b);
                }
                alone += std::max (0, x.end - at);
                bassTime[(size_t) (x.midi % 12)] += alone;
            }
            const int mainBass = (int) (std::max_element (bassTime.begin(), bassTime.end()) - bassTime.begin());
            for (int pc = 0; pc < 12; ++pc) hist[(size_t) pc] += 0.5 * bassTime[(size_t) pc] / kBeat;
            int chordKey = -1;
            std::vector<gl::Chord> named;
            for (const auto& c : timeline)
            {
                const int t = (int) std::lround (c.start * kBeat);
                if (t < from || t >= to) continue;
                // Chords with a third only: a power chord (A5) says nothing about major or minor.
                const auto parsed = parseChordName (c.name);
                const bool third = parsed && std::any_of (parsed->intervals.begin(), parsed->intervals.end(),
                                                          [] (int i) { return i % 12 == 3 || i % 12 == 4; });
                if (auto chord = parseChordSymbol (c.name); chord && third) named.push_back (*chord);
            }
            if (named.size() >= 2)
            {
                const auto keys = guessKeys (named);
                if (! keys.empty()) chordKey = keys.front().key.tonic + (keys.front().key.minor ? 12 : 0);
            }
            chooseKey (hist, chordKey, lastBass >= 0 ? lastBass % 12 : -1, bassTime[(size_t) mainBass] > 0 ? mainBass : -1, fifths, minor);
            return true;
        };

        std::vector<int> barFifths ((size_t) bars, 0);
        std::vector<bool> barMinor ((size_t) bars, false);
        {
            std::vector<KeyChange> parts;
            for (const auto& c : phrase.keys)
                if (c.bar > 0 && c.bar < bars) parts.push_back (c);
            parts.insert (parts.begin(), phrase.keyAt (0));
            parts.front().bar = 0;
            int fifths = 0;
            bool minor = false;
            for (size_t i = 0; i < parts.size(); ++i)
            {
                const int from = parts[i].bar, to = i + 1 < parts.size() ? parts[i + 1].bar : bars;
                if (! parts[i].automatic) { fifths = parts[i].fifths; minor = parts[i].minor; }
                else guessKey (barStarts[(size_t) from], barStarts[(size_t) to], fifths, minor);   // no notes: the key before goes on
                for (int b = from; b < to; ++b) { barFifths[(size_t) b] = fifths; barMinor[(size_t) b] = minor; }
            }
        }
        score.fifths = barFifths[0];
        score.minor = barMinor[0];
        auto diatonic = [&] (int pos, size_t bar)
        {
            const int k = barFifths[bar];
            return (pos >= k - 1 && pos <= k + 5) || (barMinor[bar] && (pos == k + 6 || pos == k + 8));
        };

        // The single note after / before this one in its voice (for the direction rule), or -1.
        std::vector<int> nextMidi (w.size(), -1), prevMidi (w.size(), -1);
        for (int v = 0; v < 2; ++v)
            for (size_t c = 0; c + 1 < chords[v].size(); ++c)
                if (chords[v][c].notes.size() == 1 && chords[v][c + 1].notes.size() == 1)
                {
                    const int a = chords[v][c].notes[0], b = chords[v][c + 1].notes[0];
                    nextMidi[(size_t) a] = w[(size_t) b].midi;
                    prevMidi[(size_t) b] = w[(size_t) a].midi;
                }

        // A chromatic note: a semitone step up is a sharp (G# to A), down is a flat (Ab to G); else the spelling
        // closest to the notes around it (an E7 chord in C has G#, an Ab chord has Ab).
        auto spell = [&] (int midi, int next, int prev, double centre, size_t bar)
        {
            const auto c = spellings (((midi % 12) + 12) % 12);
            for (int pos : c)
                if (diatonic (pos, bar)) return pos;
            for (int pos : c)
                if (pos >= -1 && pos <= 5) return pos;   // a natural note: F, not E# (unless the key has E#)
            if (c.size() == 1) return c[0];
            const int lo = c.front(), hi = c.back();
            if (next == midi + 1) return hi;
            if (next == midi - 1) return lo;
            if (prev == midi - 1) return hi;
            if (prev == midi + 1) return lo;
            const double dl = std::abs (lo - centre), dh = std::abs (hi - centre);
            if (std::abs (dl - dh) > 1e-9) return dl < dh ? lo : hi;
            return barFifths[bar] >= 0 ? hi : lo;
        };
        for (int pass = 0; pass < 2; ++pass)
            for (size_t i = 0; i < w.size(); ++i)
            {
                auto& x = w[i];
                const size_t bar = barOf (x.start);
                double centre = barFifths[bar] + 2.0;
                if (pass == 1)
                {
                    double sum = 2.0 * centre, weight = 2.0;
                    for (size_t j = 0; j < w.size(); ++j)
                        if (j != i && w[j].start < x.end + kBeat && w[j].end > x.start - kBeat && w[j].head != Head::Cross)
                        {
                            sum += w[j].fifthsPos;
                            weight += 1.0;
                        }
                    centre = sum / weight;
                }
                x.fifthsPos = spell (x.midi, nextMidi[i], prevMidi[i], centre, bar);
                if (x.graceMidi >= 0) x.graceFifthsPos = spell (x.graceMidi, x.midi, -1, centre, bar);
            }

        // ---- 5. Bars: each voice's notes and rests, cut at the bar lines and written by the rules above
        score.bars.resize ((size_t) bars);
        for (size_t b = 0; b < score.bars.size(); ++b)
        {
            auto& bar = score.bars[b];
            bar.voices.resize (1);
            bar.fifths = barFifths[b];
            bar.minor = barMinor[b];
            bar.keyChange = b > 0 && (barFifths[b] != barFifths[b - 1] || barMinor[b] != barMinor[b - 1]);
            const Meter& m = meterOf ((int) b);
            bar.beatsPerBar = m.num;
            bar.beatUnit = m.den;
            bar.ticks = m.bar;
            bar.meterChange = b > 0 && ! phrase.meterAt ((int) b).sameAs (phrase.meterAt ((int) b - 1));
            bar.beatGroups = phrase.meterAt ((int) b).groups;
        }
        std::vector<bool> twoVoices ((size_t) bars, false);
        for (const auto& c : chords[1])
            for (size_t b = barOf (c.start); b <= barOf (c.end - 1); ++b) twoVoices[b] = true;

        std::vector<std::pair<Ref, Ref>> pieces (w.size());   // first and last piece of each written note

        auto makeNote = [&] (const Written& x, int i, bool grace)
        {
            Note n;
            n.midi = grace ? x.graceMidi : x.midi;
            n.pitch = spellingOf (n.midi, grace ? x.graceFifthsPos : x.fifthsPos);
            n.head = x.head;
            n.string = x.string;
            n.fret = x.fret;
            n.id = i;
            n.source = x.src;
            if (! grace)
            {
                n.bend = x.bend;
                n.preBend = x.preBend;
                n.releaseLater = x.releaseLater;
                n.release = x.release;
                n.slideIn = x.slideIn;
                n.slideOut = x.slideOut;
            }
            return n;
        };

        for (int v = 0; v < 2; ++v)
        {
            std::vector<Seg> segs;
            int at = 0;
            for (int c = 0; c < (int) chords[v].size(); ++c)
            {
                const auto& ch = chords[v][(size_t) c];
                if (ch.start > at) segs.push_back ({ at, ch.start, -1 });
                segs.push_back ({ ch.start, ch.end, c });
                at = ch.end;
            }
            if (at < total) segs.push_back ({ at, total, -1 });

            size_t first = 0;
            for (int b = 0; b < bars; ++b)
            {
                if (v == 1 && ! twoVoices[(size_t) b]) continue;
                const Meter& meter = meterOf (b);
                // A pickup bar is the end of a bar: its times count from where the full bar would start (normalised at the end).
                const int lead = b == 0 ? std::max (0, meter.bar - (barStarts[1] - barStarts[0])) : 0;
                const int b0 = barStarts[(size_t) b] - lead, b1 = barStarts[(size_t) b + 1];
                auto& bar = score.bars[(size_t) b];
                if ((int) bar.voices.size() <= v) bar.voices.resize ((size_t) v + 1);
                auto& events = bar.voices[(size_t) v].events;

                while (first < segs.size() && segs[first].end <= b0) ++first;
                std::vector<Seg> local;
                for (size_t s = first; s < segs.size() && segs[s].start < b1; ++s)
                    local.push_back ({ std::max (segs[s].start, b0) - b0, std::min (segs[s].end, b1) - b0, segs[s].chord,
                                       segs[s].start < b0, segs[s].end > b1 });

                // Triplets of this voice (quarter-note beats only): a beat on a triplet grid with an onset or end inside
                // it on that grid; two such beats from the bar start or the middle of the bar whose inner places are
                // all at their thirds are a quarter-note triplet.
                std::set<int> inner;
                for (const auto& s : local)
                {
                    if (s.start > 0) inner.insert (s.start);
                    if (s.end < meter.bar) inner.insert (s.end);
                }
                struct Region { int start, end, tuplet, written, normal, unit; bool exact; int block = -1; };
                std::vector<Region> regions;
                auto outerOf = [&] (int bi) { while (bi >= 0 && blocks[(size_t) bi].parent >= 0) bi = blocks[(size_t) bi].parent; return bi; };
                {
                    // Tuplet groups written with the Tuplet box that have notes in this voice.
                    // (Also a group where this voice has an edge on one of its places that a straight grid has not, e.g. a
                    // held bass note that ends there: it is written tied into the bracket.)
                    std::set<int> mine;
                    for (const auto& s : local)
                        if (s.chord >= 0)
                            for (int i : chords[v][(size_t) s.chord].notes)
                                if (w[(size_t) i].block >= 0) mine.insert (outerOf (w[(size_t) i].block));
                    // (Not a group of the other voice where this voice has its own group: 3 against 5.)
                    auto ownGroupOver = [&] (size_t bi)
                    {
                        for (size_t o = 0; o < blocks.size(); ++o)
                            if (o != bi && blocks[o].ok && blocks[o].parent < 0 && blocks[o].lane == v && blocks[o].fromTick < blocks[bi].endTick
                                && blocks[bi].fromTick < blocks[o].endTick) return true;
                        return false;
                    };
                    for (size_t bi = 0; bi < blocks.size(); ++bi)
                        if (blocks[bi].ok && blocks[bi].parent < 0 && (blocks[bi].lane == v || ! ownGroupOver (bi)))
                            for (const auto& s : local)
                                for (int t : { s.start + b0, s.end + b0 })
                                    if (t > blocks[bi].fromTick && t < blocks[bi].endTick && t % k64th != 0) mine.insert ((int) bi);
                    for (int bi : mine)
                    {
                        const auto& bk = blocks[(size_t) bi];
                        if (bk.fromTick < b0 || bk.endTick > b1) continue;
                        const int spanTicks = bk.endTick - bk.fromTick;
                        regions.push_back ({ bk.fromTick - b0, bk.endTick - b0, bk.n, (int) ((long long) spanTicks * bk.n / bk.m),
                                             bk.m, bk.unit(), true, bi });
                    }
                }
                auto inWritten = [&] (int from, int to)
                {
                    for (const auto& r : regions)
                        if (r.exact && r.start < to && from < r.end) return true;
                    return false;
                };

                const int beatsInBar = meter.quarterBeats() ? meter.bar / kBeat : 0;
                std::vector<bool> tripletBeat ((size_t) beatsInBar, false);
                for (int beat = 0; beat < beatsInBar; ++beat)
                {
                    if (inWritten (beat * kBeat, (beat + 1) * kBeat)) continue;
                    const Grid g = q.gridAt (floorDiv (b0, kBeat) + beat);
                    if (g != Triplet8 && g != Triplet16) continue;
                    for (int t : inner)
                        if (t > beat * kBeat && t < (beat + 1) * kBeat && t % k32nd != 0) tripletBeat[(size_t) beat] = true;
                }
                for (int beat = 0; beat < beatsInBar;)
                {
                    const int h0 = beat * kBeat;
                    bool quarters = beat + 1 < beatsInBar && tripletBeat[(size_t) beat] && tripletBeat[(size_t) beat + 1]
                                 && meter.level (h0) <= 1 && (h0 + kHalf == meter.bar || meter.level (h0 + kHalf) <= 1);
                    for (int t : inner)
                        if (t > h0 && t < h0 + kHalf && (t - h0) % (kHalf / 3) != 0) quarters = false;
                    if (quarters)
                    {
                        regions.push_back ({ h0, h0 + kHalf, 3, 3 * kBeat, 2, k16th, false });
                        beat += 2;
                        continue;
                    }
                    if (tripletBeat[(size_t) beat])
                    {
                        bool sixteenths = false;
                        for (int t : inner)
                            if (t > h0 && t < h0 + kBeat && (t - h0) % (kBeat / 3) != 0) sixteenths = true;
                        regions.push_back ({ h0, h0 + kBeat, sixteenths ? 6 : 3, 3 * kEighth, sixteenths ? 4 : 2, k16th, false });
                    }
                    ++beat;
                }
                auto regionAt = [&] (int t) -> const Region*
                {
                    for (const auto& r : regions)
                        if (t >= r.start && t < r.end) return &r;
                    return nullptr;
                };

                int firstChord = -1, lastChord = -1;
                for (int s = 0; s < (int) local.size(); ++s)
                    if (local[(size_t) s].chord >= 0)
                    {
                        if (firstChord < 0) firstChord = s;
                        lastChord = s;
                    }

                for (int s = 0; s < (int) local.size(); ++s)
                {
                    const auto& seg = local[(size_t) s];
                    const bool rest = seg.chord < 0;

                    struct Piece { int start, ticks, written; std::vector<std::pair<int, int>> levels; };   // levels: n, m outer to inner
                    std::vector<Piece> ps;
                    // In a written group (and the groups inside it): cut at its inner groups; each stretch in written ticks
                    // (N in the time of M of every group around it), any note value that fits, split first at its places.
                    std::function<void (int, int, int, std::vector<std::pair<int, int>>&)> exactPieces =
                        [&] (int bi, int a, int e, std::vector<std::pair<int, int>>& levels)
                    {
                        const auto& bk = blocks[(size_t) bi];
                        levels.push_back ({ bk.n, bk.m });
                        const int start = bk.fromTick - b0;
                        std::vector<int> cuts { a, e };
                        std::vector<int> inner;
                        for (size_t c = 0; c < blocks.size(); ++c)
                            if (blocks[c].parent == bi && blocks[c].ok)
                            {
                                inner.push_back ((int) c);
                                for (int t : { blocks[c].fromTick - b0, blocks[c].endTick - b0 })
                                    if (t > a && t < e) cuts.push_back (t);
                            }
                        std::sort (cuts.begin(), cuts.end());
                        cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());
                        for (size_t c = 0; c + 1 < cuts.size(); ++c)
                        {
                            const int x = cuts[c], y = cuts[c + 1];
                            int child = -1;
                            for (int ci : inner)
                                if (blocks[(size_t) ci].fromTick - b0 <= x && y <= blocks[(size_t) ci].endTick - b0) child = ci;
                            if (child >= 0) { exactPieces (child, x, y, levels); continue; }
                            const long long nn = bk.nn, mm = bk.mm;
                            const int place = bk.unit();
                            std::vector<std::pair<int, int>> out;
                            splitSpan ((int) ((x - start) * nn / mm), (int) ((y - start) * nn / mm), std::max (1, place >> bk.fine),
                                       [place] (int t) { int lv = 1; for (int d = place; d > 0 && t % d != 0; d /= 2) ++lv; return t == 0 ? 0 : lv; },
                                       [rest] (int, int d) { int value = 0, dots = 0; return noteValue (d, value, dots) && ! (rest && dots); },
                                       out);
                            for (auto [s0, d] : out)
                                ps.push_back ({ start + (int) (s0 * mm / nn), (int) (d * mm / nn), d, levels });
                        }
                        levels.pop_back();
                    };
                    std::vector<int> cuts { seg.start };
                    for (const auto& r : regions)
                        for (int c : { r.start, r.end })
                            if (c > seg.start && c < seg.end) cuts.push_back (c);
                    std::sort (cuts.begin(), cuts.end());
                    cuts.erase (std::unique (cuts.begin(), cuts.end()), cuts.end());   // two triplet beats share an edge
                    cuts.push_back (seg.end);
                    for (size_t c = 0; c + 1 < cuts.size(); ++c)
                    {
                        const int a = cuts[c], e = cuts[c + 1];
                        std::vector<std::pair<int, int>> out;
                        if (const auto* r = regionAt (a); r != nullptr && r->exact)
                        {
                            std::vector<std::pair<int, int>> levels;
                            exactPieces (r->block, a, e, levels);
                        }
                        else if (r != nullptr)
                        {
                            const int len = r->written;
                            splitSpan ((a - r->start) * 3 / 2, (e - r->start) * 3 / 2, k16th,
                                       [len] (int t) { return tripletLevel (t, len); },
                                       [rest, len] (int s0, int d) { return fitsTriplet (s0, d, rest, len); }, out);
                            for (auto [s0, d] : out) ps.push_back ({ r->start + s0 * 2 / 3, d * 2 / 3, d, { { r->tuplet, r->normal } } });
                        }
                        else
                        {
                            splitSpan (a, e, k64th, [&meter] (int t) { return meter.level (t); },
                                       [&meter, rest] (int s0, int d) { return fitsStraight (meter, s0, d, rest); }, out);
                            for (auto [s0, d] : out) ps.push_back ({ s0, d, d, {} });
                        }
                    }

                    for (size_t p = 0; p < ps.size(); ++p)
                    {
                        Event e;
                        e.start = ps[p].start;
                        e.ticks = ps[p].ticks;
                        const auto& levels = ps[p].levels;
                        e.tuplet = levels.empty() ? 0 : levels[0].first;
                        e.tupletNormal = levels.empty() ? 0 : levels[0].second;
                        for (size_t k = 1; k < levels.size(); ++k) e.innerTuplets.push_back ({ levels[k].first, levels[k].second });
                        if (! noteValue (ps[p].written, e.value, e.dots)) { e.value = 64; e.dots = 0; }
                        e.rest = rest;
                        e.hidden = rest && v == 1 && (s < firstChord || s > lastChord);
                        if (! rest)
                        {
                            const auto& ch = chords[v][(size_t) seg.chord];
                            const bool firstPiece = p == 0 && ! seg.before, lastPiece = p + 1 == ps.size() && ! seg.after;
                            for (int i : ch.notes)
                            {
                                auto n = makeNote (w[(size_t) i], i, false);
                                n.tieStop = ! firstPiece;
                                n.tieStart = ! lastPiece;
                                n.firstPiece = firstPiece;
                                if (! firstPiece) { n.bend = 0.0; n.preBend = n.releaseLater = n.release = false; n.slideIn = 0; }
                                if (! lastPiece) n.slideOut = 0;
                                const Ref r { b, v, (int) events.size(), (int) e.notes.size() };
                                if (firstPiece) pieces[(size_t) i].first = r;
                                if (lastPiece) pieces[(size_t) i].second = r;
                                e.notes.push_back (n);
                            }
                            if (firstPiece)
                                for (int i : ch.notes)
                                    if (w[(size_t) i].graceMidi >= 0) e.graces.push_back (makeNote (w[(size_t) i], i, true));
                        }
                        events.push_back (e);
                    }
                }

                for (const auto& r : regions)
                {
                    Event* a = nullptr;
                    Event* z = nullptr;
                    for (auto& e : events)
                        if (e.start >= r.start && e.start < r.end) { if (a == nullptr) a = &e; z = &e; }
                    if (a != nullptr) { a->tupletStart = true; z->tupletStop = true; }
                }
                // The groups inside them: a bracket of their own, on their level.
                for (const auto& r : regions)
                    for (size_t c = 0; r.block >= 0 && c < blocks.size(); ++c)
                    {
                        const auto& bk = blocks[c];
                        if (! bk.ok || bk.parent < 0 || outerOf ((int) c) != r.block) continue;
                        Event* a = nullptr;
                        Event* z = nullptr;
                        for (auto& e : events)
                            if (e.start >= bk.fromTick - b0 && e.start < bk.endTick - b0 && (int) e.innerTuplets.size() >= bk.level)
                            {
                                if (a == nullptr) a = &e;
                                z = &e;
                            }
                        if (a != nullptr)
                        {
                            a->innerTuplets[(size_t) bk.level - 1].start = true;
                            z->innerTuplets[(size_t) bk.level - 1].stop = true;
                        }
                    }
            }
        }

        // ---- 6. 8va over very high passages (bars with one voice): a run of notes all at or above the first ledger
        // line above the staff, reaching above the third one, is written an octave lower.
        {
            std::vector<Ref> run;
            int highest = -99;
            auto close = [&]
            {
                while (! run.empty() && score.event (run.back()).rest) run.pop_back();
                if (! run.empty() && highest >= 15)
                {
                    for (const auto& r : run)
                    {
                        auto& e = score.bars[(size_t) r.bar].voices[0].events[(size_t) r.event];
                        e.octaveShift = true;
                        for (auto& n : e.notes) n.pitch.octave -= 1;
                        for (auto& g : e.graces) g.pitch.octave -= 1;
                    }
                    score.spans.push_back ({ Span::Octave, run.front(), run.back(), "8va" });
                }
                run.clear();
                highest = -99;
            };
            for (int b = 0; b < bars; ++b)
            {
                const auto& bar = score.bars[(size_t) b];
                if (bar.voices.size() > 1) { close(); continue; }
                for (int e = 0; e < (int) bar.voices[0].events.size(); ++e)
                {
                    const auto& ev = bar.voices[0].events[(size_t) e];
                    if (ev.rest)
                    {
                        if (ev.ticks >= bar.ticks) close();
                        else if (! run.empty()) run.push_back ({ b, 0, e, -1 });
                        continue;
                    }
                    int lo = 99, hi = -99;
                    for (const auto& n : ev.notes) { lo = std::min (lo, n.pitch.position()); hi = std::max (hi, n.pitch.position()); }
                    for (const auto& g : ev.graces) lo = std::min (lo, g.pitch.position());
                    if (lo < 10) { close(); continue; }
                    run.push_back ({ b, 0, e, -1 });
                    highest = std::max (highest, hi);
                }
            }
            close();
        }

        // ---- 7. Accidentals: a sign lasts to the bar line on its line or space; a tied note needs none; a reminder
        // sign (in brackets) the bar after a sign, and when the same letter has another sign in another octave.
        {
            std::set<std::pair<int, int>> previous;
            for (auto& bar : score.bars)
            {
                struct Item { int start, order; Note* n; };
                std::vector<Item> items;
                for (int v = 0; v < (int) bar.voices.size(); ++v)
                    for (auto& e : bar.voices[(size_t) v].events)
                    {
                        for (auto& g : e.graces) items.push_back ({ e.start, v, &g });
                        for (auto& n : e.notes) items.push_back ({ e.start, 2 + v, &n });
                    }
                std::stable_sort (items.begin(), items.end(), [] (const Item& a, const Item& b)
                {
                    return a.start < b.start || (a.start == b.start && a.order < b.order);
                });

                std::map<std::pair<int, int>, int> state;
                std::set<std::pair<int, int>> signed_, touched;
                for (auto& it : items)
                {
                    auto& n = *it.n;
                    if (n.tieStop) continue;
                    const std::pair<int, int> line { n.pitch.step, n.pitch.octave };
                    const int key = keyAlter (n.pitch.step, bar.fifths);
                    const auto found = state.find (line);
                    const int current = found == state.end() ? key : found->second;
                    if (n.pitch.alter != current)
                    {
                        n.accidental = n.pitch.alter;
                        state[line] = n.pitch.alter;
                        signed_.insert (line);
                    }
                    else if (touched.count (line) == 0)
                    {
                        bool remind = previous.count (line) > 0 && n.pitch.alter == key;
                        for (const auto& [l, a] : state)
                            if (l.first == line.first && l.second != line.second && a != n.pitch.alter) remind = true;
                        if (remind)
                        {
                            n.accidental = n.pitch.alter;
                            n.cautionary = true;
                        }
                    }
                    touched.insert (line);
                }
                previous = signed_;
            }
        }

        // ---- 8. Beams by the beat (6/8: the dotted quarter): plain 8ths go four to a half bar in 4/4, and across the
        // whole bar in 2/4 and 3/4. Then stems.
        for (size_t barIndex = 0; barIndex < score.bars.size(); ++barIndex)
            for (auto& voice : score.bars[barIndex].voices)
            {
                const Meter& meter = meterOf ((int) barIndex);
                auto& ev = voice.events;
                const int span = meter.num == 4 && meter.den == 4 ? kHalf : meter.den == 4 && meter.bar <= 3 * kBeat ? meter.bar : 0;
                std::map<int, int> count;
                std::map<int, bool> plain;
                if (span > 0)
                    for (const auto& e : ev)
                    {
                        const int h = e.start / span;
                        ++count[h];
                        if (plain.count (h) == 0) plain[h] = true;
                        if (e.rest || e.value != 8 || e.dots || e.tuplet) plain[h] = false;
                    }
                // A tuplet is one beam group (7 in 2 beats goes across the beat).
                std::vector<int> tupletGroup (ev.size(), -1);
                for (size_t k = 0, id = 0, open = 0; k < ev.size(); ++k)
                {
                    if (ev[k].tupletStart) { open = 1; ++id; }
                    if (open) tupletGroup[k] = (int) id;
                    if (ev[k].tupletStop) open = 0;
                }
                auto group = [&] (size_t k)
                {
                    const auto& e = ev[k];
                    if (tupletGroup[k] >= 0) return 2000000000 - tupletGroup[k];
                    if (span > 0 && plain[e.start / span] && count[e.start / span] == span / kEighth) return 1000 + e.start / span;
                    return meter.beatStart (e.start);
                };
                auto beams = [] (const Event& e) { return e.value == 8 ? 1 : e.value == 16 ? 2 : e.value == 32 ? 3 : e.value == 64 ? 4 : 0; };

                for (size_t i = 0; i < ev.size();)
                {
                    if (ev[i].rest || beams (ev[i]) == 0) { ++i; continue; }
                    size_t j = i + 1;
                    while (j < ev.size() && ! ev[j].rest && beams (ev[j]) > 0 && group (j) == group (i)) ++j;
                    if (j - i >= 2)
                        for (size_t m = i; m < j; ++m)
                        {
                            ev[m].beam[0] = m == i ? Event::Begin : m + 1 == j ? Event::End : Event::Continue;
                            for (int l = 2; l <= 4; ++l)
                            {
                                auto& b = ev[m].beam[l - 1];
                                if (beams (ev[m]) < l) continue;
                                const bool prev = m > i && beams (ev[m - 1]) >= l;
                                const bool next = m + 1 < j && beams (ev[m + 1]) >= l;
                                if (prev && next)  b = Event::Continue;
                                else if (prev)     b = Event::End;
                                else if (next)     b = Event::Begin;
                                else if (m == i)   b = Event::HookForward;
                                else if (m + 1 == j) b = Event::HookBack;
                                else b = ((ev[m].start + ev[m].ticks) % (kBeat / 2) == 0) ? Event::HookBack : Event::HookForward;
                            }
                        }
                    i = j;
                }
            }

        for (auto& bar : score.bars)
        {
            if (bar.voices.size() > 1)
            {
                for (auto& e : bar.voices[0].events) e.stemUp = true;
                for (auto& e : bar.voices[1].events) e.stemUp = false;
                continue;
            }
            // One voice: the note furthest from the middle line decides, for a whole beam group (a tie: down).
            auto& ev = bar.voices[0].events;
            for (size_t i = 0; i < ev.size();)
            {
                size_t j = i + 1;
                if (ev[i].beam[0] == Event::Begin)
                    while (j < ev.size() && ev[j - 1].beam[0] != Event::End) ++j;
                int lo = 99, hi = -99;
                for (size_t m = i; m < j; ++m)
                    for (const auto& n : ev[m].notes) { lo = std::min (lo, n.pitch.position()); hi = std::max (hi, n.pitch.position()); }
                const bool up = lo != 99 && (4 - lo) > (hi - 4);
                for (size_t m = i; m < j; ++m) ev[m].stemUp = up;
                i = j;
            }
        }

        // ---- 9. Marks over notes
        {
            std::vector<int> next (w.size(), -1), prev (w.size(), -1);
            for (size_t i = 0; i < w.size(); ++i)
            {
                const int from = w[i].legatoFrom;
                if (from < 0 || w[(size_t) from].voice != w[i].voice || next[(size_t) from] >= 0) continue;
                if (! pieces[(size_t) from].first.valid() || ! pieces[i].first.valid()) continue;
                if (w[i].slideLine)
                    score.spans.push_back ({ Span::SlideLine, pieces[(size_t) from].second, pieces[i].first, "" });
                if (w[i].noSlur) continue;   // picked again: no slur
                next[(size_t) from] = (int) i;
                prev[i] = from;
                if (! w[i].legatoLabel.empty())
                    score.spans.push_back ({ Span::Legato, pieces[(size_t) from].first, pieces[i].first, w[i].legatoLabel });
            }
            for (size_t i = 0; i < w.size(); ++i)
                if (prev[i] < 0 && next[i] >= 0)
                {
                    int last = (int) i;
                    while (next[(size_t) last] >= 0) last = next[(size_t) last];
                    score.spans.push_back ({ Span::Slur, pieces[i].first, pieces[(size_t) last].first, "" });
                }

            auto eventRef = [] (Ref r) { r.note = -1; return r; };
            for (size_t i = 0; i < w.size(); ++i)
            {
                if (! pieces[i].first.valid() || ! pieces[i].second.valid()) continue;
                if (w[i].src->vibrato)
                    score.spans.push_back ({ Span::Vibrato, eventRef (pieces[i].first), eventRef (pieces[i].second), "" });
                // T over a tap; H or P over a hammer-on or pull-off that has no note before it to slur from.
                const auto t = w[i].src->technique;
                if (w[i].firstOfSource && (t == Technique::Tap || ((t == Technique::HammerOn || t == Technique::PullOff) && prev[i] < 0)))
                    score.spans.push_back ({ Span::Letter, eventRef (pieces[i].first), eventRef (pieces[i].first),
                                             t == Technique::Tap ? "T" : t == Technique::HammerOn ? "H" : "P" });
            }

            // Runs: palm mute, let ring and harmonics over notes less than a beat apart. A note without the mark
            // that starts later ends the run (a palm-muted chug, an open chord, the next chug = two "P.M.").
            auto runs = [&] (Span::Kind kind, const char* label, const std::function<bool (const Written&)>& has)
            {
                int from = -1, to = -1, end = INT_MIN, lastStart = INT_MIN;
                auto flush = [&]
                {
                    if (from >= 0)
                        score.spans.push_back ({ kind, eventRef (pieces[(size_t) from].first), eventRef (pieces[(size_t) to].second), label });
                    from = to = -1;
                    end = INT_MIN;
                };
                for (size_t i = 0; i < w.size(); ++i)
                {
                    if (! has (w[i]))
                    {
                        if (from >= 0 && w[i].start > lastStart) flush();
                        continue;
                    }
                    if (! pieces[i].first.valid() || ! pieces[i].second.valid()) continue;
                    if (from >= 0 && w[i].start - end > kBeat) flush();
                    if (from < 0) from = (int) i;
                    lastStart = w[i].start;
                    if (w[i].end >= end) { to = (int) i; end = w[i].end; }
                }
                flush();
            };
            runs (Span::PalmMute, "P.M.", [] (const Written& x) { return x.src->palmMute; });
            runs (Span::LetRing, "let ring", [] (const Written& x) { return x.src->letRing; });
            runs (Span::Harmonic, "N.H.", [] (const Written& x) { return x.src->technique == Technique::NaturalHarmonic; });
            runs (Span::PinchHarmonic, "P.H.", [] (const Written& x) { return x.src->technique == Technique::PinchHarmonic; });
        }

        // ---- 10. Chord symbols, spelled like the notes they name
        for (const auto& c : timeline)
        {
            const int tick = std::clamp ((int) std::lround (c.start * kBeat), 0, total - 1);
            auto noteName = [&] (int pc, std::string fallback)
            {
                std::map<std::pair<int, int>, int> votes;
                for (const auto& x : w)
                    if (x.start < (int) std::lround (c.end * kBeat) && x.end > tick && x.midi % 12 == pc)
                    {
                        const auto s = spellingOf (x.midi, x.fifthsPos);
                        ++votes[{ s.step, s.alter }];
                    }
                if (votes.empty()) return fallback;
                const auto best = std::max_element (votes.begin(), votes.end(), [] (auto& a, auto& b) { return a.second < b.second; })->first;
                return std::string (1, "CDEFGAB"[best.first]) + (best.second > 0 ? "#" : best.second < 0 ? "b" : "");
            };
            auto readNote = [] (const std::string& s, size_t& i) -> int
            {
                static const int pcs[7] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
                if (i >= s.size() || s[i] < 'A' || s[i] > 'G') return -1;
                int pc = pcs[s[i++] - 'A'];
                while (i < s.size() && (s[i] == '#' || s[i] == 'b')) pc += s[i++] == '#' ? 1 : -1;
                return ((pc % 12) + 12) % 12;
            };
            size_t i = 0;
            const int root = readNote (c.name, i);
            std::string name = c.name;
            if (root >= 0)
            {
                std::string rest = c.name.substr (i), bass;
                const auto slash = rest.rfind ('/');
                if (slash != std::string::npos)
                {
                    size_t j = slash + 1;
                    const int b = readNote (rest, j);
                    if (b >= 0 && j == rest.size())
                    {
                        bass = "/" + noteName (b, rest.substr (slash + 1));
                        rest = rest.substr (0, slash);
                    }
                }
                name = noteName (root, c.name.substr (0, i)) + rest + bass;
            }
            const size_t bar = barOf (tick);
            score.bars[bar].chords.push_back ({ tick - barStarts[bar], name });
        }

        // A pickup bar: its events from its own start (they were counted from where the full bar would start).
        if (const int lead = meterOf (0).bar - (barStarts[1] - barStarts[0]); lead > 0 && ! score.bars.empty())
        {
            auto& first = score.bars[0];
            for (auto& v : first.voices)
                for (auto& e : v.events) e.start -= lead;
            first.ticks -= lead;
            first.pickup = true;
        }
        return score;
    }
}
