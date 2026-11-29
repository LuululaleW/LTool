# Libtool 1.0-dev

Perkembangan Libtool 0.9.8 menjadi 1.0: tool ImGui + IL2CPP untuk game Unity di Android.

## Fitur baru di 1.0

- **Tema baru** (GraphiteGold default) + pilihan mode render EGL hook / GLSurfaceView / SurfaceView EGL
- **Split layout tab Tools** (daftar class + detail method berdampingan, favorit)
- **Mod Menu Generator** — menghasilkan `main.cpp` ala template LGLTeam Android-Mod-Menu (GPL-3.0)
- **Patch Auto-Detect** — saran patch otomatis dari nama method (mis. `PurchaseById`)
- **Opcode viewer** — disassembly Capstone (via Frida Gum)
- **Lua runner** — jalankan script Lua 5.4.7 di dalam tool
- **AI Agent** — opencode 2.4.2 (unduh on-demand), provider custom (base URL + API key), AI lokal, dukungan AGENTS.md, deteksi model otomatis
- **ESP** — Box, Skeleton, Health, Distance, Line, FOV, Chams (generik, bukan khusus satu game)
- **Demo mode** — menu tampil dengan data contoh tanpa game (install APK, langsung lihat)

## Build

GitHub Actions (`.github/workflows/android.yml`): JDK 17, NDK 25.2.9519653, `assembleDebug` + `assembleRelease`. APK debug (`menu_debug`) bisa langsung di-install; APK release unsigned.

File biner (`libfrida-gum.a`, ikon launcher, `gradle-wrapper.jar`) tidak ada di repo — diunduh/dibuat saat CI build (lihat `DESIGN.md` addendum 30 Nov 2026).

## Dokumen

- `DESIGN.md` — arsitektur + keputusan integrasi
- `CODE-REVIEW.md` — analisis code sebelum push (3 bloker diperbaiki)
- `README-GITHUB.txt` — cara ambil APK + uji di HP

## Status push

- Batch 1/5: terkirim (commit `6fb729d4`).
- Batch 2–5: menyusul.
