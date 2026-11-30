#pragma once
#include "player.h"
#include <adwaita.h>

GtkWidget *main_window_new(AdwApplication *app, Player *player);
void       main_window_set_tracks(GtkWidget *window, GPtrArray *tracks);
void       main_window_set_scanning(GtkWidget *window, gboolean scanning);
/* Запускает сканирование медиатеки. При watch_after после завершения скана
 * включается слежение за папками (используется для первичного запуска). */
void       main_window_start_scan(GtkWidget *window, gboolean watch_after);
/* Восстанавливает очередь и текущий трек из сохранённого состояния. Вызывать
 * после загрузки медиатеки (кэша). */
void       main_window_restore_session(GtkWidget *window, GPtrArray *tracks);
