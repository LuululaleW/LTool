#!/system/bin/sh
SKIPUNZIP=1
[ "$BOOTMODE" = true ] || abort "Install through KernelSU/Magisk."
case "$ARCH" in arm64|aarch64|x64|x86_64) ;; *) abort "Requires a 64-bit Android instance (ARM64 payload)." ;; esac
SAVED_TARGETS="${TMPDIR:-/data/local/tmp}/libtool-classic-targets.$$"
SAVED_DELAY="${TMPDIR:-/data/local/tmp}/libtool-classic-delay.$$"
if [ -f /data/adb/modules/zygisk_libtool_classic/targets.txt ]; then
  cp /data/adb/modules/zygisk_libtool_classic/targets.txt "$SAVED_TARGETS" || abort "Could not preserve target selection."
fi
if [ -f /data/adb/modules/zygisk_libtool_classic/delay.txt ]; then
  cp /data/adb/modules/zygisk_libtool_classic/delay.txt "$SAVED_DELAY" || abort "Could not preserve startup delay."
fi
unzip -o "$ZIPFILE" -x 'META-INF/*' -d "$MODPATH" >&2 || abort "Payload extraction failed."
(cd "$MODPATH" && sha256sum -c payload.sha256) || abort "Checksum failure."
if [ -f "$SAVED_TARGETS" ]; then
  cp "$SAVED_TARGETS" "$MODPATH/targets.txt" || abort "Could not restore target selection."
  rm -f "$SAVED_TARGETS"
fi
if [ -f "$SAVED_DELAY" ]; then
  cp "$SAVED_DELAY" "$MODPATH/delay.txt" || abort "Could not restore startup delay."
  rm -f "$SAVED_DELAY"
fi
set_perm_recursive "$MODPATH/zygisk" 0 0 0755 0644
set_perm_recursive "$MODPATH/payload" 0 0 0755 0644
set_perm_recursive "$MODPATH/webroot" 0 0 0755 0644
set_perm_recursive "$MODPATH/webui" 0 0 0755 0644
set_perm "$MODPATH/webui/app-labels.dex" 0 0 0444
set_perm "$MODPATH/configure.sh" 0 0 0755
set_perm "$MODPATH/action.sh" 0 0 0755
set_perm "$MODPATH/zygisk-provider.sh" 0 0 0755
set_perm "$MODPATH/targets.txt" 0 0 0644
set_perm "$MODPATH/delay.txt" 0 0 0644

WEBUI_APK="$MODPATH/webui/KsuWebUI.apk"
if pm path io.github.a13e300.ksuwebui >/dev/null 2>&1; then
  ui_print "- KsuWebUI Standalone đã có sẵn."
elif pm install -S "$(wc -c < "$WEBUI_APK")" < "$WEBUI_APK"; then
  ui_print "- Đã cài KsuWebUI Standalone."
else
  ui_print "! Cài KsuWebUI chưa thành công. Nút Action sẽ thử lại."
fi

ui_print "- Kiểm tra Zygisk provider..."
# The dependency installer can recreate the shared /dev/tmp. All parent ZIP
# reads are finished here, and the parent's staged module is already complete.
if ! sh "$MODPATH/zygisk-provider.sh" install "${KSU_KERNEL_VER_CODE:-}" "${KSU_VER_CODE:-}"; then
  ui_print "! LibTool Classic đã được giải nén. Kiểm tra provider trong giao diện quản lý sau khi khởi động lại."
fi
ui_print "- Khởi động lại rồi mở Action/WebUI để quản lý ứng dụng."
