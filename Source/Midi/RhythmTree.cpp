#include "Midi/RhythmTree.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

namespace gl
{
    namespace
    {
        constexpr double kEps = 1.0e-6;

        // A node `real` beats long from `at`, written `written` quarter notes long (real times n / m of the tuplets
        // around it); `place` = the written place of the innermost tuplet around it (0 = none).
        void walk (const PolyNode& n, double at, double real, double written, double place, int beatUnit,
                   std::vector<TupletGroup>& chain, std::vector<RhythmLeaf>& out)
        {
            if (n.parts.empty()) { out.push_back ({ at, real, n.rest, n.chance, n.tag, chain }); return; }
            const int k = (int) n.parts.size();
            if (k == 1) { walk (n.parts[0], at, real, written, place, beatUnit, chain, out); return; }
            // As tupletNormalOf: the first group by the time signature's beats, a group inside one by the places above.
            const int m = tupletNormal (k, chain.empty() ? written * beatUnit / 4.0 : written / place);
            const bool tuplet = m != k;
            if (tuplet) chain.push_back ({ k, real, at });
            const double partWritten = written / (tuplet ? m : k);
            for (int i = 0; i < k; ++i)
                walk (n.parts[(size_t) i], at + real * i / k, real / k, partWritten, tuplet ? partWritten : place, beatUnit, chain, out);
            if (tuplet) chain.pop_back();
        }

        bool samePrefix (const std::vector<TupletGroup>& a, const std::vector<TupletGroup>& b, size_t count)
        {
            if (a.size() < count || b.size() < count) return false;
            for (size_t k = 0; k < count; ++k)
                if (! sameTupletGroup (a[k], b[k])) return false;
            return true;
        }
    }

    std::vector<RhythmLeaf> rhythmLeaves (const std::vector<PolyNode>& steps, double from, double stepBeats, int beatUnit)
    {
        std::vector<RhythmLeaf> out;
        std::vector<TupletGroup> chain;
        for (size_t i = 0; i < steps.size(); ++i)
            walk (steps[i], from + stepBeats * (double) i, stepBeats, stepBeats, 0.0, beatUnit, chain, out);
        return out;
    }

