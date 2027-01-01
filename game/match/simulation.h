#pragma once
// The number of the rules by which a match goes. Every recording says with which number it was made. One of another number is played unseen first
// (play/replayer.h) and shown only when it still goes as it did: the same hands may lead somewhere else.
//
// RAISE IT with every change after which the same setup and the same inputs lead to another match: physics, weapons, computers, rules, start
// places, the order in which random numbers are drawn, also when it "only" moves the last digit. tests/test_recording.cpp plays fixed matches
// and fails when one goes another way. A machine with another number cannot play online with this one either, so online/net/udp.h asks for both
// numbers together. What is only seen or heard does not count.
#include <cstdint>

namespace rerun::match {

// The protocol with which it changed last
constexpr uint32_t kSimulation = 21;

}  // namespace rerun::match
