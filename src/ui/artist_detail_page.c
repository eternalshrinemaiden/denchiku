#include "artist_detail_page.h"
#include "album_detail_page.h"
#include "stats.h"
#include "track.h"
#include "track_list.h"
#include "track_menu.h"
#include "ui_helpers.h"

#include <glib/gi18n.h>
#include <string.h>

#define HERO_COVER_SIZE 180
#define CARD_COVER_SIZE 150
/* Обложка альбома в дискографии. */
#define DISCOG_ALBUM_COVER 120
/* Обложка сингла в дискографии: на 50% больше прежних 40px. */
#define DISCOG_SINGLE_COVER 40

/* ===== карточка альбома для горизонтальной полки ===== */

static void on_album_card_clicked(GtkButton *btn, gpointer user_data) {
    (void)user_data;
    const char *album = g_object_get_data(G_OBJECT(btn), "album");
    const char *album_artist = g_object_get_data(G_OBJECT(btn), "album-artist");
    ArtistOpenAlbumFn fn = g_object_get_data(G_OBJECT(btn), "open-fn");
    gpointer data = g_object_get_data(G_OBJECT(btn), "open-data");
    if (fn && album && *album) fn(album, album_artist, data);
}

static GtkWidget *create_album_card(const char *album, const char *album_artist,
                                    const char *cover_path, guint year,
                                    ArtistOpenAlbumFn on_open_album, gpointer user_data) {
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "flat");
    gtk_widget_set_valign(btn, GTK_ALIGN_START);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(box, CARD_COVER_SIZE + 12, -1);
    gtk_box_append(GTK_BOX(box), ui_create_cover_widget(cover_path, CARD_COVER_SIZE));

    GtkWidget *title = gtk_label_new(album ? track_display_album(album) : "");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(title), (CARD_COVER_SIZE + 12) / 8);
    gtk_box_append(GTK_BOX(box), title);

    if (year > 0) {
        char *ys = g_strdup_printf("%u", year);
        GtkWidget *year_lbl = gtk_label_new(ys);
        g_free(ys);
        gtk_label_set_xalign(GTK_LABEL(year_lbl), 0.0f);
        gtk_widget_add_css_class(year_lbl, "dim-label");
        gtk_widget_add_css_class(year_lbl, "caption");
        gtk_box_append(GTK_BOX(box), year_lbl);
    }

    gtk_button_set_child(GTK_BUTTON(btn), box);
    g_object_set_data_full(G_OBJECT(btn), "album", g_strdup(album ? album : ""), g_free);
    g_object_set_data_full(G_OBJECT(btn), "album-artist",
                           g_strdup(album_artist ? album_artist : ""), g_free);
    g_object_set_data(G_OBJECT(btn), "open-fn", (gpointer)on_open_album);
    g_object_set_data(G_OBJECT(btn), "open-data", user_data);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_album_card_clicked), NULL);
    return btn;
}

/* ===== заголовок-раздел с горизонтальной полкой карточек ===== */

/* Подставляет число в уже выбранную форму существительного: форму даёт
 * ngettext() в точке вызова, чтобы xgettext видел обе строки (единственное и
 * множественное) и переводы содержали правильные числовые формы. */
static char *format_amount(guint n, const char *fmt) {
    return g_strdup_printf(fmt, n);
}

/* Суммарная длительность альбома парой крупнейших единиц: «X дней, Y часов»,
 * «X часов, Y минут», «X минут, Y секунд» или «X секунд» — так же, как на
 * странице альбома. Возвращает новую строку (g_free). */
static char *format_total_duration(guint seconds) {
    guint days  = seconds / 86400;
    guint hours = (seconds % 86400) / 3600;
    guint mins  = (seconds % 3600) / 60;
    guint secs  = seconds % 60;

    if (days > 0) {
        char *d = format_amount(days, ngettext("%u день", "%u дней", days));
        char *h = format_amount(hours, ngettext("%u час", "%u часов", hours));
        char *out = g_strdup_printf("%s, %s", d, h);
        g_free(d);
        g_free(h);
        return out;
    }
    if (hours > 0) {
        char *h = format_amount(hours, ngettext("%u час", "%u часов", hours));
        char *m = format_amount(mins, ngettext("%u минута", "%u минут", mins));
        char *out = g_strdup_printf("%s, %s", h, m);
        g_free(h);
        g_free(m);
        return out;
    }
    if (mins > 0) {
        char *m = format_amount(mins, ngettext("%u минута", "%u минут", mins));
        char *s = format_amount(secs, ngettext("%u секунда", "%u секунд", secs));
        char *out = g_strdup_printf("%s, %s", m, s);
        g_free(m);
        g_free(s);
        return out;
    }
    return format_amount(secs, ngettext("%u секунда", "%u секунд", secs));
}

/* Число с разделителем разрядов тонким пробелом: 1234567 -> «1 234 567». */
static char *format_play_count(guint n) {
    char *raw = g_strdup_printf("%u", n);
    GString *out = g_string_new(NULL);
    int len = (int)strlen(raw);
    for (int i = 0; i < len; i++) {
        if (i > 0 && (len - i) % 3 == 0) g_string_append_c(out, ' ');
        g_string_append_c(out, raw[i]);
    }
    g_free(raw);
    return g_string_free(out, FALSE);
}

/* Заголовок секции: название слева и серая кнопка «Показать все» со стрелкой
 * справа (как в разделе «Жанры»). Кнопку возвращает out_showall. */
static GtkWidget *build_section_header(const char *title, GtkWidget **out_showall) {
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    GtkWidget *lbl = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(lbl, "title-4");
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_box_append(GTK_BOX(header), lbl);

    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "flat");
    gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *slbl = gtk_label_new(_("Показать все"));
    gtk_widget_add_css_class(slbl, "dim-label");
    GtkWidget *arrow = gtk_image_new_from_icon_name("go-next-symbolic");
    gtk_widget_add_css_class(arrow, "dim-label");
    gtk_box_append(GTK_BOX(box), slbl);
    gtk_box_append(GTK_BOX(box), arrow);
    gtk_button_set_child(GTK_BUTTON(btn), box);
    gtk_box_append(GTK_BOX(header), btn);

    if (out_showall) *out_showall = btn;
    return header;
}

static GtkWidget *shelf_new(const char *title, GtkWidget **out_row, GtkWidget **out_showall) {
    GtkWidget *section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_append(GTK_BOX(section), build_section_header(title, out_showall));

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_widget_set_vexpand(scrolled, FALSE);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), row);
    gtk_box_append(GTK_BOX(section), scrolled);

    *out_row = row;
    return section;
}

/* ===== популярные треки ===== */

static gint compare_popular(gconstpointer a, gconstpointer b, gpointer user_data) {
    (void)user_data;
    const Track *t1 = *(const Track *const *)a;
    const Track *t2 = *(const Track *const *)b;

    guint p1 = stats_get_plays(t1->uri);
    guint p2 = stats_get_plays(t2->uri);
    if (p1 != p2) return (p1 < p2) ? 1 : -1; /* больше прослушиваний — выше */

    int c = g_strcmp0(t1->album, t2->album);
    if (c != 0) return c;
    if (t1->disc_number != t2->disc_number) return (t1->disc_number < t2->disc_number) ? -1 : 1;
    if (t1->track_number != t2->track_number) return (t1->track_number < t2->track_number) ? -1 : 1;
    return 0;
}

