#include "Midi/Polyrhythm.h"
#include "Midi/RhythmTree.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

namespace gl
{
    namespace
    {
        double frac (double x)
        {
            double f = x - std::floor (x);
            if (f > 1.0 - 1.0e-9) f = 0.0; // 0.9999999 is the next cycle's start
            return f;
        }

        bool isRest (const PolyLayer& l, int hit) { return hit >= 0 && hit < l.numHits && l.hitRest[(size_t) hit]; }

        // Every hit of a pattern in time order: where it starts and how long it is (shares of the cycle), its step,
        // how deep it sits in groups and the size of the group right around it.
        struct Leaf { double at = 0.0, length = 0.0; int step = 0, depth = 0, group = 1; bool rest = false; int chance = 100; bool accent = false; };
        void collect (const std::vector<PolyNode>& nodes, double from, double length, int step, int depth,
                      std::vector<Leaf>& out)
        {
            const double part = length / (double) std::max<size_t> (1, nodes.size());
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                const int s = depth == 0 ? (int) i : step;
                if (nodes[i].parts.empty())
                    out.push_back ({ from + part * (double) i, part, s, depth, (int) nodes.size(), nodes[i].rest, nodes[i].chance, nodes[i].accent });
                else
                    collect (nodes[i].parts, from + part * (double) i, part, s, depth + 1, out);
            }
        }

        std::vector<Leaf> leavesOf (const std::vector<PolyNode>& steps)
        {
            std::vector<Leaf> out;
            collect (steps, 0.0, 1.0, 0, 0, out);
            return out;
        }

        // A layer's hits: bars of different lengths each get their own share of the phrase.
        std::vector<Leaf> leavesOf (const PolyLayer& l, const std::vector<PolyNode>& steps)
        {
            if (! l.ownBars || l.loops < 2 || (int) steps.size() != l.loops) return leavesOf (steps);
            std::vector<Leaf> out;
            for (int b = 0; b < l.loops; ++b)
            {
                const auto first = out.size();
                collect ({ steps[(size_t) b] }, polyLoopStart (l, b), polyLoopShare (l, b), b, 0, out);
                for (auto k = first; k < out.size(); ++k) out[k].step = b;
            }
            return out;
        }

        int depthOf (const std::vector<PolyNode>& nodes)
        {
            int d = 0;
            for (const auto& n : nodes) if (! n.parts.empty()) d = std::max (d, 1 + depthOf (n.parts));
            return d;
        }

        bool groupsFit (const std::vector<PolyNode>& nodes, int most = kMaxPolyPulses)   // the top groups may be bars
        {
            for (const auto& n : nodes)
                if (! n.parts.empty() && ((int) n.parts.size() > most || ! groupsFit (n.parts, kMaxPolyGroup))) return false;
            return true;
        }

        // The layer's steps, read back from its pattern text (always valid: it was checked when it was set).
        std::vector<PolyNode> stepsOf (const PolyLayer& l)
        {
            std::vector<PolyNode> steps;
            if (! parsePolyPattern (l.patternText(), steps)) steps.assign ((size_t) std::max (1, l.pulses), PolyNode {});
            return steps;
        }

        // Fills the pattern text and the hits from the steps (they must be within the limits).
        void store (PolyLayer& l, const std::vector<PolyNode>& steps)
        {
            l.pattern = polyPatternText (steps);
            l.pulses = (int) steps.size();
            const auto leaves = leavesOf (l, steps);
            l.numHits = std::min ((int) leaves.size(), kMaxPolyHits);
            const auto hits = (size_t) l.numHits;
            l.hitAt.resize (hits); l.hitLength.resize (hits); l.hitStep.resize (hits); l.hitRest.resize (hits); l.hitChance.resize (hits); l.hitAccent.resize (hits);
            for (int k = 0; k < l.numHits; ++k)
            {
                l.hitAt[(size_t) k] = leaves[(size_t) k].at;
                l.hitLength[(size_t) k] = leaves[(size_t) k].length;
                l.hitStep[(size_t) k] = (uint16_t) leaves[(size_t) k].step;
                l.hitRest[(size_t) k] = leaves[(size_t) k].rest;
                l.hitChance[(size_t) k] = (uint8_t) std::clamp (leaves[(size_t) k].chance, 1, 100);
                l.hitAccent[(size_t) k] = leaves[(size_t) k].accent;
            }
        }

        // The hit-th leaf (counting hits and rests in time order), the list it is in, and the group node around it.
        struct LeafRef { std::vector<PolyNode>* list = nullptr; size_t index = 0; PolyNode* parent = nullptr; };
        bool findLeaf (std::vector<PolyNode>& list, PolyNode* parent, int& count, LeafRef& out)
        {
            for (size_t i = 0; i < list.size(); ++i)
            {
                if (list[i].parts.empty())
                {
                    if (count-- == 0) { out = { &list, i, parent }; return true; }
                }
                else if (findLeaf (list[i].parts, &list[i], count, out)) return true;
            }
            return false;
        }

        // Changes one leaf of a layer's pattern (when the result still fits the limits).
        template <typename Change>
        void changeLeaf (PolyLayer& l, int hit, Change change)
        {
            auto steps = stepsOf (l);
            LeafRef ref;
            int count = hit;
            if (! findLeaf (steps, nullptr, count, ref)) return;
            change (ref);
            if ((int) leavesOf (steps).size() <= kMaxPolyHits && groupsFit (steps) && depthOf (steps) <= kMaxPolyDepth
                && (int) polyPatternText (steps).size() < kMaxPolyPattern)
                store (l, steps);
        }

        std::vector<int> audibleLayers (const Polyrhythm& p)
        {
            std::vector<int> out;
            for (int i = 0; i < p.numLayers; ++i)
                if (polyAudible (p, i)) out.push_back (i);
            return out;
        }

        std::string num (double v)
        {
            if (std::abs (v) >= 1000.0) return std::to_string (std::llround (v));   // not "1.28e+03"
            std::ostringstream s;
            s.precision (3);
            s << v;
            return s.str();
        }

        std::string times (int n) { return n == 1 ? "once" : n == 2 ? "twice" : std::to_string (n) + " times"; }

        // "1, 3 and 5"
        std::string listOf (const std::vector<int>& v)
        {
            std::string s;
            for (size_t i = 0; i < v.size(); ++i)
                s += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + std::to_string (v[i]);
            return s;
        }

        std::string layerName (const Polyrhythm& p, int layer)
        {
            return "layer " + std::to_string (layer + 1) + " (" + std::to_string (polyLoopSteps (p.layers[(size_t) layer])) + ")";
        }

        std::string capital (std::string s)
        {
            if (! s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = (char) (s[0] - 'a' + 'A');
            return s;
        }

        // Where a layer hits (rests left out) over the whole picture (polyPeriod; the cycle when it has none), as shares
        // of it: a layer with its own length hits in every one of its loops.
        std::vector<double> hitPhases (const Polyrhythm& p, int layer)
        {
            std::vector<double> out;
            const double period = polyPeriod (p) > 0.0 ? polyPeriod (p) : p.cycleBeats;
            const double loop = polyLayerBeats (p, layer);
            for (int r = 0; r * loop < period - 1.0e-9 && r < 4096; ++r)
                for (int k = 0; k < p.layers[(size_t) layer].numHits; ++k)
                    if (! isRest (p.layers[(size_t) layer], k))
                        if (const double t = r * loop + polyHitPhase (p, layer, k) * loop; t < period - 1.0e-9)
                            out.push_back (t / period);
            return out;
        }

        long long units (double beats) { return std::llround (beats * kPolyGrid); }   // 16ths, triplets, 32nds, 5s, 7s
        bool onUnits (double beats) { return std::abs (beats * kPolyGrid - std::round (beats * kPolyGrid)) < 1.0e-4; }
    }

    Polyrhythm::Polyrhythm()
    {
        for (int i = 0; i < kMaxPolyLayers; ++i)
            layers[(size_t) i] = polyDefaultLayer (i, i == 0 ? 3 : 2);
    }

    void polyReserve (Polyrhythm& p)
    {
        for (auto& l : p.layers)
        {
            l.pattern.reserve (kMaxPolyPattern);
            l.barBeats.v.reserve (kMaxPolyLoops);
            l.hitAt.reserve (kMaxPolyHits);
            l.hitLength.reserve (kMaxPolyHits);
            l.hitStep.reserve (kMaxPolyHits);
            l.hitRest.reserve (kMaxPolyHits);
            l.hitChance.reserve (kMaxPolyHits);
            l.hitAccent.reserve (kMaxPolyHits);
        }
    }

    std::string polySoundName (PolySound s)
    {
        switch (s)
        {
            case PolySound::Wood:  return "Wood block";
            case PolySound::Clave: return "Clave";
            case PolySound::Click: return "Click";
            case PolySound::Bell:  return "Bell";
            case PolySound::Beep:  return "Soft beep";
            case PolySound::Kick:  return "Kick drum";
            case PolySound::Snare: return "Snare";
            case PolySound::HiHat: return "Hi-hat";
            case PolySound::HighTom: return "High tom";
            case PolySound::MidTom:  return "Mid tom";
            case PolySound::LowTom:  return "Low tom";
            case PolySound::Crash:   return "Crash";
            case PolySound::China:   return "China";
            default:               return "?";
        }
    }

    bool polyRolledIn (const Polyrhythm& p, int layer, int hit, long long loop)
    {
        const auto& l = p.layers[(size_t) layer];
        if (hit < 0 || hit >= l.numHits || l.hitChance[(size_t) hit] >= 100) return true;
        // A small hash of seed, layer, hit and loop: the same dice every time.
        uint64_t x = (uint64_t) p.rollSeed * 0x9e3779b97f4a7c15ull ^ ((uint64_t) layer << 48) ^ ((uint64_t) hit << 32) ^ (uint64_t) loop;
        x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ull; x ^= x >> 33;
        return (int) (x % 100u) < (int) l.hitChance[(size_t) hit];
    }

    double polyLoopStart (const PolyLayer& l, int loop)
    {
        const int loops = std::max (1, l.loops);
        if (! l.ownBars || loops < 2) return (double) loop / loops;
        double before = 0.0, all = 0.0;
        for (int b = 0; b < loops; ++b)
        {
            if (b < loop) before += l.barBeats[(size_t) b];
            all += l.barBeats[(size_t) b];
        }
        return before / std::max (kMinPolyPiece, all);
    }

    double polyLoopShare (const PolyLayer& l, int loop) { return polyLoopStart (l, loop + 1) - polyLoopStart (l, loop); }

    double polyBaseBeats (const Polyrhythm& p, int layer)
    {
        const auto& l = p.layers[(size_t) layer];
        return std::max (0.125, l.length > 0.0 ? l.length : p.cycleBeats);
    }

    double polyBarBeats (const Polyrhythm& p, int layer, int bar)
    {
        const auto& l = p.layers[(size_t) layer];
        return l.ownBars && l.loops > 1 ? l.barBeats[(size_t) std::clamp (bar, 0, l.loops - 1)] : polyBaseBeats (p, layer);
    }

    int polyBarLayer (const Polyrhythm& p)
    {
        for (int i = 0; i < p.numLayers; ++i)
            if (p.layers[(size_t) i].ownBars && p.layers[(size_t) i].loops > 1 && polyAudible (p, i)) return i;
        return -1;
    }

    bool polyHasBars (const Polyrhythm& p) { return polyBarLayer (p) >= 0; }

    double polySequenceBeats (const Polyrhythm& p)
    {
        const int lead = polyBarLayer (p);
        return lead >= 0 ? polyLayerBeats (p, lead) : std::max (0.25, p.cycleBeats);
    }

    double polyBarLength (const Polyrhythm& p, long long bar)
    {
        const int lead = polyBarLayer (p);
        if (lead < 0) return std::max (0.25, p.cycleBeats);
        const auto& l = p.layers[(size_t) lead];
        return l.barBeats[(size_t) (((bar % l.loops) + l.loops) % l.loops)];
    }

    double polyBarStart (const Polyrhythm& p, long long bar)
    {
        const int lead = polyBarLayer (p);
        if (lead < 0) return (double) bar * std::max (0.25, p.cycleBeats);
        const auto& l = p.layers[(size_t) lead];
        const long long n = l.loops;
        const long long rounds = bar >= 0 ? bar / n : -((-bar + n - 1) / n);
        double t = (double) rounds * polyLayerBeats (p, lead);
        for (long long b = rounds * n; b < bar; ++b) t += l.barBeats[(size_t) (b - rounds * n)];
        return t;
    }

    long long polyBarAt (const Polyrhythm& p, double beat)
    {
        const int lead = polyBarLayer (p);
        if (lead < 0) return (long long) std::floor (beat / std::max (0.25, p.cycleBeats) + 1.0e-9);
        const auto& l = p.layers[(size_t) lead];
        const double seq = polyLayerBeats (p, lead);
        const long long rounds = (long long) std::floor (beat / seq + 1.0e-12);
        double t = (double) rounds * seq;
        int bar = 0;
        while (bar < l.loops && t + l.barBeats[(size_t) bar] <= beat + 1.0e-9) t += l.barBeats[(size_t) bar++];
        return rounds * l.loops + bar;
    }

    std::string polyBeatsText (double beats)
    {
        const double size = std::abs (beats);
        const std::string sign = beats < 0.0 ? "-" : "";
        for (int d = 1; d <= 2000; ++d)
        {
            const double n = std::round (size * d);
            if (std::abs (size - n / d) > 1.0e-9 * std::max (1.0, size)) continue;
            const long long all = (long long) n, whole = all / d, rest = all % d;
            if (rest == 0) return (whole == 0 ? "" : sign) + std::to_string (whole);
            return sign + (whole > 0 ? std::to_string (whole) + " " : std::string()) + std::to_string (rest) + "/" + std::to_string (d);
        }
        return num (beats);
    }

    double polyBeatsFromText (const std::string& text)
    {
        // "14 1/2", "-1/8", "29/2", "0.25": the numbers add up; the sign in front is for all of it.
        std::istringstream in (text);
        std::string word;
        double all = 0.0;
        bool minus = false, first = true;
        while (in >> word)
        {
            if (first && word[0] == '-') { minus = true; word.erase (0, 1); }
            char* end = nullptr;
            double v = std::strtod (word.c_str(), &end);
            if (end == word.c_str()) { if (first && word.empty()) continue; break; }   // "beats"
            if (*end == '/')
            {
                const double d = std::strtod (end + 1, nullptr);
                v = d != 0.0 ? v / d : 0.0;
            }
            all += v;
            first = false;
        }
        return std::isfinite (all) ? (minus ? -all : all) : 0.0;
    }

