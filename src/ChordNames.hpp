#pragma once
#include <cstdint>
#include <string>

// The chord's symbol, such as "Am7" or "C/E", or "" if these notes have none. Notes are lowest first.
std::string chordName(const uint8_t* notes, int count, int root);
