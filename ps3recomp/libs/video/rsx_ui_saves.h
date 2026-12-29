#pragma once
/* In-game Save / Load list of the port overlay (rsx_ui_overlay.c).
 *
 * The save thread (cellSaveData.c) fills in the rows, calls uiov_saves_open()
 * (which copies them under the overlay lock), and polls uiov_saves_result()
 * with Sleep(10) until the player picks a row, cancels, or the window closes.
 * The render thread draws the list and handles controller/keyboard/mouse input
 * without ever blocking. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UIOV_SAVES_MAX_ROWS 128

enum {
    UIOV_SV_HEADER     = 0,  /* group title ("Manual Saves", "Autosaves"), not selectable */
    UIOV_SV_SAVE       = 1,  /* readable save (manual or autosave)                        */
    UIOV_SV_EMPTY      = 2,  /* "New Save": the first free manual slot (Save Game only)    */
    UIOV_SV_UNREADABLE = 3   /* damaged PARAM.SFO: cannot be loaded, can be overwritten   */
};

typedef struct uiov_save_row {
    int  kind;               /* UIOV_SV_*                                                 */
    char name[32];           /* "Save 3", "Autosave", or group header                     */
    char mission[128];       /* mission name without number/(Autosave), New Save, Unreadable */
    char completion[64];     /* e.g. "Completion: 13%"; of a header: how many saves it has  */
    char reputation[64];     /* e.g. "Reputation: Champion"                               */
    char when[48];           /* local date and time, e.g. "27 Dec 2026, 00:30"            */
    char confirm[64];        /* Save Game on used/unreadable row: "Overwrite Save 3?"     */
    char dir_name[32];       /* PS3 folder name for savedata_execute                      */
    char read_path[1024];    /* host folder to read from for older autosaves, or ""       */
    char detail[1024];       /* everything the game wrote about the save, a line each, in its language */
    int  newest;             /* Load Game: the newest save of all                         */
} uiov_save_row;

void uiov_saves_open(int is_save, const uiov_save_row* rows, int count, int initial_sel);
int  uiov_saves_result(int* out_index);   /* 0 = waiting, 1 = picked, 2 = delete it, -1 = cancel, -2 = closing */
void uiov_saves_close(void);
int  uiov_is_closing(void);

#ifdef __cplusplus
}
#endif
