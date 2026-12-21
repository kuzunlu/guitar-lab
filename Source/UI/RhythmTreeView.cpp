#include "UI/RhythmTreeView.h"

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
        {
            auto* list = &steps;
            for (int index : shown)
            {
                for (int k = 0; k < index; ++k)
                    firstHit += (*list)[(size_t) k].parts.empty() ? 1 : countLeaves ((*list)[(size_t) k].parts);
                beats /= (double) std::max<size_t> (1, list->size());
                list = &(*list)[(size_t) index].parts;
            }
        }
        const float left = 0.0f, width = (float) getWidth();
        const bool loops = source.topIsLoops();
        int hit = firstHit;
        std::function<void (const std::vector<PolyNode>&, float, float, double, int, const Path&)> place =
            [&] (const std::vector<PolyNode>& nodes, float x, float w, double length, int level, const Path& at)
        {
            const float part = w / (float) std::max<size_t> (1, nodes.size());
            const double partBeats = length / (double) std::max<size_t> (1, nodes.size());
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                Block b;
                b.path = at;
                b.path.push_back ((int) i);
                b.level = level;
                b.group = ! nodes[i].parts.empty();
                b.rest = b.group ? allRests (nodes[i].parts) : nodes[i].rest;   // a group: silent when all its hits are
                b.isLoop = loops && b.path.size() == 1;                           // with loops: the top level = the loops
                b.parts = (int) nodes[i].parts.size();
                b.area = { x + part * (float) i, kTop + kLevel * (float) level, part, kBlock };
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

    int RhythmTreeView::blockAt (juce::Point<float> p) const
    {
        const auto blocks = layoutBlocks();
        for (int i = (int) blocks.size() - 1; i >= 0; --i)
            if (blocks[(size_t) i].area.contains (p)) return i;
        return -1;
    }

    void RhythmTreeView::mouseMove (const juce::MouseEvent& e)
    {
        hoverBlock = blockAt (e.position);
        repaint();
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
        validZoom();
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
        g.drawText (source.hintText(), juce::Rectangle<float> (hintX, 2.0f, (float) getWidth() - hintX, 22.0f),
                    juce::Justification::centredLeft, true);

        // The card behind the blocks, a faint band on every second level.
        const auto blocks = layoutBlocks();
        int levels = 1;
        for (const auto& b : blocks) levels = std::max (levels, b.level + 1);
        const auto card = juce::Rectangle<float> (0.0f, kTop - 4.0f, (float) getWidth(), kLevel * (float) levels + 4.0f);
        g.setColour (theme::background);
        g.fillRoundedRectangle (card, 8.0f);
        for (int lv = 1; lv < levels; lv += 2)
        {
            g.setColour (theme::panelLight.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> (0.0f, kTop + kLevel * (float) lv - 3.0f, (float) getWidth(), kLevel));
        }

        // The blocks: groups above their parts, one row per level.
        const int hovered = isMouseOver() ? hoverBlock : -1;
        std::pair<juce::String, juce::Rectangle<float>> floating;   // the hovered block's full label, when it did not fit
        for (int i = 0; i < (int) blocks.size(); ++i)
        {
            const auto& b = blocks[(size_t) i];
            // The gap between blocks shrinks first when they get thin; a hit is always at least 1 px wide.
            const float gap = juce::jlimit (0.0f, 1.5f, (b.area.getWidth() - 1.0f) * 0.25f);
            auto r = b.area.reduced (gap, 0.0f);
            if (r.getWidth() < 1.0f) r = r.withSizeKeepingCentre (1.0f, r.getHeight());
            const bool thin = r.getWidth() < 5.0f;   // too thin for rounded corners and dashes: a plain line
            const float flash = b.hit >= 0 ? source.hitFlash (b.hit) : 0.0f;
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
                // Bright, so it never looks like a rest; all its hits silent: dashed and dim like a rest.
                if (b.rest)
                {
                    juce::Path outline, dashed;
                    outline.addRoundedRectangle (r.reduced (0.5f), corner);
                    const float dashes[] = { 4.0f, 3.0f };
                    juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                    g.setColour (theme::textDim.withAlpha (i == hovered ? 0.95f : 0.55f));
                    g.fillPath (dashed);
                }
                else
                {
                    g.setGradientFill (juce::ColourGradient (col.withAlpha (i == hovered ? 0.72f : 0.6f), 0.0f, r.getY(),
                                                             col.withAlpha (i == hovered ? 0.5f : 0.4f), 0.0f, r.getBottom(), false));
                    g.fillRoundedRectangle (r, corner);
                    g.setColour (col.brighter (0.3f));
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
                    g.setColour (col.withAlpha (i == hovered ? 0.3f : 0.2f));
                    g.fillRoundedRectangle (r.withSizeKeepingCentre (r.getWidth(), r.getHeight() * 0.4f), corner);
                }
                juce::Path outline;
                outline.addRoundedRectangle (r.reduced (0.5f), corner);
                juce::Path dashed;
                const float dashes[] = { 4.0f, 3.0f };
                juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (theme::textDim.withAlpha (i == hovered ? 0.95f : 0.55f));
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
            if (i == hovered)
            {
                g.setColour (theme::text.withAlpha (0.9f));
                if (thin) g.drawRect (r.expanded (1.0f, 0.0f), 1.0f);
                else      g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.5f);
            }

            // Its name: the longest that fits. A group says how many parts (and, with thin hits under it, how many hits);
            // a hit its number (and how long it is, when there is room).
            const auto hits = juce::String (b.leaves) + " hits";
            juce::StringArray names;
            if (b.isLoop) names.addArray ({ "Loop " + juce::String (b.path.back() + 1) + "  (" + juce::String (std::max (1, b.parts)) + (b.parts > 1 ? " steps)" : " step)"),
                                            "Loop " + juce::String (b.path.back() + 1), "L" + juce::String (b.path.back() + 1) });
            else if (b.group && b.thinnest < 6.0f) names.addArray ({ juce::String (b.parts) + " parts, " + hits, hits, juce::String (b.leaves) });
            else if (b.group)                 names.addArray ({ juce::String (b.parts) + " parts", juce::String (b.parts) });
            else if (rings)                   names.addArray ({ "rings on", "~" });
            else if (b.rest)                  names.addArray ({ "rest " + juce::String (b.hit + 1), "rest", "-" });
            else
            {
                const auto number = source.hitName (b.hit) + (b.chance < 100 ? "  " + juce::String (b.chance) + "%" : juce::String());
                names.addArray ({ number + "  (" + juce::String (b.beats, 3).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " beat)",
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
            if (i == hovered && shown != 0) floating = { names[0], b.area };
        }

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

        // The playhead, when it is inside the zoomed part: a soft glow, a line and a small marker on top.
        if (const double phase = source.playPhase(); phase >= 0.0)
        {
            auto steps = source.treeSteps();
            double at = 0.0, length = 1.0;
            auto* list = &steps;
            for (int index : zoom)
            {
                length /= (double) list->size();
                at += length * index;
                list = &(*list)[(size_t) index].parts;
            }
            if (phase >= at && phase < at + length)
            {
                const float x = (float) ((phase - at) / length) * (float) getWidth();
                g.setColour (theme::accent.withAlpha (0.18f));
                g.fillRect (juce::Rectangle<float> (x - 3.0f, card.getY(), 6.0f, card.getHeight()));
                g.setColour (theme::accent);
                g.fillRect (juce::Rectangle<float> (x - 1.0f, card.getY(), 2.0f, card.getHeight()));
                juce::Path tip;
                tip.addTriangle (x - 5.0f, card.getY() - 1.0f, x + 5.0f, card.getY() - 1.0f, x, card.getY() + 5.0f);
                g.fillPath (tip);
            }
        }
    }

    void RhythmTreeView::edit (const std::function<bool (std::vector<PolyNode>&)>& change)
    {
        auto steps = source.treeSteps();
        if (! change (steps)) return;
        tidy (steps);
        source.storeTree (steps);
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
            if (node->parts.empty()) node->parts.assign (2, part);
            else if ((int) node->parts.size() < most) node->parts.push_back (part);
            else return false;
            node->rest = false;
            return true;
        });
    }

    void RhythmTreeView::addBeside (const Path& path)
    {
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
        if (i < 0) return;
        const auto b = layoutBlocks()[(size_t) i];
        const bool right = e.mods.isPopupMenu();
        // Shift: the beats around it (its group) get one more / one fewer. Alt: the beat itself gets more / fewer parts.
        if (e.mods.isShiftDown()) { if (right) remove (b.path); else addBeside (b.path); return; }
        if (e.mods.isAltDown())   { if (right) fewerParts (b.path); else split (b.path); return; }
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
        if (b.group) { toggleGroupRests (b.path); return; }                   // all its hits silent / sound
        const auto path = b.path;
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
