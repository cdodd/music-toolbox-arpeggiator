#include "Patterns.hpp"
#include <algorithm>
#include <cmath>

const char* const kPatternNames[kNumPatterns] = {
    "Off (block chords)", "Up", "Down", "Up-down", "Down-up", "Up 2 octaves", "Down 2 octaves", "Up-down 2 octaves",
    "Bounce", "Root pedal", "Inside-out", "Outside-in", "Skip (broken thirds)", "Alberti", "Random", "Random walk",
};
const char* const kPatternShortNames[kNumPatterns] = {
    "Block chords", "Up", "Down", "Up-down", "Down-up", "Up 2 oct", "Down 2 oct", "Up-down 2 oct",
    "Bounce", "Root pedal", "Inside-out", "Outside-in", "Broken thirds", "Alberti", "Random", "Random walk",
};

Order patternOrder(int pattern, int n, Random& random)
{
    Order out;
    const auto up = [&](int from, int to) { for (int i = from; i < to; ++i) out.add(i); };       // from <= i < to
    const auto down = [&](int from, int to) { for (int i = from; i > to; --i) out.add(i); };     // from >= i > to
    if (n <= 1) {
        up(0, n);
        return out;
    }

    switch (pattern) {
    default:
        up(0, n);
        break;
    case kPatternDown:
        down(n - 1, -1);
        break;
    case kPatternUpDown:
        up(0, n);
        down(n - 2, 0);
        break;
    case kPatternDownUp:
        down(n - 1, -1);
        up(1, n - 1);
        break;
    case kPatternUp2:
    case kPatternDown2:
    case kPatternUpDown2: {
        // From four notes up, the octave above starts on the second note
        int both[kMaxChord * 2], count = 0;
        for (int i = 0; i < n; ++i)
            both[count++] = i;
        for (int i = n > 3 ? 1 : 0; i < n; ++i)
            both[count++] = i + n;
        if (pattern != kPatternDown2)
            for (int i = 0; i < count; ++i)
                out.add(both[i]);
        if (pattern == kPatternDown2)
            for (int i = count - 1; i >= 0; --i)
                out.add(both[i]);
        if (pattern == kPatternUpDown2)
            for (int i = count - 2; i > 0; --i)
                out.add(both[i]);
        break;
    }
    case kPatternBounce:
    case kPatternOutsideIn:
        for (int low = 0, high = n - 1; low <= high; ++low, --high) {
            out.add(low);
            if (low != high)
                out.add(high);
        }
        break;
    case kPatternRootPedal:
        for (int i = 1; i < n; ++i) {
            out.add(0);
            out.add(i);
        }
        break;
    case kPatternInsideOut: {
        up(0, n);
        const auto twiceFromMiddle = [n](int i) { return std::abs(2 * i - (n - 1)); };
        std::sort(out.notes, out.notes + n, [&](int a, int b) {
            const int da = twiceFromMiddle(a), db = twiceFromMiddle(b);
            return da != db ? da < db : a < b;
        });
        break;
    }
    case kPatternSkip:
        for (int i = 0; i < n; i += 2)
            out.add(i);
        for (int i = 1; i < n; i += 2)
            out.add(i);
        break;
    case kPatternAlberti:
        out.add(0);
        out.add(n - 1);
        out.add(n < 3 ? 0 : (n - 1) / 2);
        out.add(n - 1);
        break;
    case kPatternRandom:
        up(0, n);
        for (int i = n - 1; i > 0; --i)
            std::swap(out.notes[i], out.notes[int(random.next() * (i + 1))]);
        break;
    case kPatternRandomWalk: {
        int at = 0;
        out.add(0);
        for (int i = 1; i < n * 2; ++i) {
            at = std::clamp(at + (random.next() < 0.5 ? -1 : 1), 0, n - 1);
            out.add(at);
        }
        break;
    }
    }
    return out;
}

Order patternPitches(int pattern, const uint8_t* chord, int n, Random& random)
{
    Order out = patternOrder(pattern, n, random);
    for (int i = 0; i < out.count; ++i) {
        const int v = out.notes[i];
        out.notes[i] = int16_t(v < n ? chord[v] : chord[v - n] + 12);
    }
    return out;
}
