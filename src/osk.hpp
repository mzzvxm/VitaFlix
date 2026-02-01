#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OSK_STATUS_NONE = 0,
    OSK_STATUS_RUNNING = 1,
    OSK_STATUS_FINISHED = 2,
    OSK_STATUS_CANCELED = -1
} OskStatus;

// MUDANÇA: Agora retorna int (código de erro)
int osk_init_ime(const char *title, const char *initial_text);

void osk_update_ime(void);
const char *osk_get_text(void);
int osk_get_status(void);
void osk_reset(void);

#ifdef __cplusplus
}
#endif