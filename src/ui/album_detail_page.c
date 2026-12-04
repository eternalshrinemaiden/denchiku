#include "album_detail_page.h"
#include "track.h"
#include "ui_helpers.h"

#include <glib/gi18n.h>

/* ===== навигация из страницы альбома =====
 * Клик по имени исполнителя и по карточкам «другие альбомы» открывает новую
 * страницу. Обработчики регистрирует окно: страницы исполнителей и альбомов
 * живут в разделах, а сама страница альбома раздел не знает. */
static AlbumOpenAlbumFn open_album_cb;
static gpointer open_album_data;

static AlbumOpenArtistFn open_artist_cb;
static gpointer open_artist_data;

static AlbumOpenGenreFn open_genre_cb;
static gpointer open_genre_data;

static AlbumEditTagsFn edit_tags_cb;
static gpointer edit_tags_data;

void album_detail_page_set_open_album_cb(AlbumOpenAlbumFn cb, gpointer user_data) {
    open_album_cb = cb;
    open_album_data = user_data;
}

void album_detail_page_set_open_artist_cb(AlbumOpenArtistFn cb, gpointer user_data) {
    open_artist_cb = cb;
    open_artist_data = user_data;
}

void album_detail_page_set_open_genre_cb(AlbumOpenGenreFn cb, gpointer user_data) {
    open_genre_cb = cb;
    open_genre_data = user_data;
}

void album_detail_page_set_edit_tags_cb(AlbumEditTagsFn cb, gpointer user_data) {
    edit_tags_cb = cb;
    edit_tags_data = user_data;
}

/* Префикс внутренней ссылки на исполнителя: клик по такому href не открывает
 * внешний URI, а переходит на страницу исполнителя. */
#define ARTIST_HREF_PREFIX "denchiku-artist:"

static gboolean on_artist_link_activated(GtkLabel *label, const char *uri,
                                         gpointer user_data) {
    (void)label;
    (void)user_data;
    if (open_artist_cb && g_str_has_prefix(uri, ARTIST_HREF_PREFIX)) {
        const char *artist = uri + strlen(ARTIST_HREF_PREFIX);
        if (*artist) open_artist_cb(artist, open_artist_data);
    }
    /* TRUE — не открывать внешнюю ссылку. */
    return TRUE;
}

/* Разметка строки исполнителей шапки: каждый исполнитель (с учётом разбиения из
 * настроек) — отдельная ссылка. Возвращает NULL, если исполнителей нет. */
static char *build_artist_markup(const char *album_artist) {
    char **names = track_split_artists(album_artist);
    if (!names) return NULL;

    GString *s = g_string_new(NULL);
    for (guint i = 0; names[i] != NULL; i++) {
        if (i > 0) g_string_append(s, ", ");
        char *link = g_markup_printf_escaped(
            "<a href=\"" ARTIST_HREF_PREFIX "%s\">%s</a>", names[i], names[i]);
        g_string_append(s, link);
        g_free(link);
    }
    g_strfreev(names);

    if (s->len == 0) {
        g_string_free(s, TRUE);
        return NULL;
    }
    return g_string_free(s, FALSE);
}

/* ===== Цветной фон страницы: градиент от доминирующего цвета обложки к
 * прозрачному сверху вниз ===== */

#define TYPE_ALBUM_BACKDROP (album_backdrop_get_type())
G_DECLARE_FINAL_TYPE(AlbumBackdrop, album_backdrop, MC, ALBUM_BACKDROP, GtkWidget)

struct _AlbumBackdrop {
    GtkWidget parent_instance;
    GdkRGBA color;
    gboolean has_color;
    /* Смещение прокрутки содержимого: сдвигает градиент вверх ровно на столько,
     * на сколько прокручен список. Так цветной фон «приклеен» к содержимому и не
     * залипает на месте, пока страница прокручивается. */
    double scroll_offset;
    /* Слабая ссылка на AdwToolbarView: по ней берём высоту шапки, чтобы залить
     * её постоянным цветом и не дать градиенту просвечивать в заголовке. */
    GtkWidget *toolbar_view;
};

G_DEFINE_FINAL_TYPE(AlbumBackdrop, album_backdrop, GTK_TYPE_WIDGET)

/* Фон страницы должен быть заметным, но не «грязным». В тёмной теме тёмный
 * насыщенный цвет поверх тёмного читается как глубокий оттенок обложки. В
 * светлой теме тот же цвет поверх белого даёт мыльный серый, поэтому осветляем
 * его до пастельного тона с сохранением оттенка (HUE) и слегка приглушаем
 * насыщенность, чтобы насыщенные обложки не давали ядовитый фон. */
#define BACKDROP_TOP_ALPHA       0.55f
#define BACKDROP_TOP_ALPHA_LIGHT 0.50f
#define BACKDROP_LIGHT_VALUE     0.88f
#define BACKDROP_LIGHT_MIN_SAT   0.30f
#define BACKDROP_LIGHT_MAX_SAT   0.45f

static void album_backdrop_snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
    AlbumBackdrop *self = MC_ALBUM_BACKDROP(widget);
    if (!self->has_color) return;

    int width = gtk_widget_get_width(widget);
    int height = gtk_widget_get_height(widget);
    if (width <= 0 || height <= 0) return;

    /* Тему читаем при каждой отрисовке: при смене темы GTK перерисовывает фон, и
     * цвет подстраивается без пересоздания страницы. */
    gboolean dark = adw_style_manager_get_dark(adw_style_manager_get_default());

    GdkRGBA top = self->color;
    if (dark) {
        top.alpha = BACKDROP_TOP_ALPHA;
    } else {
        float h = 0, s = 0, v = 0;
        gtk_rgb_to_hsv(top.red, top.green, top.blue, &h, &s, &v);
        /* Пастель: светлое значение и умеренная насыщенность. Цветной обложке
         * даём минимум насыщенности, чтобы оттенок читался, но ограничиваем
         * сверху; серую обложку не «расцвечиваем» случайным HUE. */
        if (s > 0.10f && s < BACKDROP_LIGHT_MIN_SAT) s = BACKDROP_LIGHT_MIN_SAT;
        s = MIN(s, BACKDROP_LIGHT_MAX_SAT);
        v = BACKDROP_LIGHT_VALUE;
        gtk_hsv_to_rgb(h, s, v, &top.red, &top.green, &top.blue);
        top.alpha = BACKDROP_TOP_ALPHA_LIGHT;
    }

    GdkRGBA bottom = top;
    bottom.alpha = 0.0f;

    /* Высота шапки: её заливаем постоянным первым цветом градиента, чтобы
     * заголовок не менял оттенок при прокрутке. */
    int header_h = 0;
    if (self->toolbar_view) {
        header_h = adw_toolbar_view_get_top_bar_height(ADW_TOOLBAR_VIEW(self->toolbar_view));
        header_h = CLAMP(header_h, 0, height);
    }

    /* Однотонная заливка заголовка. Рисуется напрямую по фону страницы тем же
     * цветом, что и первый стоп градиента, поэтому в покое стык не заметен. */
    if (header_h > 0) {
        graphene_rect_t hrect = GRAPHENE_RECT_INIT(0, 0, width, header_h);
        gtk_snapshot_append_color(snapshot, &top, &hrect);
    }

    /* Градиент — только ниже шапки, привязанный к содержимому (сдвиг на
     * scroll_offset). Шапку исключаем клипом, иначе градиент наложился бы на её
     * однотонную заливку и затемнил заголовок. */
    if (height - header_h > 0) {
        graphene_rect_t content = GRAPHENE_RECT_INIT(0, header_h, width, height - header_h);
        gtk_snapshot_push_clip(snapshot, &content);

        graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, width, height);
        graphene_point_t start = GRAPHENE_POINT_INIT(0, header_h - self->scroll_offset);
        graphene_point_t end = GRAPHENE_POINT_INIT(0, height - self->scroll_offset);

        GskColorStop stops[2] = {
            { 0.0, top },
            { 1.0, bottom },
        };
        gtk_snapshot_append_linear_gradient(snapshot, &bounds, &start, &end, stops, 2);
        gtk_snapshot_pop(snapshot);
    }
}

