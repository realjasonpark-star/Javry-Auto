#pragma once

#include <atomic>
#include <memory>

#include <juce_audio_processors/juce_audio_processors.h>

#include "JavryAutoDsp.h"

//==============================================================================
/**
    Javry Auto - ISO 226 real-time auto EQ (VST3, stereo).

    A 1U rose-pink brushed-metal rack faceplate in the Javry family
    (Javry Gold): a single AUTO rotary knob (0.0 .. 12.0 = 0 .. 100 %) on
    the right, a dual 37-segment LED level meter on the left, a 6-LED status
    column and a green backlit dot-matrix LCD showing the live auto-EQ
    intervention.

    DSP (all in JavryAutoDsp.h, juce-free, 64-bit double precision):
      * Javry Gold v2 engine - 8x linear-phase half-band FIR oversampling,
        exact-inverse pre/de-emphasis, discrete Class-A input stage,
        transformer flux saturation, C^2/C^3 6-harmonic smooth-knee soft
        saturation (H2 > H3 > H4 > H5 > H6), 2.5 Hz DC blocker, equal-loudness
        matched auto-gain servo, host-rate soft ceiling, fast LED ballistics
        (attack ~1.33 ms, release 20 dB / 186 ms, 60 Hz UI, CAS latch).
      * AutoEqEngine - real-time ISO 226:2003 equal-loudness auto EQ:
        5-band 8th-order SVF analysis filter bank (35-120 Hz | 250-500 Hz |
        800-1500 Hz reference | 1.5-4 kHz | 8-16 kHz, stereo-linked power),
        300 ms loudness -> listening phon, exact ISO 226 contour offsets,
        gentle feed-forward band corrections (0.60 x dead-banded error * AUTO,
        clamped +-5 dB, 60 ms attack / 300 ms release) applied through a
        per-sample ramped 4-band dynamic EQ (110 Hz low shelf, 350 Hz bell,
        2.5 kHz bell, 7.5 kHz high shelf) and an ISO-weighted loudness-matched
        auto-makeup servo.
      * The single AUTO knob also links the subtle Javry analog harmonics:
        drive = AUTO * 3/12 dB (+3 dB = THD 0.33 % @ -6 dBFS at AUTO 12).

    Parameter (APVTS id):  autoAmount  (0.0 .. 12.0, default 12.0 = 100 %)
*/
class JavryAutoAudioProcessor final : public juce::AudioProcessor
{
public:
    //==============================================================================
    JavryAutoAudioProcessor();
    ~JavryAutoAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    static constexpr const char* paramAuto = "autoAmount";
    static constexpr int maxChannels = jauto::JavryAutoDsp::kMaxChannels;

    /** Holds every parameter (automation + presets through the DAW state). */
    juce::AudioProcessorValueTreeState apvts;

    //==============================================================================
    // Live information for the editor (all safe to call from the message thread)
    float  getMeterLevelDb (int ch)    const noexcept { return dsp.getMeterLevelDb (ch); }
    float  getMeterPeakHoldDb (int ch) const noexcept { return dsp.getMeterPeakHoldDb (ch); }
    /** Reads and clears the no-missed-peak transient latch (atomic exchange). */
    float  takeTransientPeakDb (int ch)      noexcept { return dsp.takeTransientPeakDb (ch); }
    int    getOversamplingFactor()     const noexcept { return dsp.getOversamplingFactor(); }
    double getInternalSampleRate()     const noexcept { return dsp.getInternalSampleRate(); }
    int    getLatencySamplesDsp()      const noexcept { return dsp.getLatencySamples(); }
    bool   isDspPrepared()             const noexcept { return dsp.isPrepared(); }
    double getCurrentSampleRate()      const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    float  getAutoAmount()             const noexcept;
    /** Live auto-EQ intervention (signed dB of the strongest band) for the LCD. */
    float  getActivityGainDb()         const noexcept { return dsp.getActivityGainDb(); }
    float  getBandGainDb (int b)       const noexcept { return dsp.getBandGainDb (b); }
    float  getListeningPhon()          const noexcept { return dsp.getListeningPhon(); }

private:
    //==============================================================================
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    std::atomic<float>* autoParam = nullptr;
    std::atomic<double> currentSampleRate { 48000.0 };
    bool prepared = false;

    jauto::JavryAutoDsp dsp;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JavryAutoAudioProcessor)
};
