#include "player_bar.h"
#include "queue_view.h"
#include "track.h"
#include "ui_helpers.h"
#include <glib/gi18n.h>
#include <gst/gst.h>

#define COVER_SIZE 64            /* обложка в нижнем баре */
#define FULL_COVER_SIZE 256      /* обложка полноэкранного плеера (декод ×2) */

/* Размытый фон бара на основе обложки трека. */
#define BACKGROUND_SIZE 96
#define BACKGROUND_BLUR 84.0
#define BACKGROUND_SCRIM 0.60        /* затемнение/подсветка в тёмной теме */
#define BACKGROUND_SCRIM_LIGHT 0.80  /* белая подсветка в светлой теме */

typedef enum {
    LAYOUT_WIDE,     /* десктоп: три колонки */
    LAYOUT_COMPACT,  /* узко: только строка трека */
} LayoutMode;

struct _PlayerBar {
    Player *player;
    PlayerBarVariant variant;
    GtkWidget *widget;
    GtkWidget *content;

    GtkButton *play_pause_btn;
    GtkWidget *shuffle_btn;   /* переключатель перемешивания */
    GtkWidget *repeat_btn;    /* переключатель режима повтора */

    GtkWidget *info_box;      /* BAR: обложка + название/исполнитель */
    GtkWidget *center_box;    /* BAR: перемотка + кнопки */
    GtkWidget *volume_box;    /* громкость */

    GtkWidget *cover_box;
    char *cover_path;
    int cover_decode_size;    /* FULLSCREEN: размер декодирования обложки в CSS-
                               * пикселях; подгоняется под размер окна (0 — ещё
                               * не задан, обложка будет перезапрошена) */
    guint cover_idle_id;      /* отложенный перезапрос обложки под новый размер */
    GtkLabel *title_label;
    GtkLabel *artist_label;
    GtkWidget *title_menu_btn; /* BAR: меню трека справа от названия */
    GtkWidget *favorite_btn;   /* BAR: сердечко слева от меню трека */

    GtkScale *seek_scale;
    GtkLabel *pos_label;
    GtkLabel *dur_label;

    GtkScale *volume_scale;

    GtkWidget *queue_btn;     /* переключатель панели очереди: в баре — боковая
                               * панель окна, в развёрнутом плеере — подмена
                               * содержимого плеера на очередь */
    GtkWidget *stack;         /* FULLSCREEN: «сейчас играет» либо очередь */
    QueueView *queue_view;    /* FULLSCREEN: встроенная панель очереди */

    guint timer_id;
    gboolean is_seeking;
    gboolean pointer_down;
    gboolean updating_controls;

    gint64 last_range_ns;   /* последняя заданная длительность ползунка перемотки:
                             * set_range дёргаем только при её смене, а не 4 раза/с */

    int layout_mode;
    gboolean mobile_requested;  /* брейкпоинт запросил компактный вид */
    int alloc_width;            /* последняя выделенная ширина (0 — ещё неизвестна) */
    guint mode_idle_id;         /* отложенное переключение раскладки */
};

/* Минимальная ширина, при которой широкий бар из трёх колонок ещё помещается:
 * минимум GtkGrid ~768px (три колонки по ~248px) плюс боковые отступы контента
 * 2×16px. Ниже — только компактный вид, иначе GTK измеряет сетку на ширине
 * меньше её минимума («needs at least …») и колонка с обложкой обрезается. */
#define PLAYER_BAR_WIDE_MIN_WIDTH 800

static void apply_mode(PlayerBar *pb, LayoutMode mode);

/* Переключает раскладку. */
static void player_bar_apply_mode(PlayerBar *pb, LayoutMode mode) {
    if ((int)mode == pb->layout_mode) return;
    pb->layout_mode = mode;
    apply_mode(pb, mode);
}

/* Компактный вид, если его запросил брейкпоинт (узкое окно) или фактическая
 * ширина бара меньше минимума широкой раскладки. Пока ширина неизвестна,
 * остаёмся в компактном виде — он безопасен на любой ширине. */
static void player_bar_update_mode(PlayerBar *pb) {
    if (pb->variant != PLAYER_BAR_VARIANT_BAR) return;
    gboolean compact = pb->mobile_requested ||
                       pb->alloc_width < PLAYER_BAR_WIDE_MIN_WIDTH;
    player_bar_apply_mode(pb, compact ? LAYOUT_COMPACT : LAYOUT_WIDE);
}

static gboolean player_bar_mode_idle(gpointer data) {
    PlayerBar *pb = data;
    pb->mode_idle_id = 0;
    player_bar_update_mode(pb);
    return G_SOURCE_REMOVE;
}

/* Раскладку меняем отложенно: из measure/allocate (и во время применения
 * брейкпоинта в window's allocate) немедленный queue_resize игнорируется. */
static void player_bar_schedule_mode(PlayerBar *pb) {
    if (pb->mode_idle_id == 0) pb->mode_idle_id = g_idle_add(player_bar_mode_idle, pb);
}

/* Обложка развёрнутого плеера растягивается на всю выделенную область, поэтому
 * фиксированный размер декодирования (256px) на большом окне мылится. Подгоняем
 * запрос под фактическую область, округляя сторону вверх до шага: это ограничивает
 * число передекодирований при перетаскивании окна и записей в кэше обложек. */
#define FULL_COVER_DECODE_STEP 64

static gboolean player_bar_cover_size_idle(gpointer data) {
    PlayerBar *pb = data;
    pb->cover_idle_id = 0;

    if (pb->variant != PLAYER_BAR_VARIANT_FULLSCREEN || !pb->cover_box) return G_SOURCE_REMOVE;

    int w = gtk_widget_get_width(pb->cover_box);
    int h = gtk_widget_get_height(pb->cover_box);
    int side = MIN(w, h);   /* обложка квадратная (content-fit CONTAIN) */
    if (side <= 0) return G_SOURCE_REMOVE;

    int size = (side + FULL_COVER_DECODE_STEP - 1) / FULL_COVER_DECODE_STEP * FULL_COVER_DECODE_STEP;
    if (size == pb->cover_decode_size) return G_SOURCE_REMOVE;

    GtkWidget *pic = gtk_widget_get_first_child(pb->cover_box);
    if (!pic || !GTK_IS_PICTURE(pic) || !pb->cover_path || !*pb->cover_path) return G_SOURCE_REMOVE;

    pb->cover_decode_size = size;
    ui_cover_picture_resize(pic, pb->cover_path, size);
    return G_SOURCE_REMOVE;
}

