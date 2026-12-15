# Проект перевода Neko☆Koi! на русский язык

## Общие сведения

Фанатский перевод визуальной новеллы **Neko☆Koi! ~Nekogami-sama to Nekomimi no Tatari~** (**ねこ☆こい！～猫神さまとネコミミのたたり～**, Whirlpool, 2010) на русский язык.
Перевод делается с помощью Gemini с последующей редактурой.

Патч работает на оригинальных архивах игры (`pac\bn.ypf`, `pac\cgsys.ypf`) без их модификации:
- `pac\update1.ypf` — единый патч-архив со всеми переведёнными скриптами (`ysbin\*.ybn`) и переведённой графикой (`cgsys\...`).
- `version.dll` + `fontfix.ini` + `OUCTSfontD1.ttf` — подмена шрифта, ремап символов и заголовок окна.
- `winmm.dll` (UIF) + `LocaleEmulator.dll` + `LoaderDll.dll` + `uif_config.json` — встроенный эмулятор японской локали.

## Статус

**Progress:**
`[▩▩▩▩▩▩▩▩▩▩▩▩▢▢▢▢▢▢▢▢▢▢▢▢] 60%`

- [x] Полный перевод
- [x] Исправление отображения имён
- [x] Перенос патча (скрипты + графика) в `pac\update1.ypf` без модификации оригинальных архивов
- [ ] Перевод графики
- [ ] Редактура

[Таблица с переводом](https://docs.google.com/spreadsheets/d/1jMx8o36qbWlQqq4cGznN9Sw-xNEoeyUt/edit?usp=sharing&ouid=103224880279791937700&rtpof=true&sd=true)

## Установка

1. Скачайте релизный архив.
2. Распакуйте его в папку с установленной оригинальной игрой (с заменой `pac\update1.ypf`).
3. Запустите игру.

## Сборка из исходников

### Полная сборка патча (`pac\update1.ypf`)
Поместите таблицу `nekokoi_translation.xlsx` в папку `Sborka\`, изменённую графику — в `Sborka\mod_cgsys\` (сохраняя структуру подпапок из `pac\cgsys.ypf`), и запустите:
```bat
Sborka\build_translation.bat
```
Скрипт прочитает оригинальные `.ybn` напрямую из `pac\bn.ypf`, применит переводы и упакует скрипты вместе с графикой из `Sborka\mod_cgsys\` в `pac\update1.ypf`.

### Быстрое обновление только графики
Если менялись только картинки в `Sborka\mod_cgsys\`:
```bat
Sborka\build_graphics.bat
```

### Сборка `version.dll`
Требуется 32-битный MinGW-w64 (`C:\msys64\mingw32\bin\gcc.exe`):
```bat
HOOK\build_hook.bat
```

# Licenses, Credits & Disclaimers

## Original Game

**Neko☆Koi! ~Nekogami-sama to Nekomimi no Tatari~ (ねこ☆こい！～猫神さまとネコミミのたたり～)** is a visual novel by **Whirlpool**. This patch is for the original 2010 Windows release. Rights to the original script, characters, artwork, music, voice recordings, and game code belong to their respective rights holders.

## Build Credits

- **UniversalInjectorFramework** is an extensible library used to modify the behavior of existing Windows applications from [UIF](https://github.com/AtomCrafty/UniversalInjectorFramework) by AtomCrafty. The upstream repository does not publish a separate license.

## Fan Patch Disclaimer

This is a free, unofficial fan translation patch. It requires an installed copy of the original game. The patch grants no rights to the original game materials.