static void album_backdrop_dispose(GObject *object) {
    AlbumBackdrop *self = MC_ALBUM_BACKDROP(object);
    if (self->toolbar_view) {
        g_object_remove_weak_pointer(G_OBJECT(self->toolbar_view),
                                     (gpointer *)&self->toolbar_view);
        self->toolbar_view = NULL;
    }
    G_OBJECT_CLASS(album_backdrop_parent_class)->dispose(object);
}

static void album_backdrop_class_init(AlbumBackdropClass *klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = album_backdrop_snapshot;
    G_OBJECT_CLASS(klass)->dispose = album_backdrop_dispose;
}

static void album_backdrop_init(AlbumBackdrop *self) {
    self->has_color = FALSE;
    self->scroll_offset = 0.0;
    gtk_widget_set_hexpand(GTK_WIDGET(self), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(self), TRUE);
}

static GtkWidget *album_backdrop_new(void) {
    return g_object_new(TYPE_ALBUM_BACKDROP, NULL);
}

static void album_backdrop_set_color(AlbumBackdrop *self, const GdkRGBA *color) {
    self->color = *color;
    self->has_color = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(self));
}

/* Прокрутка содержимого сдвигает градиент: он остаётся привязанным к трекам, а
 * не к окну. */
static void on_backdrop_scroll(GtkAdjustment *adj, gpointer user_data) {
    AlbumBackdrop *self = MC_ALBUM_BACKDROP(user_data);
    self->scroll_offset = gtk_adjustment_get_value(adj);
    gtk_widget_queue_draw(GTK_WIDGET(self));
}

/* Светлая тема: держим класс на странице включённым, тёмная — выключенным. Тему
 * берём из AdwStyleManager, а не из CSS media-запроса: GTK определяет
 * prefers-color-scheme по системной схеме, и она может не совпадать с темой
 * приложения (тогда светлый override применялся бы и в тёмной теме). */
static void on_style_manager_dark_changed(AdwStyleManager *sm, GParamSpec *pspec,
                                          gpointer user_data) {
    (void)pspec;
    GtkWidget *page = user_data;
    if (adw_style_manager_get_dark(sm))
        gtk_widget_remove_css_class(page, "color-light");
    else
        gtk_widget_add_css_class(page, "color-light");
}

/* Заголовок страницы (шапка с кнопкой «назад» и названием) по умолчанию
 * непрозрачный и перекрывал бы фон. Делаем его (и контейнер AdwToolbarView)
 * прозрачными, чтобы градиент доходил до самого верху. Списки треков оставляем
 * карточками boxed-list — так строки читаются отдельно от цветного фона. */
static void ensure_color_page_css(void) {
    static gboolean loaded = FALSE;
    if (loaded) return;
    loaded = TRUE;

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css,
        ".color-page headerbar {"
        "  background: none;"
        "  box-shadow: none;"
        "}"
        ".color-page toolbarview {"
        "  background: none;"
        "}"
        /* В тёмной теме карточка списка полупрозрачная (@card_bg_color = 8%
         * белого), поэтому градиент сквозь неё виден. В светлой теме
         * @card_bg_color — плотный белый, который полностью скрывал градиент;
         * класс color-light (вешается из кода по AdwStyleManager) делает фон
         * карточки полупрозрачным, чтобы строки лежали на осветлённом градиенте. */
        ".color-page.color-light list.boxed-list {"
        "  background-color: color-mix(in srgb, #ffffff 30%, transparent);"
        "}"
        ".album-genre {"
        "  padding: 2px 10px;"
        "  min-height: 0;"
        "  min-width: 0;"
        "  border-radius: 999px;"
        "  background: color-mix(in srgb, currentColor 10%, transparent);"
        "}"
        /* Тень обложки шапки: отделяет её от цветного градиента фона. Тень
         * рисуется по внешнему контуру карточки и не обрезается overflow:hidden
         * (тот клипует только детей). */
        ".album-cover-shadow {"
        "  box-shadow: 0 8px 24px rgba(0, 0, 0, 0.35);"
        "}");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                               GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
}

/* Общий градиентный фон страницы (см. album_detail_page.h). */
GtkWidget *color_page_wrap(GtkWidget *toolbar_view, GtkAdjustment *vadj,
                           const char *cover_path) {
    GtkWidget *backdrop = album_backdrop_new();
    GdkRGBA accent;
    if (cover_path && *cover_path && ui_cover_dominant_color(cover_path, &accent)) {
        album_backdrop_set_color(MC_ALBUM_BACKDROP(backdrop), &accent);
    }
    /* Слабая ссылка на тулбар: по ней фон берёт высоту шапки, чтобы залить её
     * постоянным цветом. */
    MC_ALBUM_BACKDROP(backdrop)->toolbar_view = toolbar_view;
    g_object_add_weak_pointer(G_OBJECT(toolbar_view),
                              (gpointer *)&MC_ALBUM_BACKDROP(backdrop)->toolbar_view);
    /* Градиент сдвигается вместе с содержимым: прокрутка тянет цветной фон за
     * собой, а не оставляет его неподвижным фоном окна. */
    if (vadj)
        g_signal_connect(vadj, "value-changed", G_CALLBACK(on_backdrop_scroll), backdrop);

    GtkWidget *page_overlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(page_overlay), backdrop);
    gtk_widget_set_hexpand(toolbar_view, TRUE);
    gtk_widget_set_vexpand(toolbar_view, TRUE);
    gtk_widget_set_halign(toolbar_view, GTK_ALIGN_FILL);
    gtk_widget_set_valign(toolbar_view, GTK_ALIGN_FILL);
    gtk_overlay_add_overlay(GTK_OVERLAY(page_overlay), toolbar_view);
    gtk_widget_add_css_class(page_overlay, "color-page");

    /* Светлый режим помечаем классом; тему берём из AdwStyleManager и следим за
     * переключением, пока жива страница (g_signal_connect_object сам отключит
     * обработчик при её уничтожении). */
    AdwStyleManager *sm = adw_style_manager_get_default();
    if (!adw_style_manager_get_dark(sm)) {
        gtk_widget_add_css_class(page_overlay, "color-light");
    }
    g_signal_connect_object(sm, "notify::dark",
                            G_CALLBACK(on_style_manager_dark_changed), page_overlay, 0);
    ensure_color_page_css();
    return page_overlay;
}

