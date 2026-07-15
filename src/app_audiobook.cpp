#include "app_audiobook.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "bsp_audio.h"
#include "app_powersave.h"
#include "app_xiaozhi.h"
#include "cJSON.h"
#include "driver/sdmmc_host.h"
#include "esp_check.h"
#include "esp_aac_dec.h"
#include "esp_audio_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl_port.h"
#include "micro_mp3/mp3_decoder.h"
#include "sdmmc_cmd.h"
#include "ui/ui.h"
#include "ui/ui_audiobook.h"

#define SD_MOUNT_POINT "/sdcard"
#define AUDIOBOOK_MAX_BOOKS 32
#define AUDIOBOOK_JSON_MAX (512 * 1024)
#define AUDIOBOOK_IO_CHUNK (32 * 1024)
#define AUDIOBOOK_PCM_BUFFER_BYTES (8 * 1024)

typedef struct {
    ui_audiobook_book_t ui;
    char directory[UI_AUDIOBOOK_PATH_MAX];
} book_record_t;

typedef struct {
    ui_audiobook_chapter_t ui;
    char audio_path[UI_AUDIOBOOK_PATH_MAX];
} chapter_record_t;

typedef enum {
    CMD_OPEN_BOOK,
    CMD_PLAY_CHAPTER,
    CMD_RESUME,
    CMD_TOGGLE,
    CMD_PREVIOUS,
    CMD_NEXT,
    CMD_SEEK,
} command_type_t;

typedef struct {
    command_type_t type;
    int value;
} command_t;

typedef enum {
    AUDIO_FORMAT_NONE,
    AUDIO_FORMAT_MP3,
    AUDIO_FORMAT_AAC,
} audio_format_t;

typedef struct {
    micro_mp3::Mp3Decoder mp3;
    void *aac;
} audio_decoders_t;

static const char *TAG = "audiobook";
static QueueHandle_t s_commands;
static SemaphoreHandle_t s_state_lock;
static book_record_t *s_books;
static int s_book_count;
static char s_library_status[96] = "正在读取 SD 卡…";
static chapter_record_t *s_chapters;
static int s_chapter_count;
static uint32_t s_chapter_revision;
static char s_detail_status[96];
static int s_current_book = -1;
static int s_current_chapter = -1;
static int s_position_seconds;
static int s_playing;
/* 已写入 history.json 的进度，用于播放过程中节流 SD 写入。 */
static int s_last_saved_chapter = -1;
static int s_last_saved_position = -1;
#define AUDIOBOOK_HISTORY_SAVE_STEP 5
static FILE *s_audio_file;
static long s_audio_size;
static int s_audio_sample_rate;
static int64_t s_samples_played;
static size_t s_input_length;
static size_t s_input_offset;
static audio_format_t s_audio_format;

static void *audio_buffer_alloc(size_t size)
{
    void *buffer = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buffer) return buffer;
    ESP_LOGW(TAG, "PSRAM audio buffer allocation failed; using internal RAM");
    return malloc(size);
}

static void *fast_audio_buffer_alloc(size_t size)
{
    /* 必须优先 PSRAM：这两个 8KB PCM 缓冲在开机即分配，若抢内部 RAM 会把
     * websocket 任务(4096B 栈，只能内部 RAM)挤到创建失败 → 小智永远"连接中"。
     * 音频解码按 <48kHz 速率读写，PSRAM 带宽绰绰有余（小智 TTS 的 PCM 缓冲
     * 一直就在 PSRAM）。*/
    void *buffer = heap_caps_malloc_prefer(
        size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!buffer) ESP_LOGE(TAG, "cannot allocate %u-byte fast audio buffer", (unsigned)size);
    return buffer;
}

static void copy_text(char *dst, size_t size, const char *src)
{
    if (!dst || size == 0) return;
    if (!src) src = "";
    strlcpy(dst, src, size);
    if (strlen(src) < size) return;
    /* 只有发生截断时才删除末尾不完整的 UTF-8 码点。 */
    size_t n = strlen(dst), i = 0, valid = 0;
    while (i < n) {
        unsigned char lead = (unsigned char)dst[i];
        size_t bytes = 1;
        if ((lead & 0xe0) == 0xc0) bytes = 2;
        else if ((lead & 0xf0) == 0xe0) bytes = 3;
        else if ((lead & 0xf8) == 0xf0) bytes = 4;
        if (i + bytes > n) break;
        valid = i + bytes;
        i += bytes;
    }
    dst[valid] = '\0';
}

static bool regular_file(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void join_path(char *dst, size_t size, const char *dir, const char *name)
{
    snprintf(dst, size, "%s/%s", dir, name ? name : "");
}

static audio_format_t audio_format_from_path(const char *path)
{
    const char *extension = path ? strrchr(path, '.') : NULL;
    if (!extension) return AUDIO_FORMAT_NONE;
    if (strcasecmp(extension, ".mp3") == 0) return AUDIO_FORMAT_MP3;
    if (strcasecmp(extension, ".aac") == 0) return AUDIO_FORMAT_AAC;
    return AUDIO_FORMAT_NONE;
}

static void lvgl_file_path(char *dst, size_t size, const char *path)
{
    if (path && path[0]) snprintf(dst, size, "S:%s", path);
    else if (size) dst[0] = '\0';
}

static const char *json_string(const cJSON *object, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

static int json_int(const cJSON *object, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (cJSON_IsNumber(item)) return item->valueint;
    if (cJSON_IsString(item) && item->valuestring) {
        char *end = NULL;
        long value = strtol(item->valuestring, &end, 10);
        if (end != item->valuestring && value > 0 && value <= INT_MAX)
            return (int)value;
    }
    return 0;
}

static char *read_file(const char *path, size_t *length)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        ESP_LOGE(TAG, "cannot open JSON: %s", path);
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        ESP_LOGE(TAG, "cannot seek JSON: %s", path);
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size <= 0 || size > AUDIOBOOK_JSON_MAX || fseek(f, 0, SEEK_SET) != 0) {
        ESP_LOGE(TAG, "invalid JSON size %ld: %s", size, path);
        fclose(f);
        return NULL;
    }
    char *data = (char *)heap_caps_malloc((size_t)size + 1,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!data) data = (char *)malloc((size_t)size + 1);
    if (!data) {
        ESP_LOGE(TAG, "no memory for %ld-byte JSON: %s", size, path);
        fclose(f);
        return NULL;
    }
    size_t got = fread(data, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) {
        ESP_LOGE(TAG, "short JSON read %u/%ld: %s", (unsigned)got, size, path);
        free(data);
        return NULL;
    }
    data[got] = '\0';
    if (length) *length = got;
    return data;
}

