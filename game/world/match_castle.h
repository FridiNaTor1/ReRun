#pragma once

#include "world/message.h"

namespace rerun::world {

class Func;

// The two triggers change places between the bridge and the gate.
// Keep the sound message from the local trigger.
Ref<Message> portcullisSound(const Func& trigger);
Ref<Message> bridgeSound(const Func& trigger);
void driveSensors(Pack& bridge, Pack& gate, Ref<Message> sound);
void flagTrigger(Pack& bridge, Func& drop, Func& raise, Ref<Message> sound);
Ref<Func> gateSignal(Pack& gate, bool raise);

void wheelClock(Pack& pack);
void wheelSpin(Pack& pack);
void wheelKeys(Pack& pack, bool later);

}  // namespace rerun::world
