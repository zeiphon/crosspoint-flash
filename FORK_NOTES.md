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
| Desk mode | A flash-card setting. Power button wakes the device. The wake press reveals the answer. Front buttons grade, the next front is drawn, then the device sleeps. |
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
| `GET /cards/next?deck_id=&limit=&ahead_days=` | `deck_id`, `generated_at_ms`, `cards[]` of `card_id`, `note_id`, `mod`, `queue`, `front`, `back`, `has_media`, `truncated`, `next_intervals{again,hard,good,easy}`. `limit` is 1 to 500, default 10. `ahead_days` is 0 to 30, default 0. No `deck_id` means the default deck. |
| `POST /answers` | Body `{"answers": [{"id", "card_id", "card_mod", "rating" or "action", "answered_at_ms", "time_taken_ms"}]}`, at most 100 (`max_batch_size`). Returns `{"results": [{"id", "status"}], "sync_queued"}`. |
| `POST /sync` | 202 `{"sync_queued": true}`, or 429 with `Retry-After` |

Answer rules:

- `id` is a UUID string made once, when the grade is made. A retry reuses it.
- `rating` is 1 Again, 2 Hard, 3 Good, 4 Easy.
- `"action": "suspend"` in place of `rating` suspends the card in Anki. It follows the same
  rules: queued with the grades, `stale` if the card changed, `duplicate` on a retry. A bridge
  older than this action answers `invalid`, and the suspension is lost.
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
2. **Sleep screen (done).** `Activity::sleepsOnCurrentScreen()` (`src/activities/Activity.h`),
   read by `ActivityManager::goToSleep` and passed to `SleepActivity` as `keepScreen`, which
   takes the Quick Resume path (`renderLastScreenSleepScreen`: the frame stays, a moon is added).
   The study screen returns true, so it sleeps on the card instead of the sleep image.
