# Status push Libtool 1.0-dev

- Batch 1/5 + chunk 01-17/17: SEMUA NAIK (head 54dd51cb, 23 commit).
- Yang belum ada di repo: `.github/workflows/android.yml` — GitHub menolak penulisan API ke folder itu. Upload manual lewat web (Add file -> Upload files), lalu Actions jalan dan build APK otomatis.
- File biner (libfrida-gum.a, ikon .webp, gradle-wrapper.jar) sengaja tidak di-push; workflow CI mengunduh/membuatnya saat build.
