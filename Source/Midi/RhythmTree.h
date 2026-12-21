#pragma once

#include "Midi/Phrase.h"
#include "Midi/Polyrhythm.h"

#include <string>
#include <vector>

// The rhythm tree (steps that split evenly into parts, groups inside groups) written into a phrase. Shared by the
// Polyrhythm tab (writing into Play & Write) and Play & Write's own step editor (Rhythm...), so both write the same
// tuplets, also tuplets inside tuplets.
namespace gl
{
    // One hit or rest of a tree, placed in a phrase.
    struct RhythmLeaf
    {
        double at = 0.0, length = 0.0;        // beats from the phrase start
        bool   rest = false;
        int    chance = 100;
        int    tag = -1;                      // PolyNode::tag
        std::vector<TupletGroup> chain;       // its tuplet groups, outer to inner
    };

    // The leaves of `steps` (each `stepBeats` long, from `from`). A group whose parts are not plain notes of its own
    // written value (3 in a beat; 5 in a note of a triplet) is a tuplet group; plain splits (2 or 4 in a beat, 2 in a
    // note of a triplet) are none. The steps themselves are plain. beatUnit: the time signature's (4 in 4/4, 8 in 7/8).
    std::vector<RhythmLeaf> rhythmLeaves (const std::vector<PolyNode>& steps, double from, double stepBeats, int beatUnit);

    // Play & Write's step editor: some notes' rhythm as a tree.
    struct RhythmSelection
    {
        std::vector<int> notes;                    // the notes it was made from (indices into the phrase)
        double from = 0.0, stepBeats = 1.0;        // where the steps start, and how long each is
        int    beatUnit = 4;
        std::vector<PolyNode> steps;               // every leaf has a tag: an index into the two lists below
        std::vector<double> tagStart;              // where each tag's block started (beats)
        std::vector<std::vector<int>> tagNotes;    // the notes that start in it (empty: none, a rest)
        double end() const { return from + stepBeats * (double) steps.size(); }
    };

    // The rhythm of these notes as steps: beats of the time signature (or groups of beats when a tuplet spans several),
    // split where notes start or end, their tuplet groups as groups. step > 0: steps this long (beats) instead; it must
    // hold whole such tuplets. False (and why, in plain words) when there are no notes, too many steps, or tuplets of
    // different lengths that one row of even steps cannot hold.
    bool rhythmOfNotes (const Phrase& p, const std::vector<int>& notes, RhythmSelection& out, std::string* error = nullptr,
                        double step = 0.0);

    // The selection's notes written again on `steps` (a changed copy of sel.steps, maybe with more or fewer steps; p must
    // be as when the selection was made, the caller moves the notes after it). Each hit gets the notes of its tag (a split
    // block: a copy in each part; a hit with no notes of its own: the notes of the hit before), at its time and in its
    // tuplet groups; a rest gets none. A note lasts until the first later block that started at or after its old end (or
    // to the end). inOrder: the notes (a chord at a time) go onto the hits one after another instead, each as long as its
    // hit; hits after the last note stay empty, notes after the last hit are left out (`leftOut` counts them). Then a note
    // ends where the next note on its string starts. Returns the new notes' indices (p is sorted).
    std::vector<int> writeRhythm (Phrase& p, const RhythmSelection& sel, const std::vector<PolyNode>& steps, bool inOrder = false,
                                  int* leftOut = nullptr);
}
