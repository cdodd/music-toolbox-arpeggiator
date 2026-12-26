#include "Engine.hpp"
#include <algorithm>
#include <cmath>

namespace {
constexpr double kTiny = 1e-6;                  // positions closer than this are the same
constexpr double kForever = 1e12;
constexpr double kSixteenth = 0.25;
constexpr double kShortest = 0.05;              // shortest arpeggio note
constexpr double kBassGate = 0.98;
constexpr int kBassVelocity = 79;
constexpr int kBassLow = 40;                    // bass roots are placed in the octave from E2
constexpr int kNewView = 4;
}

Engine::Engine()
{
    // Shown until the first chord is played: Am7
    const uint8_t example[] = {57, 60, 64, 67};
    std::copy(std::begin(example), std::end(example), fNow.chord);
    fNow.chordCount = 4;
    fNow.root = 9;
    for (EngineView& v : fViews)
        v = fNow;
}

int Engine::latency() const
{
    return int(std::floor(std::clamp(settings.lookahead.load(), 0, 100) / 1000.0 * fSampleRate + 0.5));
}

// ---- The rhythm grid -------------------------------------------------------------------------------
// It starts at fOrigin: the start of the project, or where a phrase began.

void Engine::loadRhythm()
{
    const int index = std::clamp(settings.rhythm.load(), 0, kNumRhythms - 1);
    const int speed = std::clamp(settings.speed.load(), 0, kNumSpeeds - 1);
    if (index != fRhythmIndex || speed != fSpeedIndex) {
        fRhythm = scaled(rhythm(index), kSpeeds[speed]);
        fRhythmIndex = index;
        fSpeedIndex = speed;
    }
    fMeasure = rhythm(index).bar;               // bars keep their length at any speed, for the bass
    fSwing = settings.manualSwing ? std::clamp(settings.swing.load(), 0, 100) / 100.0 : fRhythm.swing;
}

double Engine::stepTime(double repeat, int step) const
{
    return fOrigin + repeat * fRhythm.bar + fRhythm.steps[step].start;
}

void Engine::advanceStep()
{
    if (++fStep >= fRhythm.count) {
        fStep = 0;
        fRepeat += 1;
    }
}

void Engine::seek(double time)
{
    fNextBar = fOrigin + std::ceil((time - fOrigin - kTiny) / fMeasure) * fMeasure;
    fRepeat = std::floor((time - fOrigin) / fRhythm.bar) - 1;
    fStep = 0;
    while (stepTime(fRepeat, fStep) < time - kTiny)
        advanceStep();
}

// The step nearest to time, at most `back` earlier or `forward` later; -kForever if there is none
double Engine::nearestStep(double time, double back, double forward) const
{
    double best = -kForever, distance = kForever;
    for (double b = std::floor((time - back - fOrigin) / fRhythm.bar); fOrigin + b * fRhythm.bar <= time + forward + kTiny; b += 1)
        for (int k = 0; k < fRhythm.count; ++k) {
            const double start = stepTime(b, k);
            if (start >= time - back - kTiny && start <= time + forward + kTiny && std::abs(start - time) < distance) {
                distance = std::abs(start - time);
                best = start;
            }
        }
    return best;
}

// ---- The chord ---------------------------------------------------------------------------------------

void Engine::buildOrder()
{
    fOrder = patternPitches(fPattern, fChord, fChordCount, fArpRandom);
    fPlayed = 0;
    fChordChanged = true;
}

// The note with a third and a fifth above it; the lowest wins a tie
void Engine::guessRoot()
{
    bool has[12] = {};
    for (int i = 0; i < fChordCount; ++i)
        has[fChord[i] % 12] = true;
    fRoot = fChord[0] % 12;
    double best = -1;
    for (int i = 0; i < fChordCount; ++i) {
        const int pc = fChord[i] % 12;
        double score = i == 0 ? 0.5 : 0;
        if (has[(pc + 4) % 12] || has[(pc + 3) % 12])
            score += 3;
        if (has[(pc + 7) % 12])
            score += 2;
        else if (has[(pc + 6) % 12] || has[(pc + 8) % 12])
            score += 1;
        if (score > best) {
            best = score;
            fRoot = pc;
        }
    }
}

