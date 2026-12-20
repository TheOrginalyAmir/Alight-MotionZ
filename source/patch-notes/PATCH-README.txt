پچ v0.3.1 — Alight Motion Portable
====================================

فقط ۲ فایل تغییر کرده؛ هیچ پوشه یا فایل جدیدی اضافه نشده است:

  1) AlightMotionPortable.exe   ← لانچر تعمیرشده (مهم‌ترین)
  2) README.md                  ← متن راهنما

## نحوهٔ جایگزینی (۲ راه)

راه اول (ساده):
  - این دو فایل را داخل پوشهٔ AlightMotionPortable کپی کن
    (همان‌جایی که AlightMotionPortable.exe فعلی هست) و Replace بزن.

راه دوم:
  - کل محتوای این پچ را extract کن، درست کنار پوشهٔ AlightMotionPortable
    (نه داخلش). 7-Zip می‌پرسد جایگزین شود؟ → Yes به همه.

## چه چیزی تعمیر شد؟

  - تشخیص خودکار WHPX قبل از هر اجرا: یک probe مخفی 2.5 ثانیه‌ای بررسی می‌کند
    Windows Hypervisor Platform فعال است یا نه؛ اگر نبود، خودکار با TCG اجرا می‌شود.
  - پنجرهٔ اجباری SDL با رندر نرم‌افزاری (سازگار با GT 610) — این همان باگی بود که
    «هیچی نیامد بالا» را می‌دیدی.
  - نمایش خودکار متن خطا: اگر QEMU متوقف شود، آخرین خطوط Logs\qemu-console.log
    در یک پیام نشان داده می‌شود.

## بعد از جایگزینی

  1) دوبار کلیک روی AlightMotionPortable.exe → Start
  2) اگر پنجرهٔ سیاه QEMU باز شد ولی لود طول کشید، طبیعی است (اولین بوت).
  3) برای سرعت واقعی: Control Panel → Turn Windows features on or off →
     تیک Windows Hypervisor Platform → ری‌استارت؛ و در BIOS گزینه VT-x را روشن کن.
  4) اگر باز مشکل بود: Options → Acceleration = tcg → Start.
     اگر باز نشد: متن خطا را که خودش نشان می‌دهد برای من بفرست،
     یا Debug: روشن → Start → Collect-Debug.bat → فایل ZIP لاگ را بفرست.