static void resolve_cover(char *dst, size_t size, const char *directory,
                          const cJSON *root, const cJSON *chapter)
{
    const char *file = chapter ? json_string(chapter, "cover_file") : NULL;
    if (!file) file = json_string(root, "cover_file");
    char path[UI_AUDIOBOOK_PATH_MAX] = {0};
    if (file && strncmp(file, "http://", 7) && strncmp(file, "https://", 8)) {
        join_path(path, sizeof(path), directory, file);
    }
    if (path[0] && regular_file(path)) lvgl_file_path(dst, size, path);
    else if (size) dst[0] = '\0';
}

static cJSON *read_book_json(const char *directory)
{
    char path[UI_AUDIOBOOK_PATH_MAX];
    join_path(path, sizeof(path), directory, "bookinfo.json");
    size_t length = 0;
    char *data = read_file(path, &length);
    if (!data) return NULL;
    cJSON *root = cJSON_ParseWithLength(data, length);
    if (!root) {
        const char *error = cJSON_GetErrorPtr();
        long offset = error && error >= data && error <= data + length
                          ? (long)(error - data) : -1;
        ESP_LOGE(TAG, "JSON parse failed at byte %ld: %s", offset, path);
    }
    free(data);
    return root;
}

/* 读取书籍目录下的 history.json（与 bookinfo.json 同级）。文件不存在属于
 * 首次播放的正常情况，不视为错误。chapter_index 为章节下标(0 基)，
 * position_seconds 为该章节已播放到的秒数。 */
static void read_history(int book_index, int *chapter_index, int *position)
{
    *chapter_index = -1;
    *position = 0;
    if (book_index < 0 || book_index >= s_book_count) return;
    char path[UI_AUDIOBOOK_PATH_MAX];
    join_path(path, sizeof(path), s_books[book_index].directory, "history.json");
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char buffer[160];
    size_t got = fread(buffer, 1, sizeof(buffer) - 1, f);
    fclose(f);
    buffer[got] = '\0';
    cJSON *root = cJSON_Parse(buffer);
    if (!root) {
        ESP_LOGW(TAG, "history.json parse failed: %s", path);
        return;
    }
    cJSON *chapter = cJSON_GetObjectItemCaseSensitive(root, "chapter_index");
    cJSON *seconds = cJSON_GetObjectItemCaseSensitive(root, "position_seconds");
    if (cJSON_IsNumber(chapter) && chapter->valueint >= 0)
        *chapter_index = chapter->valueint;
    if (cJSON_IsNumber(seconds) && seconds->valueint > 0)
        *position = seconds->valueint;
    cJSON_Delete(root);
    ESP_LOGI(TAG, "history loaded: chapter=%d position=%d (%s)",
             *chapter_index, *position, path);
}

/* 将当前书籍的播放进度写回其目录下的 history.json，只保留最新读到的
 * 一个章节。仅在 audiobook_task 中调用，保证单写者、无需文件级加锁。 */
static void save_history(void)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    int book = s_current_book;
    int chapter = s_current_chapter;
    int position = s_position_seconds;
    char directory[UI_AUDIOBOOK_PATH_MAX];
    if (book >= 0 && book < s_book_count)
        copy_text(directory, sizeof(directory), s_books[book].directory);
    else
        directory[0] = '\0';
    xSemaphoreGive(s_state_lock);
    if (!directory[0] || chapter < 0) return;
    if (position < 0) position = 0;
    char path[UI_AUDIOBOOK_PATH_MAX];
    join_path(path, sizeof(path), directory, "history.json");
    FILE *f = fopen(path, "wb");
    if (!f) {
        ESP_LOGW(TAG, "cannot write history.json: %s errno=%d (%s)",
                 path, errno, strerror(errno));
        return;
    }
    fprintf(f, "{\"chapter_index\":%d,\"position_seconds\":%d}\n",
            chapter, position);
    fclose(f);
    s_last_saved_chapter = chapter;
    s_last_saved_position = position;
}

static const char *skip_json_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

static const char *skip_json_string(const char *p, const char *end)
{
    if (p >= end || *p != '"') return NULL;
    for (p++; p < end; p++) {
        if (*p == '\\') {
            if (++p >= end) return NULL;
        } else if (*p == '"') {
            return p + 1;
        }
    }
    return NULL;
}

