#include "Theory/Tonnetz.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>

namespace gl
{
    PitchClass tonnetzNote (int fifths, int thirds)
    {
        return wrap12 (7 * fifths + 4 * thirds);
    }

    std::optional<Chord> tonnetzTriad (const Chord& chord)
    {
        auto notes = chord.withoutBass().intervals();
        for (auto& i : notes) i = wrap12 (i);
        auto has = [&] (int i) { return std::find (notes.begin(), notes.end(), i) != notes.end(); };
        if (! has (7))
            return std::nullopt;
        if (has (4) && ! has (3)) return Chord { chord.root, ChordQuality::Major };
        if (has (3) && ! has (4)) return Chord { chord.root, ChordQuality::Minor };
        return std::nullopt;
    }

    Chord tonnetzMove (const Chord& triad, char move)
    {
        const bool major = triad.quality == ChordQuality::Major;
        const PitchClass r = triad.root;
        switch (move)
        {
            case 'P': return { r, major ? ChordQuality::Minor : ChordQuality::Major };
            case 'R': return major ? Chord { wrap12 (r + 9), ChordQuality::Minor } : Chord { wrap12 (r + 3), ChordQuality::Major };
            case 'L': return major ? Chord { wrap12 (r + 4), ChordQuality::Minor } : Chord { wrap12 (r + 8), ChordQuality::Major };
            case 'N': return major ? Chord { wrap12 (r + 5), ChordQuality::Minor } : Chord { wrap12 (r + 7), ChordQuality::Major };
            case 'S': return major ? Chord { wrap12 (r + 1), ChordQuality::Minor } : Chord { wrap12 (r + 11), ChordQuality::Major };
            case 'H': return major ? Chord { wrap12 (r + 8), ChordQuality::Minor } : Chord { wrap12 (r + 4), ChordQuality::Major };
            default:  return triad;
        }
    }

    std::optional<std::string> tonnetzMoves (const Chord& from, const Chord& to, int maxSteps)
    {
        const auto a = tonnetzTriad (from), b = tonnetzTriad (to);
        if (! a || ! b)
            return std::nullopt;

        // Breadth-first over the 24 triads: the first way found is a shortest one (P before L before R).
        auto id = [] (const Chord& c) { return c.root * 2 + (c.quality == ChordQuality::Minor ? 1 : 0); };
        std::map<int, std::string> seen { { id (*a), "" } };
        std::deque<Chord> queue { *a };
        while (! queue.empty())
        {
            const Chord c = queue.front();
            queue.pop_front();
            const std::string& way = seen[id (c)];
            if (id (c) == id (*b))
                return way;
            if ((int) way.size() >= maxSteps)
                continue;
            for (char m : { 'P', 'L', 'R' })
            {
                const Chord n = tonnetzMove (c, m);
                if (seen.count (id (n)) == 0)
                {
                    seen[id (n)] = way + m;
                    queue.push_back (n);
                }
            }
        }
        return std::nullopt;
    }

    std::optional<char> tonnetzJump (const Chord& from, const Chord& to)
    {
        const auto a = tonnetzTriad (from), b = tonnetzTriad (to);
        if (! a || ! b)
            return std::nullopt;
        for (char m : { 'N', 'S', 'H' })
            if (tonnetzMove (*a, m) == *b)
                return m;
        return std::nullopt;
    }

    std::string tonnetzJumpText (char jump, const std::string& from)
    {
        switch (jump)
        {
            case 'N': return "the N move from " + from + ": major <-> the minor chord a fifth below - soft and sad";
            case 'S': return "the slide (S) from " + from + ": keeps the 3rd, the other notes slide a half step - eerie";
            case 'H': return "the hexatonic pole (H) from " + from + ": every note moves a half step - dark, mysterious";
            default:  return {};
        }
    }

    std::vector<Chord> tonnetzCycle (const Chord& triad, char other)
    {
        std::vector<Chord> cycle { triad };
        for (int i = 1; i < (other == 'L' ? 6 : 8); ++i)
            cycle.push_back (tonnetzMove (cycle.back(), i % 2 == 1 ? 'P' : other));
        return cycle;
    }

    std::string tonnetzMovesText (const std::string& moves)
    {
        std::string s;
        for (char m : moves)
            s += (s.empty() ? "" : " then ") + std::string (1, m);
        return s;
    }

    Chord tonnetzChordAt (const TonnetzCell& cell)
    {
        return cell.major ? Chord { tonnetzNote (cell.fifths, cell.thirds), ChordQuality::Major }
                          : Chord { tonnetzNote (cell.fifths, cell.thirds + 1), ChordQuality::Minor };
    }

    namespace
    {
        // Grid points as on the screen: a step right = 1, a step up = half right and 0.866 up (equal-sided triangles).
        double gridDistance (double f1, double t1, double f2, double t2)
        {
            const double x = (f1 - f2) + (t1 - t2) * 0.5, y = (t1 - t2) * 0.866;
            return std::sqrt (x * x + y * y);
        }
    }