static void player_bar_schedule_cover_size(PlayerBar *pb) {
    if (pb->variant != PLAYER_BAR_VARIANT_FULLSCREEN) return;
    if (pb->cover_idle_id == 0) pb->cover_idle_id = g_idle_add(player_bar_cover_size_idle, pb);
}

/* Корневой контейнер бара. GtkWidget в GTK4 вызывает size_allocate только
 * когда у виджета НЕТ менеджера компоновки, поэтому реагируем на ресайз через
 * GtkCustomLayout.allocate (он вызывается всегда). */
#define DENCHIKU_TYPE_PLAYER_BAR_ROOT (denchiku_player_bar_root_get_type())
G_DECLARE_FINAL_TYPE(DenchikuPlayerBarRoot, denchiku_player_bar_root, DENCHIKU, PLAYER_BAR_ROOT, GtkWidget)

struct _DenchikuPlayerBarRoot {
    GtkWidget parent_instance;
    PlayerBar *bar;
    GtkWidget *content;
    GdkTexture *background;
};

G_DEFINE_TYPE(DenchikuPlayerBarRoot, denchiku_player_bar_root, GTK_TYPE_WIDGET)

enum {
    ROOT_PROP_0,
    ROOT_PROP_MOBILE, /* мобильный (компактный) вид; ставится брейкпоинтом вместе
                       * со сворачиванием сайдбара, чтобы они были синхронны */
    ROOT_PROP_LAST,
};
static GParamSpec *root_props[ROOT_PROP_LAST];

static void denchiku_player_bar_root_get_property(GObject *object, guint prop_id, GValue *value, GParamSpec *pspec) {
    DenchikuPlayerBarRoot *self = DENCHIKU_PLAYER_BAR_ROOT(object);
    switch (prop_id) {
    case ROOT_PROP_MOBILE:
        /* Значение свойства — «запрошен ли компактный вид брейкпоинтом».
         * Фактическая раскладка может быть компактной и без запроса (по ширине),
         * поэтому геттер не читает layout_mode: иначе брейкпоинт запомнил бы
         * исходное значение TRUE и не снял компакт при расширении окна. */
        g_value_set_boolean(value, self->bar && self->bar->mobile_requested);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
    }
}

static void denchiku_player_bar_root_set_property(GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec) {
    DenchikuPlayerBarRoot *self = DENCHIKU_PLAYER_BAR_ROOT(object);
    switch (prop_id) {
    case ROOT_PROP_MOBILE:
        if (self->bar && self->bar->variant == PLAYER_BAR_VARIANT_BAR) {
            gboolean requested = g_value_get_boolean(value);
            if (self->bar->mobile_requested != requested) {
                self->bar->mobile_requested = requested;
                g_object_notify_by_pspec(object, root_props[ROOT_PROP_MOBILE]);
            }
            player_bar_schedule_mode(self->bar);
        }
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
    }
}

static void denchiku_player_bar_root_measure(GtkWidget *widget, GtkOrientation orientation,
                                          int for_size, int *minimum, int *natural, int *min_baseline, int *nat_baseline) {
    DenchikuPlayerBarRoot *self = DENCHIKU_PLAYER_BAR_ROOT(widget);

    /* Широкий бар из трёх колонок требует ~800px; в узком окне он обязан быть
     * компактным, но брейкпоинт применяется на этапе allocate — уже после
     * измерения. Если в переходный кадр for_size меньше минимума контента в
     * противоположной ориентации, GTK ругается «needs at least …». Поднимаем
     * for_size до этого минимума, чтобы не засорять лог: контент всё равно
     * переедет в компактную раскладку. */
    if (for_size >= 0 && self->content &&
        self->bar && self->bar->variant == PLAYER_BAR_VARIANT_BAR) {
        GtkOrientation opposite = (orientation == GTK_ORIENTATION_HORIZONTAL)
                                      ? GTK_ORIENTATION_VERTICAL
                                      : GTK_ORIENTATION_HORIZONTAL;
        int content_min_opposite = 0;
        gtk_widget_measure(self->content, opposite, -1, &content_min_opposite,
                           NULL, NULL, NULL);
        if (for_size < content_min_opposite) for_size = content_min_opposite;
    }

    /* Бар/шторка не должны задавать минимальную ширину окна: на узкой ширине
     * включается компактный режим, а до этого контент может ужаться. */
    ui_measure_min_width(self->content, orientation, for_size,
                         minimum, natural, min_baseline, nat_baseline);

    /* Развёрнутый плеер — фиксированная высота ~80% окна: не зависит от
     * содержимого (обложка/очередь) и не «прыгает» при переключении страниц.
     * Минимум оставляем маленьким (см. выше), чтобы шторка ужималась на низком
     * окне; натуральную задаём сами, а содержимое при нехватке места прокручивается. */
    if (self->bar && self->bar->variant == PLAYER_BAR_VARIANT_FULLSCREEN &&
        orientation == GTK_ORIENTATION_VERTICAL && natural) {
        GtkRoot *root = gtk_widget_get_root(widget);
        int root_h = GTK_IS_WIDGET(root) ? gtk_widget_get_height(GTK_WIDGET(root)) : 0;
        if (root_h > 0) *natural = root_h * 80 / 100;
    }

    /* Бар выделяет контенту высоту с отступами 6 сверху и 8 снизу (см. allocate),
     * поэтому эти отступы обязаны входить в его собственный минимум/натурал по
     * вертикали. Иначе AdwBottomSheet даёт бару высоту «как у контента», контенту
     * достаётся на 14px меньше — и низ бара вместе с элементами управления
     * обрезается за нижней границей окна. */
    if (self->bar && self->bar->variant == PLAYER_BAR_VARIANT_BAR &&
        orientation == GTK_ORIENTATION_VERTICAL) {
        if (minimum) *minimum += 6 + 8;
        if (natural) *natural += 6 + 8;
    }
}