// Called once everything that happened at `time` has been applied to the keys
void Engine::updateChord(double time)
{
    uint8_t notes[kMaxChord];
    int count = 0;
    for (int i = 0; i < 128 && count < kMaxChord; ++i)
        if (fLatch ? fLatched[i] : fHeld[i] > 0)
            notes[count++] = uint8_t(i);

    const bool same = count == fChordCount && std::equal(notes, notes + count, fChord);
    const bool thinned = !fPressed && count > 0 && !same && std::includes(fChord, fChord + fChordCount, notes, notes + count);
    const auto take = [&] {
        std::copy(notes, notes + count, fChord);
        fChordCount = count;
    };

    if (thinned) {
        // Fingers were only lifted: carry on with fewer notes, without striking again
        take();
        const uint32_t played = fPlayed;
        buildOrder();
        fPlayed = played;
        guessRoot();
    } else if (!same || fPressed) {
        cutNotes(time);
        take();
        if (count > 0) {
            buildOrder();
            guessRoot();
            // A chord pressed in the middle of a step is struck straight away
            const int k = fStep > 0 ? fStep - 1 : fRhythm.count - 1;
            const Step& step = fRhythm.steps[k];
            const double start = stepTime(fStep > 0 ? fRepeat : fRepeat - 1, k), end = start + step.beats;
            if (!fReread && time > start + kTiny && time < end - kTiny && !step.triplet && !step.rest)
                playStep(time, end - time, true, step.stab);
            const double barEnd = fOrigin + (std::floor((time - fOrigin + kTiny) / fMeasure) + 1) * fMeasure;
            playBass(time, barEnd - time);
        }
    }
    fPressed = fReread = false;
}

// ---- Playing -------------------------------------------------------------------------------------------

void Engine::addNote(int channel, int pitch, int velocity, double on, double off, bool bass, double jitter, double gate)
{
    if (pitch < 0 || pitch > 127)
        return;
    for (Note& n : fNotes) {
        if (n.active)
            continue;
        n = {true, false, bass, uint8_t(channel), uint8_t(pitch), uint8_t(velocity), on, off, jitter, gate, fLogged, -1};
        LogSlot& slot = fLog[fLogged % kLogSize];
        slot.on.store(on, std::memory_order_relaxed);
        slot.off.store(off, std::memory_order_relaxed);
        slot.packed.store(uint32_t(pitch) | uint32_t(velocity) << 8 | uint32_t(bass) << 16 | uint32_t(fAccent) << 17,
                          std::memory_order_relaxed);
        ++fLogged;
        return;
    }
}

LoggedNote Engine::LogSlot::load() const
{
    const uint32_t p = packed.load(std::memory_order_relaxed);
    return {on.load(std::memory_order_relaxed), off.load(std::memory_order_relaxed),
            int(p & 127), int(p >> 8 & 127), (p >> 16 & 1) != 0, (p >> 17 & 1) != 0};
}

// Tell the display when a note really ends, unless its log entry has been reused
void Engine::logEnd(const Note& note, double end)
{
    if (fLogged - note.logIndex <= uint32_t(kLogSize))
        fLog[note.logIndex % kLogSize].off.store(end, std::memory_order_relaxed);
}

void Engine::playStep(double time, double beats, bool accent, bool stab)
{
    const double start = swung(time, fOrigin, fSwing, fRhythm.swingUnit);
    const double stop = swung(time + beats, fOrigin, fSwing, fRhythm.swingUnit);
    const double gate = fLength == kShort ? 0.35 : fLength == kNormal ? 0.85 : 1.0;
    const double length = fLength == kRing ? kForever : std::max(kShortest, (stop - start) * gate);
    double jitter = 0, level = accent ? 0.9 : 0.68;
    if (fHumanise > 0) {
        jitter = (fHumaniseRandom.next() - 0.5) * 0.04 * fHumanise;
        level += (fHumaniseRandom.next() - 0.5) * 0.25 * fHumanise;
    }
    const int velocity = std::clamp(int(std::floor(std::clamp(level, 0.2, 1.0) * 127 + 0.5)), 1, 127);
    const double on = start + jitter;
    fAccent = accent;
    if (fPattern == kPatternOff || stab) {
        for (int i = 0; i < fChordCount; ++i)
            addNote(fArpChannel, fChord[i], velocity, on, on + length, false, jitter, gate);
    } else {
        addNote(fArpChannel, fOrder.notes[fPlayed % uint32_t(fOrder.count)], velocity, on, on + length, false, jitter, gate);
        ++fPlayed;
    }
}