/* Подставляет число в уже выбранную форму существительного: форму даёт
 * ngettext() в точке вызова, чтобы xgettext видел обе строки (единственное и
 * множественное) и переводы содержали правильные числовые формы. */
static char *format_amount(guint n, const char *fmt) {
    return g_strdup_printf(fmt, n);
}

/* Суммарная длительность альбома парой крупнейших единиц: «X дней, Y часов»,
 * «X часов, Y минут», «X минут, Y секунд» или «X секунд». */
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

typedef struct {
    GtkWidget *hero_box;
    GtkWidget *meta_box;
    GtkWidget *cover_box;
    GtkWidget *info_row;   /* строка «дата релиза · суммарная длительность» */
    GtkWidget *title_lbl;
    GtkWidget *artist_lbl;
    GtkWidget *genre_box;
    GtkWidget *play_btn;
    gboolean is_narrow;
    guint layout_idle_id;
} AlbumHeroLayout;

static void on_play_all_clicked(GtkButton *btn, gpointer user_data) {
    Player *player = user_data;
    GPtrArray *tracks = g_object_get_data(G_OBJECT(btn), "album-tracks");
    if (tracks && tracks->len > 0) {
        player_set_queue_and_play(player, tracks, 0);
    }
}

/* Пункт «Редактировать теги» контекстного меню шапки: правка тегов всех треков
 * альбома. Массив треков берём из данных кнопки-меню. */
static void on_edit_tags_action(GSimpleAction *action, GVariant *param, gpointer user_data) {
    (void)action; (void)param;
    GPtrArray *tracks = g_object_get_data(G_OBJECT(user_data), "album-tracks");
    if (edit_tags_cb && tracks && tracks->len > 0) {
        edit_tags_cb(tracks, edit_tags_data);
    }
}

static void on_album_track_activated(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    Player *player = user_data;
    GPtrArray *tracks = g_object_get_data(G_OBJECT(box), "context-tracks");
    if (!tracks) return;

    /* Индекс берём с самой строки, а не через gtk_list_box_row_get_index: между
     * треками вставлены заголовки дисков, которые сдвигают нумерацию строк. */
    gpointer idx = g_object_get_data(G_OBJECT(row), "context-index");
    if (!idx) return;
    int index = (int)GPOINTER_TO_UINT(idx) - 1;
    if (index < 0 || index >= (int)tracks->len) return;

    player_set_queue_and_play(player, tracks, index);
}

/* Контейнер обложки на странице альбома. Пропорцию держит GtkAspectFrame в
 * режиме obey_child: карточка повторяет пропорции самой обложки (неквадратные
 * обложки остаются неквадратными, квадратные — квадратными). Фон-«карточка»
 * лежит на ребёнке aspect-рамки, поэтому тоже повторяет её пропорции. */