static void denchiku_player_bar_root_allocate(GtkWidget *widget, int width, int height, int baseline) {
    DenchikuPlayerBarRoot *self = DENCHIKU_PLAYER_BAR_ROOT(widget);
    if (!self->content) return;

    gboolean is_bar = self->bar && self->bar->variant == PLAYER_BAR_VARIANT_BAR;

    if (is_bar) {
        /* Запоминаем ширину и решаем раскладку по ней: широкий бар требует
         * ~800px, а брейкпоинт переключает только на 650sp. */
        if (self->bar->alloc_width != width) {
            self->bar->alloc_width = width;
            player_bar_schedule_mode(self->bar);
        }

        int inset = (self->bar->layout_mode == LAYOUT_WIDE) ? 16 : 8;
        int w = MAX(width - 2 * inset, 0);
        int h = MAX(height - 6 - 8, 0);

        /* gtk_widget_allocate() забирает владение transform (transfer full),
         * поэтому ref освобождать не нужно. */
        graphene_point_t offset = { inset, 6 };
        GskTransform *transform = gsk_transform_translate(NULL, &offset);
        gtk_widget_allocate(self->content, w, h, baseline, transform);
    } else {
        gtk_widget_allocate(self->content, width, height, baseline, NULL);
        /* Дети (включая обложку) уже выделены — можно подогнать размер её
         * декодирования под фактическую область (см. player_bar_cover_size_idle). */
        if (self->bar) player_bar_schedule_cover_size(self->bar);
    }
}

/* Рисуем размытую обложку ПОД дочерними виджетами: сначала фон, затем
 * штатная отрисовка GtkWidget (CSS-фон + дети). */
static void denchiku_player_bar_root_snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
    DenchikuPlayerBarRoot *self = DENCHIKU_PLAYER_BAR_ROOT(widget);

    if (self->background) {
        int width = gtk_widget_get_width(widget);
        int height = gtk_widget_get_height(widget);

        if (width > 0 && height > 0) {
            int tw = gdk_texture_get_width(self->background);
            int th = gdk_texture_get_height(self->background);

            graphene_rect_t bounds;
            double tex_ratio = (double)tw / (double)th;
            double area_ratio = (double)width / (double)height;
            if (tex_ratio > area_ratio) {
                double bw = height * tex_ratio;
                bounds = GRAPHENE_RECT_INIT((width - bw) / 2.0, 0, bw, height);
            } else {
                double bh = width / tex_ratio;
                bounds = GRAPHENE_RECT_INIT(0, (height - bh) / 2.0, width, bh);
            }

            gtk_snapshot_push_blur(snapshot, BACKGROUND_BLUR);
            gtk_snapshot_append_texture(snapshot, self->background, &bounds);
            gtk_snapshot_pop(snapshot);

            /* Светлая тема использует тёмный текст, поэтому затемнять фон
             * чёрным нельзя — поверх размытой обложки кладём белую подсветку,
             * чтобы передний план оставался читаемым. */
            gboolean dark = adw_style_manager_get_dark(adw_style_manager_get_default());
            graphene_rect_t full = GRAPHENE_RECT_INIT(0, 0, width, height);
            GdkRGBA scrim = dark ? (GdkRGBA){ 0.0, 0.0, 0.0, BACKGROUND_SCRIM }
                                 : (GdkRGBA){ 1.0, 1.0, 1.0, BACKGROUND_SCRIM_LIGHT };
            gtk_snapshot_append_color(snapshot, &scrim, &full);
        }
    }

    GTK_WIDGET_CLASS(denchiku_player_bar_root_parent_class)->snapshot(widget, snapshot);
}

static void denchiku_player_bar_root_dispose(GObject *object) {
    DenchikuPlayerBarRoot *self = DENCHIKU_PLAYER_BAR_ROOT(object);
    g_clear_pointer(&self->content, gtk_widget_unparent);
    g_clear_object(&self->background);
    G_OBJECT_CLASS(denchiku_player_bar_root_parent_class)->dispose(object);
}

static void denchiku_player_bar_root_class_init(DenchikuPlayerBarRootClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    object_class->dispose = denchiku_player_bar_root_dispose;
    object_class->get_property = denchiku_player_bar_root_get_property;
    object_class->set_property = denchiku_player_bar_root_set_property;

    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
    widget_class->snapshot = denchiku_player_bar_root_snapshot;

    root_props[ROOT_PROP_MOBILE] =
        g_param_spec_boolean("mobile", NULL, NULL, FALSE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
    g_object_class_install_properties(object_class, ROOT_PROP_LAST, root_props);
}

static void denchiku_player_bar_root_init(DenchikuPlayerBarRoot *self) {
    self->bar = NULL;
    self->content = NULL;
    self->background = NULL;

    GtkLayoutManager *layout = gtk_custom_layout_new(NULL,
        denchiku_player_bar_root_measure, denchiku_player_bar_root_allocate);
    gtk_widget_set_layout_manager(GTK_WIDGET(self), layout);
}

/* Форматирует время в буфер вызывающего. Тик прогресса идёт 4 раза в секунду,
 * поэтому выделять строку под каждое значение (как раньше через g_strdup)
 * незачем — пишем прямо в стек. Буфера хватает на «MMM:SS». */
static void format_time_ns(gint64 ns, char *buf, gsize size) {
    if (ns <= 0) {
        g_strlcpy(buf, "0:00", size);
        return;
    }
    gint64 total_sec = ns / GST_SECOND;
    gint64 mins = total_sec / 60;
    gint64 secs = total_sec % 60;
    g_snprintf(buf, size, "%" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT, mins, secs);
}

static void on_prev_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    player_prev(((PlayerBar *)user_data)->player);
}

