/*
    ,--.                     ,--.     ,--.  ,--.
  ,-'  '-.,--.--.,--,--.,---.|  |,-.,-'  '-.`--' ,---. ,--,--,      Copyright 2024
  '-.  .-'|  .--' ,-.  | .--'|     /'-.  .-',--.| .-. ||      \   Tracktion Software
    |  |  |  |  \ '-'  \ `--.|  \  \  |  |  |  |' '-' '|  ||  |       Corporation
    `---' `--'   `--`--'`---'`--'`--' `---' `--' `---' `--''--'    www.tracktion.com

    Tracktion Engine uses a GPL/commercial licence - see LICENCE.md for details.
*/

namespace tracktion::inline engine {

struct DbTimePair
{
    uint32_t time = 0;
    float dB = -100.0f;
};

//==============================================================================
/**
    Monitors the levels of buffers that are passed in, and keeps peak values,
    overloads, etc., for display in a level meter component.
*/
class LevelMeasurer
{
public:
    //==============================================================================
    LevelMeasurer();
    ~LevelMeasurer();

    //==============================================================================
    void processBuffer (juce::AudioBuffer<float>& buffer, int start, int numSamples);
    void processMidi (MidiMessageArray& midiBuffer, const float* gains);
    void processMidiLevel (float level);

    void clear();
    void clearOverload();
    void clearPeak();

    //==============================================================================
    enum Mode
    {
        peakMode     = 0,
        RMSMode      = 1,
        sumDiffMode  = 2
    };

    void setMode (Mode);
    Mode getMode() const noexcept                       { return mode.load (std::memory_order_acquire); }

    void setShowMidi (bool showMidi);

    int getNumActiveChannels() const noexcept           { return numActiveChannels; }

    //==============================================================================
    /** Per-channel measurement result, used to batch updates in a single lock. */
    struct ChannelLevel
    {
        DbTimePair level;
        DbTimePair rmsLevel;
        bool overloaded = false;
    };

    struct Client
    {
        Client();

        int getNumChannelsUsed() const noexcept;
        void reset() noexcept;
        bool getAndClearOverload() noexcept;
        bool getAndClearPeak() noexcept;
        DbTimePair getAndClearMidiLevel() noexcept;
        DbTimePair getAndClearAudioLevel (int chan) noexcept;
        DbTimePair getAndClearRmsLevel (int chan) noexcept;

        /** @internal */
        void setNumChannelsUsed (int) noexcept;
        void setOverload (int channel, bool hasOverloaded) noexcept;
        void setClearOverload (bool) noexcept;
        void setClearPeak (bool) noexcept;

        void updateAudioLevel (int channel, DbTimePair) noexcept;
        void updateMidiLevel (DbTimePair) noexcept;

        /** Updates all channel levels and numChannelsUsed under a single lock. */
        void updateAllChannels (const ChannelLevel* levels, int numChannels) noexcept;

    private:
        void ensureNumChannels (int needed);

        std::vector<DbTimePair> audioLevels;
        std::vector<DbTimePair> rmsLevels;
        std::vector<bool> overload;
        DbTimePair midiLevels;
        std::atomic<int> numChannelsUsed { 0 };
        bool clearOverload = true;
        bool clearPeak = true;

        juce::SpinLock mutex;
    };

    //==============================================================================
    void addClient (Client&);
    void removeClient (Client&);

    /** Optional real-time audio buffer tap for live spectral/visualisation consumers.
        Callbacks run on the audio thread — implementations must be lock-free and allocation-free. */
    struct BufferSink
    {
        virtual ~BufferSink() = default;
        virtual void processAudioBlock (const juce::AudioBuffer<float>& buffer,
                                        int startSample, int numSamples) noexcept = 0;
    };

    void addBufferSink (BufferSink&);
    void removeBufferSink (BufferSink&);

private:
    std::atomic<Mode> mode { peakMode };
    std::atomic<int> numActiveChannels { 1 };
    std::atomic<bool> showMidi { false };

    juce::Array<Client*> clients;
    RealTimeSpinLock clientsMutex;

    std::atomic<bool> hasBufferSinks { false };
    juce::Array<BufferSink*> bufferSinks;
    RealTimeSpinLock bufferSinksMutex;

    choc::SmallVector<ChannelLevel, 32> channelLevels;

    JUCE_DECLARE_WEAK_REFERENCEABLE(LevelMeasurer)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LevelMeasurer)
};

//==============================================================================
/** A shared level measurer that can be used by several threads to provide a
    total output level
*/
class SharedLevelMeasurer  : public LevelMeasurer,
                             public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<SharedLevelMeasurer>;

    void startNextBlock (double streamTime);
    void setSize (int channels, int numSamples);
    void addBuffer (const juce::AudioBuffer<float>& inBuffer, int startSample, int numSamples);

    juce::SpinLock spinLock;
    double lastStreamTime = 0;
    juce::AudioBuffer<float> sumBuffer;
};

} // namespace tracktion::inline engine
