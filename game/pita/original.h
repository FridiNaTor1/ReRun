#pragma once
// What the later versions' packs hold otherwise than the same packs of the Xbox disc, as far as a match reads it. Under the original rules the later packs
// get the Xbox's numbers when a match first uses them (LevelData::original). The table comes from comparing the installed files.
#include "pita/pack.h"

namespace rerun::pita {

bool hasOriginal(const Pack& pack);

// The later versions' batch that stands for one that only the Xbox has, with numbers of the Xbox's: its blasts. Empty: none
std::string_view originalSource(std::string_view batch);

// What the later versions call one of the Xbox's cars. Empty: it is none
std::string_view laterCar(std::string_view xbox);

// Numbers and lists of messages of the pack itself at once; those of its functions go to Pack::originals and Pack::added, which World::fill() uses
void makeOriginal(Pack& pack);

// The other way round, for a match by the later rules on the Xbox's files: a pack that would play otherwise gets the later one's numbers and functions
bool hasLater(const Pack& pack);
void makeLater(Pack& pack);

// The values of one function with the Xbox's in their place
void original(const Pack& pack, uint32_t object, std::vector<Value>& values);

// What an instance of a function holds while nobody has set it
std::vector<Value> emptyValues(const Object& function);

}  // namespace rerun::pita
