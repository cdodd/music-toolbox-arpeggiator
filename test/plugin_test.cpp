// Loads the built plugin as a host does, and compares it with the engine.
//   plugin_test path/to/MusicToolboxArpeggiator.vst3
#include "Engine.hpp"
#include "Vst3Host.hpp"
#include <memory>

// ---- What the engine does with the same input

struct Reference : MidiSink {
    Engine engine;
    std::vector<MidiMessage> out;
    void send(const MidiMessage& m) override { out.push_back(m); }
};

static bool same(const std::vector<v3_event>& events, const std::vector<MidiMessage>& messages)
{
    if (events.size() != messages.size())
        return false;
    for (size_t i = 0; i < events.size(); ++i) {
        const v3_event& e = events[i];
        const MidiMessage& m = messages[i];
        const int status = m.data[0] & 0xF0, channel = m.data[0] & 15;
        bool ok = e.sample_offset == int32_t(m.frame);
        if (status == 0x90)
            ok = ok && e.type == V3_EVENT_NOTE_ON && e.note_on.channel == channel && e.note_on.pitch == m.data[1]
                 && std::lround(e.note_on.velocity * 127) == m.data[2] && e.note_on.note_id == -1;
        else if (status == 0x80)
            ok = ok && e.type == V3_EVENT_NOTE_OFF && e.note_off.channel == channel && e.note_off.pitch == m.data[1]
                 && e.note_off.note_id == -1;
        else
            ok = ok && e.type == V3_EVENT_LEGACY_MIDI_CC_OUT;
        if (!ok)
            return false;
    }
    return true;
}

