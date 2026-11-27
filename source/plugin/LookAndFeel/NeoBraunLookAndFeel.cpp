#include "NeoBraunLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {
constexpr float kCornerRadius = 3.0f;
} // namespace

// ============================================================================
// Construction & Palette Setup
// ============================================================================
NeoBraunLookAndFeel::NeoBraunLookAndFeel() {
    applyNeoBraunPalette();
}

void NeoBraunLookAndFeel::applyNeoBraunPalette() {
    // Custom Neo-Braun tokens
    setColour(NeoBraunColours::chassisColourId,       NeoBraunColours::chassis());
    setColour(NeoBraunColours::panelColourId,         NeoBraunColours::panel());
    setColour(NeoBraunColours::panelInsetColourId,    NeoBraunColours::panelInset());
    setColour(NeoBraunColours::bezelColourId,         NeoBraunColours::bezel());
    setColour(NeoBraunColours::borderColourId,        NeoBraunColours::border());
    setColour(NeoBraunColours::borderStrongColourId,  NeoBraunColours::borderStrong());
    setColour(NeoBraunColours::borderSubtleColourId,  NeoBraunColours::borderSubtle());
    setColour(NeoBraunColours::textPrimaryColourId,   NeoBraunColours::textPrimary());
    setColour(NeoBraunColours::textSecondaryColourId, NeoBraunColours::textSecondary());
    setColour(NeoBraunColours::textDimColourId,       NeoBraunColours::textDim());
    setColour(NeoBraunColours::knobCapTopColourId,    juce::Colour(NeoBraunColours::kKnobCapTop));
    setColour(NeoBraunColours::knobCapBottomColourId, juce::Colour(NeoBraunColours::kKnobCapBottom));
    setColour(NeoBraunColours::knobBorderColourId,    juce::Colour(NeoBraunColours::kKnobBorder));
    setColour(NeoBraunColours::knobIndicatorColourId, juce::Colour(NeoBraunColours::kKnobIndicator));
    setColour(NeoBraunColours::knobTrackColourId,     juce::Colour(NeoBraunColours::kKnobTrack));
    setColour(NeoBraunColours::knobFillColourId,      NeoBraunColours::orange());
    setColour(NeoBraunColours::braunOrangeColourId,   NeoBraunColours::orange());
    setColour(NeoBraunColours::emeraldColourId,       NeoBraunColours::emerald());
    setColour(NeoBraunColours::amberColourId,         NeoBraunColours::amber());
    setColour(NeoBraunColours::cyanColourId,          NeoBraunColours::cyan());
    setColour(NeoBraunColours::recordRedColourId,     NeoBraunColours::recordRed());

    // Standard JUCE component palette mappings
    setColour(juce::ResizableWindow::backgroundColourId, NeoBraunColours::chassis());
    setColour(juce::Label::textColourId,                 NeoBraunColours::textPrimary());
    setColour(juce::Label::backgroundColourId,           juce::Colours::transparentBlack);

    setColour(juce::Slider::backgroundColourId,          juce::Colour(NeoBraunColours::kKnobTrack));
    setColour(juce::Slider::thumbColourId,               NeoBraunColours::orange());
    setColour(juce::Slider::trackColourId,               NeoBraunColours::orange());
    setColour(juce::Slider::rotarySliderFillColourId,    NeoBraunColours::orange());
    setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(NeoBraunColours::kKnobTrack));
    setColour(juce::Slider::textBoxTextColourId,         NeoBraunColours::textPrimary());
    setColour(juce::Slider::textBoxBackgroundColourId,   NeoBraunColours::panelInset());
    setColour(juce::Slider::textBoxOutlineColourId,      NeoBraunColours::border());
    setColour(juce::Slider::textBoxHighlightColourId,    NeoBraunColours::orange().withAlpha(0.35f));

    setColour(juce::TextButton::buttonColourId,          NeoBraunColours::panelElevated());
    setColour(juce::TextButton::buttonOnColourId,        NeoBraunColours::orange());
    setColour(juce::TextButton::textColourOffId,         NeoBraunColours::textPrimary());
    setColour(juce::TextButton::textColourOnId,          juce::Colours::white);

    setColour(juce::ToggleButton::textColourId,          NeoBraunColours::textPrimary());
    setColour(juce::ToggleButton::tickColourId,          NeoBraunColours::emerald());
    setColour(juce::ToggleButton::tickDisabledColourId,  NeoBraunColours::textDim());

    setColour(juce::ComboBox::backgroundColourId,        NeoBraunColours::panelInset());
    setColour(juce::ComboBox::textColourId,              NeoBraunColours::textPrimary());
    setColour(juce::ComboBox::outlineColourId,           NeoBraunColours::border());
    setColour(juce::ComboBox::arrowColourId,             NeoBraunColours::textDim());
    setColour(juce::ComboBox::focusedOutlineColourId,    NeoBraunColours::orange());

    setColour(juce::PopupMenu::backgroundColourId,            NeoBraunColours::panel());
    setColour(juce::PopupMenu::textColourId,                  NeoBraunColours::textPrimary());
    setColour(juce::PopupMenu::headerTextColourId,            NeoBraunColours::orange());
    setColour(juce::PopupMenu::highlightedBackgroundColourId, NeoBraunColours::panelInset());
    setColour(juce::PopupMenu::highlightedTextColourId,       NeoBraunColours::orange());

    setColour(juce::GroupComponent::outlineColourId,     NeoBraunColours::border());
    setColour(juce::GroupComponent::textColourId,        NeoBraunColours::textPrimary());

    setColour(juce::TabbedComponent::backgroundColourId, NeoBraunColours::panel());
    setColour(juce::TabbedComponent::outlineColourId,    NeoBraunColours::border());
    setColour(juce::TabbedButtonBar::tabOutlineColourId, NeoBraunColours::border());
    setColour(juce::TabbedButtonBar::tabTextColourId,    NeoBraunColours::textDim());
    setColour(juce::TabbedButtonBar::frontOutlineColourId, NeoBraunColours::orange());
    setColour(juce::TabbedButtonBar::frontTextColourId,  NeoBraunColours::textPrimary());
}

