#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <vector>

namespace gl
{
    // The part of a view that stands still while it plays. It is drawn once and kept as a picture; every frame only shows
    // the picture again, until something in its key changes (numbers that say what is on it).
    class StillPicture
    {
    public:
        template <typename Draw>
        void paint (juce::Graphics& g, const juce::Component& view, std::vector<double> key, Draw&& draw)
        {
            auto& context = g.getInternalContext();
            const float scale = context.getPhysicalPixelScaleFactor();
            // On a 125 % or 150 % screen the view can start between two screen pixels: the picture starts there too, so it stays sharp.
            const auto* window = view.getTopLevelComponent();
            const auto at = (window != nullptr ? window->getLocalPoint (&view, juce::Point<float>()) : juce::Point<float>()) * scale;
            const juce::Point<float> part (at.x - std::floor (at.x), at.y - std::floor (at.y));
            const int w = (int) std::ceil ((float) view.getWidth() * scale + part.x), h = (int) std::ceil ((float) view.getHeight() * scale + part.y);
            if (w <= 0 || h <= 0) return;
            for (double v : { (double) scale, (double) part.x, (double) part.y, (double) w, (double) h }) key.push_back (v);
            if (image.isNull() || key != shown || lost())
            {
                image = juce::Image (juce::Image::ARGB, w, h, true, *context.getPreferredImageTypeForTemporaryImages());
                image.setBackupEnabled (false);
                juce::Graphics picture (image);
                picture.addTransform (juce::AffineTransform::scale (scale).translated (part));
                draw (picture);
                shown = std::move (key);
            }
            g.setOpacity (1.0f);
            g.drawImageTransformed (image, juce::AffineTransform::translation (-part.x, -part.y).scaled (1.0f / scale));
        }

    private:
        // The graphics card forgot the picture (another screen, a driver restart): draw it again.
        bool lost() const
        {
            if (auto data = image.getPixelData())
                if (auto* backup = data->getBackupExtensions())
                    return backup->needsBackup() && ! backup->canBackup();
            return false;
        }

        juce::Image image;
        std::vector<double> shown;
    };
}
