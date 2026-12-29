#include "UI/RhythmTreeView.h"

#include <tuple>
#include <utility>
#include <algorithm>
#include <cmath>

namespace gl
{
    namespace
    {
        // The node a path leads to (the step, then the part in each group); nullptr when it is not there.
        PolyNode* nodeAt (std::vector<PolyNode>& steps, const RhythmTreeView::Path& path)
        {
            auto* list = &steps;
            PolyNode* node = nullptr;
            for (int index : path)
            {
                if (index < 0 || index >= (int) list->size()) return nullptr;
                node = &(*list)[(size_t) index];
                list = &node->parts;
            }
            return node;
        }

        // The list a path's node is in (the steps, or its group's parts).
        std::vector<PolyNode>* listOf (std::vector<PolyNode>& steps, const RhythmTreeView::Path& path)
        {
            if (path.size() <= 1) return &steps;
            auto* parent = nodeAt (steps, RhythmTreeView::Path (path.begin(), path.end() - 1));
            return parent != nullptr ? &parent->parts : nullptr;
        }

        int depthBelow (const std::vector<PolyNode>& nodes)
        {
            int d = 0;
            for (const auto& n : nodes) if (! n.parts.empty()) d = std::max (d, 1 + depthBelow (n.parts));
            return d;
        }

        int countLeaves (const std::vector<PolyNode>& nodes)
        {
            int n = 0;
            for (const auto& node : nodes) n += node.parts.empty() ? 1 : countLeaves (node.parts);
            return n;
        }

        bool allRests (const std::vector<PolyNode>& nodes)
        {
            for (const auto& n : nodes)
                if (n.parts.empty() ? ! n.rest : ! allRests (n.parts)) return false;
            return true;
        }

        // The thinnest hit's share of these nodes' time (one node = 1).
        float minLeafShare (const std::vector<PolyNode>& nodes)
        {
            float share = 1.0f;
            for (const auto& n : nodes)
                share = std::min (share, n.parts.empty() ? 1.0f : minLeafShare (n.parts));
            return share / (float) std::max<size_t> (1, nodes.size());
        }

        // A group of one part is just that part.
        void tidy (std::vector<PolyNode>& nodes)
        {
            for (auto& n : nodes)
            {
                tidy (n.parts);
                if (n.parts.size() == 1) { auto only = n.parts.front(); n = only; }
            }
        }

        // Where a block of the top level (all: how many there are) starts and how long it is, as shares of the whole.
        std::pair<double, double> topSpan (const std::vector<double>& shares, size_t index, size_t all)
        {
            if (shares.size() != all) return { (double) index / (double) std::max<size_t> (1, all), 1.0 / (double) std::max<size_t> (1, all) };
            double at = 0.0;
            for (size_t k = 0; k < index; ++k) at += shares[k];
            return { at, shares[index] };
        }

        // The last hit (or rest) of a node: a new part beside it is made like it (Play & Write: the same notes).
        const PolyNode& lastLeaf (const PolyNode& n) { return n.parts.empty() ? n : lastLeaf (n.parts.back()); }
    }

    bool RhythmTreeView::validZoom()
    {
        if (! source.hasTree()) { zoom.clear(); return true; }
        auto steps = source.treeSteps();
        while (! zoom.empty())
        {
            const auto* node = nodeAt (steps, zoom);
            if (node != nullptr && ! node->parts.empty()) return true;
            zoom.pop_back();   // that group is gone: zoom out
        }
        return true;
    }

