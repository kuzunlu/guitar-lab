#pragma once

#include <string>

// Music symbols drawn as filled PDF paths, so the sheet music PDF needs no music font.
// Sizes are in staff spaces (sp = the distance between two staff lines, in points); y goes up.
// Every function appends PDF path operators to `out` (it fills with the current colour).
namespace gl::glyphs
{
    constexpr double kHeadWidth   = 1.22;   // black and half note heads
    constexpr double kWholeWidth  = 1.70;
    constexpr double kStemWidth   = 0.12;
    constexpr double kSharpWidth  = 1.00;
    constexpr double kFlatWidth   = 0.92;
    constexpr double kNaturalWidth = 0.70;
    constexpr double kClefWidth   = 2.70;

    // Note heads: x = left edge, y = centre (the note's line or space). Whole and half heads are open.
    void blackHead   (std::string& out, double x, double y, double sp);
    void halfHead    (std::string& out, double x, double y, double sp);
    void wholeHead   (std::string& out, double x, double y, double sp);
    void crossHead   (std::string& out, double x, double y, double sp);   // dead notes
    void diamondHead (std::string& out, double x, double y, double sp, bool filled);   // harmonics

    // Accidentals: x = left edge, y = the note's line or space. accidental: -1 flat, 0 natural, 1 sharp.
    void accidental (std::string& out, int accidental, double x, double y, double sp);
    double accidentalWidth (int accidental);

    // Rests: x = left edge, y = the staff's middle line (whole: hangs from the line above; half: sits on it).
    void rest (std::string& out, int value, double x, double y, double sp);
    double restWidth (int value);

    // 8th, 16th, 32nd and 64th flags (count 1..4) at a stem end: x = the stem's left edge, y = the stem's end.
    void flags (std::string& out, int count, bool up, double x, double y, double sp);

    // Treble clef: x = left edge, y = the G line (second line from the bottom).
    void trebleClef (std::string& out, double x, double y, double sp);

    // A tie or slur from (x1, y1) to (x2, y2): bulge = the middle's height above the straight line (negative = below).
    void curve (std::string& out, double x1, double y1, double x2, double y2, double bulge, double thickness);

    // An arrow head at (x, y) pointing along (dx, dy).
    void arrowHead (std::string& out, double x, double y, double dx, double dy, double size);

    void dot (std::string& out, double x, double y, double radius);
}