static const char *skip_json_value(const char *p, const char *end)
{
    p = skip_json_ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return skip_json_string(p, end);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (p < end) {
            if (*p == '"') {
                p = skip_json_string(p, end);
                if (!p) return NULL;
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            else if (*p == '}' || *p == ']') {
                if (--depth == 0) return p + 1;
                if (depth < 0) return NULL;
            }
            p++;
        }
        return NULL;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
    return p;
}

static bool find_top_json_value(const char *data, size_t length, const char *key,
                                const char **value, const char **value_end)
{
    const char *end = data + length;
    const char *p = data;
    if (length >= 3 && (unsigned char)p[0] == 0xef &&
        (unsigned char)p[1] == 0xbb && (unsigned char)p[2] == 0xbf) p += 3;
    p = skip_json_ws(p, end);
    if (p >= end || *p++ != '{') return false;
    size_t key_length = strlen(key);
    while (true) {
        p = skip_json_ws(p, end);
        if (p >= end || *p == '}') return false;
        if (*p == ',') {
            p = skip_json_ws(p + 1, end);
            if (p >= end) return false;
        }
        const char *key_start = p;
        const char *key_after = skip_json_string(p, end);
        if (!key_after) return false;
        bool match = (size_t)(key_after - key_start) == key_length + 2 &&
                     !memcmp(key_start + 1, key, key_length);
        p = skip_json_ws(key_after, end);
        if (p >= end || *p++ != ':') return false;
        p = skip_json_ws(p, end);
        const char *after = skip_json_value(p, end);
        if (!after) return false;
        if (match) {
            *value = p;
            *value_end = after;
            return true;
        }
        p = after;
    }
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool append_utf8(char *dst, size_t size, size_t *used, uint32_t codepoint)
{
    uint8_t bytes[4];
    size_t count;
    if (codepoint <= 0x7f) {
        bytes[0] = (uint8_t)codepoint; count = 1;
    } else if (codepoint <= 0x7ff) {
        bytes[0] = 0xc0 | (codepoint >> 6);
        bytes[1] = 0x80 | (codepoint & 0x3f); count = 2;
    } else if (codepoint <= 0xffff) {
        bytes[0] = 0xe0 | (codepoint >> 12);
        bytes[1] = 0x80 | ((codepoint >> 6) & 0x3f);
        bytes[2] = 0x80 | (codepoint & 0x3f); count = 3;
    } else if (codepoint <= 0x10ffff) {
        bytes[0] = 0xf0 | (codepoint >> 18);
        bytes[1] = 0x80 | ((codepoint >> 12) & 0x3f);
        bytes[2] = 0x80 | ((codepoint >> 6) & 0x3f);
        bytes[3] = 0x80 | (codepoint & 0x3f); count = 4;
    } else {
        return false;
    }
    if (*used + count >= size) return false;
    memcpy(dst + *used, bytes, count);
    *used += count;
    return true;
}

static bool copy_json_string_value(const char *value, const char *end,
                                   char *dst, size_t size)
{
    if (!dst || size == 0 || value >= end || *value != '"') return false;
    size_t used = 0;
    const char *p = value + 1;
    while (p < end && *p != '"') {
        unsigned char byte = (unsigned char)*p++;
        if (byte != '\\') {
            if (used + 1 >= size) break;
            dst[used++] = (char)byte;
            continue;
        }
        uint32_t codepoint;
        {
            if (p >= end) return false;
            char escape = *p++;
            if (escape == 'u') {
                if (end - p < 4) return false;
                codepoint = 0;
                for (int i = 0; i < 4; i++) {
                    int digit = hex_digit(*p++);
                    if (digit < 0) return false;
                    codepoint = (codepoint << 4) | (uint32_t)digit;
                }
            } else {
                switch (escape) {
                    case '"': case '\\': case '/': codepoint = (uint8_t)escape; break;
                    case 'b': codepoint = '\b'; break;
                    case 'f': codepoint = '\f'; break;
                    case 'n': codepoint = '\n'; break;
                    case 'r': codepoint = '\r'; break;
                    case 't': codepoint = '\t'; break;
                    default: return false;
                }
            }
        }
        if (!append_utf8(dst, size, &used, codepoint)) break;
    }
    dst[used] = '\0';
    return p < end && *p == '"';
}

static bool summary_json_string(const char *data, size_t length, const char *key,
                                char *dst, size_t size)
{
    const char *value, *end;
    return find_top_json_value(data, length, key, &value, &end) &&
           copy_json_string_value(value, end, dst, size);
}

static int summary_chapter_count(const char *data, size_t length)
{
    const char *p, *end;
    if (!find_top_json_value(data, length, "chapters", &p, &end) ||
        p >= end || *p++ != '[') return -1;
    int count = 0;
    while (true) {
        p = skip_json_ws(p, end);
        if (p >= end) return -1;
        if (*p == ']') return count;
        const char *after = skip_json_value(p, end);
        if (!after) return -1;
        count++;
        p = skip_json_ws(after, end);
        if (p < end && *p == ',') p++;
        else if (p >= end || *p != ']') return -1;
    }
}

static bool read_book_summary(const char *directory, book_record_t *book)
{
    char path[UI_AUDIOBOOK_PATH_MAX];
    join_path(path, sizeof(path), directory, "bookinfo.json");
    size_t length = 0;
    char *data = read_file(path, &length);
    if (!data) return false;
    memset(book, 0, sizeof(*book));
    copy_text(book->directory, sizeof(book->directory), directory);
    bool title_ok = summary_json_string(data, length, "title",
                                        book->ui.title, sizeof(book->ui.title));
    summary_json_string(data, length, "author",
                        book->ui.author, sizeof(book->ui.author));
    book->ui.chapter_count = summary_chapter_count(data, length);
    char cover_file[UI_AUDIOBOOK_PATH_MAX] = {0};
    if (summary_json_string(data, length, "cover_file",
                            cover_file, sizeof(cover_file)) && cover_file[0] &&
        strncmp(cover_file, "http://", 7) && strncmp(cover_file, "https://", 8)) {
        char cover_path[UI_AUDIOBOOK_PATH_MAX];
        join_path(cover_path, sizeof(cover_path), directory, cover_file);
        if (regular_file(cover_path))
            lvgl_file_path(book->ui.cover_path, sizeof(book->ui.cover_path), cover_path);
    }
    if (!title_ok || book->ui.chapter_count < 0) {
        /* 兼容非常规但合法的 JSON 转义形式；正常 bookinfo 走上面的零 DOM
         * 摘要扫描，这条全量 cJSON 路径只作为低频兜底。 */
        cJSON *root = cJSON_ParseWithLength(data, length);
        const cJSON *chapters = root
                                    ? cJSON_GetObjectItemCaseSensitive(root, "chapters")
                                    : NULL;
        const char *title = root ? json_string(root, "title") : NULL;
        if (title && cJSON_IsArray(chapters)) {
            copy_text(book->ui.title, sizeof(book->ui.title), title);
            copy_text(book->ui.author, sizeof(book->ui.author), json_string(root, "author"));
            book->ui.chapter_count = cJSON_GetArraySize(chapters);
            resolve_cover(book->ui.cover_path, sizeof(book->ui.cover_path), directory,
                          root, cJSON_GetArrayItem(chapters, 0));
            title_ok = true;
        }
        cJSON_Delete(root);
    }
    free(data);
    if (!title_ok || book->ui.chapter_count < 0) {
        ESP_LOGW(TAG, "invalid summary JSON: %s", path);
        return false;
    }
    ESP_LOGI(TAG, "book summary: %s (%d chapters)",
             book->ui.title, book->ui.chapter_count);
    return true;
}

static void sync_library_ui(void *)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    ui_audiobook_library_update(s_books ? &s_books[0].ui : NULL,
                                sizeof(book_record_t), s_book_count,
                                s_library_status);
    xSemaphoreGive(s_state_lock);
}

static void sync_detail_ui(void *)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (s_current_book >= 0 && s_current_book < s_book_count) {
        ui_audiobook_detail_t detail = {};
        detail.title = s_books[s_current_book].ui.title;
        detail.author = s_books[s_current_book].ui.author;
        detail.cover_path = s_books[s_current_book].ui.cover_path;
        detail.status = s_detail_status;
        detail.chapters = s_chapters && s_chapter_count > 0
                              ? &s_chapters[0].ui : NULL;
        detail.chapter_stride = sizeof(chapter_record_t);
        detail.chapter_revision = s_chapter_revision;
        detail.chapter_count = s_chapter_count;
        detail.current_chapter = s_current_chapter;
        detail.position_seconds = s_position_seconds;
        detail.playing = s_playing;
        ui_audiobook_detail_update(&detail);
    }
    xSemaphoreGive(s_state_lock);
}

