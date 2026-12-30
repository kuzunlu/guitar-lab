#pragma once

#include "Midi/Polyrhythm.h"
#include "UI/StillPicture.h"
#include "UI/Theme.h"

#include <functional>
#include <vector>

namespace gl
{
    // What the step editor shows and changes: the Polyrhythm tab's selected layer, or notes of Play & Write (Rhythm...).
    class RhythmTreeSource
    {
    public:
        virtual ~RhythmTreeSource() = default;
        virtual bool hasTree() const = 0;                               // false: nothing to show (emptyText)
        virtual std::vector<PolyNode> treeSteps() const = 0;
        // A changed tree (a group of one part is just that part). The source checks its limits and keeps it, with an
        // Undo step; false = not taken (nothing changed).
        virtual bool storeTree (std::vector<PolyNode> steps) = 0;
        virtual double treeBeats() const = 0;                           // how long the whole tree lasts (beats)
        virtual juce::Colour treeColour() const = 0;
        virtual juce::String emptyText() const { return {}; }
        virtual juce::String hintText() const = 0;                      // the line next to the path on top
        virtual juce::String wholeName() const = 0;                     // the first chip of the path: "Whole cycle"
        virtual juce::String stepName() const { return "Step"; }        // a top-level block: "Step 2"
        virtual bool topIsLoops() const { return false; }               // the top level = a layer's bars
        // The top blocks' lengths as shares of the whole (bars of different lengths); empty = all as long.
        virtual std::vector<double> topShares() const { return {}; }
        // Called just before storeTree when a top block goes away, or one more comes right after `index`.
        virtual void topBlockChanging (int index, bool added) { juce::ignoreUnused (index, added); }
        virtual bool usesChance() const { return true; }                // right click a hit: how often it plays
        virtual bool splitKeepsRests() const { return false; }          // a split rest: rests (else hits)
        virtual int  maxParts() const { return kMaxPolyGroup; }         // parts in one group at most
        // Calls f (hit, flash) for every hit that just sounded (flash 1 = now, 0 = gone).
        virtual void forEachFlash (const std::function<void (int, float)>&) const {}
        // Another number whenever the tree changed: the view keeps its blocks and its picture until then. -1 = not known.
        virtual int treeVersion() const { return -1; }
        virtual double playPhase() const { return -1.0; }               // the playhead: 0..1 of the whole, -1 = none
        virtual bool ringsOn (int) const { return false; }              // a rest where a note before still sounds
        virtual juce::String hitName (int hit) const { return juce::String (hit + 1); }
        virtual juce::String hitTooltip (int hit, bool rest, double beats, int chance) const = 0;
        virtual juce::String groupTooltip() const { return {}; }   // more lines for the help text of a group
        virtual juce::String tooltipText() const = 0;                   // over no block
        virtual void treeClicked() {}                                   // a click in it (keyboard focus for Undo)
        // A drag over the blocks selects a stretch of them (then a plain click acts when the button goes up).
        virtual bool canSelect() const { return false; }
        virtual void selectionMade() {}
        virtual void hoverChanged() {}                                  // the mouse went to another block or left, or the selection changed
        virtual void accentClicked (const std::vector<int>& path) { juce::ignoreUnused (path); }   // Ctrl + right click on a block
        // B held down: a click starts a bar at this step, a right click joins its bar with the one before.
        virtual bool barKeyDown() const { return false; }
        virtual void barClicked (const std::vector<int>& path, bool join) { juce::ignoreUnused (path, join); }
        // "Add in time" is on: Shift + click adds a beat after this block / takes it away with its time. false = not on.
        virtual bool addInTime (const std::vector<int>&)    { return false; }
        virtual bool removeInTime (const std::vector<int>&) { return false; }
        virtual bool keepsParts (const std::vector<int>&)   { return false; }   // Alt + click must not divide this block (it said why)
        virtual float headerRight() const { return 0.0f; }   // px kept free at the right of the top line
        virtual bool accentOn (int hit) const { juce::ignoreUnused (hit); return false; }   // this hit is louder: a white line on top, and a > when there is room
        virtual bool showsPastePlace() const { return false; }          // something is copied: a line shows where a paste would go
        virtual void treeResized() {}                                   // zoomed: its height may change
    };

    // The step editor: the steps as blocks over time, groups above their parts (one row per level), using the whole
    // width. Ctrl + click a group to zoom into it (it fills the width; the path on top zooms out again), so groups inside
    // groups never get small. Shift / Alt + left / right click: more / fewer beats or parts (its neighbours fill its
    // time). Click a hit: silent / sound.
    class RhythmTreeView : public juce::Component, public juce::TooltipClient
    {
    public:
        explicit RhythmTreeView (RhythmTreeSource& s) : source (s) {}
        int  heightFor() const;
        void layerChanged() { zoom.clear(); clearSelection(); repaint(); }   // another tree: back to its whole length
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hoverBlock = -1; mouseAt = { -1.0f, -1.0f }; repaint(); source.hoverChanged(); }
        juce::String getTooltip() override { return tooltipAt (getMouseXYRelative().toFloat()); }
        juce::String tooltipAt (juce::Point<float> at) const;

