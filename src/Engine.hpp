// The arpeggiator engine: MIDI in, arpeggio out. It knows nothing about plugin formats or the display.
//
// All positions are in quarter notes. Input is read at the host's position and played `lookahead`
// later, so notes that arrive slightly late still land on the beat and humanise can play early.
//
// Threads: process() and requestReset() belong to the audio side. Settings are atomic. The display
// calls view() and loggedNote(), and must do so from one thread only.
#pragma once
#include "Midi.hpp"
#include "Patterns.hpp"
#include "Rhythms.hpp"
#include <array>
#include <atomic>
#include <cstdint>

enum BassMode { kBassOff, kBassRoot, kBassFifth, kBassChord, kNumBassModes };
enum NoteLength { kShort, kNormal, kLegato, kRing, kNumNoteLengths };

struct Settings {
    std::atomic<int> pattern{kPatternUpDown};
    std::atomic<int> rhythm{6};
    std::atomic<int> speed{kNormalSpeed};
    std::atomic<bool> latch{false};
    std::atomic<bool> lockToBars{false};
    std::atomic<int> bass{kBassOff};
    std::atomic<int> noteLength{kNormal};
    std::atomic<bool> manualSwing{false};
    std::atomic<int> swing{0};              // percent, used when manualSwing is on
    std::atomic<int> humanise{30};          // percent
    std::atomic<int> seed{1};               // 0 to 999999
    std::atomic<int> arpChannel{1};         // 1 to 16
    std::atomic<int> bassChannel{2};
    std::atomic<int> lookahead{20};         // milliseconds
};

struct Transport {
    bool playing = false;
    double position = 0;                    // quarter notes from the start of the project
    double tempo = 120;                     // quarter notes per minute
};

// What the display needs to know, handed over once per block
struct EngineView {
    bool live = false;                      // a chord is sounding
    bool playing = false;
    double tempo = 120;

    int chordCount = 0;                     // the chord being played, or the last one, or an example
    uint8_t chord[kMaxChord] = {};
    int root = 0;                           // 0 to 11
    Order order;                            // of a live chord

    int pattern = 0, rhythm = 0, speed = kNormalSpeed, bass = 0, noteLength = 0;
    double swing = 0;

    // The next things to be scheduled
    double origin = 0;                      // where the rhythm's first step was
    double repeat = 0;                      // how many times the rhythm has been through
    int step = 0;
    uint32_t played = 0;                    // how far through the order
    double nextBar = 0;
    uint32_t logged = 0;                    // notes logged since the last jump, see loggedNote()

    // For working out what is being heard now, in seconds on the clock given to process()
    double made = 0, heard = 0;             // audio made so far; heard minus the clock
    double end = 0;                         // the position `made` stands for
    double from = 0;                        // where playing last started or jumped to
    uint32_t jumps = 0;
};

struct LoggedNote {
    double on = 0, off = 0;
    int pitch = 0, velocity = 0;
    bool bass = false, accent = false;
};

class Engine {
public:
    static constexpr int kLogSize = 2000;

    Engine();
    Settings settings;

    // ---- Audio side
    void setSampleRate(double rate) { fSampleRate = rate; }
    int latency() const;                    // in samples
    void requestReset() { fNeedReset = true; }
    // `clock` is any steadily running time in seconds
    void process(const MidiMessage* messages, uint32_t count, uint32_t frames, const Transport& transport,
                 double clock, MidiSink& out);

    // ---- Display side
    const EngineView& view();               // the latest; stays unchanged until the next call
    LoggedNote loggedNote(uint32_t index) const { return fLog[index % kLogSize].load(); }

private:
    enum class Key : uint8_t { kOn, kOff, kAllOff, kReread, kPhrase };
    struct KeyEvent {
        double time;
        Key kind;
        uint8_t pitch;
    };
    struct Through {
        double time;
        MidiMessage message;
    };
    struct Note {                           // scheduled or sounding
        bool active, sounding, bass;
        uint8_t channel, pitch, velocity;
        double on, off;
        double jitter, gate;
        uint32_t logIndex;
        int struckAt;                       // frame in this block, or -1
    };
    struct Output {
        uint32_t order;                     // sorts by frame, then releases before new notes
        MidiMessage message;
    };
    struct LogSlot {
        std::atomic<double> on{0}, off{0};
        std::atomic<uint32_t> packed{0};
        LoggedNote load() const;
    };

