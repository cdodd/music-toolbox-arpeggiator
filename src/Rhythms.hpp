// The 28 one-bar rhythms, and the speeds they can be played at.
#pragma once

constexpr int kNumRhythms = 28;
constexpr int kNumSpeeds = 8;
constexpr int kNormalSpeed = 3;
constexpr int kMaxSteps = 24;

struct Step {
    double start, beats;        // in quarter notes from the start of the rhythm
    bool rest, accent;
    bool stab;                  // plays the whole chord
    bool triplet;
};

struct Rhythm {
    double bar;                 // length in quarter notes
    double swing;               // the rhythm's own swing, 0 to 1
    double swingUnit;           // the note length that swings, in quarter notes
    int count;
    Step steps[kMaxSteps];
};

extern const char* const kRhythmNames[kNumRhythms];
extern const char* const kSpeedNames[kNumSpeeds];
extern const double kSpeeds[kNumSpeeds];

const Rhythm& rhythm(int index);
Rhythm scaled(const Rhythm& source, double speed);    // every time divided by speed
double swung(double time, double origin, double swing, double unit);
