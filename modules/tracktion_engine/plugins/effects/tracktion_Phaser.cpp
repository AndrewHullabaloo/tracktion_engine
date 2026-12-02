/*
    ,--.                     ,--.     ,--.  ,--.
  ,-'  '-.,--.--.,--,--.,---.|  |,-.,-'  '-.`--' ,---. ,--,--,      Copyright 2024
  '-.  .-'|  .--' ,-.  | .--'|     /'-.  .-',--.| .-. ||      \   Tracktion Software
    |  |  |  |  \ '-'  \ `--.|  \  \  |  |  |  |' '-' '|  ||  |       Corporation
    `---' `--'   `--`--'`---'`--'`--' `---' `--' `---' `--''--'    www.tracktion.com

    Tracktion Engine uses a GPL/commercial licence - see LICENCE.md for details.
*/

namespace tracktion::inline engine {

PhaserPlugin::PhaserPlugin (PluginCreationInfo info)  : Plugin (info)
{
    auto um = getUndoManager();

    depth.referTo (state, IDs::depth, um, 5.0f);
    rate.referTo (state, IDs::rate, um, 0.4f);
    feedbackGain.referTo (state, IDs::feedback, um, 0.7f);
}

PhaserPlugin::~PhaserPlugin()
{
    notifyListenersOfDeletion();
}

const char* PhaserPlugin::xmlTypeName = "phaser";

void PhaserPlugin::initialise (const PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    std::memset (filterVals, 0, sizeof (filterVals));

    const float delayMs = 100.0f;
    sweep = minSweep = (juce::MathConstants<double>::pi * delayMs) / sampleRate;
    sweepFactor = 1.001f;
}

void PhaserPlugin::deinitialise()
{
}

void PhaserPlugin::applyToBuffer (const PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr)
        return;

    SCOPED_REALTIME_CHECK

    const double range = pow (2.0, (double) depth);
    const double sweepUp = pow (range, rate / (sampleRate / 2));
    const double sweepDown = 1.0 / sweepUp;

    const float delayMs = 100.0f;
    const float maxSweep = (float) ((juce::MathConstants<double>::pi * delayMs * range) / sampleRate);

    double swpFactor = sweepFactor > 1.0 ? sweepUp : sweepDown;
    double swp = sweep;

    clearChannels (*fc.destBuffer, 2, -1, fc.bufferStartSample, fc.bufferNumSamples);

    for (int chan = std::min (2, fc.destBuffer->getNumChannels()); --chan >= 0;)
    {
        float* b = fc.destBuffer->getWritePointer (chan, fc.bufferStartSample);
        swp = sweep;

        for (int i = fc.bufferNumSamples; --i >= 0;)
        {
            float inval = *b;
            const double coef = (1.0 - swp) / (1.0 + swp);
            double* const fv = filterVals[chan];

            double t = inval + feedbackGain * fv[7];

            JUCE_UNDENORMALISE (t);

            fv[1] = coef * (fv[1] + t) - fv[0];
            JUCE_UNDENORMALISE (fv[1]);
            fv[0] = t;

            fv[3] = coef * (fv[3] + fv[1]) - fv[2];
            JUCE_UNDENORMALISE (fv[3]);
            fv[2] = fv[1];

            fv[5] = coef * (fv[5] + fv[3]) - fv[4];
            JUCE_UNDENORMALISE (fv[5]);
            fv[4] = fv[3];

            fv[7] = coef * (fv[7] + fv[5]) - fv[6];
            JUCE_UNDENORMALISE (fv[7]);
            fv[6] = fv[5];

            inval += (float)fv[7];
            JUCE_UNDENORMALISE (inval);

            *b++ = inval;

            swp *= swpFactor;

            if (swp > maxSweep)       swpFactor = sweepDown;
            else if (swp < minSweep)  swpFactor = sweepUp;
        }
    }

    zeroDenormalisedValuesIfNeeded (*fc.destBuffer);

    sweep = swp;
    sweepFactor = swpFactor;
}

juce::String PhaserPlugin::getSelectableDescription()
{
    return TRANS("Phaser Plugin");
}

double PhaserPlugin::getTailLength() const
{
    // At the sweep's minimum, pi * 100 / sampleRate, each all-pass section delays low frequencies by 1 / (100 pi) s
    // and four coincident poles ring for about 0.1 / pi s (n^3 a^n falling 96 dB); the feedback loop is the four
    // sections and a sample, losing -20 log10 |feedback| dB a pass.
    constexpr double sectionDelaySeconds = 1.0 / (100.0 * juce::MathConstants<double>::pi);
    constexpr double ringSeconds = 10.0 * sectionDelaySeconds;
    const double feedback = std::abs ((double) feedbackGain.get());

    if (feedback >= 1.0)
        return std::numeric_limits<double>::infinity();

    if (feedback <= 0.0)
        return ringSeconds;

    const double passSeconds = 4.0 * sectionDelaySeconds + 1.0 / sampleRate;
    return passSeconds * 96.0 / (-20.0 * std::log10 (feedback)) + ringSeconds;
}

void PhaserPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    copyPropertiesToCachedValues (v, depth, rate, feedbackGain);

    for (auto p : getAutomatableParameters())
        p->updateFromAttachedValue();
}

} // namespace tracktion::inline engine
