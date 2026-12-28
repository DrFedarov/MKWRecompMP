// Built into a host's own executable (MKWMP_BUILTIN, the console's port: build_builtin.py) the mod has no updater, which
// is the title's own affair: what stands in for the SDK's part.
#include "infinity_update.h"

int infinity_update_open(const InfinityUpdateConfig *config) { return config != 0; }
void infinity_update_close(void) {}
int infinity_update_state(InfinityUpdate *out) {
    out->state = INFINITY_UPDATE_DEVELOPMENT;   // of no release: no card, no check
    return 1;
}
int infinity_update_check(void) { return 0; }
int infinity_update_trials(int on) { return (void)on, 0; }
int infinity_update_install(void) { return 0; }