static void on_popular_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    Player *player = user_data;
    GPtrArray *tracks = g_object_get_data(G_OBJECT(box), "context-tracks");
    if (!tracks) return;

    gpointer idx = g_object_get_data(G_OBJECT(row), "context-index");
    if (!idx) return;
    int index = (int)GPOINTER_TO_UINT(idx) - 1;
    if (index < 0 || index >= (int)tracks->len) return;
    player_set_queue_and_play(player, tracks, index);
}

static int index_of_track(GPtrArray *tracks, Track *t) {
    for (guint i = 0; i < tracks->len; i++) {
        if (g_ptr_array_index(tracks, i) == t) return (int)i;
    }
    return -1;
}

static GtkWidget *create_popular_row(Player *player, Track *t, guint number,
                                     guint index_in_bucket, const char *playing_uri) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), t->title ? t->title : _("Без названия"));
    adw_action_row_set_title_lines(row, 1);

    const char *sub = track_is_single(t) ? t->artist : t->album;
    if (sub && *sub) {
        adw_action_row_set_subtitle(row, sub);
        adw_action_row_set_subtitle_lines(row, 1);
    }

    char num_str[16];
    g_snprintf(num_str, sizeof num_str, "%u", number);
    GtkWidget *num_lbl = gtk_label_new(num_str);
    gtk_widget_set_size_request(num_lbl, 28, -1);
    gtk_label_set_xalign(GTK_LABEL(num_lbl), 0.5);
    gtk_widget_add_css_class(num_lbl, "dim-label");
    gtk_widget_add_css_class(num_lbl, "numeric");
    adw_action_row_add_prefix(row, num_lbl);

    /* Число прослушиваний трека (по локальной статистике). */
    GtkWidget *plays_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_valign(plays_box, GTK_ALIGN_CENTER);
    GtkWidget *plays_icon = gtk_image_new_from_icon_name("media-playback-start-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(plays_icon), 12);
    gtk_widget_add_css_class(plays_icon, "dim-label");
    char *plays_str = format_play_count(stats_get_plays(t->uri));
    GtkWidget *plays_lbl = gtk_label_new(plays_str);
    g_free(plays_str);
    gtk_widget_add_css_class(plays_lbl, "dim-label");
    gtk_widget_add_css_class(plays_lbl, "numeric");
    gtk_box_append(GTK_BOX(plays_box), plays_icon);
    gtk_box_append(GTK_BOX(plays_box), plays_lbl);
    gtk_widget_set_tooltip_text(plays_box, _("Прослушиваний"));
    adw_action_row_add_suffix(row, plays_box);

    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    g_object_set_data(G_OBJECT(row), "track", t);
    g_object_set_data(G_OBJECT(row), "context-index", GUINT_TO_POINTER(index_in_bucket + 1));

    if (playing_uri && g_strcmp0(t->uri, playing_uri) == 0) {
        ui_set_row_playing(row, TRUE);
    }

    track_menu_attach(GTK_WIDGET(row), t, TRACK_CONTEXT_ARTIST, player);
    return GTK_WIDGET(row);
}

/* ===== шапка: круглая обложка ===== */

