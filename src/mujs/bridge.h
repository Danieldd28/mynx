#ifndef LYNX_MUJS_BRIDGE_H
#define LYNX_MUJS_BRIDGE_H

#include "mujs/dom.h"

#ifdef __cplusplus
extern "C" {
#endif

void mj_js_init(void);
void mj_js_shutdown(void);
void mj_js_queue_script(const char *code);
void mj_js_run_queued_scripts(void);
void mj_js_trigger_event(mj_node_t *node, const char *event_type);
int mj_js_poll_timers(void);

#ifdef __cplusplus
}
#endif

#endif
