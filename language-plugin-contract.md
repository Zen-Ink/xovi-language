# Language plugin contract v1

Canonical checkout: `rm-xovi-extensions/xovi-language`, an independent nested Git repository owned by extensions. Version: 0.1.1.

## QML API

```qml
import org.xovi.Language 1.0
// Use the actual setup page's native LanguageSettings object.
Component.onCompleted: Language.attachNative(languageSettings)
onLanguageSettingsChanged: Language.attachNative(languageSettings)
```

| Member | Contract |
| --- | --- |
| `availableLanguages` | Observable array of `{code, name}`, scanned from loadable native QM catalogs; English always available |
| `languageCode` | Current native language; empty until native startup supplies it |
| `ready` | A live writable native LanguageSettings object is attached |
| `lastScanTime` | Human-readable scan timestamp |
| `attachNative(QObject*)` | Idempotent; validates property/notify signal, disconnects old object before rebinding |
| `selectLanguage(code)` | Returns bool. Rejects unknown codes or missing native object; writes native `languageCode`, checks readback |
| `selectionPending` | Native selection accepted; persisted configuration is being checked, up to three seconds |
| `selectionPersisted` | Requested native value matches the saved authoritative `Language` setting; only then may Intro advance |
| `selectionError` | Empty or `native-unavailable`, `language-unavailable`, `native-rejected`, `persistence-unconfirmed` |
| `selectionChanged` | Persistence/request state changed; `selectLanguage(true)` alone is not durability confirmation |
| `displayName(code)` | Local language name from moved language mapping |
| `rescan()` | Re-read installed native catalogs and emit `languagesChanged` |
| `languageChanged` | Native selection/readiness changed |

GUI thread only. C++ compatibility clients find application direct child `xoviLanguageV1`; use QObject properties and `QMetaObject::invokeMethod`, not class casts across DSOs. The plugin creates the service in a pre-routine before page construction.

## Intro single page integration

Create an independent language step before cloud selection using the existing Ark components. Its model is `Language.availableLanguages`; label is `modelData.name`. Keep the chosen row as an in-memory draft, then call `Language.selectLanguage(code)` from Next. Disable selection while `selectionPending`. Continue only when `selectionPersisted` is true; observe `selectionChanged` for deferred native persistence. Show bilingual loading copy when native language is not ready. Do not create another persistent language field in Intro state.

`CommercialIntro.attachLanguageSettings()` forwards the discovered setup LanguageSettings object into this service. Canonical commercial Intro consumes this API on its independent first page. The singleton provider attaches dynamically-created Intro QML engines to the existing SDK retranslation service.

## Ownership, refresh and persistence

Native `LanguageSettings.languageCode` remains the persistence owner; the plugin does not write another preferences file. Native notify updates the application `xoviNativeUiLanguage` property, which existing SDK `XoviI18n` services observe to reload each plugin's own catalogs and retranslate attached engines. The singleton provider attaches the Intro engine too. A native QTranslator installation hook moved from manager UI provides startup observation; plugin catalogs cannot become native language authority. Direct property notify also covers English transitions without a new translator installation.

QPointer and receiver-scoped connections protect deleted native objects. Rebinding disconnects both prior signal subscriptions. QQmlEngine ownership stays C++; SDK tracks engines with QPointer. File-watch/debounce refresh formerly in Intro is owned here, rearming atomic replacements. Initial attachment always respects native startup language. The service and code are process-lifetime: install/update requires restarting xochitl, not dlclosing a live QML singleton.

## Installation and build contract

Required load order: `qt-resource-rebuilder >=0.3.0` → `xovi-language >=0.1.0` → manager UI / Advanced / commercial Intro. All consumers declare the new dependency in their XOVI metadata; custom-intro's QMD manifest does too. Upgrade the consumers together: old manager UI still owns the translator hook and old Advanced packages still inject the settings language section.

Native translation assets remain firmware-specific. Install the matching loadable `reMarkable_zh_CN.qm` in `/usr/share/remarkable/xochitl/translations` or `:/i18n/translations` **before** showing Chinese. This plugin deliberately does not bundle a stale 3.28 native catalog into 3.29. English source text and Chinese plugin catalogs remain owned by their original plugins. Chinese/English UI acceptance requires the matching native catalog plus each consumer's complete compiled catalog; the scanner does not certify translation coverage. Call `rescan()` after installing a language pack. A missing native Chinese catalog means Chinese is absent from the model, rather than an unusable option.

```
bash xovi-language/build.sh aarch64
bash xovi-language/build.sh arm32
bash xovi-language/build.sh aarch64 package
```

Each architecture uses one build directory. `XOVI_REPO`, `TOOLCHAIN_ROOT` override defaults resolved from the nested repository. SDK headers default to `../sdk` and may be overridden with qmake `XOVI_SDK`. The collection's `build-language` target builds this nested checkout, and `package-qmd` includes its package. Package layout: `manifest.json` and `xovi-language.so` at archive root. No production push/deployment is part of this change.
