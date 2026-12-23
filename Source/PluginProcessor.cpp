#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
JavryAutoAudioProcessor::createParameterLayout()
{
    using namespace juce;

    AudioProcessorValueTreeState::ParameterLayout layout;

    auto pctAttributes = AudioParameterFloatAttributes()
                             .withLabel ("%")
                             .withStringFromValueFunction (
                                 [] (float value, int)
                                 {
                                     const int pct = (int) std::lround (juce::jlimit (0.0f, 12.0f, value) / 12.0f * 100.0f);
                                     return String (pct) + " %";
                                 })
                             .withValueFromStringFunction (
                                 [] (const String& text)
                                 {
                                     return juce::jlimit (0.0f, 12.0f, text.getFloatValue() * 0.12f);
                                 });

    // Single control: AUTO, 0.0 .. 12.0 (0.1 steps, default 12.0 = 100 %):
    //   auto-EQ intervention 0 .. 100 % and the linked Javry analog warmth
    //   (drive 0 .. +3 dB).
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { paramAuto, 1 },
        "Auto",
        NormalisableRange<float> (0.0f, 12.0f, 0.1f),
        12.0f,
        pctAttributes));

    return layout;
}

//==============================================================================
JavryAutoAudioProcessor::JavryAutoAudioProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    autoParam = apvts.getRawParameterValue (paramAuto);
}

JavryAutoAudioProcessor::~JavryAutoAudioProcessor() = default;

//==============================================================================
const juce::String JavryAutoAudioProcessor::getName() const
{
    return "Javry Auto";
}

bool JavryAutoAudioProcessor::acceptsMidi() const            { return false; }
bool JavryAutoAudioProcessor::producesMidi() const           { return false; }
bool JavryAutoAudioProcessor::isMidiEffect() const           { return false; }
double JavryAutoAudioProcessor::getTailLengthSeconds() const { return 0.0; }

int JavryAutoAudioProcessor::getNumPrograms()                            { return 1; }
int JavryAutoAudioProcessor::getCurrentProgram()                         { return 0; }
void JavryAutoAudioProcessor::setCurrentProgram (int)                    {}
const juce::String JavryAutoAudioProcessor::getProgramName (int)         { return {}; }
void JavryAutoAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void JavryAutoAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const double sr = (sampleRate > 0.0) ? sampleRate : 48000.0;
    currentSampleRate.store (sr, std::memory_order_relaxed);

    // Designs the half-band FIR, the emphasis pair, the ISO 226 weighting
    // filters, the real-time auto EQ engine and sizes all scratch buffers
    // (never allocates later).
    dsp.prepare (sr);

    // Exact oversampling chain latency for the DAW delay compensation
    // (224 / 192 / 128 / 0 host samples at 8x / 4x / 2x / 1x).
    // The auto EQ is minimum-phase (biquads/SVF) and adds no latency.
    setLatencySamples (dsp.getLatencySamples());

    juce::ignoreUnused (samplesPerBlock);
    prepared = true;
}

void JavryAutoAudioProcessor::releaseResources()
{
    prepared = false;
}

bool JavryAutoAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainInput  = layouts.getMainInputChannelSet();
    const auto& mainOutput = layouts.getMainOutputChannelSet();

    if (mainInput != mainOutput)
        return false;

    return mainOutput == juce::AudioChannelSet::mono()
        || mainOutput == juce::AudioChannelSet::stereo();
}

float JavryAutoAudioProcessor::getAutoAmount() const noexcept
{
    return (autoParam != nullptr) ? autoParam->load (std::memory_order_relaxed) : 0.0f;
}

//==============================================================================
void JavryAutoAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const int numSamples  = buffer.getNumSamples();
    const int numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    // Any output channels without a matching input stay silent.
    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    if (numSamples <= 0 || numChannels <= 0 || ! prepared)
        return;

    // Single knob: AUTO 0..12 -> auto-EQ intervention 0..100 % AND the linked
    // subtle Javry analog drive 0 .. +3 dB.
    jauto::Parameters params;
    params.autoAmount = (autoParam != nullptr) ? (double) autoParam->load (std::memory_order_relaxed) : 0.0;
    params.saturationDb = jauto::linkedDriveDb (params.autoAmount);
    dsp.setParameters (params);

    float* channelData[maxChannels] { nullptr, nullptr };
    for (int ch = 0; ch < numChannels; ++ch)
        channelData[ch] = buffer.getWritePointer (ch);

    dsp.processBlock (channelData, numChannels, numSamples);
}

//==============================================================================
juce::AudioProcessorEditor* JavryAutoAudioProcessor::createEditor()
{
    return new JavryAutoAudioProcessorEditor (*this);
}

bool JavryAutoAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
void JavryAutoAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void JavryAutoAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);

    if (tree.isValid())
        apvts.replaceState (tree);
}

//==============================================================================
// Plugin factory used by the VST3 wrapper (and the Standalone target if built).
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new JavryAutoAudioProcessor();
}