void Engine::playBass(double time, double length)
{
    if (fBass == kBassOff || fChordCount == 0)
        return;
    const auto play = [&](int pitch) {
        addNote(fBassChannel, pitch, kBassVelocity, time, time + length * kBassGate, true, 0, kBassGate);
    };
    if (fBass == kBassChord) {
        for (int i = 0; i < fChordCount; ++i)
            play(fChord[i] - 12);
    } else {
        const int root = kBassLow + (fRoot - kBassLow % 12 + 12) % 12;
        play(root);
        if (fBass == kBassFifth)
            play(root + 7);
    }
    fLastBass = time;
}

// The chord changed or was released: its notes end where they would have if the step had been that short
void Engine::cutNotes(double time)
{
    for (Note& n : fNotes) {
        if (!n.active)
            continue;
        const double end = n.bass ? n.on + std::max(0.0, (time - n.on) * n.gate)
                                  : n.on + std::max(kShortest, (time - (n.on - n.jitter)) * n.gate);
        const double possible = std::max(end, fEarliest);
        if (possible < n.off) {
            n.off = possible;
            logEnd(n, possible);
        }
    }
}

// ---- Keys ------------------------------------------------------------------------------------------------

void Engine::applyKey(Key kind, int pitch)
{
    switch (kind) {
    case Key::kOn:
        if (fHeldTotal == 0)                    // the first key after letting go starts a new latched chord
            std::fill(std::begin(fLatched), std::end(fLatched), false);
        if (fHeld[pitch] < 255) {
            ++fHeld[pitch];
            ++fHeldTotal;
        }
        fLatched[pitch] = true;
        break;
    case Key::kOff:
        if (fHeld[pitch] > 0) {
            --fHeld[pitch];
            --fHeldTotal;
        }
        break;
    case Key::kAllOff:
        std::fill(std::begin(fHeld), std::end(fHeld), uint8_t(0));
        std::fill(std::begin(fLatched), std::end(fLatched), false);
        fHeldTotal = 0;
        break;
    case Key::kReread:
    case Key::kPhrase:
        break;
    }
}

void Engine::pushKey(double time, Key kind, int pitch)
{
    if (fKeyCount < kMaxKeys)
        fKeys[fKeyCount++] = {time, kind, uint8_t(pitch)};
}

// Read the chord again: latch was switched, or the transport jumped. This never strikes in mid-step.
void Engine::queueReread(double time)
{
    fLastKeyTime = std::max({time, fFrontier, fLastKeyTime});
    pushKey(fLastKeyTime, Key::kReread, 0);
}

void Engine::readInput(const MidiMessage* messages, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        const MidiMessage& m = messages[i];
        const int status = m.data[0] & 0xF0, pitch = m.data[1] & 127;
        const double time = fPosition + m.frame * fPerSample;
        const bool on = status == 0x90 && m.data[2] > 0;
        const bool off = status == 0x80 || (status == 0x90 && m.data[2] == 0);
        const bool allOff = status == 0xB0 && (m.data[1] == 123 || m.data[1] == 120);
        if (!on && !off && !allOff) {
            if (fThroughCount < kMaxThrough)
                fThrough[fThroughCount++] = {time, m};
            continue;
        }
        if (fKeyCount >= kMaxKeys - 1)
            continue;

        // The first key after silence starts a phrase: the rhythm begins at its first step, right here.
        // Silence is every key up for a 1/16 note, and no latched chord still playing.
        const bool phrase = on && fInputHeld == 0 && fPendingOn == 0 && (!fLatch || fChordCount == 0)
                            && time - fLastUp >= kSixteenth && (!fPlaying || !settings.lockToBars);
        double at;
        if (phrase) {
            at = std::max(time, fFrontier);
            for (int k = 0; k < fKeyCount; ++k)     // releases of the last chord that were moved to a later step
                fKeys[k].time = std::min(fKeys[k].time, at);
            pushKey(at, Key::kPhrase, 0);
            if (!fPlaying)
                fClockPlaying = -1;                 // played live: time the playhead afresh
        } else {
            // Notes near a step land on it, and notes played together stay together
            if (fGroupTime > -kForever && std::abs(time - fGroupTime) <= fSnapBack + kTiny) {
                at = fGroupTime;
            } else {
                const double step = nearestStep(time, fSnapBack, fSnapForward);
                at = step > -kForever ? step : time;
            }
            at = std::max({at, fFrontier, fLastKeyTime});
        }
        fGroupTime = fLastKeyTime = at;
        pushKey(at, on ? Key::kOn : off ? Key::kOff : Key::kAllOff, pitch);

        if (on) {
            ++fInputHeld;
            ++fPendingOn;
        } else if (off) {
            fInputHeld = std::max(0, fInputHeld - 1);
            if (fInputHeld == 0)
                fLastUp = time;
        } else {
            fInputHeld = 0;
            fLastUp = time;
        }
    }
}

