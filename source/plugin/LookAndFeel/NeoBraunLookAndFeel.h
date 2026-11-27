#pragma once

#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>

namespace braun::hx64 {

// ============================================================================
// NeoBraunColours — Neo-Braun Electronic Lab Dark Palette
// Exact token parity with ui/css/style.css (#111215, #191B20, #2A2D34,
// #ECEBE4, #8C8F99, #EE592B, #24FF6A, #FFB000).
// ============================================================================
struct NeoBraunColours {
    enum ColourIds {
        chassisColourId       = 0x6400100,
        panelColourId         = 0x6400101,
        panelInsetColourId    = 0x6400102,
        bezelColourId         = 0x6400103,
        borderColourId        = 0x6400104,
        borderStrongColourId  = 0x6400105,
        borderSubtleColourId  = 0x6400106,
        textPrimaryColourId   = 0x6400107,
        textSecondaryColourId = 0x6400108,
        textDimColourId       = 0x6400109,
        knobCapTopColourId    = 0x640010A,
        knobCapBottomColourId = 0x640010B,
        knobBorderColourId    = 0x640010C,
        knobIndicatorColourId = 0x640010D,
        knobTrackColourId     = 0x640010E,
        knobFillColourId      = 0x640010F,
        braunOrangeColourId   = 0x6400110,
        emeraldColourId       = 0x6400111,
        amberColourId         = 0x6400112,
        cyanColourId          = 0x6400113,
        recordRedColourId     = 0x6400114
    };

    // Canonical ARGB hex tokens
    static constexpr uint32_t kChassis       = 0xFF111215u;
    static constexpr uint32_t kPanel         = 0xFF191B20u;
    static constexpr uint32_t kPanelElevated = 0xFF1E2128u;
    static constexpr uint32_t kPanelInset    = 0xFF0E1013u;
    static constexpr uint32_t kBezel         = 0xFF090A0Du;
    static constexpr uint32_t kBorder        = 0xFF2A2D34u;
    static constexpr uint32_t kBorderStrong  = 0xFF3A3E48u;
    static constexpr uint32_t kBorderSubtle  = 0xFF21242Bu;
    static constexpr uint32_t kBorderTopLit  = 0xFF323640u;

    static constexpr uint32_t kTextPrimary   = 0xFFECEBE4u;
    static constexpr uint32_t kTextSecondary = 0xFFA6ACB8u;
    static constexpr uint32_t kTextDim       = 0xFF8C8F99u;

    static constexpr uint32_t kKnobCapTop    = 0xFF2B2F37u;
    static constexpr uint32_t kKnobCapBottom = 0xFF17191Eu;
    static constexpr uint32_t kKnobBorder    = 0xFF383C46u;
    static constexpr uint32_t kKnobIndicator = 0xFFECEBE4u;
    static constexpr uint32_t kKnobTrack     = 0xFF252830u;

    static constexpr uint32_t kBraunOrange   = 0xFFEE592Bu;
    static constexpr uint32_t kEmerald       = 0xFF24FF6Au;
    static constexpr uint32_t kAmber         = 0xFFFFB000u;
    static constexpr uint32_t kCyan          = 0xFF48D1FFu;
    static constexpr uint32_t kRecordRed     = 0xFFFF2947u;

    // Convenience juce::Colour accessors
    [[nodiscard]] static juce::Colour chassis()       noexcept { return juce::Colour(kChassis); }
    [[nodiscard]] static juce::Colour panel()         noexcept { return juce::Colour(kPanel); }
    [[nodiscard]] static juce::Colour panelElevated() noexcept { return juce::Colour(kPanelElevated); }
    [[nodiscard]] static juce::Colour panelInset()    noexcept { return juce::Colour(kPanelInset); }
    [[nodiscard]] static juce::Colour bezel()         noexcept { return juce::Colour(kBezel); }
    [[nodiscard]] static juce::Colour border()        noexcept { return juce::Colour(kBorder); }
    [[nodiscard]] static juce::Colour borderStrong()  noexcept { return juce::Colour(kBorderStrong); }
    [[nodiscard]] static juce::Colour borderSubtle()  noexcept { return juce::Colour(kBorderSubtle); }
    [[nodiscard]] static juce::Colour textPrimary()   noexcept { return juce::Colour(kTextPrimary); }
    [[nodiscard]] static juce::Colour textSecondary() noexcept { return juce::Colour(kTextSecondary); }
    [[nodiscard]] static juce::Colour textDim()       noexcept { return juce::Colour(kTextDim); }
    [[nodiscard]] static juce::Colour orange()        noexcept { return juce::Colour(kBraunOrange); }
    [[nodiscard]] static juce::Colour emerald()       noexcept { return juce::Colour(kEmerald); }
    [[nodiscard]] static juce::Colour amber()         noexcept { return juce::Colour(kAmber); }
    [[nodiscard]] static juce::Colour cyan()          noexcept { return juce::Colour(kCyan); }
    [[nodiscard]] static juce::Colour recordRed()     noexcept { return juce::Colour(kRecordRed); }
};

// ============================================================================
// NeoBraunLookAndFeel — Pure-JUCE 8 Fallback & Native UI Theme
// ============================================================================
class NeoBraunLookAndFeel : public juce::LookAndFeel_V4 {
public:
    enum class KnobTier {
        Compact,   // < 44 px (Micro-Perc / ADSR)
        Standard,  // 44..57 px (Deck controls)
        Macro      // >= 58 px (Performance Macros)
    };