    std::string polyBeatsAsMeter (double beats)
    {
        for (int unit : { 4, 8, 16 })
            if (const double n = beats * unit / 4.0; std::abs (n - std::round (n)) < 1.0e-9 && n >= 1.0 - 1.0e-9)
                return std::to_string ((int) std::lround (n)) + "/" + std::to_string (unit);
        return polyBeatsText (beats) + " beats";
    }

    std::string polyLengthText (double beats)
    {
        // How many notes of `perBeat` to a beat fill it; 0 = no whole number.
        auto whole = [beats] (int perBeat)
        {
            const double n = beats * perBeat;
            return n > 0.5 && std::abs (n - std::round (n)) < 1.0e-6 ? (long long) std::llround (n) : 0LL;
        };
        std::string s;
        for (int unit : { 4, 8, 16, 32, 64 })
            if (const auto n = whole (unit / 4); n > 0) { s = std::to_string (n) + "/" + std::to_string (unit) + " = "; break; }
        s += polyBeatsText (beats) + (beats > 1.0 + 1.0e-9 ? " beats" : " beat");
        auto add = [&] (int perBeat, const std::string& one, const std::string& more)
        {
            const auto n = whole (perBeat);
            if (n > 0) s += " = " + std::to_string (n) + " " + (n == 1 ? one : more);
            return n > 0;
        };
        add (4, "16th", "16ths");
        add (8, "32nd", "32nds");
        if (add (16, "64th", "64ths")) return s;
        for (const auto& [parts, name] : { std::pair<int, const char*> { 3, "triplet" }, { 5, "quintuplet" }, { 7, "septuplet" } })
        {
            bool any = false;
            for (const auto& [times, size] : { std::pair<int, const char*> { 1, parts == 3 ? "8th " : "16th " }, { 2, parts == 3 ? "16th " : "32nd " }, { 4, parts == 3 ? "32nd " : "64th " } })
                any = add (parts * times, std::string (size) + name, std::string (size) + name + "s") || any;
            if (any) return s;
        }
        return s;
    }

    std::string polyBarsText (const PolyLayer& l)
    {
        std::string s;
        if (l.ownBars)
            for (int b = 0; b < l.loops; ++b) s += (b == 0 ? "" : " ") + polyBeatsAsMeter (l.barBeats[(size_t) b]);
        return s;
    }

    bool polySoundHasPitch (PolySound s) { return (int) s <= (int) PolySound::Beep; }

    bool polyAudible (const Polyrhythm& p, int layer)
    {
        if (layer < 0 || layer >= p.numLayers) return false;
        bool anySolo = false;
        for (int i = 0; i < p.numLayers; ++i) anySolo = anySolo || p.layers[(size_t) i].solo;
        const auto& l = p.layers[(size_t) layer];
        return ! l.muted && (! anySolo || l.solo);
    }

    double polyLayerBeats (const Polyrhythm& p, int layer)
    {
        // One bar (its own length, else the cycle) times its bars, or its bars of different lengths together.
        const auto& l = p.layers[(size_t) layer];
        if (! l.ownBars || l.loops < 2) return polyBaseBeats (p, layer) * std::max (1, l.loops);
        double all = 0.0;
        for (int b = 0; b < l.loops; ++b) all += l.barBeats[(size_t) b];
        return std::max (kMinPolyPiece, all);
    }

    double polyHitPhase (const Polyrhythm& p, int layer, int hit)
    {
        const auto& l = p.layers[(size_t) layer];
        const double at = hit >= 0 && hit < l.numHits ? l.hitAt[(size_t) hit] : 0.0;
        return frac (at + l.offset / polyLayerBeats (p, layer));
    }

    double polyStepPhase (const Polyrhythm& p, int layer, int step)
    {
        const auto& l = p.layers[(size_t) layer];
        return frac ((double) step / std::max (1, l.pulses) + l.offset / polyLayerBeats (p, layer));
    }

    double polyPeriod (const Polyrhythm& p, double maxBeats)
    {
        // The least common multiple of the loops of the layers you hear (a muted layer does not count), counted in
        // 1/kPolyGrid beat. The cycle counts only when a heard layer uses it; nothing heard = one cycle.
        if (! onUnits (p.cycleBeats)) return 0.0;
        long long all = 0;
        for (int i = 0; i < p.numLayers; ++i)
        {
            if (! polyAudible (p, i)) continue;
            const double loop = polyLayerBeats (p, i);
            if (! onUnits (loop)) return 0.0;
            all = all == 0 ? units (loop) : std::lcm (all, units (loop));
            if (all > (long long) (maxBeats * kPolyGrid)) return 0.0;
        }
        return (double) (all == 0 ? units (polySequenceBeats (p)) : all) / kPolyGrid;
    }

    // ---- Patterns ----
    bool parsePolyPattern (const std::string& text, std::vector<PolyNode>& steps, std::string* error)
    {
        auto fail = [error] (const std::string& why) { if (error != nullptr) *error = why; return false; };
        std::vector<std::vector<PolyNode>> open (1);   // the lists being filled: the steps, then each open group
        const std::string separators (" ,\t;"), brackets ("()[]");
        size_t i = 0;
        while (i < text.size())
        {
            const char c = text[i];
            if (separators.find (c) != std::string::npos) { ++i; continue; }
            if (c == '(' || c == '[')
            {
                if ((int) open.size() > kMaxPolyDepth) return fail ("Too many brackets inside each other (" + std::to_string (kMaxPolyDepth) + " at most).");
                open.emplace_back();
                ++i;
                continue;
            }
            if (c == ')' || c == ']')
            {
                if (open.size() < 2) return fail ("A ')' without its '('.");
                auto group = std::move (open.back());
                open.pop_back();
                if (group.empty()) return fail ("An empty group: put hits inside the brackets.");
                if ((int) group.size() > (open.size() == 1 ? kMaxPolyPulses : kMaxPolyGroup)) return fail ("A group may have " + std::to_string (kMaxPolyGroup) + " parts at most.");
                PolyNode node;
                if (group.size() == 1) node = std::move (group.front());   // (5) is just a hit
                else node.parts = std::move (group);
                open.back().push_back (std::move (node));
                ++i;
                continue;
            }
            // A word: a hit (any number or name) or a rest.
            size_t end = i;
            while (end < text.size() && separators.find (text[end]) == std::string::npos && brackets.find (text[end]) == std::string::npos)
                ++end;
            auto word = text.substr (i, end - i);
            PolyNode node;
            if (const auto q = word.find ('?'); q != std::string::npos)
            {
                // "3?50": the hit plays half the time.
                const auto digits = word.substr (q + 1);
                if (digits.empty() || digits.size() > 3 || digits.find_first_not_of ("0123456789") != std::string::npos)
                    return fail ("After '?' put how often it plays, in %: 3?50.");
                node.chance = std::clamp (std::stoi (digits), 1, 100);
                word = word.substr (0, q);
            }
            if (const auto mark = word.find ('!'); mark != std::string::npos)
            {
                node.accent = true;   // "3!"
                word.erase (mark, 1);
            }
            node.rest = word == "-" || word == "." || word == "_" || word == "r" || word == "R";
            open.back().push_back (node);
            i = end;
        }
        if (open.size() != 1) return fail ("A '(' without its ')'.");
        if (open[0].empty()) return fail ("The pattern is empty.");
        if ((int) open[0].size() > kMaxPolyPulses) return fail (std::to_string (kMaxPolyPulses) + " steps at most.");
        if ((int) leavesOf (open[0]).size() > kMaxPolyHits) return fail (std::to_string (kMaxPolyHits) + " hits at most in one layer.");
        steps = std::move (open[0]);
        return true;
    }

    std::string polyPatternText (const std::vector<PolyNode>& steps)
    {
        int number = 0;
        std::function<std::string (const std::vector<PolyNode>&)> write = [&] (const std::vector<PolyNode>& nodes)
        {
            std::string s;
            for (const auto& n : nodes)
            {
                if (! s.empty()) s += ' ';
                if (! n.parts.empty()) s += "(" + write (n.parts) + ")";
                else if (n.rest) { s += n.accent ? "-!" : "-"; ++number; }
                else s += std::to_string (++number) + (n.accent ? "!" : "") + (n.chance < 100 ? "?" + std::to_string (n.chance) : std::string());
            }
            return s;
        };
        return write (steps);
    }

    std::vector<PolyNode> polyStepsOf (const PolyLayer& l) { return stepsOf (l); }

    bool polyStoreSteps (PolyLayer& l, const std::vector<PolyNode>& steps)
    {
        if (steps.empty() || (int) steps.size() > kMaxPolyPulses || (int) leavesOf (steps).size() > kMaxPolyHits
            || ! groupsFit (steps) || depthOf (steps) > kMaxPolyDepth || (int) polyPatternText (steps).size() >= kMaxPolyPattern)
            return false;
        store (l, steps);
        return true;
    }

    bool polySetPattern (PolyLayer& l, const std::string& text, std::string* error)
    {
        std::vector<PolyNode> steps;
        if (! parsePolyPattern (text, steps, error)) return false;
        if ((int) polyPatternText (steps).size() >= kMaxPolyPattern)
        {
            if (error != nullptr) *error = "The pattern is too long.";
            return false;
        }
        store (l, steps);
        return true;
    }

    namespace
    {
        // Each loop's steps (one loop when the layer has no loops).
        std::vector<std::vector<PolyNode>> loopsOf (const PolyLayer& l)
        {
            auto steps = l.numHits > 0 ? stepsOf (l) : std::vector<PolyNode> {};
            if (l.loops <= 1 || (int) steps.size() != l.loops) return { steps };
            std::vector<std::vector<PolyNode>> out;
            for (const auto& n : steps) out.push_back (n.parts.empty() ? std::vector<PolyNode> { n } : n.parts);
            return out;
        }

        // The loops back into steps: one top-level group per loop (a loop of one step is that step).
        std::vector<PolyNode> wrapLoops (const std::vector<std::vector<PolyNode>>& loops)
        {
            if (loops.size() == 1) return loops[0];
            std::vector<PolyNode> steps;
            for (const auto& one : loops)
            {
                PolyNode g;
                if (one.size() == 1) g = one[0];
                else g.parts = one;
                steps.push_back (g);
            }
            return steps;
        }
    }

    bool polyTypePattern (PolyLayer& l, const std::string& text, std::string* error)
    {
        std::vector<PolyNode> steps;
        if (! parsePolyPattern (text, steps, error)) return false;
        if (l.loops < 2 || (int) steps.size() == l.loops) return polySetPattern (l, text, error);
        auto bars = loopsOf (l);
        size_t all = 0;
        for (const auto& bar : bars) all += bar.size();
        if (steps.size() != all)
        {
            if (error != nullptr)
                *error = "This layer has " + std::to_string (l.loops) + " bars: type one ( ) for each bar, or " + std::to_string (all)
                       + " steps for all bars together. To have one bar: B + right click a bar in the step editor joins it to the one before.";
            return false;
        }
        size_t k = 0;
        for (auto& bar : bars) for (auto& step : bar) step = steps[k++];
        if (polyStoreSteps (l, wrapLoops (bars))) return true;
        if (error != nullptr) *error = "The pattern is too long.";
        return false;
    }

    namespace
    {
        // More or fewer steps in one bar: new ones are rests when the bar has rests, else hits.
        void resizeBar (std::vector<PolyNode>& bar, int steps)
        {
            PolyNode more;
            more.rest = std::any_of (bar.begin(), bar.end(), [] (const PolyNode& n) { return n.parts.empty() && n.rest; });
            bar.resize ((size_t) std::clamp (steps, 1, kMaxPolyPulses), more);
        }

        // Steps of `size` beats in `beats`; 0 = no whole number (or too many).
        int stepsIn (double beats, double size)
        {
            const double n = beats / std::max (1.0e-9, size);
            return std::abs (n - std::round (n)) < 1.0e-6 && n >= 1.0 - 1.0e-6 && n <= kMaxPolyPulses + 1.0e-6 ? (int) std::lround (n) : 0;
        }

        // After a change of the bars: as long as the layer's length again (or only one left) = no lengths of their own.
        void tidyBars (Polyrhythm& p, int layer)
        {
            auto& l = p.layers[(size_t) layer];
            if (! l.ownBars) return;
            const double base = polyBaseBeats (p, layer);
            if (l.loops < 2)
            {
                if (std::abs (l.barBeats[0] - p.cycleBeats) < 1.0e-9) { l.length = 0.0; l.lengthUnit = 0; }   // as long as the cycle: in the cycle again
                else if (std::abs (l.barBeats[0] - base) > 1.0e-9) { l.length = l.barBeats[0]; l.lengthUnit = 0; }
                l.ownBars = false;
            }
            else if (std::all_of (l.barBeats.v.begin(), l.barBeats.v.begin() + std::min ((int) l.barBeats.v.size(), l.loops), [base] (double b) { return std::abs (b - base) < 1.0e-9; }))
                l.ownBars = false;
            if (! l.ownBars) l.barBeats.clear();   // nothing left over: two equal layers compare as equal
            store (l, stepsOf (l));
        }

        // New bars for a layer (their hits and lengths); false, nothing changes: too much for one layer.
        bool setBars (Polyrhythm& p, int layer, const std::vector<std::vector<PolyNode>>& bars, const std::vector<double>& beats)
        {
            if (bars.empty() || (int) bars.size() > kMaxPolyLoops) return false;
            auto next = p.layers[(size_t) layer];
            next.loops = (int) bars.size();
            next.ownBars = true;
            next.barBeats.clear();
            for (size_t b = 0; b < bars.size(); ++b) next.barBeats[b] = beats[b];
            if (! polyStoreSteps (next, wrapLoops (bars))) return false;
            p.layers[(size_t) layer] = next;
            tidyBars (p, layer);
            return true;
        }

        // The accents of a layer's bars after one was put in at `at` / taken out (bit = no accent).
        using BarBits = std::bitset<kMaxPolyLoops>;
        BarBits bitIn (BarBits bits, int at, bool on)
        {
            for (int k = kMaxPolyLoops - 1; k > at; --k) bits[(size_t) k] = bits[(size_t) k - 1];
            bits[(size_t) at] = on;
            return bits;
        }
        BarBits bitOut (BarBits bits, int at)
        {
            for (int k = at; k + 1 < kMaxPolyLoops; ++k) bits[(size_t) k] = bits[(size_t) k + 1];
            bits[kMaxPolyLoops - 1] = false;
            return bits;
        }

        std::vector<double> barLengths (const Polyrhythm& p, int layer)
        {
            std::vector<double> out;
            for (int b = 0; b < std::max (1, p.layers[(size_t) layer].loops); ++b) out.push_back (polyBarBeats (p, layer, b));
            return out;
        }
    }

