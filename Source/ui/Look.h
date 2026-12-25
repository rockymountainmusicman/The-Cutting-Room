#pragma once
// Colours, lettering and controls: ink on paper, like PreAmble and Sand Plate.
#include <juce_gui_extra/juce_gui_extra.h>
#include <CuttingRoomData.h>

namespace cuttingroom
{

namespace look
{
    const juce::Colour ink (0xff1e2126), paper (0xffe9e6dc), fog (0xffc7c9c4), pan (0xffdfe0da), strip (0xffd3d4cd),
                       yellow (0xffeebe52), wood (0xffb2968a), hot (0xffb8432f), faint (0xff5f635f);

    struct Faces
    {
        juce::Typeface::Ptr title   = juce::Typeface::createSystemTypefaceFor (CuttingRoomData::AbrilFatfaceRegular_ttf, CuttingRoomData::AbrilFatfaceRegular_ttfSize);
        juce::Typeface::Ptr text    = juce::Typeface::createSystemTypefaceFor (CuttingRoomData::BarlowMedium_ttf, CuttingRoomData::BarlowMedium_ttfSize);
        juce::Typeface::Ptr strong  = juce::Typeface::createSystemTypefaceFor (CuttingRoomData::BarlowSemiBold_ttf, CuttingRoomData::BarlowSemiBold_ttfSize);
        juce::Typeface::Ptr label   = juce::Typeface::createSystemTypefaceFor (CuttingRoomData::BarlowSemiCondensedSemiBold_ttf, CuttingRoomData::BarlowSemiCondensedSemiBold_ttfSize);
    };
    inline Faces& faces() { static juce::SharedResourcePointer<Faces> f; return *f; }
    inline juce::Font font (const juce::Typeface::Ptr& t, float points) { return juce::Font (juce::FontOptions (t).withPointHeight (points)); }
    // sizes are em sizes, as in the design
    inline juce::Font title (float s)  { return font (faces().title, s); }
    inline juce::Font text (float s)   { return font (faces().text, s); }
    inline juce::Font strong (float s) { return font (faces().strong, s); }
    inline juce::Font label (float s)  { return font (faces().label, s); }
    inline int widthOf (const juce::Font& f, const juce::String& s) { return (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, s)); }

    inline juce::String clock (double seconds, int decimals = 3)
    {
        seconds = juce::jmax (0.0, seconds);
        const double scale = std::pow (10.0, decimals);
        const auto ticks = (juce::int64) std::floor (seconds * scale + 1.0e-6);
        const auto whole = ticks / (juce::int64) scale;
        juce::String s = whole >= 3600 ? juce::String (whole / 3600) + ":" + juce::String ((whole / 60) % 60).paddedLeft ('0', 2) : juce::String (whole / 60);
        s << ":" << juce::String (whole % 60).paddedLeft ('0', 2);
        if (decimals > 0) s << "." << juce::String (ticks % (juce::int64) scale).paddedLeft ('0', decimals);
        return s;
    }

    // what a button is for: how it is painted
    enum Kind { plain = 0, dark, golden };
    inline void setKind (juce::Button& b, Kind k) { b.getProperties().set ("kind", (int) k); b.repaint(); }

