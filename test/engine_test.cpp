// Checks the engine's behaviour, the patterns and the chord names. Exits with 1 if anything fails.
#include "ChordNames.hpp"
#include "Engine.hpp"
#include "NoteNames.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string& what)
{
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

using Notes = std::vector<int>;
constexpr double kRate = 48000;
constexpr uint32_t kFrames = 240;           // at 120 bpm, 100 blocks are a quarter note

struct Heard {
    long block;
    bool on;
    int channel, pitch, velocity;
    double beat;                            // since the start, less the lookahead
};

// Plays the engine at 120 bpm with quarter notes going up, and nothing random
struct Rig : MidiSink {
    std::unique_ptr<Engine> engine = std::make_unique<Engine>();
    Settings& s = engine->settings;
    std::vector<MidiMessage> queue;
    std::vector<Heard> heard;
    int sounding[16][128] = {};
    long blocks = 0;
    bool playing = false;
    double position = 0;

    Rig()
    {
        engine->setSampleRate(kRate);
        s.pattern = kPatternUp;
        s.rhythm = 1;
        s.humanise = 0;
    }
    void send(const MidiMessage& m) override
    {
        const int status = m.data[0] & 0xF0, channel = m.data[0] & 15, pitch = m.data[1];
        if (status != 0x90 && status != 0x80)
            return;
        const bool on = status == 0x90;
        sounding[channel][pitch] += on ? 1 : -1;
        const double beat = (blocks * double(kFrames) + m.frame - engine->latency()) / 24000;
        heard.push_back({blocks, on, channel + 1, pitch, m.data[2], beat});
    }
    void key(bool on, const Notes& pitches, uint32_t frame = 0)
    {
        for (const int p : pitches)
            queue.push_back({frame, 3, {uint8_t(on ? 0x90 : 0x80), uint8_t(p), uint8_t(on ? 100 : 0)}});
    }
    void run(int count)
    {
        for (int i = 0; i < count; ++i) {
            engine->process(queue.data(), uint32_t(queue.size()), kFrames, {playing, position, 120}, blocks * kFrames / kRate, *this);
            queue.clear();
            position += 0.01;
            ++blocks;
        }
    }
    Notes played(int channel = 1) const
    {
        Notes out;
        for (const Heard& h : heard)
            if (h.on && h.channel == channel)
                out.push_back(h.pitch);
        return out;
    }
    int left() const
    {
        int n = 0;
        for (const auto& channel : sounding)
            for (const int c : channel)
                n += std::abs(c);
        return n;
    }
};

static Notes order(int pattern, int n)
{
    Random random;
    random.seed(2);
    const Order o = patternOrder(pattern, n, random);
    return Notes(o.notes, o.notes + o.count);
}

static void patterns()
{
    check(order(kPatternUp, 4) == Notes{0, 1, 2, 3}, "up");
    check(order(kPatternDown, 4) == Notes{3, 2, 1, 0}, "down");
    check(order(kPatternUpDown, 4) == Notes{0, 1, 2, 3, 2, 1}, "up-down");
    check(order(kPatternDownUp, 4) == Notes{3, 2, 1, 0, 1, 2}, "down-up");
    check(order(kPatternUp2, 3) == Notes{0, 1, 2, 3, 4, 5}, "up 2 octaves, 3 notes");
    check(order(kPatternUp2, 4) == Notes{0, 1, 2, 3, 5, 6, 7}, "up 2 octaves, 4 notes");
    check(order(kPatternDown2, 3) == Notes{5, 4, 3, 2, 1, 0}, "down 2 octaves");
    check(order(kPatternUpDown2, 3) == Notes{0, 1, 2, 3, 4, 5, 4, 3, 2, 1}, "up-down 2 octaves");
    check(order(kPatternBounce, 5) == Notes{0, 4, 1, 3, 2}, "bounce");
    check(order(kPatternRootPedal, 4) == Notes{0, 1, 0, 2, 0, 3}, "root pedal");
    check(order(kPatternInsideOut, 4) == Notes{1, 2, 0, 3}, "inside-out");
    check(order(kPatternSkip, 5) == Notes{0, 2, 4, 1, 3}, "skip");
    check(order(kPatternAlberti, 3) == Notes{0, 2, 1, 2}, "alberti");
    Notes shuffled = order(kPatternRandom, 6);
    std::sort(shuffled.begin(), shuffled.end());
    check(shuffled == Notes{0, 1, 2, 3, 4, 5}, "random plays every note once");
    for (int p = 0; p < kNumPatterns; ++p)
        for (int n = 1; n <= kMaxChord; ++n) {
            const Notes o = order(p, n);
            check(!o.empty() && *std::min_element(o.begin(), o.end()) >= 0 && *std::max_element(o.begin(), o.end()) < n * 2, "order in range");
        }
}

static void rhythms()
{
    for (int i = 0; i < kNumRhythms; ++i) {
        const Rhythm& r = rhythm(i);
        const Step& last = r.steps[r.count - 1];
        check(r.count > 0 && r.count <= kMaxSteps && std::abs(last.start + last.beats - r.bar) < 1e-9, std::string("fills its bar: ") + kRhythmNames[i]);
    }
}

static void names()
{
    const auto name = [](std::vector<uint8_t> notes, int root) { return chordName(notes.data(), int(notes.size()), root); };
    check(name({60, 64, 67}, 0) == "C", "C");
    check(name({57, 60, 64, 67}, 9) == "Am7", "Am7");
    check(name({64, 67, 72}, 0) == "C/E", "C/E");
    check(name({60, 61, 62}, 0).empty(), "no name");
    check(noteName(60) == "C4" && noteName(0) == "C-1", "note names");
}

static void playing()
{
    const Notes chord = {60, 64, 67};
    {
        Rig r;                              // stopped: starts when the keys are pressed
        r.run(37);
        r.key(true, chord);
        r.run(450);
        check(r.played() == Notes{60, 64, 67, 60, 64}, "up, while stopped");
        for (size_t i = 0, k = 0; i < r.heard.size(); ++i)
            if (r.heard[i].on)
                check(std::abs(r.heard[i].beat - 0.37 - double(k++)) < 1e-3, "quarter notes from the key press");
        check(r.heard[0].velocity == 114 && r.heard[2].velocity == 86, "accents");
        r.key(false, chord);
        r.run(100);
        check(r.left() == 0, "all released");
    }
    {
        Rig r;                              // playing, locked to bars: waits for the beat
        r.playing = true;
        r.s.lockToBars = true;
        r.s.rhythm = 10;                    // offbeat 8ths
        r.key(true, chord);
        r.run(200);
        check(!r.heard.empty() && std::abs(r.heard[0].beat - 0.5) < 1e-3, "offbeat");
    }
    {
        Rig r;                              // a note that is slightly late still lands on the beat
        r.playing = true;
        r.s.lockToBars = true;
        r.run(99);
        r.key(true, {60}, 200);
        r.run(1);
        r.key(true, {64}, 100);
        r.run(50);
        check(r.heard.size() >= 1 && std::abs(r.heard[0].beat - 1) < 1e-3 && r.played() == Notes{60}, "late note joins the beat");
    }
    {
        Rig r;                              // latch
        r.s.latch = true;
        r.key(true, chord);
        r.run(20);
        r.key(false, chord);
        r.run(350);
        check(r.played() == Notes{60, 64, 67, 60}, "latch holds the chord");
        r.key(true, {50});
        r.run(20);
        check(r.played().back() == 50, "the next chord replaces it");
        r.s.latch = false;
        r.key(false, {50});
        r.run(100);
        check(r.left() == 0, "latch off releases it");
    }
    {
        Rig r;                              // bass
        r.s.bass = kBassFifth;
        r.key(true, {64, 67, 72});
        r.run(500);
        check(r.played(2) == Notes{48, 55, 48, 55}, "bass plays the root and fifth on each bar");
    }
    {
        Rig r;                              // ring, then all notes off
        r.s.noteLength = kRing;
        r.key(true, chord);
        r.run(350);
        check(r.left() == 3, "ringing notes");
        r.queue.push_back({0, 3, {0xB0, 123, 0}});
        r.run(10);
        check(r.left() == 0, "all notes off");
    }
    {
        Rig r;                              // jump while playing: the keys stay down
        r.playing = true;
        r.key(true, chord);
        r.run(150);
        r.position = 32;
        r.heard.clear();
        r.run(120);
        check(r.played().size() >= 2 && r.played()[0] == 60, "starts again after a jump");
    }
}

// Random playing and settings, then every key up: nothing may be left on
static void stuckNotes()
{
    std::mt19937 random(1);
    const auto upTo = [&](int n) { return int(random() % unsigned(n)); };
    for (int round = 0; round < 150; ++round) {
        Rig r;
        r.playing = upTo(2) != 0;
        bool down[128] = {};
        for (int i = 0; i < 1000; ++i) {
            const int p = 40 + upTo(40);
            if (upTo(8) == 0) {
                down[p] = !down[p];
                r.key(down[p], {p}, uint32_t(upTo(int(kFrames))));
            }
            switch (upTo(300)) {
            case 0: r.s.pattern = upTo(kNumPatterns); break;
            case 1: r.s.rhythm = upTo(kNumRhythms); break;
            case 2: r.s.speed = upTo(kNumSpeeds); break;
            case 3: r.s.latch = upTo(2) != 0; break;
            case 4: r.s.bass = upTo(kNumBassModes); break;
            case 5: r.s.noteLength = upTo(kNumNoteLengths); break;
            case 6: r.s.humanise = upTo(101); break;
            case 7: r.s.lookahead = upTo(101); break;
            case 8: r.s.bassChannel = 1 + upTo(2); break;
            case 9: r.s.arpChannel = 1 + upTo(2); break;
            case 10: r.playing = !r.playing; break;
            case 11: r.position = upTo(100); break;
            }
            r.run(1);
            for (const auto& channel : r.sounding)
                for (const int c : channel)
                    if (c < 0 || c > 1) {
                        check(false, "a note started twice or ended twice, round " + std::to_string(round));
                        return;
                    }
        }
        r.s.latch = false;
        for (int p = 0; p < 128; ++p)
            if (down[p])
                r.key(false, {p});
        r.run(100);
        check(r.left() == 0, "stuck notes, round " + std::to_string(round));
    }
}

int main()
{
    patterns();
    rhythms();
    names();
    playing();
    stuckNotes();
    std::printf("engine_test: %d failures\n", failures);
    return failures ? 1 : 0;
}
