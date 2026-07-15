#ifndef UI_AUDIOBOOK_H
#define UI_AUDIOBOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_AUDIOBOOK_TITLE_MAX 192
#define UI_AUDIOBOOK_AUTHOR_MAX 80
#define UI_AUDIOBOOK_PATH_MAX 384

typedef struct {
    char title[UI_AUDIOBOOK_TITLE_MAX];
    char author[UI_AUDIOBOOK_AUTHOR_MAX];
    char cover_path[UI_AUDIOBOOK_PATH_MAX];
    int chapter_count;
} ui_audiobook_book_t;

typedef struct {
    char title[UI_AUDIOBOOK_TITLE_MAX];
    char cover_path[UI_AUDIOBOOK_PATH_MAX];
    int duration_seconds;
} ui_audiobook_chapter_t;

typedef struct {
    const char *title;
    const char *author;
    const char *cover_path;
    const char *status;
    const ui_audiobook_chapter_t *chapters;
    size_t chapter_stride;
    uint32_t chapter_revision;
    int chapter_count;
    int current_chapter;
    int position_seconds;
    int playing;
} ui_audiobook_detail_t;

typedef struct {
    const char *book_title;
    const char *chapter_title;
    const char *cover_path;
    int chapter_index;
    int chapter_count;
    int position_seconds;
    int duration_seconds;
    int playing;
} ui_audiobook_player_t;

typedef struct {
    void (*open_book)(int index);
    void (*play_chapter)(int index);
    void (*continue_play)(void);
    void (*toggle_play)(void);
    void (*previous_chapter)(void);
    void (*next_chapter)(void);
    void (*seek)(int position_seconds);
} ui_audiobook_handlers_t;

void ui_audiobook_set_handlers(const ui_audiobook_handlers_t *handlers);
void ui_audiobook_open_notify(int index);
void ui_audiobook_play_notify(int index);
void ui_audiobook_continue_notify(void);
void ui_audiobook_toggle_notify(void);
void ui_audiobook_previous_notify(void);
void ui_audiobook_next_notify(void);
void ui_audiobook_seek_notify(int position_seconds);

void ui_audiobook_library_update(const ui_audiobook_book_t *books,
                                 size_t book_stride, int count,
                                 const char *status);
void ui_audiobook_detail_update(const ui_audiobook_detail_t *detail);
void ui_audiobook_player_update(const ui_audiobook_player_t *player);

/* 页面更新函数由公共模型调用；页面尚未创建时只保存模型。 */
void ui_page15_audiobook_list_refresh(void);
void ui_page16_audiobook_detail_refresh(void);
void ui_page17_audiobook_player_refresh(void);

#ifdef __cplusplus
}
#endif

#endif
