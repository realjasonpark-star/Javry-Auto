#include "PluginEditor.h"
#include "BinaryData.h"

#include <cmath>
#include <utility>

//==============================================================================
namespace
{
    inline float degToRad (float degrees) noexcept
    {
        return degrees * juce::MathConstants<float>::pi / 180.0f;
    }

    // 5x7 dot-matrix LCD font: each row is a 5-bit pattern (bit4 = leftmost dot)
    struct DotGlyph { char ch; unsigned char row[7]; };
    static const DotGlyph kDotFont[] = {
        { ' ', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } },
        { 'A', { 0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11 } },
        { 'B', { 0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e } },
        { 'C', { 0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e } },
        { 'D', { 0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e } },
        { 'E', { 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f } },
        { 'F', { 0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10 } },
        { 'G', { 0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0e } },
        { 'H', { 0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11 } },
        { 'I', { 0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1f } },
        { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0c } },
        { 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } },
        { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f } },
        { 'M', { 0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11 } },
        { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
        { 'O', { 0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e } },
        { 'P', { 0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10 } },
        { 'Q', { 0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d } },
        { 'R', { 0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11 } },
        { 'S', { 0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e } },
        { 'T', { 0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
        { 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e } },
        { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04 } },
        { 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x1b, 0x11 } },
        { 'X', { 0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11 } },
        { 'Y', { 0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04 } },
        { 'Z', { 0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f } },
        { '0', { 0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e } },
        { '1', { 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e } },
        { '2', { 0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f } },
        { '3', { 0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e } },
        { '4', { 0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02 } },
        { '5', { 0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e } },
        { '6', { 0x0e, 0x10, 0x10, 0x1e, 0x11, 0x11, 0x0e } },
        { '7', { 0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
        { '8', { 0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e } },
        { '9', { 0x0e, 0x11, 0x11, 0x0f, 0x01, 0x01, 0x0e } },
        { ':', { 0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00 } },
        { '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x06 } },
        { '+', { 0x00, 0x04, 0x04, 0x1f, 0x04, 0x04, 0x00 } },
        { '-', { 0x00, 0x00, 0x00, 0x1f, 0x00, 0x00, 0x00 } },
        { '/', { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 } },
        { '%', { 0x11, 0x12, 0x04, 0x08, 0x10, 0x12, 0x11 } },
        { 'x', { 0x00, 0x00, 0x11, 0x0a, 0x04, 0x0a, 0x11 } },
        { 'd', { 0x01, 0x01, 0x0e, 0x11, 0x11, 0x11, 0x0e } },
        { 'k', { 0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12 } },
        { 'z', { 0x00, 0x00, 0x1f, 0x02, 0x04, 0x08, 0x1f } },
    };

    const DotGlyph* findGlyph (char c) noexcept
    {
        for (const auto& g : kDotFont)
            if (g.ch == c)
                return &g;
        return nullptr;
    }

    // LED palette (identical to the preview renderer)
    const juce::Colour kSegGreen  (0xff40d656);
    const juce::Colour kSegYellow (0xffface3e);
    const juce::Colour kSegRed    (0xffff3e2c);

    const juce::Colour kStatusColour[] = {
        juce::Colour (0xff46e260),   // 44/88  green
        juce::Colour (0xffb0f0e2),   // 48/96  pale cyan
        juce::Colour (0xffb0f0e2),   // EXT    pale cyan
        juce::Colour (0xff60e8c4),   // LOCK   teal
        juce::Colour (0xffffc640),   // 20+    amber
        juce::Colour (0xffff4232)    // MAX    red
    };

    const juce::Colour kLcdInk = juce::Colour::fromRGBA (12, 56, 2, 240);
}

//==============================================================================
// Dial pointer angle: piecewise-linear between the 13 measured tick angles so
// the pointer aims exactly at tick k when the AUTO value equals k.
//==============================================================================
float JavryAutoAudioProcessorEditor::dialPointerDeg (float value) noexcept
{
    const float v = juce::jlimit (0.0f, 12.0f, value);
    const int k = juce::jmin (11, (int) std::floor (v));
    const float t = v - (float) k;
    return kDialTickDeg[k] + (kDialTickDeg[k + 1] - kDialTickDeg[k]) * t;
}

//==============================================================================
// KnobSlider: ivory pointer on the photo-real dark rose-metal knob body
//==============================================================================
JavryAutoAudioProcessorEditor::KnobSlider::KnobSlider()
    : juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox)
{
    // JUCE rotary angles: radians clockwise from 12 o'clock.  Our pointer
    // angles are atan2-style (0 deg = +x, 90 deg = down), so add 90 degrees.
    // (drag mapping is linear in value over the full sweep; the painted pointer
    //  uses the measured per-tick table via dialPointerDeg().)
    setRotaryParameters (degToRad (kDialMinDeg + 90.0f), degToRad (kDialMaxDeg + 90.0f), true);
    setMouseDragSensitivity (200);
    setWantsKeyboardFocus (false);
    setScrollWheelEnabled (true);              // mouse wheel adjusts the value
    setDoubleClickReturnValue (true, 0.0);     // double-click resets to 0 (bypass)
    setVelocityBasedMode (false);
    setSliderSnapsToMousePosition (false);
}

