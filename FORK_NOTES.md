# Flash cards fork notes

This fork adds an Anki flash-card mode to CrossPoint Reader. The cards come from
the owner's self-hosted bridge (`../ankibridge`). The bridge does all
scheduling. The device shows cards, records grades offline, and uploads them later.

Code survey done against upstream `develop` at `66873570`.

## Decisions

| Area | Decision |
| --- | --- |
| API contract | The bridge code (`ankibridge/bridge/app.py`, `core.py`) is the contract. The device brief's contract section is out of date. |
| Mock bridge | None. Test against a locally run bridge; the bridge has its own test suite. |
| Transport | `http://` or `https://` by URL scheme. HTTPS uses `setInsecure()`, like every other upstream client. No CA handling. |
| Secrets | Same approach as upstream: config JSON on SD, with the API key obfuscated (`lib/Serialization/ObfuscationUtils`, tied to the chip's MAC). |
| Desk mode | Power button wakes the device. The wake press reveals the answer. Front buttons grade, the next front is drawn, then the device sleeps. |
| Orientation | Portrait or landscape, chosen in flash-card settings. Set per activity; no upstream change. |

## Bridge API (as built)

All under `/api/v1`. Every endpoint except `/health` needs
`Authorization: Bearer <key>`. Times are UTC milliseconds since the epoch. IDs
are JSON integers (Anki ids fit in int64).

| Request | Response |
| --- | --- |
| `GET /health` | `{"ok": true}` |
| `GET /status` | `server_time_ms`, `sync_state` (`ok`, `syncing`, `error`, `full_sync_required`), `last_sync_ms`, `pending_answers`, `due{new,learning,review}` |
| `GET /decks` | `{"decks": [{"id", "name", "due"{...}}]}` |
| `GET /cards/next?deck_id=&limit=` | `deck_id`, `generated_at_ms`, `cards[]` of `card_id`, `note_id`, `mod`, `queue`, `front`, `back`, `has_media`, `truncated`, `next_intervals{again,hard,good,easy}`. `limit` is 1 to 50, default 10. No `deck_id` means the default deck. |
| `POST /answers` | Body `{"answers": [{"id", "card_id", "card_mod", "rating", "answered_at_ms", "time_taken_ms"}]}`, at most 100 (`max_batch_size`). Returns `{"results": [{"id", "status"}], "sync_queued"}`. |
| `POST /sync` | 202 `{"sync_queued": true}`, or 429 with `Retry-After` |

Answer rules:

- `id` is a UUID string made once, when the grade is made. A retry reuses it.
- `rating` is 1 Again, 2 Hard, 3 Good, 4 Easy.
- `answered_at_ms` must be greater than 0, or the answer is `invalid` and lost.
  Use `time()` from `lib/TrustedTime`, which always has a floor kept in NVS.
- `time_taken_ms` is 0 to 3,600,000. Cap it on the device at 60,000.
- Result statuses: `applied`, `duplicate`, `stale`, `not_found`, `invalid`.
  All are final, so remove the answer from the queue for every one of them.
  While the bridge is in `full_sync_required`, `/answers` returns 409 and nothing
  is applied; keep the queue.

Errors: `{"error": {"code", "message"}}`. 400 `invalid_request`, 401
`unauthorized`, 404 `not_found` or `deck_not_found`, 409 `full_sync_required`,
`refused` or `not_logged_in`, 503 `busy` with `Retry-After`.

## Upstream touchpoints

Each is meant to be a small call into `src/flashcards/`. File and line are from
`66873570`.

1. **Home menu (done).** `HomeMenuItem::FLASHCARDS` in
   `src/activities/ActivityManager.h`; `hasFlashcards` and the two index maps in
   `src/activities/home/HomeActivity.h`; count, label, icon and dispatch in
   `src/activities/home/HomeActivity.cpp`. The entry sits above Settings on the
   classic list Home only; the cover-grid Home (PSRAM boards) is unchanged.
   The icon is `UIIcon::Flashcards` (end of the enum in
   `src/components/themes/BaseTheme.h`), drawn from
   `src/components/icons/flashcards.h` by Lyra's `iconForName`
   (`src/components/themes/lyra/LyraTheme.cpp`). Classic and RoundedRaff draw
   no Home icons. Regenerate the icon with `tools/flashcards-icon/make_icon.py`.
2. **Sleep screen.** In desk mode, take the keep-the-current-screen path in
   `SleepActivity::onEnter` (`src/activities/boot_sleep/SleepActivity.cpp:733`),
   which already exists for Quick Resume (`renderLastScreenSleepScreen`).
3. **Wake routing.** One branch beside `goToReader` at the end of `setup()`
   (`src/main.cpp`, about line 940), plus the Quick Resume frame save in
   `enterDeepSleep()` (`src/main.cpp:599-616`).
4. **Updater.** Repoint `latestReleaseUrl` (`src/network/OtaUpdater.cpp:22`)
   at this fork's releases.

## Survey answers

**Wake and sleep (X4).**

- Front and side buttons are ADC resistor ladders (freeink-sdk `InputManager`).
  Only the power button is armed as a wake source
  (`PowerManager::armPowerButtonWakeup`).
- On Xteink C3 boards, sleep drives GPIO13 low, which cuts battery power
  (`lib/hal/HalPowerManager.cpp:99-110`). Every wake is a cold boot. Only SD and
  NVS survive, so a timed wake is not possible.
- `getWakeupReason()` reports a power-button boot as `PowerButton`
  (`lib/hal/HalGPIO.cpp:338`).
- A wake click only counts when Settings "Short Power Button Press" is set to
  Sleep. Otherwise the button must be held (`src/main.cpp:818-834`).
- Quick Resume saves the frame to `/.crosspoint/sleep_frame.bin`. The next wake
  skips the splash and repaints with FAST_REFRESH, about 500 ms
  (`src/main.cpp:860-900`). Desk mode should use the same path.
- While awake, a short power press is handled by the main loop before the
  activity sees it (`src/main.cpp:1186`). With the Sleep setting it sleeps,
  which is the right desk-mode behaviour.

**Activities.** `Activity` has virtual `onEnter`, `loop`, `prepareForSleep`,
`preventAutoSleep` and `isReaderActivity` (`src/activities/Activity.h`).
`ActivityManager` has `replaceActivity` and `pushActivity`; see
`docs/activity-manager.md`.

**Orientation.**

- `GfxRenderer::setOrientation()` is per activity; the reader applies its own
  (`src/activities/reader/ReaderUtils.h:41`).
- `drawButtonHints` always draws in portrait along the physical button edge
  (`src/components/themes/BaseTheme.cpp:214`). In landscape it would draw
  sideways, so the study screen draws its own grade labels.
- Front buttons follow orientation only when `frontButtonFollowOrientation`
  is set (`src/MappedInputManager.cpp:133-180`). Grades should be bound to
  physical buttons, so read them unmapped or account for this setting.

**Networking.**

- The freeink-sdk `SecureNet` `SecureHttpClient` (wolfSSL) streams bodies to a
  callback, reuses keep-alive connections and has `setInsecure()`.
- Upstream clients: `src/network/HttpDownloader.cpp`, `src/util/PluginHttp.cpp`,
  `src/sync/SyncRequest.cpp`. ArduinoJson is linked.
- Saved Wi-Fi networks are in `/.crosspoint/wifi.json` (`WifiCredentialStore`).
  The sleep-time join is `joinWifiForSleep()` (`src/main.cpp:408`).

**Settings.** Upstream settings are JSON on SD
(`/.crosspoint/settings.json`, `PersistableStore`), not NVS.
`KeyboardEntryActivity` exists for typing a URL and key.

**Fonts.** `NOTOSANS_12/14/16/18`, `UI_10/12` and `SMALL` (`src/fontIds.h`).
NotoSans and the UI fonts cover Latin-1 and Latin Extended-A, so ñ and the
accented vowels draw. 18 pt is the largest built-in size.

**Release.** `.github/workflows/release.yml` builds `firmware.bin` per device
env and uploads `crosspoint-<version>-<device>.bin`.

**Plugin system.** `docs/sd-plugins.md` is declarative only: catalogs and event
replay. It cannot host a study screen, so this stays a fork.

## Flash-card code

All in `src/flashcards/`:

| File | Role |
| --- | --- |
| `FlashcardStore` | SD files under `/.flashcards`: decks, card cache index, answer queue, settings |
| `CardText` | Fits card text to a box: wraps, shrinks a font step at a time, ellipsis at the end |
| `CardFont` | The card font's sizes as font steps: built-in NotoSans, or an SD `.cpfont` family |
| `FlashcardDeckListActivity` | Home > Flash cards: decks, queue size and clear, orientation, card font |
| `FlashcardFontActivity` | Card font picker: built-in, then installed SD families |
| `FlashcardStudyActivity` | Front, reveal, back, four grades |

Design points:

- The cache is indexed by file offset; only the current card's text is held in RAM.
- Large card text draws NotoSans 18 scaled up with `drawScaledCodepoint` (the drop-cap path),
  at 2x, 1.5x and 1.25x, then the unscaled 18, 16, 14 and 12 pt fonts. Text with a glyph
  NotoSans lacks skips the scaled steps, because only `drawText` falls back to other fonts.
- "Front text" sets the front of a card to Regular (default) or Bold. .cpfont families have only
  regular, bold, italic and bold-italic, so there is no in-between weight.
- The card font setting picks an SD `.cpfont` family instead (`/.fonts` or `/fonts`, as for
  the reader). The study screen loads every size it ships from 12 pt up (at most 8, while
  the largest free heap block is at least 48 KB) under its own font ids, and unloads them on
  exit. The largest size is scaled up to about 36, 28 and 22 pt when it is smaller than
  those. Layout prewarms each size's glyphs for the card text in one SD pass. A missing or
  unloadable family falls back to NotoSans. TTF files are not offered: the X4 has no vector
  font engine. To make a family with large sizes:
  `python lib/EpdFont/scripts/fontconvert_sdcard.py --regular R.ttf --bold B.ttf
  --sizes 12,14,16,18,24,28,36 --intervals latin-ext,punctuation --name Family --output-dir Family`
- Grades follow screen reading order: left to right in portrait, top to bottom in landscape.
  Each physical slot is mapped through the user's front-button remapping, so a grade always
  follows the label drawn beside its button.
- Either side button opens a menu over the card (Resume, Back to decks, Exit to Home), on
  the front or the back. In the menu the front buttons are Close, Select, Up and Down, Up being
  the one first in reading order; the side buttons also move. A 1 s hold on Back leaves for
  the deck list from anywhere. Front buttons reveal on the front and grade on the back.
- The study screen sleeps after CrossPoint's own "Time to sleep" setting, like the reader.
- An Again card is not shown again in the same offline session. A second answer for the
  same card at the same `mod` would come back `duplicate`; the next fetch brings it back.
- UI text is English literals in the flash-card code and the Home entry, to keep upstream
  translation files untouched.

## Testing without a bridge

`tools/flashcards-fixture/make_fixture.py <dir>` writes a `.flashcards` folder with two
decks (24 and 4 cards: accents and ñ, a long multi-line back, an empty front, an empty-looking
back, an unbreakable long word, and all three queues). Copy it to the SD card root.
`/.flashcards/queue.jsonl` then collects one line per grade, in the `POST /answers` shape.
To study the same cards again, use "Clear waiting answers" in the flash-card list (it
asks first), or delete the file.

## Still to check

- Which panel edge the front buttons sit on in landscape, on the device. From
  `getOrientedViewableTRBL`, `LandscapeCounterClockwise` should put them on the right.
- Heap headroom for a wolfSSL handshake with the reader caches freed.
- Release workflow changes for a single-device (X4) fork build.