static GtkWidget *create_round_cover_box(const char *cover_path, int size) {
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    /* Минимальную ширину не задаём (только высоту), чтобы страница не раздувала
     * минимум AdwOverlaySplitView на узком окне. */
    gtk_widget_set_size_request(card, 0, size);
    gtk_widget_set_halign(card, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(card, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(card, FALSE);
    gtk_widget_set_vexpand(card, FALSE);
    gtk_widget_set_overflow(card, GTK_OVERFLOW_HIDDEN);
    ui_make_cover_round(card);

    GdkTexture *tex = cover_path ? ui_create_cover_texture(cover_path, size) : NULL;
    if (tex) {
        GtkWidget *aspect = gtk_aspect_frame_new(0.5f, 0.5f, 1.0f, FALSE);
        GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
        g_object_unref(tex);
        gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
        gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
        gtk_aspect_frame_set_child(GTK_ASPECT_FRAME(aspect), pic);
        gtk_box_append(GTK_BOX(card), aspect);
        return card;
    }

    GtkWidget *icon = gtk_image_new_from_icon_name("system-users-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), size / 2);
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(icon, TRUE);
    gtk_widget_add_css_class(icon, "dim-label");
    gtk_box_append(GTK_BOX(card), icon);

    return card;
}

/* ===== вспомогательные данные страницы ===== */

static void on_play_all_clicked(GtkButton *btn, gpointer user_data) {
    (void)user_data;
    Player *player = g_object_get_data(G_OBJECT(btn), "player");
    GPtrArray *tracks = g_object_get_data(G_OBJECT(btn), "tracks");
    if (player && tracks && tracks->len > 0) {
        player_set_queue_and_play(player, tracks, 0);
    }
}

typedef struct {
    char *album;
    char *album_artist;
    char *cover;
    guint year;
} AlbumCard;

static void album_card_free(gpointer data) {
    AlbumCard *ac = data;
    g_free(ac->album);
    g_free(ac->album_artist);
    g_free(ac->cover);
    g_free(ac);
}

/* Группирует альбомы по паре (название, album_artist), дозаполняя обложку/год
 * из треков. only_album_artist: TRUE — только альбомы самого исполнителя,
 * FALSE — только альбомы других (участие). */
static GPtrArray *collect_albums(GPtrArray *tracks, const char *artist,
                                 gboolean only_album_artist) {
    GPtrArray *out = g_ptr_array_new_with_free_func(album_card_free);
    GHashTable *by_key = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    for (guint i = 0; i < tracks->len; i++) {
        Track *t = g_ptr_array_index(tracks, i);
        if (track_is_single(t)) continue;

        gboolean is_owner = g_strcmp0(t->album_artist, artist) == 0;
        if (is_owner != only_album_artist) continue;

        char *key = g_strdup_printf("%s\x1f%s",
                                    t->album ? t->album : "",
                                    t->album_artist ? t->album_artist : "");
        AlbumCard *ac = g_hash_table_lookup(by_key, key);
        if (!ac) {
            ac = g_new0(AlbumCard, 1);
            ac->album = g_strdup(t->album);
            ac->album_artist = g_strdup(t->album_artist);
            ac->cover = g_strdup(t->cover_path);
            ac->year = t->year;
            g_hash_table_insert(by_key, key, ac);
            g_ptr_array_add(out, ac);
        } else {
            if ((!ac->cover || !*ac->cover) && t->cover_path && *t->cover_path) {
                g_free(ac->cover);
                ac->cover = g_strdup(t->cover_path);
            }
            if (ac->year == 0 && t->year > 0) ac->year = t->year;
            g_free(key);
        }
    }
    g_hash_table_destroy(by_key);
    return out;
}

static const char *best_artist_cover(GPtrArray *tracks, const char *artist) {
    const char *fallback = NULL;
    for (guint i = 0; i < tracks->len; i++) {
        Track *t = g_ptr_array_index(tracks, i);
        if (!t->cover_path || !*t->cover_path) continue;
        if (g_strcmp0(t->album_artist, artist) == 0) return t->cover_path;
        if (!fallback) fallback = t->cover_path;
    }
    return fallback;
}

/* ===== построение страницы ===== */

/* TRUE, если тег (с учётом разбиения) содержит исполнителя. */
static gboolean tag_has_artist(const char *tag, const char *artist) {
    char **names = track_split_artists(tag);
    if (!names) return FALSE;

    gboolean found = FALSE;
    for (guint i = 0; names[i] != NULL; i++) {
        if (g_strcmp0(names[i], artist) == 0) {
            found = TRUE;
            break;
        }
    }
    g_strfreev(names);
    return found;
}

/* Собирает треки исполнителя из всей медиатеки так же, как раздел «Исполнители»:
 * исполнитель альбома и (если отличается) исполнитель трека, с учётом разбиения
 * тегов. Возвращает GPtrArray<Track*> (заимствованные треки). */
static GPtrArray *collect_artist_tracks(GPtrArray *all_tracks, const char *artist) {
    GPtrArray *bucket = g_ptr_array_new();
    for (guint i = 0; i < all_tracks->len; i++) {
        Track *t = g_ptr_array_index(all_tracks, i);
        gboolean match = tag_has_artist(t->album_artist, artist);
        if (!match && g_strcmp0(t->artist, t->album_artist) != 0) {
            match = tag_has_artist(t->artist, artist);
        }
        if (match) g_ptr_array_add(bucket, t);
    }
    return bucket;
}

/* ===== дискография: альбомы и синглы исполнителя ===== */

/* Описание альбома для списка дискографии. */
typedef struct {
    char *album;
    char *album_artist;
    char *cover;
    char *date;   /* ISO-дата релиза (может быть NULL) */
    guint year;
    guint track_count;
    guint total_duration;
    gboolean is_ep;
    GPtrArray *tracks; /* заимствованные Track* этого альбома */
} AlbumEntry;

static void album_entry_free(gpointer data) {
    AlbumEntry *e = data;
    g_free(e->album);
    g_free(e->album_artist);
    g_free(e->cover);
    g_free(e->date);
    if (e->tracks) g_ptr_array_unref(e->tracks);
    g_free(e);
}

/* EP — альбом, название которого начинается с «EP » или заканчивается на « EP». */
static gboolean album_name_is_ep(const char *album) {
    if (!album || !*album) return FALSE;
    return g_str_has_prefix(album, "EP ") || g_str_has_suffix(album, " EP");
}

/* Сравнение дат для дискографии: пустая дата всегда в конце, направление
 * задаётся desc (TRUE — сначала новые). */
static int date_cmp_entries(const char *a, const char *b, gboolean desc) {
    gboolean ea = !(a && *a), eb = !(b && *b);
    if (ea || eb) {
        if (ea && eb) return 0;
        return ea ? 1 : -1;
    }
    int c = track_date_compare(a, b);
    return desc ? -c : c;
}

/* Собирает альбомы исполнителя (треки, где он указан исполнителем альбома), без
 * синглов. Возвращает GPtrArray<AlbumEntry*> (владеет элементами). */
static GPtrArray *collect_own_album_entries(GPtrArray *artist_tracks, const char *artist) {
    GPtrArray *out = g_ptr_array_new_with_free_func(album_entry_free);
    GHashTable *by_key = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    for (guint i = 0; i < artist_tracks->len; i++) {
        Track *t = g_ptr_array_index(artist_tracks, i);
        if (track_is_single(t)) continue;
        if (!tag_has_artist(t->album_artist, artist)) continue;

        char *key = g_strdup_printf("%s\x1f%s",
                                    t->album ? t->album : "",
                                    t->album_artist ? t->album_artist : "");
        AlbumEntry *e = g_hash_table_lookup(by_key, key);
        if (!e) {
            e = g_new0(AlbumEntry, 1);
            e->album = g_strdup(t->album);
            e->album_artist = g_strdup(t->album_artist);
            e->cover = g_strdup(t->cover_path);
            e->tracks = g_ptr_array_new();
            e->is_ep = album_name_is_ep(t->album);
            g_hash_table_insert(by_key, key, e);
            g_ptr_array_add(out, e);
        } else {
            g_free(key);
        }

        e->track_count++;
        e->total_duration += t->duration;
        g_ptr_array_add(e->tracks, t);
        if ((!e->cover || !*e->cover) && t->cover_path && *t->cover_path) {
            g_free(e->cover);
            e->cover = g_strdup(t->cover_path);
        }
        if (t->date && *t->date &&
            (!e->date || track_date_compare(t->date, e->date) > 0)) {
            g_free(e->date);
            e->date = g_strdup(t->date);
        }
        if (e->year == 0 && t->year > 0) e->year = t->year;
    }
    g_hash_table_destroy(by_key);

    /* Треки внутри альбома — по номеру: так корректно работает «играть альбом». */
    for (guint i = 0; i < out->len; i++) {
        AlbumEntry *e = g_ptr_array_index(out, i);
        g_ptr_array_sort(e->tracks, ui_compare_tracks_by_number);
    }
    return out;
}

/* Фильтр дискографии: что показывать в списке. */
typedef enum {
    DISCOG_FILTER_ALL = 0,
    DISCOG_FILTER_ALBUMS,  /* альбомы, кроме EP */
    DISCOG_FILTER_EP,
    DISCOG_FILTER_SINGLES,
} DiscogFilter;

/* Элемент объединённого списка дискографии: либо альбом, либо отдельный трек. */
typedef struct {
    gboolean is_album;
    AlbumEntry *album; /* заимствован */
    Track *track;      /* заимствован */
} DiscogItem;

static gint cmp_discog_item(gconstpointer a, gconstpointer b, gpointer user_data) {
    const DiscogItem *x = *(const DiscogItem * const *)a;
    const DiscogItem *y = *(const DiscogItem * const *)b;
    gboolean desc = GPOINTER_TO_INT(user_data);

    const char *dx = x->is_album ? x->album->date : x->track->date;
    const char *dy = y->is_album ? y->album->date : y->track->date;
    int c = date_cmp_entries(dx, dy, desc);
    if (c != 0) return c;

    const char *nx = x->is_album ? x->album->album : x->track->title;
    const char *ny = y->is_album ? y->album->album : y->track->title;
    return g_utf8_collate(nx ? nx : "", ny ? ny : "");
}

/* Сравнение альбомов по дате релиза (для полки «Дискография»). */
static gint cmp_album_entry_date(gconstpointer a, gconstpointer b, gpointer user_data) {
    const AlbumEntry *x = *(const AlbumEntry * const *)a;
    const AlbumEntry *y = *(const AlbumEntry * const *)b;
    return date_cmp_entries(x->date, y->date, GPOINTER_TO_INT(user_data));
}

static GPtrArray *discog_build_items(GPtrArray *albums, GPtrArray *singles,
                                     DiscogFilter filter, gboolean desc) {
    GPtrArray *items = g_ptr_array_new_with_free_func(g_free);

    if (filter == DISCOG_FILTER_ALL || filter == DISCOG_FILTER_ALBUMS ||
        filter == DISCOG_FILTER_EP) {
        for (guint i = 0; i < albums->len; i++) {
            AlbumEntry *e = g_ptr_array_index(albums, i);
            if (filter == DISCOG_FILTER_ALBUMS && e->is_ep) continue;
            if (filter == DISCOG_FILTER_EP && !e->is_ep) continue;
            DiscogItem *it = g_new0(DiscogItem, 1);
            it->is_album = TRUE;
            it->album = e;
            g_ptr_array_add(items, it);
        }
    }
    if (filter == DISCOG_FILTER_ALL || filter == DISCOG_FILTER_SINGLES) {
        for (guint i = 0; i < singles->len; i++) {
            DiscogItem *it = g_new0(DiscogItem, 1);
            it->is_album = FALSE;
            it->track = g_ptr_array_index(singles, i);
            g_ptr_array_add(items, it);
        }
    }

    if (items->len > 1) {
        g_ptr_array_sort_with_data(items, cmp_discog_item, GINT_TO_POINTER(desc));
    }
    return items;
}

/* Активация строки альбома полки: открывает альбом через колбэк страницы. */
static void on_album_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    (void)box;
    (void)user_data;
    const char *album = g_object_get_data(G_OBJECT(row), "album");
    const char *album_artist = g_object_get_data(G_OBJECT(row), "album-artist");
    ArtistOpenAlbumFn fn = g_object_get_data(G_OBJECT(row), "open-fn");
    gpointer data = g_object_get_data(G_OBJECT(row), "open-data");
    if (fn && album && *album) fn(album, album_artist, data);
}

/* Строка альбома в списке дискографии. */
static GtkWidget *create_album_entry_row(AlbumEntry *e) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), e->album ? track_display_album(e->album) : _("Без названия"));
    adw_action_row_set_title_lines(row, 2);

    if (e->cover && *e->cover) {
        GtkWidget *cover = ui_create_fixed_size_bin(
            ui_create_cover_widget(e->cover, DISCOG_ALBUM_COVER), DISCOG_ALBUM_COVER);
        adw_action_row_add_prefix(row, cover);
    }

    char *date = track_date_display(e->date);
    GString *sub = g_string_new(NULL);
    if (e->album_artist && *e->album_artist) g_string_append(sub, e->album_artist);
    if (date) {
        if (sub->len) g_string_append(sub, " · ");
        g_string_append(sub, date);
    }
    if (e->total_duration > 0) {
        char *dur = format_total_duration(e->total_duration);
        if (sub->len) g_string_append(sub, " · ");
        g_string_append(sub, dur);
        g_free(dur);
    }
    g_free(date);
    adw_action_row_set_subtitle(row, sub->str);
    adw_action_row_set_subtitle_lines(row, 1);
    g_string_free(sub, TRUE);

    GtkWidget *chevron = gtk_image_new_from_icon_name("go-next-symbolic");
    gtk_widget_add_css_class(chevron, "dim-label");
    adw_action_row_add_suffix(row, chevron);

    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    g_object_set_data_full(G_OBJECT(row), "album", g_strdup(e->album ? e->album : ""), g_free);
    g_object_set_data_full(G_OBJECT(row), "album-artist",
                           g_strdup(e->album_artist ? e->album_artist : ""), g_free);
    return GTK_WIDGET(row);
}