NeoBraunLookAndFeel::KnobTier NeoBraunLookAndFeel::getKnobTierForBounds(int width, int height) noexcept {
    const int minDim = juce::jmin(width, height);
    if (minDim >= 58) return KnobTier::Macro;
    if (minDim >= 44) return KnobTier::Standard;
    return KnobTier::Compact;
}

// ============================================================================
// Reusable Hardware Deck Card & LED Helpers
// ============================================================================
void NeoBraunLookAndFeel::drawDeckCard(juce::Graphics& g,
                                       juce::Rectangle<float> bounds,
                                       const juce::String& deckNumber,
                                       const juce::String& title,
                                       juce::Colour accentColour) {
    if (bounds.isEmpty()) return;

    // Machined vertical gradient panel body (#1B1E24 -> #16181D)
    juce::ColourGradient cardGrad(
        juce::Colour(0xFF1B1E24u), bounds.getX(), bounds.getY(),
        juce::Colour(0xFF16181Du), bounds.getX(), bounds.getBottom(),
        false);
    g.setGradientFill(cardGrad);
    g.fillRoundedRectangle(bounds, kCornerRadius);

    // Hairline perimeter border (#2A2D34)
    g.setColour(NeoBraunColours::border());
    g.drawRoundedRectangle(bounds.reduced(0.5f), kCornerRadius, 1.0f);

    // Subtle machined top-edge highlight
    g.setColour(juce::Colour(NeoBraunColours::kBorderTopLit));
    g.drawHorizontalLine(static_cast<int>(bounds.getY()) + 1,
                         bounds.getX() + 2.0f,
                         bounds.getRight() - 2.0f);

    // Header band (22 px)
    auto headerArea = bounds.withHeight(22.0f).reduced(8.0f, 0.0f);
    float cursorX = headerArea.getX();

    if (deckNumber.isNotEmpty()) {
        const juce::Font numFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.setFont(numFont);
        g.setColour(accentColour);
        const float numW = std::max(22.0f, static_cast<float>(deckNumber.length()) * 7.0f + 4.0f);
        g.drawFittedText(deckNumber,
                         juce::Rectangle<float>(cursorX, headerArea.getY(), numW, headerArea.getHeight()).toNearestInt(),
                         juce::Justification::centredLeft, 1);
        cursorX += numW + 2.0f;
    }

    if (title.isNotEmpty()) {
        g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
        g.setColour(NeoBraunColours::textPrimary());
        g.drawFittedText(title.toUpperCase(),
                         juce::Rectangle<float>(cursorX, headerArea.getY(),
                                                std::max(0.0f, headerArea.getRight() - cursorX),
                                                headerArea.getHeight()).toNearestInt(),
                         juce::Justification::centredLeft, 1);
    }

    // Crisp horizontal divider beneath card header
    g.setColour(NeoBraunColours::borderSubtle());
    g.drawHorizontalLine(static_cast<int>(bounds.getY() + 22.0f),
                         bounds.getX() + 7.0f,
                         bounds.getRight() - 7.0f);
}

