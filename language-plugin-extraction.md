# Language plugin extraction — local handoff

## Result and source ownership

- New local Git repository: `/run/media/lurenmax/Data/work/4_workspace/remarkable/xovi-language`.
- Implementation commit: `dfebac95a3316535e9a2c5f498b308b226b159e1`, branch `feature/language-extraction`.
- API/install contract: [language-plugin-contract.md](language-plugin-contract.md).
- Advanced's actual source is `../appload/advanced_settings`; `../rm-xovi-extensions/advanced_settings` is a symlink. The root `DEVELOP_RULE.md` was not present. Read shared AGENTS, project AGENT.md and DESIGN.md before work. No pre-existing sibling language-plugin repository was found; `intro-language-worktree` is a different pre-existing worktree and was not edited.
- Language mapping data was moved, not copied, from Advanced into `data/lang_mappings.json`. Advanced's scanner and three language QMD sections were removed. Advanced now forwards scan requests to `xoviLanguageV1`, reads properties, and connects once to `languagesChanged`; QObject receiver lifetime automatically unsubscribes it.
- Generated architecture builds and inspection output stay under this repository's single `build/` tree. Existing user work in other repositories was neither committed wholesale nor reverted. No remote was added and nothing was pushed.

## Why Intro was missed

The previous injection only changed `/qml/device/view/settings/LanguageAndKeyboard.qml`. Intro independently read `languageSettings.availableLanguageCodes`, which did not include the scanner's additional native catalogs. Its own file watcher was another language-refresh owner. Manager UI observed native translator installation, which alone cannot observe a transition to source English where no new translator is installed.

The plugin now owns catalog discovery, language names, native settings/3.29 shared selector injection, native translator startup observation and native property notifications. The service publishes the existing `xoviNativeUiLanguage` contract so per-plugin SDK catalogs refresh. It subscribes to the native object's notify signal, handles rebinding/destruction, and attaches QML engines for retranslation. All selection goes through the original writable native language property, preserving native persistence.

## Changes handed to Intro/release owner before scope correction

Owner: `ses_ec2cb232cffeckYntN5lgU7RDb`. No further edits to these files after the user assigned exclusive project ownership:

1. `custom-intro/Intro.qml`: added `org.xovi.Language` import; changed current code, model, display name and select handler to the service API. No language-step layout change and no cloud/touch edit.
2. `custom-intro/manifest.json`: added language dependency.
3. `xovi-nfj-cloud/src/IntroState.{cpp,h}`: `attachLanguageSettings` forwards native object; removed the duplicate language watcher/config lookup now owned by plugin. `.xovi` adds dependency metadata.
4. `xovi-extension-manager-ui/src/main.cpp`, `src/bridge.{cpp,h}`, `.xovi`: moved translator override/observer into language plugin and added dependency. Old unused host unit-test references to the removed observer need the manager owner to reconcile if those tests are ever explicitly requested; they were not run or edited.
5. `rm-xovi-extensions/Makefile`: sibling `build-language` and package entry. `docs/language-plugin-contract.md`: link to canonical contract.

These touched files must be reconciled by their owner against newer edits, not blindly restored. Their aarch64 builds passed before the scope correction. No signing inputs or device deployment were touched. The standalone language page and cloud “Next applies selection” interaction remain Intro-owner work.

## Verification performed

No unit tests were written or run.

| Actual operation | Result/evidence |
| --- | --- |
| `bash build.sh native -j4` | Host Qt5 shared plugin built |
| `bash build.sh aarch64 -j4` | Qt6 production-architecture build passed; `build/aarch64-build.log` |
| `bash build.sh arm32 -j4` | ARM build passed; `build/arm32-build.log` |
| `make inspect`, then `build/native/inspect build/native/xovi-language.so ../llm-translator/lang.rcc` | Loaded actual built plugin and existing RCC into a live Qt process; discovered 17 usable languages including English, simplified and traditional Chinese; `build/native/language-inspection.json` |
| Same inspector without RCC | English-only model, native readiness false; no preference writes; `build/native/no-catalog-inspection.json` |
| Real qmldiff apply against 3.27.1.0 export | LanguageAndKeyboard injection passed; `build/qmd-3.27` |
| Real qmldiff apply against 3.28.0.164 export | LanguageAndKeyboard injection passed; `build/qmd-3.28` |
| Real qmldiff apply against exported 3.29 fixture | Native settings and shared LanguageSelector injection passed; `build/qmd-3.29` |
| Advanced aarch64 rebuild | Passed after adding explicit QCoreApplication include; `../appload/advanced_settings/build/aarch64/language-extraction-rebuild.log` |
| Local aarch64/arm32 package creation | Manifest normalization and archive build passed; `build/*-package.log` |
| Advanced `git diff --check` / new-repository staged diff check | Passed |

The XOVI generator's generic override declaration produces a function-cast warning; the same ABI pattern was moved from manager UI. Compilation succeeded. No device was deployed, no native firmware UI was launched on device, and no formal release was produced.

## Artifact hashes

SHA-256, local candidates from implementation commit above:

```
c6accbb2d4f0b40bbb6dca440b1711880b1a85a40b202c84740478367804bd29  build/aarch64/xovi-language.so
cd9f8a40fe60856beb97edb537fea5e3d562b63dc8da5f583dda4177927124eb  build/arm32/xovi-language.so
563fc19063edc1729fa7d4789132a0b67d352483d84d3fc54ab901fdface3f7c  build/aarch64/xovi-language.tar.gz
491a81fa3170ef1605a86d2e93bfa6949e89a51f9bc532f8b79f30a1db86ab28  build/arm32/xovi-language.tar.gz
```

## Integration steps and remaining acceptance

1. Intro/release owner reconciles the handed-off consumer changes and creates the separate language step using the canonical API contract.
2. Include `xovi-language >=0.1.0` after qt-resource-rebuilder and before all consumers. Upgrade old manager UI and Advanced simultaneously to avoid duplicate hooks/injection.
3. Supply firmware-matched native Chinese QM resources and each plugin's Chinese catalogs. The host inspection proves discovery/loadability of existing assets, **not** complete Chinese coverage for every firmware string. The repository does not silently ship the available 3.28 catalog as a 3.29 translation pack. Full native/plugin Chinese text coverage remains an integration acceptance item.
4. Release owner builds the consumer set and performs device acceptance: initial language page, Chinese→English→Chinese live refresh, native settings round trip, Intro reopening, process restart/persisted language, missing-catalog handling and native-object replacement. Device acceptance was explicitly outside this task.

The independent plugin implementation and Advanced extraction are complete locally. Full-language coverage and separate-page device UX are not claimed as accepted.
