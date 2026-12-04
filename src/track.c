#include "track.h"
#include "settings.h"
#include <glib/gi18n.h>
#include <string.h>

/* Год из начала ISO-даты (первые 4 цифры) или 0, если дата пуста/битая. */
static guint date_year_value(const char *date) {
    if (!date) return 0;
    for (guint i = 0; i < 4; i++) {
        if (date[i] < '0' || date[i] > '9') return 0;
    }
    return (guint)(date[0] - '0') * 1000 + (guint)(date[1] - '0') * 100
         + (guint)(date[2] - '0') * 10   + (guint)(date[3] - '0');
}

/* Читает ndigits цифр из date, начиная с позиции start (проверяя границы).
 * Возвращает 0, если очередной символ не цифра (строка кончилась/битая). */
static guint date_digits(const char *date, guint start, guint ndigits) {
    guint v = 0;
    for (guint i = 0; i < ndigits; i++) {
        char c = date[start + i];
        if (c < '0' || c > '9') return 0;
        v = v * 10 + (guint)(c - '0');
    }
    return v;
}

static const char *const MONTHS_NOM[] = {
    N_("январь"), N_("февраль"), N_("март"), N_("апрель"), N_("май"), N_("июнь"),
    N_("июль"), N_("август"), N_("сентябрь"), N_("октябрь"), N_("ноябрь"), N_("декабрь")
};
static const char *const MONTHS_GEN[] = {
    N_("января"), N_("февраля"), N_("марта"), N_("апреля"), N_("мая"), N_("июня"),
    N_("июля"), N_("августа"), N_("сентября"), N_("октября"), N_("ноября"), N_("декабря")
};

int track_date_compare(const char *a, const char *b) {
    gboolean ea = !a || !*a;
    gboolean eb = !b || !*b;
    if (ea && eb) return 0;
    if (ea) return 1;  /* неизвестная дата — в конец */
    if (eb) return -1;
    /* ISO-формат сравнивается лексикографически: «2025» < «2025-10» <
     * «2025-10-25». */
    return g_strcmp0(a, b);
}

char *track_date_year(const char *date) {
    guint y = date_year_value(date);
    if (y == 0) return NULL;
    return g_strdup_printf("%04u", y);
}

char *track_date_display(const char *date) {
    guint y = date_year_value(date);
    if (y == 0) return NULL;

    /* Только год. */
    if (date[4] != '-') return g_strdup_printf("%04u", y);

    guint m = date_digits(date, 5, 2);
    if (m < 1 || m > 12) return g_strdup_printf("%04u", y);

    /* Год и месяц. */
    if (date[7] != '-') return g_strdup_printf("%s %04u", _(MONTHS_NOM[m - 1]), y);

    guint d = date_digits(date, 8, 2);
    if (d < 1 || d > 31) return g_strdup_printf("%s %04u", _(MONTHS_NOM[m - 1]), y);

    /* Полная дата. */
    return g_strdup_printf("%u %s %04u", d, _(MONTHS_GEN[m - 1]), y);
}

char *track_album_key(const char *album, const char *album_artist) {
    return g_strdup_printf("%s\x1f%s", album ? album : "",
                           album_artist ? album_artist : "");
}

/* Общий сплиттер тега: режет строку по скомпилированному выражению re,
 * обрезает пробелы и отбрасывает пустые куски. Если re == NULL (разбиение
 * выключено в настройках), тег возвращается как единственный элемент.
 * Возвращает NULL-терминированный массив строк (g_strfreev) либо NULL, если
 * тег пуст. */
static char **split_by_regex(const char *tag, GRegex *re) {
    if (!tag || !*tag) return NULL;

    if (!re) {
        char *trimmed = g_strstrip(g_strdup(tag));
        if (!*trimmed) {
            g_free(trimmed);
            return NULL;
        }
        char **one = g_new0(char *, 2);
        one[0] = trimmed;
        return one;
    }

    char **parts = g_regex_split(re, tag, 0);
    GPtrArray *out = g_ptr_array_new();
    for (guint i = 0; parts[i] != NULL; i++) {
        char *trimmed = g_strstrip(g_strdup(parts[i]));
        if (*trimmed)
            g_ptr_array_add(out, trimmed);
        else
            g_free(trimmed);
    }
    g_strfreev(parts);

    if (out->len == 0) {
        g_ptr_array_free(out, TRUE);
        return NULL;
    }
    g_ptr_array_add(out, NULL);
    return (char **)g_ptr_array_free(out, FALSE);
}

char **track_split_artists(const char *artist_tag) {
    return split_by_regex(artist_tag, tag_split_regex(TRUE));
}

char **track_split_genres(const char *genre_tag) {
    return split_by_regex(genre_tag, tag_split_regex(FALSE));
}

gboolean track_is_single(const Track *t) {
    if (!t || !t->album || !*t->album) return TRUE;
    return g_strcmp0(t->album, TRACK_UNKNOWN_ALBUM) == 0;
}

const char *track_display_album(const char *album) {
    if (g_strcmp0(album, TRACK_UNKNOWN_ALBUM) == 0)
        return _("Неизвестный альбом");
    return album;
}

Track *track_new(const char *uri, const char *title, const char *artist,
                 const char *album, const char *album_artist, const char *genre,
                 guint track_number, guint disc_number, const char *disc_subtitle,
                 const char *date, const char *cover_path, guint duration) {
    Track *t = g_new0(Track, 1);
    t->refcount      = 1;
    t->uri           = g_strdup(uri);
    t->title         = g_strdup(title);
    t->artist        = g_strdup(artist);
    t->album         = g_strdup(album);
    t->album_artist  = g_strdup(album_artist);
    t->genre         = g_strdup(genre);
    t->track_number  = track_number;
    t->disc_number   = disc_number;
    t->disc_subtitle = g_strdup(disc_subtitle);
    t->date          = g_strdup(date);
    t->year          = date_year_value(date);
    t->cover_path    = g_strdup(cover_path);
    t->duration      = duration;
    return t;
}

Track *track_copy(const Track *t) {
    if (!t) return NULL;
    Track *copy = track_new(t->uri, t->title, t->artist, t->album, t->album_artist,
                            t->genre, t->track_number, t->disc_number, t->disc_subtitle,
                            t->date, t->cover_path, t->duration);
    copy->mtime = t->mtime;
    copy->size  = t->size;
    return copy;
}

Track *track_ref(Track *t) {
    if (t) g_atomic_int_inc(&t->refcount);
    return t;
}

void track_unref(Track *t) {
    if (!t) return;
    if (!g_atomic_int_dec_and_test(&t->refcount)) return;
    g_free(t->uri);
    g_free(t->title);
    g_free(t->artist);
    g_free(t->album);
    g_free(t->album_artist);
    g_free(t->genre);
    g_free(t->disc_subtitle);
    g_free(t->date);
    g_free(t->cover_path);
    g_free(t);
}
