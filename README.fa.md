# JXP-Renderer — راهنمای فارسی

بهینه‌سازی گرافیکی برای هر اپ (per-app) روی اندروید روت‌شده، به‌صورت ماژول Magisk.

یک **شیم (shim) بومی EGL/Vulkan** داخل اپ‌هایی که خودت انتخاب می‌کنی تزریق می‌شود.
این شیم همه‌ی فراخوانی‌ها را به درایور واقعی منتقل می‌کند و فقط مسیر «ارائه‌ی فریم»
را می‌گیرد، بنابراین سه چیز به دست می‌آوری:

| قابلیت | کارش چیست |
|---|---|
| **Frame pacing** | نرخ فریم را روی عدد دلخواه (۳۰ تا ۱۲۰) قفل می‌کند، به‌جای رفتار پیش‌فرض درایور |
| **Resolution scaling** | بافر رندر خودِ اپ را کوچک می‌کند (`ANativeWindow_setBuffersGeometry`)؛ کامپوزیتور دوباره تا اندازه‌ی صفحه بزرگش می‌کند — یعنی کار fragment ارزان‌تر |
| **Sharpen (تجربی)** | یک پاس GLES3 برای واضح‌سازی هنگام ارائه‌ی فریم؛ اگر درایور قبول نکند خودش خاموش می‌شود |

به‌علاوه یک **دیمن مدیریتی بومی**، یک **CLI** به اسم `jxp`، و یک **WebUI در Magisk**.

> **دامنه‌ی کار:** فقط frame pacing، کوچک‌سازی وضوح داخلی و واضح‌سازی.
> به دیتای بازی، حافظه یا شبکه دست نمی‌زند — فقط نحوه‌ی رندر و ارائه‌ی فریم را تغییر می‌دهد،
> آن هم تنها داخل اپ‌هایی که خودت فعالشان کرده‌ای.

---

## چرا این روش امن است

* شیم **داخل پوشه‌ی کتابخانه‌های خودِ اپ هدف** کپی می‌شود، نه جای `/system/lib64/libEGL.so`.
  اگر شیم خراب شود، فقط همان یک اپ آسیب می‌بیند — `system_server` و `SurfaceFlinger`
  سر جایشان می‌مانند، پس **هیچ ریسک بوت‌لوپی وجود ندارد**.
* همه‌ی سمبل‌های دیگر به **درایور واقعی با مسیر مطلق** فرستاده می‌شوند، پس پشته‌ی گرافیک کار می‌کند.
* حذف ماژول، شیم را از همه‌ی اپ‌های تنظیم‌شده پاک می‌کند. هیچ چیز روی پارتیشن سیستم تغییر نکرده بود.

---

## پیش‌نیازها

* اندروید ۸ به بالا (`minSdk 26`)، Magisk 24+
* دستگاه arm64 یا armv7 (برای هر دو ساخته می‌شود)
* روت (Magisk)

---

## نصب

**زیپ آماده‌ی نصب:** فایل `JXP-Renderer-v0.1.0.zip` را از
[آخرین ریلیز](../../releases/latest) بگیر — توسط CI برای هر دو معماری
`arm64-v8a` و `armeabi-v7a` ساخته و بررسی شده است.

۱. در اپ Magisk: Modules → *Install from storage* → انتخاب زیپ → ریبوت
۲. یا WebUI: Magisk → Modules → **JXP Renderer** / یا اپلیکیشن **JXP Manager** / یا در شل روت:

```sh
su -c 'jxp help'
```

اپ مدیریت (`JXP-Manager-<ver>.apk`) هم در همان ریلیز هست — مثل هر APK دیگه
نصبش کن، دفعه‌ی اول اجازه‌ی su بده در Magisk، و بدون باز کردن Magisk همه‌چیز رو مدیریت کن.

