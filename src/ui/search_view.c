#include "search_view.h"
#include "album_detail_page.h"
#include "artist_detail_page.h"
#include "track.h"
#include "track_menu.h"
#include "ui_helpers.h"
#include <glib/gi18n.h>
#include <string.h>

/* Раздел «Поиск» в духе Spotify. Устроен как виртуализированный GtkListView:
 * первым элементом модели идёт «шапка» (чипы фильтра, лучший результат и полки
 * альбомов/исполнителей/жанров), следом — треки. Так секции прокручиваются
 * вместе со списком, а строки треков строятся только для видимой области —
 * на больших медиатеках это критично (см. AGENTS.md про виртуализацию). */

/* Сколько карточек рисуем в полке секции, прежде чем показать «Показать все». */
#define SEARCH_SECTION_CAP 10
/* Сколько треков держим в общем списке «Всё» без раскрытия. */
#define SEARCH_TRACK_CAP 100
/* Размер порции строк треков, догружаемой по мере прокрутки (см. append_tracks). */
#define SEARCH_TRACK_PAGE 100
/* Размер обложек карточек в полках и в полноразмерной сетке. */
#define SEARCH_CARD_COVER 120
#define SEARCH_GRID_COVER 150
#define SEARCH_HERO_COVER 140

/* Фильтр результатов: «Всё» показывает все секции, остальные — только одну. */
typedef enum {
    FILTER_ALL = 0,
    FILTER_TRACKS,
    FILTER_ALBUMS,
    FILTER_ARTISTS,
    FILTER_GENRES,
    FILTER_COUNT
} SearchFilter;

static const char *const FILTER_LABELS[FILTER_COUNT] = {
    N_("Всё"), N_("Треки"), N_("Альбомы"), N_("Исполнители"), N_("Жанры")
};

/* ===== элементы модели списка ===== */

#define SEARCH_HEADER_ITEM_TYPE (search_header_item_get_type())
G_DECLARE_FINAL_TYPE(SearchHeaderItem, search_header_item, DENCHIKU, SEARCH_HEADER_ITEM, GObject)
struct _SearchHeaderItem { GObject parent_instance; };
G_DEFINE_FINAL_TYPE(SearchHeaderItem, search_header_item, G_TYPE_OBJECT)
static void search_header_item_class_init(SearchHeaderItemClass *klass) { (void)klass; }
static void search_header_item_init(SearchHeaderItem *self) { (void)self; }

/* Строка трека: держит общий Track* и флаг подсветки. Разметку с подсветкой
 * совпадений строим при привязке строки (только для видимых), а не заранее для
 * всех найденных треков — на широком запросе это экономит тысячи аллокаций. */
#define SEARCH_TRACK_ITEM_TYPE (search_track_item_get_type())
G_DECLARE_FINAL_TYPE(SearchTrackItem, search_track_item, DENCHIKU, SEARCH_TRACK_ITEM, GObject)
struct _SearchTrackItem {
    GObject parent_instance;
    Track *track;          /* заимствованный указатель */
    gboolean playing;
};
enum { TRACK_ITEM_PROP_0, TRACK_ITEM_PROP_PLAYING, TRACK_ITEM_N_PROPS };
static GParamSpec *track_item_props[TRACK_ITEM_N_PROPS];

G_DEFINE_FINAL_TYPE(SearchTrackItem, search_track_item, G_TYPE_OBJECT)

static void search_track_item_finalize(GObject *obj) {
    G_OBJECT_CLASS(search_track_item_parent_class)->finalize(obj);
}

static void search_track_item_set_property(GObject *obj, guint prop_id,
                                           const GValue *value, GParamSpec *pspec) {
    SearchTrackItem *self = DENCHIKU_SEARCH_TRACK_ITEM(obj);
    switch (prop_id) {
        case TRACK_ITEM_PROP_PLAYING: self->playing = g_value_get_boolean(value); break;
        default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, prop_id, pspec);
    }
}

static void search_track_item_get_property(GObject *obj, guint prop_id,
                                           GValue *value, GParamSpec *pspec) {
    SearchTrackItem *self = DENCHIKU_SEARCH_TRACK_ITEM(obj);
    switch (prop_id) {
        case TRACK_ITEM_PROP_PLAYING: g_value_set_boolean(value, self->playing); break;
        default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, prop_id, pspec);
    }
}

static void search_track_item_class_init(SearchTrackItemClass *klass) {
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->finalize = search_track_item_finalize;
    oc->set_property = search_track_item_set_property;
    oc->get_property = search_track_item_get_property;

    track_item_props[TRACK_ITEM_PROP_PLAYING] =
        g_param_spec_boolean("playing", NULL, NULL, FALSE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_NAME);
    g_object_class_install_properties(oc, TRACK_ITEM_N_PROPS, track_item_props);
}

static void search_track_item_init(SearchTrackItem *self) { (void)self; }

static SearchTrackItem *search_track_item_new(Track *t) {
    SearchTrackItem *item = g_object_new(SEARCH_TRACK_ITEM_TYPE, NULL);
    item->track = t;
    return item;
}

/* Карточка полноразмерной сетки «Показать все». */
#define SEARCH_GRID_ITEM_TYPE (search_grid_item_get_type())
G_DECLARE_FINAL_TYPE(SearchGridItem, search_grid_item, DENCHIKU, SEARCH_GRID_ITEM, GObject)
struct _SearchGridItem {
    GObject parent_instance;
    char *title;
    char *subtitle;
    char *cover;
    char *album_artist;   /* для открытия альбома */
    gboolean is_artist;
};

G_DEFINE_FINAL_TYPE(SearchGridItem, search_grid_item, G_TYPE_OBJECT)

static void search_grid_item_finalize(GObject *obj) {
    SearchGridItem *self = DENCHIKU_SEARCH_GRID_ITEM(obj);
    g_free(self->title);
    g_free(self->subtitle);
    g_free(self->cover);
    g_free(self->album_artist);
    G_OBJECT_CLASS(search_grid_item_parent_class)->finalize(obj);
}

static void search_grid_item_class_init(SearchGridItemClass *klass) {
    G_OBJECT_CLASS(klass)->finalize = search_grid_item_finalize;
}
static void search_grid_item_init(SearchGridItem *self) { (void)self; }

/* ===== внутренние структуры ===== */

/* Сущность результатов (альбом или исполнитель) с подсчитанным счётом. */
typedef struct {
    char *name;
    char *subtitle;      /* исполнитель альбома; NULL для исполнителя */
    char *cover;
    char *name_markup;   /* имя с подсветкой совпадений */
    gint score;
} SearchEntity;

/* Нормализованные поля трека: считаются один раз на снимок медиатеки, чтобы
 * каждое нажатие клавиши не нормализовало тысячи строк заново. */
typedef struct {
    Track *track;        /* заимствованный */
    char *title;
    char *artist;
    char *album;
    char *album_artist;
    char *genre;
} SearchIndexEntry;

/* Трек с очком релевантности (для сортировки результатов). */
typedef struct {
    Track *track;
    gint score;
} ScoredTrack;

struct _SearchView {
    Player *player;
    AdwOverlaySplitView *split_view;

    GPtrArray *tracks;      /* полная медиатека (удерживаемая ссылка) */
    GPtrArray *idx;         /* SearchIndexEntry* по всем трекам */

    AdwNavigationView *nav;
    AdwNavigationPage *root;

    GtkSearchEntry *entry;
    GtkStack *state_stack;  /* idle / results / empty */

    /* Шапка результатов: держим виджет вне списка, чтобы он не разрушался
     * при перепривязке элемента списка (шапка — элемент 0). */
    GtkWidget *header_widget;
    GtkWidget *chips_box;   /* AdwWrapBox с чипами фильтра */
    GtkWidget *chips[FILTER_COUNT];
    GtkWidget *hero_box;
    GtkWidget *albums_section;
    GtkWidget *albums_row_box;
    GtkWidget *albums_showall;
    GtkWidget *artists_section;
    GtkWidget *artists_row_box;
    GtkWidget *artists_showall;
    GtkWidget *genres_section;
    GtkWidget *genres_box;
    GtkWidget *tracks_header;
    GtkWidget *tracks_count_lbl;
    GtkWidget *tracks_showall;

    GListStore *store;
    GtkListView *list_view;
    GtkScrolledWindow *scroll;
    GtkAdjustment *vadj;

    /* Результаты текущего запроса. */
    GPtrArray *tokens;      /* char* нормализованные токены запроса */
    GPtrArray *all_tracks;  /* Track* заимствованные, по убыванию релевантности */
    GPtrArray *albums;      /* SearchEntity* */
    GPtrArray *artists;     /* SearchEntity* */
    GPtrArray *genres;      /* char* */

