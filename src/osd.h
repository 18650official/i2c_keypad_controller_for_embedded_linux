#ifndef OSD_H
#define OSD_H

// Initialize OSD. returns 0 on success.
int osd_init(void);
// show text overlay (non-blocking). expires automatically after timeout_ms from now
void osd_show_text(const char *text, int timeout_ms);
// show volume percent overlay
void osd_show_volume(int percent, int timeout_ms);
// called periodically to refresh/expire overlay
void osd_tick(void);
// cleanup
void osd_close(void);

#endif
