#pragma once
#include <glib.h>

/* Настройки разбиения тегов (tag-splitting). Для исполнителей и жанров хранится
 * собственный список разделителей, который можно редактировать в окне настроек.
 * Хранятся в ~/.config/denchiku/settings.ini. */

typedef struct {
    gboolean  enabled;     /* включено ли разбиение для этой категории */
    GPtrArray *separators; /* char* — пользуемые списком разделители */
} TagSplitCategory;

typedef struct {
    TagSplitCategory artists;
    TagSplitCategory genres;
} TagSplitSettings;

/* Глобальный синглтон настроек. При первом обращении значения по умолчанию уже
 * заданы; файл на диске подхватывается через settings_load(). */
TagSplitSettings *tag_split_settings(void);

/* Загружает настройки с диска (best-effort) и пересобирает кэш выражений. */
void settings_load(void);

/* Сохраняет настройки на диск (best-effort). */
void settings_save(void);

/* Пересобирает кэш скомпилированных выражений из текущих значений. Вызывать
 * после изменения tag_split_settings(). */
void settings_rebuild(void);

/* Скомпилированное выражение-разделитель для категории (artists: TRUE —
 * исполнители, FALSE — жанры) либо NULL, если разбиение выключено. */
GRegex *tag_split_regex(gboolean artists);

/* Список разделителей категории (artists: TRUE — исполнители, FALSE — жанры).
 * Возвращается внутренний массив, элементы — char*. */
GPtrArray *tag_split_separators(gboolean artists);

/* Добавляет разделитель, если его ещё нет (пустая строка игнорируется). */
void tag_split_add_separator(gboolean artists, const char *separator);

/* Удаляет разделитель, если он есть. */
void tag_split_remove_separator(gboolean artists, const char *separator);

/* ===== внешний редактор тегов =====
 * Denchiku сам теги не правит: для этого запускается выбранное пользователем
 * приложение. Значение — идентификатор .desktop, путь к .desktop-файлу или путь
 * к исполняемому файлу; пустая строка означает «не выбрано». */

/* Выбранный редактор тегов (может быть ""). Возвращается внутренняя строка. */
const char *settings_tag_editor(void);

/* Устанавливает редактор тегов и сохраняет настройки. NULL/"" очищает выбор. */
void settings_set_tag_editor(const char *editor);

/* ===== папки медиатеки =====
 * Список папок, которые сканируются в поисках музыки. По умолчанию содержит
 * системную папку «Музыка» (XDG_MUSIC_DIR в Linux, стандартная папка музыки в
 * Windows и Android), но пользователь может добавить сторонние папки.
 * Хранятся в settings.ini. */

/* Список папок (элементы — char*). Возвращается внутренний массив: его можно
 * читать только из главного потока. Для фоновых задач есть снимок ниже. */
GPtrArray *settings_music_folders(void);

/* Потокобезопасный снимок списка: NULL-терминированный массив char* (владеет
 * вызывающий, освобождать через g_strfreev). */
char **settings_music_folders_snapshot(void);

/* Добавляет папку, если её ещё нет (путь нормализуется, дубликаты и пустые
 * строки игнорируются). Сохранение выполняет вызывающий (settings_save). */
void settings_add_music_folder(const char *path);

/* Удаляет папку, если она есть. Сохранение выполняет вызывающий. */
void settings_remove_music_folder(const char *path);

/* ===== статистика прослушиваний =====
 * Прослушивание засчитывается, только если трек прослушан хотя бы на этот
 * процент длительности. Хранится в settings.ini. */
#define SETTINGS_PLAY_COUNT_PERCENT_DEFAULT 50

/* Порог зачёта прослушивания в процентах (1..100). */
guint settings_play_count_percent(void);
/* Устанавливает порог (зажимается в 1..100) и сохраняет настройки. */
void settings_set_play_count_percent(guint percent);
