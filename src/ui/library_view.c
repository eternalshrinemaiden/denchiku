#include "library_view.h"
#include "albums_view.h"
#include "artists_view.h"
#include "genres_view.h"
#include "tracks_view.h"
#include "track.h"

struct _LibraryView {
    Player *player;
    AlbumsView *albums;
    ArtistsView *artists;
    ArtistsView *album_artists; /* «Артисты альбомов» — только тег album_artist */
    AlbumsView *liked_albums;   /* «Любимые альбомы» */
    ArtistsView *liked_artists; /* «Любимые артисты» */
    GenresView *genres;
    TracksView *tracks;
    TracksView *singles; /* «Синглы» — треки без альбома */
};

LibraryView *library_view_new(Player *player, AdwOverlaySplitView *split_view) {
    LibraryView *lv = g_new0(LibraryView, 1);
    lv->player  = player;
    lv->albums  = albums_view_new(player, split_view, FALSE);
    lv->artists = artists_view_new(player, split_view, ARTISTS_VIEW_ALL);
    lv->album_artists = artists_view_new(player, split_view, ARTISTS_VIEW_ALBUM);
    lv->liked_albums  = albums_view_new(player, split_view, TRUE);
    lv->liked_artists = artists_view_new(player, split_view, ARTISTS_VIEW_LIKED);
    lv->genres  = genres_view_new(player, split_view);
    lv->tracks  = tracks_view_new(player, split_view, FALSE);
    lv->singles = tracks_view_new(player, split_view, TRUE);
    return lv;
}

void library_view_attach_to_stack(LibraryView *lv, GtkStack *stack) {
    gtk_stack_add_named(stack, albums_view_get_widget(lv->albums),   "albums");
    gtk_stack_add_named(stack, artists_view_get_widget(lv->artists), "artists");
    gtk_stack_add_named(stack, artists_view_get_widget(lv->album_artists), "album-artists");
    gtk_stack_add_named(stack, albums_view_get_widget(lv->liked_albums),   "favorite-albums");
    gtk_stack_add_named(stack, artists_view_get_widget(lv->liked_artists), "favorite-artists");
    gtk_stack_add_named(stack, genres_view_get_widget(lv->genres),   "genres");
    gtk_stack_add_named(stack, tracks_view_get_widget(lv->tracks),   "tracks");
    gtk_stack_add_named(stack, tracks_view_get_widget(lv->singles),  "singles");
}

void library_view_set_tracks(LibraryView *lv, GPtrArray *tracks) {
    albums_view_set_tracks(lv->albums, tracks);
    artists_view_set_tracks(lv->artists, tracks);
    artists_view_set_tracks(lv->album_artists, tracks);
    albums_view_set_tracks(lv->liked_albums, tracks);
    artists_view_set_tracks(lv->liked_artists, tracks);
    genres_view_set_tracks(lv->genres, tracks);
    tracks_view_set_tracks(lv->tracks, tracks);
    tracks_view_set_tracks(lv->singles, tracks);
}

void library_view_regroup_artists(LibraryView *lv, GPtrArray *tracks) {
    artists_view_set_tracks(lv->artists, tracks);
    artists_view_set_tracks(lv->album_artists, tracks);
    artists_view_set_tracks(lv->liked_artists, tracks);
}

void library_view_regroup_genres(LibraryView *lv, GPtrArray *tracks) {
    genres_view_set_tracks(lv->genres, tracks);
}

void library_view_select_genre(LibraryView *lv, const char *genre) {
    genres_view_select_genre(lv->genres, genre);
}

void library_view_refresh_playing(LibraryView *lv) {
    Track *cur = player_get_current_track(lv->player);
    const char *uri = cur ? cur->uri : NULL;

    albums_view_refresh_playing(lv->albums, uri);
    artists_view_refresh_playing(lv->artists, uri);
    artists_view_refresh_playing(lv->album_artists, uri);
    albums_view_refresh_playing(lv->liked_albums, uri);
    artists_view_refresh_playing(lv->liked_artists, uri);
    genres_view_refresh_playing(lv->genres, uri);
    tracks_view_refresh_playing(lv->tracks, uri);
    tracks_view_refresh_playing(lv->singles, uri);
}

void library_view_open_album(LibraryView *lv, const char *section,
                             const char *album, const char *album_artist) {
    /* Открываем альбом в том же разделе, где пользователь вызвал действие. */
    if (g_strcmp0(section, "artists") == 0) {
        artists_view_open_album(lv->artists, album, album_artist);
    } else if (g_strcmp0(section, "album-artists") == 0) {
        artists_view_open_album(lv->album_artists, album, album_artist);
    } else if (g_strcmp0(section, "favorite-artists") == 0) {
        artists_view_open_album(lv->liked_artists, album, album_artist);
    } else if (g_strcmp0(section, "favorite-albums") == 0) {
        albums_view_open_album(lv->liked_albums, album, album_artist);
    } else if (g_strcmp0(section, "genres") == 0) {
        genres_view_open_album(lv->genres, album, album_artist);
    } else if (g_strcmp0(section, "tracks") == 0) {
        tracks_view_open_album(lv->tracks, album, album_artist);
    } else if (g_strcmp0(section, "singles") == 0) {
        tracks_view_open_album(lv->singles, album, album_artist);
    } else {
        albums_view_open_album(lv->albums, album, album_artist);
    }
}

void library_view_open_artist(LibraryView *lv, const char *section, const char *artist) {
    /* Открываем страницу исполнителя в том же разделе, где пользователь вызвал
     * действие: вкладка не переключается, страница ложится в стек раздела. */
    if (g_strcmp0(section, "albums") == 0) {
        albums_view_open_artist(lv->albums, artist);
    } else if (g_strcmp0(section, "album-artists") == 0) {
        artists_view_open_artist(lv->album_artists, artist);
    } else if (g_strcmp0(section, "favorite-albums") == 0) {
        albums_view_open_artist(lv->liked_albums, artist);
    } else if (g_strcmp0(section, "favorite-artists") == 0) {
        artists_view_open_artist(lv->liked_artists, artist);
    } else if (g_strcmp0(section, "genres") == 0) {
        genres_view_open_artist(lv->genres, artist);
    } else if (g_strcmp0(section, "tracks") == 0) {
        tracks_view_open_artist(lv->tracks, artist);
    } else if (g_strcmp0(section, "singles") == 0) {
        tracks_view_open_artist(lv->singles, artist);
    } else {
        artists_view_open_artist(lv->artists, artist);
    }
}

ViewControls *library_view_get_view_controls(LibraryView *lv) {
    return albums_view_get_controls(lv->albums);
}

void library_view_free(LibraryView *lv) {
    if (!lv) return;
    albums_view_free(lv->albums);
    artists_view_free(lv->artists);
    artists_view_free(lv->album_artists);
    albums_view_free(lv->liked_albums);
    artists_view_free(lv->liked_artists);
    genres_view_free(lv->genres);
    tracks_view_free(lv->tracks);
    tracks_view_free(lv->singles);
    g_free(lv);
}
