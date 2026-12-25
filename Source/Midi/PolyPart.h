#pragma once

#include "Midi/Polyrhythm.h"

#include <string>
#include <vector>

// A piece of a polyrhythm: a stretch of time on some layers (the box dragged over the lanes), to copy and paste.
namespace gl
{
    // One hit or rest of a piece; `at` counts from the start of the piece (beats).
    struct PolyPartHit
    {
        double at = 0.0, length = 0.0;
        bool   rest = false;
        int    chance = 100;
    };

    struct PolyPart
    {
        double beats = 0.0;                             // how long it is
        std::vector<std::vector<PolyPartHit>> rows;     // one list per layer, top to bottom
    };

    // What a layer plays in [from, to) (beats since Play), in time order, rests too. A hit that started before `from` is a
    // rest here; one that goes on after `to` ends there.
    std::vector<PolyPartHit> polyPartOf (const Polyrhythm& p, int layer, double from, double to);

    // Puts the first `beats` beats of such a list into a layer at `at` (beats since Play), in place of what is there. The
    // rest of the layer keeps its times. Its steps stay as they are; steps the piece does not fit into are split anew (their
    // hits may get shorter, never move). False (nothing changes): no split of up to kMaxPolyGroup parts holds the hits.
    bool polyPutPart (Polyrhythm& p, int layer, double at, double beats, const std::vector<PolyPartHit>& hits);

    // Every hit of a layer that starts in [from, to) silent. False = there was none.
    bool polySilencePart (Polyrhythm& p, int layer, double from, double to);

    // As text (the clipboard), and back; false when the text is no such piece.
    std::string polyPartToText (const PolyPart& part);
    bool polyPartFromText (const std::string& text, PolyPart& part);
}
