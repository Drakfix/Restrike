#pragma once
/* The Trophies page of the settings menu (rsx_ui_overlay.c). The TITLE owns the list and installs a table; without one
 * the page is empty. The calls only read. They come from the RENDER thread, but icon() from a thread of its own. */
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct uiov_trophy {
    int  id;
    char grade;               /* 'G' gold, 'S' silver, 'B' bronze */
    int  hidden;              /* a secret trophy: its text is shown once it is unlocked */
    int  unlocked;
    unsigned long long when;  /* UNIX time, 0 = not known */
    const char* name;         /* UTF-8, stay valid */
    const char* detail;
} uiov_trophy;

typedef struct uiov_trophies_api {
    int (*count)(void);
    int (*get)(int index, uiov_trophy* out);   /* 0 = no such trophy */
    const char* (*blocked)(void);              /* a line that says why trophies are off; NULL = they are on */
    int (*icon)(int index, unsigned char** png, size_t* size);   /* its picture, square, malloc'd (the caller frees it); 0 = none. May be NULL */
} uiov_trophies_api;

/* rsx_ui_overlay.c; NULL until a title installs a table. */
extern const uiov_trophies_api* volatile g_uiov_trophies;

#ifdef __cplusplus
}
#endif