static GtkWidget *create_fixed_cover_box(const char *cover_path) {
    const int box_size = 320;

    GtkWidget *aspect = gtk_aspect_frame_new(0.5f, 0.5f, 1.0f, TRUE);
    /* Минимум задаёт картинка (см. ниже): большая сторона = box_size. Строка
     * шапки — горизонтальный GtkBox и при длинном названии ужимает колонку
     * обложки; без минимума обложка сжималась до нуля. */
    gtk_widget_set_halign(aspect, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(aspect, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(aspect, FALSE);
    gtk_widget_set_vexpand(aspect, FALSE);

    /* Фон-«карточка»: aspect-рамка выделяет его ребёнку область с пропорциями
     * обложки, а overflow:hidden обрезает картинку по скруглённым углам. */
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_overflow(card, GTK_OVERFLOW_HIDDEN);
    gtk_widget_add_css_class(card, "card");
    gtk_widget_add_css_class(card, "album-cover-shadow");
    gtk_aspect_frame_set_child(GTK_ASPECT_FRAME(aspect), card);

    /* Обложку декодируем до box_size с сохранением пропорций: натуральный размер
     * картинки задаёт пропорцию кадра. Минимум задаём так, чтобы большая сторона
     * была ровно box_size: иначе строка шапки ужимает обложку (вплоть до нуля на
     * узком окне), и она выглядит мелкой/пропадает. */
    GdkTexture *tex = cover_path ? ui_create_cover_texture(cover_path, box_size) : NULL;
    if (tex) {
        int tw = gdk_texture_get_width(tex);
        int th = gdk_texture_get_height(tex);

        GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
        g_object_unref(tex);

        gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
        gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
        gtk_widget_set_hexpand(pic, TRUE);
        gtk_widget_set_vexpand(pic, TRUE);

        if (tw > 0 && th > 0) {
            if (tw >= th) {
                gtk_widget_set_size_request(pic, box_size,
                                            MAX(1, (int)((gint64)box_size * th / tw)));
            } else {
                gtk_widget_set_size_request(pic,
                                            MAX(1, (int)((gint64)box_size * tw / th)),
                                            box_size);
            }
        }

        gtk_box_append(GTK_BOX(card), pic);
        return aspect;
    }

    /* Без обложки пропорцию задать нечем — держим квадрат box_size с иконкой. */
    gtk_widget_set_size_request(aspect, box_size, box_size);
    GtkWidget *icon = gtk_image_new_from_icon_name("media-optical-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 96);
    gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand(icon, TRUE);
    gtk_widget_add_css_class(icon, "dim-label");
    gtk_box_append(GTK_BOX(card), icon);

    return aspect;
}

static void apply_hero_layout(AlbumHeroLayout *hl, gboolean narrow) {
    if (!hl || narrow == hl->is_narrow) return;
    hl->is_narrow = narrow;

    GtkAlign align = narrow ? GTK_ALIGN_CENTER : GTK_ALIGN_START;
    float xalign = narrow ? 0.5f : 0.0f;
    GtkJustification justify = narrow ? GTK_JUSTIFY_CENTER : GTK_JUSTIFY_LEFT;

    if (narrow) {
        gtk_orientable_set_orientation(GTK_ORIENTABLE(hl->hero_box), GTK_ORIENTATION_VERTICAL);
        gtk_box_set_spacing(GTK_BOX(hl->hero_box), 16);
        /* Сверху обложка, снизу данные */
        gtk_box_reorder_child_after(GTK_BOX(hl->hero_box), hl->meta_box, hl->cover_box);
        gtk_widget_set_halign(hl->meta_box, GTK_ALIGN_CENTER);
    } else {
        gtk_orientable_set_orientation(GTK_ORIENTABLE(hl->hero_box), GTK_ORIENTATION_HORIZONTAL);
        gtk_box_set_spacing(GTK_BOX(hl->hero_box), 28);
        /* Слева данные, справа обложка */
        gtk_box_reorder_child_after(GTK_BOX(hl->hero_box), hl->cover_box, hl->meta_box);
        gtk_widget_set_halign(hl->meta_box, GTK_ALIGN_FILL);
    }

    if (hl->info_row) gtk_widget_set_halign(hl->info_row, align);

    gtk_label_set_xalign(GTK_LABEL(hl->title_lbl), xalign);
    gtk_label_set_justify(GTK_LABEL(hl->title_lbl), justify);
    gtk_widget_set_halign(hl->title_lbl, align);

    gtk_label_set_xalign(GTK_LABEL(hl->artist_lbl), xalign);
    gtk_label_set_justify(GTK_LABEL(hl->artist_lbl), justify);
    gtk_widget_set_halign(hl->artist_lbl, align);

    if (hl->genre_box) gtk_widget_set_halign(hl->genre_box, align);

    gtk_widget_set_halign(hl->play_btn, align);
}

/* Ориентацией шапки управляет обёртка ниже: в момент раскладки она смотрит на
 * ширину окна и переключает шапку между горизонтальной и вертикальной. */

/* Ширина окна, ниже которой шапка складывается в столбик (обложка сверху). */
#define HERO_NARROW_WIDTH 820

#define DENCHIKU_TYPE_HERO_HOLDER (denchiku_hero_holder_get_type())
G_DECLARE_FINAL_TYPE(DenchikuHeroHolder, denchiku_hero_holder, DENCHIKU, HERO_HOLDER, GtkWidget)

struct _DenchikuHeroHolder {
    GtkWidget parent_instance;
    GtkWidget *child;
    AlbumHeroLayout *hl;
};

G_DEFINE_FINAL_TYPE(DenchikuHeroHolder, denchiku_hero_holder, GTK_TYPE_WIDGET)

/* В GTK4 нет сигнала о ресайзе окна, поэтому раскладку переключаем прямо в
 * allocate — он вызывается только при реальном изменении размера, без опроса
 * кадров. */
static void denchiku_hero_holder_measure(GtkWidget *widget, GtkOrientation orientation,
                                      int for_size, int *minimum, int *natural,
                                      int *minimum_baseline, int *natural_baseline) {
    DenchikuHeroHolder *self = DENCHIKU_HERO_HOLDER(widget);
    if (self->child) {
        gtk_widget_measure(self->child, orientation, for_size,
                           minimum, natural, minimum_baseline, natural_baseline);
    } else {
        if (minimum) *minimum = 0;
        if (natural) *natural = 0;
    }
}

/* Менять ориентацию/порядок нельзя прямо в allocate: вызванный оттуда
 * gtk_widget_queue_resize() GTK молча игнорирует, и шапка осталась бы
 * выделенной по размерам прежней ориентации. Поэтому переключаем раскладку
 * отложенно (в idle), когда раскладка уже завершена. */
static gboolean hero_apply_idle(gpointer data) {
    AlbumHeroLayout *hl = data;
    hl->layout_idle_id = 0;
    GtkRoot *root = gtk_widget_get_root(hl->hero_box);
    int avail = (root && GTK_IS_WINDOW(root)) ? gtk_widget_get_width(GTK_WIDGET(root)) : 0;
    if (avail > 0) apply_hero_layout(hl, avail < HERO_NARROW_WIDTH);
    return G_SOURCE_REMOVE;
}

static void hero_layout_free(gpointer data) {
    AlbumHeroLayout *hl = data;
    if (hl->layout_idle_id) g_source_remove(hl->layout_idle_id);
    g_free(hl);
}

static void denchiku_hero_holder_allocate(GtkWidget *widget, int width, int height, int baseline) {
    DenchikuHeroHolder *self = DENCHIKU_HERO_HOLDER(widget);
    if (!self->child) return;
    /* Решение принимаем по ширине окна: страница альбома лежит в GtkScrolledWindow
     * с горизонтальной политикой NEVER, который выдаёт содержимому его
     * минимальную ширину, поэтому по собственной ширине шапка «залипала» бы в
     * горизонтальном виде. */
    GtkRoot *root = gtk_widget_get_root(widget);
    int avail = (root && GTK_IS_WINDOW(root)) ? gtk_widget_get_width(GTK_WIDGET(root)) : 0;
    if (avail > 0) {
        gboolean narrow = avail < HERO_NARROW_WIDTH;
        if (narrow != self->hl->is_narrow && self->hl->layout_idle_id == 0) {
            self->hl->layout_idle_id = g_idle_add(hero_apply_idle, self->hl);
        }
    }
    gtk_widget_allocate(self->child, width, height, baseline, NULL);
}

static void denchiku_hero_holder_dispose(GObject *object) {
    DenchikuHeroHolder *self = DENCHIKU_HERO_HOLDER(object);
    g_clear_pointer(&self->child, gtk_widget_unparent);
    G_OBJECT_CLASS(denchiku_hero_holder_parent_class)->dispose(object);
}

static void denchiku_hero_holder_class_init(DenchikuHeroHolderClass *klass) {
    G_OBJECT_CLASS(klass)->dispose = denchiku_hero_holder_dispose;
}

static void denchiku_hero_holder_init(DenchikuHeroHolder *self) {
    self->child = NULL;
    self->hl = NULL;
    GtkLayoutManager *layout = gtk_custom_layout_new(NULL,
        denchiku_hero_holder_measure, denchiku_hero_holder_allocate);
    gtk_widget_set_layout_manager(GTK_WIDGET(self), layout);
}

static GtkWidget *denchiku_hero_holder_new(AlbumHeroLayout *hl) {
    DenchikuHeroHolder *holder = g_object_new(DENCHIKU_TYPE_HERO_HOLDER, NULL);
    holder->hl = hl;
    holder->child = hl->hero_box;
    gtk_widget_set_parent(hl->hero_box, GTK_WIDGET(holder));
    return GTK_WIDGET(holder);
}

/* Прозрачный разделитель перед группой треков одного диска. Это не строка
 * списка (list.boxed-list стилизует только row), поэтому фон остаётся фоном
 * карточки, а разделитель читается как подпись секции, а не как узкий трек. */
static GtkWidget *create_disc_separator(guint disc, const char *subtitle) {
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
 * отдельную строку списка, поэтому нумерация строк не сдвигается. Показываем
 * только у многодисковых альбомов (или если у дисков есть подзаголовки). */
static void album_track_header_func(GtkListBoxRow *row, GtkListBoxRow *before, gpointer user_data) {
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

    gtk_list_box_row_set_header(row, create_disc_separator(t->disc_number, t->disc_subtitle));
}

static GtkWidget *create_album_track_row(Player *player, Track *t, const char *playing_uri,
                                         guint index) {
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), t->title ? t->title : _("Без названия"));
    adw_action_row_set_title_lines(row, 2);

    if (t->artist && g_strcmp0(t->artist, t->album_artist) != 0) {
        adw_action_row_set_subtitle(row, t->artist);
        adw_action_row_set_subtitle_lines(row, 1);
    }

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

    /* Длительность трека справа от строки. */
    char *dur_str = ui_format_duration(t->duration);
    GtkWidget *dur_lbl = gtk_label_new(dur_str);
    g_free(dur_str);
    gtk_label_set_xalign(GTK_LABEL(dur_lbl), 1.0);
    gtk_widget_add_css_class(dur_lbl, "dim-label");
    gtk_widget_add_css_class(dur_lbl, "numeric");
    adw_action_row_add_suffix(row, dur_lbl);

    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    g_object_set_data(G_OBJECT(row), "track", t);
    /* Индекс в массиве треков (значение — индекс + 1, чтобы 0 значило «нет»). */
    g_object_set_data(G_OBJECT(row), "context-index", GUINT_TO_POINTER(index + 1));

    if (playing_uri && g_strcmp0(t->uri, playing_uri) == 0) {
        ui_set_row_playing(row, TRUE);
    }

    track_menu_attach(GTK_WIDGET(row), t, TRACK_CONTEXT_ALBUM, player);

    return GTK_WIDGET(row);
}

/* ===== секции «другие альбомы» ===== */

#define OTHER_CARD_COVER_SIZE 120

/* Описание альбома для карточки в секции. */
typedef struct {
    char *album;
    char *album_artist;
    char *cover;
    guint year;
} OtherAlbum;

static void other_album_free(gpointer data) {
    OtherAlbum *oa = data;
    g_free(oa->album);
    g_free(oa->album_artist);
    g_free(oa->cover);
    g_free(oa);
}

static void on_other_album_clicked(GtkButton *btn, gpointer user_data) {
    (void)user_data;
    const char *album = g_object_get_data(G_OBJECT(btn), "album");
    const char *album_artist = g_object_get_data(G_OBJECT(btn), "album-artist");
    if (open_album_cb && album && *album) {
        open_album_cb(album, album_artist, open_album_data);
    }
}

static GtkWidget *create_other_album_card(OtherAlbum *oa) {
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "flat");
    gtk_widget_set_valign(btn, GTK_ALIGN_START);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(box, OTHER_CARD_COVER_SIZE + 12, -1);
    gtk_box_append(GTK_BOX(box), ui_create_cover_widget(oa->cover, OTHER_CARD_COVER_SIZE));

    GtkWidget *title = gtk_label_new(oa->album ? oa->album : "");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(title), (OTHER_CARD_COVER_SIZE + 12) / 8);
    gtk_box_append(GTK_BOX(box), title);

    if (oa->year > 0) {
        char *ys = g_strdup_printf("%u", oa->year);
        GtkWidget *year_lbl = gtk_label_new(ys);
        g_free(ys);
        gtk_label_set_xalign(GTK_LABEL(year_lbl), 0.0f);
        gtk_widget_add_css_class(year_lbl, "dim-label");
        gtk_widget_add_css_class(year_lbl, "caption");
        gtk_box_append(GTK_BOX(box), year_lbl);
    }

    gtk_button_set_child(GTK_BUTTON(btn), box);
    g_object_set_data_full(G_OBJECT(btn), "album", g_strdup(oa->album ? oa->album : ""), g_free);
    g_object_set_data_full(G_OBJECT(btn), "album-artist",
                           g_strdup(oa->album_artist ? oa->album_artist : ""), g_free);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_other_album_clicked), NULL);
    return btn;
}

