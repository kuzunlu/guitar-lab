#include "Midi/PolyPart.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <sstream>

namespace gl
{
    namespace
    {
        constexpr double kNear = 1.0e-7;   // beats: closer than this = the same moment

        bool same (double a, double b) { return std::abs (a - b) < kNear; }

        PolyNode& firstLeaf (PolyNode& n) { return n.parts.empty() ? n : firstLeaf (n.parts.front()); }

        int leavesIn (const PolyNode& n)
        {
            if (n.parts.empty()) return 1;
            int all = 0;
            for (const auto& c : n.parts) all += leavesIn (c);
            return all;
        }

        // As a step or a part: a loud bar start keeps its accent there too.
        PolyNode stepOf (const PolyPartItem& item)
        {
            auto node = item.node;
            if (auto& first = firstLeaf (node); item.loud && ! first.rest) first.accent = true;
            return node;
        }

        bool fitsGroup (const PolyNode& n) { return (int) n.parts.size() <= kMaxPolyGroup; }

        // Layers that were in the cycle, or got another length only by a paste or the like (nobody picked it in the Length box),
        // stay in the cycle when they last whole cycles.
        void keepInCycle (const Polyrhythm& was, Polyrhythm& p, const std::vector<PolyPlace>& places)
        {
            for (const auto& place : places)
                if (const auto& l = was.layers[(size_t) place.layer]; l.length > 0.0 ? l.lengthUnit == 0 && l.loops == 1 : ! (l.ownBars && l.loops > 1))
                    polyIntoCycle (p, place.layer);
        }

        // The row as one bar in steps of `size` beats; empty = its blocks do not fit them as they are.
        std::vector<PolyPieceBar> inSteps (const std::vector<PolyPartItem>& row, double size)
        {
            PolyPieceBar bar;
            for (size_t i = 0; i < row.size(); ++i)
            {
                const auto node = stepOf (row[i]);
                const double beats = row[i].beats;
                if (same (beats, size) && fitsGroup (node)) bar.steps.push_back (node);
                else if (! node.parts.empty() && same (beats / (double) node.parts.size(), size)) bar.steps.insert (bar.steps.end(), node.parts.begin(), node.parts.end());
                else if (beats < size)
                {
                    // Several short ones, all as long, share a step.
                    PolyNode group;
                    double sum = 0.0;
                    for (; i < row.size() && same (row[i].beats, beats) && sum < size - kNear; ++i)
                    {
                        group.parts.push_back (stepOf (row[i]));
                        sum += beats;
                        if (! fitsGroup (group.parts.back())) return {};
                    }
                    --i;
                    if (! same (sum, size) || ! fitsGroup (group)) return {};
                    bar.steps.push_back (std::move (group));
                }
                else return {};
            }
            bar.beats = size * (double) bar.steps.size();
            return { std::move (bar) };
        }

        // The row as bars: its whole bars as they are, else a new one wherever the blocks get another length.
        std::vector<PolyPieceBar> asBars (const std::vector<PolyPartItem>& row)
        {
            std::vector<PolyPieceBar> out;
            for (const auto& item : row)
            {
                const bool more = ! out.empty() && ! out.back().real && ! item.bar && fitsGroup (item.node) && fitsGroup (out.back().steps[0])
                    && same (out.back().beats / (double) out.back().steps.size(), item.beats)
                    && (int) out.back().steps.size() < kMaxPolyPulses && out.back().beats + item.beats <= kMaxPolyBar;
                if (! more) out.push_back ({ {}, 0.0, item.bar });
                out.back().steps.push_back (item.bar ? item.node : stepOf (item));
                out.back().beats += item.beats;
            }
            for (auto& bar : out)
                if (bar.steps.size() == 1 && ! bar.steps[0].parts.empty()) { const auto parts = bar.steps[0].parts; bar.steps = parts; }
            return out;
        }
    }

