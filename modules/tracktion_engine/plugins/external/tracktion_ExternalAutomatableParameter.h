/*
    ,--.                     ,--.     ,--.  ,--.
  ,-'  '-.,--.--.,--,--.,---.|  |,-.,-'  '-.`--' ,---. ,--,--,      Copyright 2024
  '-.  .-'|  .--' ,-.  | .--'|     /'-.  .-',--.| .-. ||      \   Tracktion Software
    |  |  |  |  \ '-'  \ `--.|  \  \  |  |  |  |' '-' '|  ||  |       Corporation
    `---' `--'   `--`--'`---'`--'`--' `---' `--' `---' `--''--'    www.tracktion.com

    Tracktion Engine uses a GPL/commercial licence - see LICENCE.md for details.
*/

namespace tracktion::inline engine {

/** A parameter of a hosted plugin. The plugin's own name for it is what it is known by. Its place in the plugin's list is only where it is
    found now: the plugin may have others at any time (ExternalPlugin::updateParameterList).
*/
class ExternalAutomatableParameter   : public AutomatableParameter,
                                       private juce::AudioProcessorParameter::Listener,
                                       private juce::AsyncUpdater
{
public:
    ExternalAutomatableParameter (const juce::String& parameterID,
                                  const juce::String& name,
                                  ExternalPlugin& owner, int parameterIndex_,
                                  juce::Range<float> valueRangeToUse)
        : AutomatableParameter (parameterID, name, owner, valueRangeToUse),
          parameterIndex (parameterIndex_)
    {
        if (auto vstXML = owner.getVSTXML())
        {
            param = vstXML->getParamForID (parameterIndex, nullptr);

            if (param != nullptr)
            {
                displayName = param->name;

                for (auto group = param->parent; group != nullptr; group = group->parent)
                    displayName = group->name + " >> " + displayName;

                valueType = vstXML->getValueType (param->type);
            }
        }

        registerAsListener();
    }

    ~ExternalAutomatableParameter() override
    {
        CRASH_TRACER
        cancelPendingUpdate();
        unregisterAsListener();
        notifyListenersOfDeletion();
    }

    void registerAsListener()
    {
        if (auto p = getParam())
        {
            p->addListener (this);
            nameInPlugin = p->getName (1024);
        }
        else
        {
            jassertfalse;
        }

        // Here as refreshParameterList may have replaced the parameter whose states were counted
        updateNumJuceStates();
    }

    void unregisterAsListener()
    {
        if (auto p = getParam())
            p->removeListener (this);
    }

    /** Where the plugin has this parameter now, or -1 while it hasn't got it. */
    void setParameterIndex (int newIndex)
    {
        // The plugin's parameters may outlive this, as the instance is deleted later: none of them may be left with a listener
        unregisterAsListener();
        parameterIndex = newIndex;

        if (newIndex >= 0)
        {
            unregisterAsListener(); // it may have been left where it is now
            registerAsListener();
        }
    }

    bool isInPlugin() const noexcept        { return parameterIndex >= 0; }

    /** The plugin has this parameter, and hadn't a moment ago. A curve or a modifier goes on with it from where the Edit is. Without
        one it has the value that the plugin says.
    */
    void hasAppeared (bool isNew)
    {
        auto& curve = getCurve();
        const auto numPoints = curve.getNumPoints();
        const bool isModified = hasActiveModifierAssignments();

        // A curve of one point is moved to whatever value is set, so the value has to be the curve's
        const bool followsCurve = ! curve.bypass.get()
                                   && (numPoints == 1 || (numPoints > 1 && getEdit().getAutomationRecordManager().isReadingAutomation()));

        if (! followsCurve && (isNew || ! isModified))
            valueChangedByPlugin();

        if (followsCurve || isModified)
        {
            updateToFollowCurve (getEdit().getTransport().getPosition());
            parameterChanged (getCurrentValue(), true); // which may be the value it had before, and isn't the plugin's
        }
    }

    /** Says what another thread had to say while the plugin's parameters were being made anew. */
    void sendMissedChange()
    {
        if (hasMissedChange.exchange (false))
            parameterChanged (getCurrentValue(), true);
    }

    std::optional<float> getDefaultValue() const override
    {
        if (auto p = getParam())
            return p->getDefaultValue();

        return {};
    }

    void parameterChanged (float newValue, bool byAutomation) override
    {
        const ExternalPlugin::ParameterAccess::Scoped access (getOwner().parameterAccess);

        if (! access.isAllowed)
        {
            hasMissedChange = true;
            return;
        }

        if (auto p = getParam())
        {
            if (p->getValue() != newValue)
            {
                if (! byAutomation)
                    markAsChanged();

                p->setValue (newValue);
            }
        }
    }

    juce::String valueToString (float value) override
    {
        if (auto p = getParam())
            return p->getText (value, 16);

        return juce::String (value, 2);
    }

    float stringToValue (const juce::String& str) override
    {
        if (auto p = getParam())
            return p->getValueForText (str);

        return dbStringToDb (str);
    }

    juce::String getCurrentValueAsString() override
    {
        if (auto p = getParam())
            return p->getCurrentValueAsText();

        return {};
    }

    juce::String getLabel() override
    {
        if (auto p = getParam())
            return p->getLabel();

        return {};
    }

    void valueChangedByPlugin()
    {
        if (auto p = getParam())
        {
            // snapToState keeps the plugin's own value while this thread sets it (isSettingValueFromPlugin)
            auto previous = pluginValueThread.exchange (juce::Thread::getCurrentThreadId());
            setParameter (p->getValue(), juce::sendNotification);
            pluginValueThread.store (previous);
        }
    }

    juce::String getParameterName() const override
    {
        if (displayName.isNotEmpty())
            return displayName;

        if (auto p = getParam())
        {
            auto name = p->getName (1024);
            if (name.isNotEmpty())
                return name;
        }
        else if (nameInPlugin.isNotEmpty())
        {
            return nameInPlugin;
        }

        return TRANS("Unnamed") + " " + juce::String (parameterIndex + 1);
    }

    int getParameterIndex() const noexcept
    {
        return parameterIndex;
    }

    juce::String getParameterShortName (int suggestedLength) const override
    {
        if (auto p = getParam())
            return p->getName (suggestedLength);

        return {};
    }

    void setDisplayName (const juce::String& str)
    {
        displayName = str;
    }

    bool isDiscrete() const override
    {
        return hasVSTXMLStates() || getNumJuceStates() >= 2;
    }

    int getNumberOfStates() const override
    {
        if (hasVSTXMLStates())
            return (param->numberOfStates >= 2) ? param->numberOfStates : 2;

        return getNumJuceStates();
    }

    float getValueForState (int state) const override
    {
        jassert (state >= 0 && state < getNumberOfStates());

        if (hasVSTXMLStates() && valueType != nullptr && valueType->entries.size() > 0)
            if (const VSTXML::Entry* e = valueType->entries[state])
                return (e->range.high + e->range.low) / 2.0f;

        auto numStates = getNumberOfStates();

        if (numStates < 2)
            return 0.0f;

        return valueForState (state, numStates);
    }

    juce::String getLabelForValue (float val) const override
    {
        if (! hasVSTXMLStates() && hasJuceLabels())
            if (auto p = getParam())
                return getJuceLabelForState (*p, p->getAllValueStrings(), getNumJuceStates(), getStateForValue (val));

        if (param != nullptr && param->type == "switch")
            return (val >= 0.0f && val < 0.5f) ? TRANS("Off")
                                               : TRANS("On");

        if (valueType != nullptr)
        {
            for (const auto& v : valueType->entries)
                if (v->range.contains (val))
                    return v->name;
        }

        return {};
    }

    juce::StringArray getAllLabels() const override
    {
        juce::StringArray labels;

        if (! hasVSTXMLStates() && hasJuceLabels())
        {
            if (auto p = getParam())
            {
                // One per state, in state order, empty ones included, so a label's index is its state
                auto valueStrings = p->getAllValueStrings();
                auto numStates = getNumJuceStates();

                for (int i = 0; i < numStates; ++i)
                    labels.add (getJuceLabelForState (*p, valueStrings, numStates, i));
            }
        }
        else if (param != nullptr && param->type == "switch")
        {
            labels.add (TRANS("Off"));
            labels.add (TRANS("On"));
        }
        else if (valueType && valueType->entries.size() > 0)
        {
            for (int i = 0; i < valueType->entries.size(); ++i)
                labels.add (valueType->entries[i]->name);

            labels.removeEmptyStrings();
        }

        return labels;
    }

    float snapToState (float val) const override
    {
        if (hasVSTXMLStates())
        {
            if (valueType != nullptr)
            {
                for (const auto& v : valueType->entries)
                    if (v->range.contains (val))
                        return (v->range.high + v->range.low) / 2;
            }

            int state = juce::jlimit (0, getNumberOfStates() - 1,
                                      (int) (val * float (getNumberOfStates())));
            return getValueForState (state);
        }

        // The count is loaded once, as this runs on the audio thread and a recount may change it
        if (auto n = getNumJuceStates(); n >= 2)
        {
            // A value the plugin reports itself is kept as it is: it may be off our grid (an LV2 enum's
            // scale point, a VST3 value its plugin floors to a step), and snapped it would be written back
            // to the plugin by parameterChanged and could change its state
            if (isSettingValueFromPlugin())
                return val;

            return valueForState (juce::jlimit (0, n - 1, juce::roundToInt (val * float (n - 1))), n);
        }

        return val;
    }

    bool hasLabels() const override
    {
        if (! hasVSTXMLStates() && hasJuceLabels())
            return true;

        return (param != nullptr && param->type == "switch")
                 || (valueType != nullptr && valueType->entries.size() > 0
                      && valueType->entries[0]->name.isNotEmpty());
    }

    int getStateForValue (float val) const override
    {
        if (hasVSTXMLStates())
        {
            if (valueType != nullptr)
            {
                for (int i = 0; i < valueType->entries.size(); ++i)
                    if (valueType->entries.getUnchecked (i)->range.contains (val))
                        return i;
            }

            return juce::roundToInt (std::floor (val * float (getNumberOfStates())));
        }

        if (auto numStates = getNumJuceStates(); numStates >= 2)
            return juce::jlimit (0, numStates - 1, juce::roundToInt (val * float (numStates - 1)));

        return 0;
    }

private:
    std::atomic<int> parameterIndex;
    std::atomic<bool> hasMissedChange { false };
    juce::String displayName;
    juce::String nameInPlugin; // when it was last there

    const VSTXML::Param* param = nullptr;
    const VSTXML::ValueType* valueType = nullptr;

    /** Above this many states a hosted parameter's states are still reported but it has no labels,
        as each label is a call into the plugin.
    */
    static constexpr int maxNumJuceLabels = 128;

    /** Above this many steps a hosted parameter is continuous: counting its states makes two calls into
        the plugin per state.
    */
    static constexpr int maxNumJuceStates = 1024;

    /** updateNumJuceStates' count, read on the audio thread (snapToState, once per call) and written on the
        message thread.
    */
    std::atomic<int> numJuceStates { 0 };

    /** The thread in valueChangedByPlugin, else nullptr. */
    std::atomic<juce::Thread::ThreadID> pluginValueThread { nullptr };

    bool hasVSTXMLStates() const noexcept
    {
        return param != nullptr
                && (param->numberOfStates >= 2 || param->type == "switch");
    }

    /** The value of state `state` of `numStates`. */
    static float valueForState (int state, int numStates) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, 1.0f / float (numStates - 1) * float (state));
    }

    /** The number of states the hosted parameter reports itself, as updateNumJuceStates last counted them,
        or 0 if it's continuous or its JUCE parameter is gone (processingChanged deletes the instance
        without a recount).
    */
    int getNumJuceStates() const noexcept
    {
        // Not getParam, which reads the plugin's list: this runs on the audio thread
        return isInPlugin() && getPlugin() != nullptr ? numJuceStates.load (std::memory_order_relaxed) : 0;
    }

    /** Counts the hosted parameter's states, on the message thread. A parameter that is discrete with 2 to
        maxNumJuceStates steps has that many, unless a state's text does not give that state's value back
        (an LV2 enum with uneven scale points, or a plugin whose getValueForText can't read its own text):
        then it has none and stays continuous, as a state we'd write would not be one of the plugin's.
    */
    void updateNumJuceStates()
    {
        int numStates = 0;

        if (auto p = getParam())
        {
            auto numSteps = p->getNumSteps();

            if (p->isDiscrete() && numSteps >= 2 && numSteps <= maxNumJuceStates)
            {
                numStates = numSteps;

                for (int i = 0; i < numSteps; ++i)
                {
                    auto value = valueForState (i, numSteps);

                    // Written so that a NaN fails
                    if (! (std::abs (p->getValueForText (p->getText (value, 1024)) - value) <= 1.0e-4f))
                    {
                        numStates = 0;
                        break;
                    }
                }
            }
        }

        numJuceStates.store (numStates, std::memory_order_relaxed);
    }

    /** True on the thread in valueChangedByPlugin, while it sets the plugin's own value. */
    bool isSettingValueFromPlugin() const noexcept
    {
        return pluginValueThread.load() == juce::Thread::getCurrentThreadId();
    }

    bool hasJuceLabels() const
    {
        auto numStates = getNumJuceStates();
        return numStates >= 2 && numStates <= maxNumJuceLabels;
    }

    /** State `state`'s label, given the parameter's getAllValueStrings and its number of states. */
    static juce::String getJuceLabelForState (juce::AudioProcessorParameter& p, const juce::StringArray& valueStrings,
                                              int numStates, int state)
    {
        if (valueStrings.size() == numStates)
            return valueStrings[state];

        return p.getText (valueForState (state, numStates), 1024);
    }

    ExternalPlugin& getOwner() const noexcept
    {
        jassert (plugin != nullptr);
        return static_cast<ExternalPlugin&> (*plugin);
    }

    juce::AudioPluginInstance* getPlugin() const noexcept
    {
        return getOwner().getAudioPluginInstance();
    }

    juce::AudioProcessorParameter* getParam() const noexcept
    {
        if (isInPlugin())
            if (auto pi = getPlugin())
                return pi->getParameters()[parameterIndex];

        return {};
    }

    void markAsChanged() const noexcept
    {
        getEdit().pluginChanged (*plugin);
    }

    void parameterValueChanged (int index, float /*newValue*/) override
    {
        if (parameterIndex == index)
            triggerAsyncUpdate();
        else
            jassertfalse;
    }

    void parameterGestureChanged (int index, bool gestureIsStarting) override
    {
        if (! juce::MessageManager::existsAndIsCurrentThread())
            return;

        if (parameterIndex == index)
        {
            if (gestureIsStarting)
            {
                parameterChangeGestureBegin();
            }
            else
            {
                parameterChangeGestureEnd();
                markAsChanged();
            }
        }
        else
        {
            jassertfalse;
        }
    }

    void handleAsyncUpdate() override
    {
        // Some plugins send spurious parameter value changes (e.g. when their UI is opened)
        // which can reset modifier base values so disable these from coming through if there
        // are active modifiers etc.
        // It would be nice to be able to rely on the begin/end gestures to figure out if the user
        // is actively changing the parameter but as this isn't mandated by the plguin APIs, we can't
        // do this and we just have to disable control from the plugin UI when there are active Modifiers
        if (automatableEditElement.edit.isLoading() || hasActiveModifierAssignments())
            return;

        valueChangedByPlugin();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExternalAutomatableParameter)
};

} // namespace tracktion::inline engine