/* Собирает «другие альбомы» сразу для всех исполнителей открытого альбома одним
 * проходом по библиотеке: тег album_artist каждого трека разбивается один раз
 * (раньше для этого был отдельный проход на каждого исполнителя). Альбом попадает
 * в секцию каждого исполнителя, которому принадлежит, поэтому совместные альбомы
 * («A & B») видны и у «A», и у «B». Возвращает хэш artist -> GPtrArray<OtherAlbum*>
 * (значения владеют элементами; ключи — имена из artists). */
static GHashTable *collect_other_albums_by_artist(GPtrArray *all_tracks,
                                                  char **artists,
                                                  const char *cur_album,
                                                  const char *cur_album_artist) {
    GHashTable *by_artist = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                                  (GDestroyNotify)g_ptr_array_unref);
    /* Множество исполнителей альбома: по нему решаем, кому принадлежит трек. */
    GHashTable *artist_set = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    /* Для каждого исполнителя — множество уже добавленных (альбом, album_artist),
     * чтобы не дублировать карточки одного альбома. */
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                             (GDestroyNotify)g_hash_table_unref);

    for (guint i = 0; artists[i] != NULL; i++) {
        if (!*artists[i] || g_hash_table_contains(artist_set, artists[i])) continue;
        g_hash_table_add(artist_set, g_strdup(artists[i]));
        g_hash_table_insert(by_artist, g_strdup(artists[i]),
                            g_ptr_array_new_with_free_func(other_album_free));
        g_hash_table_insert(seen, g_strdup(artists[i]),
                            g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL));
    }

    for (guint i = 0; i < all_tracks->len; i++) {
        Track *t = g_ptr_array_index(all_tracks, i);
        if (!t->album || !*t->album) continue;
        if (g_strcmp0(t->album, cur_album) == 0 &&
            g_strcmp0(t->album_artist, cur_album_artist) == 0) {
            continue; /* сам открытый альбом */
        }

        char **names = track_split_artists(t->album_artist);
        if (!names) continue;
        for (guint j = 0; names[j] != NULL; j++) {
            if (!g_hash_table_contains(artist_set, names[j])) continue;

            GHashTable *artist_seen = g_hash_table_lookup(seen, names[j]);
            char *key = g_strdup_printf("%s\x1f%s",
                                        t->album, t->album_artist ? t->album_artist : "");
            if (g_hash_table_contains(artist_seen, key)) {
                g_free(key);
                continue;
            }
            g_hash_table_add(artist_seen, key);

            OtherAlbum *oa = g_new0(OtherAlbum, 1);
            oa->album = g_strdup(t->album);
            oa->album_artist = g_strdup(t->album_artist);
            oa->cover = g_strdup(t->cover_path);
            oa->year = t->year;
            g_ptr_array_add(g_hash_table_lookup(by_artist, names[j]), oa);
        }
        g_strfreev(names);
    }

    g_hash_table_destroy(artist_set);
    g_hash_table_destroy(seen);
    return by_artist;
}