    NeoBraunLookAndFeel();
    ~NeoBraunLookAndFeel() override = default;

    [[nodiscard]] static KnobTier getKnobTierForBounds(int width, int height) noexcept;

    // Reusable Neo-Braun Hardware Drawing Helpers for PluginEditor
    static void drawDeckCard(juce::Graphics& g,
                             juce::Rectangle<float> bounds,
                             const juce::String& deckNumber,
                             const juce::String& title,
                             juce::Colour accentColour = NeoBraunColours::orange());

    static void drawLedIndicator(juce::Graphics& g,
                                 juce::Point<float> centre,
                                 float radius,
                                 bool isActive,
                                 juce::Colour activeColour = NeoBraunColours::emerald());

    // juce::LookAndFeel_V4 Overrides
    void drawRotarySlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPosProportional,
                          float rotaryStartAngle,
                          float rotaryEndAngle,
                          juce::Slider& slider) override;

    void drawLinearSlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPos,
                          float minSliderPos,
                          float maxSliderPos,
                          juce::Slider::SliderStyle style,
                          juce::Slider& slider) override;

    void drawToggleButton(juce::Graphics& g,
                          juce::ToggleButton& button,
                          bool shouldDrawButtonAsHighlighted,
                          bool shouldDrawButtonAsDown) override;

    void drawTickBox(juce::Graphics& g,
                     juce::Component& component,
                     float x, float y, float w, float h,
                     bool ticked,
                     bool isEnabled,
                     bool shouldDrawButtonAsHighlighted,
                     bool shouldDrawButtonAsDown) override;

    void drawButtonBackground(juce::Graphics& g,
                              juce::Button& button,
                              const juce::Colour& backgroundColour,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;

    void drawButtonText(juce::Graphics& g,
                        juce::TextButton& button,
                        bool shouldDrawButtonAsHighlighted,
                        bool shouldDrawButtonAsDown) override;

    void drawComboBox(juce::Graphics& g,
                      int width, int height,
                      bool isButtonDown,
                      int buttonX, int buttonY, int buttonW, int buttonH,
                      juce::ComboBox& box) override;

    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override;

    void drawPopupMenuItem(juce::Graphics& g,
                           const juce::Rectangle<int>& area,
                           bool isSeparator,
                           bool isActive,
                           bool isHighlighted,
                           bool isTicked,
                           bool hasSubMenu,
                           const juce::String& text,
                           const juce::String& shortcutKeyText,
                           const juce::Drawable* icon,
                           const juce::Colour* textColour) override;

    void drawLabel(juce::Graphics& g, juce::Label& label) override;

    void drawGroupComponentOutline(juce::Graphics& g,
                                   int width, int height,
                                   const juce::String& text,
                                   const juce::Justification& position,
                                   juce::GroupComponent& group) override;

    void drawTabButton(juce::TabBarButton& button,
                       juce::Graphics& g,
                       bool isMouseOver,
                       bool isMouseDown) override;

    void drawTabbedButtonBarBackground(juce::TabbedButtonBar& bar,
                                       juce::Graphics& g) override;

    int getTabButtonBestWidth(juce::TabBarButton& button, int tabDepth) override;

    juce::Font getTextButtonFont(juce::TextButton& button, int buttonHeight) override;
    juce::Font getLabelFont(juce::Label& label) override;
    juce::Font getComboBoxFont(juce::ComboBox& box) override;
    juce::Font getPopupMenuFont() override;

private:
    void applyNeoBraunPalette();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NeoBraunLookAndFeel)
};

} // namespace braun::hx64