    bool rhythmOfNotes (const Phrase& p, const std::vector<int>& chosen, RhythmSelection& out, std::string* error, double wanted)
    {
        auto fail = [error] (const std::string& why) { if (error != nullptr) *error = why; return false; };
        out = {};
        for (int i : chosen)
            if (i >= 0 && i < (int) p.notes.size() && std::find (out.notes.begin(), out.notes.end(), i) == out.notes.end())
                out.notes.push_back (i);
        if (out.notes.empty()) return fail ("Select notes first (click, Ctrl + click or drag a box).");

        // Where each note is written: a strummed chord's notes at the chord's first start.
        std::map<int, double> chordStart;
        for (int i : out.notes)
            if (const auto& n = p.notes[(size_t) i]; n.group >= 0)
                chordStart[n.group] = chordStart.count (n.group) ? std::min (chordStart[n.group], n.start) : n.start;
        auto startOf = [&] (int i)
        {
            const auto& n = p.notes[(size_t) i];
            return n.group >= 0 ? chordStart[n.group] : n.start;
        };

        // Where something starts or ends: the blocks are cut there.
        std::vector<double> points;
        double first = 1.0e18, last = -1.0e18;
        for (int i : out.notes)
        {
            const auto& n = p.notes[(size_t) i];
            points.push_back (startOf (i));
            points.push_back (n.start + n.length);
            first = std::min (first, startOf (i));
            last = std::max ({ last, n.start + n.length, startOf (i) + 1.0e-3 });
        }

        // The steps: the shortest beat of the bars it is in (a quarter in 4/4, an 8th in 7/8), or the span of the tuplets
        // longer than that (3 in 2 beats: steps of 2 beats), which must all be as long and line up.
        double step = 1.0e9;
        for (int b = p.barAt (first); b <= p.barAt (last - 1.0e-6); ++b) step = std::min (step, 4.0 / p.meterAt (b).beatUnit);
        out.beatUnit = (int) std::lround (4.0 / step);
        double anchor = p.barStart (p.barAt (first));
        bool longGroup = false;
        for (int i : out.notes)
        {
            const auto& n = p.notes[(size_t) i];
            if (n.tuplet < 2 || n.tupletSpan <= step + kEps) continue;
            if (! longGroup) { step = n.tupletSpan; anchor = n.tupletFrom; longGroup = true; continue; }
            const double k = (n.tupletFrom - anchor) / step;
            if (std::abs (n.tupletSpan - step) > kEps || std::abs (k - std::round (k)) > kEps)
                return fail ("The selected notes have tuplets of different lengths, or tuplets that do not line up: "
                             "select one of them at a time.");
        }
        if (wanted > kEps)
        {
            const double k = wanted / step;
            if (k < 1.0 - kEps || std::abs (k - std::round (k)) > kEps)
                return fail ("These notes have a tuplet over " + std::to_string ((int) std::lround (step * out.beatUnit / 4.0))
                             + " beats: the steps must be as long, or 2, 3 ... times as long.");
            step = wanted;
        }
        out.stepBeats = step;
        out.from = anchor + std::floor ((first - anchor) / step + kEps) * step;
        const int count = std::max (1, (int) std::ceil ((last - out.from) / step - kEps));
        if (count > kMaxPolyPulses)
            return fail ("Too long: the step editor holds up to " + std::to_string (kMaxPolyPulses) + " steps ("
                         + std::to_string (count) + " here). Select fewer notes.");

        std::vector<std::vector<TupletGroup>> chains;
        for (int i : out.notes) chains.push_back (tupletChain (p.notes[(size_t) i]));

        // A block from `a`, `len` beats long, inside the groups `prefix` (level = how many). It is the tuplet group of
        // the next level when one fills it exactly; else it splits into the fewest even parts that put every start and
        // end on a part's edge (groups inside it each one part), or (no such split) that put some of them there.
        std::function<PolyNode (double, double, const std::vector<TupletGroup>&, int)> build =
            [&] (double a, double len, const std::vector<TupletGroup>& prefix, int depth) -> PolyNode
        {
            PolyNode node;
            const size_t level = prefix.size();
            std::vector<TupletGroup> groups;
            for (const auto& c : chains)
                if (c.size() > level && samePrefix (c, prefix, level) && c[level].from > a - kEps && c[level].from + c[level].span < a + len + kEps
                    && std::none_of (groups.begin(), groups.end(), [&] (const TupletGroup& g) { return sameTupletGroup (g, c[level]); }))
                    groups.push_back (c[level]);
            for (const auto& g : groups)
                if (std::abs (g.from - a) < kEps && std::abs (g.span - len) < kEps && depth < kMaxPolyDepth)
                {
                    auto inner = prefix;
                    inner.push_back (g);
                    for (int k = 0; k < g.n; ++k) node.parts.push_back (build (a + len * k / g.n, len / g.n, inner, depth + 1));
                    return node;
                }

            std::vector<double> inside;
            for (double t : points)
                if (t > a + kEps && t < a + len - kEps
                    && std::none_of (groups.begin(), groups.end(), [t] (const TupletGroup& g) { return t > g.from + kEps && t < g.from + g.span - kEps; }))
                    inside.push_back (t);
            const bool split = (! inside.empty() || ! groups.empty()) && depth < kMaxPolyDepth;
            int parts = 0;
            for (int pass = 0; pass < 2 && split && parts == 0; ++pass)
                for (int k = 2; k <= kMaxPolyGroup && parts == 0; ++k)
                {
                    const double part = len / k;
                    bool ok = true;
                    for (const auto& g : groups)
                    {
                        const double rel = (g.from - a) / part;
                        ok = ok && std::abs (rel - std::round (rel)) < kEps && std::abs (g.span / part - 1.0) < kEps;
                    }
                    int on = 0;
                    for (double t : inside)
                    {
                        const double rel = (t - a) / part;
                        if (std::abs (rel - std::round (rel)) < kEps) ++on;
                        else if (pass == 0) ok = false;
                    }
                    if (ok && (pass == 0 || on > 0)) parts = k;
                }
            if (parts == 0)
            {
                // A block of its own: the notes that start in it (off the grid: snapped to its start).
                node.tag = (int) out.tagStart.size();
                out.tagStart.push_back (a);
                out.tagNotes.emplace_back();
                for (int i : out.notes)
                    if (const double s = startOf (i); s > a - kEps && s < a + len - kEps) out.tagNotes.back().push_back (i);
                node.rest = out.tagNotes.back().empty();
                return node;
            }
            for (int k = 0; k < parts; ++k) node.parts.push_back (build (a + len * k / parts, len / parts, prefix, depth + 1));
            return node;
        };
        for (int s = 0; s < count; ++s) out.steps.push_back (build (out.from + step * s, step, {}, 0));
        return true;
    }

