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

        // Do all layers that follow the cycle change here? Then the cycle changes with them, and they still follow it.
        bool allFollow (const Polyrhythm& p, const std::vector<PolyPlace>& places)
        {
            int follow = 0;
            for (int i = 0; i < p.numLayers; ++i)
            {
                const auto& l = p.layers[(size_t) i];
                if (l.length > 0.0 || (l.ownBars && l.loops > 1)) continue;
                ++follow;
                if (l.loops > 1 || std::none_of (places.begin(), places.end(), [i] (const PolyPlace& a) { return a.layer == i; })) return false;
            }
            return follow > 0;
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
        if (allFollow (p, places) && p.cycleBeats + part.beats <= kMaxPolyBeats) next.cycleBeats = p.cycleBeats + part.beats;

        for (size_t i = 0; i < places.size(); ++i)
        {
            const auto& row = part.rows[i];
            if (! polyInsertPiece (p, next, places[i].layer, places[i].at, [&row] (double size) { return size > 0.0 ? inSteps (row, size) : asBars (row); })) return false;
        }
        p = next;
        return true;
    }

    bool polyRemovePart (Polyrhythm& p, const std::vector<PolyPlace>& places, double beats)
    {
        if (places.empty() || beats <= kNear) return false;
        auto next = p;
        if (allFollow (p, places) && p.cycleBeats - beats >= 0.5 - 1.0e-9) next.cycleBeats = p.cycleBeats - beats;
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