/* Заголовок альбома в дискографии: обложка, название, дата выхода и исполнитель.
 * Клик по заголовку открывает альбом отдельной страницей; треки под ним
 * запускают всю дискографию. */
static GtkWidget *create_album_header_row(AlbumEntry *e) {
    GtkListBoxRow *row = GTK_LIST_BOX_ROW(gtk_list_box_row_new());

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);

    GtkWidget *cover = ui_create_fixed_size_bin(
        ui_create_cover_widget(e->cover, DISCOG_ALBUM_COVER), DISCOG_ALBUM_COVER);
    gtk_box_append(GTK_BOX(box), cover);

    GtkWidget *meta = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_valign(meta, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(meta, TRUE);

    GtkWidget *title = gtk_label_new(e->album ? track_display_album(e->album) : _("Без названия"));
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(title, "title-4");
    gtk_box_append(GTK_BOX(meta), title);

    /* Дата выхода, суммарная длительность и исполнитель (последний — если
     * отличается). */
    char *date = track_date_display(e->date);
    GString *sub = g_string_new(NULL);
    if (e->album_artist && *e->album_artist) g_string_append(sub, e->album_artist);
    if (date) {
        if (sub->len) g_string_append(sub, " · ");
        g_string_append(sub, date);
    }
    if (e->total_duration > 0) {
        char *dur = format_total_duration(e->total_duration);
        if (sub->len) g_string_append(sub, " · ");
        g_string_append(sub, dur);
        g_free(dur);
    }
    g_free(date);
    if (sub->len) {
        GtkWidget *sub_lbl = gtk_label_new(sub->str);
        gtk_label_set_xalign(GTK_LABEL(sub_lbl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(sub_lbl), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(sub_lbl, "dim-label");
        gtk_widget_add_css_class(sub_lbl, "caption");
        gtk_box_append(GTK_BOX(meta), sub_lbl);
    }
    g_string_free(sub, TRUE);
    gtk_box_append(GTK_BOX(box), meta);

    GtkWidget *chevron = gtk_image_new_from_icon_name("go-next-symbolic");
    gtk_widget_add_css_class(chevron, "dim-label");
    gtk_widget_set_valign(chevron, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), chevron);

    gtk_list_box_row_set_child(row, box);
    gtk_list_box_row_set_activatable(row, TRUE);
    g_object_set_data_full(G_OBJECT(row), "album", g_strdup(e->album ? e->album : ""), g_free);
    g_object_set_data_full(G_OBJECT(row), "album-artist",
                           g_strdup(e->album_artist ? e->album_artist : ""), g_free);
    return GTK_WIDGET(row);
}

/* Разделитель перед группой треков одного диска (как на странице альбома). Это
 * не строка списка, поэтому разделитель читается как подпись секции. */
static GtkWidget *create_discog_disc_separator(guint disc, const char *subtitle) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);

    char *text = (subtitle && *subtitle)
        ? g_strdup_printf(_("Диск %u · %s"), disc > 0 ? disc : 1, subtitle)
        : g_strdup_printf(_("Диск %u"), disc > 0 ? disc : 1);
    GtkWidget *lbl = gtk_label_new(text);
    g_free(text);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(lbl, "dim-label");
    gtk_widget_add_css_class(lbl, "caption-heading");
    gtk_box_append(GTK_BOX(box), lbl);
    return box;
}

/* Заголовок-разделитель ставится перед первым треком диска и не добавляет
 * отдельную строку списка. Показываем только у многодисковых альбомов (или если
 * у дисков есть подзаголовки). */
static void discog_track_header_func(GtkListBoxRow *row, GtkListBoxRow *before, gpointer user_data) {
    if (!GPOINTER_TO_INT(user_data)) {
        gtk_list_box_row_set_header(row, NULL);
        return;
    }
    Track *t = g_object_get_data(G_OBJECT(row), "track");
    if (!t) {
        gtk_list_box_row_set_header(row, NULL);
        return;
    }
    Track *prev = before ? g_object_get_data(G_OBJECT(before), "track") : NULL;
    if (prev && prev->disc_number == t->disc_number) {
        gtk_list_box_row_set_header(row, NULL);
        return;
    }
    gtk_list_box_row_set_header(row, create_discog_disc_separator(t->disc_number, t->disc_subtitle));
}

/* Строка трека дискографии (трек альбома или сингл). flat_index — позиция в
 * общем плоском списке: по нему запускается вся дискография. artist — имя
 * исполнителя дискографии (для синглов). */