static void on_play_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    player_toggle_pause(((PlayerBar *)user_data)->player);
}

static void on_next_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    player_next(((PlayerBar *)user_data)->player);
}

static void on_shuffle_toggled(GtkToggleButton *btn, gpointer user_data) {
    PlayerBar *pb = user_data;
    if (pb->updating_controls) return;
    player_set_shuffle(pb->player, gtk_toggle_button_get_active(btn));
}

static void on_repeat_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    PlayerBar *pb = user_data;
    PlayerRepeatMode mode = player_get_repeat(pb->player);
    mode = (PlayerRepeatMode)(((int)mode + 1) % 3);
    player_set_repeat(pb->player, mode);
}

static void on_volume_changed(GtkRange *range, gpointer user_data) {
    PlayerBar *pb = user_data;
    /* Игнорируем программную синхронизацию ползунка (см. player_bar_refresh). */
    if (pb->updating_controls) return;
    player_set_volume(pb->player, gtk_range_get_value(range));
}

static void commit_seek(PlayerBar *pb) {
    double val_sec = gtk_range_get_value(GTK_RANGE(pb->seek_scale));
    gint64 target_ns = (gint64)(val_sec * (double)GST_SECOND);
    player_seek(pb->player, target_ns);
}

/* Низкоуровневый наблюдатель за физическим нажатием и отпусканием кнопки мыши / пальца */
static gboolean on_scale_legacy_event(GtkEventControllerLegacy *ctrl, GdkEvent *event, gpointer user_data) {
    (void)ctrl;
    PlayerBar *pb = user_data;
    GdkEventType type = gdk_event_get_event_type(event);

    if (type == GDK_BUTTON_PRESS || type == GDK_TOUCH_BEGIN) {
        pb->pointer_down = TRUE;
        pb->is_seeking = TRUE;
    } else if (type == GDK_BUTTON_RELEASE || type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL) {
        if (pb->is_seeking) {
            commit_seek(pb);
            pb->is_seeking = FALSE;
        }
        pb->pointer_down = FALSE;
    }

    return FALSE;
}

static gboolean on_range_change_value(GtkRange *range, GtkScrollType scroll, double value, gpointer user_data) {
    (void)scroll;
    PlayerBar *pb = user_data;

    GtkAdjustment *adj = gtk_range_get_adjustment(range);
    double clamped = CLAMP(value, gtk_adjustment_get_lower(adj), gtk_adjustment_get_upper(adj));
    gint64 target_ns = (gint64)(clamped * (double)GST_SECOND);

    char pos_buf[32];
    format_time_ns(target_ns, pos_buf, sizeof pos_buf);
    gtk_label_set_text(pb->pos_label, pos_buf);

    if (!pb->pointer_down) {
        player_seek(pb->player, target_ns);
    }

    return FALSE;
}

/* Фоновый таймер обновления прогресса (4 раза в секунду) */
static gboolean on_progress_tick(gpointer user_data) {
    PlayerBar *pb = user_data;

    if (pb->is_seeking || !player_get_current_track(pb->player)) {
        return G_SOURCE_CONTINUE;
    }

    gint64 pos = player_get_position(pb->player);
    gint64 dur = player_get_duration(pb->player);

    if (dur > 0) {
        double dur_sec = (double)dur / (double)GST_SECOND;
        double pos_sec = (double)pos / (double)GST_SECOND;

        /* Диапазон меняется только при смене трека; каждый тик (4 раза/с) задавать
         * его заново не нужно — это лишняя работа GTK с adjustment'ом. */
        if (dur != pb->last_range_ns) {
            gtk_range_set_range(GTK_RANGE(pb->seek_scale), 0.0, dur_sec);
            pb->last_range_ns = dur;
        }
        gtk_range_set_value(GTK_RANGE(pb->seek_scale), pos_sec);

        char pos_buf[32];
        char dur_buf[32];
        format_time_ns(pos, pos_buf, sizeof pos_buf);
        format_time_ns(dur, dur_buf, sizeof dur_buf);
        gtk_label_set_text(pb->pos_label, pos_buf);
        gtk_label_set_text(pb->dur_label, dur_buf);
    }

    return G_SOURCE_CONTINUE;
}

/* Ряд перемотки: время слева/справа и ползунок. */
static GtkWidget *build_seek_row(PlayerBar *pb) {
    GtkWidget *seek_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_valign(seek_box, GTK_ALIGN_CENTER);

    pb->pos_label = GTK_LABEL(gtk_label_new("0:00"));
    gtk_widget_add_css_class(GTK_WIDGET(pb->pos_label), "numeric");
    gtk_widget_add_css_class(GTK_WIDGET(pb->pos_label), "caption");

    pb->seek_scale = GTK_SCALE(gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 100.0, 1.0));
    gtk_scale_set_draw_value(pb->seek_scale, FALSE);
    gtk_widget_set_hexpand(GTK_WIDGET(pb->seek_scale), TRUE);
    gtk_widget_set_valign(GTK_WIDGET(pb->seek_scale), GTK_ALIGN_CENTER);
    gtk_widget_set_sensitive(GTK_WIDGET(pb->seek_scale), FALSE);
    g_signal_connect(pb->seek_scale, "change-value", G_CALLBACK(on_range_change_value), pb);

    GtkEventController *legacy = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(legacy, GTK_PHASE_CAPTURE);
    g_signal_connect(legacy, "event", G_CALLBACK(on_scale_legacy_event), pb);
    gtk_widget_add_controller(GTK_WIDGET(pb->seek_scale), legacy);

    pb->dur_label = GTK_LABEL(gtk_label_new("0:00"));
    gtk_widget_add_css_class(GTK_WIDGET(pb->dur_label), "numeric");
    gtk_widget_add_css_class(GTK_WIDGET(pb->dur_label), "caption");

    gtk_box_append(GTK_BOX(seek_box), GTK_WIDGET(pb->pos_label));
    gtk_box_append(GTK_BOX(seek_box), GTK_WIDGET(pb->seek_scale));
    gtk_box_append(GTK_BOX(seek_box), GTK_WIDGET(pb->dur_label));
    return seek_box;
}

