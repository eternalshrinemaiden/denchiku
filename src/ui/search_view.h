#pragma once
#include "player.h"
#include <adwaita.h>

/* Раздел «Поиск» по медиатеке в духе Spotify: живой поиск с секциями
 * «Лучший результат», «Альбомы», «Исполнители», «Жанры» и виртуальным списком
 * треков. Страница живёт в общем content_stack окна рядом с остальными
 * разделами и владеет собственным стеком навигации — страницы альбома и
 * исполнителя открываются внутри него, не уводя пользователя из поиска. */

typedef struct _SearchView SearchView;

/* «Назад» из корня поиска: окно возвращает предыдущий раздел. */
typedef void (*SearchViewCloseFn)(gpointer user_data);
/* Клик по жанровому чипу: окно переключает вкладку «Жанры» с этим жанром. */
typedef void (*SearchViewOpenGenreFn)(const char *genre, gpointer user_data);

SearchView *search_view_new(Player *player, AdwOverlaySplitView *split_view);
GtkWidget  *search_view_get_widget(SearchView *sv);

/* Обновляет ссылку на медиатеку (пересобирает индекс поиска). */
void        search_view_set_tracks(SearchView *sv, GPtrArray *tracks);

/* Показывает корень поиска и ставит фокус в поле ввода. Если initial_query
 * задан — подставляет его и сразу выполняет поиск. */
void        search_view_activate(SearchView *sv, const char *initial_query);

/* Пересобирает результаты по текущему запросу (после смены tag-splitting:
 * группировка исполнителей и жанров зависит от настроек). */
void        search_view_refresh(SearchView *sv);

/* Подсвечивает играющий трек в списке результатов. */
void        search_view_refresh_playing(SearchView *sv, const char *playing_uri);

/* Открывает альбом/исполнителя в стеке поиска (вызывается окном из меню трека). */
void        search_view_open_album(SearchView *sv, const char *album, const char *album_artist);
void        search_view_open_artist(SearchView *sv, const char *artist);

void        search_view_set_close_cb(SearchView *sv, SearchViewCloseFn cb, gpointer user_data);
void        search_view_set_open_genre_cb(SearchView *sv, SearchViewOpenGenreFn cb,
                                          gpointer user_data);

void        search_view_free(SearchView *sv);
