#include "Theory/Tonnetz.h"

#include <algorithm>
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