/* Ряд кнопок управления. */
static GtkWidget *build_controls_row(PlayerBar *pb, int spacing, int play_width) {
    GtkWidget *controls_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, spacing);
    gtk_widget_set_halign(controls_box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(controls_box, GTK_ALIGN_CENTER);

    GtkWidget *prev_btn = gtk_button_new_from_icon_name("media-skip-backward-symbolic");
    GtkWidget *play_btn = gtk_button_new_from_icon_name("media-playback-start-symbolic");
    GtkWidget *next_btn = gtk_button_new_from_icon_name("media-skip-forward-symbolic");

    /* Перемешивание — слева от «предыдущий», повтор — справа от «следующий». */
    GtkWidget *shuffle_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(shuffle_btn), "media-playlist-shuffle-symbolic");
    gtk_widget_set_tooltip_text(shuffle_btn, _("Перемешать"));
    gtk_widget_add_css_class(shuffle_btn, "flat");
    gtk_widget_set_valign(shuffle_btn, GTK_ALIGN_CENTER);

    GtkWidget *repeat_btn = gtk_button_new_from_icon_name("media-playlist-repeat-symbolic");
    gtk_widget_set_tooltip_text(repeat_btn, _("Повтор выключен"));
    gtk_widget_add_css_class(repeat_btn, "flat");
    gtk_widget_set_valign(repeat_btn, GTK_ALIGN_CENTER);

    pb->play_pause_btn = GTK_BUTTON(play_btn);
    pb->shuffle_btn = shuffle_btn;
    pb->repeat_btn = repeat_btn;

    /* Кнопка play/pause вытянута по горизонтали, шире боковых. */
    gtk_widget_set_size_request(play_btn, play_width, -1);

    gtk_widget_add_css_class(prev_btn, "flat");
    gtk_widget_add_css_class(play_btn, "circular");
    gtk_widget_add_css_class(next_btn, "flat");

    g_signal_connect(shuffle_btn, "toggled", G_CALLBACK(on_shuffle_toggled), pb);
    g_signal_connect(prev_btn, "clicked", G_CALLBACK(on_prev_clicked), pb);
    g_signal_connect(play_btn, "clicked", G_CALLBACK(on_play_clicked), pb);
    g_signal_connect(next_btn, "clicked", G_CALLBACK(on_next_clicked), pb);
    g_signal_connect(repeat_btn, "clicked", G_CALLBACK(on_repeat_clicked), pb);

    gtk_box_append(GTK_BOX(controls_box), shuffle_btn);
    gtk_box_append(GTK_BOX(controls_box), prev_btn);
    gtk_box_append(GTK_BOX(controls_box), play_btn);
    gtk_box_append(GTK_BOX(controls_box), next_btn);
    gtk_box_append(GTK_BOX(controls_box), repeat_btn);
    return controls_box;
}

/* Ряд громкости. */
static GtkWidget *build_volume_row(PlayerBar *pb, int scale_width) {
    pb->volume_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_valign(pb->volume_box, GTK_ALIGN_CENTER);

    GtkWidget *icon = gtk_image_new_from_icon_name("audio-volume-high-symbolic");
    gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);

    pb->volume_scale = GTK_SCALE(gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01));
    gtk_scale_set_draw_value(pb->volume_scale, FALSE);
    gtk_widget_set_size_request(GTK_WIDGET(pb->volume_scale), scale_width, -1);
    gtk_widget_set_valign(GTK_WIDGET(pb->volume_scale), GTK_ALIGN_CENTER);
    gtk_range_set_value(GTK_RANGE(pb->volume_scale), player_get_volume(pb->player));
    g_signal_connect(pb->volume_scale, "value-changed", G_CALLBACK(on_volume_changed), pb);

    gtk_box_append(GTK_BOX(pb->volume_box), icon);
    gtk_box_append(GTK_BOX(pb->volume_box), GTK_WIDGET(pb->volume_scale));
    return pb->volume_box;
}

/* ===================== нижний бар (3 колонки / компакт) ===================== */

static void place(GtkWidget *grid, GtkWidget *child, int col, int row, int col_span, gboolean visible) {
    gtk_grid_attach(GTK_GRID(grid), child, col, row, col_span, 1);
    gtk_widget_set_visible(child, visible);
}

static void apply_mode(PlayerBar *pb, LayoutMode mode) {
    GtkWidget *children[3] = { pb->info_box, pb->center_box, pb->volume_box };
    /* gtk_grid_remove() снимает единственную ссылку и уничтожил бы плавающие
     * виджеты — держим свою ссылку на время переноса, иначе повторный attach
     * работал бы с висячими указателями. */
    for (int i = 0; i < 3; i++) {
        if (gtk_widget_get_parent(children[i]) == pb->content) {
            g_object_ref(children[i]);
            gtk_grid_remove(GTK_GRID(pb->content), children[i]);
        } else {
            children[i] = NULL;
        }
    }

    if (mode == LAYOUT_WIDE) {
        place(pb->content, pb->info_box, 0, 0, 1, TRUE);
        place(pb->content, pb->center_box, 1, 0, 1, TRUE);
        place(pb->content, pb->volume_box, 2, 0, 1, TRUE);
    } else {
        place(pb->content, pb->info_box, 0, 0, 3, TRUE);
        place(pb->content, pb->center_box, 0, 1, 3, FALSE);
        place(pb->content, pb->volume_box, 0, 2, 3, FALSE);
    }

    for (int i = 0; i < 3; i++) {
        if (children[i]) {
            g_object_unref(children[i]);
        }
    }
}

