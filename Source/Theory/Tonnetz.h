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

    // 'P', 'L' or 'R' on a major or minor triad; also the three bigger named moves (each is three P/L/R steps, but
    // sounds like one gesture): 'N' (C <-> Fm: the "sad minor four", keeps 1 note), 'S' (slide: C <-> C#m, keeps the
    // 3rd, the other notes move a half step), 'H' (hexatonic pole: C <-> Abm, no note kept, every note moves a half step).
    Chord tonnetzMove (const Chord& triad, char move);

    // 'N', 'S' or 'H' when one of those moves goes from one chord's triad to the other's, else nothing.
    std::optional<char> tonnetzJump (const Chord& from, const Chord& to);
    // What the move is and how it sounds, for reasons and tooltips ("the slide (S) from C: keeps the 3rd, ...").
    std::string tonnetzJumpText (char jump, const std::string& from);

    // The two "highways" through a triad, starting with the triad itself, then P, then the other move, then P...
    // 'L': P and L in turn go round 6 chords (hexatonic cycle: C Cm Ab Abm E Em - all notes of one six-note scale).
    // 'R': P and R in turn go round 8 chords (octatonic cycle: C Cm Eb Ebm Gb Gbm A Am - the diminished scale).
    std::vector<Chord> tonnetzCycle (const Chord& triad, char other);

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

    // Any chord as grid points, one per note, as close together as its notes allow: Cmaj7 = the C and Em triangles (a
    // diamond), G7 = the G triangle and F next to B, Bdim = a line of minor thirds, C+ = a line of major thirds,
    // Csus4 = a line of fifths (F C G). Only points fifths fMin..fMax, thirds tMin..tMax; of the equally close
    // ones, the one nearest (nearF, nearT). Empty when a note is not on that part of the grid.
    struct TonnetzPoint
    {
        int fifths = 0, thirds = 0;
        bool operator== (const TonnetzPoint&) const = default;
    };
    std::vector<TonnetzPoint> tonnetzShape (const Chord& chord, int fMin, int fMax, int tMin, int tMax, double nearF, double nearT);
    bool tonnetzTouch (const TonnetzPoint& a, const TonnetzPoint& b);   // next to each other (one side of a triangle)
    std::vector<TonnetzCell> tonnetzFilled (const std::vector<TonnetzPoint>& points);   // the triangles with all 3 corners in it
}
