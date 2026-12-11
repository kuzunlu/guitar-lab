#pragma once

#include "Theory/Chord.h"

#include <optional>
#include <string>
#include <vector>

namespace gl
{
    // The Tonnetz ("tone network"): the 12 notes on a grid. One step right = up a fifth (C -> G), one step up = up a
    // major third (C -> E). Every major chord is a triangle pointing up (C E G), every minor chord one pointing down.
    // Two triangles that share a side share two notes. The three moves across a side:
    //   P (parallel: C <-> Cm), R (relative: C <-> Am), L (leading-tone: C <-> Em).
    // A progression draws a path over the grid: short steps sound smooth, long jumps sound like a surprise.

    PitchClass tonnetzNote (int fifths, int thirds);   // the note at a grid point; (0, 0) = C

    // The major or minor triad a chord is built on (C for C7, Cmaj9 and C/E; Am for Am7), or nothing (dim, aug, sus).
    std::optional<Chord> tonnetzTriad (const Chord& chord);

    Chord tonnetzMove (const Chord& triad, char move);   // 'P', 'L' or 'R' on a major or minor triad

    // The shortest way from one chord's triad to another's by P, L and R moves ("" = the same triad, "R", "PL"...),
    // at most maxSteps moves. Nothing when one of them is not built on a major or minor triad, or it takes more.
    std::optional<std::string> tonnetzMoves (const Chord& from, const Chord& to, int maxSteps = 3);
    std::string tonnetzMovesText (const std::string& moves);   // "PL" -> "P then L"

    // A triangle on the grid: the grid point of its lower-left corner, and whether it points up (a major chord).
    // Up at (f, t): corners (f, t) (f+1, t) (f, t+1) = root, 5th, 3rd. Down at (f, t): corners (f+1, t) (f, t+1)
    // (f+1, t+1) = 5th, root, 3rd of the minor chord on tonnetzNote (f, t+1).
    struct TonnetzCell
    {
        int fifths = 0, thirds = 0;
        bool major = true;
    };
    Chord tonnetzChordAt (const TonnetzCell& cell);

    // Every triangle of this triad inside the grid points fifths fMin..fMax, thirds tMin..tMax.
    std::vector<TonnetzCell> tonnetzCells (const Chord& triad, int fMin, int fMax, int tMin, int tMax);
}