    void polySetSteps (PolyLayer& l, int count)
    {
        auto loops = loopsOf (l);
        const int most = kMaxPolyPulses;
        const auto old = polyStepsPerBar (l);
        for (size_t b = 0; b < loops.size(); ++b)
        {
            // Bars of different lengths with steps of one size keep that: 7 -> 14 steps in 7/8 = 9 -> 18 in 9/8.
            int steps = count;
            if (l.ownBars && loops.size() > 1)
            {
                const double longer = l.barBeats[b] / l.barBeats[0];
                if (std::abs (old[0] * longer - old[b]) < 1.0e-6) steps = (int) std::lround (count * longer);
            }
            loops[b].resize ((size_t) std::clamp (steps, 1, most));
        }
        while (loops[0].size() > 1 && (int) leavesOf (wrapLoops (loops)).size() > kMaxPolyHits)
            for (auto& one : loops) if (one.size() > 1) one.pop_back();
        store (l, wrapLoops (loops));
    }

    bool polySetLoops (PolyLayer& l, int count)
    {
        count = std::clamp (count, 1, kMaxPolyLoops);
        auto loops = loopsOf (l);
        const auto first = loops[0];
        const int had = (int) loops.size();
        loops.resize ((size_t) count, first);
        auto next = l;
        next.loops = count;
        if (count < 2) next.ownBars = false;
        for (int b = count; b < kMaxPolyLoops; ++b) next.plainBars[(size_t) b] = false;
        for (int b = had; b < count; ++b) next.barBeats[(size_t) b] = next.barBeats[0];
        if (! polyStoreSteps (next, wrapLoops (loops))) return false;
        l = next;
        return true;
    }

    bool polyAddBar (Polyrhythm& p, int layer, int after)
    {
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto beats = barLengths (p, layer);
        after = std::clamp (after, 0, (int) bars.size() - 1);
        const auto copy = bars[(size_t) after];
        const double length = beats[(size_t) after];
        bars.insert (bars.begin() + after + 1, copy);
        beats.insert (beats.begin() + after + 1, length);
        if (! setBars (p, layer, bars, beats)) return false;
        auto& plain = p.layers[(size_t) layer].plainBars;
        plain = bitIn (plain, after + 1, plain[(size_t) after]);
        return true;
    }

    bool polyAddRest (Polyrhythm& p, int layer, int after, double beats)
    {
        if (layer < 0 || layer >= p.numLayers || beats < kMinPolyBar - 1.0e-9 || beats > kMaxPolyBar + 1.0e-9) return false;
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto lengths = barLengths (p, layer);
        after = std::clamp (after, 0, (int) bars.size() - 1);
        PolyNode silent;
        silent.rest = true;
        bars.insert (bars.begin() + after + 1, { silent });
        lengths.insert (lengths.begin() + after + 1, beats);
        if (! setBars (p, layer, bars, lengths)) return false;
        p.layers[(size_t) layer].plainBars = bitIn (p.layers[(size_t) layer].plainBars, after + 1, false);
        return true;
    }

    bool polyAppendBar (Polyrhythm& p, int layer, int count, int unit)
    {
        if (layer < 0 || layer >= p.numLayers || count < 1 || count > kMaxPolyPulses || unit < 1) return false;
        const double beats = 4.0 * count / unit;
        if (beats < kMinPolyBar - 1.0e-9 || beats > kMaxPolyBar + 1.0e-9) return false;
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto lengths = barLengths (p, layer);
        const int at = (int) bars.size();
        bars.push_back (std::vector<PolyNode> ((size_t) count));
        lengths.push_back (beats);
        if (! setBars (p, layer, bars, lengths)) return false;
        p.layers[(size_t) layer].plainBars[(size_t) at] = false;
        return true;
    }

    bool polySetBarMeter (Polyrhythm& p, int layer, int bar, int count, int unit)
    {
        if (layer < 0 || layer >= p.numLayers || count < 1 || count > kMaxPolyPulses || unit < 1) return false;
        const double beats = 4.0 * count / unit;
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto lengths = barLengths (p, layer);
        if (bar < 0 || bar >= (int) bars.size() || beats < kMinPolyBar - 1.0e-9 || beats > kMaxPolyBar + 1.0e-9) return false;
        auto& steps = bars[(size_t) bar];
        const bool sameSteps = std::abs (lengths[(size_t) bar] / (double) steps.size() - 4.0 / unit) < 1.0e-9;
        const bool silent = std::all_of (steps.begin(), steps.end(), [] (const PolyNode& n) { return n.parts.empty() && n.rest; });
        if (sameSteps) resizeBar (steps, count);
        else
        {
            PolyNode step;
            step.rest = silent;
            steps.assign ((size_t) count, step);
        }
        lengths[(size_t) bar] = beats;
        return setBars (p, layer, bars, lengths);
    }

    bool polyReadMeter (const std::string& text, int& count, int& unit)
    {
        int numbers[2] { 0, 0 }, digits[2] { 0, 0 }, part = 0;
        for (char c : text)
        {
            if (c == ' ') continue;
            if (c == '/' && part == 0) { part = 1; continue; }
            if (c < '0' || c > '9' || ++digits[part] > 4) return false;
            numbers[part] = numbers[part] * 10 + (c - '0');
        }
        // Units that the timing grid holds exactly: 1, 2, 4 ... 64, and triplets (6, 12, 24), quintuplets (20)...
        if (numbers[0] < 1 || numbers[1] < 1 || numbers[1] > 64 || 4 * kPolyGrid % numbers[1] != 0) return false;
        count = numbers[0];
        unit = numbers[1];
        return true;
    }

    bool polySplitBar (Polyrhythm& p, int layer, int bar, int step)
    {
        if (layer < 0 || layer >= p.numLayers) return false;
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto beats = barLengths (p, layer);
        if (bar < 0 || bar >= (int) bars.size() || step < 1 || step >= (int) bars[(size_t) bar].size()) return false;
        const auto all = bars[(size_t) bar];
        const double size = beats[(size_t) bar] / (double) all.size();
        const std::vector<PolyNode> head (all.begin(), all.begin() + step), tail (all.begin() + step, all.end());
        for (const auto* part : { &head, &tail })
            if (size * (double) part->size() < kMinPolyBar - 1.0e-9) return false;
        bars[(size_t) bar] = head;
        beats[(size_t) bar] = size * (double) head.size();
        bars.insert (bars.begin() + bar + 1, tail);
        beats.insert (beats.begin() + bar + 1, size * (double) tail.size());
        if (! setBars (p, layer, bars, beats)) return false;
        p.layers[(size_t) layer].plainBars = bitIn (p.layers[(size_t) layer].plainBars, bar + 1, false);
        return true;
    }

    bool polyJoinBar (Polyrhythm& p, int layer, int bar)
    {
        if (layer < 0 || layer >= p.numLayers) return false;
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto beats = barLengths (p, layer);
        if (bar < 1 || bar >= (int) bars.size()) return false;
        auto a = bars[(size_t) bar - 1], b = bars[(size_t) bar];
        const double la = beats[(size_t) bar - 1], lb = beats[(size_t) bar];
        auto same = [] (double x, double y) { return std::abs (x - y) < 1.0e-7; };
        auto asStep = [] (std::vector<PolyNode>& steps) { PolyNode n; if (steps.size() == 1) n = steps[0]; else n.parts = steps; steps = { n }; };
        const double sa = la / (double) a.size(), sb = lb / (double) b.size();
        if (! same (sa, sb))
        {
            // A bar of one step that is a group reads as its parts: as long as a step of the other bar = one step again.
            if (same (lb, sa)) asStep (b);
            else if (same (la, sb)) asStep (a);
            else if (same (la, lb)) { asStep (a); asStep (b); }
            else return false;
        }
        a.insert (a.end(), b.begin(), b.end());
        if ((int) a.size() > kMaxPolyPulses) return false;
        bars[(size_t) bar - 1] = a;
        beats[(size_t) bar - 1] = la + lb;
        bars.erase (bars.begin() + bar);
        beats.erase (beats.begin() + bar);
        if (! setBars (p, layer, bars, beats)) return false;
        p.layers[(size_t) layer].plainBars = bitOut (p.layers[(size_t) layer].plainBars, bar);
        return true;
    }

    bool polyToggleAccent (Polyrhythm& p, int layer, int hit)
    {
        if (layer < 0 || layer >= p.numLayers || hit < 0 || hit >= p.layers[(size_t) layer].numHits) return false;
        auto barsOf = [] (const PolyLayer& l) { BarBits b; for (int k = 0; k < std::max (1, l.loops); ++k) b[(size_t) k] = true; return b; };
        auto next = p;
        auto& l = next.layers[(size_t) layer];
        const bool on = ! polyAccented (p, l, hit), start = p.accentFirst && polyStartsBar (l, hit);
        if (start) l.plainBars[l.loops > 1 ? (size_t) l.hitStep[(size_t) hit] : 0] = ! on;
        const bool own = on && ! start;
        if ((l.hitAccent[(size_t) hit] != 0) != own)
            changeLeaf (l, hit, [own] (LeafRef& r) { (*r.list)[r.index].accent = own; });
        if (polyAccented (next, l, hit) != on) return false;
        // No bar start is loud any more: the switch is off.
        bool any = false;
        for (int i = 0; i < next.numLayers; ++i) any = any || next.layers[(size_t) i].plainBars != barsOf (next.layers[(size_t) i]);
        if (start && ! any)
        {
            next.accentFirst = false;
            for (auto& one : next.layers) one.plainBars.reset();
        }
        p = next;
        return true;
    }

    int polyHitOfPath (const std::vector<PolyNode>& steps, const std::vector<int>& path)
    {
        const auto* list = &steps;
        int before = 0;
        for (size_t d = 0; d < path.size(); ++d)
        {
            if (path[d] < 0 || path[d] >= (int) list->size()) return -1;
            before += (int) leavesOf (std::vector<PolyNode> (list->begin(), list->begin() + path[d])).size();
            list = &(*list)[(size_t) path[d]].parts;
        }
        return path.empty() ? -1 : before;
    }

    bool polyHasAccents (const Polyrhythm& p)
    {
        for (int i = 0; i < p.numLayers; ++i)
            for (int k = 0; k < p.layers[(size_t) i].numHits; ++k)
                if (polyAccented (p, p.layers[(size_t) i], k)) return true;
        return false;
    }

    void polyClearAccents (Polyrhythm& p)
    {
        p.accentFirst = false;
        std::function<void (std::vector<PolyNode>&)> clear = [&] (std::vector<PolyNode>& nodes)
        {
            for (auto& n : nodes) { n.accent = false; clear (n.parts); }
        };
        for (auto& l : p.layers)
        {
            if (std::find (l.hitAccent.begin(), l.hitAccent.end(), (uint8_t) 1) == l.hitAccent.end()) continue;
            auto steps = stepsOf (l);
            clear (steps);
            store (l, steps);
        }
    }

    namespace
    {
        // A layer's bars while they are changed in time (polyAddInTime / polyRemoveInTime).
        struct BarList
        {
            std::vector<std::vector<PolyNode>> steps;
            std::vector<double> beats;
            std::vector<bool> plain;   // no accent on its start

            BarList (const Polyrhythm& p, int layer) : steps (loopsOf (p.layers[(size_t) layer])), beats (barLengths (p, layer))
            {
                for (size_t b = 0; b < steps.size(); ++b) plain.push_back (p.layers[(size_t) layer].plainBars[b]);
            }
            double stepBeats (int b) const { return beats[(size_t) b] / (double) steps[(size_t) b].size(); }
            void insert (int b, std::vector<PolyNode> s, double length)
            {
                steps.insert (steps.begin() + b, std::move (s));
                beats.insert (beats.begin() + b, length);
                plain.insert (plain.begin() + b, true);
            }
            void erase (int b)
            {
                steps.erase (steps.begin() + b);
                beats.erase (beats.begin() + b);
                plain.erase (plain.begin() + b);
            }
            // A new bar starts before this step (not the first): no hit moves.
            void cut (int b, int step)
            {
                auto& s = steps[(size_t) b];
                const double each = stepBeats (b);
                std::vector<PolyNode> tail (s.begin() + step, s.end());
                s.resize ((size_t) step);
                beats[(size_t) b] = each * step;
                const double rest = each * (double) tail.size();
                insert (b + 1, std::move (tail), rest);
            }
            // The bar and the step that start at `t` (beats from the layer's start; step = the bar's count: after its last
            // one). Inside a group: the group becomes a bar of its own, with the parts as its steps. Inside a hit: the hit
            // ends there and a rest starts. True = a bar was cut for it.
            bool startAt (double t, int& bar, int& step)
            {
                constexpr double near = 1.0e-7;
                auto count = [&] (int b) { return (int) steps[(size_t) b].size(); };
                bool wasCut = false;
                bar = step = 0;
                t = std::max (0.0, t);
                while (bar + 1 < (int) steps.size() && t >= beats[(size_t) bar] - near) t -= beats[(size_t) bar++];
                t = std::min (std::max (0.0, t), beats[(size_t) bar]);
                for (;;)
                {
                    const double each = stepBeats (bar);
                    if (const double k = std::round (t / each); std::abs (t - k * each) < near) { step = std::min ((int) k, count (bar)); return wasCut; }
                    wasCut = true;
                    const int k = std::min ((int) (t / each), count (bar) - 1);
                    if (k + 1 < count (bar)) cut (bar, k + 1);
                    if (k > 0) cut (bar++, k);
                    t -= k * each;
                    const PolyNode node = steps[(size_t) bar][0];
                    if (! node.parts.empty()) { steps[(size_t) bar] = node.parts; continue; }
                    PolyNode silent;
                    silent.rest = true;
                    beats[(size_t) bar] = t;
                    insert (bar + 1, { silent }, each - t);
                    step = 1;
                    return wasCut;
                }
            }
            // Can steps of `size` beats go into this bar? One divided step of that size becomes a step again.
            bool takes (int b, double size)
            {
                auto& s = steps[(size_t) b];
                auto same = [size] (double v) { return std::abs (v - size) < 1.0e-7; };
                if (s.size() > 1 && same (beats[(size_t) b])) { PolyNode one; one.parts = s; if ((int) s.size() <= kMaxPolyGroup) s = { one }; }
                return same (stepBeats (b)) && (int) s.size() < kMaxPolyPulses && beats[(size_t) b] + size <= kMaxPolyBar + 1.0e-9;
            }
            bool storeIn (Polyrhythm& p, int layer) const
            {
                if (steps.empty() || (int) steps.size() > kMaxPolyLoops) return false;
                for (double b : beats) if (b < kMinPolyPiece - 1.0e-9 || b > kMaxPolyBar + 1.0e-9) return false;
                auto next = p;
                auto& l = next.layers[(size_t) layer];
                if (steps.size() > 1) { if (! setBars (next, layer, steps, beats)) return false; }
                else
                {
                    if (beats[0] < 0.125 - 1.0e-9) return false;   // the shortest layer
                    l.loops = 1;
                    l.ownBars = false;
                    l.barBeats.clear();
                    if (! polyStoreSteps (l, steps[0])) return false;
                    if (l.length <= 0.0 && next.numLayers == 1 && beats[0] >= 0.5) next.cycleBeats = beats[0];
                    else if (std::abs (next.cycleBeats - beats[0]) < 1.0e-9) { l.length = 0.0; l.lengthUnit = 0; }   // as long as the cycle: in the cycle again
                    else if (std::abs (polyBaseBeats (next, layer) - beats[0]) > 1.0e-9) { l.length = beats[0]; l.lengthUnit = 0; }
                }
                l.plainBars.reset();
                for (size_t b = 0; b < plain.size(); ++b) l.plainBars[b] = plain[b];
                p = next;
                return true;
            }
        };
    }