    /* Сколько строк треков уже добавлено в модель и сколько всего нужно (модель
     * наполняется порциями по мере прокрутки — см. append_tracks). */
    guint shown_count;
    guint target_total;

    SearchEntity *top_entity;
    Track *top_track;
    int top_kind;           /* 0 — альбом, 1 — исполнитель, 2 — трек, -1 — нет */

    SearchFilter filter;
    gboolean syncing_filter;
    gboolean tracks_expanded;

    char *query;            /* текущий запрос (для состояния «ничего не найдено») */
    char *playing_uri;

    SearchViewCloseFn close_cb;
    gpointer close_data;
    SearchViewOpenGenreFn genre_cb;
    gpointer genre_data;
};

/* ===== оформление ===== */

static void ensure_search_css(void) {
    static gboolean loaded = FALSE;
    if (loaded) return;
    loaded = TRUE;

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".search-chip { border-radius: 999px; }"
        ".search-chip:checked {"
        "  background-color: @accent_bg_color;"
        "  color: @accent_fg_color;"
        "}"
        ".search-track-playing { color: @accent_color; }");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                               GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}

static void container_clear(GtkWidget *container) {
    GtkWidget *child = gtk_widget_get_first_child(container);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        if (ADW_IS_WRAP_BOX(container)) {
            adw_wrap_box_remove(ADW_WRAP_BOX(container), child);
        } else if (GTK_IS_BOX(container)) {
            gtk_box_remove(GTK_BOX(container), child);
        }
        child = next;
    }
}

/* ===== нормализация и разметка ===== */

/* Приводим строку к сравнимому виду: разложение, удаление комбинирующих знаков
 * (снимает диакритику: «Björk» → «bjork») и приведение регистра. NFKD сам по
 * себе диакритику не убирает — знаки остаются отдельными кодпойнтами, поэтому
 * их нужно отфильтровать. */
static char *normalize(const char *s) {
    if (!s || !*s) return g_strdup("");
    char *n = g_utf8_normalize(s, -1, G_NORMALIZE_ALL);
    if (!n) n = g_strdup(s);

    GString *stripped = g_string_new(NULL);
    for (const char *p = n; *p; ) {
        gunichar uc = g_utf8_get_char(p);
        if (!g_unichar_combining_class(uc)) {
            char buf[8];
            int len = g_unichar_to_utf8(uc, buf);
            g_string_append_len(stripped, buf, len);
        }
        p = g_utf8_next_char(p);
    }
    g_free(n);

    char *folded = g_utf8_casefold(stripped->str, -1);
    g_string_free(stripped, TRUE);
    return folded;
}

/* Разбивает запрос на нормализованные токены (по пробелам). */
static GPtrArray *tokenize(const char *query) {
    GPtrArray *tokens = g_ptr_array_new_with_free_func(g_free);
    if (!query) return tokens;

    char *norm = normalize(query);
    char **parts = g_strsplit(norm, " ", -1);
    for (guint i = 0; parts[i] != NULL; i++) {
        if (!*parts[i]) continue;
        g_ptr_array_add(tokens, g_strdup(parts[i]));
    }
    g_strfreev(parts);
    g_free(norm);
    return tokens;
}

/* Строит Pango-разметку: оборачивает совпадения токенов в <b>. Подсветка ищется
 * по casefold-копии текста (без снятия диакритики, чтобы байтовые смещения
 * совпадали с исходной строкой): запрос «bjork» найдёт «Björk» по индексу, но
 * подсветится только при точном (без учёта регистра) вхождении. Текст экранируем
 * целыми участками, а не посимвольно — меньше аллокаций. */
static char *build_markup(const char *text, GPtrArray *tokens) {
    if (!text || !*text) return g_strdup("");
    if (!tokens || tokens->len == 0) return g_markup_escape_text(text, -1);

    gsize len = strlen(text);
    char *fold = g_utf8_casefold(text, -1);
    char *mask = g_new0(char, len);

    for (guint i = 0; i < tokens->len; i++) {
        const char *tok = g_ptr_array_index(tokens, i);
        gsize tlen = strlen(tok);
        if (tlen == 0) continue;
        const char *p = fold;
        while ((p = strstr(p, tok)) != NULL) {
            gsize off = (gsize)(p - fold);
            if (off + tlen <= len) memset(mask + off, 1, tlen);
            p += tlen;
        }
    }
    g_free(fold);

    GString *out = g_string_new(NULL);
    gsize start = 0;
    while (start < len) {
        char state = mask[start];
        gsize end = start + 1;
        /* Границы совпадений приходятся на границы UTF-8, поэтому участок можно
         * экранировать целиком, не разрезая многобайтовый символ. */
        while (end < len && mask[end] == state) end++;

        char *chunk = g_strndup(text + start, end - start);
        char *esc = g_markup_escape_text(chunk, -1);
        if (state) {
            g_string_append(out, "<b>");
            g_string_append(out, esc);
            g_string_append(out, "</b>");
        } else {
            g_string_append(out, esc);
        }
        g_free(esc);
        g_free(chunk);
        start = end;
    }
    g_free(mask);
    return g_string_free(out, FALSE);
}

/* ===== матчинг ===== */

/* Оценка вхождения токена в поле: 0 — нет совпадения, больше — релевантнее.
 * Совпадение с начала поля и начала слова ценнее, близость к началу — тоже. */
static gint field_score(const char *hay, const char *token) {
    if (!hay || !*hay) return 0;
    const char *p = strstr(hay, token);
    if (!p) return 0;

    gint s = 10;
    if (p == hay) s += 8;
    else if (p[-1] == ' ' || p[-1] == '-' || p[-1] == '(' || p[-1] == '/' ||
             p[-1] == ',' || p[-1] == '.') s += 4;
    gsize d = (gsize)(p - hay);
    if (d < 8) s += 2;
    return s;
}

/* Счёт трека: каждый токен должен найтись хотя бы в одном поле (AND), а веса
 * полей задают приоритет — название важнее исполнителя, альбома и жанра.
 * Возвращает -1, если трек не подходит. */
static gint track_score(const SearchIndexEntry *e, GPtrArray *tokens) {
    gint total = 0;
    for (guint i = 0; i < tokens->len; i++) {
        const char *tok = g_ptr_array_index(tokens, i);
        gint best = field_score(e->title, tok) * 4;
        gint a = field_score(e->artist, tok) * 3;
        if (a > best) best = a;
        gint al = field_score(e->album, tok) * 2;
        if (al > best) best = al;
        gint aa = field_score(e->album_artist, tok) * 2;
        if (aa > best) best = aa;
        gint g = field_score(e->genre, tok) * 1;
        if (g > best) best = g;
        if (best == 0) return -1;
        total += best;
    }
    return total;
}

static gint cmp_scored(gconstpointer a, gconstpointer b) {
    const ScoredTrack *s1 = *(const ScoredTrack * const *)a;
    const ScoredTrack *s2 = *(const ScoredTrack * const *)b;
    if (s1->score != s2->score) return s2->score - s1->score;
    const char *t1 = (s1->track->title && *s1->track->title) ? s1->track->title : "";
    const char *t2 = (s2->track->title && *s2->track->title) ? s2->track->title : "";
    return g_utf8_collate(t1, t2);
}

static gint cmp_entity(gconstpointer a, gconstpointer b) {
    const SearchEntity *e1 = *(const SearchEntity * const *)a;
    const SearchEntity *e2 = *(const SearchEntity * const *)b;
    if (e1->score != e2->score) return e2->score - e1->score;
    return g_utf8_collate(e1->name ? e1->name : "", e2->name ? e2->name : "");
}

static gint cmp_string(gconstpointer a, gconstpointer b) {
    const char *s1 = *(const char * const *)a;
    const char *s2 = *(const char * const *)b;
    return g_utf8_collate(s1, s2);
}

/* ===== сущности ===== */

static void entity_free(gpointer data) {
    SearchEntity *e = data;
    g_free(e->name);
    g_free(e->subtitle);
    g_free(e->cover);
    g_free(e->name_markup);
    g_free(e);
}

static SearchEntity *entity_new(const char *name, const char *subtitle,
                                const char *cover, GPtrArray *tokens) {
    SearchEntity *e = g_new0(SearchEntity, 1);
    e->name = g_strdup(name ? name : "");
    e->subtitle = g_strdup(subtitle);
    e->cover = g_strdup(cover);
    e->name_markup = build_markup(e->name, tokens);
    e->score = 0;
    return e;
}

/* ===== построение результатов ===== */

static void index_entry_free(gpointer data) {
    SearchIndexEntry *e = data;
    g_free(e->title);
    g_free(e->artist);
    g_free(e->album);
    g_free(e->album_artist);
    g_free(e->genre);
    g_free(e);
}

