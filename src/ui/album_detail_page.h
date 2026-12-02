#pragma once
#include "player.h"
#include <adwaita.h>

/* Открытие другого альбома (карточки секции «другие альбомы»). Регистрируется
 * окном: альбом открывается в текущем разделе. */
typedef void (*AlbumOpenAlbumFn)(const char *album, const char *album_artist,
                                 gpointer user_data);
void album_detail_page_set_open_album_cb(AlbumOpenAlbumFn cb, gpointer user_data);

/* Открытие страницы исполнителя (клик по имени в шапке или по исполнителям
 * секций). Регистрируется окном. */
typedef void (*AlbumOpenArtistFn)(const char *artist, gpointer user_data);
void album_detail_page_set_open_artist_cb(AlbumOpenArtistFn cb, gpointer user_data);

/* Клик по жанровому чипу в шапке: переход на вкладку «Жанры» с этим жанром.
 * Регистрируется окном. */
typedef void (*AlbumOpenGenreFn)(const char *genre, gpointer user_data);
void album_detail_page_set_open_genre_cb(AlbumOpenGenreFn cb, gpointer user_data);

/* Кнопка-карандаш в шапке альбома: открывает все треки альбома (GPtrArray<Track*>)
 * во внешнем редакторе тегов. Регистрируется окном. */
typedef void (*AlbumEditTagsFn)(GPtrArray *tracks, gpointer user_data);
void album_detail_page_set_edit_tags_cb(AlbumEditTagsFn cb, gpointer user_data);

AdwNavigationPage *album_detail_page_create(Player *player,
                                            GPtrArray *all_tracks,
                                            const char *album_name,
                                            const char *album_artist,
                                            GtkListBox **out_track_list);

/* Сбрасывает кэш построенных страниц альбома. Вызывается при обновлении
 * медиатеки и смене tag-splitting: иначе переиспользованная страница показала бы
 * устаревший состав треков и секции «другие альбомы». */
void album_detail_page_cache_clear(void);

/* Оборачивает верхний вид (toolbar_view) в цветной градиентный фон, построенный
 * по доминирующему цвету обложки, — тот же приём, что и на странице альбома.
 * vadj — вертикальная прокрутка содержимого, к которой привязывается градиент
 * (может быть NULL). Возвращает виджет-обёртку для AdwNavigationPage. */
GtkWidget *color_page_wrap(GtkWidget *toolbar_view, GtkAdjustment *vadj,
                           const char *cover_path);