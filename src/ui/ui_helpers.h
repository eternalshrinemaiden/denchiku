#pragma once
#include "player.h"
#include "track_menu.h"
#include <adwaita.h>

/* Обёртка вокруг одного дочернего виджета, которая не задаёт минимальную ширину
 * содержимого (натуральную ширину сохраняет). Нужна, чтобы AdwBottomSheet не
 * требовал ширины больше, чем есть в окне: боковые панели внутри содержимого
 * складывают свои минимумы, и на узком окне шторка упирается в предел. */
GtkWidget *ui_create_min_width_bin(GtkWidget *child);

/* Обёртка, жёстко задающая квадратный размер size×size: обложки (GtkFrame +
 * GtkPicture) наследуют натуральный размер текстуры, поэтому в обычном
 * контейнере квадрат превращается в прямоугольник, а круглый аватар — в овал. */
GtkWidget *ui_create_fixed_size_bin(GtkWidget *child, int size);

/* Общий приём «не задавать минимальную ширину»: измеряет ребёнка и обнуляет
 * минимальную ширину по горизонтали (натуральную сохраняет). Используется
 * обёртками, которые не должны раздувать минимум AdwBottomSheet. */
void       ui_measure_min_width(GtkWidget *child, GtkOrientation orientation, int for_size,
                                int *minimum, int *natural,
                                int *minimum_baseline, int *natural_baseline);

/* Строка навигации для боковой панели: иконка + подпись. page_id сохраняется в
 * данных строки и используется при переключении раздела. */
GtkWidget *ui_create_sidebar_row(const char *page_id, const char *title, const char *icon_name);

/* Содержимое строки боковой панели (иконка + подпись) без самой строки:
 * используется и для навигационных строк, и для кнопки создания плейлиста. */
GtkWidget *ui_create_sidebar_row_content(const char *title, const char *icon_name);

/* Подзаголовок раздела боковой панели («Медиатека», «Треки», «Плейлисты»).
 * Строка не выбирается и не активируется; suffix (может быть NULL) добавляется
 * справа — так у подзаголовка «Плейлисты» живёт кнопка создания. */
GtkWidget *ui_create_sidebar_section_header(const char *title, GtkWidget *suffix);
void       ui_set_row_playing(AdwActionRow *row, gboolean is_playing);

GtkWidget *ui_create_content_header(AdwOverlaySplitView *split_view);

/* Связанная группа «Воспроизвести» (акцентная иконка) + «Перемешать»
 * (переключатель): визуально единый split-button. Возвращает контейнер для
 * шапки; указатели на обе кнопки отдаются через out-параметры (любой может быть
 * NULL), чтобы вызывающий подключил свои обработчики. */
GtkWidget *ui_create_play_shuffle_group(GtkWidget **out_play_btn,
                                        GtkWidget **out_shuffle_btn);
GtkWidget *ui_create_cover_widget(const char *cover_path, int size);
/* То же, но с обрезкой по кругу (обложки исполнителей). */
GtkWidget *ui_create_round_cover_widget(const char *cover_path, int size);
/* Вешает на произвольный контейнер с обложкой стиль круглой обрезки. */
void       ui_make_cover_round(GtkWidget *widget);

/* Обложка, заполняющая выделенное место (для полноэкранного плеера):
 * GtkPicture с сохранением пропорций, растягивается по ширине/высоте. */
GtkWidget *ui_create_cover_picture(const char *cover_path, int size);

/* Перезапрашивает обложку для уже созданного ui_create_cover_picture под новый
 * размер (CSS-пиксели). Нужно развёрнутому плееру: его обложка масштабируется
 * вместе с окном, и фиксированного размера декодирования недостаточно — иначе на
 * большом окне картинка растягивается и мылится. */
void       ui_cover_picture_resize(GtkWidget *pic, const char *cover_path, int size);

/* Снимает незавершённый асинхронный запрос обложки при отвязке строки (прокрутка
 * унесла её с экрана): такая обложка не декодируется и не кэшируется. Принимает
 * как саму картинку, так и виджет-обёртку вокруг неё. */
void ui_detach_cover(GtkWidget *widget);

/* Синхронно декодирует уменьшенную обложку в текстуру (для размытого фона).
 * Возвращает NULL, если обложки нет или её не удалось прочитать. */
GdkTexture *ui_create_cover_texture(const char *cover_path, int size);

/* Доминирующий цвет обложки (для цветного фона страницы альбома). Возвращает
 * FALSE, если обложку не удалось прочитать. Результат кэшируется по пути
 * обложки; кэш сбрасывает ui_dominant_color_cache_clear(). */
gboolean   ui_cover_dominant_color(const char *cover_path, GdkRGBA *out);

/* Сбрасывает кэш доминирующего цвета обложек (см. ui_cover_dominant_color).
 * Вызывается при смене снимка медиатеки, чтобы кэш не накапливал обложки
 * удалённых/изменённых альбомов. */
void       ui_dominant_color_cache_clear(void);

/* Длительность трека «М:СС» или «Ч:ММ:СС»; «—» для неизвестной (0). Возвращает
 * новую строку (g_free). Общий формат для строк списков и страницы альбома,
 * чтобы один трек везде показывался одинаково. */
char      *ui_format_duration(guint seconds);

/* Удерживает ссылку на исходный массив треков, пока жив виджет (список подстраницы).
 * Иначе после пересканирования библиотеки подстраница остаётся с висячими указателями. */
void       ui_pin_tracks_reference(GtkWidget *widget, GPtrArray *tracks);

gint       ui_compare_tracks_by_number(gconstpointer a, gconstpointer b);

/* Треки одного альбома (совпадение album и album_artist) в порядке номеров.
 * Возвращает GPtrArray заимствованных Track* (владеет только массивом; вызывающий
 * освобождает через g_ptr_array_unref). Общая точка для страницы альбома и меню
 * карточки, чтобы набор треков не расходился. Набор берётся из индекса
 * «альбом→треки», который строится один раз на снимок медиатеки; после
 * обновления медиатеки вызовите ui_album_index_invalidate(). */
GPtrArray *ui_collect_album_tracks(GPtrArray *all_tracks, const char *album,
                                   const char *album_artist);

/* Сбрасывает индекс «альбом→треки» (см. ui_collect_album_tracks). Вызывается
 * при смене снимка медиатеки, чтобы индекс не показывал устаревший состав. */
void       ui_album_index_invalidate(void);

/* Размер обложки-миниатюры слева от названия трека в строке списка. */
#define UI_ROW_COVER_SIZE 32

void       ui_highlight_playing_in_list(GtkListBox *list, const char *playing_uri);

/* Обновляет подсветку в списках, зарегистрированных на странице под ключом
 * "playing-listboxes" (GPtrArray<GtkListBox*>). Используется разделами, которые
 * открывают страницы альбома/исполнителя внутри своего стека навигации. */
void       ui_highlight_playing_on_page(GtkWidget *page, const char *playing_uri);