static void rebuild_index(SearchView *sv) {
    if (sv->idx) g_ptr_array_unref(sv->idx);
    sv->idx = g_ptr_array_new_with_free_func(index_entry_free);
    if (!sv->tracks) return;

    for (guint i = 0; i < sv->tracks->len; i++) {
        Track *t = g_ptr_array_index(sv->tracks, i);
        SearchIndexEntry *e = g_new0(SearchIndexEntry, 1);
        e->track = t;
        e->title = normalize(t->title);
        e->artist = normalize(t->artist);
        e->album = normalize(t->album);
        e->album_artist = normalize(t->album_artist);
        e->genre = normalize(t->genre);
        g_ptr_array_add(sv->idx, e);
    }
}

/* Освобождает результаты предыдущего запроса. Полки шапки очищаем до того, как
 * отпустить сущности: карточки ссылаются на них через данные кнопок. */
static void clear_results(SearchView *sv) {
    if (sv->albums_row_box) container_clear(sv->albums_row_box);
    if (sv->artists_row_box) container_clear(sv->artists_row_box);
    if (sv->genres_box) container_clear(sv->genres_box);
    if (sv->hero_box) container_clear(sv->hero_box);
    if (sv->store) g_list_store_remove_all(sv->store);
    sv->shown_count = 0;
    sv->target_total = 0;

    if (sv->tokens) { g_ptr_array_unref(sv->tokens); sv->tokens = NULL; }
    if (sv->all_tracks) { g_ptr_array_unref(sv->all_tracks); sv->all_tracks = NULL; }
    if (sv->albums) { g_ptr_array_unref(sv->albums); sv->albums = NULL; }
    if (sv->artists) { g_ptr_array_unref(sv->artists); sv->artists = NULL; }
    if (sv->genres) { g_ptr_array_unref(sv->genres); sv->genres = NULL; }
    sv->top_entity = NULL;
    sv->top_track = NULL;
    sv->top_kind = -1;
}

/* Насколько имя сущности соответствует запросу: сумма вхождений токенов в
 * название (и, для альбома, в исполнителя альбома). Отражает совпадение именно
 * с сущностью, а не с треком, — используется для выбора «лучшего результата». */
static gint entity_name_score(GPtrArray *tokens, const char *name) {
    if (!name || !*name || !tokens) return 0;
    char *n = normalize(name);
    gint score = 0;
    for (guint i = 0; i < tokens->len; i++)
        score += field_score(n, g_ptr_array_index(tokens, i));
    g_free(n);
    return score;
}

/* Собирает полки альбомов и исполнителей по найденным трекам. */
static void build_entities(SearchView *sv) {
    /* Альбомы: ключ — (название, исполнитель альбома), как в разделе альбомов
     * (сырой ключ, без нормализации: иначе одна карточка открывала бы не весь
     * альбом — страница альбома сопоставляет треки по точному ключу).
     * Синглы (треки без альбома) в альбомы не попадают. */
    GHashTable *album_map = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < sv->all_tracks->len; i++) {
        Track *t = g_ptr_array_index(sv->all_tracks, i);
        if (!t || track_is_single(t)) continue;

        char *key = track_album_key(t->album, t->album_artist);

        SearchEntity *e = g_hash_table_lookup(album_map, key);
        if (!e) {
            e = entity_new(t->album, t->album_artist, t->cover_path, sv->tokens);
            e->score = entity_name_score(sv->tokens, t->album) +
                       entity_name_score(sv->tokens, t->album_artist);
            g_hash_table_insert(album_map, key, e);
            g_ptr_array_add(sv->albums, e);
        } else {
            g_free(key);
            if ((!e->cover || !*e->cover) && t->cover_path && *t->cover_path) {
                g_free(e->cover);
                e->cover = g_strdup(t->cover_path);
            }
        }
    }
    g_hash_table_destroy(album_map);

    /* Исполнители: и album_artist, и artist (как в разделе «Исполнители»), с
     * учётом разбиения тега на нескольких исполнителей. */
    GHashTable *artist_map = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < sv->all_tracks->len; i++) {
        Track *t = g_ptr_array_index(sv->all_tracks, i);
        if (!t) continue;
        g_hash_table_remove_all(seen);

        const char *tags[2] = { t->album_artist, t->artist };
        for (int k = 0; k < 2; k++) {
            char **names = track_split_artists(tags[k]);
            if (!names) continue;
            for (guint j = 0; names[j] != NULL; j++) {
                const char *name = names[j];
                if (!*name || g_hash_table_contains(seen, name)) continue;
                g_hash_table_add(seen, g_strdup(name));

                /* Ключ — сырое имя: так же группируют раздел «Исполнители» и
                 * страница исполнителя, поэтому карточка открывает верный набор. */
                char *key = g_strdup(name);
                SearchEntity *e = g_hash_table_lookup(artist_map, key);
                if (!e) {
                    e = entity_new(name, NULL, t->cover_path, sv->tokens);
                    e->score = entity_name_score(sv->tokens, name);
                    g_hash_table_insert(artist_map, key, e);
                    g_ptr_array_add(sv->artists, e);
                } else {
                    g_free(key);
                    if ((!e->cover || !*e->cover) && t->cover_path && *t->cover_path) {
                        g_free(e->cover);
                        e->cover = g_strdup(t->cover_path);
                    }
                }
            }
            g_strfreev(names);
        }
    }
    g_hash_table_destroy(seen);
    g_hash_table_destroy(artist_map);

    /* Жанры: плоский список имён (порядок — по алфавиту). */
    GHashTable *genre_map = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (guint i = 0; i < sv->all_tracks->len; i++) {
        Track *t = g_ptr_array_index(sv->all_tracks, i);
        if (!t) continue;
        char **names = track_split_genres(t->genre);
        if (!names) continue;
        for (guint j = 0; names[j] != NULL; j++) {
            if (!*names[j] || g_hash_table_contains(genre_map, names[j])) continue;
            g_hash_table_add(genre_map, g_strdup(names[j]));
            g_ptr_array_add(sv->genres, g_strdup(names[j]));
        }
        g_strfreev(names);
    }
    g_hash_table_destroy(genre_map);

    g_ptr_array_sort(sv->albums, cmp_entity);
    g_ptr_array_sort(sv->artists, cmp_entity);
    g_ptr_array_sort(sv->genres, cmp_string);
}

/* ===== карточки и полки ===== */

static void on_album_card_clicked(GtkButton *btn, gpointer user_data) {
    SearchView *sv = user_data;
    SearchEntity *e = g_object_get_data(G_OBJECT(btn), "entity");
    if (e) search_view_open_album(sv, e->name, e->subtitle);
}

static void on_artist_card_clicked(GtkButton *btn, gpointer user_data) {
    SearchView *sv = user_data;
    SearchEntity *e = g_object_get_data(G_OBJECT(btn), "entity");
    if (e) search_view_open_artist(sv, e->name);
}

static void on_genre_chip_clicked(GtkButton *btn, gpointer user_data) {
    SearchView *sv = user_data;
    const char *genre = g_object_get_data(G_OBJECT(btn), "genre");
    if (genre && sv->genre_cb) sv->genre_cb(genre, sv->genre_data);
}

static GtkWidget *make_entity_card(SearchView *sv, SearchEntity *e, gboolean is_artist) {
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "flat");
    gtk_widget_set_valign(btn, GTK_ALIGN_START);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(box, SEARCH_CARD_COVER + 12, -1);

    GtkWidget *cover = is_artist
        ? ui_create_round_cover_widget(e->cover, SEARCH_CARD_COVER)
        : ui_create_cover_widget(e->cover, SEARCH_CARD_COVER);
    gtk_widget_set_halign(cover, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), cover);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), e->name_markup ? e->name_markup : "");
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_max_width_chars(GTK_LABEL(title), (SEARCH_CARD_COVER + 12) / 8);
    gtk_widget_add_css_class(title, "heading");
    gtk_box_append(GTK_BOX(box), title);

    if (!is_artist && e->subtitle && *e->subtitle) {
        GtkWidget *sub = gtk_label_new(e->subtitle);
        gtk_label_set_ellipsize(GTK_LABEL(sub), PANGO_ELLIPSIZE_END);
        gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
        gtk_label_set_max_width_chars(GTK_LABEL(sub), (SEARCH_CARD_COVER + 12) / 8);
        gtk_widget_add_css_class(sub, "caption");
        gtk_widget_add_css_class(sub, "dim-label");
        gtk_box_append(GTK_BOX(box), sub);
    }

    gtk_button_set_child(GTK_BUTTON(btn), box);
    g_object_set_data(G_OBJECT(btn), "entity", e);
    g_signal_connect(btn, "clicked",
                     is_artist ? G_CALLBACK(on_artist_card_clicked)
                               : G_CALLBACK(on_album_card_clicked),
                     sv);
    return btn;
}

static void on_showall_albums_clicked(GtkButton *btn, gpointer user_data);
static void on_showall_artists_clicked(GtkButton *btn, gpointer user_data);

