#include "Rhythms.hpp"
#include <array>
#include <cmath>

const char* const kRhythmNames[kNumRhythms] = {
    "Whole notes", "Quarter pulse", "Straight 8ths", "Driving 16ths", "Shuffle", "Swung 16ths", "Pop push",
    "Tresillo 3-3-2", "Trance 3-3-2 16ths", "Dembow", "Offbeat skank", "Gallop", "Reverse gallop", "Charleston",
    "Bossa nova", "Dotted skip", "Triplet 8ths", "Sextuplet cascade", "6/8 lilt", "6/8 siciliano", "6/8 lullaby",
    "Waltz (3/4)", "Flowing waltz (3/4)", "Ballad", "Heartbeat", "Harp roll", "Breathing", "Stab & arp",
};
const char* const kSpeedNames[kNumSpeeds] = {"x1/4", "x1/2", "x2/3", "x1", "x3/2", "x2", "x3", "x4"};
const double kSpeeds[kNumSpeeds] = {0.25, 0.5, 2.0 / 3.0, 1, 1.5, 2, 3, 4};

namespace {

// Notes: w h q 8 16 32, then . dotted, t triplet, > accent, * whole chord. A leading r is a rest.
struct Source {
    const char* steps;
    double bar, swing, swingUnit;
};
const Source kSources[kNumRhythms] = {
    {"h> h", 4, 0, 0.5},
    {"q> q q> q", 4, 0, 0.5},
    {"8> 8 8 8 8> 8 8 8", 4, 0, 0.5},
    {"16> 16 16 16 16> 16 16 16 16> 16 16 16 16> 16 16 16", 4, 0, 0.5},
    {"8> 8 8 8 8> 8 8 8", 4, 1, 0.5},
    {"16> 16 16 16 16> 16 16 16 16> 16 16 16 16> 16 16 16", 4, 0.55, 0.25},
    {"8> q 8 r8 8> q", 4, 0, 0.5},
    {"8.> 8. 8 8.> 8. 8", 4, 0, 0.5},
    {"16> 16 16 16> 16 16 16> 16 16> 16 16 16> 16 16 16> 16", 4, 0, 0.5},
    {"8.> 16 8> 8 8.> 16 8> 8", 4, 0, 0.5},
    {"r8 8> r8 8 r8 8> r8 8", 4, 0, 0.5},
    {"8> 16 16 8> 16 16 8> 16 16 8> 16 16", 4, 0, 0.5},
    {"16 16 8> 16 16 8> 16 16 8> 16 16 8>", 4, 0, 0.5},
    {"q.> 8> rh", 4, 0, 0.5},
    {"q.> 8 r8 q> 8", 4, 0, 0.5},
    {"8.> 16 8. 16 8.> 16 8. 16", 4, 0, 0.5},
    {"8t> 8t 8t 8t> 8t 8t 8t> 8t 8t 8t> 8t 8t", 4, 0, 0.5},
    {"16t> 16t 16t 16t 16t 16t 16t> 16t 16t 16t 16t 16t 16t> 16t 16t 16t 16t 16t 16t> 16t 16t 16t 16t 16t", 4, 0, 0.5},
    {"8> 8 8 8> 8 8", 3, 0, 0.5},
    {"q> 8 q> 8", 3, 0, 0.5},
    {"q.> 8 8 8", 3, 0, 0.5},
    {"q> q q", 3, 0, 0.5},
    {"8> 8 8 8 8 8", 3, 0, 0.5},
    {"q.> 8 h", 4, 0, 0.5},
    {"8> 8 rq rh", 4, 0, 0.5},
    {"16> 16 16 16 q h", 4, 0, 0.5},
    {"h.> q", 4, 0, 0.5},
    {"q*> 8 8 q 8 8", 4, 0, 0.5},
};

Rhythm parse(const Source& source)
{
    Rhythm r = {};
    r.bar = source.bar;
    r.swing = source.swing;
    r.swingUnit = source.swingUnit;
    double time = 0;
    for (const char* p = source.steps; *p;) {
        Step step = {};
        if (*p == 'r') {
            step.rest = true;
            ++p;
        }
        double beats = 0;
        switch (*p) {
        case 'w': beats = 4; p += 1; break;
        case 'h': beats = 2; p += 1; break;
        case 'q': beats = 1; p += 1; break;
        case '8': beats = 0.5; p += 1; break;
        case '1': beats = 0.25; p += 2; break;
        case '3': beats = 0.125; p += 2; break;
        }
        int dots = 0;
        for (; *p && *p != ' '; ++p) {
            dots += *p == '.';
            step.triplet |= *p == 't';
            step.accent |= *p == '>';
            step.stab |= *p == '*';
        }
        beats *= dots == 1 ? 1.5 : dots == 2 ? 1.75 : 1.0;
        if (step.triplet)
            beats = beats * 2 / 3;
        step.start = time;
        step.beats = beats;
        time += beats;
        r.steps[r.count++] = step;
        while (*p == ' ')
            ++p;
    }
    return r;
}

const std::array<Rhythm, kNumRhythms> kRhythms = [] {
    std::array<Rhythm, kNumRhythms> all;
    for (int i = 0; i < kNumRhythms; ++i)
        all[i] = parse(kSources[i]);
    return all;
}();

}  // namespace

const Rhythm& rhythm(int index) { return kRhythms[index]; }

Rhythm scaled(const Rhythm& source, double speed)
{
    Rhythm r = source;
    r.bar /= speed;
    r.swingUnit /= speed;
    for (int i = 0; i < r.count; ++i) {
        r.steps[i].start /= speed;
        r.steps[i].beats /= speed;
    }
    return r;
}

// Every second unit moves later, by up to a third of its length
double swung(double time, double origin, double swing, double unit)
{
    if (swing <= 0)
        return time;
    const double pair = unit * 2, r = time - origin;
    const double within = r - std::floor(r / pair + 1e-9) * pair;
    return std::abs(within - unit) < 1e-6 ? time + swing * unit / 3 : time;
}