    bool polyAddInTime (Polyrhythm& p, int layer, int bar, int step, double beats)
    {
        if (layer < 0 || layer >= p.numLayers || beats < kMinPolyPiece || beats > kMaxPolyBar) return false;
        BarList list (p, layer);
        bar = std::clamp (bar, 0, (int) list.steps.size() - 1);
        const std::vector<PolyNode> one { PolyNode {} };
        const bool fits = list.takes (bar, beats);   // may turn a divided beat into one step
        auto& s = list.steps[(size_t) bar];
        step = std::clamp (step, 0, (int) s.size() - 1);
        if (fits)
        {
            s.insert (s.begin() + step + 1, PolyNode {});
            list.beats[(size_t) bar] += beats;
        }
        else
        {
            if (step + 1 < (int) s.size()) list.cut (bar, step + 1);
            else if (bar + 1 < (int) list.steps.size() && list.plain[(size_t) bar + 1] && list.takes (bar + 1, beats))
            {
                auto& after = list.steps[(size_t) bar + 1];
                after.insert (after.begin(), PolyNode {});
                list.beats[(size_t) bar + 1] += beats;
                return list.storeIn (p, layer);
            }
            list.insert (bar + 1, one, beats);
        }
        return list.storeIn (p, layer);
    }

    bool polyRemoveInTime (Polyrhythm& p, int layer, int bar, std::vector<int> path)
    {
        if (layer < 0 || layer >= p.numLayers) return false;
        BarList list (p, layer);
        if (bar < 0 || bar >= (int) list.steps.size()) return false;
        // Down to the group the block is in: each level becomes a bar of its own, with the parts as its steps.
        while (path.size() > 1)
        {
            const int step = path[0];
            if (step < 0 || step >= (int) list.steps[(size_t) bar].size()) return false;
            const auto parts = list.steps[(size_t) bar][(size_t) step].parts;
            if (parts.empty()) return false;
            if (step + 1 < (int) list.steps[(size_t) bar].size()) list.cut (bar, step + 1);
            if (step > 0) list.cut (bar++, step);
            list.steps[(size_t) bar] = parts;
            path.erase (path.begin());
        }
        auto& s = list.steps[(size_t) bar];
        if (path.empty() || s.size() == 1) list.erase (bar);
        else
        {
            if (path[0] < 0 || path[0] >= (int) s.size()) return false;
            const double each = list.stepBeats (bar);
            s.erase (s.begin() + path[0]);
            list.beats[(size_t) bar] = each * (double) s.size();
        }
        return list.storeIn (p, layer);
    }

    bool polyIntoCycle (Polyrhythm& p, int layer)
    {
        if (layer < 0 || layer >= p.numLayers) return false;
        constexpr double near = 1.0e-7;
        const BarList list (p, layer);
        const double cycle = p.cycleBeats, total = polyLayerBeats (p, layer);
        const int cycles = (int) std::lround (std::min (total / cycle, 2.0 * kMaxPolyLoops));
        if (cycles < 1 || cycles > kMaxPolyLoops || std::abs (total - cycles * cycle) > near) return false;
        std::vector<std::vector<PolyNode>> bars (1);
        std::vector<bool> plain;
        double start = 0.0, size = 0.0;
        for (size_t b = 0; b < list.steps.size(); ++b)
        {
            const double each = list.stepBeats ((int) b);
            if (b > 0 && ! list.plain[b] && ! bars.back().empty()) return false;   // a bar of its own inside a cycle
            for (size_t k = 0; k < list.steps[b].size(); ++k)
            {
                if (bars.back().empty()) { size = each; plain.push_back (k > 0 || list.plain[b]); }   // no accent where there was none
                else if (std::abs (each - size) > near) return false;
                bars.back().push_back (list.steps[b][k]);
                const double end = start + each * (double) (k + 1), edge = cycle * (double) bars.size();
                if (end > edge + near) return false;
                if (end > edge - near && (int) bars.size() < cycles) bars.push_back ({});
            }
            start += list.beats[b];
        }
        if ((int) bars.size() != cycles || bars.back().empty()) return false;
        auto next = p;
        auto& l = next.layers[(size_t) layer];
        l.length = 0.0;
        l.lengthUnit = 0;
        if (! setBars (next, layer, bars, std::vector<double> (bars.size(), cycle))) return false;
        l.plainBars.reset();
        for (size_t b = 0; b < plain.size(); ++b) l.plainBars[b] = plain[b];
        p = next;
        return true;
    }

    bool polyInsertPiece (const Polyrhythm& was, Polyrhythm& p, int layer, double at, const std::function<std::vector<PolyPieceBar> (double)>& pieceIn)
    {
        if (layer < 0 || layer >= was.numLayers || layer >= p.numLayers) return false;
        constexpr double near = 1.0e-7;
        BarList list (was, layer);
        auto count = [&] (int b) { return (int) list.steps[(size_t) b].size(); };

        int bar = 0, step = 0;   // the piece comes before this step
        const bool cut = list.startAt (at, bar, step);
        const int last = (int) list.steps.size() - 1;
        const bool edge = step == 0 || step == count (bar);
        const int after = step == 0 ? bar : bar + 1;   // the bar that comes after an edge
        // Whole bars between bars: they stay bars.
        if (edge && ! cut)
            if (const auto piece = pieceIn (0.0); ! piece.empty() && std::all_of (piece.begin(), piece.end(), [] (const PolyPieceBar& b) { return b.real; }))
            {
                int place = after;
                for (const auto& one : piece) { list.insert (place, one.steps, one.beats); list.plain[(size_t) place++] = false; }
                return list.storeIn (p, layer);
            }
        // More steps in the bar there, when its steps are the right size.
        auto into = [&] (int b, int place)
        {
            if (b < 0 || b > last) return false;
            const auto piece = pieceIn (list.stepBeats (b));
            if (piece.size() != 1 || count (b) + (int) piece[0].steps.size() > kMaxPolyPulses || list.beats[(size_t) b] + piece[0].beats > kMaxPolyBar) return false;
            auto& s = list.steps[(size_t) b];
            s.insert (s.begin() + place, piece[0].steps.begin(), piece[0].steps.end());
            list.beats[(size_t) b] += piece[0].beats;
            return true;
        };
        if (step == 0 && bar > 0 && into (bar - 1, count (bar - 1))) return list.storeIn (p, layer);
        if (into (bar, step)) return list.storeIn (p, layer);
        // Else bars of its own.
        const auto piece = pieceIn (0.0);
        if (piece.empty()) return false;
        if (! edge) list.cut (bar, step);
        int place = edge ? after : bar + 1;
        for (const auto& one : piece) { list.insert (place, one.steps, one.beats); list.plain[(size_t) place++] = ! one.real; }
        return list.storeIn (p, layer);
    }

    bool polyRemovePiece (const Polyrhythm& was, Polyrhythm& p, int layer, double from, double to)
    {
        if (layer < 0 || layer >= was.numLayers || layer >= p.numLayers) return false;
        constexpr double near = 1.0e-7;
        BarList list (was, layer);
        int bar = 0, step = 0;
        list.startAt (to, bar, step);
        list.startAt (from, bar, step);
        // Now steps start at both ends: the ones between them go.
        double at = 0.0;
        for (size_t b = 0; b < list.steps.size(); ++b) at += list.beats[b];
        for (int b = (int) list.steps.size() - 1; b >= 0; --b)
        {
            const double each = list.stepBeats (b);
            at -= list.beats[(size_t) b];
            auto& s = list.steps[(size_t) b];
            for (int k = (int) s.size() - 1; k >= 0; --k)
                if (at + each * k >= from - near && at + each * (k + 1) <= to + near) s.erase (s.begin() + k);
            if (s.empty()) list.erase (b);
            else list.beats[(size_t) b] = each * (double) s.size();
        }
        return list.storeIn (p, layer);
    }

    std::pair<double, double> polyLoopAfter (double from, double to, double offset, double length, double at, double removed, double added)
    {
        constexpr double near = 1.0e-7;
        auto moved = [&] (double t, bool end)
        {
            const double x = t - offset;
            const double round = end ? std::ceil (x / length - near) - 1.0 : std::floor (x / length + near);   // an end belongs to the time round before it
            double pos = x - round * length;
            if (end ? pos > at + near : pos >= at - near) pos = pos >= at + removed - near ? pos - removed + added : at;
            return offset + round * (length + added - removed) + pos;
        };
        return { moved (from, false), moved (to, true) };
    }

    bool polyRemoveBar (Polyrhythm& p, int layer, int bar)
    {
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto beats = barLengths (p, layer);
        if (bar < 0 || bar >= (int) bars.size() || bars.size() < 2) return false;
        bars.erase (bars.begin() + bar);
        beats.erase (beats.begin() + bar);
        if (! setBars (p, layer, bars, beats)) return false;
        p.layers[(size_t) layer].plainBars = bitOut (p.layers[(size_t) layer].plainBars, bar);
        return true;
    }

    bool polySetBarBeats (Polyrhythm& p, int layer, int bar, double length)
    {
        auto bars = loopsOf (p.layers[(size_t) layer]);
        auto beats = barLengths (p, layer);
        if (bar < 0 || bar >= (int) bars.size() || length < kMinPolyBar - 1.0e-9 || length > kMaxPolyBar + 1.0e-9) return false;
        if (const int steps = stepsIn (length, beats[(size_t) bar] / (double) bars[(size_t) bar].size()); steps > 0)
            resizeBar (bars[(size_t) bar], steps);
        beats[(size_t) bar] = length;
        return setBars (p, layer, bars, beats);
    }

    bool polySetStepBeats (Polyrhythm& p, int layer, double beats)
    {
        if (layer < 0 || layer >= p.numLayers || beats <= 0.0) return false;
        const double times = beats * polyLoopSteps (p.layers[(size_t) layer]) / polyBarBeats (p, layer, 0);
        auto scaled = [times] (double v)
        {
            v *= times;   // 13 x 17/13 is 17, not 17.000000000000004
            const double exact = std::round (v * kPolyGrid) / kPolyGrid;
            return std::abs (v - exact) < 1.0e-9 ? exact : v;
        };
        auto within = [] (double v, double low, double high) { return v >= low - 1.0e-9 && v <= high + 1.0e-9; };
        Polyrhythm next = p;
        next.bpm = scaled (p.bpm);
        next.cycleBeats = scaled (p.cycleBeats);
        if (! within (next.bpm, 1.0, 300.0) || ! within (next.cycleBeats, 0.5, kMaxPolyBeats)) return false;
        next.rampTo = std::clamp (std::round (p.rampTo * times), 1.0, 300.0);
        for (int i = 0; i < next.numLayers; ++i)
        {
            auto& l = next.layers[(size_t) i];
            l.offset = scaled (l.offset);
            if (l.length > 0.0)
            {
                l.length = scaled (l.length);
                if (! within (l.length, 0.125, kMaxPolyBeats)) return false;
                const double unit = l.lengthUnit * times;
                l.lengthUnit = std::abs (unit - std::round (unit)) < 1.0e-6 && unit <= 4.0 * kPolyGrid ? (int) std::lround (unit) : 0;
            }
            if (l.ownBars)
                for (int b = 0; b < l.loops; ++b)
                {
                    l.barBeats[(size_t) b] = scaled (l.barBeats[(size_t) b]);
                    if (! within (l.barBeats[(size_t) b], kMinPolyPiece, kMaxPolyBar)) return false;
                }
        }
        p = next;
        return true;
    }

    void polyEqualBars (PolyLayer& l)
    {
        if (! l.ownBars) return;
        l.ownBars = false;
        store (l, stepsOf (l));
    }

    void polyCopyLoop (PolyLayer& l, int from)
    {
        auto loops = loopsOf (l);
        if (from < 0 || from >= (int) loops.size()) return;
        const auto one = loops[(size_t) from];
        for (size_t b = 0; b < loops.size(); ++b)
        {
            loops[b] = one;   // a longer or shorter bar: steps of the same size, when they fit
            if (l.ownBars)
                if (const int steps = stepsIn (l.barBeats[b], l.barBeats[(size_t) from] / (double) one.size()); steps > 0)
                    resizeBar (loops[b], steps);
        }
        polyStoreSteps (l, wrapLoops (loops));
    }

    std::vector<int> polyStepsPerBar (const PolyLayer& l)
    {
        if (l.loops <= 1) return { l.pulses };
        std::vector<int> out;
        for (const auto& one : loopsOf (l)) out.push_back (std::max (1, (int) one.size()));
        out.resize ((size_t) l.loops, out.back());
        return out;
    }

    int polyLoopSteps (const PolyLayer& l) { return polyStepsPerBar (l).front(); }

    void polySetChance (PolyLayer& l, int hit, int chance)
    {
        changeLeaf (l, hit, [chance] (LeafRef& r) { (*r.list)[r.index].chance = std::clamp (chance, 1, 100); });
    }

    void polyToggleRest (PolyLayer& l, int hit)
    {
        changeLeaf (l, hit, [] (LeafRef& r) { auto& n = (*r.list)[r.index]; n.rest = ! n.rest; });
    }

    void polySetParts (PolyLayer& l, int hit, int parts, bool own)
    {
        parts = std::clamp (parts, 1, kMaxPolyGroup);
        changeLeaf (l, hit, [parts, own] (LeafRef& r)
        {
            if (own || r.parent == nullptr)
            {
                if (parts > 1)
                {
                    PolyNode group { false, 100, std::vector<PolyNode> ((size_t) parts) };
                    group.parts[0].accent = (*r.list)[r.index].accent;   // an accent stays where it was: on the first part
                    (*r.list)[r.index] = group;
                }
            }
            else if (parts == 1)
            {
                PolyNode one;
                one.accent = r.parent->parts[0].accent;
                *r.parent = one;
            }
            else
                r.parent->parts.resize ((size_t) parts);
        });
    }