/* Секция-полка: заголовок со счётчиком и кнопкой «Показать все» + ряд карточек. */
static GtkWidget *make_section_box(GtkWidget **out_row_box, GtkWidget **out_showall) {
    GtkWidget *section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_widget_add_css_class(title, "title-4");
    gtk_widget_set_hexpand(title, TRUE);
    g_object_set_data(G_OBJECT(section), "title-label", title);

    GtkWidget *showall = gtk_button_new();
    gtk_widget_add_css_class(showall, "flat");
    gtk_widget_set_valign(showall, GTK_ALIGN_CENTER);
    GtkWidget *inner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *lbl = gtk_label_new(_("Показать все"));
    gtk_widget_add_css_class(lbl, "dim-label");
    GtkWidget *arrow = gtk_image_new_from_icon_name("go-next-symbolic");
    gtk_widget_add_css_class(arrow, "dim-label");
    gtk_box_append(GTK_BOX(inner), lbl);
    gtk_box_append(GTK_BOX(inner), arrow);
    gtk_button_set_child(GTK_BUTTON(showall), inner);

    gtk_box_append(GTK_BOX(header), title);
    gtk_box_append(GTK_BOX(header), showall);
    gtk_box_append(GTK_BOX(section), header);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), row);
    gtk_box_append(GTK_BOX(section), scroll);

    *out_row_box = row;
    *out_showall = showall;
    return section;
}

/* Пересобирает ряд карточек полки из массива сущностей (не больше CAP). */
static void fill_section(SearchView *sv, GtkWidget *section, GtkWidget *row_box,
                         GtkWidget *showall, GPtrArray *entities, gboolean is_artist) {
    gtk_widget_set_visible(section, entities->len > 0);
    gtk_widget_set_visible(showall, entities->len > SEARCH_SECTION_CAP);
    if (entities->len == 0) return;

    GtkWidget *title = g_object_get_data(G_OBJECT(section), "title-label");
    char *text = g_strdup_printf("%s (%u)", is_artist ? _("Исполнители") : _("Альбомы"),
                                 entities->len);
    gtk_label_set_text(GTK_LABEL(title), text);
    g_free(text);

    guint n = MIN(entities->len, (guint)SEARCH_SECTION_CAP);
    for (guint i = 0; i < n; i++) {
        gtk_box_append(GTK_BOX(row_box),
                       make_entity_card(sv, g_ptr_array_index(entities, i), is_artist));
    }
}

/* ===== лучший результат ===== */

static void on_hero_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    SearchView *sv = user_data;
    if (sv->top_kind == 0 && sv->top_entity)
        search_view_open_album(sv, sv->top_entity->name, sv->top_entity->subtitle);
    else if (sv->top_kind == 1 && sv->top_entity)
        search_view_open_artist(sv, sv->top_entity->name);
    else if (sv->top_kind == 2 && sv->top_track)
        player_set_queue_and_play(sv->player, sv->all_tracks, 0);
}

/* Играет найденные треки, начиная с указанного. */
static void play_track(SearchView *sv, Track *track) {
    if (!sv->all_tracks || sv->all_tracks->len == 0) return;
    int idx = 0;
    for (guint i = 0; i < sv->all_tracks->len; i++) {
        if (g_ptr_array_index(sv->all_tracks, i) == track) { idx = (int)i; break; }
    }
    player_set_queue_and_play(sv->player, sv->all_tracks, idx);
}

static void on_hero_play_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    SearchView *sv = user_data;
    if (sv->top_track) play_track(sv, sv->top_track);
    else if (sv->all_tracks && sv->all_tracks->len > 0)
        player_set_queue_and_play(sv->player, sv->all_tracks, 0);
}

/* Собирает шапку: карточку «лучший результат», полки и чипы жанров. */
static void build_header(SearchView *sv) {
    if (sv->albums_row_box) container_clear(sv->albums_row_box);
    if (sv->artists_row_box) container_clear(sv->artists_row_box);
    if (sv->genres_box) container_clear(sv->genres_box);
    if (sv->hero_box) container_clear(sv->hero_box);

    gboolean all = (sv->filter == FILTER_ALL);

    /* Полки альбомов и исполнителей. */
    if (all || sv->filter == FILTER_ALBUMS)
        fill_section(sv, sv->albums_section, sv->albums_row_box, sv->albums_showall,
                     sv->albums, FALSE);
    else
        gtk_widget_set_visible(sv->albums_section, FALSE);

    if (all || sv->filter == FILTER_ARTISTS)
        fill_section(sv, sv->artists_section, sv->artists_row_box, sv->artists_showall,
                     sv->artists, TRUE);
    else
        gtk_widget_set_visible(sv->artists_section, FALSE);

    /* Жанры: чипы. */
    gboolean show_genres = (all || sv->filter == FILTER_GENRES) && sv->genres->len > 0;
    gtk_widget_set_visible(sv->genres_section, show_genres);
    if (show_genres) {
        for (guint i = 0; i < sv->genres->len; i++) {
            const char *genre_name = g_ptr_array_index(sv->genres, i);
            GtkWidget *chip = gtk_button_new_with_label(genre_name);
            gtk_widget_add_css_class(chip, "flat");
            gtk_widget_add_css_class(chip, "search-chip");
            g_object_set_data_full(G_OBJECT(chip), "genre", g_strdup(genre_name), g_free);
            g_signal_connect(chip, "clicked", G_CALLBACK(on_genre_chip_clicked), sv);
            adw_wrap_box_append(ADW_WRAP_BOX(sv->genres_box), chip);
        }
    }

    /* Лучший результат — только в режиме «Всё». */
    if (all && sv->top_kind >= 0) {
        const char *type = sv->top_kind == 0 ? _("АЛЬБОМ")
                         : sv->top_kind == 1 ? _("ИСПОЛНИТЕЛЬ")
                                             : _("ТРЕК");
        const char *name = sv->top_kind == 2 ? (sv->top_track->title ? sv->top_track->title : "")
                                             : (sv->top_entity->name);
        const char *sub = sv->top_kind == 2
            ? (sv->top_track->artist ? sv->top_track->artist : "")
            : (sv->top_kind == 0 ? sv->top_entity->subtitle : NULL);
        const char *cover = sv->top_kind == 2 ? sv->top_track->cover_path
                                              : sv->top_entity->cover;

        GtkWidget *cover_btn = gtk_button_new();
        gtk_widget_add_css_class(cover_btn, "flat");
        gtk_button_set_child(GTK_BUTTON(cover_btn),
                             ui_create_cover_widget(cover, SEARCH_HERO_COVER));
        g_signal_connect(cover_btn, "clicked", G_CALLBACK(on_hero_clicked), sv);

        GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        gtk_widget_set_valign(text, GTK_ALIGN_CENTER);
        gtk_widget_set_hexpand(text, TRUE);

        GtkWidget *type_lbl = gtk_label_new(type);
        gtk_label_set_xalign(GTK_LABEL(type_lbl), 0.0f);
        gtk_widget_add_css_class(type_lbl, "caption-heading");
        gtk_widget_add_css_class(type_lbl, "dim-label");
        gtk_box_append(GTK_BOX(text), type_lbl);

        GtkWidget *title_lbl = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(title_lbl), build_markup(name, sv->tokens));
        gtk_label_set_xalign(GTK_LABEL(title_lbl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(title_lbl), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(title_lbl, "title-1");
        gtk_box_append(GTK_BOX(text), title_lbl);

        if (sub && *sub) {
            GtkWidget *sub_lbl = gtk_label_new(NULL);
            gtk_label_set_markup(GTK_LABEL(sub_lbl), build_markup(sub, sv->tokens));
            gtk_label_set_xalign(GTK_LABEL(sub_lbl), 0.0f);
            gtk_label_set_ellipsize(GTK_LABEL(sub_lbl), PANGO_ELLIPSIZE_END);
            gtk_widget_add_css_class(sub_lbl, "dim-label");
            gtk_box_append(GTK_BOX(text), sub_lbl);
        }

        GtkWidget *play = gtk_button_new_with_label(_("Воспроизвести"));
        gtk_button_set_icon_name(GTK_BUTTON(play), "media-playback-start-symbolic");
        gtk_widget_add_css_class(play, "suggested-action");
        gtk_widget_set_halign(play, GTK_ALIGN_START);
        gtk_widget_set_margin_top(play, 8);
        g_signal_connect(play, "clicked", G_CALLBACK(on_hero_play_clicked), sv);
        gtk_box_append(GTK_BOX(text), play);

        gtk_box_append(GTK_BOX(sv->hero_box), cover_btn);
        gtk_box_append(GTK_BOX(sv->hero_box), text);
        gtk_widget_set_visible(sv->hero_box, TRUE);
    } else {
        gtk_widget_set_visible(sv->hero_box, FALSE);
    }

    /* Заголовок секции треков со счётчиком и «Показать все». */
    gboolean show_tracks = (all || sv->filter == FILTER_TRACKS) &&
                           sv->all_tracks->len > 0;
    gtk_widget_set_visible(sv->tracks_header, show_tracks);
    if (show_tracks) {
        char *cnt = g_strdup_printf("(%u)", sv->all_tracks->len);
        gtk_label_set_text(GTK_LABEL(sv->tracks_count_lbl), cnt);
        g_free(cnt);

        gboolean capped = (sv->filter == FILTER_ALL) &&
                          (sv->all_tracks->len > SEARCH_TRACK_CAP);
        gtk_widget_set_visible(sv->tracks_showall, capped);
        if (capped) {
            gtk_button_set_label(GTK_BUTTON(sv->tracks_showall),
                                 sv->tracks_expanded ? _("Свернуть") : _("Показать все"));
        }
    }
}

/* ===== строки треков ===== */

static void row_set_playing(GtkWidget *box, gboolean playing) {
    GtkWidget *title = g_object_get_data(G_OBJECT(box), "title");
    if (!title) return;
    if (playing) gtk_widget_add_css_class(title, "search-track-playing");
    else gtk_widget_remove_css_class(title, "search-track-playing");
}

static void on_item_playing_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)pspec;
    row_set_playing(user_data, DENCHIKU_SEARCH_TRACK_ITEM(obj)->playing);
}