    std::vector<RhythmTreeView::Block> RhythmTreeView::layoutBlocks() const
    {
        std::vector<Block> out;
        if (! source.hasTree()) return out;
        auto steps = source.treeSteps();
        // The tree may have changed under the zoom (a preset, Undo, the pattern box): a group that is gone = the whole
        // until the next paint zooms out (validZoom).
        const auto* zoomed = zoom.empty() ? nullptr : nodeAt (steps, zoom);
        const Path shown = zoomed != nullptr && ! zoomed->parts.empty() ? zoom : Path();
        const auto* root = shown.empty() ? nullptr : zoomed;
        const auto& children = root != nullptr ? root->parts : steps;

        // The hit number of every hit, and how long the zoomed part lasts.
        int firstHit = 0;
        double beats = source.treeBeats();
        const auto shares = source.topShares();
        {
            auto* list = &steps;
            for (int index : shown)
            {
                for (int k = 0; k < index; ++k)
                    firstHit += (*list)[(size_t) k].parts.empty() ? 1 : countLeaves ((*list)[(size_t) k].parts);
                beats *= list == &steps ? topSpan (shares, (size_t) index, list->size()).second : 1.0 / (double) std::max<size_t> (1, list->size());
                list = &(*list)[(size_t) index].parts;
            }
        }
        const float left = 0.0f, width = (float) getWidth();
        const bool loops = source.topIsLoops();
        int hit = firstHit;
        std::function<void (const std::vector<PolyNode>&, float, float, double, int, const Path&)> place =
            [&] (const std::vector<PolyNode>& nodes, float x, float w, double length, int level, const Path& at)
        {
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                const auto [from, share] = topSpan (at.empty() ? shares : std::vector<double>(), i, nodes.size());
                const float part = w * (float) share;
                const double partBeats = length * share;
                Block b;
                b.path = at;
                b.path.push_back ((int) i);
                b.level = level;
                b.group = ! nodes[i].parts.empty();
                b.rest = b.group ? allRests (nodes[i].parts) : nodes[i].rest;   // a group: silent when all its hits are
                b.isLoop = loops && b.path.size() == 1;                           // the top level = the bars
                b.parts = (int) nodes[i].parts.size();
                b.area = { x + w * (float) from, kTop + kLevel * (float) level, part, kBlock };
                b.beats = partBeats;
                b.chance = nodes[i].chance;
                if (! b.group) b.hit = hit++;
                else
                {
                    b.leaves = countLeaves (nodes[i].parts);
                    b.thinnest = part * minLeafShare (nodes[i].parts);
                }
                out.push_back (b);
                if (b.group) place (nodes[i].parts, b.area.getX(), part, partBeats, level + 1, b.path);
            }
        };
        place (children, left, width, beats, 0, shown);
        return out;
    }

    int RhythmTreeView::heightFor() const
    {
        int levels = 1;
        if (getWidth() > 0)
            for (const auto& b : layoutBlocks()) levels = std::max (levels, b.level + 1);
        else if (source.hasTree())
        {
            auto steps = source.treeSteps();
            const auto* root = zoom.empty() ? nullptr : nodeAt (steps, zoom);
            levels = 1 + depthBelow (root != nullptr ? root->parts : steps);
        }
        return (int) (kTop + kLevel * (float) levels + 4.0f);
    }

    juce::String RhythmTreeView::crumbName (const Path& path) const
    {
        return path.empty() ? source.wholeName() : (path.size() == 1 ? source.stepName() + " " : juce::String ("Part ")) + juce::String (path.back() + 1);
    }

    std::vector<std::pair<juce::Rectangle<float>, RhythmTreeView::Path>> RhythmTreeView::crumbs() const
    {
        // "Whole cycle > Step 2 > Part 3": each part zooms there.
        std::vector<std::pair<juce::Rectangle<float>, Path>> out;
        const juce::Font font (juce::FontOptions (13.0f, juce::Font::bold));
        float x = 0.0f;
        auto add = [&] (const Path& path)
        {
            const float w = juce::GlyphArrangement::getStringWidth (font, crumbName (path)) + 12.0f;
            out.push_back ({ { x, 2.0f, w, 22.0f }, path });
            x += w + 14.0f;   // room for the ">" between
        };
        add ({});
        for (size_t d = 0; d < zoom.size(); ++d)
            add (Path (zoom.begin(), zoom.begin() + (long) d + 1));
        return out;
    }

    std::pair<double, double> RhythmTreeView::zoomSpan() const
    {
        double at = 0.0, length = 1.0;
        auto steps = source.treeSteps();
        auto* list = &steps;
        for (int index : zoom)
        {
            if (index >= (int) list->size()) break;
            const auto [from, share] = topSpan (list == &steps ? source.topShares() : std::vector<double>(), (size_t) index, list->size());
            at += length * from;
            length *= share;
            list = &(*list)[(size_t) index].parts;
        }
        return { at, length };
    }

    double RhythmTreeView::shareAt (float x) const
    {
        const auto [at, length] = zoomSpan();
        return at + length * (double) juce::jlimit (0.0f, (float) getWidth() - 0.5f, x) / (double) std::max (1, getWidth());
    }

    std::pair<double, double> RhythmTreeView::cellAt (double share) const
    {
        const auto steps = source.treeSteps();
        const auto shares = source.topShares();
        const auto* list = &steps;
        double at = 0.0, length = 1.0;
        while (! list->empty())
        {
            size_t k = 0;
            auto spanOf = [&] (size_t i) { return topSpan (list == &steps ? shares : std::vector<double>(), i, list->size()); };
            while (k + 1 < list->size() && at + length * spanOf (k + 1).first <= share + 1.0e-12) ++k;
            const auto [from, part] = spanOf (k);
            at += length * from;
            length *= part;
            list = &(*list)[k].parts;
        }
        return { at, at + length };
    }

    bool RhythmTreeView::copiesSelection() const
    {
        if (! hasSelection() || ! selPasted) return hasSelection();
        const double at = shareAt (mouseAt.x);
        return mouseAt.x >= 0.0f && mouseAt.y >= kTop - 4.0f && at >= selFrom && at < selTo;
    }

    bool RhythmTreeView::pasteSpot (double& share) const
    {
        if (! source.hasTree() || mouseAt.x < 0.0f || mouseAt.y < kTop - 4.0f) return false;
        const double at = shareAt (mouseAt.x);
        if (hasSelection() && ((at >= selFrom && at < selTo) || mouseAt == pastedAt)) { share = selTo; return true; }
        const auto [from, to] = cellAt (at);
        share = at < (from + to) / 2.0 ? from : to;
        return true;
    }

    std::pair<double, double> RhythmTreeView::pasteBeside (double share) const
    {
        const double at = shareAt (mouseAt.x);
        if (hasSelection() && ((at >= selFrom && at < selTo) || mouseAt == pastedAt)) return { selFrom, selTo };
        double from = 0.0, to = 0.0;
        if (blockSpan (from, to) && (std::abs (from - share) < 1.0e-9 || std::abs (to - share) < 1.0e-9)) return { from, to };
        return cellAt (at);
    }

    int RhythmTreeView::blockAt (juce::Point<float> p) const
    {
        const auto blocks = layoutBlocks();
        for (int i = (int) blocks.size() - 1; i >= 0; --i)
            if (blocks[(size_t) i].area.contains (p)) return i;
        return -1;
    }

    void RhythmTreeView::mouseMove (const juce::MouseEvent& e)
    {
        mouseAt = e.position;
        const int before = hoverBlock;
        hoverBlock = blockAt (e.position);
        repaint();
        if (hoverBlock != before) source.hoverChanged();
    }

    void RhythmTreeView::paint (juce::Graphics& g)
    {
        if (! source.hasTree())
        {
            g.setColour (theme::textDim);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (source.emptyText(), getLocalBounds().withTrimmedTop (4).withHeight (24), juce::Justification::centredLeft);
            return;
        }
        // Nothing changed since the last frame: the same blocks and the same picture.
        const int hovered = isMouseOver() ? hoverBlock : -1;
        if (source.treeVersion() < 0 || shownKey != stillKey (hovered))
        {
            validZoom();
            blocks = layoutBlocks();
            levels = 1;
            blockOfHit.clear();
            for (int i = 0; i < (int) blocks.size(); ++i)
            {
                levels = std::max (levels, blocks[(size_t) i].level + 1);
                if (blocks[(size_t) i].hit < 0) continue;
                if (blockOfHit.empty()) firstHit = blocks[(size_t) i].hit;
                blockOfHit.push_back (i);   // the hits are numbered in the order of the blocks
            }
            std::tie (zoomAt, zoomShare) = zoomSpan();
            shownKey = stillKey (hovered);
        }
        if (source.treeVersion() < 0) paintStill (g, hovered);
        else still.paint (g, *this, shownKey, [&] (juce::Graphics& picture) { paintStill (picture, hovered); });

        // What moves: the hits that just sounded.
        source.forEachFlash ([&] (int hit, float flash)
        {
            const int k = hit - firstHit;
            if (k >= 0 && k < (int) blockOfHit.size()) { paintBlock (g, blockOfHit[(size_t) k], blockOfHit[(size_t) k] == hovered, flash); paintAccent (g, blockOfHit[(size_t) k]); }
        });

        const auto col = source.treeColour();
        const auto card = juce::Rectangle<float> (0.0f, kTop - 4.0f, (float) getWidth(), kLevel * (float) levels + 4.0f);
        if (floating.first.isNotEmpty())
        {
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), floating.first) + 14.0f;
            const float x = juce::jlimit (0.0f, std::max (0.0f, (float) getWidth() - w), floating.second.getCentreX() - w / 2.0f);
            const auto chip = juce::Rectangle<float> (x, floating.second.getY() - 22.0f, w, 20.0f);
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.fillRoundedRectangle (chip.translated (0.0f, 2.0f), 10.0f);
            g.setColour (theme::panelLight);
            g.fillRoundedRectangle (chip, 10.0f);
            g.setColour (col);
            g.drawRoundedRectangle (chip.reduced (0.5f), 10.0f, 1.0f);
            g.setColour (theme::text);
            g.drawText (floating.first, chip, juce::Justification::centred, false);
        }

        // The selection, and (after a copy) a line where Ctrl + V would put it in.
        if (hasSelection())
        {
            auto frame = [&] (double a, double z)
            {
                auto xOf = [&] (double share) { return (float) (juce::jlimit (0.0, 1.0, (share - zoomAt) / zoomShare) * (double) getWidth()); };
                return juce::Rectangle<float>::leftTopRightBottom (xOf (a), card.getY(), xOf (z), card.getBottom());
            };
            if (const auto area = frame (selFrom, selTo); area.getWidth() > 0.5f)
            {
                g.setColour (juce::Colours::white.withAlpha (0.14f));
                g.fillRoundedRectangle (area, 5.0f);
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.drawRoundedRectangle (area.reduced (0.75f), 5.0f, 1.5f);
            }
        }
        if (double at = 0.0; source.showsPastePlace() && ! selecting && pasteSpot (at) && at > zoomAt - 1.0e-9 && at < zoomAt + zoomShare + 1.0e-9)
        {
            const float x = juce::jlimit (1.5f, (float) getWidth() - 1.5f, (float) ((at - zoomAt) / zoomShare) * (float) getWidth());
            theme::insertMark (g, x, card.getY(), card.getBottom());
        }

        // The playhead, when it is inside the zoomed part: a soft glow, a line and a small marker on top.
        if (const double phase = source.playPhase(); phase >= zoomAt && phase < zoomAt + zoomShare)
        {
            const float x = (float) ((phase - zoomAt) / zoomShare) * (float) getWidth();
            g.setColour (theme::accent.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> (x - 3.0f, card.getY(), 6.0f, card.getHeight()));
            g.setColour (theme::accent);
            g.fillRect (juce::Rectangle<float> (x - 1.0f, card.getY(), 2.0f, card.getHeight()));
            juce::Path tip;
            tip.addTriangle (x - 5.0f, card.getY() - 1.0f, x + 5.0f, card.getY() - 1.0f, x, card.getY() + 5.0f);
            g.fillPath (tip);
        }
    }

    // Everything the picture shows, as numbers (the tree itself = its version).
    std::vector<double> RhythmTreeView::stillKey (int hovered) const
    {
        std::vector<double> key { (double) source.treeVersion(), (double) getWidth(), (double) hovered, -1.0 };
        const auto mouse = getMouseXYRelative().toFloat();
        if (isMouseOver() && mouse.y < kTop)   // the part of the path under the mouse is lighter
        {
            const auto path = crumbs();
            for (size_t i = 0; i < path.size(); ++i) if (path[i].first.contains (mouse)) key[3] = (double) i;
        }
        for (int index : zoom) key.push_back (index);
        key.push_back ((double) source.hintText().hashCode());   // the line on top (a short message after a copy)
        return key;
    }

    void RhythmTreeView::paintStill (juce::Graphics& g, int hovered)
    {
        const auto col = source.treeColour();
        const auto mouse = getMouseXYRelative().toFloat();

        // The path on top: chips, the one shown in the tree's colour.
        const auto path = crumbs();
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        for (size_t i = 0; i < path.size(); ++i)
        {
            const bool last = i + 1 == path.size();
            const bool over = isMouseOver() && path[i].first.contains (mouse);
            const auto chip = path[i].first.reduced (0.0f, 1.0f);
            g.setColour (last ? col.withAlpha (0.16f) : (over ? theme::panelLight.brighter (0.2f) : theme::panelLight));
            g.fillRoundedRectangle (chip, chip.getHeight() / 2.0f);
            if (last)
            {
                g.setColour (col.withAlpha (0.6f));
                g.drawRoundedRectangle (chip.reduced (0.5f), chip.getHeight() / 2.0f, 1.0f);
            }
            else
            {
                g.setColour (theme::textDim);
                g.drawText (">", juce::Rectangle<float> (path[i].first.getRight(), 2.0f, 14.0f, 22.0f), juce::Justification::centred);
            }
            g.setColour (last ? col.brighter (0.3f) : theme::text);
            g.drawText (crumbName (path[i].second), path[i].first, juce::Justification::centred);
        }
        g.setColour (theme::textDim);
        g.setFont (juce::FontOptions (12.0f));
        const float hintX = path.empty() ? 0.0f : path.back().first.getRight() + 16.0f;
        g.drawText (source.hintText(), juce::Rectangle<float> (hintX, 2.0f, (float) getWidth() - hintX - source.headerRight(), 22.0f),
                    juce::Justification::centredLeft, true);

        // The card behind the blocks, a faint band on every second level.
        const auto card = juce::Rectangle<float> (0.0f, kTop - 4.0f, (float) getWidth(), kLevel * (float) levels + 4.0f);
        g.setColour (theme::background);
        g.fillRoundedRectangle (card, 8.0f);
        for (int lv = 1; lv < levels; lv += 2)
        {
            g.setColour (theme::panelLight.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> (0.0f, kTop + kLevel * (float) lv - 3.0f, (float) getWidth(), kLevel));
        }

        // The blocks: groups above their parts, one row per level.
        floating = {};
        for (int i = 0; i < (int) blocks.size(); ++i)
            { paintBlock (g, i, i == hovered, 0.0f); paintAccent (g, i); }
    }

    void RhythmTreeView::paintAccent (juce::Graphics& g, int i)
    {
        // The hit it starts with: the blocks are in time order, a group right before its parts.
        size_t first = (size_t) i;
        while (first < blocks.size() && blocks[first].hit < 0) ++first;
        if (first >= blocks.size() || ! source.accentOn (blocks[first].hit)) return;
        const auto& b = blocks[(size_t) i];
        const auto r = b.area.reduced (1.5f, 0.0f);
        g.setColour (juce::Colours::white);
        if (! b.isLoop) g.fillRect (r.withHeight (3.0f).withWidth (std::max (3.0f, r.getWidth())));
        if (r.getWidth() < (b.group ? 84.0f : 48.0f)) return;   // no room next to its text
        juce::Path mark;   // >
        mark.startNewSubPath (r.getX() + 5.0f, r.getY() + 8.0f);
        mark.lineTo (r.getX() + 13.0f, r.getY() + 12.0f);
        mark.lineTo (r.getX() + 5.0f, r.getY() + 16.0f);
        g.setColour (b.group || b.rest ? juce::Colours::white : juce::Colours::black.withAlpha (0.8f));
        g.strokePath (mark, juce::PathStrokeType (2.0f));
    }

    void RhythmTreeView::paintBlock (juce::Graphics& g, int i, bool hovered, float flash)
    {
        const auto col = source.treeColour();
        const auto& b = blocks[(size_t) i];
        // The gap between blocks shrinks first when they get thin; a hit is always at least 1 px wide.
        const float gap = juce::jlimit (0.0f, 1.5f, (b.area.getWidth() - 1.0f) * 0.25f);
        auto r = b.area.reduced (gap, 0.0f);
        if (r.getWidth() < 1.0f) r = r.withSizeKeepingCentre (1.0f, r.getHeight());
        const bool thin = r.getWidth() < 5.0f;   // too thin for rounded corners and dashes: a plain line
        const bool rings = ! b.group && b.rest && source.ringsOn (b.hit);   // Play & Write: the note before goes on
        const float corner = std::min (6.0f, r.getWidth() / 2.0f);
        if (thin)
        {
            const auto c = b.group || ! b.rest ? col.brighter (b.group ? 0.0f : 0.3f * flash) : theme::textDim;
            g.setColour (c.withAlpha (b.rest ? 0.35f : (b.group ? 0.6f : 0.9f)));
            g.fillRect (r);
        }
        else if (b.group)
        {
            // A header bar with a bracket down to its parts, so the levels read as one tree.
            // Bright, so it never looks like a rest; all its hits silent: dashed and dim like a rest. A bar is light grey: it is
            // a stretch of time, not a step that is split.
            const auto own = b.isLoop ? theme::text : col;
            const float strength = b.isLoop ? 0.45f : 1.0f;
            if (b.rest)
            {
                juce::Path outline, dashed;
                outline.addRoundedRectangle (r.reduced (0.5f), corner);
                const float dashes[] = { 4.0f, 3.0f };
                juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (theme::textDim.withAlpha (hovered ? 0.95f : 0.55f));
                g.fillPath (dashed);
            }
            else
            {
                g.setGradientFill (juce::ColourGradient (own.withAlpha ((hovered ? 0.72f : 0.6f) * strength), 0.0f, r.getY(),
                                                         own.withAlpha ((hovered ? 0.5f : 0.4f) * strength), 0.0f, r.getBottom(), false));
                g.fillRoundedRectangle (r, corner);
                g.setColour (b.isLoop ? own.withAlpha (0.7f) : col.brighter (0.3f));
                g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.2f);
            }
            // Hits under it too thin to show their own labels: the bar says how many there are.
            if (b.thinnest < 6.0f && ! b.rest)
            {
                juce::Graphics::ScopedSaveState keep (g);
                g.reduceClipRegion (r.toNearestInt());
                g.setColour (juce::Colours::white.withAlpha (0.07f));
                for (float sx = r.getX() - r.getHeight(); sx < r.getRight(); sx += 6.0f)
                    g.drawLine (sx, r.getBottom(), sx + r.getHeight(), r.getY(), 2.0f);
            }
            const float y0 = r.getBottom(), y1 = r.getBottom() + kLevel - kBlock;
            g.setColour (b.rest ? theme::textDim.withAlpha (0.4f) : col.withAlpha (0.6f));
            g.drawLine (r.getX() + 2.0f, y0, r.getX() + 2.0f, y1, 1.0f);
            g.drawLine (r.getRight() - 2.0f, y0, r.getRight() - 2.0f, y1, 1.0f);
        }
        else if (b.rest)
        {
            if (rings)   // a faint bar: the note before still sounds here
            {
                g.setColour (col.withAlpha (hovered ? 0.3f : 0.2f));
                g.fillRoundedRectangle (r.withSizeKeepingCentre (r.getWidth(), r.getHeight() * 0.4f), corner);
            }
            juce::Path outline;
            outline.addRoundedRectangle (r.reduced (0.5f), corner);
            juce::Path dashed;
            const float dashes[] = { 4.0f, 3.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (theme::textDim.withAlpha (hovered ? 0.95f : 0.55f));
            g.fillPath (dashed);
        }
        else
        {
            if (flash > 0.02f)
            {
                g.setColour (col.withAlpha (0.35f * flash));
                g.fillRoundedRectangle (r.expanded (2.5f * flash), corner + 2.0f);
            }
            const auto top = col.brighter (0.25f + 0.4f * flash), bottom = col.darker (0.2f);
            const float sure = 0.35f + 0.65f * (float) b.chance / 100.0f;   // plays only sometimes: fainter
            g.setGradientFill (juce::ColourGradient (top.withAlpha (0.92f * sure), 0.0f, r.getY(), bottom.withAlpha (0.85f * sure), 0.0f, r.getBottom(), false));
            g.fillRoundedRectangle (r, corner);
            g.setColour (juce::Colours::white.withAlpha (0.18f));   // a thin light edge on top
            g.drawLine (r.getX() + corner, r.getY() + 1.0f, r.getRight() - corner, r.getY() + 1.0f, 1.0f);
        }
        if (hovered)
        {
            g.setColour (theme::text.withAlpha (0.9f));
            if (thin) g.drawRect (r.expanded (1.0f, 0.0f), 1.0f);
            else      g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.5f);
        }

        // Its name: the longest that fits. A group says how many parts (and, with thin hits under it, how many hits);
        // a hit its number (and how long it is, when there is room).
        const auto hits = juce::String (b.leaves) + " hits";
        juce::StringArray names;
        if (b.isLoop) names.addArray ({ "Bar " + juce::String (b.path.back() + 1) + "  (" + juce::String (std::max (1, b.parts)) + (b.parts > 1 ? " steps)" : " step)"),
                                        "Bar " + juce::String (b.path.back() + 1), "B" + juce::String (b.path.back() + 1) });
        else if (b.group && b.thinnest < 6.0f) names.addArray ({ juce::String (b.parts) + " parts, " + hits, hits, juce::String (b.leaves) });
        else if (b.group)                 names.addArray ({ juce::String (b.parts) + " parts", juce::String (b.parts) });
        else if (rings)                   names.addArray ({ "rings on", "~" });
        else if (b.rest)                  names.addArray ({ "rest " + juce::String (b.hit + 1), "rest", "-" });
        else
        {
            const auto number = source.hitName (b.hit) + (b.chance < 100 ? "  " + juce::String (b.chance) + "%" : juce::String());
            names.addArray ({ number + "  (" + juce::String (polyBeatsText (b.beats)) + " beat)",
                              number, juce::String (b.hit + 1) });
        }
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        const auto room = r.reduced (3.0f, 0.0f);
        int shown = -1;
        for (int k = 0; k < names.size() && shown < 0; ++k)
            if (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), names[k]) + 4.0f <= room.getWidth()) shown = k;
        if (shown >= 0)
        {
            g.setColour (b.rest ? theme::textDim : b.group ? theme::text : theme::onAccent);
            g.drawText (names[shown], room, juce::Justification::centred, false);
        }
        if (hovered && shown != 0) floating = { names[0], b.area };
    }

    bool RhythmTreeView::edit (const std::function<bool (std::vector<PolyNode>&)>& change)
    {
        auto steps = source.treeSteps();
        if (! change (steps)) return false;
        tidy (steps);
        return source.storeTree (steps);
    }

    bool RhythmTreeView::blockSpan (double& from, double& to) const
    {
        const int i = source.hasTree() ? blockAt (mouseAt) : -1;
        if (i < 0) return false;
        const auto steps = source.treeSteps();
        const auto* list = &steps;
        const auto path = layoutBlocks()[(size_t) i].path;
        double length = 1.0;
        from = 0.0;
        for (int index : path)
        {
            if (index >= (int) list->size()) return false;
            const auto [at, share] = topSpan (list == &steps ? source.topShares() : std::vector<double>(), (size_t) index, list->size());
            from += length * at;
            length *= share;
            list = &(*list)[(size_t) index].parts;
        }
        to = from + length;
        return true;
    }

    void RhythmTreeView::split (const Path& path)
    {
        const bool keepRests = source.splitKeepsRests();
        const int most = source.maxParts();
        edit ([&path, keepRests, most] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr) return false;
            // The new parts are made like the last block they come from (Play & Write: the same notes).
            PolyNode part;
            part.tag = lastLeaf (*node).tag;
            part.rest = keepRests && lastLeaf (*node).rest;
            if (node->parts.empty())
            {
                node->parts.assign (2, part);
                node->parts[0].accent = std::exchange (node->accent, false);   // an accent stays where it was: on the first part
            }
            else if ((int) node->parts.size() < most) node->parts.push_back (part);
            else return false;
            node->rest = false;
            return true;
        });
    }

    void RhythmTreeView::addBeside (const Path& path)
    {
        if (path.size() == 1) source.topBlockChanging (path.back(), true);
        // One more beat right after this one, in the same group (a step: one more step); they all share the time.
        const bool keepRests = source.splitKeepsRests();
        const int parts = source.maxParts();
        edit ([&path, keepRests, parts] (std::vector<PolyNode>& steps)
        {
            auto* list = listOf (steps, path);
            const int most = path.size() <= 1 ? kMaxPolyPulses : parts;
            if (list == nullptr || path.empty() || path.back() >= (int) list->size() || (int) list->size() >= most) return false;
            PolyNode beside;
            beside.tag = lastLeaf ((*list)[(size_t) path.back()]).tag;
            beside.rest = keepRests && lastLeaf ((*list)[(size_t) path.back()]).rest;
            list->insert (list->begin() + path.back() + 1, beside);
            return true;
        });
    }

    void RhythmTreeView::fewerParts (const Path& path)
    {
        // A group loses its last part (2 parts left -> 1: it is a plain beat again); a plain beat stays as it is.
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr || node->parts.empty()) return false;
            node->parts.pop_back();
            return true;
        });
    }

    void RhythmTreeView::remove (const Path& path)
    {
        if (path.size() == 1) source.topBlockChanging (path.back(), false);
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* list = listOf (steps, path);
            if (list == nullptr || path.empty() || path.back() >= (int) list->size() || list->size() <= 1) return false;
            list->erase (list->begin() + path.back());
            return true;
        });
    }

    void RhythmTreeView::toggleGroupRests (const Path& path)
    {
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr) return false;
            bool anySounds = false;
            std::function<void (const PolyNode&)> look = [&] (const PolyNode& n)
            {
                if (n.parts.empty()) anySounds = anySounds || ! n.rest;
                for (const auto& c : n.parts) look (c);
            };
            look (*node);
            std::function<void (PolyNode&)> set = [&] (PolyNode& n)
            {
                if (n.parts.empty()) n.rest = anySounds;
                for (auto& c : n.parts) set (c);
            };
            set (*node);
            return true;
        });
    }

    void RhythmTreeView::zoomTo (const Path& path)
    {
        zoom = path;
        validZoom();
        source.treeResized();   // the editor's height follows the levels shown
        repaint();
    }

    void RhythmTreeView::mouseDown (const juce::MouseEvent& e)
    {
        source.treeClicked();   // Ctrl + Z / Ctrl + Y
        const auto at = e.position;
        for (const auto& [box, path] : crumbs())
            if (box.contains (at)) { zoomTo (path); return; }
        const int i = blockAt (at);
        const bool right = e.mods.isPopupMenu();
        pressed = selecting = false;
        mouseAt = at;
        if (source.barKeyDown())
        {
            if (i >= 0) source.barClicked (layoutBlocks()[(size_t) i].path, right);
            return;
        }
        if (source.canSelect() && source.hasTree() && at.y >= kTop - 4.0f && ! right && ! e.mods.isAnyModifierKeyDown())
        {
            // A click or a drag? The button going up tells.
            pressed = true;
            pressX = at.x;
            pressedPath = i >= 0 ? layoutBlocks()[(size_t) i].path : Path();
            return;
        }
        if (i < 0) return;
        const auto b = layoutBlocks()[(size_t) i];
        // Shift: the beats around it (its group) get one more / one fewer. Alt: the beat itself gets more / fewer parts.
        if (e.mods.isShiftDown())
        {
            if (right ? source.removeInTime (b.path) : source.addInTime (b.path)) return;
            if (right) remove (b.path); else addBeside (b.path);
            return;
        }
        if (e.mods.isAltDown())   { if (source.keepsParts (b.path)) return; if (right) fewerParts (b.path); else split (b.path); return; }
        if (right && e.mods.isCtrlDown()) { source.accentClicked (b.path); return; }
        if (right)
        {
            // A right click on a hit: how often it plays, 100 -> 75 -> 50 -> 25 -> 100 %.
            if (b.group || b.hit < 0 || ! source.usesChance()) return;
            const auto path = b.path;
            edit ([&path] (std::vector<PolyNode>& steps)
            {
                auto* node = nodeAt (steps, path);
                if (node == nullptr) return false;
                const int now = node->chance;
                node->chance = now > 75 ? 75 : now > 50 ? 50 : now > 25 ? 25 : 100;
                return true;
            });
            return;
        }
        if (b.group && e.mods.isCommandDown()) { zoomTo (b.path); return; }   // Ctrl + click: open the group
        plainClick (b.path);
    }

    void RhythmTreeView::mouseDrag (const juce::MouseEvent& e)
    {
        if (! pressed || (! selecting && std::abs (e.position.x - pressX) < 5.0f)) return;
        selecting = true;
        mouseAt = e.position;
        const auto a = cellAt (shareAt (pressX)), b = cellAt (shareAt (e.position.x));
        select (std::min (a.first, b.first), std::max (a.second, b.second));
    }

    void RhythmTreeView::mouseUp (const juce::MouseEvent&)
    {
        const bool wasPressed = pressed, wasSelecting = selecting;
        pressed = selecting = false;
        if (wasSelecting) source.selectionMade();
        else if (wasPressed && ! pressedPath.empty()) plainClick (pressedPath);
    }

    void RhythmTreeView::plainClick (const Path& path)
    {
        auto now = source.treeSteps();
        const auto* clicked = nodeAt (now, path);
        if (clicked == nullptr) return;
        if (! clicked->parts.empty()) { toggleGroupRests (path); return; }   // all its hits silent / sound
        edit ([&path] (std::vector<PolyNode>& steps)
        {
            auto* node = nodeAt (steps, path);
            if (node == nullptr) return false;
            node->rest = ! node->rest;
            return true;
        });
    }

    juce::String RhythmTreeView::getTooltip()
    {
        const auto at = getMouseXYRelative().toFloat();
        for (const auto& [box, path] : crumbs())
            if (box.contains (at))
                return "Zoom out\nShows this part again" + juce::String (path.empty() ? " (the whole)." : ".");
        const int i = blockAt (at);
        if (i >= 0)
        {
            const auto b = layoutBlocks()[(size_t) i];
            if (b.group)
                return "Group of " + juce::String (b.parts) + "\nIts parts share its time evenly. Click to make all its hits "
                       "silent (click again: they sound again). Ctrl + click opens it: it fills the whole width, so its "
                       "parts are easy to edit; the path on top goes back.\n"
                       "Shift + click / right click = one more / one fewer beat beside it.\n"
                       "Alt + click / right click = one more / one fewer part inside it.";
            return source.hitTooltip (b.hit, b.rest, b.beats, b.chance);
        }
        return source.tooltipText();
    }
}
