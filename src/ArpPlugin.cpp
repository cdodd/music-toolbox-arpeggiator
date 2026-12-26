#include "ArpPlugin.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
const char* const kSpeedChoices[] = {"x1/4 (quarter speed)", "x1/2 (half time)", "x2/3", "x1 (normal)", "x3/2", "x2 (double time)", "x3", "x4"};
const char* const kOffOn[] = {"Off", "On"};
const char* const kStartChoices[] = {"Restart at key press", "Lock to project bars"};
const char* const kBassChoices[] = {"Off", "Root", "Root + 5th", "Full chord (octave down)"};
const char* const kLengthChoices[] = {"Short", "Normal", "Legato", "Ring"};
const char* const kSwingChoices[] = {"Rhythm's own", "Manual"};
}

const ParameterInfo kParameters[kParamCount] = {
    {"Pattern", "pattern", "", kPatternUpDown, 0, kNumPatterns - 1, kPatternNames},
    {"Rhythm", "rhythm", "", 6, 0, kNumRhythms - 1, kRhythmNames},
    {"Speed", "speed", "", kNormalSpeed, 0, kNumSpeeds - 1, kSpeedChoices},
    {"Latch", "latch", "", 0, 0, 1, kOffOn},
    {"Pattern Start", "pattern_start", "", 0, 0, 1, kStartChoices},
    {"Bass Line", "bass_line", "", kBassOff, 0, kNumBassModes - 1, kBassChoices},
    {"Note Length", "note_length", "", kNormal, 0, kNumNoteLengths - 1, kLengthChoices},
    {"Swing Source", "swing_source", "", 0, 0, 1, kSwingChoices},
    {"Swing", "swing", "%", 0, 0, 100, nullptr},
    {"Humanise", "humanise", "%", 30, 0, 100, nullptr},
    {"Seed", "seed", "", 1, 0, 999999, nullptr},
    {"Arp Channel", "arp_channel", "", 1, 1, 16, nullptr},
    {"Bass Channel", "bass_channel", "", 2, 1, 16, nullptr},
    {"Lookahead", "lookahead", "ms", 20, 0, 100, nullptr},
};

START_NAMESPACE_DISTRHO

ArpPlugin::ArpPlugin() : Plugin(kParamCount, 0, 0) { sampleRateChanged(getSampleRate()); }

void ArpPlugin::sampleRateChanged(double rate)
{
    engine.setSampleRate(rate);
    setLatency(uint32_t(engine.latency()));
}

void ArpPlugin::initParameter(uint32_t index, Parameter& p)
{
    const ParameterInfo& info = kParameters[index];
    p.name = info.name;
    p.symbol = info.symbol;
    p.unit = info.unit;
    p.ranges = ParameterRanges(float(info.first), float(info.low), float(info.high));
    p.hints = kParameterIsInteger;
    if (index != kParamLookahead)       // it changes the latency, which hosts can't do smoothly
        p.hints |= kParameterIsAutomatable;
    if (index == kParamLatch)
        p.hints |= kParameterIsBoolean;
    if (info.choices != nullptr) {
        const int count = info.high - info.low + 1;
        p.enumValues.count = uint8_t(count);
        p.enumValues.restrictedMode = true;
        p.enumValues.values = new ParameterEnumerationValue[count];    // the framework deletes it
        for (int i = 0; i < count; ++i) {
            p.enumValues.values[i].value = float(info.low + i);
            p.enumValues.values[i].label = info.choices[i];
        }
    }
}

float ArpPlugin::getParameterValue(uint32_t index) const
{
    const Settings& s = engine.settings;
    switch (index) {
    case kParamPattern: return float(s.pattern);
    case kParamRhythm: return float(s.rhythm);
    case kParamSpeed: return float(s.speed);
    case kParamLatch: return s.latch ? 1.f : 0.f;
    case kParamStart: return s.lockToBars ? 1.f : 0.f;
    case kParamBass: return float(s.bass);
    case kParamLength: return float(s.noteLength);
    case kParamSwingSource: return s.manualSwing ? 1.f : 0.f;
    case kParamSwing: return float(s.swing);
    case kParamHumanise: return float(s.humanise);
    case kParamSeed: return float(s.seed);
    case kParamArpChannel: return float(s.arpChannel);
    case kParamBassChannel: return float(s.bassChannel);
    case kParamLookahead: return float(s.lookahead);
    default: return 0.f;
    }
}

void ArpPlugin::setParameterValue(uint32_t index, float value)
{
    if (index >= kParamCount)
        return;
    Settings& s = engine.settings;
    const int v = std::clamp(int(std::lround(value)), kParameters[index].low, kParameters[index].high);
    switch (index) {
    case kParamPattern: s.pattern = v; break;
    case kParamRhythm: s.rhythm = v; break;
    case kParamSpeed: s.speed = v; break;
    case kParamLatch: s.latch = v != 0; break;
    case kParamStart: s.lockToBars = v != 0; break;
    case kParamBass: s.bass = v; break;
    case kParamLength: s.noteLength = v; break;
    case kParamSwingSource: s.manualSwing = v != 0; break;
    case kParamSwing: s.swing = v; break;
    case kParamHumanise: s.humanise = v; break;
    case kParamSeed: s.seed = v; break;
    case kParamArpChannel: s.arpChannel = v; break;
    case kParamBassChannel: s.bassChannel = v; break;
    case kParamLookahead:
        s.lookahead = v;
        setLatency(uint32_t(engine.latency()));     // the framework tells the host after the next block
        break;
    }
}

Transport ArpPlugin::transport() const
{
    const TimePosition& time = getTimePosition();
    const auto& bbt = time.bbt;
    Transport t;
    t.playing = time.playing;
    if (bbt.beatsPerMinute > 0)
        t.tempo = bbt.beatsPerMinute;
    if (bbt.valid && bbt.beatType > 0)
        t.position = ((bbt.bar - 1) * double(bbt.beatsPerBar) + bbt.beat - 1 + bbt.tick / bbt.ticksPerBeat) * 4 / bbt.beatType;
    else
        t.position = double(int64_t(time.frame)) / getSampleRate() * t.tempo / 60;
    return t;
}

void ArpPlugin::run(const float**, float** outputs, uint32_t frames, const MidiEvent* events, uint32_t eventCount)
{
    for (int i = 0; i < DISTRHO_PLUGIN_NUM_OUTPUTS; ++i)
        std::memset(outputs[i], 0, sizeof(float) * frames);

    fInput.read(events, eventCount);
    engine.process(fInput.messages(), fInput.count(), frames, transport(), clockSeconds(), *this);
}

Plugin* createPlugin() { return new ArpPlugin(); }

END_NAMESPACE_DISTRHO