static void row_playing_unbind(GtkWidget *box) {
    GObject *item = g_object_get_data(G_OBJECT(box), "playing-item");
    gulong id = (gulong)GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(box), "playing-handler"));
    if (item && id) g_signal_handler_disconnect(item, id);
    g_object_set_data(G_OBJECT(box), "playing-item", NULL);
    g_object_set_data(G_OBJECT(box), "playing-handler", NULL);
}

static void row_playing_bind(GtkWidget *box, SearchTrackItem *item) {
    row_playing_unbind(box);
    gulong id = g_signal_connect(G_OBJECT(item), "notify::playing",
                                 G_CALLBACK(on_item_playing_changed), box);
    g_object_set_data(G_OBJECT(box), "playing-item", item);
    g_object_set_data(G_OBJECT(box), "playing-handler", GUINT_TO_POINTER((guint)id));
    row_set_playing(box, item->playing);
}

static void set_row_cover(GtkWidget *box, const char *cover_path) {
    GtkWidget *slot = g_object_get_data(G_OBJECT(box), "cover-slot");
    if (!slot) return;
    GtkWidget *old = gtk_widget_get_first_child(slot);
    if (old) { ui_detach_cover(old); gtk_box_remove(GTK_BOX(slot), old); }
    gtk_box_append(GTK_BOX(slot),
                   ui_create_fixed_size_bin(
                       ui_create_cover_widget(cover_path, UI_ROW_COVER_SIZE),
                       UI_ROW_COVER_SIZE));
}

static void build_track_row(GtkWidget *box, SearchView *sv) {
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_top(content, 6);
    gtk_widget_set_margin_bottom(content, 6);
    gtk_widget_set_margin_start(content, 12);
    gtk_widget_set_margin_end(content, 12);

    GtkWidget *cover = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_valign(cover, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(content), cover);

    GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_valign(text, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(text, TRUE);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(text), title);

    GtkWidget *artist = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(artist), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(artist), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(artist, "caption");
    gtk_widget_add_css_class(artist, "dim-label");
    gtk_box_append(GTK_BOX(text), artist);
    gtk_box_append(GTK_BOX(content), text);

    GtkWidget *dur = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(dur), 1.0f);
    gtk_widget_set_valign(dur, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(dur, "dim-label");
    gtk_box_append(GTK_BOX(content), dur);

    GtkWidget *suffix = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_valign(suffix, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(content), suffix);

    gtk_box_append(GTK_BOX(box), content);

    g_object_set_data(G_OBJECT(box), "content", content);
    g_object_set_data(G_OBJECT(box), "cover-slot", cover);
    g_object_set_data(G_OBJECT(box), "title", title);
    g_object_set_data(G_OBJECT(box), "artist", artist);
    g_object_set_data(G_OBJECT(box), "duration", dur);

    track_menu_attach_row(content, suffix, TRACK_CONTEXT_TRACKS, sv ? sv->player : NULL);
}

static void populate_track_row(GtkWidget *box, SearchView *sv, SearchTrackItem *item) {
    Track *t = item->track;
    if (!t) return;

    GtkWidget *content = g_object_get_data(G_OBJECT(box), "content");
    set_row_cover(box, t->cover_path);

    /* Разметку строим здесь — только для видимых строк, а не для всех найденных. */
    char *title = build_markup(t->title ? t->title : "", sv->tokens);
    gtk_label_set_markup(GTK_LABEL(g_object_get_data(G_OBJECT(box), "title")), title);
    g_free(title);

    char *sub = NULL;
    if (t->artist && *t->artist && t->album && *t->album)
        sub = g_strdup_printf("%s • %s", t->artist, track_display_album(t->album));
    else if (t->artist && *t->artist)
        sub = g_strdup(t->artist);
    else if (t->album && *t->album)
        sub = g_strdup(track_display_album(t->album));
    char *sub_markup = build_markup(sub ? sub : "", sv->tokens);
    gtk_label_set_markup(GTK_LABEL(g_object_get_data(G_OBJECT(box), "artist")), sub_markup);
    g_free(sub_markup);
    g_free(sub);

    char *dur = ui_format_duration(t->duration);
    gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(box), "duration")), dur);
    g_free(dur);
    track_menu_row_set_track(content, t);
    row_playing_bind(box, item);
}

/* ===== фабрика списка ===== */

static void attach_header_widget(GtkWidget *box, SearchView *sv) {
    GtkWidget *parent = gtk_widget_get_parent(sv->header_widget);
    if (parent == box) return;
    if (parent) gtk_box_remove(GTK_BOX(parent), sv->header_widget);
    gtk_box_append(GTK_BOX(box), sv->header_widget);
}

static void on_list_setup(GtkListItemFactory *factory, GtkListItem *li, gpointer user_data) {
    (void)factory; (void)user_data;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_list_item_set_child(li, box);
    g_object_set_data(G_OBJECT(box), "kind", GINT_TO_POINTER(0));
}

static void on_list_bind(GtkListItemFactory *factory, GtkListItem *li, gpointer user_data) {
    (void)factory;
    SearchView *sv = user_data;
    GObject *item = gtk_list_item_get_item(li);
    GtkWidget *box = gtk_list_item_get_child(li);

    gboolean is_header = G_TYPE_CHECK_INSTANCE_TYPE(item, SEARCH_HEADER_ITEM_TYPE);
    int kind = is_header ? 1 : 2;

    gtk_list_item_set_activatable(li, !is_header);

    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(box), "kind")) != kind) {
        container_clear(box);
        if (is_header) attach_header_widget(box, sv);
        else build_track_row(box, sv);
        g_object_set_data(G_OBJECT(box), "kind", GINT_TO_POINTER(kind));
    }

    if (!is_header) populate_track_row(box, sv, DENCHIKU_SEARCH_TRACK_ITEM(item));
}

static void on_list_unbind(GtkListItemFactory *factory, GtkListItem *li, gpointer user_data) {
    (void)factory; (void)user_data;
    GtkWidget *box = gtk_list_item_get_child(li);
    if (!box) return;
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(box), "kind")) == 2) {
        row_playing_unbind(box);
        GtkWidget *content = g_object_get_data(G_OBJECT(box), "content");
        if (content) track_menu_row_set_track(content, NULL);
        set_row_cover(box, NULL);
    }
}

static void on_list_activate(GtkListView *view, guint position, gpointer user_data) {
    (void)view;
    SearchView *sv = user_data;
    if (position == 0) return; /* шапка */
    GObject *obj = g_list_model_get_item(G_LIST_MODEL(sv->store), position);
    if (!obj) return;
    if (DENCHIKU_IS_SEARCH_TRACK_ITEM(obj)) {
        SearchTrackItem *it = DENCHIKU_SEARCH_TRACK_ITEM(obj);
        play_track(sv, it->track);
    }
    g_object_unref(obj);
}

/* ===== полноразмерная сетка «Показать все» ===== */

static void on_grid_setup(GtkListItemFactory *factory, GtkListItem *li, gpointer user_data) {
    (void)factory; (void)user_data;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);

    GtkWidget *cover_slot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_halign(cover_slot, GTK_ALIGN_CENTER);

    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(title, "heading");

    GtkWidget *subtitle = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(subtitle), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(subtitle, "caption");
    gtk_widget_add_css_class(subtitle, "dim-label");

    gtk_box_append(GTK_BOX(box), cover_slot);
    gtk_box_append(GTK_BOX(box), title);
    gtk_box_append(GTK_BOX(box), subtitle);
    gtk_list_item_set_child(li, box);
}