    int polyPartsOf (const PolyLayer& l, int hit)
    {
        auto steps = stepsOf (l);
        LeafRef ref;
        int count = hit;
        if (! findLeaf (steps, nullptr, count, ref) || ref.parent == nullptr) return 1;
        return (int) ref.parent->parts.size();
    }

    std::vector<PolyGroupSpan> polyGroups (const PolyLayer& l)
    {
        std::vector<PolyGroupSpan> out;
        std::function<void (const std::vector<PolyNode>&, double, double, int)> walk =
            [&] (const std::vector<PolyNode>& nodes, double from, double length, int depth)
        {
            const double part = length / (double) std::max<size_t> (1, nodes.size());
            for (size_t i = 0; i < nodes.size(); ++i)
                if (! nodes[i].parts.empty())
                {
                    out.push_back ({ from + part * (double) i, part, (int) nodes[i].parts.size(), depth });
                    walk (nodes[i].parts, from + part * (double) i, part, depth + 1);
                }
        };
        const auto steps = stepsOf (l);
        if (l.ownBars && (int) steps.size() == l.loops)
            for (int b = 0; b < l.loops; ++b) walk ({ steps[(size_t) b] }, polyLoopStart (l, b), polyLoopShare (l, b), 0);
        else
            walk (steps, 0.0, 1.0, 0);
        return out;
    }

    bool polyCycleSounds (const Polyrhythm& p, int layer, long long cycle)
    {
        if (layer == 0 || p.gap == 0 || cycle < 0) return true;
        if (p.gap == 1) return cycle % 2 == 0;
        return (cycle / 2) % 2 == 0;
    }

    double polyBpmAt (const Polyrhythm& p, long long cycle)
    {
        if (! p.rampOn || cycle <= 0) return p.bpm;
        const double steps = (double) (cycle / std::max (1, p.rampEvery));
        const double step = std::abs (p.rampStep);
        return p.rampTo >= p.bpm ? std::min (p.rampTo, p.bpm + steps * step)
                                 : std::max (p.rampTo, p.bpm - steps * step);
    }

    double polyBpmUnderPhrase (const Polyrhythm& p, double beat, double start)
    {
        return polyBpmAt (p, polyBarAt (p, std::max (0.0, beat - start)));
    }

    std::string polyName (const Polyrhythm& p)
    {
        std::string s;
        for (int i : audibleLayers (p))
            s += (s.empty() ? "" : ":") + std::to_string (polyLoopSteps (p.layers[(size_t) i]));
        return s;
    }

    std::vector<PolyLineUp> polyLineUps (const Polyrhythm& p, double fromBeat)
    {
        // Every hit in this cycle, of every layer (a layer with its own length: of each of its loops in it), in time order.
        const double cycle = polyBarLength (p, polyBarAt (p, fromBeat)), to = fromBeat + cycle;
        std::vector<std::pair<double, int>> hits;   // when, layer
        for (int i : audibleLayers (p))
        {
            const auto& l = p.layers[(size_t) i];
            polyForEachHit (p, i, fromBeat, to, [&] (double t, int k, long long, double) { if (! isRest (l, k)) hits.push_back ({ t, i }); });
        }
        std::sort (hits.begin(), hits.end());
        std::vector<PolyLineUp> out;
        for (size_t a = 0; a < hits.size(); )
        {
            size_t b = a;
            std::vector<int> layers;
            for (; b < hits.size() && hits[b].first - hits[a].first < 1.0e-6; ++b) layers.push_back (hits[b].second);
            std::sort (layers.begin(), layers.end());
            layers.erase (std::unique (layers.begin(), layers.end()), layers.end());
            if (layers.size() >= 2) out.push_back ({ (hits[a].first - fromBeat) / cycle, hits[a].first, layers });
            a = b;
        }
        return out;
    }

    int polyCountingGrid (const Polyrhythm& p, int maxSteps)
    {
        const auto layers = audibleLayers (p);
        if (layers.empty()) return 0;
        std::vector<double> phases;
        const double period = polyPeriod (p) > 0.0 ? polyPeriod (p) : p.cycleBeats;
        for (int i : layers)
        {
            // Hits of one layer are all in different places: more of them than counts = no grid can hold them.
            const auto& l = p.layers[(size_t) i];
            const auto sounding = std::count (l.hitRest.begin(), l.hitRest.begin() + l.numHits, (uint8_t) 0);
            if ((double) sounding * std::floor (period / polyLayerBeats (p, i) + 1.0e-9) > (double) maxSteps) return 0;
            const auto more = hitPhases (p, i);
            phases.insert (phases.end(), more.begin(), more.end());
        }
        // The smallest grid that holds every hit (splits and offsets may need a finer one than the steps).
        for (int grid = 1; grid <= maxSteps; ++grid)
            if (std::all_of (phases.begin(), phases.end(), [grid] (double ph) { return std::abs (ph * grid - std::round (ph * grid)) < 1.0e-6; }))
                return grid;
        return 0;
    }

    std::vector<int> polyGridHits (const Polyrhythm& p, int layer, int grid)
    {
        std::vector<int> out;
        if (grid <= 0 || layer < 0 || layer >= p.numLayers) return out;
        for (double ph : hitPhases (p, layer))
            out.push_back ((int) std::lround (ph * grid) % grid);
        std::sort (out.begin(), out.end());
        out.erase (std::unique (out.begin(), out.end()), out.end());
        return out;
    }

    PolyLesson polyLesson (const Polyrhythm& p)
    {
        PolyLesson lesson;
        const auto layers = audibleLayers (p);
        const double seconds = p.cycleBeats * 60.0 / std::max (1.0, p.bpm);
        bool anyOwn = false;
        for (int i : layers) anyOwn = anyOwn || p.layers[(size_t) i].length > 0.0 || p.layers[(size_t) i].ownBars;
        const double period = polyPeriod (p);
        const std::string cycle = "One cycle = " + polyBeatsText (p.cycleBeats) + (p.cycleBeats == 1.0 ? " beat" : " beats")
                                + " (" + num (seconds) + " s at " + num (p.bpm) + " BPM).";
        if (p.numLayers <= 0)
        {
            lesson.what = "No layers yet. Press + Layer (under the layers) or pick a preset.";
            return lesson;
        }
        if (layers.empty())
        {
            lesson.what = "Every layer is muted. Turn one on (M) to hear it.";
            return lesson;
        }
        auto shown = [] (const PolyLayer& l)
        {
            return l.pattern.size() <= 200 ? l.pattern : l.pattern.substr (0, l.pattern.rfind (' ', 200)) + " ...";
        };
        // Split steps, said in plain words.
        auto splits = [&p, &shown] (int i)
        {
            const auto& l = p.layers[(size_t) i];
            if (! l.hasSplits()) return std::string();
            if (l.loops > 1)
                return " " + capital (layerName (p, i)) + " plays " + std::to_string (l.loops) + " bars in turn"
                     + (l.ownBars ? ": " + polyBarsText (l) : std::string()) + " (" + shown (l)
                     + "): one bracket per bar, and each bar can be different. The other layers do not follow its bars.";
            return " " + capital (layerName (p, i)) + " plays " + shown (l) + ": " + std::to_string (l.pulses)
                 + " steps and " + std::to_string (l.numHits) + " hits. The hits in brackets share one step's time, "
                   "so they are faster; the layer still lasts one cycle.";
        };
        if (layers.size() == 1)
        {
            lesson.what = "One layer: " + std::to_string (polyLoopSteps (p.layers[(size_t) layers[0]]))
                        + " even steps in each cycle. Add a second layer (or pick a preset) to make a polyrhythm. " + cycle
                        + splits (layers[0]);
            return lesson;
        }

        // What it is.
        std::vector<int> pulses;
        for (int i : layers) pulses.push_back (polyLoopSteps (p.layers[(size_t) i]));
        const auto name = polyName (p);
        bool anySplit = false;
        for (int i : layers) anySplit = anySplit || p.layers[(size_t) i].hasSplits();
        const std::string unit = anySplit ? " even steps" : " even hits";   // split steps hold more hits than steps
        if (anyOwn)   // a polymeter: the layers do not share one length
            lesson.what = "A polymeter: some layers have their own length, so they do not fit the cycle. They loop on "
                          "their own, drift against the cycle and the other layers, and meet them again only after a while.";
        else if (layers.size() == 2)
            lesson.what = name + " means " + std::to_string (pulses[0]) + unit + " in the same time as "
                        + std::to_string (pulses[1]) + unit + ". Both play at once.";
        else
            lesson.what = name + " means " + listOf (pulses) + unit + " in the same time, all at once.";
        if (! anyOwn)
            lesson.what += " " + cycle + " The layers start the cycle together and meet again at the start of the next one.";
        else
        {
            lesson.what += " " + cycle;
            for (int i : layers)
                if (const double loop = p.layers[(size_t) i].length; loop > 0.0 && ! p.layers[(size_t) i].ownBars)
                {
                    const double back = onUnits (loop) && onUnits (p.cycleBeats)
                                      ? (double) std::lcm (units (loop), units (p.cycleBeats)) / kPolyGrid : 0.0;
                    lesson.what += " " + capital (layerName (p, i)) + " has its own length: " + polyBeatsText (loop) + " beats ("
                                 + polyBeatsText (loop * 4.0) + " sixteenths). It loops on its own, so it lands somewhere else in every "
                                   "cycle (see it in the lanes)"
                                 + (back > 0.0 ? " and starts with the cycle again every " + polyBeatsText (back) + " beats." : ".");
                }
            lesson.what += period > 0.0 ? " Everything starts together again every " + polyBeatsText (period) + " beats ("
                                           + polyBeatsText (polyHasBars (p) ? period / polySequenceBeats (p) * p.layers[(size_t) polyBarLayer (p)].loops : period / p.cycleBeats)
                                           + (polyHasBars (p) ? " bars)." : " cycles).")
                                         : " The layers take very long to start together again.";
        }
        if (polyHasBars (p))
            lesson.what += " The bar lines (and the cycle numbers) follow layer " + std::to_string (polyBarLayer (p) + 1) + ".";
        for (int i : layers)
        {
            const auto& l = p.layers[(size_t) i];
            lesson.what += splits (i);
            if (std::abs (polyLoopSteps (l) - p.cycleBeats) < 1.0e-9 && ! l.hasSplits())
                lesson.what += " " + capital (layerName (p, i)) + " is the beat: one hit every beat.";
            if (std::abs (l.offset) > 1.0e-9)
                lesson.what += " " + capital (layerName (p, i)) + " comes " + polyBeatsText (std::abs (l.offset)) + " beats "
                             + (l.offset > 0.0 ? "late." : "early.");
        }

        // Where they meet: in one cycle, or (own lengths) over the whole time until everything starts together again.
        const bool overPeriod = anyOwn && period > 0.0 && period <= 64.0 * p.cycleBeats;
        std::vector<PolyLineUp> ups;
        for (long long bar = 0; polyBarStart (p, bar) < (overPeriod ? period : polyBarLength (p, 0)) - 1.0e-9; ++bar)
            for (auto& u : polyLineUps (p, polyBarStart (p, bar))) ups.push_back (u);
        const std::string per = overPeriod ? " in " + polyBeatsText (period) + " beats" : anyOwn ? " in the first cycle" : " a cycle";
        int allTogether = 0;
        for (const auto& u : ups) if (u.layers.size() == layers.size()) ++allTogether;
        const std::string all = layers.size() == 2 ? "The two layers" : "All " + std::to_string (layers.size()) + " layers";
        lesson.meet = allTogether > 0 ? all + " hit together " + times (allTogether) + per + "."
                                      : layers.size() == 2 ? "The two layers never hit together." : "The layers never all hit together.";
        bool anyOffset = false;
        for (int i : layers) anyOffset = anyOffset || std::abs (p.layers[(size_t) i].offset) > 1.0e-9;
        int pairs = 0;
        for (size_t a = 0; a < layers.size(); ++a)
            for (size_t b = a + 1; b < layers.size(); ++b)
            {
                if (layers.size() == 2 || ++pairs > 6) continue;   // two layers: said above
                int met = 0;
                for (const auto& u : ups)
                    if (std::find (u.layers.begin(), u.layers.end(), layers[a]) != u.layers.end()
                        && std::find (u.layers.begin(), u.layers.end(), layers[b]) != u.layers.end()) ++met;
                lesson.meet += " " + std::to_string (pulses[a]) + " and " + std::to_string (pulses[b])
                             + (met == 0 ? " never meet." : " meet " + times (met) + (anyOwn ? per : "") + ".");
            }
        if (pairs > 6) lesson.meet += " (and more pairs: the gold lines in the lanes show every place they meet).";
        if (! anyOffset && ! anyOwn)
            lesson.meet += " Rule: two layers meet as many times as the biggest number that divides both"
                           " (3 and 2: once; 4 and 6: twice).";

        // How to count.
        const int grid = polyCountingGrid (p);
        if (grid > 0)
        {
            const double span = period > 0.0 ? period : p.cycleBeats;
            lesson.count = "Count 1 to " + std::to_string (grid) + " evenly over "
                         + (anyOwn ? polyBeatsText (span) + " beats (until everything starts together again)" : std::string ("the cycle"));
            const double perBeat = grid / span;
            if (std::abs (perBeat - std::round (perBeat)) < 1.0e-9)
                lesson.count += " (" + std::to_string ((int) std::round (perBeat)) + (perBeat == 1.0 ? " count" : " counts") + " per beat)";
            lesson.count += ". Every layer falls on these counts:";
            std::set<int> together;
            for (int i : layers)
            {
                auto hits = polyGridHits (p, i, grid);
                for (int& h : hits) { together.insert (h); ++h; }
                lesson.count += " " + capital (layerName (p, i)) + " on " + listOf (hits) + ".";
            }
            std::vector<int> all (together.begin(), together.end());
            for (int& h : all) ++h;
            lesson.count += " Together you hear " + listOf (all) + ".";

            bool plain = ! anyOffset;
            for (int i : layers)
            {
                plain = plain && ! p.layers[(size_t) i].hasSplits();
                for (int k = 0; k < p.layers[(size_t) i].numHits; ++k) plain = plain && ! isRest (p.layers[(size_t) i], k);
            }
            const std::set<int> set (pulses.begin(), pulses.end());
            if (plain && layers.size() == 2 && set == std::set<int> { 2, 3 })
                lesson.count += " Or say \"not dif-fi-cult\": one syllable per hit. The 2 is on \"not\" and \"fi\".";
            if (plain && layers.size() == 2 && set == std::set<int> { 3, 4 })
                lesson.count += " Or say \"pass the gol-den but-ter\": one syllable per hit. The 3 is on \"pass\", \"gol\" and \"but\".";
        }
        else if (anyOwn)
            lesson.count = "Too long to count all the way through. Count the beat (the cycle's numbers) and, against it, "
                           "each own-length layer in its own group: 1-2-3-4-5 on 16ths for 5 sixteenths, again and again. "
                           "Its group starts on a different part of the beat each time; it comes back to the beat when its "
                           "length and the cycle line up.";
        else
            lesson.count = "These layers share no grid that is small enough to count (more than 48 counts a cycle). "
                           "Count the slowest layer and feel the others against it.";

        // Exercises, slow to fast.
        int slow = layers[0], fast = layers[0];
        for (int i : layers)
        {
            if (polyLoopSteps (p.layers[(size_t) i]) < polyLoopSteps (p.layers[(size_t) slow])) slow = i;
            if (polyLoopSteps (p.layers[(size_t) i]) > polyLoopSteps (p.layers[(size_t) fast])) fast = i;
        }
        lesson.exercises =
            "1. Slow first: set the tempo to 60 BPM or less. Tap " + layerName (p, slow) + " with your foot and count out loud.\n"
            "2. Solo (S) " + layerName (p, fast) + " and clap or pick it. Then hear both and keep your foot going.\n"
            "3. Both together: foot on " + layerName (p, slow) + ", hand on " + layerName (p, fast)
            + ". Four cycles in a row without a mistake.\n"
            "4. Speed up: turn on \"Speed up\" (for example +5 BPM every 4 cycles) and stop when it falls apart.\n"
            "5. Test yourself: set Gaps to \"every 2nd cycle\". Only layer 1 keeps playing. Keep the others going in your "
            "head and check that you land together when they come back.\n"
            "6. On the guitar: \"Write to Play & Write\" puts each layer on its own string.";
        return lesson;
    }