static GtkWidget *create_discog_track_row(Player *player, Track *t, guint flat_index,
                                          const char *playing_uri, const char *artist) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), t->title ? t->title : _("Без названия"));
    adw_action_row_set_title_lines(row, 1);

    if (track_is_single(t)) {
        /* Сингл: обложка, а в подписи — исполнитель (только если отличается от
         * исполнителя дискографии) и дата выхода. */
        if (t->cover_path && *t->cover_path) {
            GtkWidget *cover = ui_create_fixed_size_bin(
                ui_create_cover_widget(t->cover_path, DISCOG_SINGLE_COVER), DISCOG_SINGLE_COVER);
            adw_action_row_add_prefix(row, cover);
        }
        char *date = track_date_display(t->date);
        GString *sub = g_string_new(NULL);
        if (t->artist && *t->artist && g_strcmp0(t->artist, artist) != 0) {
            g_string_append(sub, t->artist);
        }
        if (date) {
            if (sub->len) g_string_append(sub, " · ");
            g_string_append(sub, date);
        }
        g_free(date);
        if (sub->len) {
            adw_action_row_set_subtitle(row, sub->str);
            adw_action_row_set_subtitle_lines(row, 1);
        }
        g_string_free(sub, TRUE);
    } else {
        /* Трек альбома: вместо обложки — номер трека, в подписи — исполнитель
         * трека, только если он отличается от исполнителя альбома. */
        char *num_str = (t->track_number > 0)
            ? g_strdup_printf("%u", t->track_number)
            : g_strdup("—");
        GtkWidget *num_lbl = gtk_label_new(num_str);
        g_free(num_str);
        gtk_widget_set_size_request(num_lbl, 28, -1);
        gtk_label_set_xalign(GTK_LABEL(num_lbl), 0.5);
        gtk_widget_add_css_class(num_lbl, "dim-label");
        gtk_widget_add_css_class(num_lbl, "numeric");
        adw_action_row_add_prefix(row, num_lbl);

        if (t->artist && t->album_artist &&
            g_strcmp0(t->artist, t->album_artist) != 0) {
            adw_action_row_set_subtitle(row, t->artist);
            adw_action_row_set_subtitle_lines(row, 1);
        }
    }

    char *dur = ui_format_duration(t->duration);
    GtkWidget *dur_lbl = gtk_label_new(dur);
    g_free(dur);
    gtk_label_set_xalign(GTK_LABEL(dur_lbl), 1.0);
    gtk_widget_add_css_class(dur_lbl, "dim-label");
    gtk_widget_add_css_class(dur_lbl, "numeric");
    adw_action_row_add_suffix(row, dur_lbl);

    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    g_object_set_data(G_OBJECT(row), "track", t);
    g_object_set_data(G_OBJECT(row), "flat-index", GUINT_TO_POINTER(flat_index + 1));
    if (playing_uri && g_strcmp0(t->uri, playing_uri) == 0) {
        ui_set_row_playing(row, TRUE);
    }
    track_menu_attach(GTK_WIDGET(row), t, TRACK_CONTEXT_ARTIST, player);
    return GTK_WIDGET(row);
}

/* Состояние страницы дискографии: фильтр, направление сортировки и списки. */
typedef struct {
    Player *player;
    char *artist;
    GPtrArray *albums;  /* AlbumEntry* (владеет ссылкой) */
    GPtrArray *singles; /* Track* (владеет ссылкой на массив) */
    GtkWidget *list;    /* внешний вертикальный бокс с карточками элементов */
    GPtrArray *playing_lists; /* GtkListBox* карточек (заимствованы у внешнего бокса) */
    GtkWidget *empty_lbl;
    DiscogFilter filter;
    gboolean desc;
    ArtistOpenAlbumFn on_open_album;
    gpointer on_open_data;
} DiscographyPage;

static void discography_page_free(gpointer data) {
    DiscographyPage *pg = data;
    g_free(pg->artist);
    if (pg->albums) g_ptr_array_unref(pg->albums);
    if (pg->singles) g_ptr_array_unref(pg->singles);
    g_free(pg);
}

static void on_discog_row_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    (void)box;
    DiscographyPage *pg = user_data;

    /* Клик по треку/синглу запускает всю дискографию (все альбомы и синглы) в
     * порядке показа, начиная с выбранного трека. */
    gpointer fidx = g_object_get_data(G_OBJECT(row), "flat-index");
    if (fidx) {
        GPtrArray *flat = g_object_get_data(G_OBJECT(pg->list), "discog-flat");
        int index = (int)GPOINTER_TO_UINT(fidx) - 1;
        if (flat && index >= 0 && index < (int)flat->len) {
            player_set_queue_and_play(pg->player, flat, index);
        }
        return;
    }

    /* Строка-заголовок альбома: открываем альбом отдельной страницей. */
    const char *album = g_object_get_data(G_OBJECT(row), "album");
    const char *album_artist = g_object_get_data(G_OBJECT(row), "album-artist");
    if (pg->on_open_album && album && *album) {
        pg->on_open_album(album, album_artist, pg->on_open_data);
    }
}

static void discography_rebuild(DiscographyPage *pg) {
    if (!pg->list) return;
    GtkWidget *child = gtk_widget_get_first_child(pg->list);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(pg->list), child);
        child = next;
    }
    if (pg->playing_lists) g_ptr_array_set_size(pg->playing_lists, 0);

    GPtrArray *items = discog_build_items(pg->albums, pg->singles, pg->filter, pg->desc);
    /* Плоский список треков в порядке показа: очередь для запуска дискографии. */
    GPtrArray *flat = g_ptr_array_new();
    Track *cur = player_get_current_track(pg->player);
    const char *playing_uri = cur ? cur->uri : NULL;

    for (guint i = 0; i < items->len; i++) {
        DiscogItem *it = g_ptr_array_index(items, i);

        /* Каждый элемент дискографии — отдельная карточка: альбомы и синглы
         * визуально отделены друг от друга без лишних линий-разделителей. */
        GtkListBox *card = GTK_LIST_BOX(gtk_list_box_new());
        gtk_widget_add_css_class(GTK_WIDGET(card), "boxed-list");
        gtk_list_box_set_selection_mode(card, GTK_SELECTION_NONE);
        g_signal_connect(card, "row-activated", G_CALLBACK(on_discog_row_activated), pg);

        if (it->is_album) {
            gtk_list_box_append(card, create_album_header_row(it->album));

            /* Номера/названия дисков показываем у многодисковых альбомов (или
             * когда у дисков есть подзаголовки) — как на странице альбома. */
            guint max_disc = 0;
            gboolean any_subtitle = FALSE;
            for (guint j = 0; j < it->album->tracks->len; j++) {
                Track *t = g_ptr_array_index(it->album->tracks, j);
                if (t->disc_number > max_disc) max_disc = t->disc_number;
                if (t->disc_subtitle && *t->disc_subtitle) any_subtitle = TRUE;
            }
            gboolean show_discs = max_disc > 1 || any_subtitle;
            gtk_list_box_set_header_func(card, discog_track_header_func,
                                         GINT_TO_POINTER(show_discs), NULL);

            for (guint j = 0; j < it->album->tracks->len; j++) {
                Track *t = g_ptr_array_index(it->album->tracks, j);
                guint flat_index = flat->len;
                g_ptr_array_add(flat, t);
                gtk_list_box_append(card,
                                    create_discog_track_row(pg->player, t, flat_index,
                                                            playing_uri, pg->artist));
            }
        } else {
            guint flat_index = flat->len;
            g_ptr_array_add(flat, it->track);
            gtk_list_box_append(card,
                                create_discog_track_row(pg->player, it->track, flat_index,
                                                        playing_uri, pg->artist));
        }

        gtk_box_append(GTK_BOX(pg->list), GTK_WIDGET(card));
        if (pg->playing_lists) g_ptr_array_add(pg->playing_lists, card);
    }
    guint n = items->len;
    g_ptr_array_unref(items);

    g_object_set_data_full(G_OBJECT(pg->list), "discog-flat", flat,
                           (GDestroyNotify)g_ptr_array_unref);
    gtk_widget_set_visible(pg->empty_lbl, n == 0);
}

