#include "vol_control.h"
#include "config_log.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

typedef void snd_mixer_t;
typedef void snd_mixer_elem_t;
typedef void snd_mixer_selem_id_t;

#define CARD_INDEX 1
#define MIXER_SELEM_NAME "Master"
#define SND_MIXER_SCHN_FRONT_LEFT 0
#define VOL_PERSIST_DIR "/oem/usr/etc"
#define VOL_PERSIST_PATH "/oem/usr/etc/virtual_keypad_volume"

// function pointers
static void *alsa = NULL;
static int (*p_snd_mixer_open)(snd_mixer_t **, int) = NULL;
static int (*p_snd_mixer_close)(snd_mixer_t *) = NULL;
static int (*p_snd_mixer_attach)(snd_mixer_t *, const char *) = NULL;
static int (*p_snd_mixer_selem_register)(snd_mixer_t *, void *, void *) = NULL;
static int (*p_snd_mixer_load)(snd_mixer_t *) = NULL;
static void (*p_snd_mixer_selem_id_malloc)(snd_mixer_selem_id_t **) = NULL;
static void (*p_snd_mixer_selem_id_free)(snd_mixer_selem_id_t *) = NULL;
static void (*p_snd_mixer_selem_id_set_index)(snd_mixer_selem_id_t *, unsigned int) = NULL;
static void (*p_snd_mixer_selem_id_set_name)(snd_mixer_selem_id_t *, const char *) = NULL;
static snd_mixer_elem_t *(*p_snd_mixer_find_selem)(snd_mixer_t *, const snd_mixer_selem_id_t *) = NULL;
static snd_mixer_elem_t *(*p_snd_mixer_first_elem)(snd_mixer_t *) = NULL;
static snd_mixer_elem_t *(*p_snd_mixer_elem_next)(snd_mixer_elem_t *) = NULL;
static int (*p_snd_mixer_selem_is_active)(snd_mixer_elem_t *) = NULL;
static int (*p_snd_mixer_selem_get_playback_volume_range)(snd_mixer_elem_t *, long *, long *) = NULL;
static int (*p_snd_mixer_selem_get_playback_volume)(snd_mixer_elem_t *, int, long *) = NULL;
static int (*p_snd_mixer_selem_set_playback_volume_all)(snd_mixer_elem_t *, long) = NULL;

static int load_alsa(void) {
    if (alsa) return 0;
    alsa = dlopen("libasound.so.2", RTLD_LAZY);
    if (!alsa) return -1;
    p_snd_mixer_open = dlsym(alsa, "snd_mixer_open");
    p_snd_mixer_close = dlsym(alsa, "snd_mixer_close");
    p_snd_mixer_attach = dlsym(alsa, "snd_mixer_attach");
    p_snd_mixer_selem_register = dlsym(alsa, "snd_mixer_selem_register");
    p_snd_mixer_load = dlsym(alsa, "snd_mixer_load");
    p_snd_mixer_selem_id_malloc = dlsym(alsa, "snd_mixer_selem_id_malloc");
    p_snd_mixer_selem_id_free = dlsym(alsa, "snd_mixer_selem_id_free");
    p_snd_mixer_selem_id_set_index = dlsym(alsa, "snd_mixer_selem_id_set_index");
    p_snd_mixer_selem_id_set_name = dlsym(alsa, "snd_mixer_selem_id_set_name");
    p_snd_mixer_find_selem = dlsym(alsa, "snd_mixer_find_selem");
    p_snd_mixer_first_elem = dlsym(alsa, "snd_mixer_first_elem");
    p_snd_mixer_elem_next = dlsym(alsa, "snd_mixer_elem_next");
    p_snd_mixer_selem_is_active = dlsym(alsa, "snd_mixer_selem_is_active");
    p_snd_mixer_selem_get_playback_volume_range = dlsym(alsa, "snd_mixer_selem_get_playback_volume_range");
    p_snd_mixer_selem_get_playback_volume = dlsym(alsa, "snd_mixer_selem_get_playback_volume");
    p_snd_mixer_selem_set_playback_volume_all = dlsym(alsa, "snd_mixer_selem_set_playback_volume_all");

    if (!p_snd_mixer_open || !p_snd_mixer_close || !p_snd_mixer_attach || !p_snd_mixer_selem_register || !p_snd_mixer_load || !p_snd_mixer_selem_id_malloc || !p_snd_mixer_selem_id_free || !p_snd_mixer_selem_id_set_index || !p_snd_mixer_selem_id_set_name || !p_snd_mixer_find_selem || !p_snd_mixer_selem_get_playback_volume_range || !p_snd_mixer_selem_get_playback_volume || !p_snd_mixer_selem_set_playback_volume_all) {
        dlclose(alsa); alsa = NULL; return -1;
    }
    return 0;
}