static void create_playerbar_popup(GtkMenuButton *button, gpointer user_data) {
    PlayerBar *pb = user_data;
    Track *cur = player_get_current_track(pb->player);
    if (!cur) return;

    GtkWidget *popover = track_menu_popover_new(cur, TRACK_CONTEXT_PLAYER_BAR, pb->player);
    gtk_menu_button_set_popover(button, popover);
    track_menu_detach_on_close(popover, GTK_WIDGET(button));
}

static GtkWidget *build_bar_content(PlayerBar *pb) {
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_hexpand(grid, TRUE);

    /* Обложка + название/исполнитель */
    pb->info_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(pb->info_box, GTK_ALIGN_FILL);
    gtk_widget_set_valign(pb->info_box, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(pb->info_box, TRUE);

    pb->cover_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_valign(pb->cover_box, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pb->info_box), pb->cover_box);

    /* Название и исполнитель — друг под другом; сердечко и меню трека стоят на
     * той же строке справа от этого блока, поэтому входят в info_box, а не в
     * строку названия. */
    GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_valign(text, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(text, TRUE);

    pb->title_label = GTK_LABEL(gtk_label_new(""));
    gtk_widget_set_hexpand(GTK_WIDGET(pb->title_label), TRUE);
    gtk_label_set_xalign(pb->title_label, 0.0);
    gtk_label_set_ellipsize(pb->title_label, PANGO_ELLIPSIZE_END);

    pb->artist_label = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(pb->artist_label), "dim-label");
    gtk_widget_add_css_class(GTK_WIDGET(pb->artist_label), "caption");
    gtk_widget_set_hexpand(GTK_WIDGET(pb->artist_label), TRUE);
    gtk_label_set_xalign(pb->artist_label, 0.0);
    gtk_label_set_ellipsize(pb->artist_label, PANGO_ELLIPSIZE_END);

    gtk_box_append(GTK_BOX(text), GTK_WIDGET(pb->title_label));
    gtk_box_append(GTK_BOX(text), GTK_WIDGET(pb->artist_label));
    gtk_box_append(GTK_BOX(pb->info_box), text);

    /* Кнопка меню трека на одной строке с названием и исполнителем. Меню
     * строится лениво по текущему треку и пересобирается при каждом открытии. */
    pb->title_menu_btn = track_menu_button_new();
    gtk_widget_set_visible(pb->title_menu_btn, FALSE);
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(pb->title_menu_btn),
                                          create_playerbar_popup, pb, NULL);

    /* Сердечко слева от кнопки меню, на той же строке. */
    pb->favorite_btn = track_favorite_button_new(NULL);
    gtk_widget_set_visible(pb->favorite_btn, FALSE);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_valign(actions, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(actions), pb->favorite_btn);
    gtk_box_append(GTK_BOX(actions), pb->title_menu_btn);
    gtk_box_append(GTK_BOX(pb->info_box), actions);

    /* Правый клик и долгое нажатие по данным трека открывают то же меню. */
    track_menu_add_triggers(pb->info_box, pb->title_menu_btn);

    /* Перемотка + кнопки */
    pb->center_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_halign(pb->center_box, GTK_ALIGN_FILL);
    gtk_widget_set_valign(pb->center_box, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(pb->center_box, TRUE);
    gtk_box_append(GTK_BOX(pb->center_box), build_seek_row(pb));
    gtk_box_append(GTK_BOX(pb->center_box), build_controls_row(pb, 12, 64));

    /* Громкость + кнопка вызова очереди (правее ползунка). */
    build_volume_row(pb, 120);
    pb->queue_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(pb->queue_btn), "view-list-symbolic");
    gtk_widget_set_tooltip_text(pb->queue_btn, _("Очередь"));
    gtk_widget_add_css_class(pb->queue_btn, "flat");
    gtk_widget_set_valign(pb->queue_btn, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(pb->volume_box), pb->queue_btn);
    gtk_widget_set_halign(pb->volume_box, GTK_ALIGN_END);

    return grid;
}

/* ===================== полноэкранный плеер ===================== */

/* Переключает содержимое развёрнутого плеера между «сейчас играет» и очередью.
 * Громкость и сама кнопка очереди находятся вне стека и остаются на месте. */
static void on_fullscreen_queue_toggled(GtkToggleButton *btn, gpointer user_data) {
    PlayerBar *pb = user_data;
    if (!pb->stack) return;
    gtk_stack_set_visible_child_name(GTK_STACK(pb->stack),
        gtk_toggle_button_get_active(btn) ? "queue" : "playing");
}

