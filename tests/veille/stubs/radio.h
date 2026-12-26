#pragma once
typedef enum { RADIO_OFF, RADIO_ERROR, RADIO_PLAYING, RADIO_TUNING } radio_state_t;
typedef struct { radio_state_t state; } radio_status_t;
void radio_get_status(radio_status_t *st);
void radio_stop(void);
