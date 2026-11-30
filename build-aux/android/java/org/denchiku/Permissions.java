package org.denchiku;

import android.app.Activity;
import android.os.Build;

import java.lang.reflect.Field;
import java.util.Map;

/*
 * Запрос runtime-разрешения на чтение аудиофайлов.
 *
 * Вызывается из native через JNI (src/android_permissions.c). Активность
 * достаём рефлексией через ActivityThread, потому что GTK-Android не отдаёт
 * её наружу (в glue есть только GlibContext.runOnMain/blockForMain).
 */
public final class Permissions {
	private static final int REQUEST_CODE = 0x44C1;

	private Permissions() {}

	public static void requestAudio() {
		final Activity activity = currentActivity();
		if (activity == null)
			return;

		activity.runOnUiThread(() -> {
			String[] perms = Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
					? new String[] { "android.permission.READ_MEDIA_AUDIO" }
					: new String[] { "android.permission.READ_EXTERNAL_STORAGE" };
			activity.requestPermissions(perms, REQUEST_CODE);
		});
	}

	private static Activity currentActivity() {
		try {
			Class<?> activityThread = Class.forName("android.app.ActivityThread");
			Object thread = activityThread.getMethod("currentActivityThread").invoke(null);
			Field activitiesField = activityThread.getDeclaredField("mActivities");
			activitiesField.setAccessible(true);
			Map<?, ?> activities = (Map<?, ?>) activitiesField.get(thread);
			if (activities == null)
				return null;
			for (Object record : activities.values()) {
				Field activityField = record.getClass().getDeclaredField("activity");
				activityField.setAccessible(true);
				Object activity = activityField.get(record);
				if (activity instanceof Activity)
					return (Activity) activity;
			}
		} catch (Throwable ignored) {
			/* Рефлексия может не сработать на будущих версиях Android — просто
			 * не запрашиваем разрешение. */
		}
		return null;
	}
}