void NeoBraunLookAndFeel::drawLedIndicator(juce::Graphics& g,
                                           juce::Point<float> centre,
                                           float radius,
                                           bool isActive,
                                           juce::Colour activeColour) {
    auto ledRect = juce::Rectangle<float>(centre.x - radius, centre.y - radius,
                                          radius * 2.0f, radius * 2.0f);
    if (isActive) {
        g.setColour(activeColour.withAlpha(0.35f));
        g.fillEllipse(ledRect.expanded(radius * 0.75f));

        g.setColour(activeColour);
        g.fillEllipse(ledRect);

        g.setColour(juce::Colours::white.withAlpha(0.65f));
        g.fillEllipse(ledRect.reduced(radius * 0.45f).translated(-radius * 0.15f, -radius * 0.15f));
    } else {
        g.setColour(juce::Colour(0xFF383C46u));
        g.fillEllipse(ledRect);
        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.drawEllipse(ledRect, 0.75f);
    }
}

// ============================================================================
// Precision Rotary Slider (Matching HxKnob SVG Aesthetic + Live Mod Halo)
// ============================================================================
void NeoBraunLookAndFeel::drawRotarySlider(juce::Graphics& g,
                                           int x, int y, int width, int height,
                                           float sliderPosProportional,
                                           float rotaryStartAngle,
                                           float rotaryEndAngle,
                                           juce::Slider& slider) {
    const auto bounds = juce::Rectangle<int>(x, y, width, height).toFloat().reduced(2.0f);
    const auto centre = bounds.getCentre();
    const float diameter = juce::jmin(bounds.getWidth(), bounds.getHeight());
    const float radius = diameter * 0.5f;

    const auto tier = getKnobTierForBounds(width, height);
    const float strokeW = (tier == KnobTier::Macro) ? 4.2f : (tier == KnobTier::Standard) ? 3.5f : 2.8f;
    const float capInset = (tier == KnobTier::Macro) ? 8.5f : (tier == KnobTier::Standard) ? 7.0f : 5.8f;

    const float trackRadius = radius - strokeW * 0.5f - 1.5f;
    if (trackRadius <= 2.0f) return;

    const float pos = std::clamp(sliderPosProportional, 0.0f, 1.0f);
    const float currentAngle = rotaryStartAngle + pos * (rotaryEndAngle - rotaryStartAngle);

    // Optional custom fill colour per slider (falls back to Braun Signal Orange)
    const juce::Colour accentFill = slider.isColourSpecified(juce::Slider::rotarySliderFillColourId)
                                        ? slider.findColour(juce::Slider::rotarySliderFillColourId)
                                        : findColour(NeoBraunColours::knobFillColourId);

    // 1. Quiescent track arc
    juce::Path trackPath;
    trackPath.addCentredArc(centre.x, centre.y, trackRadius, trackRadius,
                            0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour(findColour(NeoBraunColours::knobTrackColourId));
    g.strokePath(trackPath, juce::PathStrokeType(strokeW,
                                                 juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));

    // 2. Active parameter arc (supports bipolar when slider minimum < 0 < maximum)
    const bool isBipolar = (slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0);
    const float arcOriginAngle = isBipolar
                                     ? (rotaryStartAngle + 0.5f * (rotaryEndAngle - rotaryStartAngle))
                                     : rotaryStartAngle;

    if (std::abs(currentAngle - arcOriginAngle) > 0.01f) {
        juce::Path fillPath;
        const float a0 = std::min(arcOriginAngle, currentAngle);
        const float a1 = std::max(arcOriginAngle, currentAngle);
        fillPath.addCentredArc(centre.x, centre.y, trackRadius, trackRadius,
                               0.0f, a0, a1, true);
        g.setColour(slider.isEnabled() ? accentFill : NeoBraunColours::textDim());
        g.strokePath(fillPath, juce::PathStrokeType(strokeW,
                                                    juce::PathStrokeType::curved,
                                                    juce::PathStrokeType::rounded));
    }

    // 3. Optional live modulation halo arc via component property "hx64ModOffset" [-1..+1]
    if (slider.getProperties().contains("hx64ModOffset")) {
        const float modDelta = static_cast<float>(slider.getProperties()["hx64ModOffset"]);
        if (std::abs(modDelta) > 0.008f) {
            const float modPos = std::clamp(pos + modDelta, 0.0f, 1.0f);
            const float modAngle = rotaryStartAngle + modPos * (rotaryEndAngle - rotaryStartAngle);
            const float haloRadius = trackRadius + strokeW * 0.65f + 0.8f;
            juce::Path modPath;
            modPath.addCentredArc(centre.x, centre.y, haloRadius, haloRadius,
                                  0.0f, std::min(currentAngle, modAngle),
                                  std::max(currentAngle, modAngle), true);
            g.setColour(findColour(NeoBraunColours::emeraldColourId).withAlpha(0.90f));
            g.strokePath(modPath, juce::PathStrokeType(2.0f,
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
        }
    }

    // 4. Machined dark-anodized rotary cap
    const float capRadius = radius - capInset;
    if (capRadius <= 2.5f) return;

    const auto capBounds = juce::Rectangle<float>(centre.x - capRadius, centre.y - capRadius,
                                                  capRadius * 2.0f, capRadius * 2.0f);

    // Subtle elevation drop shadow
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillEllipse(capBounds.translated(0.0f, 2.0f));

    // Radial machined cap gradient
    juce::ColourGradient capGrad(
        findColour(NeoBraunColours::knobCapTopColourId),
        centre.x - capRadius * 0.30f, centre.y - capRadius * 0.36f,
        findColour(NeoBraunColours::knobCapBottomColourId),
        centre.x + capRadius * 0.40f, centre.y + capRadius * 0.45f,
        true);
    g.setGradientFill(capGrad);
    g.fillEllipse(capBounds);

    // Perimeter machined bezel ring
    g.setColour(slider.isMouseOverOrDragging()
                    ? NeoBraunColours::borderStrong()
                    : findColour(NeoBraunColours::knobBorderColourId));
    g.drawEllipse(capBounds, (tier == KnobTier::Macro) ? 1.3f : 1.0f);

    // Subtle top specular highlight arc
    juce::Path topSpec;
    topSpec.addCentredArc(centre.x, centre.y, capRadius - 0.7f, capRadius - 0.7f,
                          0.0f, -juce::MathConstants<float>::pi * 0.72f,
                          juce::MathConstants<float>::pi * 0.22f, true);
    g.setColour(juce::Colours::white.withAlpha(0.11f));
    g.strokePath(topSpec, juce::PathStrokeType(0.8f));

    // 5. Milled indicator notch
    const float notchLen = (tier == KnobTier::Macro) ? 10.0f : (tier == KnobTier::Standard) ? 7.5f : 5.5f;
    const float notchW = (tier == KnobTier::Macro) ? 2.3f : 1.8f;
    const float notchMargin = 2.8f;

    juce::Path notch;
    notch.startNewSubPath(centre.x, centre.y - capRadius + notchMargin);
    notch.lineTo(centre.x, centre.y - capRadius + notchMargin + notchLen);

    const bool useAccentNotch = (tier == KnobTier::Macro) || slider.isMouseOverOrDragging();
    g.setColour(useAccentNotch ? accentFill : findColour(NeoBraunColours::knobIndicatorColourId));
    g.strokePath(notch,
                 juce::PathStrokeType(notchW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                 juce::AffineTransform::rotation(currentAngle, centre.x, centre.y));
}

// ============================================================================
// Linear Slider
// ============================================================================
void NeoBraunLookAndFeel::drawLinearSlider(juce::Graphics& g,
                                           int x, int y, int width, int height,
                                           float sliderPos,
                                           float minSliderPos,
                                           float maxSliderPos,
                                           juce::Slider::SliderStyle style,
                                           juce::Slider& slider) {
    juce::ignoreUnused(minSliderPos, maxSliderPos);

    const auto bounds = juce::Rectangle<int>(x, y, width, height).toFloat();
    const bool isVertical = (style == juce::Slider::LinearVertical || style == juce::Slider::LinearBarVertical);

    const juce::Colour accent = slider.isColourSpecified(juce::Slider::trackColourId)
                                    ? slider.findColour(juce::Slider::trackColourId)
                                    : findColour(NeoBraunColours::braunOrangeColourId);

    if (isVertical) {
        const float trackW = 4.0f;
        const float trackX = bounds.getCentreX() - trackW * 0.5f;
        g.setColour(findColour(NeoBraunColours::knobTrackColourId));
        g.fillRoundedRectangle(trackX, bounds.getY(), trackW, bounds.getHeight(), 2.0f);

        const float fillH = std::max(0.0f, bounds.getBottom() - sliderPos);
        if (fillH > 0.5f) {
            g.setColour(accent);
            g.fillRoundedRectangle(trackX, sliderPos, trackW, fillH, 2.0f);
        }

        const auto thumb = juce::Rectangle<float>(bounds.getX() + 2.0f, sliderPos - 5.0f,
                                                  bounds.getWidth() - 4.0f, 10.0f);
        g.setColour(findColour(NeoBraunColours::knobCapTopColourId));
        g.fillRoundedRectangle(thumb, 2.0f);
        g.setColour(slider.isMouseOverOrDragging() ? accent : NeoBraunColours::borderStrong());
        g.drawRoundedRectangle(thumb, 2.0f, 1.0f);
    } else {
        const float trackH = 4.0f;
        const float trackY = bounds.getCentreY() - trackH * 0.5f;
        g.setColour(findColour(NeoBraunColours::knobTrackColourId));
        g.fillRoundedRectangle(bounds.getX(), trackY, bounds.getWidth(), trackH, 2.0f);

        const float fillW = std::max(0.0f, sliderPos - bounds.getX());
        if (fillW > 0.5f) {
            g.setColour(accent);
            g.fillRoundedRectangle(bounds.getX(), trackY, fillW, trackH, 2.0f);
        }

        const float thumbW = 10.0f;
        const auto thumb = juce::Rectangle<float>(sliderPos - thumbW * 0.5f, bounds.getY() + 2.0f,
                                                  thumbW, std::max(8.0f, bounds.getHeight() - 4.0f));
        g.setColour(findColour(NeoBraunColours::knobCapTopColourId));
        g.fillRoundedRectangle(thumb, 2.0f);
        g.setColour(slider.isMouseOverOrDragging() ? accent : NeoBraunColours::borderStrong());
        g.drawRoundedRectangle(thumb, 2.0f, 1.0f);

        g.setColour(slider.isMouseOverOrDragging() ? accent : NeoBraunColours::textPrimary());
        g.fillRect(sliderPos - 0.75f, thumb.getY() + 3.0f, 1.5f, std::max(2.0f, thumb.getHeight() - 6.0f));
    }
}

// ============================================================================
// Toggle Button & Hardware LED Tick Box
// ============================================================================
void NeoBraunLookAndFeel::drawToggleButton(juce::Graphics& g,
                                           juce::ToggleButton& button,
                                           bool shouldDrawButtonAsHighlighted,
                                           bool shouldDrawButtonAsDown) {
    const auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool toggled = button.getToggleState();

    // Machined pill body matching WebView2 .hx-btn-toggle
    const juce::Colour bg = toggled
                                ? NeoBraunColours::emerald().withAlpha(0.09f)
                                : (shouldDrawButtonAsHighlighted ? NeoBraunColours::panelElevated()
                                                                 : NeoBraunColours::panelInset());
    const juce::Colour outline = toggled
                                     ? NeoBraunColours::emerald().withAlpha(0.55f)
                                     : (shouldDrawButtonAsHighlighted ? NeoBraunColours::borderStrong()
                                                                      : NeoBraunColours::border());

    g.setColour(bg);
    g.fillRoundedRectangle(bounds, kCornerRadius);
    g.setColour(outline);
    g.drawRoundedRectangle(bounds, kCornerRadius, 1.0f);

    // Status LED on left
    const float ledR = 3.2f;
    const float ledX = bounds.getX() + 10.0f;
    const float ledY = bounds.getCentreY();
    const juce::Colour ledColour = button.isColourSpecified(juce::ToggleButton::tickColourId)
                                       ? button.findColour(juce::ToggleButton::tickColourId)
                                       : NeoBraunColours::emerald();

    drawLedIndicator(g, { ledX, ledY }, ledR, toggled || shouldDrawButtonAsDown, ledColour);

    // Uppercase label text
    const auto textArea = bounds.withTrimmedLeft(18.0f).withTrimmedRight(6.0f);
    g.setColour(toggled ? NeoBraunColours::textPrimary() : NeoBraunColours::textDim());
    g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
    g.drawFittedText(button.getButtonText().toUpperCase(),
                     textArea.toNearestInt(),
                     juce::Justification::centredLeft, 1);
}

void NeoBraunLookAndFeel::drawTickBox(juce::Graphics& g,
                                      juce::Component&,
                                      float x, float y, float w, float h,
                                      bool ticked,
                                      bool isEnabled,
                                      bool shouldDrawButtonAsHighlighted,
                                      bool shouldDrawButtonAsDown) {
    juce::ignoreUnused(shouldDrawButtonAsDown);
    const auto box = juce::Rectangle<float>(x, y, w, h);

    g.setColour(NeoBraunColours::panelInset());
    g.fillRoundedRectangle(box, kCornerRadius);

    g.setColour(shouldDrawButtonAsHighlighted ? NeoBraunColours::borderStrong() : NeoBraunColours::border());
    g.drawRoundedRectangle(box, kCornerRadius, 1.0f);

    const float ledR = juce::jmin(w, h) * 0.27f;
    drawLedIndicator(g, box.getCentre(), ledR, ticked && isEnabled, NeoBraunColours::emerald());
}

// ============================================================================
// Machined Pushbuttons
// ============================================================================
void NeoBraunLookAndFeel::drawButtonBackground(juce::Graphics& g,
                                               juce::Button& button,
                                               const juce::Colour& backgroundColour,
                                               bool shouldDrawButtonAsHighlighted,
                                               bool shouldDrawButtonAsDown) {
    juce::ignoreUnused(backgroundColour);

    const auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool isActive = button.getToggleState() || shouldDrawButtonAsDown;

    if (isActive) {
        const juce::Colour onCol = button.isColourSpecified(juce::TextButton::buttonOnColourId)
                                       ? button.findColour(juce::TextButton::buttonOnColourId)
                                       : NeoBraunColours::orange();
        juce::ColourGradient grad(onCol.brighter(0.08f), bounds.getX(), bounds.getY(),
                                  onCol.darker(0.10f), bounds.getX(), bounds.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(bounds, kCornerRadius);

        g.setColour(onCol.brighter(0.28f));
        g.drawRoundedRectangle(bounds, kCornerRadius, 1.0f);
    } else {
        const juce::Colour topCol = shouldDrawButtonAsHighlighted ? juce::Colour(0xFF2A2E38u)
                                                                  : juce::Colour(0xFF23262Eu);
        const juce::Colour botCol = shouldDrawButtonAsHighlighted ? juce::Colour(0xFF20232Bu)
                                                                  : juce::Colour(0xFF1A1D23u);
        juce::ColourGradient grad(topCol, bounds.getX(), bounds.getY(),
                                  botCol, bounds.getX(), bounds.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(bounds, kCornerRadius);

        g.setColour(shouldDrawButtonAsHighlighted ? NeoBraunColours::textSecondary()
                                                  : NeoBraunColours::borderStrong());
        g.drawRoundedRectangle(bounds, kCornerRadius, 1.0f);
    }
}

void NeoBraunLookAndFeel::drawButtonText(juce::Graphics& g,
                                         juce::TextButton& button,
                                         bool shouldDrawButtonAsHighlighted,
                                         bool shouldDrawButtonAsDown) {
    juce::ignoreUnused(shouldDrawButtonAsHighlighted);

    const bool isActive = button.getToggleState() || shouldDrawButtonAsDown;
    const juce::Colour textCol = isActive
                                     ? juce::Colours::white
                                     : (button.isEnabled() ? NeoBraunColours::textPrimary()
                                                           : NeoBraunColours::textDim());
    g.setColour(textCol);
    g.setFont(getTextButtonFont(button, button.getHeight()));
    g.drawFittedText(button.getButtonText(),
                     button.getLocalBounds().reduced(4, 0),
                     juce::Justification::centred, 1);
}

// ============================================================================
// ComboBox & PopupMenu
// ============================================================================
void NeoBraunLookAndFeel::drawComboBox(juce::Graphics& g,
                                       int width, int height,
                                       bool isButtonDown,
                                       int buttonX, int buttonY, int buttonW, int buttonH,
                                       juce::ComboBox& box) {
    juce::ignoreUnused(buttonX, buttonY, buttonW, buttonH);

    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width),
                                               static_cast<float>(height)).reduced(0.5f);

    g.setColour(NeoBraunColours::panelInset());
    g.fillRoundedRectangle(bounds, kCornerRadius);

    const bool focused = isButtonDown || box.hasKeyboardFocus(true) || box.isMouseOver();
    g.setColour(focused ? NeoBraunColours::orange() : NeoBraunColours::border());
    g.drawRoundedRectangle(bounds, kCornerRadius, 1.0f);

    // Crisp minimalist chevron on right
    juce::Path chevron;
    const float cx = static_cast<float>(width) - 11.0f;
    const float cy = static_cast<float>(height) * 0.5f;
    chevron.startNewSubPath(cx - 3.5f, cy - 1.5f);
    chevron.lineTo(cx, cy + 2.0f);
    chevron.lineTo(cx + 3.5f, cy - 1.5f);

    g.setColour(focused ? NeoBraunColours::orange() : NeoBraunColours::textDim());
    g.strokePath(chevron, juce::PathStrokeType(1.4f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}

void NeoBraunLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height) {
    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width),
                                               static_cast<float>(height));
    g.setColour(NeoBraunColours::panel());
    g.fillRoundedRectangle(bounds, kCornerRadius);

    g.setColour(NeoBraunColours::borderStrong());
    g.drawRoundedRectangle(bounds.reduced(0.5f), kCornerRadius, 1.0f);
}

void NeoBraunLookAndFeel::drawPopupMenuItem(juce::Graphics& g,
                                            const juce::Rectangle<int>& area,
                                            bool isSeparator,
                                            bool isActive,
                                            bool isHighlighted,
                                            bool isTicked,
                                            bool hasSubMenu,
                                            const juce::String& text,
                                            const juce::String& shortcutKeyText,
                                            const juce::Drawable* icon,
                                            const juce::Colour* textColour) {
    juce::ignoreUnused(icon);

    if (isSeparator) {
        auto r = area.reduced(6, 0);
        g.setColour(NeoBraunColours::border());
        g.fillRect(r.withHeight(1).withY(r.getCentreY()));
        return;
    }

    const auto itemBounds = area.toFloat();
    if (isHighlighted && isActive) {
        g.setColour(NeoBraunColours::panelInset());
        g.fillRoundedRectangle(itemBounds.reduced(2.0f, 1.0f), 2.0f);
    }

    juce::Colour fg = isHighlighted ? NeoBraunColours::orange() : NeoBraunColours::textPrimary();
    if (!isActive) fg = NeoBraunColours::textDim();
    if (textColour != nullptr) fg = *textColour;

    int leftPad = 12;
    if (isTicked) {
        drawLedIndicator(g, { static_cast<float>(area.getX()) + 7.5f, static_cast<float>(area.getCentreY()) },
                         2.8f, true, NeoBraunColours::orange());
        leftPad = 17;
    }

    g.setColour(fg);
    g.setFont(getPopupMenuFont());
    g.drawFittedText(text, area.withTrimmedLeft(leftPad).withTrimmedRight(10),
                     juce::Justification::centredLeft, 1);

    if (shortcutKeyText.isNotEmpty()) {
        g.setColour(NeoBraunColours::textDim());
        g.setFont(juce::Font(juce::FontOptions(9.5f)));
        g.drawFittedText(shortcutKeyText, area.reduced(10, 0), juce::Justification::centredRight, 1);
    }

    if (hasSubMenu) {
        juce::Path arrow;
        const float ax = static_cast<float>(area.getRight()) - 9.0f;
        const float ay = static_cast<float>(area.getCentreY());
        arrow.startNewSubPath(ax - 3.5f, ay - 3.5f);
        arrow.lineTo(ax, ay);
        arrow.lineTo(ax - 3.5f, ay + 3.5f);
        g.setColour(fg);
        g.strokePath(arrow, juce::PathStrokeType(1.3f));
    }
}

// ============================================================================
// Labels, Group Cards & Tabbed Deck Strip
// ============================================================================
void NeoBraunLookAndFeel::drawLabel(juce::Graphics& g, juce::Label& label) {
    g.fillAll(label.findColour(juce::Label::backgroundColourId));

    if (!label.isBeingEdited()) {
        const float alpha = label.isEnabled() ? 1.0f : 0.48f;
        auto font = getLabelFont(label);
        auto textColour = label.findColour(juce::Label::textColourId);

        if (auto* box = dynamic_cast<juce::ComboBox*>(label.getParentComponent())) {
            textColour = box->findColour(juce::ComboBox::textColourId);
            font = getComboBoxFont(*box);
        }

        g.setColour(textColour.withMultipliedAlpha(alpha));
        g.setFont(font);

        const auto textArea = getLabelBorderSize(label).subtractedFrom(label.getLocalBounds());
        g.drawFittedText(label.getText(),
                         textArea,
                         label.getJustificationType(),
                         juce::jmax(1, static_cast<int>(static_cast<float>(textArea.getHeight()) / std::max(1.0f, font.getHeight()))),
                         label.getMinimumHorizontalScale());
    }
}

void NeoBraunLookAndFeel::drawGroupComponentOutline(juce::Graphics& g,
                                                    int width, int height,
                                                    const juce::String& text,
                                                    const juce::Justification& position,
                                                    juce::GroupComponent& group) {
    juce::ignoreUnused(position);

    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width),
                                               static_cast<float>(height)).reduced(0.5f);
    const juce::String deckNum = group.getProperties().getWithDefault("hx64DeckNum", "").toString();
    drawDeckCard(g, bounds, deckNum, text, NeoBraunColours::orange());
}

void NeoBraunLookAndFeel::drawTabbedButtonBarBackground(juce::TabbedButtonBar& bar, juce::Graphics& g) {
    g.fillAll(juce::Colour(0xFF15171Cu));
    g.setColour(NeoBraunColours::border());
    g.drawHorizontalLine(bar.getHeight() - 1, 0.0f, static_cast<float>(bar.getWidth()));
}

void NeoBraunLookAndFeel::drawTabButton(juce::TabBarButton& button,
                                        juce::Graphics& g,
                                        bool isMouseOver,
                                        bool isMouseDown) {
    juce::ignoreUnused(isMouseDown);

    const auto area = button.getActiveArea().toFloat();
    const bool isFront = button.isFrontTab();

    if (isFront) {
        g.setColour(NeoBraunColours::panel());
        g.fillRect(area);
        g.setColour(NeoBraunColours::orange());
        g.fillRect(area.getX(), area.getBottom() - 2.0f, area.getWidth(), 2.0f);
    } else if (isMouseOver) {
        g.setColour(juce::Colours::white.withAlpha(0.03f));
        g.fillRect(area);
    }

    g.setColour(NeoBraunColours::border());
    g.drawVerticalLine(static_cast<int>(area.getRight()) - 1, area.getY(), area.getBottom());

    g.setColour(isFront ? NeoBraunColours::textPrimary()
                        : (isMouseOver ? NeoBraunColours::textSecondary() : NeoBraunColours::textDim()));
    g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
    g.drawFittedText(button.getButtonText().toUpperCase(),
                     area.reduced(8.0f, 0.0f).toNearestInt(),
                     juce::Justification::centred, 1);
}

int NeoBraunLookAndFeel::getTabButtonBestWidth(juce::TabBarButton& button, int tabDepth) {
    juce::ignoreUnused(tabDepth);
    return juce::jmax(108, button.getButtonText().length() * 8 + 28);
}

// ============================================================================
// Technical Typography (DIN / Geometric Bold)
// ============================================================================
juce::Font NeoBraunLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight) {
    return juce::Font(juce::FontOptions(juce::jmin(10.5f, static_cast<float>(buttonHeight) * 0.52f),
                                        juce::Font::bold));
}

juce::Font NeoBraunLookAndFeel::getLabelFont(juce::Label& label) {
    const float h = label.getFont().getHeight();
    return juce::Font(juce::FontOptions(h > 1.0f ? h : 10.0f, juce::Font::bold));
}

juce::Font NeoBraunLookAndFeel::getComboBoxFont(juce::ComboBox&) {
    return juce::Font(juce::FontOptions(10.0f, juce::Font::bold));
}

juce::Font NeoBraunLookAndFeel::getPopupMenuFont() {
    return juce::Font(juce::FontOptions(10.5f, juce::Font::bold));
}

} // namespace braun::hx64
