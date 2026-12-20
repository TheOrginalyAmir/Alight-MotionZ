# شروع اینجا — نصب آخرین وضعیت (PF47 + PF48) در ۵ دقیقه

## پیش‌نیاز

نصب موجودِ Alight Motion Portable روی ویندوز (اگر از صفر نصب می‌کنید:
اول بستهٔ پایهٔ ریلیز `v0.3` را بگیرید، بعد آپدیت‌های لانچر، بعد مراحل زیر).

## مراحل

1. **STOP** — در لانچر دکمهٔ STOP را بزنید و صبر کنید کامل بایستد (پنجرهٔ QEMU هم بسته شود).
2. **(فقط اگر لاگ `EXT4-fs error (device vdb)` داشت)** — فایل
   `scripts/FIX-LOADING-DATA-DISK-v3.cmd` را کنار `AlightMotionPortable.exe` کپی و یک بار اجرا کنید.
3. **کپی دو فایل:**
   - `apk-patches/AMP-PF47-GATEFIX-V7/AlightMotion.apk`
     به `...\AlightMotionPortable\App\AlightMotion.apk` (جایگزین قبلی)
   - `apk-patches/AMP-PF48-UNSTALL/AMP.segment.cpio.gz`
     به `...\AlightMotionPortable\Runtime\Android\AMP.segment.cpio.gz` (جایگزین قبلی)
4. **چک md5 بعد از دانلود (CMD):**
   ```
   certutil -hashfile "C:\...\App\AlightMotion.apk" MD5
   certutil -hashfile "C:\...\Runtime\Android\AMP.segment.cpio.gz" MD5
   ```
   باید شود: APK = `2a96ea40e31e6927112609ae0f2def93` — سگمنت = `2dd0e3d444cd4f6a445de7ce4f695b58`
5. **START VM** — بوت اول: آپدیت درجای APK، بعد یک بار کامپایل کامل DEXOPT،
   بعد پارس ۶۰۰+ فایل افکت. جمعاً ممکن است ۱۰ تا ۲۰ دقیقه طول بکشد.
   **پنجره را نبندید و روی صفحه تپ نکنید — این کارِ واقعی است، نه گیر.**
   از بوت‌های بعدی سرعت خیلی بهتر می‌شود (دیتا می‌ماند).

## نشانه‌های موفقیت در تب Guest

- بنر: `AMP: initrd init v3.25.5 (PF48) running ... kiosk v19`
- هیچ خط `Verification error` نباشد (در نسخه‌های قبلی ~۴۱۳ خط بود)
- `odex-now` چند ده مگابایت (دیگر `0B` نیست)
- هیچ‌وقت این خط نباید بیاید: `AMP-STALL: ... force-stop`
- در پایان: `AMP-AMWATCH: ... app is WORKING` و رسیدن به صفحهٔ اصلی Alight Motion

## اگر باز هم در بوت‌های بعدی بیش از ۱۵ دقیقه لودینگ بود

1. `scripts/COLLECT-LOGS.cmd` را کنار `AlightMotionPortable.exe` اجرا کنید —
   کپی لاگ روی دسکتاپ ساخته می‌شود و شمارش نشانگرها را چاپ می‌کند.
2. همان فایل لاگ را برای تحلیل بفرستید. این لاگ معیار قطعی دارد:
   کدام ترد، روی چه کدی، چند دقیقه.