void JavryAutoAudioProcessorEditor::KnobSlider::paint (juce::Graphics& g)
{
    const float k = (float) getWidth() / kKnobBox;
    const auto centre = getLocalBounds().toFloat().getCentre();

    const float ang = degToRad (dialPointerDeg ((float) getValue()));
    const float dx = std::cos (ang), dy = std::sin (ang);

    const float len = (kPtrR2 - kPtrR1) * k;
    const float w = kPtrW * k;

    const auto makePointer = [&] (juce::Point<float> off)
    {
        juce::Path p;
        p.addRoundedRectangle (kPtrR1 * k, -w * 0.5f, len, w, w * 0.5f);
        p.applyTransform (juce::AffineTransform::rotation (ang).translated (centre.x + off.x, centre.y + off.y));
        return p;
    };

    // soft cast shadow onto the brushed knob cap
    g.setColour (juce::Colours::black.withAlpha (0.50f));
    g.fillPath (makePointer ({ 0.9f * k, 1.4f * k }));

    // ivory pointer with a gentle gradient along its length
    {
        const juce::Point<float> a (centre.x + dx * kPtrR1 * k, centre.y + dy * kPtrR1 * k);
        const juce::Point<float> b (centre.x + dx * kPtrR2 * k, centre.y + dy * kPtrR2 * k);
        juce::ColourGradient grad (juce::Colour (0xfff6f7f6), a.x, a.y,
                                   juce::Colour (0xffd6d8d7), b.x, b.y, false);
        g.setGradientFill (grad);
        g.fillPath (makePointer ({ 0.0f, 0.0f }));
    }
}

//==============================================================================
// Editor
//==============================================================================
JavryAutoAudioProcessorEditor::JavryAutoAudioProcessorEditor (JavryAutoAudioProcessor& p)
    : juce::AudioProcessorEditor (&p),
      processorRef (p)
{
    backgroundImage = juce::ImageCache::getFromMemory (BinaryData::panel_bg_png, BinaryData::panel_bg_pngSize);

    // ---- the single AUTO rotary knob --------------------------------------------
    autoKnob = std::make_unique<KnobSlider>();
    addAndMakeVisible (*autoKnob);
    autoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processorRef.apvts, JavryAutoAudioProcessor::paramAuto, *autoKnob);

    // ---- resizable with locked aspect ratio (1408 : 704 = 2:1, the photo faceplate) ----
    aspectConstrainer = std::make_unique<juce::ComponentBoundsConstrainer>();
    aspectConstrainer->setFixedAspectRatio ((double) kDesignWidth / (double) kDesignHeight);
    setConstrainer (aspectConstrainer.get());
    setResizable (true, true);
    setResizeLimits (480, 240, 2112, 1056);

    setOpaque (true);
    setSize (kDefaultWidth, kDefaultHeight);

    timerCallback();          // initial LCD text / LED state
    startTimerHz (60);        // 60 Hz LED refresh (smooth, snappy meter)
}

