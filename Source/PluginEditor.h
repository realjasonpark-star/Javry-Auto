#pragma once

#include <array>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

//==============================================================================
/**
    The editor: "Javry Auto" - 1U rose-pink brushed-metal rack faceplate in
    the Javry family (design grid 2048 x 256, resizable with locked aspect
    ratio).

    Resources/panel_bg.png holds all the static photo-real hardware: pink
    anodised faceplate + rack ears/slots, hex screws, meter / status /
    knob bezels with their white print, the green backlit LCD glass and the
    rose-tinted dark metal rotary knob, plus the print
    "JAVRY AUTO   ISO 226 AUTO EQUALIZER", "FeelGhood Music", "Jasonpark"
    and the AUTO knob legend.

    Everything live is drawn here on top of that photo:
      - dual 37-segment LED level meters (LEFT / RIGHT): -inf, -55, -50, -45,
        -40, -35, -30 ... -1, 0 dBFS with green -> yellow -> red zones,
        near-instant analog attack (tau 0.3 ms), fast release (20 dB in
        180 ms) and a 0.75 s peak hold, polled at 60 Hz with a lock-free
        atomic transient latch (no missed peaks);
      - 6 status LEDs: 44/88, 48/96, EXT, LOCK, 20+, MAX;
      - green backlit dot-matrix LCD:
            line 1: "AUTO 75% +3.8dB"     (knob strength %, live strongest
                                           auto-EQ band correction in dB)
            line 2: "48.0kHz 8xOS 64BIT ISO226"
      - the single AUTO rotary knob (0.0 .. 12.0 = 0 .. 100 %): the knob body
        is in the background photo, this editor draws the ivory pointer at the
        exact pointer angle (photo tick marks: 0 = 129.3 deg -> +6 = 270.0 deg
        (top tick) -> +12.0 = 411.3 deg, 13 ticks = 1 unit each).
        Drag / mouse wheel to adjust, double-click resets to 0 (bypass).
        Hovering never moves the pointer or highlights anything.
*/
class JavryAutoAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                           private juce::Timer
{
public:
    explicit JavryAutoAudioProcessorEditor (JavryAutoAudioProcessor&);
    ~JavryAutoAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    //==============================================================================
    /** The single rotary knob: the dark rose-gunmetal knob body is part of the
        background photo; this component draws the ivory pointer at the value
        angle (and nothing else - no hover state, no highlight). */
    class KnobSlider final : public juce::Slider
    {
    public:
        KnobSlider();
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override {}
        void mouseExit  (const juce::MouseEvent&) override {}
        void mouseMove  (const juce::MouseEvent&) override {}

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KnobSlider)
    };

    //==============================================================================
    void timerCallback() override;
    void repaintDesign (float x, float y, float w, float h);
    void paintMeterLed (juce::Graphics&, juce::Point<float> centre, juce::Colour colour, float level) const;
    void paintStatusLed (juce::Graphics&, juce::Point<float> centre, juce::Colour colour, float level) const;
    void drawDotText (juce::Graphics&, const juce::String& text, float x0, float y0,
                      float pitch, float dot, juce::Colour colour) const;
    void paintLcd (juce::Graphics&) const;
    void paintMeters (juce::Graphics&) const;
    void paintStatus (juce::Graphics&) const;

    float designScale() const noexcept { return (float) getWidth() / (float) kDesignWidth; }

    //==============================================================================
    // Design grid (2048 x 256 = the retouched photo-real faceplate, identical to panel_bg.png)
    static constexpr int   kDesignWidth   = 2048;
    static constexpr int   kDesignHeight  = 256;
    static constexpr int   kDefaultWidth  = 1536;        // 0.75x of the design grid
    static constexpr int   kDefaultHeight = 192;

    // ---- 37-segment LED level meter (two rows: LEFT / RIGHT) ----------------
    static constexpr int   kNumSegs  = 37;
    static constexpr float kLedX0    = 302.21f;          // first LED centre
    static constexpr float kLedDx    = 21.473f;          // LED pitch
    static constexpr float kLedY1    = 90.0f;            // LEFT row
    static constexpr float kLedY2    = 167.55f;          // RIGHT row
    static constexpr float kLedR     = 7.6f;             // lens radius
    static constexpr float kMeterX0  = 285.0f;           // repaint region (design px)
    static constexpr float kMeterY0  = 72.0f;
    static constexpr float kMeterW   = 810.0f;
    static constexpr float kMeterH   = 114.0f;

    // ---- 6 status LEDs -------------------------------------------------------
    static constexpr int   kNumStatus = 6;
    static constexpr float kStatusX  = 1141.5f;
    static constexpr float kStatusR  = 7.2f;
    static constexpr float kStatusY[kNumStatus] = { 56.5f, 84.5f, 112.5f, 140.5f, 168.5f, 195.5f };
    static constexpr float kStatusX0 = 1118.0f;
    static constexpr float kStatusY0 = 34.0f;
    static constexpr float kStatusW  = 48.0f;
    static constexpr float kStatusH  = 184.0f;

    // ---- green backlit dot-matrix LCD (glass interior x 1232..1611, y 84..162) ----
    static constexpr float kLcdX     = 1232.0f;
    static constexpr float kLcdY     = 84.0f;
    static constexpr float kLcdW     = 379.0f;
    static constexpr float kLcdH     = 78.0f;
    static constexpr float kL1Pitch  = 4.15f;
    static constexpr float kL1Dot    = 3.55f;
    static constexpr float kL1Y      = 95.0f;
    static constexpr float kL2Pitch  = 2.5f;
    static constexpr float kL2Dot    = 2.15f;
    static constexpr float kL2Y      = 133.2f;

    // ---- single AUTO rotary knob (photo: centre 1767.54, 144.32) ----------
    static constexpr float kKnobCX     = 1767.54f;
    static constexpr float kKnobCY     = 144.32f;
    static constexpr float kKnobRadius = 52.5f;
    static constexpr float kKnobBox    = 120.0f;        // component box around the knob
    static constexpr float kPtrR1      = 9.5f;
    static constexpr float kPtrR2      = 34.0f;
    static constexpr float kPtrW       = 3.2f;
    static constexpr float kDialMinDeg = 129.3f;        // AUTO 0.0 (lower-left, tick 0)
    static constexpr float kDialMaxDeg = 411.3f;        // AUTO 12.0 (lower-right, tick 12), 282 deg sweep
                                                        // 13 photo ticks = 1 unit each, +6 at 270 deg (top)

    // ---- LED ballistics ---------------------------------------------------------
    static constexpr float kLedFallTauSec    = 0.018f;   // residual afterglow (snappy)
    static constexpr float kPeakHoldDrawLevel = 0.92f;   // peak-hold LED brightness

    //==============================================================================
    JavryAutoAudioProcessor& processorRef;
    juce::Image backgroundImage;

    std::unique_ptr<KnobSlider> autoKnob;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> autoAttachment;
    std::unique_ptr<juce::ComponentBoundsConstrainer> aspectConstrainer;

    // cached live state (updated at 60 Hz)
    std::array<std::array<float, kNumSegs>, 2> ledLit {};
    std::array<std::array<float, kNumSegs>, 2> ledPainted {};
    std::array<float, kNumStatus> statusLit {};
    std::array<float, kNumStatus> statusPainted {};
    juce::String lcdLine1, lcdLine2, lcdLine1Painted, lcdLine2Painted;
    double lastTimerMs = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JavryAutoAudioProcessorEditor)
};