ساختن خودت اختیاریه — بخش [ساخت](#ساخت) را ببین.

---

## استفاده

### WebUI

در اپ Magisk → Modules → **JXP Renderer**. اسم اپ را تایپ کن، بعد هر قابلیت را
برای همان اپ روشن و تنظیم کن.

### APK (JXP Manager)

`JXP-Manager-<ver>.apk` — یک رابط مدیریتی سبک با دسترسی روت که خودش از طریق
شل su دائمی با `jxp-ctl` ماژول حرف می‌زنه (بدون هیچ permission، بدون شبکه،
بدون سرویس پس‌زمینه). وضعیت دیمون، انتخاب اپ از لیست برنامه‌های نصب‌شده با
جستجو، اسلایدرهای هر اپ — frame pacing (۳۰–۱۲۰)، مقیاس رزولوشن (۰٫۲۵–۱) و
sharpen (۰–۱) — کلید روشن/خاموش هر target و مشاهده‌گر لاگ دیمون داره.
این اپ در کنار ماژول در CI بیلد می‌شه و هیچ وابستگی Gradle/AndroidX نداره —
`scripts/build-apk.sh` مستقیم `aapt2 → javac → d8 → zipalign → apksigner` اجرا می‌کنه.

### CLI

```sh
jxp status                    # وضعیت دیمن و اپ‌های تنظیم‌شده
jxp packages                  # لیست پکیج‌های نصب‌شده
jxp enable  com.tencent.ig    # افزودن هدف + تزریق شیم
jxp fps     com.tencent.ig 60 # نرخ فریم هدف
jxp scale   com.tencent.ig 0.75
jxp sharpen com.tencent.ig 0.4
jxp reset   com.tencent.ig    # پاک‌کردن همه‌ی تنظیمات یک پکیج
jxp disable com.tencent.ig    # خاموش بدون حذف تنظیمات
jxp inject  com.tencent.ig    # تزریق دوباره
jxp remove  com.tencent.ig    # برداشتن شیم از اپ
jxp on | off                  # کلید اصلی (سراسری)
jxp config                    # نمایش JSON کانفیگ
jxp log [n]                   # لاگ دیمن
jxp service restart           # ری‌استارت دیمن
```

بعد از `jxp enable` بار اول باید اپ را force-stop کنی و دوباره باز کنی —
شیم در لحظه‌ی شروع پروسس بارگذاری می‌شود. `jxp enable` خودش این کار را می‌کند.

**آپدیت بازی‌ها:** اندروید با هر آپدیت، پوشه‌ی کتابخانه‌ی اپ را از نو می‌سازد و شیم
پاک می‌شود. یک واچر کوچک (`jxp-watch.sh`) این را تشخیص می‌دهد و خودکار دوباره تزریق
می‌کند (لاگ: `/data/local/tmp/jxp_renderer/watch.log`).

---

## کانفیگ

`/data/local/tmp/jxp_renderer/config.json` (مالکش دیمن است؛ از طریق CLI/WebUI
تغییر بده، یا بعد از ویرایش دستی دیمن را ری‌استارت کن):

```jsonc
{
  "version": 1,
  "global": { "enabled": true, "log_level": 1 },
  "defaults": {
    "frame_pacing":     { "enabled": false, "target_fps": 60 },
    "resolution_scale": { "enabled": false, "scale": 0.75 },
    "postfx":           { "enabled": false, "sharpen": 0.4, "upscale": false }
  },
  "targets": {
    "com.tencent.ig": {
      "enabled": true,
      "frame_pacing":     { "enabled": true, "target_fps": 60 },
      "resolution_scale": { "enabled": true, "scale": 0.75 },
      "postfx":           { "enabled": true, "sharpen": 0.35 }
    }
  }
}
```

قواعد:

* پکیجی که **در لیست نیست** (یا `"enabled": false` دارد) در حالت **passthrough** کامل اجرا می‌شود
* هدفی که **هیچ قابلیت فعالی ندارد** هم passthrough است
* اگر هدفی یک قابلیت را ننویسد، از `defaults` ارث می‌برد
* `scale` بین **۰٫۲۵ تا ۱٫۰** و `sharpen` بین **۰ تا ۱** محدود (clamp) می‌شود
* `global.enabled: false` همه‌چیز را یک‌جا خاموش می‌کند

---

## ساخت (Build)

### محلی (با NDK)

```sh
export ANDROID_NDK_HOME=/path/to/ndk
scripts/build.sh              # کامپایل arm64 + armv7 و ساخت dist/*.zip
```

### بدون NDK — فقط تست‌ها

```sh
scripts/build.sh --host       # شیم را برای لینوکس کامپایل و تست‌ها را اجرا می‌کند
```

### APK

```sh
export ANDROID_HOME=/path/to/sdk   # platforms;android-34 + build-tools
export JAVA_HOME=/path/to/jdk-17
scripts/build-apk.sh               # خروجی: dist/JXP-Manager-<ver>.apk
```

### گیت‌هاب اکشنز

`.github/workflows/build.yml` روی هر push اجرا می‌شود:

1. **host-tests** — تولید دوباره‌ی trampolineها (اگر قدیمی باشند خطا می‌دهد)،
   اجرای تست‌های رفتاری شیم، کامپایل دیمن و تست پروتکلش، چک syntax اسکریپت‌های PHP و شل
2. **build-module** — نصب NDK، ساخت `arm64-v8a` و `armeabi-v7a`، بررسی سمبل‌های
   export‌شده، و آپلود zip قابل فلش به‌عنوان artifact (روی تگ‌های `v*` به release هم می‌چسبد)

یعنی: برنچ را push کن، برو به تب *Actions*، فایل `JXP-Renderer-module` را دانلود کن.

---

## عیب‌یابی

| مشکل | چه چیزی را چک کن |
|---|---|
| هیچ تغییری در اپ دیده نمی‌شود | بعد از `jxp enable` باید اپ force-stop و دوباره باز شود |
| `daemon not running` | `su -c 'sh /data/adb/modules/jxp_renderer/bin/jxp-service.sh start'` |
| اپ موقع اجرا کرش می‌کند | `jxp remove <pkg>` (یا حذف ماژول)؛ کرش فقط محدود به همان اپ است |
| scale اثر ندارد | `logcat -s JXP-Renderer` را ببین؛ بعضی بازی‌ها پنجره را از نو می‌سازند و `jxp inject <pkg>` لازم دارند |
| بعد از آپدیت بازی تنظیمات پرید | واچر تا ~۹۰ ثانیه دوباره تزریق می‌کند؛ با `jxp inject <pkg>` فوری‌اش کن |
| بازی Vulkan تنظیمات را نمی‌گیرد | ممکن است از `vkGetDeviceProcAddr` استفاده نکند؛ اسمش را گزارش بده تا interception را گسترش دهیم |

لاگ‌ها: `su -c 'jxp log'` و `logcat -s JXP-Renderer`.

---

## نکات ایمنی

* تزریق **برای هر اپ جداگانه** و داخل پوشه‌ی خودِ آن اپ انجام می‌شود. هیچ چیز سراسری عوض نمی‌شود.
* شیم به درایور واقعی با مسیر مطلق forward می‌کند؛ اگر نتواند پیدایش کند به‌جای کرش،
  مقادیر خنثی برمی‌گرداند.
* post-fx با اولین خطای GL خودش را غیرفعال می‌کند، پس یک عجیب‌وغریب درایور نمی‌تواند اپ را قفل کند.
* `uninstall.sh` همه‌ی نسخه‌های تزریق‌شده را پاک و دیمن را متوقف می‌کند.