static void on_grid_bind(GtkListItemFactory *factory, GtkListItem *li, gpointer user_data) {
    (void)factory; (void)user_data;
    SearchGridItem *item = DENCHIKU_SEARCH_GRID_ITEM(gtk_list_item_get_item(li));
    GtkWidget *box = gtk_list_item_get_child(li);

    gtk_widget_set_size_request(box, SEARCH_GRID_COVER + 12, -1);

    GtkWidget *cover_slot = gtk_widget_get_first_child(box);
    GtkWidget *title = gtk_widget_get_next_sibling(cover_slot);
    GtkWidget *subtitle = gtk_widget_get_next_sibling(title);
    int max_chars = (SEARCH_GRID_COVER + 12) / 8;
    gtk_label_set_max_width_chars(GTK_LABEL(title), max_chars);
    gtk_label_set_max_width_chars(GTK_LABEL(subtitle), max_chars);

    GtkWidget *old = gtk_widget_get_first_child(cover_slot);
    if (old) { ui_detach_cover(old); gtk_box_remove(GTK_BOX(cover_slot), old); }
    GtkWidget *cover = item->is_artist
        ? ui_create_round_cover_widget(item->cover, SEARCH_GRID_COVER)
        : ui_create_cover_widget(item->cover, SEARCH_GRID_COVER);
    gtk_box_append(GTK_BOX(cover_slot),
                   ui_create_fixed_size_bin(cover, SEARCH_GRID_COVER));

    gtk_label_set_text(GTK_LABEL(title), item->title ? item->title : "");
    gtk_label_set_text(GTK_LABEL(subtitle), item->subtitle ? item->subtitle : "");
    gtk_widget_set_visible(subtitle, item->subtitle && *item->subtitle);
}

static void on_grid_activate(GtkGridView *grid, guint position, gpointer user_data) {
    SearchView *sv = user_data;
    GObject *obj = g_list_model_get_item(G_LIST_MODEL(gtk_grid_view_get_model(grid)), position);
    if (!obj) return;
    SearchGridItem *item = DENCHIKU_SEARCH_GRID_ITEM(obj);
    if (item->is_artist) search_view_open_artist(sv, item->title);
    else search_view_open_album(sv, item->title, item->album_artist);
    g_object_unref(obj);
}

/* Кладёт в стек поиска полноразмерную сетку из текущей выборки сущностей. */
static void push_entity_grid(SearchView *sv, gboolean artists) {
    GPtrArray *entities = artists ? sv->artists : sv->albums;
    if (!entities || entities->len == 0) return;

    GListStore *store = g_list_store_new(SEARCH_GRID_ITEM_TYPE);
    for (guint i = 0; i < entities->len; i++) {
        SearchEntity *e = g_ptr_array_index(entities, i);
        SearchGridItem *it = g_object_new(SEARCH_GRID_ITEM_TYPE, NULL);
        it->title = g_strdup(e->name);
        it->subtitle = g_strdup(e->subtitle);
        it->cover = g_strdup(e->cover);
        it->album_artist = g_strdup(e->subtitle);
        it->is_artist = artists;
        g_list_store_append(store, it);
        g_object_unref(it);
    }

    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(on_grid_setup), NULL);
    g_signal_connect(factory, "bind", G_CALLBACK(on_grid_bind), NULL);

    GtkNoSelection *sel = gtk_no_selection_new(G_LIST_MODEL(store));
    GtkWidget *grid = gtk_grid_view_new(GTK_SELECTION_MODEL(sel), factory);
    gtk_grid_view_set_single_click_activate(GTK_GRID_VIEW(grid), TRUE);
    gtk_grid_view_set_min_columns(GTK_GRID_VIEW(grid), 2);
    gtk_grid_view_set_max_columns(GTK_GRID_VIEW(grid), 8);
    g_signal_connect(grid, "activate", G_CALLBACK(on_grid_activate), sv);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    GtkWidget *hb = ui_create_content_header(sv->split_view);
    adw_toolbar_view_add_top_bar(tv, hb);
    adw_toolbar_view_set_content(tv, scroll);

    const char *title = artists ? _("Все исполнители") : _("Все альбомы");
    AdwNavigationPage *page = adw_navigation_page_new(GTK_WIDGET(tv), title);
    adw_navigation_view_push(sv->nav, page);
}

static void on_showall_albums_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    push_entity_grid(user_data, FALSE);
}

static void on_showall_artists_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    push_entity_grid(user_data, TRUE);
}

/* ===== сборка результатов ===== */

static void update_filter_chips(SearchView *sv) {
    sv->syncing_filter = TRUE;
    for (int i = 0; i < FILTER_COUNT; i++) {
        if (sv->chips[i]) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sv->chips[i]),
                                                        (int)sv->filter == i);
    }
    sv->syncing_filter = FALSE;
}

static void on_filter_toggled(GtkToggleButton *btn, gpointer user_data) {
    SearchView *sv = user_data;
    if (sv->syncing_filter) return;
    if (!gtk_toggle_button_get_active(btn)) {
        /* Клик по уже активному чипу не должен снимать выбор: фильтр остаётся
         * активным, поэтому возвращаем кнопку в нажатое состояние. */
        sv->syncing_filter = TRUE;
        gtk_toggle_button_set_active(btn, TRUE);
        sv->syncing_filter = FALSE;
        return;
    }
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "filter-idx"));
    if (idx == (int)sv->filter) return;
    sv->filter = (SearchFilter)idx;
    sv->tracks_expanded = FALSE;
    update_filter_chips(sv);
    search_view_refresh(sv);
}

static void on_tracks_showall_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    SearchView *sv = user_data;
    sv->tracks_expanded = !sv->tracks_expanded;
    search_view_refresh(sv);
}

static void on_search_changed(GtkSearchEntry *entry, gpointer user_data) {
    (void)entry;
    SearchView *sv = user_data;
    sv->tracks_expanded = FALSE;
    search_view_refresh(sv);
}

static void on_entry_activate(GtkSearchEntry *entry, gpointer user_data) {
    (void)entry;
    SearchView *sv = user_data;
    if (sv->all_tracks && sv->all_tracks->len > 0)
        player_set_queue_and_play(sv->player, sv->all_tracks, 0);
}

/* Добавляет в модель порцию строк треков [from, from+count). Разметку здесь не
 * строим — её считает привязка видимой строки (см. populate_track_row). */
static void append_tracks(SearchView *sv, guint from, guint count) {
    if (!sv->all_tracks || count == 0) return;
    guint end = MIN(from + count, sv->all_tracks->len);
    if (from >= end) return;

    GPtrArray *items = g_ptr_array_new_with_free_func(g_object_unref);
    for (guint i = from; i < end; i++) {
        Track *t = g_ptr_array_index(sv->all_tracks, i);
        SearchTrackItem *it = search_track_item_new(t);
        it->playing = sv->playing_uri && t->uri &&
                      g_strcmp0(t->uri, sv->playing_uri) == 0;
        g_ptr_array_add(items, it);
    }

    g_list_store_splice(sv->store, g_list_model_get_n_items(G_LIST_MODEL(sv->store)),
                        0, items->pdata, items->len);
    sv->shown_count = end;
    g_ptr_array_unref(items);
}

/* Заполняет модель: шапка и первая порция треков. Остальные строки догружаются
 * по мере прокрутки (см. on_scroll_value_changed), поэтому модель не строится
 * целиком на широкий запрос. */
static void rebuild_store(SearchView *sv) {
    g_list_store_remove_all(sv->store);
    sv->shown_count = 0;

    guint all_len = sv->all_tracks ? sv->all_tracks->len : 0;
    if (sv->filter == FILTER_TRACKS) {
        sv->target_total = all_len;
    } else if (sv->filter == FILTER_ALL) {
        sv->target_total = sv->tracks_expanded ? all_len
                                               : MIN(all_len, (guint)SEARCH_TRACK_CAP);
    } else {
        sv->target_total = 0;
    }

    GPtrArray *items = g_ptr_array_new_with_free_func(g_object_unref);
    g_ptr_array_add(items, g_object_new(SEARCH_HEADER_ITEM_TYPE, NULL));
    g_list_store_splice(sv->store, 0, 0, items->pdata, items->len);
    g_ptr_array_unref(items);

    append_tracks(sv, 0, MIN(sv->target_total, (guint)SEARCH_TRACK_PAGE));
}