static void sync_player_ui(void *)
{
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    if (s_current_book >= 0 && s_current_book < s_book_count &&
        s_current_chapter >= 0 && s_current_chapter < s_chapter_count) {
        ui_audiobook_player_t player = {};
        player.book_title = s_books[s_current_book].ui.title;
        player.chapter_title = s_chapters[s_current_chapter].ui.title;
        player.cover_path = s_chapters[s_current_chapter].ui.cover_path[0]
                                ? s_chapters[s_current_chapter].ui.cover_path
                                : s_books[s_current_book].ui.cover_path;
        player.chapter_index = s_current_chapter;
        player.chapter_count = s_chapter_count;
        player.position_seconds = s_position_seconds;
        player.duration_seconds = s_chapters[s_current_chapter].ui.duration_seconds;
        player.playing = s_playing;
        ui_audiobook_player_update(&player);
    }
    xSemaphoreGive(s_state_lock);
}

static void request_ui_sync(lv_async_cb_t callback)
{
    lvgl_port_lock();
    lv_async_call(callback, NULL);
    lvgl_port_unlock();
}

static void sync_detail_ui_now(void)
{
    /* 在释放旧章节数组前同步清除 UI 中的只读引用。LVGL 及滚动事件都受
     * 同一递归锁保护，因此返回后后台任务可以安全替换章节数组。 */
    lvgl_port_lock();
    sync_detail_ui(NULL);
    lvgl_port_unlock();
}

static bool is_books_directory_name(const char *name)
{
    if (!name) return false;
    size_t length = strlen(name);
    while (length > 0 && (name[length - 1] == ' ' || name[length - 1] == '\t'))
        length--;
    return length == 5 && strncasecmp(name, "books", length) == 0;
}

static bool discover_books_root(char *path, size_t path_size, int *entry_count)
{
    const char *expected = SD_MOUNT_POINT "/books";
    DIR *books = opendir(expected);
    if (books) {
        closedir(books);
        copy_text(path, path_size, expected);
        ESP_LOGI(TAG, "books directory found: %s", path);
        return true;
    }
    int direct_error = errno;
    ESP_LOGW(TAG, "opendir(%s) failed: errno=%d (%s)", expected,
             direct_error, strerror(direct_error));

    DIR *root = opendir(SD_MOUNT_POINT);
    if (!root) {
        int root_error = errno;
        *entry_count = -1;
        ESP_LOGE(TAG, "opendir(%s) failed: errno=%d (%s)", SD_MOUNT_POINT,
                 root_error, strerror(root_error));
        return false;
    }

    struct dirent *entry;
    while ((entry = readdir(root))) {
        if (entry->d_name[0] == '.') continue;
        (*entry_count)++;
        ESP_LOGI(TAG, "SD root entry: name='%s' type=%u", entry->d_name,
                 (unsigned)entry->d_type);
        if (!is_books_directory_name(entry->d_name)) continue;

        char candidate[UI_AUDIOBOOK_PATH_MAX];
        join_path(candidate, sizeof(candidate), SD_MOUNT_POINT, entry->d_name);
        DIR *candidate_directory = opendir(candidate);
        if (!candidate_directory) {
            int candidate_error = errno;
            ESP_LOGE(TAG, "books candidate cannot be opened: %s errno=%d (%s)",
                     candidate, candidate_error, strerror(candidate_error));
            continue;
        }
        closedir(candidate_directory);
        copy_text(path, path_size, candidate);
        ESP_LOGI(TAG, "books directory resolved from root entry: %s", path);
        closedir(root);
        return true;
    }
    closedir(root);
    return false;
}