static void on_discog_filter_toggled(GtkToggleButton *btn, gpointer user_data) {
    DiscographyPage *pg = user_data;
    if (!gtk_toggle_button_get_active(btn)) return;
    pg->filter = (DiscogFilter)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "filter"));
    discography_rebuild(pg);
}

static void on_discog_sort_toggled(GtkToggleButton *btn, gpointer user_data) {
    DiscographyPage *pg = user_data;
    pg->desc = gtk_toggle_button_get_active(btn);
    gtk_image_set_from_icon_name(
        GTK_IMAGE(g_object_get_data(G_OBJECT(btn), "icon")),
        pg->desc ? "view-sort-descending-symbolic" : "view-sort-ascending-symbolic");
    gtk_widget_set_tooltip_text(GTK_WIDGET(btn),
                                pg->desc ? _("Сначала новые") : _("Сначала старые"));
    discography_rebuild(pg);
}

/* Собирает и кладёт в стек раздела страницу полной дискографии. */
static void push_discography_page(Player *player, AdwNavigationView *nav,
                                  GPtrArray *all_tracks, const char *artist,
                                  GPtrArray *albums, GPtrArray *singles,
                                  ArtistOpenAlbumFn on_open_album, gpointer on_open_data) {
    DiscographyPage *pg = g_new0(DiscographyPage, 1);
    pg->player = player;
    pg->artist = g_strdup(artist);
    pg->albums = g_ptr_array_ref(albums);
    pg->singles = g_ptr_array_ref(singles);
    pg->filter = DISCOG_FILTER_ALL;
    pg->desc = TRUE; /* по умолчанию сначала новые */
    pg->on_open_album = on_open_album;
    pg->on_open_data = on_open_data;

    /* Фильтр по типам релизов: Альбомы / EP / Синглы + «Все». */
    GtkWidget *filter_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(filter_bar, "linked");
    const char *labels[] = { _("Все"), _("Альбомы"), "EP", _("Синглы") };
    GtkToggleButton *first = NULL;
    for (int i = 0; i < 4; i++) {
        GtkWidget *btn = gtk_toggle_button_new_with_label(labels[i]);
        if (first) {
            gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(btn), first);
        } else {
            first = GTK_TOGGLE_BUTTON(btn);
        }
        if ((DiscogFilter)i == pg->filter) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), TRUE);
        g_object_set_data(G_OBJECT(btn), "filter", GINT_TO_POINTER(i));
        g_signal_connect(btn, "toggled", G_CALLBACK(on_discog_filter_toggled), pg);
        gtk_box_append(GTK_BOX(filter_bar), btn);
    }

    /* Переключатель направления сортировки по дате. */
    GtkWidget *sort_btn = gtk_toggle_button_new();
    GtkWidget *sort_icon = gtk_image_new_from_icon_name("view-sort-descending-symbolic");
    gtk_button_set_child(GTK_BUTTON(sort_btn), sort_icon);
    gtk_widget_add_css_class(sort_btn, "flat");
    gtk_widget_set_tooltip_text(sort_btn, _("Сначала новые"));
    g_object_set_data(G_OBJECT(sort_btn), "icon", sort_icon);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sort_btn), TRUE);
    g_signal_connect(sort_btn, "toggled", G_CALLBACK(on_discog_sort_toggled), pg);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(toolbar, 8);
    gtk_widget_set_margin_bottom(toolbar, 8);
    gtk_widget_set_margin_start(toolbar, 16);
    gtk_widget_set_margin_end(toolbar, 16);
    gtk_box_append(GTK_BOX(toolbar), filter_bar);
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(toolbar), spacer);
    gtk_box_append(GTK_BOX(toolbar), sort_btn);

    pg->empty_lbl = gtk_label_new(_("Нет релизов выбранного типа."));
    gtk_widget_add_css_class(pg->empty_lbl, "dim-label");
    gtk_widget_set_margin_top(pg->empty_lbl, 24);
    gtk_widget_set_halign(pg->empty_lbl, GTK_ALIGN_CENTER);
    gtk_widget_set_visible(pg->empty_lbl, FALSE);

    /* Внешний вертикальный бокс: каждый элемент дискографии — отдельная карточка
     * (см. discography_rebuild). Так альбомы и синглы чётко отделены друг от
     * друга без линий-разделителей. */
    pg->list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    pg->playing_lists = g_ptr_array_new();

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_append(GTK_BOX(content), toolbar);
    gtk_box_append(GTK_BOX(content), pg->list);
    gtk_box_append(GTK_BOX(content), pg->empty_lbl);

    GtkWidget *clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 900);
    adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 500);
    gtk_widget_set_margin_top(clamp, 12);
    gtk_widget_set_margin_bottom(clamp, 24);
    gtk_widget_set_margin_start(clamp, 16);
    gtk_widget_set_margin_end(clamp, 16);
    adw_clamp_set_child(ADW_CLAMP(clamp), content);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), clamp);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    AdwHeaderBar *hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(hb, FALSE);
    adw_toolbar_view_add_top_bar(tv, GTK_WIDGET(hb));
    adw_toolbar_view_set_content(tv, scroll);

    char *page_title = g_strdup_printf(_("Дискография · %s"), artist);
    AdwNavigationPage *page = adw_navigation_page_new(GTK_WIDGET(tv), page_title);
    g_free(page_title);

    g_object_set_data_full(G_OBJECT(page), "discography", pg, discography_page_free);
    /* Списки-карточки для подсветки играющего наполняет discography_rebuild;
     * страница владеет массивом (pg держит лишь заимствованный указатель). */
    g_object_set_data_full(G_OBJECT(page), "playing-listboxes", pg->playing_lists,
                           (GDestroyNotify)g_ptr_array_unref);
    ui_pin_tracks_reference(GTK_WIDGET(page), all_tracks);

    discography_rebuild(pg);
    adw_navigation_view_push(nav, page);
}

/* ===== страница «все треки исполнителя» ===== */

static void push_all_tracks_page(Player *player, AdwNavigationView *nav,
                                 GPtrArray *all_tracks, const char *artist,
                                 GPtrArray *artist_tracks) {
    /* Все треки, отсортированные по популярности. */
    GPtrArray *sorted = g_ptr_array_new();
    for (guint i = 0; i < artist_tracks->len; i++) {
        g_ptr_array_add(sorted, g_ptr_array_index(artist_tracks, i));
    }
    g_ptr_array_sort_with_data(sorted, compare_popular, NULL);

    TrackListConfig cfg = {
        .context = TRACK_CONTEXT_ARTIST,
        .compact = FALSE,
        .reorderable = FALSE,
        .controls = NULL,
        .on_activate = NULL,
        .on_reorder = NULL,
        .user_data = NULL,
    };
    TrackList *tl = track_list_new(player, &cfg);
    track_list_set_tracks(tl, sorted); /* список удерживает ссылку на массив */
    g_ptr_array_unref(sorted);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    AdwHeaderBar *hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(hb, FALSE);
    adw_toolbar_view_add_top_bar(tv, GTK_WIDGET(hb));
    adw_toolbar_view_set_content(tv, track_list_get_widget(tl));

    char *page_title = g_strdup_printf(_("Все треки · %s"), artist);
    AdwNavigationPage *page = adw_navigation_page_new(GTK_WIDGET(tv), page_title);
    g_free(page_title);

    ui_pin_tracks_reference(GTK_WIDGET(page), all_tracks);
    adw_navigation_view_push(nav, page);
}