/* Догружает следующую порцию, когда пользователь докрутил список почти до конца. */
static void on_scroll_value_changed(GtkAdjustment *adj, gpointer user_data) {
    SearchView *sv = user_data;
    if (sv->shown_count >= sv->target_total) return;

    double value = gtk_adjustment_get_value(adj);
    double page = gtk_adjustment_get_page_size(adj);
    double upper = gtk_adjustment_get_upper(adj);
    if (value + page >= upper - 240.0) {
        append_tracks(sv, sv->shown_count,
                      MIN((guint)SEARCH_TRACK_PAGE, sv->target_total - sv->shown_count));
    }
}

void search_view_refresh(SearchView *sv) {
    if (!sv) return;

    /* Возвращаемся к корню: состав результатов мог измениться, а подстраницы
     * (альбом, исполнитель, сетки) держат ссылки на прежние данные. */
    adw_navigation_view_pop_to_page(sv->nav, sv->root);
    clear_results(sv);

    const char *text = gtk_editable_get_text(GTK_EDITABLE(sv->entry));
    g_free(sv->query);
    sv->query = g_strdup(text ? text : "");

    if (!text || !*text) {
        gtk_stack_set_visible_child_name(sv->state_stack, "idle");
        return;
    }

    sv->tokens = tokenize(text);
    if (sv->tokens->len == 0) {
        gtk_stack_set_visible_child_name(sv->state_stack, "idle");
        return;
    }

    /* Отбор и сортировка треков по релевантности. */
    GPtrArray *scored = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < sv->idx->len; i++) {
        SearchIndexEntry *e = g_ptr_array_index(sv->idx, i);
        gint score = track_score(e, sv->tokens);
        if (score < 0) continue;
        ScoredTrack *s = g_new0(ScoredTrack, 1);
        s->track = e->track;
        s->score = score;
        g_ptr_array_add(scored, s);
    }
    g_ptr_array_sort(scored, cmp_scored);

    sv->all_tracks = g_ptr_array_new();
    sv->albums = g_ptr_array_new_with_free_func(entity_free);
    sv->artists = g_ptr_array_new_with_free_func(entity_free);
    sv->genres = g_ptr_array_new_with_free_func(g_free);

    for (guint i = 0; i < scored->len; i++)
        g_ptr_array_add(sv->all_tracks, ((ScoredTrack *)g_ptr_array_index(scored, i))->track);
    g_ptr_array_unref(scored);

    if (sv->all_tracks->len == 0) {
        gtk_stack_set_visible_child_name(sv->state_stack, "empty");
        return;
    }

    build_entities(sv);

    /* Лучший результат: сущность с наибольшим счётом, иначе первый трек. */
    sv->top_kind = -1;
    if (sv->artists->len > 0 &&
        (sv->albums->len == 0 ||
         ((SearchEntity *)g_ptr_array_index(sv->artists, 0))->score >=
         ((SearchEntity *)g_ptr_array_index(sv->albums, 0))->score)) {
        sv->top_entity = g_ptr_array_index(sv->artists, 0);
        sv->top_track = sv->all_tracks->len > 0 ? g_ptr_array_index(sv->all_tracks, 0) : NULL;
        sv->top_kind = 1;
    } else if (sv->albums->len > 0) {
        sv->top_entity = g_ptr_array_index(sv->albums, 0);
        sv->top_track = sv->all_tracks->len > 0 ? g_ptr_array_index(sv->all_tracks, 0) : NULL;
        sv->top_kind = 0;
    } else {
        sv->top_track = g_ptr_array_index(sv->all_tracks, 0);
        sv->top_kind = 2;
    }

    build_header(sv);
    rebuild_store(sv);
    gtk_stack_set_visible_child_name(sv->state_stack, "results");
}

/* ===== публичный API ===== */

void search_view_set_tracks(SearchView *sv, GPtrArray *tracks) {
    if (!sv) return;
    /* Сначала удерживаем новую медиатеку, затем отпускаем старую: при переразбиении
     * тегов массивы могут совпадать. */
    GPtrArray *old = sv->tracks;
    sv->tracks = tracks ? g_ptr_array_ref(tracks) : NULL;
    rebuild_index(sv);
    if (sv->query && *sv->query) search_view_refresh(sv);
    if (old) g_ptr_array_unref(old);
}

void search_view_activate(SearchView *sv, const char *initial_query) {
    if (!sv) return;
    /* Синхронизируем подсветку с текущим треком: если он играл до открытия
     * поиска, обновление от плеера уже прошло, а результаты строятся заново. */
    Track *cur = player_get_current_track(sv->player);
    g_free(sv->playing_uri);
    sv->playing_uri = cur ? g_strdup(cur->uri) : NULL;

    adw_navigation_view_pop_to_page(sv->nav, sv->root);
    if (initial_query) {
        gtk_editable_set_text(GTK_EDITABLE(sv->entry), initial_query);
        search_view_refresh(sv);
    }
    gtk_widget_grab_focus(GTK_WIDGET(sv->entry));
}

void search_view_refresh_playing(SearchView *sv, const char *playing_uri) {
    if (!sv) return;
    g_free(sv->playing_uri);
    sv->playing_uri = g_strdup(playing_uri);

    guint n = g_list_model_get_n_items(G_LIST_MODEL(sv->store));
    for (guint i = 1; i < n; i++) {
        GObject *obj = g_list_model_get_item(G_LIST_MODEL(sv->store), i);
        if (!obj) continue;
        if (DENCHIKU_IS_SEARCH_TRACK_ITEM(obj)) {
            SearchTrackItem *it = DENCHIKU_SEARCH_TRACK_ITEM(obj);
            gboolean want = playing_uri && it->track && it->track->uri &&
                            g_strcmp0(it->track->uri, playing_uri) == 0;
            if (it->playing != want) g_object_set(obj, "playing", want, NULL);
        }
        g_object_unref(obj);
    }

    AdwNavigationPage *top = adw_navigation_view_get_visible_page(sv->nav);
    if (top && top != sv->root)
        ui_highlight_playing_on_page(GTK_WIDGET(top), playing_uri);
}

/* Обёртка под ArtistOpenAlbumFn: альбом со страницы исполнителя открывается в
 * этом же стеке, страница исполнителя остаётся в истории. */
static void on_open_album_for_artist(const char *album, const char *album_artist,
                                     gpointer user_data) {
    SearchView *sv = user_data;
    if (!sv->tracks) return;
    GtkListBox *sublist = NULL;
    AdwNavigationPage *page = album_detail_page_create(sv->player, sv->tracks,
                                                       album, album_artist, &sublist);
    if (page) adw_navigation_view_push(sv->nav, page);
}

void search_view_open_album(SearchView *sv, const char *album, const char *album_artist) {
    if (!sv || !sv->tracks || !album || !*album) return;
    GtkListBox *sublist = NULL;
    AdwNavigationPage *page = album_detail_page_create(sv->player, sv->tracks,
                                                       album, album_artist, &sublist);
    if (page) adw_navigation_view_push(sv->nav, page);
}

void search_view_open_artist(SearchView *sv, const char *artist) {
    if (!sv || !sv->tracks || !artist || !*artist) return;
    artist_detail_page_open(sv->nav, sv->player, sv->tracks, artist,
                            on_open_album_for_artist, sv);
}

void search_view_set_close_cb(SearchView *sv, SearchViewCloseFn cb, gpointer user_data) {
    if (!sv) return;
    sv->close_cb = cb;
    sv->close_data = user_data;
}

void search_view_set_open_genre_cb(SearchView *sv, SearchViewOpenGenreFn cb,
                                   gpointer user_data) {
    if (!sv) return;
    sv->genre_cb = cb;
    sv->genre_data = user_data;
}

/* ===== построение виджета ===== */

static void on_back_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    SearchView *sv = user_data;
    AdwNavigationPage *top = adw_navigation_view_get_visible_page(sv->nav);
    if (top && top != sv->root) {
        adw_navigation_view_pop(sv->nav);
        return;
    }
    if (sv->close_cb) sv->close_cb(sv->close_data);
}

static void on_entry_stop_search(GtkSearchEntry *entry, gpointer user_data) {
    (void)entry;
    SearchView *sv = user_data;
    if (sv->close_cb) sv->close_cb(sv->close_data);
}

