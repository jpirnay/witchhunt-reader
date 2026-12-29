# Plugins

Status: upstream's web and device plugins run here as far as the owner's decisions reach: the relay and fetch with
per-plugin host approval (#797), the Plugin Hub on the Plugins page, marked by compatibility (#807), `device.json`
catalogs in the browser (#809), their sign-in, XML (WebDAV) catalogs and plugin-named files (#814), `device.json`-only
plugins in our catalog (#824), a failed `/api/fetch` naming the server's answer (#827), dot folders listed by path
(#828), `api.crypto` for the Hub's `protected-content` (#857) and the device events, step 1 (#861), with a sleep join
that gives up on a missing network, backs off after 3 failures and merges queued `sleep.enter` events. What runs and
how is in [sd-plugins.md](../sd-plugins.md). The decisions: hosts are approved per plugin on the Plugins page,
`device.json` catalogs run in the browser and never on the reader, events run on all boards, and the Hub's plugins are
offered (fetched at install, never copied here: the Hub and sd-plugins have no license).

## Open

- **`protected-content` with a real account**: run on devices up to its sign-in and end to end against a mock Adobe
  service; a real Adobe ID is open (the owner's go first). Tracked in [protected-content.md](protected-content.md).
- **Not tried live**: the sign-in flows (password grant, device code), for want of accounts; the WebDAV catalog
  against the owner's server (a LAN test server of our own was refused by the session's safety checks). Dropbox's
  `refresh` auth type is not supported and is shown as "does not run here" (`src/network/html/js/plugin-catalog.js`).
- **Events, step 2: parked** (owner). Step 1 (the queue, `reader.open`/`exit`/`session`, `sleep.enter`, the drain on
  a Wi-Fi join and at sleep, on the C3s from a clean boot) is in, #861; see
  [sd-plugins.md](../sd-plugins.md#events-the-reader-sends-a-plugins-requests). Step 2 would bring:
  - the `<book>.meta.json` sidecar, written by the Plugins page's catalog runner after a download from the
    `device.json`'s `sidecar` field, which `require_meta` handlers need. Gain: Readeck sends reading progress back to
    the article (its `reader.exit` and `sleep.enter` handlers). Downloading from Readeck's catalog works already. The
    firmware side (`require_meta` matching, `{meta.*}` templates, `src/util/PluginEventCore.h`) is in;
  - `book.downloaded`, which the browser would report to the reader through a small endpoint after a catalog
    download. Gain: ybx's handler for it; its other events run already. The event name is known to the queue
    (`PluginEventCore.h`) but nothing emits it;
  - a password grant's token refresh on 401/403. No event plugin in the Hub uses one.

  Take it up when someone uses Readeck or ybx. Meanwhile the Plugins page marks those handlers "not sent yet".
- **Not done from the survey**: an `/api/settings?keys=` filter (`CrossPointWebServer::handleGetSettings` reads no
  arguments); the job queue (`registerAction` only warns, `src/network/html/shared/PluginHost.js.inc`). The job queue
  matters to `protected-content` ([protected-content.md](protected-content.md)): it renews a loan only as a queued job
  (`renew`, a new `.acsm` for a book already on the card), so renewing a loan does not work here; fetching the book
  again does.

Survey and decisions: `~/.local/state/witchhunt-work/plugin-survey/plugin-survey-2026-11-16.md`.

## What a power cut during an update can leave (fonts and plugins)

Planned for: 2.61. Since 2.60 an update sets the old folder aside, moves the new one in its place and removes the old one
(`lib/FsHelpers/FolderReplace.cpp`). A cut leaves the old or the new folder whole. Two leftovers, both found by reading
the code:

- **A folder set aside that the card will not let go is tried each time the fonts or plugins are listed.**
  `FolderReplace::recoverAll()` reads the folder from the start again after each one it finds, so each that stays costs
  one more reading, and the list is then made a second time. Nothing is lost. Next step: remember that it was tried,
  until the next start or the next install.
- **A plugin copied by hand can lose sight of what it had saved.** `PluginLocations::installStaged()` puts an update under
  the install folder and then moves the saved files over from a copy in another folder, such as `/plugins`. When the power
  goes between the two steps, the files stay in the old folder, and no later update looks there: the new folder is found
  first. Next step: look for a hidden copy in the other folders when the plugins are read, and finish the move.
- Not shown, only possible: an install and the clean-up after a cut (`recover()`) for the same folder in two tasks at the
  same moment. `replacing` keeps the clean-up out during a replace, but not a replace out during a clean-up.