JavryAutoAudioProcessorEditor::~JavryAutoAudioProcessorEditor()
{
    stopTimer();
    setConstrainer (nullptr);
}

//==============================================================================
void JavryAutoAudioProcessorEditor::repaintDesign (float x, float y, float w, float h)
{
    const float sc = designScale();
    repaint (juce::Rectangle<int> (juce::roundToInt (x * sc), juce::roundToInt (y * sc),
                                   juce::roundToInt (w * sc), juce::roundToInt (h * sc)).expanded (2));
}

void JavryAutoAudioProcessorEditor::timerCallback()
{
    const bool firstTick = (lastTimerMs <= 0.0);
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const float dt = firstTick ? 0.0f
                               : juce::jlimit (0.0f, 0.1f, (float) ((nowMs - lastTimerMs) * 0.001));
    lastTimerMs = nowMs;
    const float decay = (dt > 0.0f) ? std::exp (-dt / kLedFallTauSec) : 1.0f;

    // ---- meter LEDs: level (full brightness) + peak hold (slightly dimmer) ------
    // The audio thread publishes the persistent envelope / peak-hold through
    // lock-free atomics; takeTransientPeakDb() additionally reads-and-clears a
    // CAS max-update latch so even a single-sample peak between UI ticks is
    // never lost (immediate analog LED response).
    const float trans[2] = { processorRef.takeTransientPeakDb (0), processorRef.takeTransientPeakDb (1) };
    const float lvl[2]  = { juce::jmax (processorRef.getMeterLevelDb (0), trans[0]),
                            juce::jmax (processorRef.getMeterLevelDb (1), trans[1]) };
    const float peak[2] = { processorRef.getMeterPeakHoldDb (0), processorRef.getMeterPeakHoldDb (1) };

    bool meterChanged = false;
    for (int ch = 0; ch < 2; ++ch)
    {
        for (int seg = 0; seg < kNumSegs; ++seg)
        {
            const double thr = jauto::meterSegmentThresholdDb (kLedDspSeg[seg]);
            float target = 0.0f;
            if ((double) lvl[ch] >= thr)
                target = 1.0f;
            else if ((double) peak[ch] >= thr)
                target = kPeakHoldDrawLevel;

            float cur = ledLit[(size_t) ch][(size_t) seg];
            cur = (target > cur) ? target : cur * decay;      // instant attack, soft afterglow
            if (cur < 0.004f)
                cur = 0.0f;
            ledLit[(size_t) ch][(size_t) seg] = cur;

            if (firstTick || std::abs (cur - ledPainted[(size_t) ch][(size_t) seg]) > 0.004f)
            {
                ledPainted[(size_t) ch][(size_t) seg] = cur;
                meterChanged = true;
            }
        }
    }
    if (meterChanged)
        repaintDesign (kMeterX0, kMeterY0, kMeterW, kMeterH);

    // ---- status LEDs: 44/88, 48/96, EXT, LOCK, 20+, MAX --------------------------
    const double fs = processorRef.getCurrentSampleRate();
    const auto nearRate = [fs] (double r) { return std::abs (fs - r) / r < 0.003; };

    const bool is44 = nearRate (44100.0) || nearRate (88200.0);
    const bool isStd = is44 || nearRate (176400.0) || nearRate (352800.0)
                            || nearRate (48000.0) || nearRate (96000.0) || nearRate (192000.0)
                            || nearRate (384000.0) || nearRate (32000.0) || nearRate (64000.0)
                            || nearRate (128000.0);
    const bool extClock = ! isStd;                       // variable / external host clock
    const bool locked   = processorRef.isDspPrepared();  // internal oversampling lock
    const bool autoOn   = processorRef.getAutoAmount() > 0.05f;
    const bool maxOn    = juce::jmax (peak[0], peak[1]) >= -0.3f;

    const bool statusTarget[kNumStatus] = { is44, ! is44, extClock, locked, autoOn, maxOn };

    bool statusChanged = false;
    for (int i = 0; i < kNumStatus; ++i)
    {
        const float target = statusTarget[i] ? 1.0f : 0.0f;
        float cur = statusLit[(size_t) i];
        cur = (target > cur) ? target : cur * decay;
        if (cur < 0.004f)
            cur = 0.0f;
        statusLit[(size_t) i] = cur;

        if (firstTick || std::abs (cur - statusPainted[(size_t) i]) > 0.004f)
        {
            statusPainted[(size_t) i] = cur;
            statusChanged = true;
        }
    }
    if (statusChanged)
        repaintDesign (kStatusX0, kStatusY0, kStatusW, kStatusH);

    // ---- LCD text ------------------------------------------------------------------
    // line 1: "AUTO 75% +3.8dB" = AUTO knob strength (0..100 %) and the live
    //         strongest auto-EQ band correction (signed dB, clamped +-5 dB)
    const float amount = processorRef.getAutoAmount();
    const int pct = juce::jlimit (0, 100, (int) std::lround ((double) amount / 12.0 * 100.0));
    float act = processorRef.getActivityGainDb();
    if (std::abs (act) < 0.05f)
        act = 0.0f;
    act = juce::jlimit (-5.0f, 5.0f, act);
    const juce::String l1 = "AUTO " + juce::String (pct) + "% "
                            + juce::String::formatted ("%+.1f", (double) act) + "dB";

    const double fsShow = (fs > 0.0) ? fs : 48000.0;
    juce::String l2 = (fsShow < 100000.0) ? juce::String::formatted ("%.1fkHz", fsShow / 1000.0)
                                          : juce::String::formatted ("%.0fkHz", fsShow / 1000.0);
    l2 << " " << processorRef.getOversamplingFactor() << "xOS 64BIT ISO226";

    if (firstTick || l1 != lcdLine1Painted || l2 != lcdLine2Painted)
    {
        lcdLine1 = l1;
        lcdLine2 = l2;
        lcdLine1Painted = l1;
        lcdLine2Painted = l2;
        repaintDesign (kLcdX - 4.0f, kLcdY - 4.0f, kLcdW + 8.0f, kLcdH + 8.0f);
    }
}

