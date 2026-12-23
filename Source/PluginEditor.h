#pragma once

#include <array>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

//==============================================================================
/**
    The editor: "Javry Auto" - 2U rose-pink brushed-metal rack faceplate in the
    Javry family (design grid 1408 x 704, default window 704 x 352 = 50 %,
    resizable with locked 2:1 aspect ratio).

    Everything is drawn / hit-tested in the fixed logical design grid
    (1408 x 704): paint() applies a single AffineTransform::scale(w/1408), the
    knob component is placed by resized() at the scaled design rectangle and
    scales its own pointer the same way -> pixel-exact at any window size
    (480 x 240 ... 2112 x 1056).

    Resources/panel_bg.png (1408 x 704, native) holds all the static photo-real
    hardware: pink anodised faceplate + rack ears/slots, screws, the ink
    portrait sketch, meter / status / knob bezels with their white print
    (LEFT / RIGHT / GAIN + 30-step LED scale, 44/88 .. MAX, AUTO legend +
    0 / +3 / +6 / +9 / +12 dial), the blank green backlit LCD glass, 60 unlit
    meter domes, 6 unlit status LEDs, the pointer-less rose-gunmetal AUTO knob
    and the print "ISO226 Auto Equalizer", "FEELGHOODMUSIC.", "JasonPark".

    Everything live is drawn here on top of that photo:
      - dual 30-segment LED level meters (LEFT / RIGHT): the 30 printed steps
        -inf, -55, -50, -45, -25, -24, -23 ... -1, 0 dBFS with green -> yellow -> red
        zones (each dome maps to a step of the DSP 37-step meter table via
        kLedDspSeg[]), near-instant analog attack (tau 0.3 ms), fast release
        (20 dB in 180 ms) and a 0.75 s peak hold, polled at 60 Hz with a
        lock-free atomic transient latch (no missed peaks);
      - 6 status LEDs: 44/88, 48/96, EXT, LOCK, 20+, MAX;
      - green backlit dot-matrix LCD:
            line 1: "AUTO 75% +3.8dB"     (knob strength %, live strongest
                                           auto-EQ band correction in dB)
            line 2: "48.0kHz 8xOS 64BIT ISO226"
      - the single AUTO rotary knob (0.0 .. 12.0 = 0 .. 100 %): the knob body
        is in the background photo, this editor draws the ivory pointer at the
        measured dial angle (photo tick marks measured from the hub
        (1137.5, 548.0): 0 = 127.33 deg -> +6 = 269.64 deg (top) -> +12.0 =
        412.67 deg, 13 ticks = 1 unit each, piecewise interpolation between
        the 13 measured tick angles so the pointer aims exactly at the tick).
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

    /** Pointer angle (deg, atan2-style: 0 = +x, 90 = down, 270 = up) for the
        AUTO value 0..12: piecewise-linear between the 13 measured tick angles. */
    static float dialPointerDeg (float value) noexcept;

    //==============================================================================
    // Design grid (1408 x 704 = the retouched photo-real faceplate, identical to panel_bg.png)
    static constexpr int   kDesignWidth   = 1408;
    static constexpr int   kDesignHeight  = 704;
    static constexpr int   kDefaultWidth  = 704;         // 50 % of the design grid
    static constexpr int   kDefaultHeight = 352;

    // ---- 30-segment LED level meter (two rows: LEFT / RIGHT) ----------------
    // Measured from the 2U faceplate: 30 domes, pitch 29.686 px, first centre
    // 506.75, rows y 121.4 / 228.9, lens radius 10.2.
    static constexpr int   kNumSegs  = 30;
    static constexpr float kLedX0    = 506.75f;          // first LED centre
    static constexpr float kLedDx    = 29.686f;          // LED pitch
    static constexpr float kLedY1    = 121.4f;           // LEFT row
    static constexpr float kLedY2    = 228.9f;           // RIGHT row
    static constexpr float kLedR     = 10.2f;            // lens radius
    static constexpr float kMeterX0  = 476.0f;           // repaint region (design px)
    static constexpr float kMeterY0  = 90.0f;
    static constexpr float kMeterW   = 932.0f;
    static constexpr float kMeterH   = 172.0f;

    // 30 printed steps -> indices into the 37-step DSP meter table:
    //   -inf, -55, -50, -45, | -25, -24, -23 ... -1, 0
    //   (the faceplate print jumps from -45 to -25; the remaining 26 domes are
    //    1 dB steps up to 0; zone: seg 0..18 green, 19..22 yellow, 23..29 red)
    static constexpr int kLedDspSeg[kNumSegs] = {
        0, 1, 2, 3, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
        26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36
    };

    // ---- 6 status LEDs -------------------------------------------------------
    static constexpr int   kNumStatus = 6;
    static constexpr float kStatusX  = 270.8f;
    static constexpr float kStatusR  = 10.0f;
    static constexpr float kStatusY[kNumStatus] = { 429.8f, 468.0f, 507.4f, 544.5f, 583.5f, 622.3f };
    static constexpr float kStatusX0 = 240.0f;
    static constexpr float kStatusY0 = 398.0f;
    static constexpr float kStatusW  = 62.0f;
    static constexpr float kStatusH  = 256.0f;

    // ---- green backlit dot-matrix LCD (glass interior x 396..920, y 467..573) ----
    static constexpr float kLcdX     = 396.0f;
    static constexpr float kLcdY     = 467.0f;
    static constexpr float kLcdW     = 525.0f;
    static constexpr float kLcdH     = 107.0f;
    static constexpr float kL1Pitch  = 5.72f;
    static constexpr float kL1Dot    = 4.95f;
    static constexpr float kL1Y      = 482.0f;
    static constexpr float kL2Pitch  = 3.42f;
    static constexpr float kL2Dot    = 2.95f;
    static constexpr float kL2Y      = 535.0f;

    // ---- single AUTO rotary knob (measured: hub 1137.5, 548.0; lens r 60) ---
    static constexpr float kKnobCX     = 1137.5f;
    static constexpr float kKnobCY     = 548.0f;
    static constexpr float kKnobRadius = 60.0f;
    static constexpr float kKnobBox    = 150.0f;        // component box around the knob
    static constexpr float kPtrR1      = 13.5f;
    static constexpr float kPtrR2      = 56.5f;
    static constexpr float kPtrW       = 5.2f;

    // Measured photo tick angles, atan2-style degrees (0 = +x, clockwise):
    // 13 ticks = AUTO 0.0 .. 12.0, +6 = 269.64 (top).  ticks 0,3,6,9,12 carry
    // the printed dial labels 0 / +3 / +6 / +9 / +12.
    static constexpr float kDialTickDeg[13] = {
        127.33f, 151.52f, 175.64f, 199.30f, 223.00f, 246.29f, 269.64f,
        293.71f, 317.00f, 340.70f, 364.36f, 388.48f, 412.67f
    };
    static constexpr float kDialMinDeg = kDialTickDeg[0];    // AUTO 0.0 (lower-left, tick 0)
    static constexpr float kDialMaxDeg = kDialTickDeg[12];   // AUTO 12.0 (lower-right, tick 12)

    // ---- LED ballistics ---------------------------------------------------------
    static constexpr float kLedFallTauSec     = 0.018f;   // residual afterglow (snappy)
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
