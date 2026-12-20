راهنمای رفع مشکل «گیر کردن روی لودینگ» — نسخه قابل‌حمل Alight Motion
======================================================================

ریشه‌ی واقعی مشکل (از روی لاگ‌های خود سیستم شما، Guest-Serial.log):

دیسک داده‌ی دائمی ماشین مجازی یعنی فایل:
    Data\Android\system.qcow2
دارای فایل‌سیستم ext4 خراب‌شده است. این خرابی در لاگ جلسه‌ی امروز
به وضوح ثبت شده است:

    EXT4-fs error (device vdb): block bitmap and bg descriptor inconsistent
        (گروه‌های 172، 173، 174)
    EXT4-fs error (device vdb): __ext4_new_inode: failed to insert inode
        1417413: doubly allocated?
    EXT4-fs error (device vdb) in ext4_free_inode:357: Corrupt filesystem
        (در سراسر جلسه، از ثانیه 41 تا پایان 28 دقیقه)
    EXT4-fs error (device vdb): ext4_lookup: deleted inode referenced: 1417409

این خرابی مستقیماً دیتای خود برنامه را زده است:

    W/installd: Ignoring /data/data/com.alightcreative.motion/lib with
        unexpected GID 0 instead of 10040
    E/SharedPreferencesImpl: Couldn't rename file
        /data/user/0/com.alightcreative.motion/shared_prefs/... to backup file

نتیجه: برنامه Alight Motion اجرا می‌شود (اندروید کامل بالا می‌آید، نصب و
dexopt موفق است، MainActivity باز می‌شود) ولی موقع مقداردهی اولیه، روی
دیتای خراب گیر می‌کند و تا بی‌نهایت روی صفحه‌ی لودینگ می‌چرخد.

چرا نسخه‌ی اصلی هم همین‌طور گیر می‌کرد؟
چون این خرابی مربوط به APK نیست؛ دیتای مشترک روی دیسک است. با تعویض APK
(dیتای قبلی باقی می‌ماند) خرابی همان خرابی است، پس هر دو نسخه یک‌جا گیر می‌کنند.

آیا مود مشکل داشت؟
نه. لاگ همین جلسه تأیید می‌کند: نصب موفق (installed ABI OK,
primaryCpuAbi=armeabi-v7a)، APK مود شده بدون شبکه (FAST-FAIL net)،
رنگ‌ها درست. هیچ چیزی در APK لازم نیست تغییر کند.

======================================================================
مراحل تعمیر (کمتر از ۱ دقیقه کار شما):

۱) در برنامه‌ی لانچر، دکمه‌ی STOP را بزنید و صبر کنید کاملاً بایستد
   (پنجره‌ی QEMU هم بسته شود).
۲) فایل  FIX-LOADING-DATA-DISK.cmd  را داخل پوشه‌ی اصلی برنامه
   (کنار فایل AlightMotionPortable.exe) کپی کنید و یک بار اجرا کنید.
   - اسکریپت چک می‌کند QEMU روشن نباشد.
   - دیسک خراب را به نام  system.qcow2.CORRUPT.bak  تغییر نام می‌دهد
     (پاک نمی‌شود؛ به‌عنوان پشتیبان می‌ماند).
   - اگر ویندوز پنجره را فوراً بست: راست‌کلیک روی فایل > Properties >
     تیک Unblock را بزنید > OK و دوباره اجرا کنید؛ یا از روش دستی
     زیر استفاده کنید.

روش دستی تضمینی - بدون هیچ اسکریپتی:
   Win+R را بزنید، تایپ کنید cmd و Enter، بعد این خط را کامل کپی و
   paste کنید و Enter:

   ren "C:\AfterMotionZ - PC\AlightMotionPortable-v0.3\AlightMotionPortable\Data\Android\system.qcow2" "system.qcow2.CORRUPT.bak"

   پیام «The system cannot find the file» یعنی مسیر پوشه فرق دارد؛
   در این صورت در Explorer به پوشه Data\Android بروید و فایل
   system.qcow2 را دستی rename کنید.

۳) لانچر را باز کنید و START VM بزنید.
۴) بوت اول بعد از ریست، یک «نصب تمیز» است: دیسک نو ساخته می‌شود، APK از
   سید داخل initrd کپی می‌شود، نصب و بهینه‌سازی خودکار انجام می‌شود.
   چند دقیقه صبر کنید؛ حتی اگر صفحه بی‌حرکت است، پنجره را نبندید.
۵) Alight Motion باید این بار از لودینگ رد شود و به صفحه‌ی اصلی برسد.

======================================================================
نشانه‌های موفقیت در Logs\Guest-Serial.log (بوت جدید):

    AMP: APK seed copied ...            (کپی خودکار APK روی دیسک نو)
    AMP-KIOSK: installed ABI OK (primaryCpuAbi=armeabi-v7a)
    AMP-KIOSK: launching (monkey, timeout 90)
    AMP-AMWATCH: ... app is WORKING
    و مهم‌تر از همه: هیچ خط  EXT4-fs error (device vdb)  نباید باشد.

اگر بعد از این کار دوباره روی لودینگ ماند، آخرین ۱۰۰ خط فایل
Guest-Serial.log را برای من بفرستید تا مرحله‌ی بعدی را دقیق بگیرم
(احتمالش کم است، چون مسیر «دیسک نو + نصب خودکار» در تست‌های همین
بسته قبلاً با موفقیت کامل اجرا شده است).

======================================================================
توصیه برای جلوگیری از تکرار خرابی:

- این ext4 عمداً بدون journal است؛ اگر پنجره‌ی ماشین مجازی را مستقیم
  ببندید یا سیستم هنگام کار VM خاموش شود، دوباره احتمال خرابی هست.
  همیشه با دکمه‌ی STOP لانچر خاموش کنید.
- بعد از اینکه برنامه سالم بالا آمد، برای اطمینان یک پشتیبان از
  دیسک سالم بگیرید (با VM خاموش، در CMD):
      copy /Y "Data\Android\system.qcow2" "Data\Android\system.qcow2.GOOD"
  اگر روزی دوباره خراب شد، با تغییر نام همین پشتیبان به system.qcow2
  در چند ثانیه به حالت سالم برمی‌گردید.

نکته: با ریست دیسک، دیتای قبلی داخل ماشین مجازی پاک می‌شود؛ ولی چون
برنامه هیچ‌وقت وارد نشده بود، چیزی از دست نمی‌دهید.
