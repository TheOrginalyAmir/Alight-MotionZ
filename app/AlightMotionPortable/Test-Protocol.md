# دستورالعمل تست — Alight Motion Portable

این سند مراحل تست واقعی (Test 1 تا Test 5 مشخصات پروژه) را دقیق بیان می‌کند. همه‌چیز روی **کامپیوتر شما** اجرا می‌شود؛ من به سیستم شما دسترسی ندارم، پس خروجی واقعی این تست‌ها مبنای گزارش نهایی است.

---

## قبل از شروع

1. سیستم را Restart کنید و ۵ دقیقه بگذارید در Idle بماند (پس‌زمینه‌ها آرام شوند).
2. Task Manager را باز کنید و RAM آزاد را یادداشت کنید.
3. مطمئن شوید Launcher بسته است (هیچ `qemu-system-x86_64.exe` در حال اجرا نیست).
4. پوشه `Logs` را خالی کنید (اختیاری، برای شروع تمیز).

---

## Test 0 — بازرسی سخت‌افزار (Phase 1)

```
cd <پوشه>\Scripts
powershell -ExecutionPolicy Bypass -File .\1-Inspect-Hardware.ps1
```

**در خروجی کنسول و `Logs\HardwareReport.txt` بررسی کنید:**

- مدل دقیق CPU، تعداد Core/Thread
- `VT-x enabled (BIOS) : True` — اگر False است، WHPX کار نمی‌کند و باید در BIOS فعال شود (با اجازه شما، توسط خودتان)
- `SLAT / EPT supported : True`
- RAM کل و آزاد
- مدل GPU، نسخه درایور، تاریخ درایور، Adapter RAM
- `Vulkan runtime DLL` — روی GT 610 باید `NOT present` باشد (این مورد طبیعی است)
- خطوط DirectX از dxdiag (DirectX Version و DDI Version)
- سرعت خواندن/نوشتن SSD
- `WHPX optional feature` — اگر اسکریپت با Administrator اجرا شود، وضعیت واقعی را نشان می‌دهد

**ارسال:** `Logs\HardwareReport.txt` (و `Logs\dxdiag.txt`).

---

## Test 1 — Runtime

1. `AlightMotionPortable.exe` را اجرا کنید (پنل تاریک با دکمه بزرگ START باز می‌شود).
2. اگر اولین بار است: **START** را بزنید و در پیام تأیید Yes بزنید → نصب خودکار اندروید شروع می‌شود (۱۵ تا ۴۰ دقیقه). پنجره QEMU همه‌چیز را خودش انجام می‌دهد؛ **فقط در دیالوگ پایانی «Congratulations» یک‌بار Enter بزنید** تا اندروید از دیسک اجرا شود، سپس پنجره QEMU را ببندید.
3. دوباره **START** را بزنید (بوت مستقیم از دیسک).

**ثبت کنید:**

- زمان نصب اولیه و زمان بوت تا دسکتاپ اندروید (کرنومتر)
- موس و کیبورد کار می‌کند؟
- صدا دارید؟ (یک ویدیو در اندروید پخش کنید)
- CPU/RAM/GPU در نوار وضعیت پنل چه اعدادی نشان می‌دهد؟
- STOP و سپس START مجدد — بدون Crash؟

**ارسال:** `Logs\launcher.log`، `Logs\qemu-console.log`.

---

## Test 2 — نصب و اجرای Alight Motion

در v0.2 نصب APK **خودکار** است: بعد از START، پنل با adb وصل می‌شود، صبر می‌کند بوت کامل شود، APK را نصب و برنامه را باز می‌کند (پیام هر مرحله در نوار وضعیت پنل).

**ثبت کنید:**

- پنل تا «Alight Motion اجرا شد» پیش رفت؟ اگر خیر، کدام پیام؟
- زمان نصب APK (فقط بار اول) و زمان اجرای برنامه
- رابط کاربری کامل رندر می‌شود؟
- پروژه جدید ساخته می‌شود؟ ذخیره می‌شود؟
- بستن و باز کردن مجدد — پروژه سر جایش است؟ (پایندگی qcow2)

مسیر دستی جایگزین (اگر مسیر خودکار خطا داد):

```
powershell -ExecutionPolicy Bypass -File .\Scripts\5-Install-APK.ps1
```
(مسیر APK در `Config\settings.ini` → `ApkFile=App\AlightMotion.apk`)

---

## Test 3 — ادیت واقعی

اسکریپت Benchmark را اجرا کنید و در فازهای `ui` و `edit` کارهای زیر را انجام دهید:

1. Import یک تصویر
2. Import یک ویدیوی کوتاه (۱۰–۱۵ ثانیه، 720p)
3. ساخت ۳–۴ Layer
4. جابه‌جایی Layerها روی Timeline
5. اجرای Preview (پخش)
6. اعمال یک افکت ساده (مثلاً Blur یا رنگ)
7. تغییر پارامترهای افکت
8. ذخیره پروژه
9. بستن و باز کردن مجدد پروژه

**ثبت کنید:** هر مورد که Crash/فریز شد، دقیقاً کدام بود و در چه مرحله‌ای.

---

