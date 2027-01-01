# Диагностическая проба VMM

APK `dev.skeed.vmmprobe` измеряет адреса собственного `libprobe.so`. Отчёт `PROBE 1` содержит PID, случайный идентификатор запуска, имя модуля, load bias, размер страницы, все интервалы `PT_LOAD` с исключающим концом и два 16-байтовых образца с разных страниц. Адреса и байты записываются шестнадцатеричными числами без `0x`. PID и размер страницы записываются десятичными числами. Строка `END` завершает отчёт.

## Сборка

Из корня `skeed_so2-main` в PowerShell. Команды помещают DLL, загрузчик и APK во временные каталоги.

```powershell
$vs = 'C:\Program Files\Microsoft Visual Studio\18\Community'
$msbuild = "$vs\MSBuild\Current\Bin\amd64\MSBuild.exe"
$win = Join-Path $env:TEMP 'skeed-probe-win-x64'
& $msbuild .\product\product.vcxproj /t:Build /p:Configuration=Release /p:Platform=x64 "/p:OutDir=$win\out\" "/p:IntDir=$win\obj\" /m /v:minimal
if ($LASTEXITCODE) { throw 'product.vcxproj build failed' }
& $msbuild .\loader\loader.vcxproj /t:Build /p:Configuration=Release /p:Platform=x64 "/p:SolutionDir=$PWD\" "/p:OutDir=$win\out\" "/p:IntDir=$win\loader-obj\" /m /v:minimal
if ($LASTEXITCODE) { throw 'loader.vcxproj build failed' }
```

Для Android нужны NDK r27c, Build Tools 35.0.0, `android.jar` API 35, JDK 17, CMake и Ninja. Этот пример использует каталоги, полученные при распаковке архивов Android в `%TEMP%\skeed-probe-android-r27c`.

```powershell
$tools = Join-Path $env:TEMP 'skeed-probe-android-r27c'
$cmakeTools = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
& .\diagnostics\probe-android\build.ps1 -Ndk "$tools\android-ndk-r27c" -BuildTools "$tools\android-15" -AndroidJar "$tools\android-35-ext15\android.jar" -Jdk 'C:\Program Files\Eclipse Adoptium\jdk-17.0.13.11-hotspot' -CMake "$cmakeTools\CMake\bin\cmake.exe" -Ninja "$cmakeTools\Ninja\ninja.exe" -OutDir "$tools\apk"
```

При установленном Android SDK передай `-BuildTools <sdk>\build-tools\35.0.0` и `-AndroidJar <sdk>\platforms\android-35\android.jar`. Скрипт сам собирает ARM64-библиотеку, компилирует Activity, подписывает `probe.apk` локальным тестовым ключом и проверяет подпись.

## Запуск в тестовом экземпляре

Оставь запущенным один подконтрольный процесс `HD-Player.exe`. Выбери его ADB-устройство по выводу `devices -l`. Гость должен поддерживать `arm64-v8a`. Держи Activity на переднем плане. Она читает страницы до двух минут после перехода на передний план.

```powershell
$adb = 'C:\platform-tools\adb.exe'
& $adb devices -l
$serial = '<серийный номер тестового устройства>'
& $adb -s $serial shell getprop ro.product.cpu.abilist
& $adb -s $serial install -r "$tools\apk\probe.apk"
if ($LASTEXITCODE) { throw 'APK install failed' }
& $adb -s $serial shell am force-stop dev.skeed.vmmprobe
& $adb -s $serial shell am start -W -n dev.skeed.vmmprobe/.ProbeActivity
if ($LASTEXITCODE) { throw 'Activity start failed' }
```

Дождись отчёта на экране Activity. Скрипт считывает текст из интерфейса тестового приложения через ADB, сверяет PID с текущим процессом и записывает запрос рядом с DLL и загрузчиком. В BlueStacks 5.22.104.1008 проверен именно этот способ. `run-as` в данном экземпляре вернул `setegid(AID_PACKAGE_INFO) failed: Operation not permitted`.

```powershell
$vcpu = 0  # Выбранный нумерованный vCPU тестового экземпляра
$mode = 'auto'  # Определить режим из CR0, CR4 и EFER. '0' — только VMM.
& .\diagnostics\probe-android\prepare-request.ps1 -Adb $adb -Serial $serial -Vcpu $vcpu -Mode $mode -OutFile "$win\out\probe-request.txt"
Start-Process -FilePath "$win\out\loader.exe"
```

В штатном загрузчике нажми `load` один раз. При наличии запроса диагностический путь выполняется при загрузке DLL до запуска оверлея. Он делает пробы только для двух адресов отчёта на выбранном vCPU и пишет `probe-result.txt` рядом с DLL.

```powershell
Get-Content -LiteralPath "$win\out\probe-result.txt"
```

`vmm_only_match` означает, что оба маркера прочитаны по GPA от VMM при совпавших наблюдениях CR3. Для проверки `Walk` запусти свежую пробу с первой строкой `0 auto`. Этот режим считывает `CR0`, `CR4` и `IA32_EFER` на том же vCPU до и после чтений и выбирает поддерживаемый формат по архитектурным битам. `detected_mode` принимает `1` для legacy x86, `2` для PAE и `3` для четырёхуровневой x86-64. При недостающих регистрах или пятиуровневом режиме `Walk` пропускается. Если режим подтверждён внешним измерением, можно указать его номер вручную.

`match` означает, что на обеих страницах совпали GPA от VMM и `Walk`, а физические чтения дали ожидаемые байты. Совпадающие снимки CR3 и регистров до и после служат проверкой стабильности наблюдений. Атомарный снимок vCPU требует синхронизации со стороны VMM.

В результате `-` означает отсутствие наблюдения. GPA, VA, CR3 и сырые записи таблиц печатаются в hex. Коды возврата печатаются десятичными. Если в результате `inconclusive`, сравни статусы и CR3 по каждому адресу, проверь активность тестового процесса на выбранном vCPU и повтори пробу. `vm_capture_timeout` означает, что за три секунды хук не получил указатель VM. По завершении убери свой `probe-request.txt` перед следующим обычным запуском.

`vmm_version` берётся из фиксированного ресурса PE. У установленной `BstkVMM.dll` фиксированные поля дают `6.1.36.6792`, а строковое свойство `FileVersion` показывает `6.1.36.156792`.