    namespace
    {
        // A block as `cells` equal cells: its parts where they fit, else the hit and silent cells after it. False = its parts do not fit them.
        bool inCells (const PolyNode& node, int cells, std::vector<PolyNode>& out)
        {
            const int parts = (int) node.parts.size();
            if (cells == 1) { out.push_back (node); return true; }
            if (parts == 0)
            {
                PolyNode silent;
                silent.rest = true;
                out.push_back (node);
                out.insert (out.end(), (size_t) cells - 1, silent);
                return true;
            }
            if (cells % parts != 0) return false;
            for (const auto& part : node.parts) if (! inCells (part, cells / parts, out)) return false;
            return true;
        }

        // A row as blocks to put between blocks of `size` beats, all as long as each other.
        std::vector<PolyNode> asBlocks (const std::vector<PolyPartItem>& row, double size)
        {
            if (const auto fits = inSteps (row, size); ! fits.empty()) return fits[0].steps;
            if (row.size() == 1) return { stepOf (row[0]) };
            double most = 0.0, least = 1.0e9, all = 0.0;
            for (const auto& item : row) { most = std::max (most, item.beats); least = std::min (least, item.beats); all += item.beats; }
            std::vector<PolyNode> out;
            if (const auto fits = inSteps (row, most); ! fits.empty()) out = fits[0].steps;
            else
                for (const auto& item : row)
                {
                    const double cells = std::round (item.beats / least);
                    if (cells > kMaxPolyPulses || ! same (cells * least, item.beats) || ! inCells (stepOf (item), (int) cells, out))
                    {
                        out.clear();   // no common size: one block each
                        for (const auto& one : row) out.push_back (stepOf (one));
                        break;
                    }
                }
            // A few short ones together: one block, so they stay short next to the others.
            if (out.size() > 1 && (int) out.size() <= kMaxPolyGroup && most < size - kNear && all <= size * 1.5 + kNear)
            {
                PolyNode group;
                group.parts = std::move (out);
                return { group };
            }
            return out;
        }
    }

    bool polyInCycle (const PolyLayer& l) { return l.length <= 0.0 && ! (l.ownBars && l.loops > 1); }

    bool polyShareIn (Polyrhythm& p, int layer, double from, double to, bool after, const std::vector<PolyPartItem>& row, std::pair<double, double>& where)
    {
        if (layer < 0 || layer >= p.numLayers || row.empty() || ! polyInCycle (p.layers[(size_t) layer])) return false;
        auto next = p.layers[(size_t) layer];
        auto steps = polyStepsOf (next);
        if (steps.empty()) return false;
        const bool bars = next.loops > 1 && (int) steps.size() == next.loops;
        const double at = after ? to : from;

        auto* list = &steps;
        double start = 0.0, length = polyLayerBeats (p, layer);
        size_t index = 0;
        for (int depth = 0;; ++depth)
        {
            const double each = length / (double) list->size();
            // The block that ends / starts there, or the one it is in.
            const double k = (at - start) / each;
            const int block = std::clamp ((int) (after ? std::ceil (k - kNear) - 1.0 : std::floor (k + kNear)), 0, (int) list->size() - 1);
            const double blockAt = start + each * block;
            const bool edge = std::abs ((after ? blockAt + each : blockAt) - at) < kNear;
            auto& node = (*list)[(size_t) block];
            const bool isBar = bars && depth == 0;   // a paste never makes a bar more: it goes into this one
            if (isBar && node.parts.empty()) { const auto only = node; node = {}; node.parts = { only }; }
            if (! isBar && ((edge && blockAt >= from - kNear && blockAt + each <= to + kNear) || node.parts.empty()))
            {
                index = (size_t) block + ((edge ? after : at > blockAt + each / 2.0) ? 1 : 0);
                const auto blocks = asBlocks (row, each);
                const bool top = depth == (bars ? 1 : 0);
                if (blocks.empty() || (int) (list->size() + blocks.size()) > (top ? kMaxPolyPulses : kMaxPolyGroup)) return false;
                list->insert (list->begin() + (long) index, blocks.begin(), blocks.end());
                const double now = length / (double) list->size();
                where = { start + now * (double) index, start + now * (double) (index + blocks.size()) };
                break;
            }
            start = blockAt;
            length = each;
            list = &node.parts;
        }
        if (! polyStoreSteps (next, steps)) return false;
        p.layers[(size_t) layer] = next;
        return true;
    }

