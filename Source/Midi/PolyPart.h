#pragma once

#include "Midi/Polyrhythm.h"

#include <string>
#include <vector>

// A piece of a polyrhythm: a stretch of time on some layers (the box dragged over the lanes), to copy and paste.
namespace gl
{
    // One block of a piece, exactly as it was: a hit, a rest, or a group with everything in it.
    struct PolyPartItem
    {
        PolyNode node;
        double   beats = 0.0;
        bool     bar = false;    // a whole bar of its layer (not one made by adding or pasting: those have a plain start)
        bool     loud = false;   // a bar whose start is loud because of "Accent bar starts"
    };

    struct PolyPart
    {
        double beats = 0.0;                              // how long it is
        std::vector<std::vector<PolyPartItem>> rows;     // one list of blocks per layer, top to bottom
    };

    // What a layer plays in [from, to) (beats since Play): the biggest blocks that fit in there, rests too. A hit that
    // started before `from` is a rest here; one that goes on after `to` ends there.
    std::vector<PolyPartItem> polyPartOf (const Polyrhythm& p, int layer, double from, double to);

    // Steps as one row that lasts `beats` (a pattern pasted as text).
    PolyPart polyPartOfSteps (const std::vector<PolyNode>& steps, double beats);

    // Where a row of a piece goes in: `at` beats from the layer's start (0 = before everything, its length = after it).
    struct PolyPlace { int layer = 0; double at = 0.0; };

    // Puts a piece in: row i goes into places[i]. Nothing is overwritten: what comes after it in that layer plays later, and
    // the layer gets longer by the piece. When every layer that follows the cycle gets a row, the cycle gets longer; else
    // those layers get their own length. Steps that do not fit the layer's own come in as bars (no accent on their start).
    // False (nothing changes): no room.
    bool polyInsertPart (Polyrhythm& p, const std::vector<PolyPlace>& places, const PolyPart& part);

    // Takes `beats` beats out of these layers, from each one's place on, with their time: the opposite of polyInsertPart (the
    // cycle gets shorter in the same case). False (nothing changes): nothing would be left of a layer.
    bool polyRemovePart (Polyrhythm& p, const std::vector<PolyPlace>& places, double beats);

    // Every hit of a layer that starts in [from, to) silent. False = there was none.
    bool polySilencePart (Polyrhythm& p, int layer, double from, double to);

    // As text (the clipboard), and back; false when the text is no such piece.
    std::string polyPartToText (const PolyPart& part);
    bool polyPartFromText (const std::string& text, PolyPart& part);
}