/* ===== страница «все альбомы с участием» ===== */

static void push_features_page(AdwNavigationView *nav, GPtrArray *all_tracks,
                               const char *artist, GPtrArray *features,
                               ArtistOpenAlbumFn on_open_album, gpointer user_data) {
    GtkWidget *wrap = adw_wrap_box_new();
    gtk_orientable_set_orientation(GTK_ORIENTABLE(wrap), GTK_ORIENTATION_HORIZONTAL);
    adw_wrap_box_set_child_spacing(ADW_WRAP_BOX(wrap), 12);
    adw_wrap_box_set_line_spacing(ADW_WRAP_BOX(wrap), 12);
    gtk_widget_set_margin_top(wrap, 16);
    gtk_widget_set_margin_bottom(wrap, 16);
    gtk_widget_set_margin_start(wrap, 16);
    gtk_widget_set_margin_end(wrap, 16);

    for (guint i = 0; i < features->len; i++) {
        AlbumCard *ac = g_ptr_array_index(features, i);
        adw_wrap_box_append(ADW_WRAP_BOX(wrap),
                            create_album_card(ac->album, ac->album_artist, ac->cover,
                                              ac->year, on_open_album, user_data));
    }

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), wrap);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    AdwHeaderBar *hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(hb, FALSE);
    adw_toolbar_view_add_top_bar(tv, GTK_WIDGET(hb));
    adw_toolbar_view_set_content(tv, scroll);

    char *page_title = g_strdup_printf(_("С участием · %s"), artist);
    AdwNavigationPage *page = adw_navigation_page_new(GTK_WIDGET(tv), page_title);
    g_free(page_title);

    ui_pin_tracks_reference(GTK_WIDGET(page), all_tracks);
    adw_navigation_view_push(nav, page);
}

/* ===== состояние страницы исполнителя для кнопок «Показать все» ===== */

typedef struct {
    Player *player;
    AdwNavigationView *nav;
    GPtrArray *all_tracks;     /* заимствован (у страницы есть ссылка-пин) */
    GPtrArray *artist_tracks;  /* заимствован (у страницы есть ссылка) */
    GPtrArray *own_albums;     /* AlbumEntry* (владеет) */
    GPtrArray *features;       /* AlbumCard* (владеет) */
    GPtrArray *singles;        /* Track* (владеет массивом) */
    char *artist;
    ArtistOpenAlbumFn on_open_album;
    gpointer on_open_data;
} ArtistPageState;

static void artist_page_state_free(gpointer data) {
    ArtistPageState *st = data;
    g_free(st->artist);
    if (st->own_albums) g_ptr_array_unref(st->own_albums);
    if (st->features) g_ptr_array_unref(st->features);
    if (st->singles) g_ptr_array_unref(st->singles);
    g_free(st);
}

static void on_show_all_popular(GtkButton *btn, gpointer user_data) {
    (void)btn;
    ArtistPageState *st = user_data;
    push_all_tracks_page(st->player, st->nav, st->all_tracks, st->artist, st->artist_tracks);
}

static void on_show_all_discography(GtkButton *btn, gpointer user_data) {
    (void)btn;
    ArtistPageState *st = user_data;
    push_discography_page(st->player, st->nav, st->all_tracks, st->artist,
                          st->own_albums, st->singles,
                          st->on_open_album, st->on_open_data);
}

static void on_show_all_features(GtkButton *btn, gpointer user_data) {
    (void)btn;
    ArtistPageState *st = user_data;
    push_features_page(st->nav, st->all_tracks, st->artist, st->features,
                       st->on_open_album, st->on_open_data);
}

void artist_detail_page_open(AdwNavigationView *nav, Player *player,
                             GPtrArray *all_tracks, const char *artist,
                             ArtistOpenAlbumFn on_open_album, gpointer user_data) {
    if (!nav || !all_tracks || !artist || !*artist) return;

    GPtrArray *bucket = collect_artist_tracks(all_tracks, artist);
    if (bucket->len > 0) {
        AdwNavigationPage *page = artist_detail_page_create(nav, player, bucket, all_tracks,
                                                            artist, on_open_album, user_data);
        if (page) adw_navigation_view_push(nav, page);
    }
    g_ptr_array_unref(bucket);
}