    bool polyShareOut (Polyrhythm& p, int layer, double from, double to)
    {
        if (layer < 0 || layer >= p.numLayers || ! polyInCycle (p.layers[(size_t) layer])) return false;
        auto next = p;
        auto& l = next.layers[(size_t) layer];
        auto steps = polyStepsOf (l);
        const bool bars = l.loops > 1 && (int) steps.size() == l.loops;
        const double whole = polyLayerBeats (p, layer);
        bool found = false;
        auto inside = [&] (double t) { return (t >= from - kNear && t < to - kNear) || (t + whole >= from - kNear && t + whole < to - kNear); };   // it may go on at the start
        std::vector<int> gone;   // whole bars
        std::function<void (std::vector<PolyNode>&, double, double, bool)> take = [&] (std::vector<PolyNode>& list, double start, double length, bool isBars)
        {
            const double each = length / (double) list.size();
            for (int k = (int) list.size() - 1; k >= 0; --k)
            {
                auto& node = list[(size_t) k];
                const double at = start + each * k;
                bool away = false;
                if (node.parts.empty()) away = inside (at);
                else
                {
                    auto parts = node.parts;
                    take (parts, at, each, false);
                    away = parts.empty();
                    if (! away && parts.size() == 1) { const auto only = parts[0]; node = only; }
                    else if (! away) node.parts = std::move (parts);
                }
                if (! away) continue;
                found = true;
                if (isBars) gone.push_back (k); else list.erase (list.begin() + k);
            }
        };
        take (steps, 0.0, whole, bars);
        if (! found || steps.empty() || (bars && gone.size() == steps.size()) || ! polyStoreSteps (l, steps)) return false;
        for (int bar : gone) if (! polyRemoveBar (next, layer, bar)) return false;   // the last one first
        p = next;
        return true;
    }

    std::vector<PolyPartItem> polyPartOf (const Polyrhythm& p, int layer, double from, double to)
    {
        std::vector<PolyPartItem> out;
        if (layer < 0 || layer >= p.numLayers || to <= from + kNear) return out;
        const auto& l = p.layers[(size_t) layer];
        const auto steps = polyStepsOf (l);
        const bool bars = l.loops > 1 && (int) steps.size() == l.loops;
        const double length = polyLayerBeats (p, layer);
        std::function<void (const PolyNode&, double, double, int, bool)> take = [&] (const PolyNode& node, double at, double beats, int hit, bool bar)
        {
            if (at + beats <= from + kNear || at >= to - kNear) return;
            if (at >= from - kNear && at + beats <= to + kNear)
            {
                PolyPartItem item { node, beats, bar, bar && p.accentFirst };
                // Loud because a bar starts there: loud in the new place too.
                if (auto& first = firstLeaf (item.node); ! bar && ! first.rest && hit < l.numHits && polyAccented (p, l, hit)) first.accent = true;
                out.push_back (std::move (item));
                return;
            }
            if (node.parts.empty())
            {
                auto cut = node;   // only a piece of this hit is inside
                if (at < from - kNear) { cut.rest = true; cut.accent = false; }
                else if (! cut.rest && hit < l.numHits && polyAccented (p, l, hit)) cut.accent = true;
                out.push_back ({ cut, std::min (to, at + beats) - std::max (from, at) });
                return;
            }
            const double part = beats / (double) node.parts.size();
            for (size_t k = 0; k < node.parts.size(); ++k)
            {
                take (node.parts[k], at + part * (double) k, part, hit, false);
                hit += leavesIn (node.parts[k]);
            }
        };
        for (double round = std::floor ((from - l.offset) / length); round * length + l.offset < to - kNear; round += 1.0)
        {
            int hit = 0;
            for (size_t k = 0; k < steps.size(); ++k)
            {
                const double start = bars ? polyLoopStart (l, (int) k) : (double) k / (double) steps.size();
                const double share = bars ? polyLoopShare (l, (int) k) : 1.0 / (double) steps.size();
                take (steps[k], round * length + l.offset + start * length, share * length, hit, bars && ! l.plainBars[k]);
                hit += leavesIn (steps[k]);
            }
        }
        return out;
    }

