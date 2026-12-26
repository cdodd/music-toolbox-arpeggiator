// The 16 arpeggio patterns: the order in which a chord's notes are played.
#pragma once
#include <cstdint>

enum PatternId {
    kPatternOff, kPatternUp, kPatternDown, kPatternUpDown, kPatternDownUp, kPatternUp2, kPatternDown2,
    kPatternUpDown2, kPatternBounce, kPatternRootPedal, kPatternInsideOut, kPatternOutsideIn, kPatternSkip,
    kPatternAlberti, kPatternRandom, kPatternRandomWalk,
    kNumPatterns
};
constexpr int kMaxChord = 32;
constexpr int kMaxOrder = kMaxChord * 4;

extern const char* const kPatternNames[kNumPatterns];
extern const char* const kPatternShortNames[kNumPatterns];

inline bool twoOctaves(int pattern) { return pattern >= kPatternUp2 && pattern <= kPatternUpDown2; }

// The same xorshift generator as the web app, so a seed gives the same result here
class Random {
public:
    void seed(uint32_t value) { fState = value * 2654435761u; if (fState == 0) fState = 1; }
    double next()
    {
        fState ^= fState << 13;
        fState ^= fState >> 17;
        fState ^= fState << 5;
        return fState / 4294967296.0;
    }

private:
    uint32_t fState = 1;
};

struct Order {
    int count = 0;
    int16_t notes[kMaxOrder];
    void add(int value) { if (count < kMaxOrder) notes[count++] = int16_t(value); }
};

// Positions in a chord of n notes, lowest first. n and above mean an octave up.
Order patternOrder(int pattern, int n, Random& random);

// The same, as MIDI pitches
Order patternPitches(int pattern, const uint8_t* chord, int n, Random& random);
