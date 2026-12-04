#include "android_permissions.h"
#include "cache.h"
#include "player.h"
#include "settings.h"
#include "stats.h"
#include "ui/window.h"
#include <adwaita.h>
#include <glib/gi18n.h>
#include <gst/gst.h>
#include <locale.h>

#ifdef G_OS_WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

typedef struct {
    Player *player;
    GtkWidget *window;
} AppContext;

static void on_quit_action(GSimpleAction *action, GVariant *param, gpointer user_data) {
    (void)action;
    (void)param;
    /* Закрываем окно, чтобы сработал обработчик close-request и состояние
     * сессии сохранилось; если окон нет — выходим напрямую. */
    GtkApplication *app = GTK_APPLICATION(user_data);
    GList *windows = gtk_application_get_windows(app);
    if (windows) {
        gtk_window_close(GTK_WINDOW(windows->data));
    } else {
        g_application_quit(G_APPLICATION(app));
    }
}

typedef struct {
    GtkWidget *window;
    GPtrArray *tracks;
} RestoreContext;

static gboolean restore_session_idle(gpointer data) {
    RestoreContext *rc = data;
    main_window_restore_session(rc->window, rc->tracks);
    g_ptr_array_unref(rc->tracks);
    g_free(rc);
    return G_SOURCE_REMOVE;
}

static void on_activate(AdwApplication *app, gpointer user_data) {
    AppContext *ctx = user_data;

    /* Приложение одноэкземплярное: повторный запуск должен лишь показать уже
     * открытое окно. Иначе создаётся второе окно, общие глобальные колбэки
     * (состояние игрока, меню трека) начинают указывать на новое окно, а при
     * закрытии одного из них остаются висячими — это приводило к обращениям к
     * освобождённым данным (например, «Child name 'grid' not found in GtkStack»). */
    GList *windows = gtk_application_get_windows(GTK_APPLICATION(app));
    if (windows) {
        gtk_window_present(GTK_WINDOW(windows->data));
        return;
    }

    /* Иконки-сердечки (контур/закрашенное) лежат в ресурсах приложения. */
    gtk_icon_theme_add_resource_path(
        gtk_icon_theme_get_for_display(gdk_display_get_default()),
        "/org/svyata/denchiku/icons");

    ctx->window = main_window_new(app, ctx->player);
    gtk_window_present(GTK_WINDOW(ctx->window));

    GPtrArray *cached = cache_load_tracks();
    if (cached) {
        main_window_set_tracks(ctx->window, cached);
        /* Восстанавливаем сессию после первой раскладки окна: наполнение
         * виртуализированной очереди до первого выделения размеров вызывало
         * переполнение минимумов при первичной раскладке. */
        RestoreContext *rc = g_new0(RestoreContext, 1);
        rc->window = ctx->window;
        rc->tracks = g_ptr_array_ref(cached);
        g_idle_add(restore_session_idle, rc);
        g_ptr_array_unref(cached);
    }

    /* Первичный скан; после него окно само включает слежение за папками. */
    main_window_start_scan(ctx->window, TRUE);

#ifdef __ANDROID__
    /* Без этого разрешения сканер не увидит файлы на внешнем хранилище.
     * Активность к этому моменту уже создана GTK-рантаймом. */
    denchiku_android_request_audio_permission();
#endif
}

#ifdef G_OS_WIN32
/* На Windows приложение распространяется как набор файлов рядом с exe.
 * Каталоги данных (тема иконок, схемы GSettings) и плагинов GStreamer задаём
 * относительно расположения самого exe — иначе GTK и GStreamer их не найдут.
 * На Linux функция пустая и на сборку не влияет. */
static void setup_windows_bundle_dirs(void) {
    wchar_t wpath[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, wpath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;

    char *exe_path = g_utf16_to_utf8((const gunichar2 *)wpath, -1, NULL, NULL, NULL);
    if (exe_path == NULL) return;
    char *exe_dir = g_path_get_dirname(exe_path);
    g_free(exe_path);

    /* Плагины GStreamer: playbin, discoverer, декодеры и вывод звука. */
    char *gst_plugins = g_build_filename(exe_dir, "lib", "gstreamer-1.0", NULL);
    if (g_file_test(gst_plugins, G_FILE_TEST_IS_DIR)) {
        g_setenv("GST_PLUGIN_PATH", gst_plugins, TRUE);
        g_setenv("GST_PLUGIN_SYSTEM_PATH", gst_plugins, TRUE);
    }
    g_free(gst_plugins);

    char *gst_scanner = g_build_filename(exe_dir, "gst-plugin-scanner.exe", NULL);
    if (g_file_test(gst_scanner, G_FILE_TEST_EXISTS))
        g_setenv("GST_PLUGIN_SCANNER", gst_scanner, TRUE);
    g_free(gst_scanner);

    /* Тема иконок Adwaita ищется в $XDG_DATA_DIRS/icons. */
    char *share = g_build_filename(exe_dir, "share", NULL);
    if (g_file_test(share, G_FILE_TEST_IS_DIR))
        g_setenv("XDG_DATA_DIRS", share, TRUE);
    g_free(share);

    char *schemas = g_build_filename(exe_dir, "share", "glib-2.0", "schemas", NULL);
    if (g_file_test(schemas, G_FILE_TEST_IS_DIR))
        g_setenv("GSETTINGS_SCHEMA_DIR", schemas, TRUE);
    g_free(schemas);

    g_free(exe_dir);
}
#else
static void setup_windows_bundle_dirs(void) {}
#endif

int main(int argc, char **argv) {
    /* Локализация: язык берём из окружения, каталог переводов — из LOCALEDIR.
     * Строки в исходниках русские (msgid), английский и немецкий — в po/. */
    setlocale(LC_ALL, "");
    bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);

    setup_windows_bundle_dirs();
    gst_init(&argc, &argv);

    AppContext ctx = {0};
    ctx.player = player_new();

    /* Настройки tag-splitting нужны до построения группировки медиатеки. */
    settings_load();
    /* Статистика прослушиваний — до запуска воспроизведения. */
    stats_load();

    AdwApplication *app = adw_application_new("org.svyata.denchiku", G_APPLICATION_DEFAULT_FLAGS);

    /* Действие выхода по Ctrl+Q */
    const GActionEntry app_entries[] = {
        { "quit", on_quit_action, NULL, NULL, NULL, {0} }
    };
    g_action_map_add_action_entries(G_ACTION_MAP(app), app_entries, G_N_ELEMENTS(app_entries), app);

    /* Назначение комбинаций клавиш */
    const char *refresh_accels[]   = { "F5", "<Primary>r", NULL };
    const char *search_accels[]    = { "<Primary>f", NULL };
    const char *settings_accels[]  = { "<Primary>comma", NULL };
    const char *shortcuts_accels[] = { "<Primary>question", NULL };
    const char *quit_accels[]      = { "<Primary>q", NULL };

    gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.refresh", refresh_accels);
    gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.search", search_accels);
    gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.settings", settings_accels);
    gtk_application_set_accels_for_action(GTK_APPLICATION(app), "win.shortcuts", shortcuts_accels);
    gtk_application_set_accels_for_action(GTK_APPLICATION(app), "app.quit", quit_accels);

    g_signal_connect(app, "activate", G_CALLBACK(on_activate), &ctx);

    int status = g_application_run(G_APPLICATION(app), argc, argv);

    cache_flush();
    g_object_unref(app);
    player_free(ctx.player);

    return status;
}