    PolyPart polyPartOfSteps (const std::vector<PolyNode>& steps, double beats)
    {
        PolyNode node;
        if (steps.size() == 1) node = steps[0];
        else node.parts = steps;
        return { beats, { { { node, beats } } } };
    }

    bool polyInsertPart (Polyrhythm& p, const std::vector<PolyPlace>& places, const PolyPart& part)
    {
        if (places.empty() || places.size() > part.rows.size() || part.beats <= kNear) return false;
        auto next = p;
        for (size_t i = 0; i < places.size(); ++i)
        {
            const auto& row = part.rows[i];
            if (! polyInsertPiece (p, next, places[i].layer, places[i].at, [&row] (double size) { return size > 0.0 ? inSteps (row, size) : asBars (row); })) return false;
        }
        keepInCycle (p, next, places);
        p = next;
        return true;
    }

    bool polyRemovePart (Polyrhythm& p, const std::vector<PolyPlace>& places, double beats)
    {
        if (places.empty() || beats <= kNear) return false;
        auto next = p;
        for (const auto& place : places)
        {
            if (place.layer < 0 || place.layer >= p.numLayers) return false;
            const double length = polyLayerBeats (p, place.layer), end = place.at + beats;
            if (beats > length - kNear) return false;
            if (end <= length + kNear) { if (! polyRemovePiece (p, next, place.layer, place.at, std::min (end, length))) return false; continue; }
            // It goes on at the layer's start, where the layer comes round again: what is left is one stretch between.
            auto some = p;
            if (! polyRemovePiece (p, some, place.layer, place.at, length) || ! polyRemovePiece (some, next, place.layer, 0.0, end - length)) return false;
        }
        keepInCycle (p, next, places);
        p = next;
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
        s << "PART 2\nB " << part.beats << '\n';
        for (const auto& row : part.rows)
        {
            s << "R\n";
            for (const auto& i : row) s << "S " << i.beats << ' ' << (i.loud ? 2 : i.bar ? 1 : 0) << ' ' << polyPatternText ({ i.node }) << '\n';
        }
        return s.str();
    }

    bool polyPartFromText (const std::string& text, PolyPart& part)
    {
        std::istringstream in (text);
        std::string line;
        if (! std::getline (in, line) || line.rfind ("PART 2", 0) != 0) return false;
        PolyPart read;
        std::vector<double> sums;
        while (std::getline (in, line))
        {
            std::istringstream ls (line);
            std::string tag;
            ls >> tag;
            if (tag == "B") ls >> read.beats;
            else if (tag == "R") { read.rows.emplace_back(); sums.push_back (0.0); }
            else if (tag == "S" && ! read.rows.empty())
            {
                PolyPartItem item;
                int kind = 0;
                std::string pattern;
                std::vector<PolyNode> steps;
                if (! (ls >> item.beats >> kind) || ! std::getline (ls, pattern) || ! (item.beats > kNear) || ! parsePolyPattern (pattern, steps) || steps.size() != 1) return false;
                item.node = steps[0];
                item.bar = kind > 0;
                item.loud = kind > 1;
                sums.back() += item.beats;
                read.rows.back().push_back (std::move (item));
            }
        }
        if (! (read.beats > kNear && read.beats < 100000.0) || read.rows.empty() || (int) read.rows.size() > kMaxPolyLayers) return false;
        for (double sum : sums) if (std::abs (sum - read.beats) > 1.0e-5) return false;   // a row fills the whole time
        part = std::move (read);
        return true;
    }
}