static int open_mixer(void **pmixer, snd_mixer_elem_t **pelem) {
    if (load_alsa() != 0) return -1;
    snd_mixer_t *mixer = NULL;
    snd_mixer_selem_id_t *sid = NULL;
    char card_str[32]; snprintf(card_str, sizeof(card_str), "hw:%d", CARD_INDEX);
    if (p_snd_mixer_open(&mixer, 0) < 0) return -1;
    if (p_snd_mixer_attach(mixer, card_str) < 0) { p_snd_mixer_close(mixer); return -1; }
    if (p_snd_mixer_selem_register(mixer, NULL, NULL) < 0) { p_snd_mixer_close(mixer); return -1; }
    if (p_snd_mixer_load(mixer) < 0) { p_snd_mixer_close(mixer); return -1; }
    p_snd_mixer_selem_id_malloc(&sid);
    p_snd_mixer_selem_id_set_index(sid, 0);
    p_snd_mixer_selem_id_set_name(sid, MIXER_SELEM_NAME);
    *pelem = p_snd_mixer_find_selem(mixer, sid);
    p_snd_mixer_selem_id_free(sid);
    if (*pelem == NULL) {
        for (snd_mixer_elem_t *e = p_snd_mixer_first_elem(mixer); e; e = p_snd_mixer_elem_next(e)) {
            if (p_snd_mixer_selem_is_active(e)) { *pelem = e; break; }
        }
    }
    if (*pelem == NULL) { p_snd_mixer_close(mixer); return -1; }
    *pmixer = mixer;
    return 0;
}

static int mkdir_p(const char *path) {
    char tmp[256];
    size_t len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    strncpy(tmp, path, sizeof(tmp));
    tmp[sizeof(tmp)-1] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            struct stat st;
            if (stat(tmp, &st) != 0) {
                if (errno != ENOENT) return -1;
                if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            } else if (!S_ISDIR(st.st_mode)) {
                return -1;
            }
            *p = '/';
        }
    }
    return 0;
}

int vol_card1_present(void) {
    if (access("/dev/snd/controlC1", R_OK) == 0) return 1;
    return 0;
}

int vol_save_persistent_percent(int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (mkdir_p(VOL_PERSIST_DIR) != 0) return -1;
    FILE *f = fopen(VOL_PERSIST_PATH, "w");
    if (!f) return -1;
    int rc = fprintf(f, "%d\n", pct);
    fclose(f);
    return rc > 0 ? 0 : -1;
}

int vol_load_persistent_percent(int *pct) {
    if (!pct) return -1;
    FILE *f = fopen(VOL_PERSIST_PATH, "r");
    if (!f) return -1;
    int tmp;
    int got = fscanf(f, "%d", &tmp);
    fclose(f);
    if (got != 1) return -1;
    if (tmp < 0 || tmp > 100) return -1;
    *pct = tmp;
    return 0;
}

int vol_get_percent(void) {
    void *mixer = NULL;
    snd_mixer_elem_t *elem = NULL;
    if (open_mixer(&mixer, &elem) != 0) return -1;
    long minv, maxv, val;
    if (p_snd_mixer_selem_get_playback_volume_range(elem, &minv, &maxv) < 0) {
        p_snd_mixer_close(mixer);
        return -1;
    }
    if (p_snd_mixer_selem_get_playback_volume(elem, SND_MIXER_SCHN_FRONT_LEFT, &val) < 0) {
        p_snd_mixer_close(mixer);
        return -1;
    }
    int pct = (int)((val - minv) * 100 / (maxv - minv));
    p_snd_mixer_close(mixer);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

int vol_set_percent(int pct) {
    if (pct < 0) {
        pct = 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    void *mixer = NULL;
    snd_mixer_elem_t *elem = NULL;
    if (open_mixer(&mixer, &elem) != 0) return -1;
    long minv, maxv;
    if (p_snd_mixer_selem_get_playback_volume_range(elem, &minv, &maxv) < 0) {
        p_snd_mixer_close(mixer);
        return -1;
    }
    long setv = minv + (pct * (maxv - minv) / 100);
    if (p_snd_mixer_selem_set_playback_volume_all(elem, setv) < 0) {
        p_snd_mixer_close(mixer);
        return -1;
    }
    p_snd_mixer_close(mixer);
    return pct;
}

int vol_change_by(int delta) {
    int cur = vol_get_percent();
    if (cur < 0) {
        return -1;
    }
    int n = cur + delta;
    if (n < 0) {
        n = 0;
    }
    if (n > 100) {
        n = 100;
    }
    if (vol_set_percent(n) < 0) {
        return -1;
    }
    return n;
}