## Test 4 — Export

1. یک Composition کوتاه بسازید (۳–۱۰ ثانیه، ۲–۳ لایه).
2. Export 480p → زمان‌سنجی
3. Export 720p → زمان‌سنجی
4. (اختیاری) Export 1080p → زمان‌سنجی
5. فایل خروجی را باز کنید: صحت، صدا، فریم‌ریت.

**ثبت کنید:** مدت هر Export، پایداری (Crash؟ OutOfMemory؟)، کیفیت فایل.

---

## Test 5 — Benchmark (اجباری)

```
cd <پوشه>\Scripts
powershell -ExecutionPolicy Bypass -File .\3-Benchmark.ps1
```

- Runtime باید از قبل در حال اجرا باشد.
- در پایان هر فاز **Enter** بزنید؛ برای پایان **Q**؛ برای لغو **A**.
- اسکریپت هر ثانیه نمونه می‌گیرد و در پایان `Logs\PerformanceBenchmark.txt` و `Logs\benchmark-raw.csv` می‌سازد.

**فازها:** boot → launch → ui → edit → preview → export480 → export720 → export1080 (اختیاری)

سپس:

```
powershell -ExecutionPolicy Bypass -File .\4-Package-Results.ps1
```

**ارسال:** `Logs\Results-Package_<تاریخ>.zip`

---

## معیار ارزیابی (واقع‌بینانه)

| سطح | انتظار روی این سخت‌افزار |
|---|---|
| استفاده پایه | UI قابل استفاده با تأخیر؛ بدون فریز کامل |
| ادیت معمولی | پروژه‌های ساده با ۲–۳ لایه؛ Preview قابل تحمل (نه ۳۰FPS) |
| Export | کوتاه و 480p/720p؛ 1080p احتمالاً غیرعملی |

اگر سیستم به این سطح نرسید، در `Logs\notes.txt` بنویسید کدام مرحله شکست خورد تا گلوگاه (CPU/GPU/RAM/Runtime/App) مشخص شود.

---

## فایل یادداشت

`Logs\notes.txt` را با مشاهدات کیفی پر کنید (هر تست چند خط). این فایل در ZIP نتایج قرار می‌گیرد.

---

## Test 2a: نصب دستی APK — `5-Install-APK.ps1`

پیش‌نیاز: Runtime در حال اجرا (EXE → START) و فایل APK در مسیر `ApkFile` داخل `Config\settings.ini`.

```
powershell -ExecutionPolicy Bypass -File .\5-Install-APK.ps1
```

- اسکریپت برای adb connect و بوت منتظر می‌ماند، سپس نصب و اجرا می‌کند.
- نتیجه در `Logs\Install-APK.txt` ثبت می‌شود.
- خطای `INSTALL_FAILED_NO_MATCHING_ABIS` یعنی لایه ترجمه ARM فعال نیست (بسته v0.3 (android-x86 9 + Houdini) لایه ترجمه ARM دارد؛ این خطا یعنی بوت با ISO دیگری انجام شده).
- اگر پس از نصب، adbd تأیید RSA خواست، در پنجره اندروید روی Allow کلیک کنید و اسکریپت را دوباره اجرا کنید.

### نتایج تست واقعی Sandbox

- **2026-11-30** (`Logs\Sandbox-PoC\`): Android-x86 9.0-r2 تا splash بوت شد (TCG)؛ Bliss OS 14.10.2 تا سطح init/zygote/surfaceflinger/HAL بالا آمد (TCG).
- **2026-12-01** (`Logs\Sandbox-PoC\boot7.log` و `boot9.log`): زنجیره نصب خودکار v0.2 زیر QEMU TCG واقعاً اجرا و تأیید شد:
  - کرنل Bliss با initrd وصله‌شده بوت شد؛ پرامپت y/n حذف و `AUTO_INSTALL=force` بدون هیچ ورودی کاربر تا نصب‌کننده رفت (`Starting Installer`).
  - باگ واقعی نصب‌کننده Bliss (نشت retval بعد از پارتیشن‌بندی که باعث رد شدن کپی سیستم می‌شد) پیدا و با `scripts/0-amfix` درون initrd رفع شد.
  - جریان تا پارتیشن‌بندی واقعی دیسک مجازی (`fdisk /dev/vda`) و فرمت (`format_fs vda1`) دو بار تأیید شد.
  - کرنل XanMod تحت TCG به `-cpu max` نیاز دارد (دستورالعمل x86-64-v2+) — در پنل اعمال شد.
  - کپی ~4.4GB فایل سیستم در شبیه‌ساز TCG از پنجره زمانی تست طولانی‌تر بود؛ روی سخت‌افزار هدف با WHPX بسیار سریع‌تر است.
- بررسی محتوا: ISO بسته دارای `libhoudini` کامل است (`ro.dalvik.vm.native.bridge=libhoudini.so` در build.prop تأیید شد) → نصب APK پشت ARM ممکن است.
- زمان‌ها زیر TCG با ۲ هسته sandbox بود؛ روی G3220 با WHPX سریع‌تر خواهد بود (برآورد بوت: ۴۵–۱۲۰ ثانیه).