/* Заголовок с именем исполнителя и горизонтальная полка карточек. */
static GtkWidget *create_other_albums_section(const char *artist, GPtrArray *albums) {
    GtkWidget *section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);

    char *heading = g_strdup_printf(_("Другие альбомы · %s"), artist);
    GtkWidget *lbl = gtk_label_new(heading);
    g_free(heading);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(lbl, "title-4");
    gtk_box_append(GTK_BOX(section), lbl);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_widget_set_vexpand(scrolled, FALSE);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    for (guint i = 0; i < albums->len; i++) {
        gtk_box_append(GTK_BOX(row), create_other_album_card(g_ptr_array_index(albums, i)));
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), row);
    gtk_box_append(GTK_BOX(section), scrolled);
    return section;
}

/* Собирает уникальные жанры альбома: у треков одного альбома тег может
 * отличаться, а внутри тега жанры разделяются (см. track_split_genres), поэтому
 * объединяем разбиение всех треков, сохраняя порядок появления. */
static GPtrArray *collect_album_genres(GPtrArray *tracks) {
    GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    for (guint i = 0; i < tracks->len; i++) {
        Track *t = g_ptr_array_index(tracks, i);
        char **genres = track_split_genres(t->genre);
        if (!genres) continue;
        for (guint j = 0; genres[j] != NULL; j++) {
            if (g_hash_table_contains(seen, genres[j])) continue;
            g_hash_table_add(seen, g_strdup(genres[j]));
            g_ptr_array_add(out, g_strdup(genres[j]));
        }
        g_strfreev(genres);
    }

    g_hash_table_destroy(seen);
    return out;
}

/* Клик по жанровому чипу: переходим на вкладку «Жанры» с этим жанром (колбэк
 * зарегистрирован окном). */
static void on_genre_chip_clicked(GtkButton *btn, gpointer user_data) {
    (void)user_data;
    const char *genre = g_object_get_data(G_OBJECT(btn), "genre");
    if (open_genre_cb && genre && *genre) open_genre_cb(genre, open_genre_data);
}

/* Ряд жанровых «чипов» в шапке. AdwWrapBox переносит чипы как слова в тексте (без
 * выравнивания по сетке), поэтому длинный список жанров не растягивает страницу.
 * Чипы кликабельны и ведут на вкладку «Жанры». */
static GtkWidget *create_genre_chips(GPtrArray *genres) {
    GtkWidget *box = adw_wrap_box_new();
    gtk_orientable_set_orientation(GTK_ORIENTABLE(box), GTK_ORIENTATION_HORIZONTAL);
    adw_wrap_box_set_child_spacing(ADW_WRAP_BOX(box), 6);
    adw_wrap_box_set_line_spacing(ADW_WRAP_BOX(box), 6);

    for (guint i = 0; i < genres->len; i++) {
        const char *name = g_ptr_array_index(genres, i);
        GtkWidget *chip = gtk_button_new_with_label(name);
        gtk_label_set_ellipsize(
            GTK_LABEL(gtk_button_get_child(GTK_BUTTON(chip))), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(chip, "caption");
        gtk_widget_add_css_class(chip, "album-genre");
        g_object_set_data_full(G_OBJECT(chip), "genre", g_strdup(name), g_free);
        g_signal_connect(chip, "clicked", G_CALLBACK(on_genre_chip_clicked), NULL);
        adw_wrap_box_append(ADW_WRAP_BOX(box), chip);
    }
    return box;
}

/* ===== кэш построенных страниц альбома =====
 * Открытие страницы альбома — самая дорогая часть навигации: декодирование
 * обложки, построение списка треков и секций «другие альбомы». Уже построенную
 * и снятую с навигации страницу переиспользуем при повторном открытии того же
 * альбома. Ключ — название альбома + album_artist. Кэш ограничен по числу
 * страниц; при обновлении медиатеки или смене tag-splitting его сбрасывает окно
 * (album_detail_page_cache_clear), иначе страница показала бы устаревший состав
 * и устаревшие ссылки на треки. */
#define ALBUM_PAGE_CACHE_MAX 6

static GHashTable *page_cache; /* ключ -> AdwNavigationPage* (кэш держит ссылку) */
static GQueue *page_lru;       /* ключи в порядке использования: голова — самый старый */

static void album_page_cache_touch(const char *key) {
    if (!page_lru) return;
    for (GList *l = page_lru->head; l; l = l->next) {
        if (g_strcmp0(l->data, key) == 0) {
            gpointer k = l->data;
            g_queue_unlink(page_lru, l);
            g_queue_push_tail(page_lru, k);
            return;
        }
    }
}

/* Возвращает закэшированную страницу, только если она снята с навигации: у
 * виджета один родитель, поэтому страницу, лежащую в стеке, переиспользовать
 * нельзя. */
static AdwNavigationPage *album_page_cache_lookup(const char *key) {
    if (!page_cache) return NULL;
    AdwNavigationPage *page = g_hash_table_lookup(page_cache, key);
    if (!page || gtk_widget_get_parent(GTK_WIDGET(page)) != NULL) return NULL;
    album_page_cache_touch(key);
    return page;
}

static void album_page_cache_store(const char *key, AdwNavigationPage *page) {
    if (!page_cache) {
        page_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                           (GDestroyNotify)g_object_unref);
        page_lru = g_queue_new();
    }
    if (g_hash_table_contains(page_cache, key)) return;

    g_object_ref(page);
    g_hash_table_insert(page_cache, g_strdup(key), page);
    g_queue_push_tail(page_lru, g_strdup(key));

    /* Вытесняем самые давние снятые страницы, пока не уложимся в предел.
     * Страницы, лежащие в стеке, не трогаем: их освободит навигация. */
    while (g_queue_get_length(page_lru) > ALBUM_PAGE_CACHE_MAX) {
        gpointer old = g_queue_pop_head(page_lru);
        AdwNavigationPage *p = g_hash_table_lookup(page_cache, old);
        if (p && gtk_widget_get_parent(GTK_WIDGET(p)) == NULL) {
            g_hash_table_remove(page_cache, old); /* отпускает ключ и страницу */
            g_free(old);
        } else {
            g_queue_push_tail(page_lru, old);
            break;
        }
    }
}