    std::vector<int> writeRhythm (Phrase& p, const RhythmSelection& sel, const std::vector<PolyNode>& steps, bool inOrder, int* leftOut)
    {
        const auto leaves = rhythmLeaves (steps, sel.from, sel.stepBeats, sel.beatUnit);
        const double selEnd = sel.from + sel.stepBeats * (double) steps.size();
        auto valid = [&sel] (int tag) { return tag >= 0 && tag < (int) sel.tagNotes.size(); };
        int nextGroup = p.nextGroup;
        for (const auto& n : p.notes) nextGroup = std::max (nextGroup, n.group + 1);

        // In order: the blocks that had notes, in time order (they were made in time order).
        std::vector<int> columns;
        for (int t = 0; t < (int) sel.tagNotes.size(); ++t)
            if (! sel.tagNotes[(size_t) t].empty()) columns.push_back (t);
        size_t nextColumn = 0;

        std::vector<NoteEvent> made;
        std::map<int, int> usedGroup;   // a chord's group: how often it was used (copies get new groups)
        int lastSource = -1;
        for (size_t li = 0; li < leaves.size(); ++li)
        {
            const auto& leaf = leaves[li];
            if (leaf.rest) continue;
            int src = -1;
            if (inOrder)
                src = nextColumn < columns.size() ? columns[nextColumn++] : -1;
            else
            {
                src = valid (leaf.tag) && ! sel.tagNotes[(size_t) leaf.tag].empty() ? leaf.tag : lastSource;
                for (size_t j = li + 1; src < 0 && j < leaves.size(); ++j)   // nothing before: the next notes
                    if (valid (leaves[j].tag) && ! sel.tagNotes[(size_t) leaves[j].tag].empty()) src = leaves[j].tag;
            }
            if (src < 0) continue;
            lastSource = src;
            const auto& column = sel.tagNotes[(size_t) src];
            double colStart = 1.0e18;
            for (int i : column) colStart = std::min (colStart, p.notes[(size_t) i].start);
            std::map<int, int> groupNow;   // old chord group -> the group of this copy
            for (int i : column)
            {
                auto n = p.notes[(size_t) i];
                const double oldEnd = n.start + n.length;
                n.start = leaf.at + (n.start - colStart);   // a strum keeps its spread
                double end = inOrder ? leaf.at + leaf.length : selEnd;
                for (size_t j = li + 1; ! inOrder && j < leaves.size(); ++j)
                    if (valid (leaves[j].tag) && sel.tagStart[(size_t) leaves[j].tag] > oldEnd - kEps) { end = leaves[j].at; break; }
                n.length = std::max (leaf.length * 0.25, end - n.start);
                if (n.group >= 0)
                {
                    if (! groupNow.count (n.group)) groupNow[n.group] = usedGroup[n.group]++ == 0 ? n.group : nextGroup++;
                    n.group = groupNow[n.group];
                }
                setTupletChain (n, leaf.chain);
                made.push_back (n);
            }
        }
        if (leftOut != nullptr) *leftOut = inOrder ? (int) (columns.size() - std::min (nextColumn, columns.size())) : 0;

        auto gone = sel.notes;
        std::sort (gone.rbegin(), gone.rend());
        for (int i : gone)
            if (i >= 0 && i < (int) p.notes.size()) p.notes.erase (p.notes.begin() + i);
        // A note ends where the next note on its string starts.
        for (auto& n : made)
        {
            for (const auto& o : made)
                if (&o != &n && o.string == n.string && o.start > n.start + 1.0e-3 && o.start < n.start + n.length - 1.0e-9)
                    n.length = o.start - n.start;
            for (const auto& o : p.notes)
                if (o.string == n.string && o.start > n.start + 1.0e-3 && o.start < n.start + n.length - 1.0e-9)
                    n.length = o.start - n.start;
        }
        p.nextGroup = std::max (p.nextGroup, nextGroup);
        p.notes.insert (p.notes.end(), made.begin(), made.end());
        p.sort();

        std::vector<int> indices;
        std::vector<bool> taken (p.notes.size(), false);
        for (const auto& m : made)
            for (size_t i = 0; i < p.notes.size(); ++i)
                if (const auto& n = p.notes[i]; ! taken[i] && n.string == m.string && n.fret == m.fret
                    && std::abs (n.start - m.start) < 1.0e-9 && std::abs (n.length - m.length) < 1.0e-9)
                {
                    taken[i] = true;
                    indices.push_back ((int) i);
                    break;
                }
        return indices;
    }
}