// ---- Scheduling ----------------------------------------------------------------------------------------------

// Works through keys, bar lines and steps in time order, up to the end of this block
void Engine::schedule()
{
    const double until = fPosition + fBlock - fLookahead + fHumaniseReach;
    int next = 0;
    for (int guard = 0; guard < 5000; ++guard) {
        const double key = next < fKeyCount ? fKeys[next].time : kForever;
        const double step = stepTime(fRepeat, fStep);
        if (key >= until && step >= until && fNextBar >= until)
            break;
        if (key <= step + kTiny && key <= fNextBar + kTiny) {
            for (; next < fKeyCount && fKeys[next].time <= key + kTiny; ++next) {
                const KeyEvent& e = fKeys[next];
                applyKey(e.kind, e.pitch);
                if (e.kind == Key::kOn) {
                    fPressed = true;
                    fPendingOn = std::max(0, fPendingOn - 1);
                } else if (e.kind == Key::kReread) {
                    fReread = true;
                } else if (e.kind == Key::kPhrase) {
                    fOrigin = e.time;
                    seek(fOrigin);
                    reseed();
                    fLastBass = -kForever;
                }
            }
            updateChord(key);
        } else if (fNextBar <= step + kTiny) {
            if (std::abs(fLastBass - fNextBar) > kTiny)
                playBass(fNextBar, fMeasure);
            fNextBar += fMeasure;
        } else {
            const Step& s = fRhythm.steps[fStep];
            if (fChordCount > 0 && !s.rest)
                playStep(step, s.beats, s.accent, s.stab);
            advanceStep();
        }
    }
    fFrontier = std::max(fFrontier, until);
    std::copy(fKeys + next, fKeys + fKeyCount, fKeys);
    fKeyCount -= next;
}

// ---- Output ----------------------------------------------------------------------------------------------------

int Engine::frameAt(double time) const
{
    const double frame = std::floor((time - (fPosition - fLookahead)) / fPerSample);
    return int(std::max(0.0, std::min(double(fFrames) - 1, frame)));
}

// Rank orders what happens on one frame: 0 releases, 1 controllers, 2 new notes, 3 releases of those
void Engine::push(int frame, int rank, MidiMessage message)
{
    if (fOutputCount >= kMaxOutput)
        return;
    message.frame = uint32_t(frame);
    fOutput[fOutputCount++] = {uint32_t(frame * 4 + rank), message};
}

void Engine::pushRelease(int frame, int rank, const Note& note)
{
    push(frame, rank, {0, 3, {uint8_t(0x80 | note.channel), note.pitch, 0}});
}

void Engine::releaseAll()
{
    for (Note& n : fNotes) {
        if (n.active && n.sounding)
            pushRelease(0, 0, n);
        n.active = false;
    }
}

