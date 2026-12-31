#pragma once
#include <cstdint>

namespace rerun::world {
class Pack;
}

namespace rerun::funcs {
// Take the shelf weapon by its agreed number, using the local disc's batch.
uint16_t offerOn(const world::Pack& pack);
void setOffer(world::Pack& pack, uint16_t offer);
void equip(world::Pack& car, uint8_t number);
}
