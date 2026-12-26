#pragma once
#include "DistrhoPlugin.hpp"
#include "Engine.hpp"
#include "HostMidi.hpp"
#include <chrono>

// Saved projects refer to parameters by position: only add new ones at the end
enum ParameterId : uint32_t {
    kParamPattern,
    kParamRhythm,
    kParamSpeed,
    kParamLatch,
    kParamStart,            // 0 restart at a key press, 1 lock to the project's bars
    kParamBass,
    kParamLength,
    kParamSwingSource,      // 0 the rhythm's own, 1 manual
    kParamSwing,
    kParamHumanise,
    kParamSeed,
    kParamArpChannel,
    kParamBassChannel,
    kParamLookahead,
    kParamCount
};

struct ParameterInfo {
    const char *name, *symbol, *unit;
    int first, low, high;
    const char* const* choices;     // names for low to high, or null for a plain number
};
extern const ParameterInfo kParameters[kParamCount];

// The clock shared by the engine and the display
inline double clockSeconds()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

START_NAMESPACE_DISTRHO

class ArpPlugin : public Plugin, private MidiSink {
public:
    ArpPlugin();
    Engine engine;

protected:
    const char* getLabel() const override { return "MusicToolboxArpeggiator"; }
    const char* getDescription() const override { return "Arpeggiates chords, with 16 patterns and 28 rhythms."; }
    const char* getMaker() const override { return DISTRHO_PLUGIN_BRAND; }
    const char* getLicense() const override { return "MIT"; }
    uint32_t getVersion() const override { return d_version(PLUGIN_VERSION_MAJOR, PLUGIN_VERSION_MINOR, PLUGIN_VERSION_PATCH); }

    void initParameter(uint32_t index, Parameter& parameter) override;
    float getParameterValue(uint32_t index) const override;
    void setParameterValue(uint32_t index, float value) override;

    void activate() override { engine.requestReset(); }
    void sampleRateChanged(double rate) override;
    void run(const float** inputs, float** outputs, uint32_t frames,
             const MidiEvent* events, uint32_t eventCount) override;

private:
    void send(const MidiMessage& message) override { writeMidiEvent(HostMidi::toEvent(message)); }
    Transport transport() const;

    HostMidi fInput;

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ArpPlugin)
};

END_NAMESPACE_DISTRHO