void Engine::emit(MidiSink& out)
{
    const double end = fPosition - fLookahead + fBlock;

    // Notes that were already sounding
    for (Note& n : fNotes) {
        n.struckAt = -1;
        if (!n.active || !n.sounding || n.off >= end)
            continue;
        // If the same key is struck again before this release, the next part ends it instead
        const bool struckAgain = std::any_of(std::begin(fNotes), std::end(fNotes), [&](const Note& m) {
            return m.active && !m.sounding && m.channel == n.channel && m.pitch == n.pitch && m.on < end && m.on <= n.off;
        });
        if (!struckAgain) {
            pushRelease(frameAt(n.off), 0, n);
            n.active = false;
        }
    }

    // New notes, earliest first
    for (;;) {
        Note* n = nullptr;
        for (Note& m : fNotes)
            if (m.active && !m.sounding && m.on < end && (!n || m.on < n->on))
                n = &m;
        if (!n)
            break;
        const int frame = frameAt(n->on);
        bool merged = false;
        for (Note& m : fNotes) {
            if (&m == n || !m.active || !m.sounding || m.channel != n->channel || m.pitch != n->pitch)
                continue;
            if (m.struckAt == frame) {
                // Struck at this very moment already, by arpeggio and bass on one channel: keep the longer
                merged = true;
                if (n->off > m.off) {
                    if (m.off > kForever / 2)
                        logEnd(m, n->on);
                    m.off = n->off;
                    m.logIndex = n->logIndex;
                } else if (n->off > kForever / 2) {
                    logEnd(*n, n->on);
                }
            } else {
                // The key is still sounding: release it first
                const int release = std::max(std::max(0, m.struckAt), std::min(frame, frameAt(m.off)));
                pushRelease(release, release == m.struckAt ? 3 : 0, m);
                if (m.off > n->on)
                    logEnd(m, n->on);
                m.active = false;
            }
        }
        if (merged) {
            n->active = false;
        } else {
            push(frame, 2, {0, 3, {uint8_t(0x90 | n->channel), n->pitch, n->velocity}});
            n->sounding = true;
            n->struckAt = frame;
        }
    }

    // New notes that also end in this block
    for (Note& n : fNotes)
        if (n.active && n.sounding && n.struckAt >= 0 && n.off < end) {
            pushRelease(std::max(n.struckAt, frameAt(n.off)), 3, n);
            n.active = false;
        }

    // Controllers, pitch bend and pressure, delayed like the notes
    int kept = 0;
    for (int i = 0; i < fThroughCount; ++i) {
        if (fThrough[i].time < end) {
            push(frameAt(fThrough[i].time), 1, fThrough[i].message);
        } else {
            fThrough[kept++] = fThrough[i];
        }
    }
    fThroughCount = kept;

    // Nearly in order already, so an insertion sort is quick. It keeps equals in the order they were added.
    for (int i = 1; i < fOutputCount; ++i) {
        const Output o = fOutput[i];
        int j = i;
        for (; j > 0 && fOutput[j - 1].order > o.order; --j)
            fOutput[j] = fOutput[j - 1];
        fOutput[j] = o;
    }
    for (int i = 0; i < fOutputCount; ++i)
        out.send(fOutput[i].message);
}

// ---- Blocks --------------------------------------------------------------------------------------------------------

void Engine::reseed()
{
    fArpRandom.seed(uint32_t(fSeed + 1));
    fHumaniseRandom.seed(uint32_t(fSeed + 7));
}

// keepKeys: keys that are down stay down, because the transport started, looped or jumped
void Engine::reset(bool keepKeys)
{
    fEarliest = fPosition - fLookahead;
    releaseAll();
    fLogged = 0;
    fJumping = true;
    if (keepKeys) {
        for (int i = 0; i < fKeyCount; ++i)     // as far as the keys are concerned, these have happened
            applyKey(fKeys[i].kind, fKeys[i].pitch);
    } else {
        std::fill(std::begin(fHeld), std::end(fHeld), uint8_t(0));
        fHeldTotal = 0;
    }
    fChordCount = 0;
    fOrder.count = 0;
    fPlayed = 0;
    fKeyCount = fThroughCount = 0;
    fLastKeyTime = fGroupTime = fLastBass = fLastUp = -kForever;
    fPressed = false;
    fInputHeld = fHeldTotal;
    fPendingOn = 0;
    fOrigin = 0;
    reseed();
    fFrontier = fPosition - fLookahead + fHumaniseReach;
    seek(fFrontier);
    if (fLatch || fHeldTotal > 0)
        queueReread(stepTime(fRepeat, fStep));  // the chord starts again on the first step
}