static GtkWidget *build_fullscreen_content(PlayerBar *pb) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 34);   /* под ручку-«драгхэндл» */
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);

    /* Страница «сейчас играет». */
    GtkWidget *playing = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);

    /* Большая обложка занимает всё доступное место. */
    pb->cover_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(pb->cover_box, TRUE);
    gtk_widget_set_vexpand(pb->cover_box, TRUE);
    gtk_box_append(GTK_BOX(playing), pb->cover_box);

    /* Название и исполнитель — друг под другом, а сердечко и меню трека — на
     * одной строке с ними справа; вся группа центрируется по горизонтали. */
    GtkWidget *meta_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(meta_row, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(meta_row, GTK_ALIGN_CENTER);
    /* Небольшой отступ между обложкой и названием трека. */
    gtk_widget_set_margin_top(meta_row, 12);

    GtkWidget *text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_valign(text, GTK_ALIGN_CENTER);

    pb->title_label = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(pb->title_label), "title-3");
    gtk_label_set_xalign(pb->title_label, 0.5);
    gtk_label_set_justify(pb->title_label, GTK_JUSTIFY_CENTER);
    gtk_label_set_ellipsize(pb->title_label, PANGO_ELLIPSIZE_END);
    gtk_label_set_lines(pb->title_label, 2);
    gtk_box_append(GTK_BOX(text), GTK_WIDGET(pb->title_label));

    pb->artist_label = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(pb->artist_label), "dim-label");
    gtk_label_set_xalign(pb->artist_label, 0.5);
    gtk_label_set_ellipsize(pb->artist_label, PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(text), GTK_WIDGET(pb->artist_label));

    gtk_box_append(GTK_BOX(meta_row), text);

    /* Кнопки «сердечко» и «меню трека» — на одной строке с названием и
     * исполнителем, вертикально по центру блока. */
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_valign(actions, GTK_ALIGN_CENTER);

    pb->favorite_btn = track_favorite_button_new(NULL);
    gtk_widget_set_visible(pb->favorite_btn, FALSE);

    pb->title_menu_btn = track_menu_button_new();
    gtk_widget_set_visible(pb->title_menu_btn, FALSE);
    gtk_menu_button_set_create_popup_func(GTK_MENU_BUTTON(pb->title_menu_btn),
                                          create_playerbar_popup, pb, NULL);

    gtk_box_append(GTK_BOX(actions), pb->favorite_btn);
    gtk_box_append(GTK_BOX(actions), pb->title_menu_btn);
    gtk_box_append(GTK_BOX(meta_row), actions);

    gtk_box_append(GTK_BOX(playing), meta_row);

    GtkWidget *seek = build_seek_row(pb);
    gtk_box_append(GTK_BOX(playing), seek);

    GtkWidget *controls = build_controls_row(pb, 24, 88);
    gtk_box_append(GTK_BOX(playing), controls);

    /* Прокрутка: высоту шторки задаёт корневой контейнер (фиксированные ~80%
     * окна, см. denchiku_player_bar_root_measure), а здесь лишь включаем
     * вертикальную прокрутку содержимого, если оно не влезло. */
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), playing);

    /* Очередь подменяет собой содержимое плеера. Размер стека — по видимой
     * странице (не «по самой большой»), иначе очередь задавала бы минимум высоты
     * и на низком окне шторка не ужималась бы. */
    pb->queue_view = queue_view_new(pb->player, TRUE);
    pb->stack = gtk_stack_new();
    gtk_stack_set_vhomogeneous(GTK_STACK(pb->stack), FALSE);
    gtk_stack_set_hhomogeneous(GTK_STACK(pb->stack), FALSE);
    gtk_stack_add_named(GTK_STACK(pb->stack), scroll, "playing");
    gtk_stack_add_named(GTK_STACK(pb->stack), queue_view_get_widget(pb->queue_view), "queue");
    gtk_widget_set_hexpand(pb->stack, TRUE);
    gtk_widget_set_vexpand(pb->stack, TRUE);
    gtk_stack_set_visible_child_name(GTK_STACK(pb->stack), "playing");
    gtk_box_append(GTK_BOX(box), pb->stack);

    /* Громкость и кнопка очереди остаются на месте на обеих страницах. */
    build_volume_row(pb, 220);
    gtk_widget_set_halign(pb->volume_box, GTK_ALIGN_CENTER);

    pb->queue_btn = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(pb->queue_btn), "view-list-symbolic");
    gtk_widget_set_tooltip_text(pb->queue_btn, _("Очередь"));
    gtk_widget_add_css_class(pb->queue_btn, "flat");
    gtk_widget_set_valign(pb->queue_btn, GTK_ALIGN_CENTER);
    g_signal_connect(pb->queue_btn, "toggled",
                     G_CALLBACK(on_fullscreen_queue_toggled), pb);
    gtk_box_append(GTK_BOX(pb->volume_box), pb->queue_btn);

    gtk_box_append(GTK_BOX(box), pb->volume_box);

    return box;
}

/* ===================== общее ===================== */

static void set_cover(PlayerBar *pb, const char *path) {
    if (g_strcmp0(pb->cover_path, path) == 0) return;

    g_free(pb->cover_path);
    pb->cover_path = g_strdup(path);

    GtkWidget *old = gtk_widget_get_first_child(pb->cover_box);
    if (old) {
        gtk_box_remove(GTK_BOX(pb->cover_box), old);
    }

    GtkWidget *cover = (pb->variant == PLAYER_BAR_VARIANT_FULLSCREEN)
        ? ui_create_cover_picture(path, FULL_COVER_SIZE)
        : ui_create_cover_widget(path, COVER_SIZE);
    gtk_box_append(GTK_BOX(pb->cover_box), cover);

    /* Смена трека не меняет раскладку, поэтому allocate не сработает: явно
     * перезапрашиваем обложку под уже выделенную область развёрнутого плеера. */
    if (pb->variant == PLAYER_BAR_VARIANT_FULLSCREEN) {
        pb->cover_decode_size = 0;
        player_bar_schedule_cover_size(pb);
    }

    /* Обновляем размытый фон на основе новой обложки. */
    DenchikuPlayerBarRoot *root = DENCHIKU_PLAYER_BAR_ROOT(pb->widget);
    g_clear_object(&root->background);
    if (path && *path) {
        root->background = ui_create_cover_texture(path, BACKGROUND_SIZE);
    }
    gtk_widget_queue_draw(pb->widget);
}

PlayerBar *player_bar_new(Player *player, PlayerBarVariant variant) {
    PlayerBar *pb = g_new0(PlayerBar, 1);
    pb->player = player;
    pb->variant = variant;

    DenchikuPlayerBarRoot *root = g_object_new(DENCHIKU_TYPE_PLAYER_BAR_ROOT, NULL);
    root->bar = pb;
    gtk_widget_set_overflow(GTK_WIDGET(root), GTK_OVERFLOW_HIDDEN);

    GtkWidget *content = (variant == PLAYER_BAR_VARIANT_FULLSCREEN)
        ? build_fullscreen_content(pb)
        : build_bar_content(pb);

    root->content = content;
    gtk_widget_set_parent(content, GTK_WIDGET(root));

    pb->content = content;
    pb->widget = GTK_WIDGET(root);

    if (variant == PLAYER_BAR_VARIANT_BAR) {
        /* Стартуем в компактном виде: он безопасен на любой ширине и не даёт
         * сетке широкого бара измеряться на ширине меньше минимума до того, как
         * станет известна реальная ширина (затем layout подстроится в idle). */
        pb->mobile_requested = FALSE;
        pb->alloc_width = 0;
        apply_mode(pb, LAYOUT_COMPACT);
        pb->layout_mode = LAYOUT_COMPACT;
        /* Бар показывается только когда есть что играть. */
        gtk_widget_set_visible(pb->widget, FALSE);
    }

    pb->timer_id = g_timeout_add(250, on_progress_tick, pb);
    return pb;
}