    const std::vector<PolyPreset>& polyPresets()
    {
        static const std::vector<PolyPreset> presets {
            { "3:2",                 { 3, 2 } },
            { "4:3",                 { 4, 3 } },
            { "5:4",                 { 5, 4 } },
            { "5:3",                 { 5, 3 } },
            { "7:4",                 { 7, 4 } },
            { "7:5",                 { 7, 5 } },
            { "9:8",                 { 9, 8 } },
            { "3:4:5",               { 3, 4, 5 } },
            { "2:3:4:5",             { 2, 3, 4, 5 } },
            { "2 to 8 (7 layers)",   { 2, 3, 4, 5, 6, 7, 8 } },
            { "1 to 12 (12 layers)", { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 } },
            // Polymeters: groups on a shared pulse that loop on their own, over the beat (the last layer).
            { "5 vs 7 on 16ths (own lengths)", { 5, 7, 4 }, { 1.25, 1.75, 0.0 }, { "1 - - - -", "1 - - - - - -", "" },
              { PolySound::Kick, PolySound::Snare, PolySound::HiHat } },
            { "Groups of 3 on 16ths over 4/4", { 3, 4 }, { 0.75, 0.0 }, { "1 - -", "" }, { PolySound::Wood, PolySound::HiHat } },
            { "Groups of 5 on 16ths over 4/4", { 5, 4 }, { 1.25, 0.0 }, { "1 - - - -", "" }, { PolySound::Wood, PolySound::HiHat } },
            { "Groups of 7 on 8ths over 4/4", { 7, 4 }, { 3.5, 0.0 }, { "1 - - - - - -", "" }, { PolySound::Wood, PolySound::HiHat } },
            { "3 vs 4 on 8ths (own lengths)", { 3, 4, 4 }, { 1.5, 2.0, 0.0 }, { "1 - -", "1 - - -", "" },
              { PolySound::Clave, PolySound::Wood, PolySound::HiHat } },
        };
        return presets;
    }

    void polyApplyPreset (Polyrhythm& p, const PolyPreset& preset)
    {
        polySetPulses (p, preset.pulses);
        for (int i = 0; i < p.numLayers; ++i)
        {
            auto& l = p.layers[(size_t) i];
            if (i < (int) preset.lengths.size()) l.length = preset.lengths[(size_t) i];
            if (i < (int) preset.patterns.size() && ! preset.patterns[(size_t) i].empty()) polySetPattern (l, preset.patterns[(size_t) i]);
            if (i < (int) preset.sounds.size()) l.sound = preset.sounds[(size_t) i];
        }
    }

    PolyLayer polyDefaultLayer (int index, int pulses)
    {
        // A C major chord going down: the layers sound like one chord, each easy to pick out.
        static const int notes[kMaxPolyLayers] { 84, 79, 76, 72, 67, 64, 60, 55, 52, 48, 43, 40, 36, 31, 28, 24 };
        PolyLayer l;
        polySetSteps (l, pulses);
        l.note = notes[std::clamp (index, 0, kMaxPolyLayers - 1)];
        l.colour = std::clamp (index, 0, kMaxPolyLayers - 1);
        l.sound = PolySound::Wood;
        return l;
    }

    void polySetPulses (Polyrhythm& p, const std::vector<int>& pulses)
    {
        p.numLayers = std::clamp ((int) pulses.size(), 1, kMaxPolyLayers);
        for (int i = 0; i < p.numLayers; ++i)
            p.layers[(size_t) i] = polyDefaultLayer (i, pulses[(size_t) i]);
    }

    std::string polyToText (const Polyrhythm& p)
    {
        std::ostringstream s;
        s.precision (10);
        s << "POLY 1\n";
        s << "C " << p.cycleBeats << ' ' << p.bpm << ' ' << (p.accentFirst ? 1 : 0) << ' ' << p.volume << ' ' << p.gap
          << ' ' << (p.rampOn ? 1 : 0) << ' ' << p.rampTo << ' ' << p.rampStep << ' ' << p.rampEvery << '\n';
        s << "M " << (p.followTempo ? 1 : 0) << ' ' << p.midiChannel << ' ' << (p.rollOnce ? 1 : 0) << ' ' << p.rollSeed << '\n';
        for (int i = 0; i < p.numLayers; ++i)
        {
            const auto& l = p.layers[(size_t) i];
            s << "L " << l.pulses << ' ' << l.offset << ' ' << (int) l.sound << ' ' << l.note << ' ' << l.volume << ' '
              << (l.muted ? 1 : 0) << ' ' << (l.solo ? 1 : 0) << " 0 " << l.length << ' ' << l.colour << ' '
              << l.lengthUnit / (double) (kPolyGrid / kPolyGridSaved)
              << ' ' << l.loops << ' ' << l.target << '\n';
            s << "P " << l.patternText() << '\n';
            if (l.plainBars.any())
            {
                s << "Q";
                for (int b = 0; b < l.loops; ++b) if (l.plainBars[(size_t) b]) s << ' ' << b;
                s << '\n';
            }
            if (l.ownBars && l.loops > 1)
            {
                s << "N";
                for (int b = 0; b < l.loops; ++b) s << ' ' << l.barBeats[(size_t) b];
                s << '\n';
            }
        }
        return s.str();
    }

    Polyrhythm polyFromText (const std::string& text)
    {
        Polyrhythm p;
        std::istringstream in (text);
        std::string line;
        if (! std::getline (in, line) || line.rfind ("POLY", 0) != 0)
            return p;
        int count = 0;
        std::vector<double> shared;   // older text: one bar list for the whole rhythm
        while (std::getline (in, line))
        {
            std::istringstream ls (line);
            std::string tag;
            ls >> tag;
            if (tag == "C")
            {
                int accent = 1, ramp = 0;
                ls >> p.cycleBeats >> p.bpm >> accent >> p.volume >> p.gap >> ramp >> p.rampTo >> p.rampStep >> p.rampEvery;
                p.accentFirst = accent != 0;
                p.rampOn = ramp != 0;
            }
            else if (tag == "B")
            {
                int n = 0;
                ls >> n;
                for (int b = 0; b < std::min (n, kMaxPolyLoops); ++b)
                    if (double v = 0.0; ls >> v) shared.push_back (std::clamp (v, 0.5, 64.0));
            }
            else if (tag == "M")
            {
                int follow = 0, once = 0;
                ls >> follow >> p.midiChannel >> once >> p.rollSeed;   // older: no dice
                p.followTempo = follow != 0;
                p.rollOnce = once != 0;
            }
            else if (tag == "L" && count < kMaxPolyLayers)
            {
                PolyLayer l = polyDefaultLayer (count, 3);
                int sound = 0, muted = 0, solo = 0, steps = 3;
                uint64_t rests = 0;   // older text: bit k = step k silent (now in the pattern)
                double unit = 0.0;    // in 1/kPolyGridSaved beat
                ls >> steps >> l.offset >> sound >> l.note >> l.volume >> muted >> solo >> rests >> l.length >> l.colour   // older: neither
                   >> unit >> l.loops;                                                                                  // older: not there
                if (! (ls >> l.target)) l.target = 0;                                                                   // older: Chords
                l.target = std::clamp (l.target, -1, 8);
                l.loops = std::clamp (l.loops, 1, kMaxPolyLoops);
                l.lengthUnit = (int) std::clamp (std::llround (unit * (kPolyGrid / kPolyGridSaved)), 0LL, 4LL * kPolyGrid);
                l.colour = std::clamp (l.colour, 0, kMaxPolyLayers - 1);
                l.length = std::clamp (l.length, 0.0, kMaxPolyBeats);
                polySetSteps (l, steps);
                for (int k = 0; k < l.pulses && k < 64; ++k)
                    if (((rests >> k) & 1u) != 0) polyToggleRest (l, k);
                l.sound = (PolySound) std::clamp (sound, 0, (int) PolySound::NumSounds - 1);
                l.note = std::clamp (l.note, 0, 127);
                l.muted = muted != 0;
                l.solo = solo != 0;
                p.layers[(size_t) count++] = l;
            }
            else if (tag == "P" && count > 0)
            {
                auto& l = p.layers[(size_t) count - 1];
                polySetPattern (l, line.size() > 2 ? line.substr (2) : std::string());
                if (l.pulses != l.loops) l.loops = 1;   // loops = one top-level group each
            }
            else if ((tag == "Q" || tag == "A") && count > 0)   // bars without an accent: their numbers from 0 (A = a few days of tests: as bits)
            {
                auto& l = p.layers[(size_t) count - 1];
                unsigned v = 0;
                if (tag == "Q") { while (ls >> v) if ((int) v < l.loops) l.plainBars[v] = true; }
                else if (ls >> v) for (int b = 0; b < std::min (16, l.loops); ++b) l.plainBars[(size_t) b] = ((v >> b) & 1u) != 0;
            }
            else if (tag == "N" && count > 0)
            {
                auto& l = p.layers[(size_t) count - 1];
                int n = 0;
                for (double v = 0.0; n < l.loops && ls >> v; ++n) l.barBeats[(size_t) n] = std::clamp (v, kMinPolyPiece, kMaxPolyBar);
                l.ownBars = l.loops > 1 && n == l.loops;
                store (l, stepsOf (l));
            }
        }
        p.numLayers = count;   // 0 = every layer was removed
        p.cycleBeats = std::clamp (p.cycleBeats, 0.5, kMaxPolyBeats);
        if (shared.size() >= 2)
            for (int i = 0; i < count; ++i)
            {
                // The old bar list: every "Cycle" layer played its steps (with loops: loop bar % loops) spread over each
                // bar. Now those layers have these bars themselves (as many rounds of the list as fit).
                if (p.layers[(size_t) i].length > 0.0) continue;
                const auto loops = loopsOf (p.layers[(size_t) i]);
                const size_t list = shared.size();
                for (size_t n = std::lcm (list, loops.size()); n >= list; n -= list)
                {
                    std::vector<std::vector<PolyNode>> bars;
                    std::vector<double> beats;
                    for (size_t b = 0; b < n; ++b) { bars.push_back (loops[b % loops.size()]); beats.push_back (shared[b % list]); }
                    if (setBars (p, i, bars, beats)) break;
                }
            }
        p.bpm = std::clamp (p.bpm, 1.0, 400.0);
        p.gap = std::clamp (p.gap, 0, 2);
        p.rampEvery = std::max (1, p.rampEvery);
        p.midiChannel = std::clamp (p.midiChannel, 0, 16);
        return p;
    }