SearchView *search_view_new(Player *player, AdwOverlaySplitView *split_view) {
    ensure_search_css();

    SearchView *sv = g_new0(SearchView, 1);
    sv->player = player;
    sv->split_view = split_view;
    sv->filter = FILTER_ALL;
    sv->top_kind = -1;
    sv->idx = g_ptr_array_new_with_free_func(index_entry_free);

    /* Шапка со списком результатов. */
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_widget_set_margin_top(header, 16);
    gtk_widget_set_margin_bottom(header, 16);
    gtk_widget_set_margin_start(header, 16);
    gtk_widget_set_margin_end(header, 16);

    /* Чипы фильтра. */
    sv->chips_box = adw_wrap_box_new();
    adw_wrap_box_set_child_spacing(ADW_WRAP_BOX(sv->chips_box), 6);
    adw_wrap_box_set_line_spacing(ADW_WRAP_BOX(sv->chips_box), 6);
    for (int i = 0; i < FILTER_COUNT; i++) {
        GtkWidget *chip = gtk_toggle_button_new_with_label(_(FILTER_LABELS[i]));
        gtk_widget_add_css_class(chip, "flat");
        gtk_widget_add_css_class(chip, "search-chip");
        g_object_set_data(G_OBJECT(chip), "filter-idx", GINT_TO_POINTER(i));
        g_signal_connect(chip, "toggled", G_CALLBACK(on_filter_toggled), sv);
        sv->chips[i] = chip;
        adw_wrap_box_append(ADW_WRAP_BOX(sv->chips_box), chip);
    }
    gtk_box_append(GTK_BOX(header), sv->chips_box);

    /* Лучший результат. */
    sv->hero_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_add_css_class(sv->hero_box, "card");
    gtk_widget_set_margin_top(sv->hero_box, 4);
    gtk_widget_set_margin_bottom(sv->hero_box, 4);
    gtk_widget_set_margin_start(sv->hero_box, 4);
    gtk_widget_set_margin_end(sv->hero_box, 4);
    gtk_widget_set_visible(sv->hero_box, FALSE);
    gtk_box_append(GTK_BOX(header), sv->hero_box);

    /* Полка альбомов. */
    sv->albums_section = make_section_box(&sv->albums_row_box, &sv->albums_showall);
    gtk_box_append(GTK_BOX(header), sv->albums_section);

    /* Полка исполнителей. */
    sv->artists_section = make_section_box(&sv->artists_row_box, &sv->artists_showall);
    gtk_box_append(GTK_BOX(header), sv->artists_section);

    /* Секция жанров. */
    sv->genres_section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkWidget *genres_title = gtk_label_new(_("Жанры"));
    gtk_label_set_xalign(GTK_LABEL(genres_title), 0.0f);
    gtk_widget_add_css_class(genres_title, "title-4");
    gtk_box_append(GTK_BOX(sv->genres_section), genres_title);
    sv->genres_box = adw_wrap_box_new();
    adw_wrap_box_set_child_spacing(ADW_WRAP_BOX(sv->genres_box), 6);
    adw_wrap_box_set_line_spacing(ADW_WRAP_BOX(sv->genres_box), 6);
    gtk_box_append(GTK_BOX(sv->genres_section), sv->genres_box);
    gtk_box_append(GTK_BOX(header), sv->genres_section);

    /* Заголовок секции треков. */
    sv->tracks_header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *tracks_title = gtk_label_new(_("Треки"));
    gtk_label_set_xalign(GTK_LABEL(tracks_title), 0.0f);
    gtk_widget_add_css_class(tracks_title, "title-4");
    gtk_widget_set_hexpand(tracks_title, TRUE);
    gtk_box_append(GTK_BOX(sv->tracks_header), tracks_title);
    sv->tracks_count_lbl = gtk_label_new("");
    gtk_widget_add_css_class(sv->tracks_count_lbl, "dim-label");
    gtk_box_append(GTK_BOX(sv->tracks_header), sv->tracks_count_lbl);

    sv->tracks_showall = gtk_button_new_with_label(_("Показать все"));
    gtk_widget_add_css_class(sv->tracks_showall, "flat");
    gtk_widget_set_valign(sv->tracks_showall, GTK_ALIGN_CENTER);
    g_signal_connect(sv->tracks_showall, "clicked",
                     G_CALLBACK(on_tracks_showall_clicked), sv);
    gtk_box_append(GTK_BOX(sv->tracks_header), sv->tracks_showall);
    gtk_box_append(GTK_BOX(header), sv->tracks_header);

    g_signal_connect(sv->albums_showall, "clicked",
                     G_CALLBACK(on_showall_albums_clicked), sv);
    g_signal_connect(sv->artists_showall, "clicked",
                     G_CALLBACK(on_showall_artists_clicked), sv);

    sv->header_widget = g_object_ref_sink(header);

    /* Виртуализированный список: шапка + треки. */
    sv->store = g_list_store_new(G_TYPE_OBJECT);
    GtkNoSelection *sel = gtk_no_selection_new(G_LIST_MODEL(g_object_ref(sv->store)));

    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup", G_CALLBACK(on_list_setup), sv);
    g_signal_connect(factory, "bind", G_CALLBACK(on_list_bind), sv);
    g_signal_connect(factory, "unbind", G_CALLBACK(on_list_unbind), sv);

    sv->list_view = GTK_LIST_VIEW(gtk_list_view_new(GTK_SELECTION_MODEL(sel), factory));
    gtk_list_view_set_single_click_activate(sv->list_view, TRUE);
    g_signal_connect(sv->list_view, "activate", G_CALLBACK(on_list_activate), sv);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(sv->list_view));
    sv->scroll = GTK_SCROLLED_WINDOW(scroll);
    sv->vadj = gtk_scrolled_window_get_vadjustment(sv->scroll);
    g_signal_connect(sv->vadj, "value-changed", G_CALLBACK(on_scroll_value_changed), sv);

    /* Состояния: подсказка, результаты, «ничего не найдено». */
    sv->state_stack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_transition_type(sv->state_stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);

    AdwStatusPage *idle = ADW_STATUS_PAGE(adw_status_page_new());
    adw_status_page_set_icon_name(idle, "system-search-symbolic");
    adw_status_page_set_title(idle, _("Поиск в медиатеке"));
    adw_status_page_set_description(idle,
        _("Начните вводить название трека, альбома или исполнителя."));
    gtk_stack_add_named(sv->state_stack, GTK_WIDGET(idle), "idle");

    AdwStatusPage *empty = ADW_STATUS_PAGE(adw_status_page_new());
    adw_status_page_set_icon_name(empty, "system-search-symbolic");
    adw_status_page_set_title(empty, _("Ничего не найдено"));
    adw_status_page_set_description(empty, _("Попробуйте изменить запрос."));
    gtk_stack_add_named(sv->state_stack, GTK_WIDGET(empty), "empty");

    gtk_stack_add_named(sv->state_stack, scroll, "results");

    /* Заголовок с полем поиска. */
    GtkWidget *hb = ui_create_content_header(split_view);
    sv->entry = GTK_SEARCH_ENTRY(gtk_search_entry_new());
    gtk_search_entry_set_placeholder_text(sv->entry, _("Поиск в медиатеке…"));
    gtk_widget_set_hexpand(GTK_WIDGET(sv->entry), TRUE);
    g_signal_connect(sv->entry, "search-changed", G_CALLBACK(on_search_changed), sv);
    g_signal_connect(sv->entry, "activate", G_CALLBACK(on_entry_activate), sv);
    g_signal_connect(sv->entry, "stop-search", G_CALLBACK(on_entry_stop_search), sv);
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(hb), GTK_WIDGET(sv->entry));

    GtkWidget *back = gtk_button_new_from_icon_name("go-previous-symbolic");
    gtk_widget_add_css_class(back, "flat");
    gtk_widget_set_tooltip_text(back, _("Назад"));
    g_signal_connect(back, "clicked", G_CALLBACK(on_back_clicked), sv);
    adw_header_bar_pack_start(ADW_HEADER_BAR(hb), back);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    gtk_widget_add_css_class(GTK_WIDGET(tv), "view");
    adw_toolbar_view_set_top_bar_style(tv, ADW_TOOLBAR_FLAT);
    adw_toolbar_view_add_top_bar(tv, hb);
    adw_toolbar_view_set_content(tv, GTK_WIDGET(sv->state_stack));

    sv->root = adw_navigation_page_new(GTK_WIDGET(tv), _("Поиск"));
    sv->nav = ADW_NAVIGATION_VIEW(adw_navigation_view_new());
    adw_navigation_view_add(sv->nav, sv->root);

    update_filter_chips(sv);
    return sv;
}

GtkWidget *search_view_get_widget(SearchView *sv) {
    return GTK_WIDGET(sv->nav);
}

void search_view_free(SearchView *sv) {
    if (!sv) return;
    if (sv->tracks) g_ptr_array_unref(sv->tracks);
    if (sv->idx) g_ptr_array_unref(sv->idx);
    if (sv->tokens) g_ptr_array_unref(sv->tokens);
    if (sv->all_tracks) g_ptr_array_unref(sv->all_tracks);
    if (sv->albums) g_ptr_array_unref(sv->albums);
    if (sv->artists) g_ptr_array_unref(sv->artists);
    if (sv->genres) g_ptr_array_unref(sv->genres);
    if (sv->header_widget) g_object_unref(sv->header_widget);
    if (sv->store) g_object_unref(sv->store);
    g_free(sv->query);
    g_free(sv->playing_uri);
    g_free(sv);
}
