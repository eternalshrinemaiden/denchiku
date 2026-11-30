#!/bin/sh
# Полная сборка APK для Android через pixiewood.
#
#   pixiewood prepare/generate -> наложение разрешений и Java-хелпера -> pixiewood build
#
# Переменные окружения (со значениями по умолчанию):
#   ANDROID_SDK=/opt/android-sdk
#   ANDROID_STUDIO_DIR=/opt/android-studio
#   JAVA_HOME=$ANDROID_STUDIO_DIR/jbr   (системная Java 27 не подходит для Gradle)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cd "$root"

: "${ANDROID_SDK:=/opt/android-sdk}"
: "${ANDROID_STUDIO_DIR:=/opt/android-studio}"
: "${JAVA_HOME:=$ANDROID_STUDIO_DIR/jbr}"
export ANDROID_SDK ANDROID_STUDIO_DIR JAVA_HOME

rm -rf subprojects .pixiewood .buildconfig
cp -r build-aux/android/subprojects subprojects

pixiewood prepare --release -a "$ANDROID_STUDIO_DIR" -s "$ANDROID_SDK" \
    build-aux/android/pixiewood.xml
pixiewood generate

# Наложение поверх сгенерированного проекта: storage-разрешения в манифест и
# Java-хелпер для runtime-запроса (см. src/android_permissions.c).
python3 build-aux/android/add_permissions.py \
    .pixiewood/android/app/src/main/AndroidManifest.xml
mkdir -p .pixiewood/android/app/src/main/java/org
cp -r build-aux/android/java/org/denchiku \
    .pixiewood/android/app/src/main/java/org/

pixiewood build

echo "APK: .pixiewood/android/app/build/outputs/apk/release/"