    static constexpr int kMaxNotes = 200, kMaxKeys = 1024, kMaxThrough = 2048;
    static constexpr int kMaxOutput = kMaxNotes * 4 + kMaxThrough;

    // Rhythm grid
    void loadRhythm();
    double stepTime(double repeat, int step) const;
    void seek(double time);
    void advanceStep();
    double nearestStep(double time, double back, double forward) const;

    // Keys
    void applyKey(Key kind, int pitch);
    void pushKey(double time, Key kind, int pitch);
    void queueReread(double time);
    void readInput(const MidiMessage* messages, uint32_t count);
    void updateChord(double time);
    void buildOrder();
    void guessRoot();

    // Playing
    void addNote(int channel, int pitch, int velocity, double on, double off, bool bass, double jitter, double gate);
    void playStep(double time, double beats, bool accent, bool stab);
    void playBass(double time, double length);
    void cutNotes(double time);
    void schedule();

    // Output
    int frameAt(double time) const;
    void push(int frame, int rank, MidiMessage message);
    void pushRelease(int frame, int rank, const Note& note);
    void logEnd(const Note& note, double end);
    void releaseAll();
    void emit(MidiSink& out);

    void reset(bool keepKeys);
    void reseed();
    void updateClock(double clock);
    void publish(double clock);

    // ---- This block
    double fSampleRate = 48000;
    double fPosition = 0, fPerSample = 0, fBlock = 0;
    uint32_t fFrames = 0;
    bool fPlaying = false, fWasPlaying = false, fNeedReset = true;
    double fTempo = 120;
    double fLookahead = 0, fEarliest = 0;           // no note can end before fEarliest
    double fHumaniseReach = 0, fSnapBack = 0, fSnapForward = 0;
    double fExpected = 0, fFreePosition = 0;

    // ---- Settings as of this block
    int fPattern = -1, fBass = 0, fLength = 0, fSeed = -1, fArpChannel = 0, fBassChannel = 1;
    double fHumanise = 0;
    bool fLatch = false, fLatchKnown = false;

    // ---- Rhythm
    int fRhythmIndex = -1, fSpeedIndex = -1;
    Rhythm fRhythm = {};                            // at the chosen speed
    double fMeasure = 4;                            // the rhythm's length at normal speed
    double fSwing = 0;
    double fOrigin = 0, fRepeat = 0, fNextBar = 0;
    int fStep = 0;
    double fFrontier = 0;                           // everything before this has been scheduled

    // ---- Keys and chord
    uint8_t fHeld[128] = {};
    bool fLatched[128] = {};
    int fHeldTotal = 0;
    KeyEvent fKeys[kMaxKeys];
    int fKeyCount = 0;
    double fLastKeyTime = 0, fGroupTime = 0, fLastUp = 0;
    int fInputHeld = 0, fPendingOn = 0;             // keys down at the input; key presses not yet applied
    bool fPressed = false, fReread = false;         // what the events being applied include
    uint8_t fChord[kMaxChord] = {};
    int fChordCount = 0, fRoot = 0;
    Order fOrder;
    uint32_t fPlayed = 0;
    double fLastBass = 0;
    Random fArpRandom, fHumaniseRandom;

    // ---- Output
    Note fNotes[kMaxNotes] = {};
    Through fThrough[kMaxThrough];
    int fThroughCount = 0;
    Output fOutput[kMaxOutput];
    int fOutputCount = 0;

    // ---- Display
    LogSlot fLog[kLogSize];
    uint32_t fLogged = 0;
    bool fAccent = false, fChordChanged = false, fJumping = false;
    EngineView fNow;                                // built here, then copied to a view
    double fClockMost = 0, fClockLearn = 0;
    int fClockPlaying = -1;
    // One view is being written, one read, and one waits between them
    EngineView fViews[3];
    int fWriting = 0, fReading = 1;
    std::atomic<int> fWaiting{2};                   // bit 2 is set when it is new
};