GtkWidget *player_bar_get_widget(PlayerBar *pb) {
    return pb->widget;
}

GtkWidget *player_bar_get_queue_button(PlayerBar *pb) {
    return pb->queue_btn;
}

/* Возвращает развёрнутый плеер со страницы очереди к «сейчас играет»
 * (например, при сворачивании шторки). */
void player_bar_close_queue(PlayerBar *pb) {
    if (pb && pb->queue_btn && pb->stack) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pb->queue_btn), FALSE);
    }
}



/* Перестраивает меню трека под текущий трек (меню зависит от него). */
static void update_track_menu(PlayerBar *pb) {
    if (!pb->title_menu_btn) return;

    Track *cur = player_get_current_track(pb->player);
    gtk_widget_set_visible(pb->title_menu_btn, cur != NULL);

    if (pb->favorite_btn) {
        track_favorite_button_set_uri(pb->favorite_btn, cur ? cur->uri : NULL);
        gtk_widget_set_visible(pb->favorite_btn, cur != NULL);
    }
}

void player_bar_refresh(PlayerBar *pb) {
    gtk_button_set_icon_name(pb->play_pause_btn,
        player_is_playing(pb->player) ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");

    if (pb->shuffle_btn) {
        pb->updating_controls = TRUE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pb->shuffle_btn),
                                     player_get_shuffle(pb->player));
        pb->updating_controls = FALSE;
    }

    if (pb->repeat_btn) {
        PlayerRepeatMode mode = player_get_repeat(pb->player);
        gtk_button_set_icon_name(GTK_BUTTON(pb->repeat_btn),
            mode == PLAYER_REPEAT_ONE ? "media-playlist-repeat-song-symbolic"
                                      : "media-playlist-repeat-symbolic");
        if (mode == PLAYER_REPEAT_OFF) {
            gtk_widget_remove_css_class(pb->repeat_btn, "accent");
            gtk_widget_set_tooltip_text(pb->repeat_btn, _("Повтор выключен"));
        } else if (mode == PLAYER_REPEAT_ALL) {
            gtk_widget_add_css_class(pb->repeat_btn, "accent");
            gtk_widget_set_tooltip_text(pb->repeat_btn, _("Повтор очереди"));
        } else {
            gtk_widget_add_css_class(pb->repeat_btn, "accent");
            gtk_widget_set_tooltip_text(pb->repeat_btn, _("Повтор трека"));
        }
    }

    update_track_menu(pb);

    /* Громкость хранит плеер; синхронизируем ползунок, чтобы бар и развёрнутый
     * плеер всегда показывали один уровень. Флаг гасит обработчик value-changed,
     * иначе программная установка снова вызвала бы player_set_volume. */
    if (pb->volume_scale) {
        pb->updating_controls = TRUE;
        gtk_range_set_value(GTK_RANGE(pb->volume_scale), player_get_volume(pb->player));
        pb->updating_controls = FALSE;
    }

    /* Встроенная панель очереди развёрнутого плеера. */
    if (pb->queue_view) {
        queue_view_refresh(pb->queue_view);
    }

    /* Пустая очередь — возвращаемся к странице «сейчас играет»: смотреть в
     * пустой список нечего. */
    if (pb->stack) {
        GPtrArray *queue = player_get_queue(pb->player);
        if ((!queue || queue->len == 0) &&
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pb->queue_btn))) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pb->queue_btn), FALSE);
        }
    }

    Track *cur = player_get_current_track(pb->player);
    if (cur) {
        char *markup = g_markup_printf_escaped("<b>%s</b>", cur->title);
        gtk_label_set_markup(pb->title_label, markup);
        g_free(markup);
        gtk_widget_set_tooltip_text(GTK_WIDGET(pb->title_label), cur->title);
        gtk_label_set_text(pb->artist_label, cur->artist);
        set_cover(pb, cur->cover_path);
        gtk_widget_set_sensitive(GTK_WIDGET(pb->seek_scale), TRUE);
        if (pb->variant == PLAYER_BAR_VARIANT_BAR) {
            gtk_widget_set_visible(pb->widget, TRUE);
        }
    } else {
        gtk_label_set_text(pb->title_label, "");
        gtk_widget_set_tooltip_text(GTK_WIDGET(pb->title_label), NULL);
        gtk_label_set_text(pb->artist_label, "");
        set_cover(pb, NULL);
        gtk_widget_set_sensitive(GTK_WIDGET(pb->seek_scale), FALSE);
        gtk_label_set_text(pb->pos_label, "0:00");
        gtk_label_set_text(pb->dur_label, "0:00");
        if (pb->variant == PLAYER_BAR_VARIANT_BAR) {
            gtk_widget_set_visible(pb->widget, FALSE);
        }
    }
}

void player_bar_free(PlayerBar *pb) {
    if (!pb) return;
    if (pb->timer_id > 0) {
        g_source_remove(pb->timer_id);
    }
    if (pb->mode_idle_id > 0) {
        g_source_remove(pb->mode_idle_id);
    }
    if (pb->cover_idle_id > 0) {
        g_source_remove(pb->cover_idle_id);
    }
    if (pb->queue_view) {
        queue_view_free(pb->queue_view);
    }
    g_free(pb->cover_path);
    g_free(pb);
}
