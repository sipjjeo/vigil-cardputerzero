# PUBLISH — VIGIL

| Field | Value |
|---|---|
| App name | VIGIL |
| Package | `vigil` |
| Version | `1.0.0-1` (arm64) |
| Deb | `build/applauncher-packages/vigil_1.0.0-1_arm64.deb` |
| SHA-256 | `7fc7eaf1838b9deb92ccb4dc05ed9ace2f391ad3ecbcaa8e822d3948ed585ba4` |
| Binary | `build/vigil` (AArch64 ELF, 2.3 MB, NEEDED: libc.so.6, libm.so.6; max GLIBC 2.34) |
| Icon | `assets/vigil.png` (256x256 PNG → `share/images/vigil.png`) |
| Manifest | `app-builder.json` |
| Screenshots | `assets/screenshots/01-home.png`, `02-tasks.png`, `03-approvals.png`, `05-radar.png` (320x170) |
| Prepublish check | passed (strict, 0 errors / 0 warnings) |
| Store listing | title VIGIL · share_code VIGL · categories Development, AI · license MIT · author sipjjeo (Michael Wxh) · locales zh-CN/ja · source_repo https://github.com/sipjjeo/vigil-cardputerzero |
| Demo video | `VIGIL-CZ.mp4` → https://github.com/sipjjeo/packages/releases/download/vigil-demo-1.0.0/VIGIL-CZ.mp4 |
| Publish PR | https://github.com/CardputerZero/packages/pull/1719 (validate CI: success) |
| PR demo comment | https://github.com/CardputerZero/packages/pull/1719#issuecomment-7795548635 |
| GitHub repo | https://github.com/sipjjeo/vigil-cardputerzero |
| GitHub release | https://github.com/sipjjeo/vigil-cardputerzero/releases/tag/v1.0.0 |
| Rebuild | `tools/build_mbedtls.sh && make -j2 device && tools/build_package.sh` |

## Install (device)
```sh
scp build/applauncher-packages/vigil_1.0.0-1_arm64.deb pi@<cardputer>:/tmp/
ssh pi@<cardputer> "sudo apt install -y /tmp/vigil_1.0.0-1_arm64.deb"
```
The postinst restarts the APPLaunch user session as a best-effort step so the
VIGIL entry appears without a reboot.

## Pending TODO (not done on this machine)
- [ ] Real CardputerZero smoke test: fbdev node probe, TCA8418 evdev keys, CJK
      rendering on ST7789V, APPLaunch registration → launch → long-Esc exit.
- [x] Upload to Application Store (`czdev publish` → PR #1719, awaiting maintainer review/merge).
- [x] Demo video posted in PR comment (comment 7795548635).
