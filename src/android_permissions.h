#pragma once

/* На Android запрашивает runtime-разрешение на чтение аудиофайлов с внешнего
 * хранилища (READ_MEDIA_AUDIO на API 33+, иначе READ_EXTERNAL_STORAGE).
 * На остальных платформах — пустая заглушка. Реализация — android_permissions.c,
 * где на Android также определён JNI_OnLoad. */
void denchiku_android_request_audio_permission(void);