void Engine::process(const MidiMessage* messages, uint32_t count, uint32_t frames, const Transport& transport,
                     double clock, MidiSink& out)
{
    if (frames == 0 && count == 0)
        return;
    fOutputCount = 0;
    fFrames = frames;
    fTempo = std::clamp(transport.tempo, 1.0, 10000.0);
    fPerSample = fTempo / 60 / fSampleRate;
    fBlock = frames * fPerSample;
    fLookahead = latency() * fPerSample;

    // ---- Settings
    const int pattern = std::clamp(settings.pattern.load(), 0, kNumPatterns - 1);
    const int seed = settings.seed;
    fBass = settings.bass;
    fLength = settings.noteLength;
    fArpChannel = std::clamp(settings.arpChannel.load(), 1, 16) - 1;
    fBassChannel = std::clamp(settings.bassChannel.load(), 1, 16) - 1;
    fHumanise = std::clamp(settings.humanise.load(), 0, 100) / 100.0;
    fHumaniseReach = 0.02 * fHumanise;
    fSnapBack = std::max(0.0, fLookahead - fHumaniseReach);
    fSnapForward = std::min(0.06, std::max(fSnapBack, fLookahead + 0.02));

    const bool latch = settings.latch, latchChanged = latch != fLatch || !fLatchKnown;
    fLatch = latch;
    const int oldRhythm = fRhythmIndex, oldSpeed = fSpeedIndex, oldPattern = fPattern;
    loadRhythm();
    if (fSeed < 0)
        fSeed = seed;                           // the first block

    // ---- Position. While stopped, time runs freely so that chords still play.
    fPlaying = transport.playing;
    if (fPlaying) {
        fPosition = transport.position;
        if (fNeedReset || !fWasPlaying || std::abs(fPosition - fExpected) > 0.01)
            reset(!fNeedReset);
    } else {
        if (fWasPlaying)
            fFreePosition = 0;
        fPosition = fFreePosition;
        if (fNeedReset || fWasPlaying)
            reset(false);
    }
    fNeedReset = false;
    if (fRhythmIndex != oldRhythm || fSpeedIndex != oldSpeed)
        seek(fFrontier);
    if (latchChanged) {
        if (latch)                              // hold on to what is down now
            for (int i = 0; i < 128; ++i)
                fLatched[i] = fHeld[i] > 0;
        if (fLatchKnown)
            queueReread(fFrontier);
        fLatchKnown = true;
    }
    if (seed != fSeed) {
        fSeed = seed;
        reseed();
    }
    fPattern = pattern;
    if (pattern != oldPattern && oldPattern >= 0 && fChordCount > 0)
        buildOrder();

    readInput(messages, count);
    fEarliest = fPosition - fLookahead;
    schedule();
    emit(out);
    publish(clock);

    (fPlaying ? fExpected : fFreePosition) = fPosition + fBlock;
    fWasPlaying = fPlaying;
}

// ---- The display's side ----------------------------------------------------------------------------------------------

// Where is the sound now? A host may run this well before the block is heard (REAPER: 200 ms or so on
// tracks that aren't armed), so the newest block is not what is sounding. Measured in seconds of audio
// since loading: `made` has been made, and the clock plus `heard` has been heard. What is heard must
// already have been made, and that is what pins `heard` down.
void Engine::updateClock(double clock)
{
    const double length = fFrames / fSampleRate;
    if (int(fPlaying) != fClockPlaying || fNow.made - clock < fNow.heard - 0.5) {
        // Started, stopped, or audio was off: nothing is waiting to be heard
        fClockPlaying = fPlaying;
        fNow.heard = fNow.made - clock;
        fClockMost = 0;
        fClockLearn = clock + 1;
    } else if (fNow.made - clock < fNow.heard) {
        fClockMost += fNow.heard - (fNow.made - clock);     // heard later than thought
        fNow.heard = fNow.made - clock;
    }
    fNow.made += length;
    // The first second shows how much the host keeps waiting. More than that later on means some was
    // thrown away because the play position moved, or the clocks have drifted apart.
    const double lead = fNow.made - clock - fNow.heard;
    if (clock < fClockLearn)
        fClockMost = std::max(fClockMost, lead);
    else if (lead > fClockMost + length)
        fNow.heard += lead - fClockMost;
    fNow.end = fPosition - fLookahead + fBlock;
    if (fJumping) {
        fNow.from = fPosition - fLookahead;
        ++fNow.jumps;
        fJumping = false;
    }
}

void Engine::publish(double clock)
{
    fNow.live = fChordCount > 0;
    fNow.playing = fPlaying;
    fNow.tempo = fTempo;
    if (fNow.live && fChordChanged) {
        std::copy(fChord, fChord + fChordCount, fNow.chord);
        fNow.chordCount = fChordCount;
        fNow.root = fRoot;
        fNow.order = fOrder;
        fChordChanged = false;
    }
    fNow.pattern = fPattern;
    fNow.rhythm = fRhythmIndex;
    fNow.speed = fSpeedIndex;
    fNow.bass = fBass;
    fNow.noteLength = fLength;
    fNow.swing = fSwing;
    fNow.origin = fOrigin;
    fNow.repeat = fRepeat;
    fNow.step = fStep;
    fNow.played = fPlayed;
    fNow.nextBar = fNextBar;
    fNow.logged = fLogged;
    updateClock(clock);

    fViews[fWriting] = fNow;
    fWriting = fWaiting.exchange(fWriting | kNewView, std::memory_order_acq_rel) & ~kNewView;
}

const EngineView& Engine::view()
{
    if (fWaiting.load(std::memory_order_relaxed) & kNewView)
        fReading = fWaiting.exchange(fReading, std::memory_order_acq_rel) & ~kNewView;
    return fViews[fReading];
}
