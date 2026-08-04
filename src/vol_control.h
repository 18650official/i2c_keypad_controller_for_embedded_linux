#ifndef VOL_CONTROL_H
#define VOL_CONTROL_H

/* Simple ALSA-based volume control for card index 1 (USB). */
int vol_card1_present(void);
// get volume percent [0..100], or -1 on error
int vol_get_percent(void);
// set volume percent [0..100], return new percent or -1 on error
int vol_set_percent(int pct);
// change by delta (can be negative), clamps to 0..100, return new percent or -1 on error
int vol_change_by(int delta);
// persistent storage for last volume across power cycles
int vol_save_persistent_percent(int pct);
int vol_load_persistent_percent(int *pct);

#endif
