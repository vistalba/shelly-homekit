/* Host builds use the BSD socket backend that comes with Mongoose. */

#include "mgos_mongoose_net.h"

#include "common/platform.h"

#if CS_PLATFORM == CS_P_UNIX

void mgos_mongoose_net_init(void) {
}

bool mgos_mongoose_net_was_active(void) {
  /* Not known. The poller sleeps in poll(), so it does not matter. */
  return false;
}

#endif
