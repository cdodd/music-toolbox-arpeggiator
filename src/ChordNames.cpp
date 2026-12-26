#include "ChordNames.hpp"
#include "NoteNames.hpp"
#include <initializer_list>

namespace {

constexpr int bits(std::initializer_list<int> semitones)
{
    int mask = 1;
    for (const int s : semitones)
        mask |= 1 << s;
    return mask;
}

struct Quality {
    int mask;               // semitones above the root
    const char* suffix;
};
const Quality kQualities[] = {
    {bits({4, 7}), ""},               {bits({4}), ""},
    {bits({3, 7}), "m"},              {bits({3}), "m"},
    {bits({4, 7, 10}), "7"},          {bits({4, 10}), "7"},
    {bits({4, 7, 11}), "maj7"},       {bits({4, 11}), "maj7"},
    {bits({3, 7, 10}), "m7"},         {bits({3, 10}), "m7"},
    {bits({3, 7, 11}), "m(maj7)"},
    {bits({3, 6}), "dim"},            {bits({4, 8}), "aug"},
    {bits({5, 7}), "sus4"},           {bits({2, 7}), "sus2"},
    {bits({5, 7, 10}), "7sus4"},
    {bits({3, 6, 10}), "m7b5"},       {bits({3, 6, 9}), "dim7"},
    {bits({4, 7, 9}), "6"},           {bits({3, 7, 9}), "m6"},
    {bits({2, 4, 7}), "add9"},        {bits({2, 3, 7}), "m(add9)"},
    {bits({2, 4, 7, 10}), "9"},       {bits({2, 4, 10}), "9"},
    {bits({2, 4, 7, 11}), "maj9"},    {bits({2, 4, 11}), "maj9"},
    {bits({2, 3, 7, 10}), "m9"},      {bits({2, 3, 10}), "m9"},
    {bits({2, 4, 5, 7, 10}), "11"},   {bits({2, 3, 5, 7, 10}), "m11"},
    {bits({7}), "5"},
};

}  // namespace

std::string chordName(const uint8_t* notes, int count, int root)
{
    // Try the likely root first, then each of the other notes
    for (int k = 0; k < count; ++k) {
        const int r = k == 0 ? root : notes[k] % 12;
        int mask = 0;
        for (int j = 0; j < count; ++j)
            mask |= 1 << ((notes[j] - r + 120) % 12);
        for (const Quality& q : kQualities)
            if (q.mask == mask) {
                std::string name = std::string(keyName(r)) + q.suffix;
                if (notes[0] % 12 != r)
                    name += std::string("/") + keyName(notes[0]);
                return name;
            }
    }
    return "";
}
