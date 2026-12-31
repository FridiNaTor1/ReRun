// Sends its messages when an event is raised. The mechanism is in world/events.h: other classes are made from it.
#include "world/behaviours.h"
#include "world/events.h"

namespace rerun::world {

RERUN_FUNC(rtf_event_handler, SharedEventHandler, EventHandler);

}  // namespace rerun::world