    class Style : public juce::LookAndFeel_V4
    {
    public:
        Style()
        {
            setDefaultSansSerifTypeface (faces().text);
            setColour (juce::ResizableWindow::backgroundColourId, fog);
            setColour (juce::Label::textColourId, ink);
            setColour (juce::TextButton::textColourOffId, ink); setColour (juce::TextButton::textColourOnId, paper);
            setColour (juce::TextButton::buttonColourId, paper); setColour (juce::TextButton::buttonOnColourId, ink);
            setColour (juce::ToggleButton::textColourId, ink); setColour (juce::ToggleButton::tickColourId, ink); setColour (juce::ToggleButton::tickDisabledColourId, ink);
            setColour (juce::ComboBox::backgroundColourId, paper); setColour (juce::ComboBox::outlineColourId, ink); setColour (juce::ComboBox::textColourId, ink); setColour (juce::ComboBox::arrowColourId, ink);
            setColour (juce::PopupMenu::backgroundColourId, paper); setColour (juce::PopupMenu::textColourId, ink); setColour (juce::PopupMenu::headerTextColourId, faint);
            setColour (juce::PopupMenu::highlightedBackgroundColourId, yellow); setColour (juce::PopupMenu::highlightedTextColourId, ink);
            setColour (juce::TextEditor::backgroundColourId, paper); setColour (juce::TextEditor::textColourId, ink); setColour (juce::TextEditor::outlineColourId, ink); setColour (juce::TextEditor::focusedOutlineColourId, ink);
            setColour (juce::TextEditor::highlightColourId, yellow); setColour (juce::TextEditor::highlightedTextColourId, ink); setColour (juce::CaretComponent::caretColourId, ink);
            setColour (juce::AlertWindow::backgroundColourId, pan); setColour (juce::AlertWindow::textColourId, ink); setColour (juce::AlertWindow::outlineColourId, ink);
            setColour (juce::TooltipWindow::backgroundColourId, ink); setColour (juce::TooltipWindow::textColourId, paper); setColour (juce::TooltipWindow::outlineColourId, ink);
            setColour (juce::Slider::textBoxTextColourId, ink); setColour (juce::Slider::textBoxOutlineColourId, ink); setColour (juce::Slider::textBoxBackgroundColourId, paper);
            setColour (juce::ScrollBar::thumbColourId, ink); setColour (juce::ListBox::backgroundColourId, paper); setColour (juce::ListBox::textColourId, ink); setColour (juce::ListBox::outlineColourId, ink);
            setColour (juce::DirectoryContentsDisplayComponent::textColourId, ink); setColour (juce::DirectoryContentsDisplayComponent::highlightColourId, yellow); setColour (juce::DirectoryContentsDisplayComponent::highlightedTextColourId, ink);
            setColour (juce::FileBrowserComponent::currentPathBoxBackgroundColourId, paper); setColour (juce::FileBrowserComponent::currentPathBoxTextColourId, ink); setColour (juce::FileBrowserComponent::currentPathBoxArrowColourId, ink);
            setColour (juce::FileBrowserComponent::filenameBoxBackgroundColourId, paper); setColour (juce::FileBrowserComponent::filenameBoxTextColourId, ink); setColour (juce::FileChooserDialogBox::titleTextColourId, ink);
            setColour (juce::GroupComponent::textColourId, ink); setColour (juce::HyperlinkButton::textColourId, ink);
        }
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
        {
            if (f.getTypefaceName() == juce::Font::getDefaultSansSerifFontName()) return f.isBold() ? faces().strong : faces().text;
            return LookAndFeel_V4::getTypefaceForFont (f);
        }

        juce::Font getTextButtonFont (juce::TextButton&, int) override { return label (15.0f); }
        juce::Font getComboBoxFont (juce::ComboBox&) override { return label (15.0f); }
        juce::Font getPopupMenuFont() override { return text (15.0f); }
        juce::Font getAlertWindowTitleFont() override { return title (22.0f); }
        juce::Font getAlertWindowMessageFont() override { return text (15.5f); }
        juce::Font getAlertWindowFont() override { return text (12.5f); }
        int getAlertWindowButtonHeight() override { return 34; }
        int getTextButtonWidthToFitText (juce::TextButton& b, int) override { return widthOf (label (15.0f), b.getButtonText()) + 30; }