//==============================================================================
void JavryAutoAudioProcessorEditor::resized()
{
    const float sc = designScale();
    auto placeBox = [sc] (juce::Component& comp, float designCx, float designCy, float designW, float designH)
    {
        comp.setBounds (juce::roundToInt ((designCx - designW * 0.5f) * sc),
                        juce::roundToInt ((designCy - designH * 0.5f) * sc),
                        juce::roundToInt (designW * sc),
                        juce::roundToInt (designH * sc));
    };

    placeBox (*autoKnob, kKnobCX, kKnobCY, kKnobBox, kKnobBox);
}

//==============================================================================
void JavryAutoAudioProcessorEditor::paint (juce::Graphics& g)
{
    const float sc = designScale();

    juce::Graphics::ScopedSaveState saved (g);
    g.addTransform (juce::AffineTransform::scale (sc));

    // tiny rounded panel corners of the PNG are transparent -> black behind
    g.setColour (juce::Colours::black);
    g.fillRect (0.0f, 0.0f, (float) kDesignWidth, (float) kDesignHeight);

    // photo-real 2U faceplate (1408 x 704 native design grid, 1:1 with the PNG)
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (backgroundImage, 0, 0, kDesignWidth, kDesignHeight,
                 0, 0, backgroundImage.getWidth(), backgroundImage.getHeight());

    paintLcd (g);
    paintMeters (g);
    paintStatus (g);
}