        // A block is found by its path: the step, then the part in each group below it.
        using Path = std::vector<int>;
        void split (const Path& path);     // a hit becomes 2 parts; a group gets one more part
        void remove (const Path& path);    // the block goes; its group's other parts share its time
        void addBeside (const Path& path); // one more beat right after it in its group (a step: one more step)
        void fewerParts (const Path& path); // a group loses its last part
        void zoomTo (const Path& path);    // a group fills the width (empty = the whole)
        const Path& zoomed() const { return zoom; }
        // The block under the mouse, for Ctrl + C: where it starts and ends (shares of the whole). False = the mouse is on none.
        bool blockSpan (double& from, double& to) const;
        // The selection (shares of the whole): from the start of one hit or rest to the end of another.
        bool   hasSelection() const { return selTo > selFrom; }
        double selectionFrom() const { return selFrom; }
        double selectionTo() const { return selTo; }
        void   select (double from, double to) { selFrom = from; selTo = to; selPasted = false; repaint(); source.hoverChanged(); }
        void   clearSelection() { if (hasSelection()) select (0.0, 0.0); }
        // Where a paste goes in: before or after the hit or rest under the mouse (the nearer end); inside the selection, or
        // when the mouse did not move since the last paste: after the selection. False = not here.
        bool   pasteSpot (double& share) const;
        // The block it goes next to (shares): the selection, else the block under the mouse, or its smallest part there.
        std::pair<double, double> pasteBeside (double share) const;
        void   selectPasted (double from, double to) { select (from, to); pastedAt = mouseAt; selPasted = true; }
        // Does Ctrl + C take the selection? One left by a paste only with the mouse on it (else what the mouse is on).
        bool   copiesSelection() const;

    private:
        struct Block
        {
            juce::Rectangle<float> area;
            Path path;
            bool group = false, rest = false;
            int parts = 0, hit = -1, level = 0;   // hit: its number (a hit or rest, not a group)
            bool isLoop = false;      // a bar of a layer with several bars (the top level then)
            int leaves = 0;           // a group: the hits under it
            float thinnest = 0.0f;    // a group: the width of the thinnest hit under it (px)
            double beats = 0.0;       // how long it lasts
            int chance = 100;         // a hit: how often it plays
        };
        std::vector<Block> layoutBlocks() const;               // the zoomed node's parts and everything below them
        std::vector<std::pair<juce::Rectangle<float>, Path>> crumbs() const;   // the path on top, each part clickable
        juce::String crumbName (const Path& path) const;
        int  blockAt (juce::Point<float> p) const;
        bool validZoom();                                     // the zoomed group still there? (else back out)
        bool edit (const std::function<bool (std::vector<PolyNode>&)>& change);   // false = nothing changed
        void toggleGroupRests (const Path& path);   // all its hits silent, or (all silent already) all sound again
        static constexpr float kTop = 30.0f, kLevel = 38.0f, kBlock = 32.0f;
        RhythmTreeSource& source;
        Path zoom;
        int hoverBlock = -1;
        juce::Point<float> mouseAt { -1.0f, -1.0f };   // outside = on no block
        juce::Point<float> pastedAt { -1.0f, -1.0f };  // where the mouse was at the last paste
        double selFrom = 0.0, selTo = 0.0;
        bool selPasted = false;                        // the selection is what a paste put in
        bool pressed = false, selecting = false;       // a plain press on the blocks; it became a drag
        float pressX = 0.0f;
        Path pressedPath;                              // the block pressed on (empty = none)
        void plainClick (const Path& path);            // silent / sound
        std::pair<double, double> zoomSpan() const;    // where the zoomed part starts and how long it is (shares)
        double shareAt (float x) const;
        std::pair<double, double> cellAt (double share) const;   // the hit or rest there: its start and end
        // The blocks and the picture of them, kept while shownKey stays the same.
        void paintStill (juce::Graphics&, int hovered);
        void paintBlock (juce::Graphics&, int index, bool hovered, float flash);
        void paintAccent (juce::Graphics& g, int block);   // the mark of a block that starts with an accent
        std::vector<double> stillKey (int hovered) const;
        std::vector<double> shownKey;
        std::vector<Block> blocks;
        std::vector<int> blockOfHit;            // hit - its first hit -> index in blocks
        int firstHit = 0, levels = 1;
        double zoomAt = 0.0, zoomShare = 1.0;   // where the zoomed part is in the whole
        std::pair<juce::String, juce::Rectangle<float>> floating;   // the hovered block's full label, when it did not fit
        StillPicture still;
    };
}