    int polyRetimeNotes (Phrase& phrase, const std::vector<int>& selection, const Polyrhythm& p, int cycles,
                         std::vector<NoteEvent>* written, bool accents)
    {
        accents = accents && polyHasAccents (p);
        std::vector<int> chosen;
        for (int i : selection)
            if (i >= 0 && i < (int) phrase.notes.size()) chosen.push_back (i);
        std::sort (chosen.begin(), chosen.end());
        chosen.erase (std::unique (chosen.begin(), chosen.end()), chosen.end());
        if (chosen.empty()) return 0;
        std::stable_sort (chosen.begin(), chosen.end(), [&] (int a, int b)
        {
            const auto& x = phrase.notes[(size_t) a];
            const auto& y = phrase.notes[(size_t) b];
            return x.start != y.start ? x.start < y.start : x.string < y.string;
        });
        const double start = phrase.notes[(size_t) chosen.front()].start;
        const double span = polyBarStart (p, std::max (1, cycles));

        // The hits of each target (-1 = Chords, else a string), all layers aimed at it together.
        std::set<int> strings;
        for (int i = 0; i < p.numLayers; ++i)
            if (p.layers[(size_t) i].target > 0) strings.insert (p.layers[(size_t) i].target - 1);
        struct Hit { double at; bool accent; };   // beats from `start`
        std::vector<std::pair<int, std::vector<Hit>>> hits;   // target, its hits
        auto hitsOf = [&] (int key) -> std::vector<Hit>&
        {
            for (auto& h : hits) if (h.first == key) return h.second;
            hits.push_back ({ key, {} });
            return hits.back().second;
        };
        for (int i = 0; i < p.numLayers; ++i)
        {
            const auto& l = p.layers[(size_t) i];
            if (l.target < 0) continue;
            auto& times = hitsOf (l.target > 0 ? l.target - 1 : -1);
            polyForEachHit (p, i, 0.0, span, [&] (double t, int k, long long, double)
            {
                if (! l.hitRest[(size_t) k] && t >= -1.0e-9 && t < span - 1.0e-9) times.push_back ({ std::max (0.0, t), polyAccented (p, l, k) });
            });
        }

        // The selected notes of each target, in time order: one note (a string), or a chord at a time.
        int nextGroup = 0;
        for (const auto& n : phrase.notes) nextGroup = std::max (nextGroup, n.group + 1);
        std::vector<int> replaced;
        std::vector<NoteEvent> made;
        for (auto& [key, times] : hits)
        {
            std::sort (times.begin(), times.end(), [] (const Hit& a, const Hit& b) { return a.at < b.at; });
            std::vector<Hit> single;   // two layers at once are one hit, accented when one of them is
            for (const auto& h : times)
                if (single.empty() || h.at - single.back().at >= 1.0e-9) single.push_back (h);
                else single.back().accent = single.back().accent || h.accent;
            times = single;
            std::vector<std::vector<int>> events;
            for (int i : chosen)
            {
                const auto& n = phrase.notes[(size_t) i];
                if ((key >= 0 && n.string != key) || (key < 0 && strings.count (n.string) > 0)) continue;
                const bool sameChord = key < 0 && ! events.empty()
                                    && std::abs (phrase.notes[(size_t) events.back().front()].start - n.start) < 1.0e-6;
                if (sameChord) events.back().push_back (i);
                else events.push_back ({ i });
            }
            if (events.empty() || times.empty()) continue;
            for (const auto& e : events) replaced.insert (replaced.end(), e.begin(), e.end());
            for (size_t h = 0; h < times.size(); ++h)
            {
                const auto& chord = events[h % events.size()];
                const int group = chord.size() > 1 ? nextGroup++ : -1;
                const double end = h + 1 < times.size() ? times[h + 1].at : span;
                for (int i : chord)
                {
                    auto n = phrase.notes[(size_t) i];
                    n.start = start + times[h].at;
                    n.length = std::max (1.0e-3, end - times[h].at);
                    if (accents) n.accent = times[h].accent;
                    n.group = group;
                    n.tuplet = 0;
                    n.tupletSpan = 0.0;
                    n.tupletFrom = 0.0;
                    made.push_back (n);
                }
            }
        }
        if (made.empty()) return 0;
        std::sort (replaced.begin(), replaced.end());
        for (auto it = replaced.rbegin(); it != replaced.rend(); ++it)
            phrase.notes.erase (phrase.notes.begin() + *it);
        phrase.notes.insert (phrase.notes.end(), made.begin(), made.end());
        if (written != nullptr) *written = made;
        return (int) made.size();
    }

    namespace
    {
        // A new own-length layer of `beats` beats with a hit at each start (beats from its beginning).
        bool addLayerFromStarts (Polyrhythm& p, std::vector<double> starts, double beats, int target, std::string* error)
        {
            auto fail = [error] (const std::string& why) { if (error != nullptr) *error = why; return false; };
            std::sort (starts.begin(), starts.end());
            starts.erase (std::unique (starts.begin(), starts.end(), [] (double a, double b) { return std::abs (a - b) < 1.0e-6; }), starts.end());
            // The coarsest grid that holds every start (in 1/kPolyGrid beat), with at most kMaxPolyPulses steps.
            for (int perBeat : { 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 16 })
            {
                const int unit = kPolyGrid / perBeat;
                const bool fits = std::all_of (starts.begin(), starts.end(), [unit] (double s)
                {
                    const double u = s * kPolyGrid / unit;
                    return std::abs (u - std::round (u)) < 1.0e-3;
                });
                const int steps = (int) std::lround (beats * kPolyGrid / unit);
                if (! fits || std::abs (beats * kPolyGrid / unit - steps) > 1.0e-6) continue;
                if (steps > kMaxPolyPulses)
                    return fail ("Too many steps (" + std::to_string (steps) + "): a layer holds up to " + std::to_string (kMaxPolyPulses)
                                 + ". Select fewer notes.");
                std::vector<bool> hit ((size_t) steps, false);
                for (double s : starts) hit[(size_t) std::lround (s * kPolyGrid / unit)] = true;
                std::string text;
                for (int k = 0; k < steps; ++k) text += (k > 0 ? " " : "") + std::string (hit[(size_t) k] ? "x" : "-");
                PolyLayer l = polyDefaultLayer (p.numLayers, steps);
                if (! polySetPattern (l, text, error)) return false;
                l.length = beats;
                l.lengthUnit = unit;
                l.target = target;
                for (int c = 0; c < kMaxPolyLayers; ++c)   // a colour no other layer has
                    if (std::none_of (p.layers.begin(), p.layers.begin() + p.numLayers, [c] (const PolyLayer& o) { return o.colour == c; }))
                    {
                        l.colour = c;
                        break;
                    }
                p.layers[(size_t) p.numLayers++] = l;
                return true;
            }
            return fail ("The notes are not on a grid a layer can hold (16ths, triplets, 32nds, 5s, 7s, 11s or 13s in a beat).");
        }
    }

    bool polyLayerFromNotes (Polyrhythm& p, const Phrase& phrase, const std::vector<int>& selection, std::string* error, bool perString)
    {
        auto fail = [error] (const std::string& why) { if (error != nullptr) *error = why; return false; };
        std::vector<const NoteEvent*> notes;
        double first = 1.0e9, last = -1.0e9, lastStart = -1.0e9;
        for (int i : selection)
            if (i >= 0 && i < (int) phrase.notes.size())
            {
                const auto& n = phrase.notes[(size_t) i];
                notes.push_back (&n);
                first = std::min (first, n.start);
                last = std::max (last, n.start + n.length);
                lastStart = std::max (lastStart, n.start);
            }
        if (notes.empty()) return fail ("No notes are selected in Play & Write.");
        const double beats = std::max (1.0, std::ceil (std::max (last - first, lastStart - first + 1.0e-6) - 1.0e-6));
        std::set<int> strings;
        for (const auto* n : notes) strings.insert (perString ? n->string : -1);
        if (p.numLayers + (int) strings.size() > kMaxPolyLayers)
            return fail ("Too many layers: " + std::to_string (strings.size()) + " more would be over " + std::to_string (kMaxPolyLayers) + ".");
        Polyrhythm next = p;
        bool flat = std::none_of (notes.begin(), notes.end(), [] (const NoteEvent* n) { return n->tuplet >= 2; });
        for (int s : strings)   // the highest string first
        {
            if (! flat) break;
            std::vector<double> starts;
            for (const auto* n : notes)
                if (s < 0 || n->string == s) starts.push_back (n->start - first);
            std::string why;
            if (! addLayerFromStarts (next, starts, beats, s < 0 ? 0 : s + 1, &why))
            {
                if (why.rfind ("Too many steps", 0) == 0) return fail (why);
                flat = false;   // on no grid: as a tree below
            }
        }
        if (! flat)
        {
            // Tuplets (also inside tuplets), or notes on no single grid: the rhythm as a tree of steps, as Play & Write's
            // Rhythm... shows it, so writing it back gives the same tuplets. Every layer in the same steps, from the same beat.
            next = p;
            std::vector<int> all;
            for (int i : selection)
                if (i >= 0 && i < (int) phrase.notes.size()) all.push_back (i);
            RhythmSelection whole;
            if (! rhythmOfNotes (phrase, all, whole, error)) return false;
            for (int s : strings)
            {
                std::vector<int> mine;
                for (int i : all)
                    if (s < 0 || phrase.notes[(size_t) i].string == s) mine.push_back (i);
                RhythmSelection sel;
                if (! rhythmOfNotes (phrase, mine, sel, error, whole.stepBeats)) return false;
                const double lead = (sel.from - whole.from) / whole.stepBeats;
                if (std::abs (lead - std::round (lead)) > 1.0e-6)
                    return fail ("The strings' rhythms do not line up in even steps: make one layer of all of them.");
                PolyNode rest;
                rest.rest = true;
                std::vector<PolyNode> steps ((size_t) std::lround (lead), rest);
                steps.insert (steps.end(), sel.steps.begin(), sel.steps.end());
                steps.resize (std::max (steps.size(), whole.steps.size()), rest);
                PolyLayer l = polyDefaultLayer (next.numLayers, (int) steps.size());
                if (! polyStoreSteps (l, steps))
                    return fail ("Too much for one layer (" + std::to_string (kMaxPolyPulses) + " steps, " + std::to_string (kMaxPolyHits)
                                 + " hits and rests, groups " + std::to_string (kMaxPolyDepth) + " deep at most): select fewer notes.");
                l.length = whole.stepBeats * (double) steps.size();
                l.lengthUnit = (int) std::llround (whole.stepBeats * kPolyGrid);
                l.target = s < 0 ? 0 : s + 1;
                for (int c = 0; c < kMaxPolyLayers; ++c)   // a colour no other layer has
                    if (std::none_of (next.layers.begin(), next.layers.begin() + next.numLayers, [c] (const PolyLayer& o) { return o.colour == c; }))
                    {
                        l.colour = c;
                        break;
                    }
                next.layers[(size_t) next.numLayers++] = l;
            }
        }
        p = next;
        return true;
    }

    int writePolyrhythm (Phrase& phrase, const Instrument& inst, const Polyrhythm& p, double startBeat, int cycles,
                         std::vector<int>* skipped, bool asHeard, bool accents)
    {
        accents = accents && polyHasAccents (p);
        auto setLoudness = [&] (NoteEvent& n, const PolyLayer& l, int k)
        {
            n.velocity = accents ? 80 : 100;
            n.accent = accents && polyAccented (p, l, k);
        };
        // First every layer's notes (string and fret come after), then the strings, then into the phrase.
        auto layers = audibleLayers (p);
        std::stable_sort (layers.begin(), layers.end(), [&] (int a, int b) { return p.layers[(size_t) a].note > p.layers[(size_t) b].note; });
        std::map<int, std::vector<NoteEvent>> made;
        // As heard: Gaps (by the cycle the hit is in) and chance hits (rolled with the seed), as the audio does.
        auto heard = [&] (int layer, int k, double t, long long loop)
        {
            if (! asHeard) return true;
            if (! polyCycleSounds (p, layer, polyBarAt (p, t))) return false;
            return polyRolledIn (p, layer, k, loop);
        };

        const double span = polyBarStart (p, cycles);   // the cycles (bars) written; own-length layers loop within them
        for (int i : layers)
        {
            const auto& l = p.layers[(size_t) i];
            if (l.loops > 1)
            {
                // Several bars: every hit where it sounds, no tuplet marks (the notation finds its own grid).
                polyForEachHit (p, i, 0.0, span, [&] (double t, int k, long long loop, double beats)
                {
                    if (isRest (l, k) || ! heard (i, k, t, loop)) return;
                    NoteEvent n;
                    n.start = startBeat + t;
                    n.length = std::min (beats, span - t);
                    setLoudness (n, l, k);
                    made[i].push_back (n);
                });
                continue;
            }
            const auto leaves = leavesOf (stepsOf (l));
            const double c = polyLayerBeats (p, i);   // one loop of this layer
            const double step = c / l.pulses;
            const bool onSteps = std::abs (l.offset / step - std::round (l.offset / step)) < 1.0e-9;   // whole steps late
            // Tuplet marks, also tuplets inside tuplets (rhythmLeaves, as Play & Write's step editor): the cycle in
            // groups of whole beats of the time signature (3 steps in 2 beats is one group), then every split step.
            // When the layer comes late by part of such a group, only the splits (no marks when the groups are tuplets).
            const int unit = phrase.meterAt (phrase.barAt (startBeat + 1.0e-9)).beatUnit;
            const double units = c * unit / 4.0;
            const int chunks = std::abs (units - std::round (units)) < 1.0e-9 ? std::gcd (l.pulses, std::max (1, (int) std::lround (units))) : 1;
            std::vector<PolyNode> chunked ((size_t) chunks);
            {
                const auto steps = stepsOf (l);
                for (int s = 0; s < (int) steps.size(); ++s) chunked[(size_t) (s / (l.pulses / chunks))].parts.push_back (steps[(size_t) s]);
            }
            const auto marks = rhythmLeaves (chunked, 0.0, c / chunks, unit);
            const int perChunk = l.pulses / chunks;
            const bool chunkTuplet = perChunk >= 2 && tupletNormal (perChunk, units / chunks) != perChunk;
            const double chunkSteps = l.offset / (c / chunks);
            const bool marksFit = onSteps && (! chunkTuplet || std::abs (chunkSteps - std::round (chunkSteps)) < 1.0e-9);
            for (int cyc = 0; cyc * c < span - 1.0e-9; ++cyc)
                for (int k = 0; k < l.numHits && k < (int) leaves.size(); ++k)
                {
                    if (isRest (l, k)) continue;
                    const auto& leaf = leaves[(size_t) k];
                    const double cycleStart = startBeat + cyc * c;
                    const double at = polyHitPhase (p, i, k) * c;
                    if (cyc * c + at >= span - 1.0e-9) continue;   // a loop cut off by the end of what is written
                    if (! heard (i, k, cyc * c + at, cyc)) continue;
                    const bool whole = (cyc + 1) * c <= span + 1.0e-9;
                    NoteEvent n;
                    n.start = cycleStart + at;
                    n.length = std::min (leaf.length * c, startBeat + span - n.start);
                    setLoudness (n, l, k);
                    if (whole && marksFit && k < (int) marks.size())   // no tuplet marks in a loop that is cut off
                    {
                        setTupletChain (n, marks[(size_t) k].chain);
                        shiftTuplets (n, n.start - marks[(size_t) k].at);   // where the hit really is (late, wrapped round)
                    }
                    made[i].push_back (n);
                }
        }

        // Strings: the highest note first, on a free string where it fits (frets 0-15, then up to 24; moved by octaves
        // if it must). No free string left: a string whose layers never start a hit at the same moment as this one.
        const int strings = inst.numStrings();
        std::vector<std::set<double>> startsOn ((size_t) strings);   // hit starts already on each string
        std::vector<bool> taken ((size_t) strings, false), shared ((size_t) strings, false);
        auto clashes = [&] (int s, const std::vector<NoteEvent>& notes)
        {
            return std::any_of (notes.begin(), notes.end(), [&] (const NoteEvent& n)
            {
                const auto closest = startsOn[(size_t) s].lower_bound (n.start - 1.0e-6);
                return closest != startsOn[(size_t) s].end() && *closest < n.start + 1.0e-6;
            });
        };
        std::vector<NoteEvent> placed;
        for (int i : layers)
        {
            auto& notes = made[i];
            int string = -1, fret = 0;
            auto find = [&] (bool share, int highest)
            {
                for (int shift : { 0, -12, 12, -24, 24, -36, 36 })
                    for (int s = 0; s < strings; ++s)
                    {
                        const int f = p.layers[(size_t) i].note + shift - inst.tuning()[(size_t) s];
                        if (f >= 0 && f <= highest && (share ? ! clashes (s, notes) : ! taken[(size_t) s]))
                        {
                            string = s;
                            fret = f;
                            return true;
                        }
                    }
                return false;
            };
            if (! find (false, 15) && ! find (false, kNumFrets) && ! find (true, 15) && ! find (true, kNumFrets))
            {
                if (skipped != nullptr) skipped->push_back (i);
                continue;
            }
            if (taken[(size_t) string]) shared[(size_t) string] = true;
            taken[(size_t) string] = true;
            for (auto& n : notes)
            {
                n.string = string;
                n.fret = fret;
                startsOn[(size_t) string].insert (n.start);
                placed.push_back (n);
            }
        }
        // A shared string sounds one note at a time: each note ends where the next one on it starts.
        std::sort (placed.begin(), placed.end(), [] (const NoteEvent& a, const NoteEvent& b) { return a.start < b.start; });
        for (size_t a = 0; a < placed.size(); ++a)
            if (shared[(size_t) placed[a].string])
                for (size_t b = a + 1; b < placed.size(); ++b)
                    if (placed[b].string == placed[a].string && placed[b].start > placed[a].start + 1.0e-6)
                    {
                        placed[a].length = std::min (placed[a].length, placed[b].start - placed[a].start);
                        break;
                    }
        phrase.notes.insert (phrase.notes.end(), placed.begin(), placed.end());
        phrase.sort();
        return (int) placed.size();
    }