//==============================================================================
void JavryAutoAudioProcessorEditor::paintLcd (juce::Graphics& g) const
{
    // both lines are centred inside the LCD glass
    const auto centredX = [] (int numChars, float pitch, float dot)
    {
        const float total = (float) (6 * numChars - 2) * pitch + dot;
        return kLcdX + (kLcdW - total) * 0.5f;
    };

    // line 1 can reach 16 characters ("AUTO 100% +3.8dB") -> shrink the dot
    // pitch only when needed so the text always fits inside the glass
    const int n1 = lcdLine1.length();
    float p1 = kL1Pitch, d1 = kL1Dot;
    if (n1 > 15)
    {
        p1 = juce::jmin (kL1Pitch, (kLcdW - kL1Dot) / (float) juce::jmax (1, 6 * n1 - 2));
        d1 = kL1Dot * (p1 / kL1Pitch);
    }
    drawDotText (g, lcdLine1, centredX (n1, p1, d1), kL1Y, p1, d1, kLcdInk);
    drawDotText (g, lcdLine2, centredX (lcdLine2.length(), kL2Pitch, kL2Dot), kL2Y, kL2Pitch, kL2Dot, kLcdInk);
}

void JavryAutoAudioProcessorEditor::drawDotText (juce::Graphics& g, const juce::String& text,
                                                 float x0, float y0, float pitch, float dot,
                                                 juce::Colour colour) const
{
    const float corner = dot * 0.28f;
    g.setColour (colour);

    int ci = 0;
    for (int i = 0; i < text.length(); ++i)
    {
        const DotGlyph* gl = findGlyph ((char) text[i]);

        if (gl != nullptr)
        {
            for (int r = 0; r < 7; ++r)
            {
                const unsigned int bits = gl->row[r];
                for (int c = 0; c < 5; ++c)
                {
                    if (((bits >> (4 - c)) & 1u) != 0u)
                    {
                        const float x = x0 + (float) (ci * 6 + c) * pitch;
                        const float y = y0 + (float) r * pitch;
                        g.fillRoundedRectangle (x, y, dot, dot, corner);
                    }
                }
            }
        }
        ++ci;
    }
}

//==============================================================================
void JavryAutoAudioProcessorEditor::paintMeters (juce::Graphics& g) const
{
    for (int ch = 0; ch < 2; ++ch)
    {
        const float y = (ch == 0) ? kLedY1 : kLedY2;

        for (int seg = 0; seg < kNumSegs; ++seg)
        {
            const int zone = jauto::meterSegmentZone (kLedDspSeg[seg]);
            const juce::Colour col = (zone == 0) ? kSegGreen : (zone == 1) ? kSegYellow : kSegRed;
            paintMeterLed (g, { kLedX0 + kLedDx * (float) seg, y }, col, ledLit[(size_t) ch][(size_t) seg]);
        }
    }
}

/** 30-segment LED lens: dark glass when unlit; coloured glow + glossy lens
    when lit (level 0..1 cross-fades, so the afterglow fades smoothly). */
