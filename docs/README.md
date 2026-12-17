# VIGIL — ARTEX Pocket Console

VIGIL is the Cardputer Zero "on-call console" for an ARTEX backend (route B:
ARTEX keeps running on a Linux host, VIGIL is the pocket client).

## Install & launch
- `sudo apt install ./vigil_1.0.0-1_arm64.deb` (or `sudo dpkg -i ...`)
- Open **VIGIL** from APPLaunch. On first run the login screen asks for the ARTEX
  host URL (e.g. `https://artex.example.com` or `http://<lan-ip>:8787`), user name
  and password; press Tab to move, Enter to log in. The settings are saved to
  `~/.config/vigil/config` (chmod 600).

## Offline demo
Set `host=demo` in `~/.config/vigil/config` (or `VIGIL_HOST=demo` in the
environment) to explore all screens with built-in sample data.

## Keys
- 1-6: Home / Tasks / Approvals / Findings / Radar / Settings
- Up/Down: move selection; in Detail 1/2/3: live feed / findings / control
- Enter: open / allow / confirm; Backspace: deny; A twice: always allow (1.6s window)
- R: refresh current view; on Findings (and Detail > Findings) R = retest
- P / T / E: pause-resume / turbo / extend +10 min (Detail > live or control tab)
- Esc: back one level, long Esc (>=0.7s): exit to APPLaunch
- Cardputer Zero built-in keypad: F/X/Z/C act as Up/Down/Left/Right outside text
  entry (login fields still type f/x/z/c). Left/Right switch detail tabs, or cycle
  the six main screens. Aa is Shift.
- SYM layer: custom TCA8418 keycodes are resolved through
  `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` (with a built-in fallback
  table), so SYM-layer symbols (`!@#$%^&*()`, `+-/\{}[]`, `;:'",.?<>`, `_=|@#&*`,
  `~` and backtick) work in text fields.
- Fn combos arriving as standard codes are supported: Delete/KP-Enter/Tab,
  PgUp/PgDn (scroll), Home/End; arrow keys auto-repeat when held.

## Config
`~/.config/vigil/config` (or `$VIGIL_CONFIG`) takes precedence; fallback defaults
are read from `/etc/vigil/config` and `/usr/share/APPLaunch/share/vigil/config`.
Keys: `host=`, `user=`, `token=`, `insecure=0|1` (skip TLS verify for self-signed).

## API used (ARTEX `/api/*`)
- `POST auth/login`, `GET auth/status`, `GET health`
- `GET tasks`, `GET tasks/{id}/coverage`, `POST tasks/{id}/control`, `PATCH tasks/{id}` (turbo), `POST tasks/{id}/extend`
- `GET intercept/pending`, `POST intercept/pending/{id}/decide` (`allowed`/`denied`), `POST intercept/pending/{id}/always-allow`
- `GET exploration/activity?task=&since=`, `GET exploration/findings?task=&limit=`, `GET exploration/findings/stats`, `POST exploration/findings/{id}/retests`
- `GET target-gate/posture`, `POST chat?task=`

## Not supported on device (route B)
Everything else in the full ARTEX web UI (reports, traffic viewer, workspace files,
LLM/skill/model config, datasources, bulk import, etc.) stays on the desktop web UI.