static void scan_library(void)
{
    book_record_t *books = (book_record_t *)heap_caps_calloc(
        AUDIOBOOK_MAX_BOOKS, sizeof(book_record_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!books) books = (book_record_t *)calloc(AUDIOBOOK_MAX_BOOKS, sizeof(book_record_t));
    if (!books) {
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        copy_text(s_library_status, sizeof(s_library_status), "内存不足，无法读取有声书");
        xSemaphoreGive(s_state_lock);
        request_ui_sync(sync_library_ui);
        return;
    }

    int count = 0;
    int invalid = 0;
    int root_entries = 0;
    char books_root[UI_AUDIOBOOK_PATH_MAX] = {};
    bool found_root = discover_books_root(books_root, sizeof(books_root), &root_entries);
    if (found_root) {
        DIR *root = opendir(books_root);
        if (!root) {
            int scan_error = errno;
            ESP_LOGE(TAG, "cannot scan %s: errno=%d (%s)", books_root,
                     scan_error, strerror(scan_error));
            found_root = false;
        } else {
            ESP_LOGI(TAG, "scanning %s", books_root);
            struct dirent *entry;
            while ((entry = readdir(root)) && count < AUDIOBOOK_MAX_BOOKS) {
                if (entry->d_name[0] == '.') continue;
                char directory[UI_AUDIOBOOK_PATH_MAX];
                join_path(directory, sizeof(directory), books_root, entry->d_name);
                /* FatFs 的 stat() 对 UTF-8 长路径在部分卡片/固件组合上可能失败。
                 * 直接打开候选目录和 bookinfo.json，避免把中文书名目录误判为空。 */
                DIR *book_directory = opendir(directory);
                if (!book_directory) continue;
                closedir(book_directory);
                ESP_LOGI(TAG, "book candidate: %s", directory);
                if (!read_book_summary(directory, &books[count])) {
                    invalid++;
                    continue;
                }
                count++;
            }
            closedir(root);
        }
    }

    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    free(s_books);
    s_books = books;
    s_book_count = count;
    if (!found_root) {
        if (root_entries < 0)
            copy_text(s_library_status, sizeof(s_library_status),
                      "SD 卡根目录读取失败");
        else if (root_entries == 0)
            copy_text(s_library_status, sizeof(s_library_status),
                      "SD 卡根目录为空，未找到 books 目录");
        else
            copy_text(s_library_status, sizeof(s_library_status),
                      "未找到 SD 卡根目录下的 books 目录");
    } else if (count > 0) {
        snprintf(s_library_status, sizeof(s_library_status), "共找到 %d 本有声书", count);
    } else if (invalid > 0) {
        snprintf(s_library_status, sizeof(s_library_status),
                 "找到 %d 个 bookinfo.json，但摘要解析失败", invalid);
    } else {
        copy_text(s_library_status, sizeof(s_library_status), "SD 根目录的 books 目录中没有书籍");
    }
    xSemaphoreGive(s_state_lock);
    ESP_LOGI(TAG, "library scan complete: books=%d invalid=%d root_entries=%d found=%d",
             count, invalid, root_entries, found_root ? 1 : 0);
    request_ui_sync(sync_library_ui);
}

static bool load_book(int index)
{
    if (index < 0 || index >= s_book_count) return false;
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    s_current_book = index;
    s_chapter_count = 0;
    s_chapter_revision++;
    copy_text(s_detail_status, sizeof(s_detail_status), "正在读取章节信息…");
    xSemaphoreGive(s_state_lock);
    sync_detail_ui_now();

    cJSON *root = read_book_json(s_books[index].directory);
    if (!root) {
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        free(s_chapters);
        s_chapters = NULL;
        s_chapter_revision++;
        copy_text(s_detail_status, sizeof(s_detail_status),
                  "bookinfo.json 读取或解析失败，请查看串口日志");
        xSemaphoreGive(s_state_lock);
        request_ui_sync(sync_detail_ui);
        return false;
    }
    const cJSON *array = cJSON_GetObjectItemCaseSensitive(root, "chapters");
    int count = cJSON_IsArray(array) ? cJSON_GetArraySize(array) : 0;
    if (count <= 0) {
        cJSON_Delete(root);
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        free(s_chapters);
        s_chapters = NULL;
        s_chapter_revision++;
        copy_text(s_detail_status, sizeof(s_detail_status),
                  "chapters 字段不存在或不是非空数组");
        xSemaphoreGive(s_state_lock);
        request_ui_sync(sync_detail_ui);
        ESP_LOGE(TAG, "missing chapters array: %s", s_books[index].directory);
        return false;
    }
    chapter_record_t *chapters = (chapter_record_t *)heap_caps_calloc(
        (size_t)count, sizeof(chapter_record_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!chapters) chapters = (chapter_record_t *)calloc((size_t)count, sizeof(chapter_record_t));
    if (!chapters) {
        cJSON_Delete(root);
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        free(s_chapters);
        s_chapters = NULL;
        s_chapter_revision++;
        copy_text(s_detail_status, sizeof(s_detail_status), "内存不足，无法载入章节列表");
        xSemaphoreGive(s_state_lock);
        request_ui_sync(sync_detail_ui);
        ESP_LOGE(TAG, "cannot allocate %u bytes for %d chapters",
                 (unsigned)((size_t)count * sizeof(chapter_record_t)), count);
        return false;
    }

    int valid = 0;
    for (int i = 0; i < count; i++) {
        const cJSON *chapter = cJSON_GetArrayItem(array, i);
        if (!cJSON_IsObject(chapter)) continue;
        chapter_record_t *record = &chapters[valid];
        const char *title = json_string(chapter, "title");
        if (title && title[0])
            copy_text(record->ui.title, sizeof(record->ui.title), title);
        else
            snprintf(record->ui.title, sizeof(record->ui.title), "第 %d 章", i + 1);
        record->ui.duration_seconds = json_int(chapter, "duration");
        const char *audio = json_string(chapter, "audio_file");
        if (audio) join_path(record->audio_path, sizeof(record->audio_path),
                             s_books[index].directory, audio);
        /* 只有章节声明了独立封面才访问 SD 卡。否则播放器会回退到书籍
         * 封面，避免一本数百章的书对同一封面重复执行数百次 stat()。 */
        if (json_string(chapter, "cover_file")) {
            resolve_cover(record->ui.cover_path, sizeof(record->ui.cover_path),
                          s_books[index].directory, root, chapter);
        }
        valid++;
    }
    cJSON_Delete(root);

    if (valid <= 0) {
        free(chapters);
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        free(s_chapters);
        s_chapters = NULL;
        s_chapter_revision++;
        copy_text(s_detail_status, sizeof(s_detail_status), "chapters 数组中没有有效章节对象");
        xSemaphoreGive(s_state_lock);
        request_ui_sync(sync_detail_ui);
        ESP_LOGE(TAG, "no valid chapter objects: %s", s_books[index].directory);
        return false;
    }

    /* 恢复播放进度：仅当当前没有活动章节时（例如刚从书架切换到这本书）
     * 才从 history.json 载入，避免覆盖正在播放书籍的实时进度。 */
    int saved_chapter = -1;
    int saved_position = 0;
    read_history(index, &saved_chapter, &saved_position);

    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    free(s_chapters);
    s_chapters = chapters;
    s_chapter_count = valid;
    s_current_book = index;
    s_chapter_revision++;
    s_detail_status[0] = '\0';
    if (s_current_chapter < 0 && saved_chapter >= 0 && saved_chapter < valid) {
        s_current_chapter = saved_chapter;
        s_position_seconds = saved_position;
    }
    if (s_current_chapter >= valid) s_current_chapter = -1;
    s_last_saved_chapter = s_current_chapter;
    s_last_saved_position = s_position_seconds;
    xSemaphoreGive(s_state_lock);
    ESP_LOGI(TAG, "loaded %d/%d chapters from %s (largest PSRAM block %u)",
             valid, count, s_books[index].directory,
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    request_ui_sync(sync_detail_ui);
    return true;
}

static void close_audio(void)
{
    if (s_audio_file) fclose(s_audio_file);
    s_audio_file = NULL;
    s_audio_format = AUDIO_FORMAT_NONE;
    s_audio_size = 0;
    s_audio_sample_rate = 0;
    s_samples_played = 0;
    s_input_length = 0;
    s_input_offset = 0;
    bsp_audio_spk_stop();
    app_xiaozhi_wake_set_audio_busy(false);
    app_powersave_set_audio_playback(0);
}

static void reset_decoders(audio_decoders_t &decoders)
{
    decoders.mp3.reset();
    if (decoders.aac) esp_aac_dec_reset(decoders.aac);
}

static bool prepare_aac_decoder(audio_decoders_t &decoders)
{
    if (decoders.aac) return esp_aac_dec_reset(decoders.aac) == ESP_AUDIO_ERR_OK;
    esp_aac_dec_cfg_t config = ESP_AAC_DEC_CONFIG_DEFAULT();
    config.aac_plus_enable = false;
    esp_audio_err_t result = esp_aac_dec_open(&config, sizeof(config), &decoders.aac);
    if (result != ESP_AUDIO_ERR_OK) {
        ESP_LOGE(TAG, "AAC decoder open failed: %d", result);
        decoders.aac = NULL;
        return false;
    }
    return true;
}

static bool open_chapter(int index, audio_decoders_t &decoders)
{
    if (index < 0 || index >= s_chapter_count || !s_chapters[index].audio_path[0]) return false;
    audio_format_t format = audio_format_from_path(s_chapters[index].audio_path);
    close_audio();
    if (format == AUDIO_FORMAT_MP3) {
        decoders.mp3.reset();
    } else if (format == AUDIO_FORMAT_AAC) {
        if (!prepare_aac_decoder(decoders)) return false;
    } else {
        ESP_LOGE(TAG, "unsupported audio format: %s", s_chapters[index].audio_path);
        return false;
    }
    s_audio_file = fopen(s_chapters[index].audio_path, "rb");
    if (!s_audio_file) {
        ESP_LOGE(TAG, "open failed: %s", s_chapters[index].audio_path);
        return false;
    }
    s_audio_format = format;
    app_xiaozhi_wake_set_audio_busy(true);
    app_powersave_set_audio_playback(1);
    fseek(s_audio_file, 0, SEEK_END);
    s_audio_size = ftell(s_audio_file);
    fseek(s_audio_file, 0, SEEK_SET);
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    s_current_chapter = index;
    s_position_seconds = 0;
    s_playing = 1;
    xSemaphoreGive(s_state_lock);
    request_ui_sync(sync_detail_ui);
    request_ui_sync(sync_player_ui);
    save_history();
    return true;
}

static void seek_chapter(int seconds, audio_decoders_t &decoders)
{
    if (!s_audio_file || s_current_chapter < 0) return;
    int duration = s_chapters[s_current_chapter].ui.duration_seconds;
    if (duration <= 0 || s_audio_size <= 0) return;
    if (seconds < 0) seconds = 0;
    if (seconds >= duration) seconds = duration - 1;
    long offset = (long)((int64_t)s_audio_size * seconds / duration);
    fseek(s_audio_file, offset, SEEK_SET);
    if (s_audio_format == AUDIO_FORMAT_AAC && decoders.aac)
        esp_aac_dec_reset(decoders.aac);
    else
        decoders.mp3.reset();
    s_audio_sample_rate = 0;
    s_samples_played = 0;
    s_input_length = 0;
    s_input_offset = 0;
    xSemaphoreTake(s_state_lock, portMAX_DELAY);
    s_position_seconds = seconds;
    xSemaphoreGive(s_state_lock);
    request_ui_sync(sync_player_ui);
    save_history();
}

static void enqueue(command_type_t type, int value)
{
    if (!s_commands) return;
    command_t cmd = {};
    cmd.type = type;
    cmd.value = value;
    xQueueSend(s_commands, &cmd, 0);
}

static void on_open_book(int index) { enqueue(CMD_OPEN_BOOK, index); }
static void on_play_chapter(int index) { enqueue(CMD_PLAY_CHAPTER, index); }
static void on_continue(void) { enqueue(CMD_RESUME, 0); }
static void on_toggle(void) { enqueue(CMD_TOGGLE, 0); }
static void on_previous(void) { enqueue(CMD_PREVIOUS, 0); }
static void on_next(void) { enqueue(CMD_NEXT, 0); }
static void on_seek(int seconds) { enqueue(CMD_SEEK, seconds); }

static void handle_command(const command_t &cmd, audio_decoders_t &decoders)
{
    switch (cmd.type) {
        case CMD_OPEN_BOOK:
            if (cmd.value != s_current_book) {
                /* 切换到另一本书前，先把当前书籍的进度落盘。 */
                save_history();
                close_audio();
                reset_decoders(decoders);
                xSemaphoreTake(s_state_lock, portMAX_DELAY);
                s_current_chapter = -1;
                s_position_seconds = 0;
                s_playing = 0;
                xSemaphoreGive(s_state_lock);
            }
            load_book(cmd.value);
            break;
        case CMD_PLAY_CHAPTER:
            /* 点击具体章节：从该章节开头播放。 */
            open_chapter(cmd.value, decoders);
            break;
        case CMD_RESUME: {
            /* 继续播放：打开上次章节并跳转到已保存的秒数。 */
            int target = s_current_chapter >= 0 ? s_current_chapter : 0;
            int resume = s_position_seconds;
            if (target < 0 || target >= s_chapter_count) target = 0;
            if (open_chapter(target, decoders) && resume > 0)
                seek_chapter(resume, decoders);
            break;
        }
        case CMD_TOGGLE:
            if (!s_audio_file && s_current_chapter >= 0) {
                open_chapter(s_current_chapter, decoders);
            } else if (s_audio_file) {
                xSemaphoreTake(s_state_lock, portMAX_DELAY);
                s_playing = !s_playing;
                int playing = s_playing;
                xSemaphoreGive(s_state_lock);
                if (!playing) {
                    bsp_audio_spk_stop();
                    app_powersave_set_audio_playback(0);
                    save_history();
                } else if (s_audio_sample_rate > 0) {
                    app_powersave_set_audio_playback(1);
                    bsp_audio_spk_start(s_audio_sample_rate);
                }
                request_ui_sync(sync_detail_ui);
                request_ui_sync(sync_player_ui);
            }
            break;
        case CMD_PREVIOUS:
            if (s_current_chapter > 0) open_chapter(s_current_chapter - 1, decoders);
            else seek_chapter(0, decoders);
            break;
        case CMD_NEXT:
            if (s_current_chapter + 1 < s_chapter_count)
                open_chapter(s_current_chapter + 1, decoders);
            break;
        case CMD_SEEK:
            seek_chapter(cmd.value, decoders);
            break;
    }
}

static bool write_pcm(const int16_t *pcm, size_t samples, int channels, int16_t *mono)
{
    if (channels == 2) {
        for (size_t i = 0; i < samples; i++)
            mono[i] = (int16_t)(((int32_t)pcm[i * 2] + pcm[i * 2 + 1]) / 2);
    } else if (channels == 1) {
        memcpy(mono, pcm, samples * sizeof(int16_t));
    } else {
        ESP_LOGE(TAG, "unsupported channel count: %d", channels);
        return false;
    }
    if (bsp_audio_spk_write(mono, (int)samples) != ESP_OK) return false;
    s_samples_played += (int64_t)samples;
    if (s_audio_sample_rate > 0) {
        int base = s_position_seconds;
        int decoded = (int)(s_samples_played / s_audio_sample_rate);
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        s_position_seconds = base + decoded;
        xSemaphoreGive(s_state_lock);
        s_samples_played %= s_audio_sample_rate;
    }
    return true;
}

static bool decode_one_mp3(micro_mp3::Mp3Decoder &decoder, uint8_t *input,
                           int16_t *pcm, int16_t *mono)
{
    while (true) {
        if (s_input_offset >= s_input_length) {
            s_input_length = fread(input, 1, AUDIOBOOK_IO_CHUNK, s_audio_file);
            s_input_offset = 0;
            if (s_input_length == 0) return false;
        }
        size_t consumed = 0;
        size_t samples = 0;
        micro_mp3::Mp3Result result = decoder.decode(
            input + s_input_offset, s_input_length - s_input_offset,
            reinterpret_cast<uint8_t *>(pcm),
            micro_mp3::MP3_MIN_OUTPUT_BUFFER_BYTES, consumed, samples);
        s_input_offset += consumed;
        if (result == micro_mp3::MP3_STREAM_INFO_READY) {
            s_audio_sample_rate = decoder.get_sample_rate();
            if (s_audio_sample_rate > 0) bsp_audio_spk_start(s_audio_sample_rate);
        } else if (result == micro_mp3::MP3_OK && samples > 0) {
            int channels = decoder.get_channels();
            if (s_audio_sample_rate <= 0) {
                s_audio_sample_rate = decoder.get_sample_rate();
                bsp_audio_spk_start(s_audio_sample_rate);
            }
            return write_pcm(pcm, samples, channels, mono);
        }
        if (result < 0 && result != micro_mp3::MP3_DECODE_ERROR) return false;
        if (consumed == 0) {
            /* 损坏帧或无法同步时前进一个字节，避免同一输入永久空转。 */
            s_input_offset++;
        }
    }
}

static bool fill_audio_input(uint8_t *input, size_t needed)
{
    size_t remaining = s_input_length - s_input_offset;
    if (s_input_offset > 0 && remaining > 0)
        memmove(input, input + s_input_offset, remaining);
    s_input_length = remaining;
    s_input_offset = 0;
    while (s_input_length < needed && s_input_length < AUDIOBOOK_IO_CHUNK) {
        size_t read = fread(input + s_input_length, 1,
                            AUDIOBOOK_IO_CHUNK - s_input_length, s_audio_file);
        if (read == 0) break;
        s_input_length += read;
    }
    return s_input_length >= needed;
}

static int adts_frame_length(const uint8_t *header)
{
    /* ADTS: 12-bit sync word, zero layer bits, then a 13-bit frame length. */
    if (header[0] != 0xff || (header[1] & 0xf6) != 0xf0) return 0;
    int header_size = (header[1] & 1) ? 7 : 9;
    int frame_size = ((header[3] & 3) << 11) | (header[4] << 3) |
                     ((header[5] & 0xe0) >> 5);
    return frame_size >= header_size ? frame_size : 0;
}

static bool next_adts_frame(uint8_t *input, uint8_t **frame, size_t *frame_size)
{
    while (fill_audio_input(input, 7)) {
        while (s_input_offset + 7 <= s_input_length) {
            int size = adts_frame_length(input + s_input_offset);
            if (size > 0 && size <= AUDIOBOOK_IO_CHUNK) {
                size_t lookahead = (size_t)size + 2;
                bool has_next_header = lookahead <= AUDIOBOOK_IO_CHUNK &&
                                       fill_audio_input(input, lookahead);
                if (s_input_length < (size_t)size) return false;
                /* When seeking into compressed payload, an accidental 0xfff bit
                 * pattern must not be accepted as a frame boundary. */
                if (has_next_header &&
                    (input[size] != 0xff || (input[size + 1] & 0xf6) != 0xf0)) {
                    s_input_offset++;
                    continue;
                }
                *frame = input + s_input_offset;
                *frame_size = (size_t)size;
                return true;
            }
            s_input_offset++;
        }
    }
    return false;
}

static bool decode_one_aac(void *decoder, uint8_t *input,
                           int16_t *pcm, int16_t *mono)
{
    while (true) {
        uint8_t *frame_data = NULL;
        size_t frame_size = 0;
        if (!next_adts_frame(input, &frame_data, &frame_size)) return false;

        esp_audio_dec_in_raw_t raw = {};
        raw.buffer = frame_data;
        raw.len = (uint32_t)frame_size;
        esp_audio_dec_out_frame_t output = {};
        output.buffer = reinterpret_cast<uint8_t *>(pcm);
        output.len = AUDIOBOOK_PCM_BUFFER_BYTES;
        esp_audio_dec_info_t info = {};
        esp_audio_err_t result = esp_aac_dec_decode(decoder, &raw, &output, &info);
        /* Each call receives exactly one complete ADTS frame. Skip the whole frame
         * after a recoverable decode error so a damaged chapter cannot deadlock. */
        s_input_offset += frame_size;
        if (result == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
            ESP_LOGE(TAG, "AAC PCM buffer needs %u bytes", (unsigned)output.needed_size);
            return false;
        }
        if (result != ESP_AUDIO_ERR_OK) {
            ESP_LOGW(TAG, "AAC frame decode failed: %d", result);
            continue;
        }
        if (output.decoded_size == 0) continue;
        if (info.bits_per_sample != 16 || (info.channel != 1 && info.channel != 2)) {
            ESP_LOGE(TAG, "unsupported AAC output: %u-bit %u-channel",
                     info.bits_per_sample, info.channel);
            return false;
        }
        if (s_audio_sample_rate != (int)info.sample_rate) {
            s_audio_sample_rate = (int)info.sample_rate;
            if (s_audio_sample_rate <= 0 || bsp_audio_spk_start(s_audio_sample_rate) != ESP_OK)
                return false;
            ESP_LOGI(TAG, "AAC stream: %d Hz, %u channel, %u bps",
                     s_audio_sample_rate, info.channel, (unsigned)info.bitrate);
        }
        size_t samples = output.decoded_size /
                         (sizeof(int16_t) * (size_t)info.channel);
        return write_pcm(pcm, samples, info.channel, mono);
    }
}

static void audiobook_task(void *)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = GPIO_NUM_48;
    slot.cmd = GPIO_NUM_47;
    slot.d0 = GPIO_NUM_2;
    slot.d1 = GPIO_NUM_NC;
    slot.d2 = GPIO_NUM_NC;
    slot.d3 = GPIO_NUM_NC;
    esp_vfs_fat_sdmmc_mount_config_t mount = {};
    mount.format_if_mount_failed = false;
    mount.max_files = 6;
    mount.allocation_unit_size = 16 * 1024;
    sdmmc_card_t *card = NULL;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT_POINT, &host, &slot, &mount, &card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SD mount failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        copy_text(s_library_status, sizeof(s_library_status), "SD 卡未插入或挂载失败");
        xSemaphoreGive(s_state_lock);
        request_ui_sync(sync_library_ui);
    } else {
        ESP_LOGI(TAG, "SD mounted: CLK=48 CMD=47 DAT0=2 (1-bit)");
        sdmmc_card_print_info(stdout, card);
        scan_library();
    }

    audio_decoders_t decoders = {};
    uint8_t *input = (uint8_t *)audio_buffer_alloc(AUDIOBOOK_IO_CHUNK);
    int16_t *pcm = (int16_t *)fast_audio_buffer_alloc(
        AUDIOBOOK_PCM_BUFFER_BYTES);
    int16_t *mono = (int16_t *)fast_audio_buffer_alloc(
        AUDIOBOOK_PCM_BUFFER_BYTES);
    if (!input || !pcm || !mono) {
        ESP_LOGE(TAG, "audio decoder buffer allocation failed");
    } else {
        ESP_LOGI(TAG, "stream ready: core=%d input=%u bytes, fast PCM buffers",
                 xPortGetCoreID(), (unsigned)AUDIOBOOK_IO_CHUNK);
    }
    while (true) {
        command_t cmd;
        TickType_t wait = (s_audio_file && s_playing && input && pcm && mono) ? 0 : portMAX_DELAY;
        if (xQueueReceive(s_commands, &cmd, wait) == pdTRUE) {
            handle_command(cmd, decoders);
            continue;
        }
        if (!s_audio_file || !s_playing || !input || !pcm || !mono) continue;
        bool decoded = s_audio_format == AUDIO_FORMAT_AAC
                           ? decode_one_aac(decoders.aac, input, pcm, mono)
                           : decode_one_mp3(decoders.mp3, input, pcm, mono);
        if (!decoded) {
            int next = s_current_chapter + 1;
            if (next < s_chapter_count) {
                /* 自动进入下一章：open_chapter 内部会保存新章节进度。 */
                open_chapter(next, decoders);
            } else {
                close_audio();
                xSemaphoreTake(s_state_lock, portMAX_DELAY);
                s_playing = 0;
                xSemaphoreGive(s_state_lock);
                request_ui_sync(sync_detail_ui);
                request_ui_sync(sync_player_ui);
                save_history();
            }
        } else if (s_current_chapter >= 0 &&
                   (s_current_chapter != s_last_saved_chapter ||
                    s_position_seconds - s_last_saved_position >=
                        AUDIOBOOK_HISTORY_SAVE_STEP)) {
            /* 播放过程中按秒数节流写盘，避免频繁写 SD 卡。 */
            save_history();
        }
    }
}

static void audiobook_ui_task(void *)
{
    unsigned detail_divider = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(500));
        xSemaphoreTake(s_state_lock, portMAX_DELAY);
        int playing = s_playing;
        xSemaphoreGive(s_state_lock);
        if (!playing) continue;
        request_ui_sync(sync_player_ui);
        if (++detail_divider >= 4) {
            detail_divider = 0;
            request_ui_sync(sync_detail_ui);
        }
    }
}

esp_err_t app_audiobook_init(void)
{
    s_state_lock = xSemaphoreCreateMutex();
    s_commands = xQueueCreate(12, sizeof(command_t));
    if (!s_state_lock || !s_commands) return ESP_ERR_NO_MEM;
    ui_audiobook_handlers_t handlers = {};
    handlers.open_book = on_open_book;
    handlers.play_chapter = on_play_chapter;
    handlers.continue_play = on_continue;
    handlers.toggle_play = on_toggle;
    handlers.previous_chapter = on_previous;
    handlers.next_chapter = on_next;
    handlers.seek = on_seek;
    ui_audiobook_set_handlers(&handlers);
    BaseType_t ret = xTaskCreatePinnedToCoreWithCaps(
        audiobook_task, "audiobook", 20480, NULL, 6, NULL, 1,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ret != pdPASS) return ESP_ERR_NO_MEM;
    BaseType_t ui_ret = xTaskCreatePinnedToCoreWithCaps(
        audiobook_ui_task, "audiobook_ui", 3072, NULL, 1, NULL, 0,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ui_ret != pdPASS) ESP_LOGW(TAG, "audiobook UI task creation failed");
    return ESP_OK;
}
