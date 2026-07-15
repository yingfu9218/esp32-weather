#include "ui_audiobook.h"

#include <string.h>

static ui_audiobook_handlers_t s_handlers;

void ui_audiobook_set_handlers(const ui_audiobook_handlers_t *handlers) {
    if (handlers) s_handlers = *handlers;
    else memset(&s_handlers, 0, sizeof(s_handlers));
}

void ui_audiobook_open_notify(int index) {
    if (s_handlers.open_book) s_handlers.open_book(index);
}

void ui_audiobook_play_notify(int index) {
    if (s_handlers.play_chapter) s_handlers.play_chapter(index);
}

void ui_audiobook_continue_notify(void) {
    if (s_handlers.continue_play) s_handlers.continue_play();
}

void ui_audiobook_toggle_notify(void) {
    if (s_handlers.toggle_play) s_handlers.toggle_play();
}

void ui_audiobook_previous_notify(void) {
    if (s_handlers.previous_chapter) s_handlers.previous_chapter();
}

void ui_audiobook_next_notify(void) {
    if (s_handlers.next_chapter) s_handlers.next_chapter();
}

void ui_audiobook_seek_notify(int position_seconds) {
    if (s_handlers.seek) s_handlers.seek(position_seconds);
}