        void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override
        {
            const auto kind = (Kind) (int) b.getProperties().getWithDefault ("kind", 0);
            const bool isDark = kind == dark || b.getToggleState();
            auto fill = isDark ? ink : kind == golden ? yellow : paper;
            if (over && b.isEnabled()) fill = isDark ? ink.brighter (0.25f) : kind == golden ? yellow.brighter (0.25f) : juce::Colours::white;
            if (down) fill = isDark ? ink.brighter (0.45f) : kind == golden ? yellow.darker (0.12f) : strip;
            const float edge = b.isEnabled() ? 1.0f : 0.35f;
            const auto r = b.getLocalBounds().toFloat().reduced (0.8f);
            juce::Path p;
            p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 5.0f, 5.0f, ! b.isConnectedOnLeft(), ! b.isConnectedOnRight(), ! b.isConnectedOnLeft(), ! b.isConnectedOnRight());
            g.setColour (b.isEnabled() ? fill : pan); g.fillPath (p);
            g.setColour (ink.withAlpha (edge)); g.strokePath (p, juce::PathStrokeType (1.6f));
            if (b.hasKeyboardFocus (false) && b.isEnabled()) { g.setColour (isDark ? yellow : ink); g.drawRoundedRectangle (r.reduced (3.0f), 3.0f, 1.0f); }
        }
        void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
        {
            const bool isDark = (int) b.getProperties().getWithDefault ("kind", 0) == dark || b.getToggleState();
            g.setColour ((isDark && b.isEnabled() ? paper : ink).withAlpha (b.isEnabled() ? 1.0f : 0.4f));
            g.setFont (label (15.0f));
            g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, false);
        }
        void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool) override       // a switch
        {
            const float alpha = b.isEnabled() ? 1.0f : 0.4f;
            const auto s = juce::Rectangle<float> (1.0f, (float) b.getHeight() * 0.5f - 10.0f, 36.0f, 20.0f);
            g.setColour ((b.getToggleState() ? yellow : over ? juce::Colours::white : paper).withMultipliedAlpha (alpha)); g.fillRoundedRectangle (s, 10.0f);
            g.setColour (ink.withAlpha (alpha)); g.drawRoundedRectangle (s, 10.0f, 1.6f);
            g.fillEllipse (b.getToggleState() ? s.getRight() - 15.5f : s.getX() + 3.5f, s.getY() + 4.0f, 12.0f, 12.0f);
            if (b.hasKeyboardFocus (false)) g.drawRoundedRectangle (s.expanded (3.0f), 12.0f, 1.0f);
            g.setFont (text (15.0f));
            g.drawFittedText (b.getButtonText(), b.getLocalBounds().withTrimmedLeft (45), juce::Justification::centredLeft, 1, 0.8f);
        }
        void drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& b) override
        {
            const auto r = juce::Rectangle<float> ((float) w, (float) h).reduced (0.8f);
            g.setColour (b.isMouseOver (true) && b.isEnabled() ? juce::Colours::white : paper); g.fillRoundedRectangle (r, 5.0f);
            g.setColour (ink.withAlpha (b.isEnabled() ? 1.0f : 0.35f)); g.drawRoundedRectangle (r, 5.0f, 1.6f);
            juce::Path a; const float x = (float) w - 19.0f, y = (float) h * 0.5f; a.addTriangle (x - 6, y - 3.5f, x + 6, y - 3.5f, x, y + 4.5f); g.fillPath (a);
        }
        void positionComboBoxText (juce::ComboBox& b, juce::Label& l) override { l.setBounds (7, 1, b.getWidth() - 38, b.getHeight() - 2); l.setFont (getComboBoxFont (b)); }

        void drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int w, int h, const juce::PopupMenu::Options&) override
        { g.fillAll (paper); g.setColour (ink); g.drawRect (0, 0, w, h, 2); }
        void drawAlertBox (juce::Graphics& g, juce::AlertWindow& a, const juce::Rectangle<int>& area, juce::TextLayout& l) override
        {
            g.fillAll (pan); g.setColour (ink); g.drawRect (a.getLocalBounds(), 2);
            l.draw (g, area.toFloat());
        }
        void drawTooltip (juce::Graphics& g, const juce::String& s, int w, int h) override
        {
            g.fillAll (ink);
            tip (s).draw (g, juce::Rectangle<float> ((float) w, (float) h).reduced (9.0f, 6.0f));
        }
        juce::Rectangle<int> getTooltipBounds (const juce::String& s, juce::Point<int> at, juce::Rectangle<int> area) override
        {
            const auto l = tip (s);
            const int w = (int) std::ceil (l.getWidth()) + 19, h = (int) std::ceil (l.getHeight()) + 13;
            return juce::Rectangle<int> (at.x > area.getCentreX() ? at.x - (w + 12) : at.x + 20, at.y > area.getCentreY() ? at.y - (h + 6) : at.y + 14, w, h).constrainedWithin (area);
        }
        void drawCallOutBoxBackground (juce::CallOutBox&, juce::Graphics& g, const juce::Path& p, juce::Image&) override
        { g.setColour (pan); g.fillPath (p); g.setColour (ink); g.strokePath (p, juce::PathStrokeType (2.0f)); }
        int getCallOutBoxBorderSize (const juce::CallOutBox&) override { return 16; }

        void drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider&) override
        {
            const float cy = (float) y + (float) h * 0.5f;
            g.setColour (ink); g.fillRect ((float) x, cy - 1.0f, (float) w, 2.0f);
            for (int i = 0; i <= 12; ++i) { const float tx = (float) x + (float) w * (float) i / 12.0f; g.fillRect (tx - 0.6f, cy + 9.0f, 1.2f, i % 6 == 0 ? 7.0f : 4.0f); }
            g.setColour (yellow); g.fillEllipse (pos - 9.0f, cy - 9.0f, 18.0f, 18.0f); g.setColour (ink); g.drawEllipse (pos - 9.0f, cy - 9.0f, 18.0f, 18.0f, 2.0f);
        }

    private:
        static juce::TextLayout tip (const juce::String& s)
        {
            juce::AttributedString a; a.setJustification (juce::Justification::centredLeft); a.append (s, text (14.0f), paper);
            juce::TextLayout l; l.createLayoutWithBalancedLineLengths (a, 340.0f); return l;
        }
    };

    // a button with a drawn sign instead of a word
    class SignButton : public juce::Button
    {
    public:
        enum Sign { top, start, halt };
        SignButton (const juce::String& name, Sign s) : juce::Button (name), sign (s) { setTitle (name); }
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            getLookAndFeel().drawButtonBackground (g, *this, {}, over, down);
            const auto c = getLocalBounds().toFloat().getCentre();
            juce::Path p;
            if (sign == start)     p.addTriangle (c.x - 7, c.y - 9, c.x - 7, c.y + 9, c.x + 9, c.y);
            else if (sign == halt) p.addRectangle (c.x - 7, c.y - 7, 14, 14);
            else { p.addRectangle (c.x - 9, c.y - 8, 2.5f, 16); p.addTriangle (c.x + 8, c.y - 8, c.x + 8, c.y + 8, c.x - 5, c.y); }
            g.setColour (ink.withAlpha (isEnabled() ? 1.0f : 0.4f)); g.fillPath (p);
        }
    private:
        Sign sign;
    };
}
}