    namespace
    {
        // A bar of this many quarter notes as a time signature: 4 -> 4/4, 3.5 -> 7/8, 1.25 -> 5/16; false = none.
        bool meterOfBeats (double beats, int& n, int& d)
        {
            for (int unit : { 4, 8, 16 })
            {
                const double count = beats * unit / 4.0;
                if (std::abs (count - std::round (count)) < 1.0e-9 && count >= 1.0 - 1.0e-9 && count <= 32.0 + 1.0e-9)
                {
                    n = (int) std::lround (count);
                    d = unit;
                    return true;
                }
            }
            return false;
        }
    }

    PolyWriteResult writePolyrhythmAt (Phrase& phrase, const Instrument& inst, const Polyrhythm& p, double cursor, int cycles,
                                       double firstBpm, bool asHeard, bool accents)
    {
        PolyWriteResult r;
        cycles = std::max (1, cycles);
        // From the bar line (a pickup is too short for a whole cycle: bar 1).
        int firstBar = phrase.barAt (cursor);
        if (firstBar == 0 && phrase.pickupBeats > 0.0) firstBar = 1;
        // Each cycle is a bar; one that is no time signature (longer than 32 beats...) goes over the bars that are there.
        bool asBars = true;
        for (int k = 0; k < cycles; ++k)
            if (int n = 0, d = 0; ! meterOfBeats (polyBarLength (p, k), n, d)) asBars = false;
        const double from = phrase.barStart (firstBar);
        auto barOfCycle = [&] (int k) { return asBars ? firstBar + k : phrase.barAt (from + polyBarStart (p, k) + 1.0e-6); };
        const int afterBar = asBars ? firstBar + cycles : phrase.barAt (from + polyBarStart (p, cycles) - 1.0e-6) + 1;
        const auto meterAfter = phrase.meterAt (afterBar);       // in force after the written bars: it comes back
        const double bpmAfter = phrase.bpmAt (afterBar, firstBpm);

        // Time signatures: each written bar as long as its cycle.
        std::vector<std::pair<int, int>> meters;
        for (int k = 0; k < cycles; ++k)
            if (int n = 0, d = 0; meterOfBeats (polyBarLength (p, k), n, d)) meters.push_back ({ n, d });
        r.metersImpossible = (int) meters.size() < cycles;
        if (! r.metersImpossible)
        {
            for (int k = 0; k < cycles; ++k)
                if (std::abs (phrase.barBeats (firstBar + k) - polyBarLength (p, k)) > 1.0e-9)
                {
                    phrase.setMeterFrom (firstBar + k, meters[(size_t) k].first, meters[(size_t) k].second);
                    r.meters = true;
                }
            if (r.meters)
                phrase.setMeterFrom (afterBar, meterAfter.beatsPerBar, meterAfter.beatUnit, meterAfter.groups);
        }

        // Tempo: its own tempo and Speed up, bar by bar (not when it plays at the app's tempo).
        if (! p.followTempo)
        {
            for (int k = 0; k < cycles; ++k)
            {
                const int bar = barOfCycle (k);
                const double bpm = polyBpmAt (p, k);
                if (std::abs (phrase.bpmAt (bar, firstBpm) - bpm) < 1.0e-6) continue;
                if (bar == 0) r.firstBpm = firstBpm = bpm;
                phrase.setTempoFrom (bar, bpm, firstBpm);
                r.tempos = true;
            }
            if (r.tempos) phrase.setTempoFrom (afterBar, bpmAfter, firstBpm);
        }

        r.start = phrase.barStart (firstBar);
        r.end = r.start + polyBarStart (p, cycles);
        r.added = writePolyrhythm (phrase, inst, p, r.start, cycles, &r.skipped, asHeard, accents);
        return r;
    }

    bool polyBarAsMeter (const Polyrhythm& p, int source, long long bar, MeterChange& out)
    {
        int layer = source < p.numLayers ? source : -1;
        if (layer < 0)
        {
            layer = polyBarLayer (p);
            const auto heard = audibleLayers (p);
            for (int i : heard) if (layer < 0 && p.layers[(size_t) i].length <= 0.0) layer = i;
            if (layer < 0 && ! heard.empty()) layer = heard.front();
        }
        const int loops = layer >= 0 ? std::max (1, p.layers[(size_t) layer].loops) : 1;
        const int which = (int) (((bar % loops) + loops) % loops);
        const double beats = layer >= 0 ? polyBarBeats (p, layer, which) : std::max (0.25, p.cycleBeats);
        int n = 4, d = 4;
        if (! meterOfBeats (beats, n, d)) return false;
        out = { 0, n, d, {} };
        if (layer < 0) return true;

        // The groups: from hit to hit (this bar of the layer).
        const auto& l = p.layers[(size_t) layer];
        std::vector<double> starts { 0.0 };
        const double barFrom = polyLoopStart (l, which), share = polyLoopShare (l, which);
        for (int k = 0; k < l.numHits; ++k)
        {
            const double in = (l.hitAt[(size_t) k] - barFrom) / share;   // where in this bar
            if (in > 1.0e-9 && in < 1.0 - 1.0e-9 && ! l.hitRest[(size_t) k]) starts.push_back (in * beats);
        }
        if (starts.size() == 1) return true;   // one hit says nothing about groups: the usual ones
        std::sort (starts.begin(), starts.end());
        starts.push_back (beats);
        for (int unit : { 8, 16 })
        {
            const int total = (int) std::lround (beats * unit / 4.0);
            if (unit < d || total > 32) continue;
            std::vector<int> gaps, groups;
            bool fits = true;
            for (size_t i = 0; i + 1 < starts.size(); ++i)
            {
                const double from = starts[i] * unit / 4.0, to = starts[i + 1] * unit / 4.0;
                gaps.push_back ((int) std::lround (to) - (int) std::lround (from));
                fits = fits && std::abs (from - std::round (from)) < 1.0e-6 && gaps.back() >= 2;
            }
            if (! fits) continue;
            // A long gap: in threes when the whole bar goes in threes, else in twos (an odd one ends with a three).
            const bool inThrees = std::find (gaps.begin(), gaps.end(), 3) != gaps.end()
                               && std::all_of (gaps.begin(), gaps.end(), [] (int g) { return g % 3 == 0; });
            for (int gap : gaps)
            {
                const int part = inThrees ? 3 : 2;
                for (; gap > 3; gap -= part) groups.push_back (part);
                groups.push_back (gap);
            }
            const bool threes = std::find (groups.begin(), groups.end(), 3) != groups.end();
            if (threes)
            {
                if (groups == MeterChange { 0, total, unit, {} }.beatGroups()) groups.clear();
                out = { 0, total, unit, groups };
            }
            break;
        }
        return true;
    }

    namespace
    {
        // A list of keys or tempos moved from the bars of one phrase to those of another, at the same times.
        template <typename T>
        std::vector<T> onBarsOf (const Phrase& to, const Phrase& from, const std::vector<T>& list)
        {
            std::vector<T> moved;
            for (auto c : list)
            {
                if (c.bar > 0) c.bar = std::max (1, to.barAt (from.barStart (c.bar) + 1.0e-6));
                if (! moved.empty() && moved.back().bar == c.bar) moved.back() = c;
                else moved.push_back (c);
            }
            return moved;
        }
        bool same (const std::vector<KeyChange>& a, const std::vector<KeyChange>& b)
        {
            return std::equal (a.begin(), a.end(), b.begin(), b.end(), [] (const KeyChange& x, const KeyChange& y)
                               { return x.bar == y.bar && x.fifths == y.fifths && x.minor == y.minor && x.automatic == y.automatic; });
        }
        bool same (const std::vector<Phrase::TempoChange>& a, const std::vector<Phrase::TempoChange>& b)
        {
            return std::equal (a.begin(), a.end(), b.begin(), b.end(), [] (const Phrase::TempoChange& x, const Phrase::TempoChange& y)
                               { return x.bar == y.bar && std::abs (x.bpm - y.bpm) < 1.0e-6; });
        }

        void copyBars (Phrase& to, const Phrase& from)
        {
            to.beatsPerBar = from.beatsPerBar;
            to.beatUnit = from.beatUnit;
            to.beatGroups = from.beatGroups;
            to.meters = from.meters;
            to.pickupBeats = from.pickupBeats;
            to.lengthBeats = from.lengthBeats;
            to.keys = from.keys;
            to.tempos = from.tempos;
        }

        // The phrase's own bars (no notes), with what was changed by hand while it had the rhythm's: its length, keys,
        // tempos, and notes written past its own end.
        Phrase ownBarsOf (const Phrase& phrase)
        {
            Phrase own;
            if (! phrase.rhythmBars.on()) { copyBars (own, phrase); return own; }
            own = phraseFromText (phrase.rhythmBars.own);
            if (! same (phrase.keys, onBarsOf (phrase, own, own.keys)))       own.keys = onBarsOf (own, phrase, phrase.keys);
            if (! same (phrase.tempos, onBarsOf (phrase, own, own.tempos)))   own.tempos = onBarsOf (own, phrase, phrase.tempos);
            double length = std::abs (phrase.lengthBeats - phrase.rhythmBars.length) > 1.0e-6 ? phrase.lengthBeats : own.lengthBeats;
            for (const auto& n : phrase.notes) length = std::max (length, n.start + 1.0 / 64.0);
            if (std::abs (length - own.lengthBeats) > 1.0e-6)
                own.lengthBeats = own.barStart (own.barAt (length - 1.0e-6) + 1);
            return own;
        }
    }

    bool polyBarsUnderPhrase (Phrase& phrase, const Polyrhythm& p, int source, double start, bool* possible)
    {
        return polyBarsUnderPhrase (phrase, { { std::max (0.0, start), 1.0e300, p } }, source, possible);
    }

    bool polyBarsUnderPhrase (Phrase& phrase, const std::vector<RhythmPart>& parts, int source, bool* possible)
    {
        constexpr int maxBars = kMaxPhraseBars;
        if (parts.empty()) return false;
        const Phrase own = ownBarsOf (phrase);
        const double start = parts.front().start;

        std::vector<MeterChange> bars;   // every bar's time signature
        double at = 0.0, pickup = 0.0;
        bool ok = true;
        if (own.pickupBeats > 0.0 && start > 1.0e-9)
        {
            at = pickup = std::min (own.pickupBeats, start);
            bars.push_back (own.meterAt (0));
        }
        while (ok && at < start - 1.0e-9 && (int) bars.size() < maxBars)
        {
            auto m = own.meterAt ((int) bars.size());
            if (at + m.barBeats() > start + 1.0e-9)   // the rhythm starts inside this bar: it ends there
            {
                m.groups.clear();
                ok = meterOfBeats (start - at, m.beatsPerBar, m.beatUnit);
            }
            bars.push_back (m);
            at += m.barBeats();
        }
        for (size_t r = 0; r < parts.size(); ++r)
        {
            const bool last = r + 1 == parts.size();
            const double end = last ? own.lengthBeats : parts[r].end;
            for (long long k = 0; ok && at < end - 1.0e-9 && (int) bars.size() < maxBars; ++k)
            {
                MeterChange m;
                ok = polyBarAsMeter (parts[r].rhythm, source, k, m);
                if (ok && ! last && at + m.barBeats() > end + 1.0e-9)   // the next rhythm starts inside this bar
                {
                    m.groups.clear();
                    ok = meterOfBeats (end - at, m.beatsPerBar, m.beatUnit);
                }
                bars.push_back (m);
                at += m.barBeats();
            }
        }
        if (possible != nullptr) *possible = ok;

        Phrase now;
        copyBars (now, own);
        if (ok && ! bars.empty())
        {
            now.beatsPerBar = bars[0].beatsPerBar;
            now.beatUnit = bars[0].beatUnit;
            now.beatGroups = bars[0].groups;
            now.pickupBeats = pickup;
            now.meters.clear();
            for (size_t b = 1; b < bars.size(); ++b)
                if (! bars[b].sameAs (bars[b - 1]))
                {
                    now.meters.push_back (bars[b]);
                    now.meters.back().bar = (int) b;
                }
            now.lengthBeats = now.barStart (now.barAt (own.lengthBeats - 1.0e-6) + 1);
            now.keys = onBarsOf (now, own, own.keys);
            now.tempos = onBarsOf (now, own, own.tempos);
        }
        const bool changed = now.beatsPerBar != phrase.beatsPerBar || now.beatUnit != phrase.beatUnit || now.beatGroups != phrase.beatGroups
            || std::abs (now.pickupBeats - phrase.pickupBeats) > 1.0e-9 || std::abs (now.lengthBeats - phrase.lengthBeats) > 1.0e-9
            || ! std::equal (now.meters.begin(), now.meters.end(), phrase.meters.begin(), phrase.meters.end(),
                             [] (const MeterChange& a, const MeterChange& b) { return a.bar == b.bar && a.sameAs (b); });
        copyBars (phrase, now);
        phrase.rhythmBars = { source, start, now.lengthBeats, phraseToText (own) };
        return changed;
    }

    void polyOwnBarsBack (Phrase& phrase)
    {
        if (! phrase.rhythmBars.on()) return;
        copyBars (phrase, ownBarsOf (phrase));
        phrase.rhythmBars = {};
    }
}
