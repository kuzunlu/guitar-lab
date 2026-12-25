#pragma once

#include "PluginProcessor.h"
#include "UI/FretboardComponent.h"
#include "UI/InstrumentBar.h"
#include "UI/PhrasePanel.h"
#include "UI/PianoComponent.h"
#include "UI/PolyrhythmPanel.h"
#include "UI/ReharmPanel.h"
#include "UI/ShapesPanel.h"
#include "UI/SongPanel.h"
#include "UI/Theme.h"
#include "UI/Tooltip.h"
#include "UI/TrackerPanel.h"
#include "UI/TrainerPanel.h"

#include <set>

class GuitarLabEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
{
public:
    explicit GuitarLabEditor (GuitarLabProcessor&);
    ~GuitarLabEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;   // Ctrl + Z / Ctrl + Y (Ctrl + Shift + Z) on every tab

private:
    enum Tab { TrackerTab = 0, PlayTab = 1, ShapesTab = 2, ReharmTab = 3, TrainerTab = 4, PolyTab = 5, SongTab = 6 };

    // TabbedComponent only tells subclasses when the tab changes.
    struct Tabs : public juce::TabbedComponent
    {
        Tabs() : juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop) {}
        std::function<void()> onChange;
        void currentTabChanged (int, const juce::String&) override { if (onChange) onChange(); }
    };

    // The tab buttons, shown in the header (the TabbedComponent's own bar is hidden). They only switch `tabs`.
    // The tabs in the header. A click slides the amber highlight from the old tab to the new one (ease in and out);
    // the look draws it where the properties pillX/Y/W/H say while it moves, else under the open tab.
    struct HeaderTabs : public juce::TabbedButtonBar
    {
        HeaderTabs() : juce::TabbedButtonBar (juce::TabbedButtonBar::TabsAtTop) {}
        std::function<void (int)> onChange;
        void currentTabChanged (int index, const juce::String&) override
        {
            if (auto* b = getTabButton (index); b != nullptr && ! shown.isEmpty() && isShowing())
            {
                from = shown;
                to = b->getBounds().toFloat().reduced (0.0f, 3.0f);
                start = -1.0;          // the clock starts at the first screen frame after the new tab was drawn
                paintedSinceSwitch = false;
                moving = true;
                auto& p = getProperties();   // until then the block stays on the old tab
                p.set ("pillX", from.getX()); p.set ("pillY", from.getY());
                p.set ("pillW", from.getWidth()); p.set ("pillH", from.getHeight());
                repaint();
            }
            if (onChange) onChange (index);
        }
        void paint (juce::Graphics& g) override
        {
            if (! moving)
                if (auto* b = getTabButton (getCurrentTabIndex())) shown = b->getBounds().toFloat().reduced (0.0f, 3.0f);
            paintedSinceSwitch = true;
            juce::TabbedButtonBar::paint (g);
        }
    private:
        // Runs with the screen's frames (smooth), only while the block moves.
        void frame (double nowSeconds)
        {
            if (! moving) return;
            if (start < 0.0)
            {
                // The switch draws a whole new tab once (slow); counting from after it keeps the first steps even.
                if (paintedSinceSwitch) start = nowSeconds;
                return;
            }
            const double t = juce::jlimit (0.0, 1.0, (nowSeconds - start) / 0.34);
            // The edge in front moves first (ease out), the edge behind follows (ease in and out): the block stretches
            // a little on the way and settles softly, which reads as one fluid move.
            const float lead = (float) (1.0 - std::pow (1.0 - t, 3.0));
            const float follow = (float) (t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow (-2.0 * t + 2.0, 3.0) * 0.5);
            const bool right = to.getX() > from.getX();
            const float l = from.getX() + (to.getX() - from.getX()) * (right ? follow : lead);
            const float r = from.getRight() + (to.getRight() - from.getRight()) * (right ? lead : follow);
            shown = { l, to.getY(), r - l, to.getHeight() };
            auto& p = getProperties();
            if (t >= 1.0)
            {
                moving = false;
                for (auto* id : { "pillX", "pillY", "pillW", "pillH" }) p.remove (id);
            }
            else
            {
                p.set ("pillX", shown.getX()); p.set ("pillY", shown.getY());
                p.set ("pillW", shown.getWidth()); p.set ("pillH", shown.getHeight());
            }
            repaint();
        }
        juce::Rectangle<float> shown, from, to;
        double start = -1.0;
        bool moving = false, paintedSinceSwitch = true;
        juce::VBlankAttachment vblank { this, [this] (double now) { frame (now); } };
    };

    void timerCallback() override;
    void updateDisplay();          // marks + layers on fretboard and piano for the current tab
    void instrumentChanged();
    void reloadAll();              // after a project/preset was loaded
    void updateChordName (const std::set<gl::MidiNote>& sounding);
    int  currentTab() const { return tabs.getCurrentTabIndex(); }
    void layoutPage();             // sizes the page; it scrolls when the open tab needs more height than the window
    // The app's Undo / Redo: the phrase, polyrhythm and Reharm Lab as they were, and the tab the change was made on.
    void offerCrashedCopy();       // Autosave: after a crash, asks whether to bring the kept copy back
    bool crashAsked = false;       // once per window, when it is on the screen
    void undoStep();
    void redoStep();
    void applyStep (const GuitarLabProcessor::PanelWork::AppStep& step);
    int  panelHeight (int width);  // height the open tab's panel needs

    GuitarLabProcessor& proc;
    gl::theme::LookAndFeel lnf;
    gl::DelayedTooltipWindow tooltipWindow { this }; // waits 1 s on every control

    gl::InstrumentBar      instrumentBar;
    gl::FretboardComponent fretboard;
    gl::PianoComponent     piano;
    gl::PhrasePanel        phrasePanel;
    gl::ShapesPanel        shapesPanel;
    gl::ReharmPanel        reharmPanel;
    gl::TrainerPanel       trainerPanel;
    gl::TrackerPanel       trackerPanel;
    gl::PolyrhythmPanel    polyPanel;
    gl::SongPanel          songPanel;
    Tabs tabs;
    HeaderTabs headerTabs;                // the tab buttons, in the header
    juce::Label chordName;                // chord analyser, in the header at the right of the tabs
    juce::Component content;              // everything above; the page scrolls it up and down
    juce::Viewport page;
    std::set<gl::MidiNote> lastChordNotes;

    std::vector<int> lastTuning;
    std::vector<gl::FretPos> pianoSpots;  // spots shown after clicking a piano key
    int pianoLiveString = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuitarLabEditor)
};
