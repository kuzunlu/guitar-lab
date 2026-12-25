#include "Midi/PolyPart.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace gl
{
    namespace
    {
        constexpr double kNear = 1.0e-7;   // beats: closer than this = the same moment

        struct Leaf { double from = 0.0, to = 0.0; bool rest = true; int chance = 100; };

        void leavesOf (const PolyNode& node, double from, double length, std::vector<Leaf>& out)
        {
            if (node.parts.empty()) { out.push_back ({ from, from + length, node.rest, node.chance }); return; }
            const double part = length / (double) node.parts.size();
            for (size_t k = 0; k < node.parts.size(); ++k) leavesOf (node.parts[k], from + part * (double) k, part, out);
        }

        // The leaves inside [from, to): one that started before is silent here, one that goes on ends at `to`.
        std::vector<Leaf> cut (const std::vector<Leaf>& leaves, double from, double to)
        {
            std::vector<Leaf> out;
            for (auto l : leaves)
            {
                if (l.to <= from + kNear || l.from >= to - kNear) continue;
                if (l.from < from - kNear) l.rest = true;
                l.from = std::max (l.from, from);
                l.to = std::min (l.to, to);
                out.push_back (l);
            }
            return out;
        }

        // The leaves (they fill [from, from + length)) as one node of even splits.
        bool build (const std::vector<Leaf>& leaves, double from, double length, int depth, PolyNode& out)
        {
            out = PolyNode();
            if (std::all_of (leaves.begin(), leaves.end(), [] (const Leaf& l) { return l.rest; }))
            {
                // Silent: its parts stay when they are all as long (places to put hits), else one rest.
                const double part = length / (double) std::max<size_t> (1, leaves.size());
                bool even = leaves.size() > 1 && (int) leaves.size() <= kMaxPolyGroup;
                for (const auto& l : leaves) even = even && std::abs (l.to - l.from - part) < kNear;
                if (even) out.parts.resize (leaves.size());
                for (auto& r : out.parts) r.rest = true;
                out.rest = ! even;
                return true;
            }
            if (leaves.size() == 1) { out.chance = leaves[0].chance; return true; }
            if (depth >= 4) return false;

            auto isEdge = [&] (double t) { return std::any_of (leaves.begin(), leaves.end(), [t] (const Leaf& l) { return std::abs (l.from - t) < kNear; }); };
            auto split = [&] (int n)
            {
                PolyNode node;
                const double part = length / n;
                for (int k = 0; k < n; ++k)
                {
                    PolyNode child;
                    if (! build (cut (leaves, from + part * k, from + part * (k + 1)), from + part * k, part, depth + 1, child)) return false;
                    node.parts.push_back (std::move (child));
                }
                out = std::move (node);
                return true;
            };
            // A split where every part starts with a hit or rest that is there: nothing is cut.
            for (int n = std::min (kMaxPolyGroup, (int) leaves.size()); n >= 2; --n)
            {
                bool all = true;
                for (int k = 1; k < n && all; ++k) all = isEdge (from + length * k / n);
                if (all && split (n)) return true;
            }
            // Else the coarsest even split with every hit at the start of a part.
            for (int n = 2; n <= kMaxPolyGroup; ++n)
            {
                const double part = length / n;
                PolyNode node;
                node.parts.resize ((size_t) n);
                for (auto& r : node.parts) r.rest = true;
                bool all = true;
                for (const auto& l : leaves)
                {
                    if (l.rest) continue;
                    const int k = (int) std::lround ((l.from - from) / part);
                    if (k < 0 || k >= n || std::abs (from + part * k - l.from) > kNear) { all = false; break; }
                    node.parts[(size_t) k].rest = false;
                    node.parts[(size_t) k].chance = l.chance;
                }
                if (all) { out = std::move (node); return true; }
            }
            // Else groups inside a group (9ths and 8ths in one step).
            if (depth < 2)
                for (int n = 2; n <= 12; ++n)
                    if (split (n)) return true;
            return false;
        }

        // The new leaves for [from, to), in the layer's own time.
        struct Edit { double from = 0.0, to = 0.0; std::vector<Leaf> leaves; };

        bool put (PolyNode& node, double from, double length, const Edit& e, bool keepParts)
        {
            const double to = from + length;
            if (to <= e.from + kNear || from >= e.to - kNear) return true;   // not in the piece
            if (! node.parts.empty())
            {
                const double part = length / (double) node.parts.size();
                const bool whole = e.from <= from + kNear && e.to >= to - kNear;
                // Its parts stay when every new hit lies inside one of them.
                bool fits = ! whole;
                for (const auto& l : e.leaves)
                {
                    if (l.rest || l.from < from - kNear || l.from >= to - kNear) continue;
                    const double end = from + part * (std::floor ((l.from - from) / part + 1.0e-6) + 1.0);
                    if (l.to > end + kNear) fits = false;
                }
                if (fits || keepParts)
                {
                    auto next = node;
                    bool done = true;
                    for (size_t k = 0; k < next.parts.size() && done; ++k) done = put (next.parts[k], from + part * (double) k, part, e, false);
                    if (done) { node = std::move (next); return true; }
                    if (keepParts) return false;
                }
            }
            std::vector<Leaf> before, all;
            leavesOf (node, from, length, before);
            for (const auto& l : before)
            {
                if (l.to <= e.from + kNear || l.from >= e.to - kNear) { all.push_back (l); continue; }
                if (l.from < e.from - kNear) all.push_back ({ l.from, e.from, l.rest, l.chance });
                if (l.to > e.to + kNear)     all.push_back ({ e.to, l.to, true, 100 });
            }
            for (const auto& l : cut (e.leaves, from, to)) all.push_back (l);
            std::sort (all.begin(), all.end(), [] (const Leaf& a, const Leaf& b) { return a.from < b.from; });
            PolyNode made;
            if (! build (all, from, length, 0, made)) return false;
            node = std::move (made);
            return true;
        }
    }

    std::vector<PolyPartHit> polyPartOf (const Polyrhythm& p, int layer, double from, double to)
    {
        std::vector<PolyPartHit> out;
        if (layer < 0 || layer >= p.numLayers || to <= from + kNear) return out;
        const auto& l = p.layers[(size_t) layer];
        polyForEachHit (p, layer, from - kNear, to, [&] (double t, int k, long long, double beats)
        {
            if (t >= to - kNear) return;
            const double at = std::max (0.0, t - from);
            if (out.empty() && at > kNear) out.push_back ({ 0.0, at, true, 100 });   // what sounds there started before
            out.push_back ({ at, std::min (beats, to - from - at), l.hitRest[(size_t) k] != 0, (int) l.hitChance[(size_t) k] });
        });
        if (out.empty()) out.push_back ({ 0.0, to - from, true, 100 });
        return out;
    }

    bool polyPutPart (Polyrhythm& p, int layer, double at, double beats, const std::vector<PolyPartHit>& hits)
    {
        if (layer < 0 || layer >= p.numLayers || beats <= kNear) return false;
        auto next = p.layers[(size_t) layer];
        const double length = polyLayerBeats (p, layer);
        beats = std::min (beats, length);
        double start = std::fmod (at - next.offset, length);
        if (start < 0.0) start += length;
        if (start > length - kNear) start = 0.0;

        std::vector<Leaf> leaves;
        for (const auto& h : hits)
            if (h.at < beats - kNear) leaves.push_back ({ start + h.at, start + std::min (beats, h.at + h.length), h.rest, h.chance });

        auto steps = polyStepsOf (next);
        const bool bars = next.loops > 1 && (int) steps.size() == next.loops;
        // Over the end of the layer it goes on at its start (the layer comes round again there).
        for (double round : { 0.0, length })
        {
            Edit e { std::max (0.0, start - round), std::min (length, start + beats - round), leaves };
            if (e.to <= e.from + kNear) continue;
            for (auto& l : e.leaves) { l.from -= round; l.to -= round; }
            e.leaves = cut (e.leaves, e.from, e.to);
            for (size_t k = 0; k < steps.size(); ++k)
            {
                const double from  = bars ? polyLoopStart (next, (int) k) : (double) k / (double) steps.size();
                const double share = bars ? polyLoopShare (next, (int) k) : 1.0 / (double) steps.size();
                if (! put (steps[k], from * length, share * length, e, bars)) return false;
            }
        }
        if (! polyStoreSteps (next, steps)) return false;
        p.layers[(size_t) layer] = next;
        return true;
    }

    bool polySilencePart (Polyrhythm& p, int layer, double from, double to)
    {
        if (layer < 0 || layer >= p.numLayers) return false;
        std::vector<int> found;
        polyForEachHit (p, layer, from - kNear, to - kNear, [&] (double, int k, long long, double)
        {
            if (! p.layers[(size_t) layer].hitRest[(size_t) k] && std::find (found.begin(), found.end(), k) == found.end()) found.push_back (k);
        });
        for (int k : found) polyToggleRest (p.layers[(size_t) layer], k);
        return ! found.empty();
    }

    std::string polyPartToText (const PolyPart& part)
    {
        std::ostringstream s;
        s.precision (15);
        s << "PART 1\nB " << part.beats << '\n';
        for (const auto& row : part.rows)
        {
            s << "R\n";
            for (const auto& h : row) s << "H " << h.at << ' ' << h.length << ' ' << (h.rest ? 1 : 0) << ' ' << h.chance << '\n';
        }
        return s.str();
    }

    bool polyPartFromText (const std::string& text, PolyPart& part)
    {
        std::istringstream in (text);
        std::string line;
        if (! std::getline (in, line) || line.rfind ("PART 1", 0) != 0) return false;
        PolyPart read;
        while (std::getline (in, line))
        {
            std::istringstream ls (line);
            std::string tag;
            ls >> tag;
            if (tag == "B") ls >> read.beats;
            else if (tag == "R") read.rows.emplace_back();
            else if (tag == "H" && ! read.rows.empty())
            {
                PolyPartHit h;
                int rest = 0;
                if (! (ls >> h.at >> h.length >> rest >> h.chance)) return false;
                h.rest = rest != 0;
                h.chance = std::clamp (h.chance, 1, 100);
                if (! (h.at >= 0.0 && h.length > 0.0 && h.at + h.length <= read.beats + kNear)) return false;
                read.rows.back().push_back (h);
            }
        }
        if (! (read.beats > kNear && read.beats < 100000.0) || read.rows.empty() || (int) read.rows.size() > kMaxPolyLayers) return false;
        part = std::move (read);
        return true;
    }
}