    std::vector<TonnetzPoint> tonnetzShape (const Chord& chord, int fMin, int fMax, int tMin, int tMax, double nearF, double nearT)
    {
        std::vector<PitchClass> notes { wrap12 (chord.root) };
        for (auto pc : chord.pitchClasses())
            if (std::find (notes.begin(), notes.end(), wrap12 (pc)) == notes.end())
                notes.push_back (wrap12 (pc));
        auto pointsOf = [&] (PitchClass pc)
        {
            std::vector<TonnetzPoint> out;
            for (int f = fMin; f <= fMax; ++f)
                for (int t = tMin; t <= tMax; ++t)
                    if (tonnetzNote (f, t) == pc) out.push_back ({ f, t });
            return out;
        };

        std::vector<std::vector<TonnetzPoint>> options;
        for (auto pc : notes)
        {
            options.push_back (pointsOf (pc));
            if (options.back().empty()) return {};
        }

        // From every point of every note: the note (and point) closest to the notes so far comes next. The shape with
        // the shortest distances between its points wins, then the one nearest (nearF, nearT).
        std::vector<TonnetzPoint> best;
        double bestSpread = 0.0, bestNear = 0.0;
        std::vector<std::pair<size_t, TonnetzPoint>> starts;
        for (size_t i = 0; i < notes.size(); ++i)
            for (const auto& p : options[i]) starts.push_back ({ i, p });
        for (const auto& [first, start] : starts)
        {
            std::vector<TonnetzPoint> shape { start };
            std::vector<bool> placed (notes.size(), false);
            placed[first] = true;
            auto sumTo = [&] (const TonnetzPoint& p)
            {
                double d = 0.0;
                for (const auto& s : shape) d += gridDistance (p.fifths, p.thirds, s.fifths, s.thirds);
                return d;
            };
            for (size_t step = 1; step < notes.size(); ++step)
            {
                size_t bestNote = 0;
                TonnetzPoint bestPoint;
                double bestSum = -1.0;
                for (size_t i = 0; i < notes.size(); ++i)
                    if (! placed[i])
                        for (const auto& p : options[i])
                            if (const double d = sumTo (p); bestSum < 0.0 || d < bestSum)
                            {
                                bestSum = d;
                                bestNote = i;
                                bestPoint = p;
                            }
                placed[bestNote] = true;
                shape.push_back (bestPoint);
            }
            double spread = 0.0, f = 0.0, t = 0.0;
            for (size_t i = 0; i < shape.size(); ++i)
            {
                f += shape[i].fifths;
                t += shape[i].thirds;
                for (size_t j = i + 1; j < shape.size(); ++j)
                    spread += gridDistance (shape[i].fifths, shape[i].thirds, shape[j].fifths, shape[j].thirds);
            }
            const double near = gridDistance (f / (double) shape.size(), t / (double) shape.size(), nearF, nearT);
            if (best.empty() || spread < bestSpread - 1.0e-6 || (spread < bestSpread + 1.0e-6 && near < bestNear))
            {
                best = shape;
                bestSpread = spread;
                bestNear = near;
            }
        }
        return best;
    }

    bool tonnetzTouch (const TonnetzPoint& a, const TonnetzPoint& b)
    {
        const int df = b.fifths - a.fifths, dt = b.thirds - a.thirds;
        return (std::abs (df) == 1 && dt == 0) || (df == 0 && std::abs (dt) == 1) || (df == -dt && std::abs (df) == 1);
    }

    std::vector<TonnetzCell> tonnetzFilled (const std::vector<TonnetzPoint>& points)
    {
        auto has = [&] (int f, int t) { return std::find (points.begin(), points.end(), TonnetzPoint { f, t }) != points.end(); };
        std::vector<TonnetzCell> cells;
        for (const auto& p : points)
        {
            const int f = p.fifths, t = p.thirds;
            if (has (f + 1, t) && has (f, t + 1)) cells.push_back ({ f, t, true });              // up: (f,t) (f+1,t) (f,t+1)
            if (has (f + 1, t - 1) && has (f + 1, t) && has (f, t)) cells.push_back ({ f, t - 1, false });   // down at (f, t-1)
        }
        return cells;
    }

    std::vector<TonnetzCell> tonnetzCells (const Chord& triad, int fMin, int fMax, int tMin, int tMax)
    {
        std::vector<TonnetzCell> cells;
        for (int f = fMin; f < fMax; ++f)
            for (int t = tMin; t < tMax; ++t)
                for (bool major : { true, false })
                {
                    const TonnetzCell cell { f, t, major };
                    if (tonnetzChordAt (cell) == triad)
                        cells.push_back (cell);
                }
        return cells;
    }
}