void album_detail_page_cache_clear(void) {
    if (!page_cache) return;
    g_hash_table_remove_all(page_cache);
    if (page_lru) g_queue_clear_full(page_lru, g_free);
}

AdwNavigationPage *album_detail_page_create(Player *player,
                                            GPtrArray *all_tracks,
                                            const char *album_name,
                                            const char *album_artist,
                                            GtkListBox **out_track_list) {
    if (!all_tracks || !album_name) return NULL;

    char *cache_key = track_album_key(album_name, album_artist);
    AdwNavigationPage *cached = album_page_cache_lookup(cache_key);
    if (cached) {
        /* Подсветку играющего пересчитываем: пока страница лежала в кэше,
         * текущий трек мог смениться. */
        Track *cur = player_get_current_track(player);
        ui_highlight_playing_on_page(GTK_WIDGET(cached), cur ? cur->uri : NULL);
        if (out_track_list)
            *out_track_list = g_object_get_data(G_OBJECT(cached), "track-list");
        g_free(cache_key);
        return cached;
    }

    GPtrArray *filtered = ui_collect_album_tracks(all_tracks, album_name, album_artist);

    if (filtered->len == 0) {
        g_ptr_array_unref(filtered);
        g_free(cache_key);
        return NULL;
    }

    Track *first = g_ptr_array_index(filtered, 0);

    GtkWidget *outer_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(outer_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 860);
    adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 500);
    gtk_widget_set_margin_top(clamp, 24);
    gtk_widget_set_margin_bottom(clamp, 24);
    gtk_widget_set_margin_start(clamp, 16);
    gtk_widget_set_margin_end(clamp, 16);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 24);

    /* Адаптивная шапка на стандартном GtkBox (переключается только при ресайзе окна) */
    AlbumHeroLayout *hl = g_new0(AlbumHeroLayout, 1);
    hl->is_narrow = FALSE;

    hl->hero_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 28);
    hl->meta_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_valign(hl->meta_box, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(hl->meta_box, TRUE);

    /* Строка метаданных: дата релиза («2025» / «октябрь 2025» / «25 октября
     * 2025» — по полноте тега) и суммарная длительность альбома. */
    char *date_str = track_date_display(first->date);
    guint total_duration = 0;
    for (guint i = 0; i < filtered->len; i++)
        total_duration += ((Track *)g_ptr_array_index(filtered, i))->duration;

    if (date_str || total_duration > 0) {
        hl->info_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_halign(hl->info_row, GTK_ALIGN_START);

        if (date_str) {
            GtkWidget *date_lbl = gtk_label_new(date_str);
            gtk_label_set_xalign(GTK_LABEL(date_lbl), 0.0f);
            gtk_widget_add_css_class(date_lbl, "dim-label");
            gtk_widget_add_css_class(date_lbl, "caption-heading");
            gtk_box_append(GTK_BOX(hl->info_row), date_lbl);
        }
        if (total_duration > 0) {
            if (date_str) {
                GtkWidget *dot = gtk_label_new("·");
                gtk_widget_add_css_class(dot, "dim-label");
                gtk_widget_add_css_class(dot, "caption-heading");
                gtk_box_append(GTK_BOX(hl->info_row), dot);
            }
            char *total_str = format_total_duration(total_duration);
            GtkWidget *dur_lbl = gtk_label_new(total_str);
            g_free(total_str);
            gtk_label_set_xalign(GTK_LABEL(dur_lbl), 0.0f);
            gtk_widget_add_css_class(dur_lbl, "dim-label");
            gtk_widget_add_css_class(dur_lbl, "caption-heading");
            gtk_box_append(GTK_BOX(hl->info_row), dur_lbl);
        }
        gtk_box_append(GTK_BOX(hl->meta_box), hl->info_row);
    }
    g_free(date_str);

    hl->title_lbl = gtk_label_new(track_display_album(first->album));
    gtk_label_set_xalign(GTK_LABEL(hl->title_lbl), 0.0f);
    gtk_widget_set_halign(hl->title_lbl, GTK_ALIGN_START);
    gtk_label_set_wrap(GTK_LABEL(hl->title_lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(hl->title_lbl), PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(hl->title_lbl, "title-1");
    gtk_box_append(GTK_BOX(hl->meta_box), hl->title_lbl);

    hl->artist_lbl = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(hl->artist_lbl), 0.0f);
    gtk_widget_set_halign(hl->artist_lbl, GTK_ALIGN_START);
    gtk_label_set_wrap(GTK_LABEL(hl->artist_lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(hl->artist_lbl), PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(hl->artist_lbl, "title-4");
    /* Имя исполнителя — ссылка (по одной на каждого исполнителя с учётом
     * разбиения), клик открывает его страницу. */
    char *artist_markup = build_artist_markup(first->album_artist);
    if (artist_markup) {
        gtk_label_set_markup(GTK_LABEL(hl->artist_lbl), artist_markup);
        g_free(artist_markup);
        g_signal_connect(hl->artist_lbl, "activate-link",
                         G_CALLBACK(on_artist_link_activated), NULL);
    } else {
        gtk_label_set_text(GTK_LABEL(hl->artist_lbl),
                           first->album_artist ? first->album_artist : "");
    }
    gtk_box_append(GTK_BOX(hl->meta_box), hl->artist_lbl);

    GPtrArray *genres = collect_album_genres(filtered);
    if (genres->len > 0) {
        hl->genre_box = create_genre_chips(genres);
        gtk_widget_set_margin_top(hl->genre_box, 8);
        gtk_widget_set_halign(hl->genre_box, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(hl->meta_box), hl->genre_box);
    }
    g_ptr_array_unref(genres);

    hl->play_btn = gtk_button_new_from_icon_name("media-playback-start-symbolic");
    gtk_widget_set_tooltip_text(hl->play_btn, _("Воспроизвести"));
    gtk_widget_set_halign(hl->play_btn, GTK_ALIGN_START);
    gtk_widget_add_css_class(hl->play_btn, "suggested-action");
    gtk_widget_add_css_class(hl->play_btn, "circular");
    g_object_set_data_full(G_OBJECT(hl->play_btn), "album-tracks",
                           g_ptr_array_ref(filtered), (GDestroyNotify)g_ptr_array_unref);
    g_signal_connect(hl->play_btn, "clicked", G_CALLBACK(on_play_all_clicked), player);

    /* Ряд действий шапки: «Воспроизвести», «сердце» (пометка любимого альбома)
     * и контекстное меню, в котором спрятана правка тегов всех треков альбома. */
    GtkWidget *actions_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(actions_row, GTK_ALIGN_START);
    gtk_widget_set_margin_top(actions_row, 12);
    gtk_box_append(GTK_BOX(actions_row), hl->play_btn);

    GtkWidget *heart_btn = favorite_album_button_new(album_name, album_artist);
    gtk_widget_add_css_class(heart_btn, "circular");
    gtk_widget_set_valign(heart_btn, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(actions_row), heart_btn);

    GtkWidget *menu_btn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_btn), "view-more-symbolic");
    gtk_widget_add_css_class(menu_btn, "circular");
    gtk_widget_add_css_class(menu_btn, "flat");
    gtk_widget_set_valign(menu_btn, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(menu_btn, _("Ещё"));
    g_object_set_data_full(G_OBJECT(menu_btn), "album-tracks",
                           g_ptr_array_ref(filtered), (GDestroyNotify)g_ptr_array_unref);

    GMenu *head_menu = g_menu_new();
    g_menu_append(head_menu, _("Редактировать теги"), "album.edit-tags");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_btn), G_MENU_MODEL(head_menu));
    g_object_unref(head_menu);

    GSimpleActionGroup *head_actions = g_simple_action_group_new();
    GSimpleAction *edit_action = g_simple_action_new("edit-tags", NULL);
    g_signal_connect(edit_action, "activate", G_CALLBACK(on_edit_tags_action), menu_btn);
    g_action_map_add_action(G_ACTION_MAP(head_actions), G_ACTION(edit_action));
    g_object_unref(edit_action);
    gtk_widget_insert_action_group(GTK_WIDGET(menu_btn), "album", G_ACTION_GROUP(head_actions));
    g_object_unref(head_actions);

    gtk_box_append(GTK_BOX(actions_row), menu_btn);

    /* Кнопка-действие шапки должна выравниваться вместе с остальными
     * элементами meta_box при узком окне. */
    hl->play_btn = actions_row;
    gtk_box_append(GTK_BOX(hl->meta_box), actions_row);
    hl->cover_box = create_fixed_cover_box(first->cover_path);
    gtk_box_append(GTK_BOX(hl->hero_box), hl->meta_box);
    gtk_box_append(GTK_BOX(hl->hero_box), hl->cover_box);
    g_object_set_data_full(G_OBJECT(hl->hero_box), "hero-layout", hl, hero_layout_free);
    gtk_box_append(GTK_BOX(vbox), denchiku_hero_holder_new(hl));

    /* Список треков альбома */
    GtkListBox *sub_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(sub_list), "boxed-list");
    gtk_list_box_set_selection_mode(sub_list, GTK_SELECTION_NONE);
    g_object_set_data_full(G_OBJECT(sub_list), "context-tracks",
                           g_ptr_array_ref(filtered), (GDestroyNotify)g_ptr_array_unref);
    ui_pin_tracks_reference(GTK_WIDGET(sub_list), all_tracks);
    g_signal_connect(sub_list, "row-activated", G_CALLBACK(on_album_track_activated), player);

    Track *cur = player_get_current_track(player);
    const char *playing_uri = cur ? cur->uri : NULL;
    /* Разделители дисков показываем только у многодисковых альбомов или когда у
     * дисков есть подзаголовок, иначе список однодисковых альбомов получил бы
     * лишний заголовок «Диск 1». */
    guint max_disc = 0;
    gboolean any_subtitle = FALSE;
    for (guint i = 0; i < filtered->len; i++) {
        Track *t = g_ptr_array_index(filtered, i);
        if (t->disc_number > max_disc) max_disc = t->disc_number;
        if (t->disc_subtitle && *t->disc_subtitle) any_subtitle = TRUE;
    }
    gboolean show_discs = max_disc > 1 || any_subtitle;
    gtk_list_box_set_header_func(sub_list, album_track_header_func,
                                 GINT_TO_POINTER(show_discs), NULL);
    for (guint i = 0; i < filtered->len; i++) {
        Track *t = g_ptr_array_index(filtered, i);
        gtk_list_box_append(sub_list, create_album_track_row(player, t, playing_uri, i));
    }
    if (out_track_list) *out_track_list = sub_list;
    g_ptr_array_unref(filtered);
    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(sub_list));

    /* Под списком треков — «другие альбомы» каждого исполнителя альбома. При
     * нескольких исполнителях секций столько же; сами альбомы собираются одним
     * проходом по библиотеке (см. collect_other_albums_by_artist). */
    char **album_artists = track_split_artists(album_artist);
    if (album_artists) {
        GHashTable *by_artist = collect_other_albums_by_artist(
            all_tracks, album_artists, album_name, album_artist);
        GHashTable *seen_artists =
            g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        for (guint i = 0; album_artists[i] != NULL; i++) {
            const char *artist = album_artists[i];
            if (!*artist || g_hash_table_contains(seen_artists, artist)) continue;
            g_hash_table_add(seen_artists, g_strdup(artist));

            GPtrArray *others = g_hash_table_lookup(by_artist, artist);
            if (others && others->len > 0) {
                gtk_box_append(GTK_BOX(vbox), create_other_albums_section(artist, others));
            }
        }
        g_hash_table_destroy(seen_artists);
        g_hash_table_destroy(by_artist);
        g_strfreev(album_artists);
    }

    adw_clamp_set_child(ADW_CLAMP(clamp), vbox);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(outer_scroll), clamp);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    AdwHeaderBar *hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(hb, FALSE);
    adw_toolbar_view_add_top_bar(tv, GTK_WIDGET(hb));
    adw_toolbar_view_set_content(tv, outer_scroll);

    /* Цветной градиент из обложки кладём под всю страницу, поэтому он закрашивает
     * и область заголовка. Заголовок делаем прозрачным через CSS
     * (см. ensure_color_page_css). */
    GtkWidget *page_overlay = color_page_wrap(
        GTK_WIDGET(tv),
        gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(outer_scroll)),
        first->cover_path);

    AdwNavigationPage *page = adw_navigation_page_new(page_overlay, album_name);
    /* Регистрируем список треков для подсветки играющего: если страницу открыл
     * другой раздел (исполнители/жанры/треки), его обновление подсветки найдёт
     * список по этому ключу. */
    GPtrArray *lists = g_ptr_array_new();
    g_ptr_array_add(lists, sub_list);
    g_object_set_data_full(G_OBJECT(page), "playing-listboxes", lists,
                           (GDestroyNotify)g_ptr_array_unref);

    /* Список отдаём и через данные страницы: кэш возвращает готовую страницу без
     * повторного построения, и вызывающему всё равно нужен её список треков. */
    g_object_set_data(G_OBJECT(page), "track-list", sub_list);

    album_page_cache_store(cache_key, page);
    g_free(cache_key);
    return page;
}