int main(int argc, char** argv)
{
    need(argc == 2, "usage: plugin_test path/to/MusicToolboxArpeggiator.vst3");
    const Module module(argv[1], "Music Toolbox Arpeggiator");

    const std::map<std::string, double> defaults = {
        {"Pattern", 3}, {"Rhythm", 6}, {"Speed", 3}, {"Latch", 0}, {"Pattern Start", 0}, {"Bass Line", 0}, {"Note Length", 1},
        {"Swing Source", 0}, {"Swing", 0}, {"Humanise", 30}, {"Seed", 1}, {"Arp Channel", 1}, {"Bass Channel", 2}, {"Lookahead", 20}};
    {
        Instance p(module.factory, module.info.class_id);
        for (const auto& [name, v] : defaults)
            check(p.get(name) == v, "default " + name);
        check(p.latency() == 960, "latency of 20 ms");
        p.close();
    }

    // The plugin gives what the engine gives at the same position, in many time signatures, starting
    // before the first bar
    struct Signature { int beats, unit; };
    size_t notes = 0;
    for (const Signature sig : {Signature{4, 4}, {3, 4}, {7, 8}, {6, 8}, {3, 16}, {1, 8}, {5, 32}, {4, 2}}) {
        const std::string where = std::to_string(sig.beats) + "/" + std::to_string(sig.unit);
        Instance p(module.factory, module.info.class_id);
        const auto r = std::make_unique<Reference>();
        r->engine.setSampleRate(48000);
        r->engine.settings.lockToBars = true;
        r->engine.settings.bass = kBassFifth;
        p.set("Pattern Start", 1);
        p.set("Bass Line", kBassFifth);
        const double perBlock = 256 / 48000.0 * 133 / 60;
        bool ok = true;
        for (int block = 0; block < 1500 && ok; ++block) {
            const double position = -9.25 + block * perBlock;
            std::vector<MidiMessage> in;
            const auto key = [&](bool on, int pitch, int frame) {
                p.note(on, pitch, on ? 100 / 127.f : 0.f, frame);
                in.push_back({uint32_t(frame), 3, {uint8_t(on ? 0x90 : 0x80), uint8_t(pitch), uint8_t(on ? 100 : 0)}});
            };
            if (block % 400 == 10)
                for (const int n : {48, 55, 64})
                    key(true, n + block / 400, n);
            if (block % 400 == 300)
                for (const int n : {48, 55, 64})
                    key(false, n + block / 400, n);
            p.transport(true, position, 133, sig.beats, sig.unit);
            p.block();
            r->out.clear();
            r->engine.process(in.data(), uint32_t(in.size()), 256, {true, position, 133}, 0, *r);
            ok = same(p.out.list, r->out);
            notes += p.out.list.size();
            check(ok, where + ": the plugin and the engine differ in block " + std::to_string(block));
        }
        p.close();
    }
    check(notes > 400, "enough notes to compare");

    // On the beat, exactly the latency later
    Instance p(module.factory, module.info.class_id);
    p.set("Pattern", kPatternUp);
    p.set("Rhythm", 1);         // quarter notes
    p.set("Humanise", 0);
    p.block();                  // the settings reach the engine
    std::vector<std::pair<long, int>> heard;
    for (int block = 0; block < 600; ++block) {
        p.transport(true, block * 256 / 24000.0);
        if (block == 0)
            for (const int n : {60, 64, 67})
                p.note(true, n);
        p.block();
        for (const v3_event& e : p.out.list)
            if (e.type == V3_EVENT_NOTE_ON)
                heard.push_back({block * 256L + e.sample_offset, e.note_on.pitch});
    }
    bool onTime = heard.size() >= 6;
    for (size_t i = 0; i < heard.size(); ++i)
        onTime = onTime && std::abs(heard[i].first - (long(i) * 24000 + 960)) <= 1 && heard[i].second == Notes{60, 64, 67}[i % 3];
    check(onTime, "quarter notes on the beat");
    checkSilent(p);

    // Restarting the plugin with keys down leaves nothing on
    int sounding = 0;
    const auto count = [&] { sounding += int(p.pitches(V3_EVENT_NOTE_ON).size()) - int(p.pitches(V3_EVENT_NOTE_OFF).size()); };
    p.set("Note Length", kRing);
    for (int block = 600; block < 800; ++block) {
        p.transport(true, block * 256 / 24000.0);
        p.block();
        count();
    }
    check(sounding > 0, "ringing notes");
    p.setActive(false);
    p.setActive(true);
    p.transport(false, 0);
    p.block();
    check(!p.pitches(V3_EVENT_NOTE_OFF).empty() && p.pitches(V3_EVENT_NOTE_ON).empty(), "restart releases notes");

    // Controllers and pitch bend come through, as late as the notes
    p.set("Lookahead", 0);
    p.block();
    check(p.latency() == 0, "latency follows the lookahead");
    p.controllerPoints(1, {{50, 0.1}, {100, 0.2}});
    p.block();
    const auto isControllerAt = [&](size_t i, int frame) {      // the engine's rounding can move it by a sample
        const v3_event& e = p.out.list[i];
        return e.type == V3_EVENT_LEGACY_MIDI_CC_OUT && e.midi_cc_out.cc_number == 1 && std::abs(e.sample_offset - frame) <= 1;
    };
    check(p.out.list.size() == 2 && isControllerAt(0, 50) && isControllerAt(1, 100), "controllers pass through");
    checkPitchBend(p);

    // Save, then load into a second instance
    const std::map<std::string, double> saved = {
        {"Pattern", 14}, {"Rhythm", 27}, {"Speed", 5}, {"Latch", 1}, {"Pattern Start", 1}, {"Bass Line", 2}, {"Note Length", 3},
        {"Swing Source", 1}, {"Swing", 65}, {"Humanise", 85}, {"Seed", 987654}, {"Arp Channel", 5}, {"Bass Channel", 16}, {"Lookahead", 37}};
    Instance q(module.factory, module.info.class_id);
    checkSaved(p, q, saved);
    check(q.latency() == 1776, "latency after loading");
    q.close();
    p.close();

    std::printf("plugin_test: %d failures\n", failures);
    return failures ? 1 : 0;
}