AdwNavigationPage *artist_detail_page_create(AdwNavigationView *nav,
                                             Player *player,
                                             GPtrArray *artist_tracks,
                                             GPtrArray *all_tracks,
                                             const char *artist,
                                             ArtistOpenAlbumFn on_open_album,
                                             gpointer user_data) {
    if (!artist_tracks || artist_tracks->len == 0 || !artist) return NULL;

    GPtrArray *own_entries = collect_own_album_entries(artist_tracks, artist);
    GPtrArray *features = collect_albums(artist_tracks, artist, FALSE);

    /* Синглы — треки исполнителя без альбома. */
    GPtrArray *singles = g_ptr_array_new();
    for (guint i = 0; i < artist_tracks->len; i++) {
        Track *t = g_ptr_array_index(artist_tracks, i);
        if (track_is_single(t)) g_ptr_array_add(singles, t);
    }

    /* Популярное: до пяти треков по числу прослушиваний. */
    GPtrArray *popular = g_ptr_array_new();
    for (guint i = 0; i < artist_tracks->len; i++) {
        g_ptr_array_add(popular, g_ptr_array_index(artist_tracks, i));
    }
    g_ptr_array_sort_with_data(popular, compare_popular, NULL);
    if (popular->len > 5) g_ptr_array_set_size(popular, 5);

    GtkWidget *outer_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(outer_scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 900);
    adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 500);
    gtk_widget_set_margin_top(clamp, 24);
    gtk_widget_set_margin_bottom(clamp, 24);
    gtk_widget_set_margin_start(clamp, 16);
    gtk_widget_set_margin_end(clamp, 16);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 28);

    /* Шапка. */
    GtkWidget *hero = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 28);
    GtkWidget *meta = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_valign(meta, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(meta, TRUE);

    GtkWidget *kind_lbl = gtk_label_new(_("Исполнитель"));
    gtk_label_set_xalign(GTK_LABEL(kind_lbl), 0.0f);
    gtk_widget_add_css_class(kind_lbl, "dim-label");
    gtk_widget_add_css_class(kind_lbl, "caption-heading");
    gtk_box_append(GTK_BOX(meta), kind_lbl);

    GtkWidget *title_lbl = gtk_label_new(artist);
    gtk_label_set_xalign(GTK_LABEL(title_lbl), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(title_lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(title_lbl), PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(title_lbl, "title-1");
    gtk_box_append(GTK_BOX(meta), title_lbl);

    char *counts = g_strdup_printf(_("%u трек(ов) · %u альбом(ов)"),
                                   artist_tracks->len, own_entries->len);
    GtkWidget *counts_lbl = gtk_label_new(counts);
    g_free(counts);
    gtk_label_set_xalign(GTK_LABEL(counts_lbl), 0.0f);
    gtk_widget_add_css_class(counts_lbl, "dim-label");
    gtk_box_append(GTK_BOX(meta), counts_lbl);

    GtkWidget *play_btn = gtk_button_new_from_icon_name("media-playback-start-symbolic");
    gtk_widget_set_tooltip_text(play_btn, _("Воспроизвести"));
    gtk_widget_set_halign(play_btn, GTK_ALIGN_START);
    gtk_widget_add_css_class(play_btn, "suggested-action");
    gtk_widget_add_css_class(play_btn, "circular");
    g_object_set_data(G_OBJECT(play_btn), "player", player);
    g_object_set_data(G_OBJECT(play_btn), "tracks", artist_tracks);
    g_signal_connect(play_btn, "clicked", G_CALLBACK(on_play_all_clicked), NULL);

    /* «Воспроизвести» и «сердце» (пометка любимого исполнителя) в одном ряду. */
    GtkWidget *actions_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions_row, GTK_ALIGN_START);
    gtk_widget_set_margin_top(actions_row, 12);
    gtk_box_append(GTK_BOX(actions_row), play_btn);

    GtkWidget *heart_btn = favorite_artist_button_new(artist);
    gtk_widget_add_css_class(heart_btn, "circular");
    gtk_widget_set_valign(heart_btn, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(actions_row), heart_btn);

    gtk_box_append(GTK_BOX(meta), actions_row);

    gtk_box_append(GTK_BOX(hero), meta);
    gtk_box_append(GTK_BOX(hero), create_round_cover_box(best_artist_cover(artist_tracks, artist),
                                                         HERO_COVER_SIZE));
    gtk_box_append(GTK_BOX(vbox), hero);

    /* Списки, в которых обновляется подсветка играющего трека. */
    GPtrArray *playing_lists = g_ptr_array_new(); /* заимствованные GtkListBox* */

    /* Состояние для кнопок «Показать все»: владеет массивами и живёт с page. */
    ArtistPageState *st = g_new0(ArtistPageState, 1);
    st->player = player;
    st->nav = nav;
    st->all_tracks = all_tracks ? all_tracks : artist_tracks;
    st->artist_tracks = artist_tracks;
    st->own_albums = own_entries;
    st->features = features;
    st->singles = singles;
    st->artist = g_strdup(artist);
    st->on_open_album = on_open_album;
    st->on_open_data = user_data;

    Track *cur = player_get_current_track(player);
    const char *playing_uri = cur ? cur->uri : NULL;

    /* Популярное. Клик по треку запускает весь список треков исполнителя,
     * отсортированный по популярности (а не только видимую пятёрку). */
    GPtrArray *popular_all = g_ptr_array_new();
    for (guint i = 0; i < artist_tracks->len; i++) {
        g_ptr_array_add(popular_all, g_ptr_array_index(artist_tracks, i));
    }
    g_ptr_array_sort_with_data(popular_all, compare_popular, NULL);

    GtkWidget *pop_showall = NULL;
    gtk_box_append(GTK_BOX(vbox), build_section_header(_("Популярное"), &pop_showall));
    g_signal_connect(pop_showall, "clicked", G_CALLBACK(on_show_all_popular), st);

    GtkListBox *pop_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(pop_list), "boxed-list");
    gtk_list_box_set_selection_mode(pop_list, GTK_SELECTION_NONE);
    g_object_set_data_full(G_OBJECT(pop_list), "context-tracks", popular_all,
                           (GDestroyNotify)g_ptr_array_unref);
    g_signal_connect(pop_list, "row-activated", G_CALLBACK(on_popular_activated), player);
    for (guint i = 0; i < popular->len; i++) {
        Track *t = g_ptr_array_index(popular, i);
        int pop_index = index_of_track(popular_all, t);
        if (pop_index < 0) continue;
        gtk_list_box_append(pop_list,
                            create_popular_row(player, t, i + 1, (guint)pop_index, playing_uri));
    }
    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(pop_list));
    g_ptr_array_add(playing_lists, pop_list);

    /* Дискография: четыре новейших альбома (включая EP). Полный список — на
     * отдельной странице по кнопке «Показать все». */
    if (own_entries->len > 0) {
        GtkWidget *disc_showall = NULL;
        gtk_box_append(GTK_BOX(vbox), build_section_header(_("Дискография"), &disc_showall));
        g_signal_connect(disc_showall, "clicked", G_CALLBACK(on_show_all_discography), st);

        GPtrArray *newest = g_ptr_array_new();
        for (guint i = 0; i < own_entries->len; i++) {
            g_ptr_array_add(newest, g_ptr_array_index(own_entries, i));
        }
        g_ptr_array_sort_with_data(newest, cmp_album_entry_date, GINT_TO_POINTER(TRUE));
        if (newest->len > 4) g_ptr_array_set_size(newest, 4);

        GtkListBox *disc_list = GTK_LIST_BOX(gtk_list_box_new());
        gtk_widget_add_css_class(GTK_WIDGET(disc_list), "boxed-list");
        gtk_list_box_set_selection_mode(disc_list, GTK_SELECTION_NONE);
        g_signal_connect(disc_list, "row-activated", G_CALLBACK(on_album_row_activated), NULL);
        for (guint i = 0; i < newest->len; i++) {
            GtkWidget *r = create_album_entry_row(g_ptr_array_index(newest, i));
            g_object_set_data(G_OBJECT(r), "open-fn", (gpointer)on_open_album);
            g_object_set_data(G_OBJECT(r), "open-data", user_data);
            gtk_list_box_append(disc_list, r);
        }
        g_ptr_array_unref(newest);
        gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(disc_list));
    }

    /* С участием: альбомы других исполнителей, где он указан артистом трека. */
    if (features->len > 0) {
        GtkWidget *row = NULL;
        GtkWidget *feat_showall = NULL;
        GtkWidget *section = shelf_new(_("С участием"), &row, &feat_showall);
        g_signal_connect(feat_showall, "clicked", G_CALLBACK(on_show_all_features), st);
        for (guint i = 0; i < features->len; i++) {
            AlbumCard *ac = g_ptr_array_index(features, i);
            gtk_box_append(GTK_BOX(row),
                           create_album_card(ac->album, ac->album_artist, ac->cover, ac->year, on_open_album, user_data));
        }
        gtk_box_append(GTK_BOX(vbox), section);
    }

    adw_clamp_set_child(ADW_CLAMP(clamp), vbox);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(outer_scroll), clamp);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    AdwHeaderBar *hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(hb, FALSE);
    adw_toolbar_view_add_top_bar(tv, GTK_WIDGET(hb));
    adw_toolbar_view_set_content(tv, outer_scroll);

    /* Цветной градиент из обложки исполнителя — тот же приём, что и на странице
     * альбома (см. color_page_wrap). */
    GtkWidget *page_overlay = color_page_wrap(
        GTK_WIDGET(tv),
        gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(outer_scroll)),
        best_artist_cover(artist_tracks, artist));

    AdwNavigationPage *page = adw_navigation_page_new(page_overlay, artist);

    /* Держим исходные массивы, пока жива страница: строки ссылаются на Track*. */
    ui_pin_tracks_reference(GTK_WIDGET(page),
                            all_tracks ? all_tracks : artist_tracks);
    /* Корзина треков исполнителя принадлежит индексу artists_view и живёт до
     * пересканирования; страница держит собственную ссылку, чтобы «Популярное»
     * не осталось с висячим указателем после пересканирования. */
    g_object_set_data_full(G_OBJECT(page), "artist-tracks",
                           g_ptr_array_ref(artist_tracks), (GDestroyNotify)g_ptr_array_unref);
    g_object_set_data_full(G_OBJECT(page), "playing-listboxes",
                           playing_lists, (GDestroyNotify)g_ptr_array_unref);
    /* Состояние кнопок «Показать все» владеет дискографией, участиями и синглами. */
    g_object_set_data_full(G_OBJECT(page), "artist-page-state",
                           st, artist_page_state_free);

    g_ptr_array_unref(popular);
    return page;
}
