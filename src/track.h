#pragma once
#include <glib.h>

typedef struct {
    /* Счётчик ссылок: один и тот же трек разделяется между кэшем медиатеки,
     * списками UI, очередью плеера и плейлистами, чтобы не держать несколько
     * полных копий метаданных. Атомарный — объекты создаются и удерживаются в
     * разных потоках (сканер, watcher). */
    gint refcount;
    char *uri;
    char *title;
    char *artist;
    char *album;
    char *album_artist;
    char *genre;
    guint track_number;
    guint disc_number;
    char *disc_subtitle;
    /* Дата релиза в ISO-виде: «ГГГГ», «ГГГГ-ММ» или «ГГГГ-ММ-ДД» (NULL — нет).
     * Тег может содержать только год, поэтому строку храним целиком, а год
     * (для быстрых числовых проверок и обратной совместимости) выводим из неё. */
    char *date;
    guint year;
    char *cover_path;
    guint duration; /* длительность трека в секундах (0 — неизвестна) */
    /* Паспорт файла на диске: нужен кэшу и инкрементальному обновлению, чтобы
     * перечитывать теги только у новых или изменённых файлов. */
    gint64  mtime;  /* время последней модификации, секунды эпохи (0 — неизвестно) */
    guint64 size;   /* размер файла в байтах */
} Track;

Track *track_new(const char *uri, const char *title, const char *artist,
                 const char *album, const char *album_artist, const char *genre,
                 guint track_number, guint disc_number, const char *disc_subtitle,
                 const char *date, const char *cover_path, guint duration);
/* Новая независимая копия трека (счётчик ссылок = 1). Нужна редко: обычно
 * достаточно track_ref() на существующий объект. */
Track *track_copy(const Track *track);
/* Увеличивает счётчик ссылок и возвращает тот же указатель (для chaining). */
Track *track_ref(Track *track);
/* Уменьшает счётчик ссылок; освобождает трек, когда ссылок не осталось. */
void   track_unref(Track *track);

/* Разбивает тег исполнителя (artist или album_artist) на отдельных
 * исполнителей по разделителям: запятая, точка с запятой, « & », а также
 * « feat. », « ft. », « featuring », « vs. », « versus » (регистр не важен).
 * Возвращает NULL-терминированный массив строк, который нужно освобождать
 * через g_strfreev(), либо NULL, если тег пуст. */
char **track_split_artists(const char *artist_tag);

/* То же для жанров: разбивает тег жанра по разделителям (запятая, точка с
 * запятой, слэш, « & »). Возвращает NULL-терминированный массив строк
 * (g_strfreev) или NULL, если тег пуст. */
char **track_split_genres(const char *genre_tag);

/* Сравнение двух ISO-дат релиза (см. поле date). Пустая/неизвестная дата
 * считается «большей» — при сортировке по возрастанию уходит в конец.
 * Возвращает <0, 0 или >0. */
int track_date_compare(const char *a, const char *b);

/* Год из ISO-даты строкой «ГГГГ» (g_free) или NULL, если дата пуста/битая. */
char *track_date_year(const char *date);

/* Человекочитаемая дата для показа: «2025» для «ГГГГ», «октябрь 2025» для
 * «ГГГГ-ММ», «25 октября 2025» для «ГГГГ-ММ-ДД». Возвращает новую строку
 * (g_free) или NULL, если даты нет. */
char *track_date_display(const char *date);

/* Заглушка альбома, которую подставляет сканер, когда тег альбома отсутствует.
 * Значение намеренно НЕ переводится: оно хранится в кэше и в поле Track.album и
 * участвует в сравнении track_is_single() и в ключе группировки альбомов, поэтому
 * должно быть одинаковым в любом языке. Для показа есть track_display_album(). */
#define TRACK_UNKNOWN_ALBUM "Неизвестный альбом"

/* Отображаемое название альбома: известная заглушка переводится, остальные
 * значения (в т.ч. NULL) возвращаются как есть. */
const char *track_display_album(const char *album);

/* Ключ идентичности альбома «название + album_artist» единым способом для всех,
 * кто помечает альбомы (любимое, индекс «альбом→треки», кэш страниц). Возвращает
 * новую строку (g_free). Единый ключ исключает расхождение пометок, если один
 * из вызывающих изменит формат. */
char *track_album_key(const char *album, const char *album_artist);

/* «Сингл» — трек без альбома: тег пуст либо подставлена заглушка
 * TRACK_UNKNOWN_ALBUM. */
gboolean track_is_single(const Track *track);