3. **Wake routing and desk mode (done).** One branch beside `goToReader` at the end of `setup()`
   (`src/main.cpp`, about line 965): `FlashcardStudyActivity::afterWake`. The study screen's
   `prepareForSleep()` (upstream's hook, called from `enterDeepSleep()`) writes
   `/.flashcards/resume.json` (deck, card, and whether to open on the answer); the next
   non-silent boot takes (deletes) it and opens that deck on that card.
   Holding Back while waking goes Home, as upstream does for books. Desk mode's sleep after a
   grade is `Activity::wantsSleepNow()` (`src/activities/Activity.h`, passed through
   `ActivityManager`), checked in the main loop just before the auto-sleep timeout, which calls
   upstream's `enterDeepSleep()`. A sleep wake skips the
   splash; the card's first paint is a HALF_REFRESH over the retained frame. Desk mode may add
   the Quick Resume frame save (`enterDeepSleep()`, `src/main.cpp:599-616`) to make it FAST.
   Also: `SILENT_REBOOT_TARGET_FLASHCARDS` and `silentRestartToFlashcards()`
   (`src/main.cpp`, `src/SilentRestart.h`), so leaving the sync screen reboots into the flash-card
   list, as upstream's Wi-Fi screens reboot to give the heap back.
5. **Protected paths (done).** `/.flashcards/settings.json` is in `SENSITIVE_FILES`
   (`src/network/ProtectedPaths.h`), like upstream's credential stores, so web requests and
   plugins cannot read the obfuscated key.
6. **Web settings page (done).** `GET`/`POST /api/flashcards` (`handleGetFlashcardSettings`,
   `handlePostFlashcardSettings` in `src/network/CrossPointWebServer.cpp`) and a Flash Cards card
   in `src/network/html/SettingsPage.html`, above Wi-Fi Networks, with its own Save. All the
   flash-card settings; the API key is write-only (blank field, "(unchanged)", Clear).
   Documented in `docs/webserver-endpoints.md`.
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
| `FlashcardDeckListActivity` | Home > Flash cards: decks, sync, bridge URL and key, queue size and clear, study ahead, orientation, card font |
| `FlashcardFontActivity` | Card font picker: built-in, then installed SD families |
| `FlashcardStudyActivity` | Front, reveal, back, four grades; a menu with Suspend card |
| `FlashcardBridge` | `BridgeClient`: GET and POST to `/api/v1` with the bearer key, or a GET saved to SD |
| `FlashcardSync` | `runSync`: send answers, fetch decks and cards; the sleep-time sync |
| `FlashcardSyncActivity` | Sync now: Wi-Fi, progress and a summary around `runSync` |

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
- Either side button opens a menu over the card (Resume, Suspend card, Sync now, Back to decks,
  Exit to Home), on the front or the back. Suspend card asks first (Cancel is the default), then
  queues the suspension like a grade and shows the next card. It does not start a desk-mode
  sleep. In the menu the front buttons are Close, Select, Up and Down, Up being the one first in
  reading order; the side buttons also move. A 1 s hold on Back leaves for
  the deck list from anywhere. Front buttons reveal on the front and grade on the back.
  A grade counts on release, only for a press made at least 400 ms after the answer appears;
  a button held through the reveal never grades, and two grade buttons pressed together record
  nothing, so a brushed neighbour cannot grade.
- The study screen sleeps after CrossPoint's own "Time to sleep" setting, like the reader.
- Sleeping on the study screen and waking (power button) opens the same deck on the same card,
  found by id so a sleep sync that reorders the cache does not swap it. A card no longer cached
  starts the deck as usual.
- **Desk mode** (flash-card setting, off by default): after a grade the next front is drawn with
  "Power button: show answer" in place of the hints, and the device sleeps at once. The wake
  opens on that card's answer, so the power press is the reveal. A grade that ends the deck
  sleeps on "All done" instead; one that hits an error stays awake. Left awake on an answer, the
  device sleeps on the usual timeout and wakes on the same answer. While studying in desk mode the
  sleep sync waits until 10 answers are queued (`DESK_SYNC_ANSWERS`), or the deck is done, so
  Wi-Fi is not joined after every card. A wake click needs Settings "Short Power Button Press"
  set to Sleep; otherwise the power button must be held. No frame is saved, so the wake paints
  with HALF_REFRESH; the Quick Resume frame might allow FAST (untested on the X4's SDK).
- An Again card is not shown again in the same offline session. A second answer for the
  same card at the same `mod` would come back `duplicate`; the next fetch brings it back.
- UI text is English literals in the flash-card code and the Home entry, to keep upstream
  translation files untouched.

## Sync

- **Settings.** `bridge_url` and `api_key_obf` in `/.flashcards/settings.json`. The key is
  obfuscated with `ObfuscationUtils` and never logged or shown; the API key row only says Set or
  Not set. Typing the URL and key on the device works, but a file is easier: put
  `/flashcards-bridge.json` at the SD root (the web file manager does not open dot folders),
  `{"url": "http://192.168.2.191", "api_key": "..."}`. Opening Flash cards imports it and
  deletes it. A URL without a scheme gets `http://`; trailing slashes are dropped.
- **Order.** Join Wi-Fi (upstream's picker, which joins a saved network by itself). Send the queue
  in batches of 50. Every result status is final, so each reported id leaves the queue; unreadable
  lines go too. A 409 `full_sync_required` keeps the queue and carries on to fetching. Then
  `GET /decks` replaces `decks.json`, and each deck's `GET /cards/next?limit=500` replaces its
  cache. Cache files of decks that are gone are deleted. A bridge from before the 500-card limit
  answers 400; the sync then asks again with `limit=50`, as before, and the summary says to update
  the bridge.
- **Study ahead** (off by default). Every sync, the sleep sync included, adds `ahead_days=7`: when
  today's queue has fewer than 500 cards, the bridge fills the rest with reviews held back by the
  daily limit, then with the coming week's, soonest first. It is for time offline. Anki gives early
  reviews shorter intervals, so turn it off again afterwards; the next sync goes back to today's
  cards. New cards keep Anki's daily limit. For more, use Custom study, "Increase today's new card
  limit", in Anki on the day; sync Anki, wait for the bridge's next sync (up to 10 minutes, or
  `anki-bridge-admin sync`), then sync the device.
- **Offline limits.** Up to 500 cards a deck (fewer when they do not fit in the bridge's 512 KB
  response) and 1000 waiting answers in all. The card index takes 16 bytes of RAM a card, 8 KB for
  a full deck.
- **Before a flight.** Turn Study ahead on and Sync when sleeping off, then Sync now. With no network
  in range, every sleep with answers waiting would spend about 10 s trying to join Wi-Fi, or a few
  seconds scanning when several networks are saved. Afterwards, turn Study ahead off and Sync when
  sleeping on, then Sync now.
- **Memory.** The bridge caps `/cards/next` at 512 KB by default. It is streamed to
  `cache/<id>.part`, then split one card at a time into `<id>.jsonl` (through `.tmp` and
  `replaceFile`), so a card download never sits in RAM whole.
- **Code.** `FlashcardSync` (`runSync`) does the work with no screen. `FlashcardSyncActivity` adds
  Wi-Fi and progress; the sleep hook calls it directly.
- **Where.** Flash cards > Sync now; the study menu (Resume, Suspend card, Sync now, Back to decks,
  Exit to Home); Confirm on the "All done" screen.
- **Finished.** Back is "Decks" (the flash-card list) and Confirm is "Study". Each acts on the
  release of a press made on this screen, so a release left over from the Wi-Fi save prompt is
  ignored and the next screen gets no release.
  When the sync started in a deck, Study opens that deck. When it started from the flash-card
  list, Study opens the last deck studied if it has cached cards, else the first deck that has
  some (`pickStudyDeck`). With no cached cards, Confirm has no label and does nothing. Backing out
  of the Wi-Fi picker returns to where the sync started.
- **Last deck.** The study screen writes the deck it opens to `/.flashcards/last_deck.json`
  (`saveLastDeck`), only when it changes. It is not in `settings.json`, so this automatic write
  can never rewrite the bridge URL or key.
- **Leaving.** The sync screen reboots (`silentRestartToFlashcards`) when it turned Wi-Fi on.
  `FlashcardSyncActivity::afterRestart` then opens the deck named in `/.flashcards/resume.json`
  (written before the restart, deleted on read), or the flash-card list.
- **On sleep.** `syncFlashcardsOnSleep` in `src/main.cpp` runs after upstream's book sync, once the
  sleep screen is up. It only runs when "Sync when sleeping" is on (the default), the bridge is set
  up and `queue.jsonl` exists, and it uses upstream's `joinWifiForSleep` (saved networks in range,
  10 s per network, skipped below 20% battery). Failures are only logged. In desk mode it waits for
  10 queued answers or the end of the deck (`holdSleepSync`).
- **Not handled yet.** `Retry-After` is not shown; a busy bridge just says to try again. A sync that
  sends answers and then fails to fetch leaves the old cache, so those cards can be studied again;
  the bridge answers `stale` for them.

## Testing without a bridge

`tools/flashcards-fixture/make_fixture.py <dir>` writes a `.flashcards` folder with two
decks (24 and 4 cards: accents and ñ, a long multi-line back, an empty front, an empty-looking
back, an unbreakable long word, and all three queues). Copy it to the SD card root.
`/.flashcards/queue.jsonl` then collects one line per grade or suspension, in the `POST /answers` shape.
To study the same cards again, use "Clear waiting answers" in the flash-card list (it
asks first), or delete the file.

## Later

- **Desk mode: sleep after a short idle, not straight after each grade.** Answering several cards
  in a row is common even at a desk. Show the next front as usual, sleep after about 30 s idle
  (shorter than "Time to sleep"; maybe a setting), and keep waking onto the answer.

## Still to check

- Timing with full caches on the device. Opening a deck, and every wake from sleep on the study
  screen, indexes the whole cache file: the debug log shows "Indexed N cards in M ms". The deck
  list reads every cache file in full to count its cards. Each sync downloads up to 500 cards for
  every deck, parent decks included. If any of these is slow, storeCards could write a small
  binary index (card id and offset) beside each cache file.
- Heap after the study screen opens with a full deck, a full answer queue and an SD card font.
- Which panel edge the front buttons sit on in landscape, on the device. From
  `getOrientedViewableTRBL`, `LandscapeCounterClockwise` should put them on the right.
- Heap headroom for a wolfSSL handshake with the reader caches freed.
- Release workflow changes for a single-device (X4) fork build.