void JavryAutoAudioProcessorEditor::paintMeterLed (juce::Graphics& g, juce::Point<float> c,
                                                   juce::Colour col, float level) const
{
    const float R = kLedR;
    const float lvl = juce::jlimit (0.0f, 1.0f, level);
    const juce::Rectangle<float> lens (2.0f * R, 2.0f * R);

    // glow spilling onto the black bezel
    if (lvl > 0.002f)
    {
        const float gr = R * 2.6f;
        juce::ColourGradient halo (col.withAlpha (0.55f * lvl), c.x, c.y, col.withAlpha (0.0f), c.x + gr, c.y, true);
        halo.addColour (0.30, col.withAlpha (0.30f * lvl));
        halo.addColour (0.62, col.withAlpha (0.10f * lvl));
        g.setGradientFill (halo);
        g.fillEllipse (juce::Rectangle<float> (2.0f * gr, 2.0f * gr).withCentre (c));
    }

    // dark glass lens (unlit: neutral gunmetal grey matching the photo domes)
    {
        juce::ColourGradient dark (juce::Colour (0xff5c5e5c), c.x - R * 0.5f, c.y - R * 0.6f,
                                   juce::Colour (0xff2c2e2c), c.x + R * 0.5f, c.y + R * 0.6f, false);
        g.setGradientFill (dark);
        g.fillEllipse (lens.withCentre (c));
    }

    // lit lens composited over the dark glass at `lvl`
    if (lvl > 0.002f)
    {
        juce::Graphics::ScopedSaveState dimmed (g);
        g.setOpacity (lvl);
        const juce::Colour core = col.interpolatedWith (juce::Colours::white, 0.55f);
        juce::ColourGradient lit (core, c.x - R * 0.35f, c.y - R * 0.40f,
                                  col.darker (0.30f), c.x + R * 0.45f, c.y + R * 0.50f, true);
        g.setGradientFill (lit);
        g.fillEllipse (lens.withCentre (c));
    }

    // glass highlight
    g.setColour (juce::Colours::white.withAlpha (0.30f + 0.38f * lvl));
    g.fillEllipse (juce::Rectangle<float> (R * 1.24f, R * 0.76f)
                       .withCentre ({ c.x - R * 0.30f, c.y - R * 0.36f }));
}

//==============================================================================
void JavryAutoAudioProcessorEditor::paintStatus (juce::Graphics& g) const
{
    for (int i = 0; i < kNumStatus; ++i)
        paintStatusLed (g, { kStatusX, kStatusY[i] }, kStatusColour[i], statusLit[(size_t) i]);
}

void JavryAutoAudioProcessorEditor::paintStatusLed (juce::Graphics& g, juce::Point<float> c,
                                                    juce::Colour col, float level) const
{
    const float R = kStatusR;
    const float lvl = juce::jlimit (0.0f, 1.0f, level);
    const juce::Rectangle<float> lens (2.0f * R, 2.0f * R);

    if (lvl > 0.002f)
    {
        const float gr = R * 2.5f;
        juce::ColourGradient halo (col.withAlpha (0.50f * lvl), c.x, c.y, col.withAlpha (0.0f), c.x + gr, c.y, true);
        halo.addColour (0.30, col.withAlpha (0.26f * lvl));
        halo.addColour (0.62, col.withAlpha (0.08f * lvl));
        g.setGradientFill (halo);
        g.fillEllipse (juce::Rectangle<float> (2.0f * gr, 2.0f * gr).withCentre (c));
    }

    {
        juce::ColourGradient dark (juce::Colour (0xff464c46), c.x - R * 0.5f, c.y - R * 0.6f,
                                   juce::Colour (0xff242825), c.x + R * 0.5f, c.y + R * 0.6f, false);
        g.setGradientFill (dark);
        g.fillEllipse (lens.withCentre (c));
    }

    if (lvl > 0.002f)
    {
        juce::Graphics::ScopedSaveState dimmed (g);
        g.setOpacity (lvl);
        const juce::Colour core = col.interpolatedWith (juce::Colours::white, 0.55f);
        juce::ColourGradient lit (core, c.x - R * 0.35f, c.y - R * 0.40f,
                                  col.darker (0.20f), c.x + R * 0.45f, c.y + R * 0.50f, true);
        g.setGradientFill (lit);
        g.fillEllipse (lens.withCentre (c));
    }

    g.setColour (juce::Colours::white.withAlpha (0.22f + 0.42f * lvl));
    g.fillEllipse (juce::Rectangle<float> (R * 1.20f, R * 0.72f)
                       .withCentre ({ c.x - R * 0.30f, c.y - R * 0.36f }));
}
