# Language plugin contract v1

Canonical checkout: `rm-xovi-extensions/xovi-language`, an independent nested Git repository owned by extensions. Version: 0.2.0. Existing QML API remains `org.xovi.Language 1.0`.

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
| `selectionPending` | Selection in flight; native acceptance and saved configuration are checked, up to three seconds |
| `selectionPersisted` | Requested native value matches the saved authoritative `Language` setting; only then may Intro advance |
| `selectionError` | Empty or `native-unavailable`, `native-replaced`, `selection-conflict`, `language-unavailable`, `native-rejected`, `persistence-unconfirmed` |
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

## Local IPC v1 (0.2.0+)

Only the xochitl process automatically listens on `/home/root/.local/share/xovi-language/control.sock`. Language owns the server; no Cloud, broker, manager or login dependency is added. Directory mode is 0700, socket mode 0600, and accepted peers must have the server's effective UID (`SO_PEERCRED`). There is no TCP listener or client-supplied preference path. Native settings remain the only preference writer.

UTF-8 JSON object per line, protocol `v:1`. Requests:

```json
{"v":1,"id":"r1","method":"get"}
{"v":1,"id":"r2","method":"subscribe"}
{"v":1,"id":"r3","method":"select","operationId":"op1","instanceId":"UUID-from-get","expectedRevision":"1","code":"zh_CN"}
{"v":1,"id":"r4","method":"get","operationId":"op1","instanceId":"UUID-from-get"}
```

Responses contain `v`, echoed `id`, `ok`, and `snapshot`; failures add `error:{code}`. Snapshots contain `instanceId`, decimal-string `revision`, `ready`, `languageCode`, `availableLanguages`, and `operation`. Operation is initially `{state:"idle"}`, otherwise `{operationId,requestedCode,state,error}` with state `pending`, `persisted` or `error`. Select and operation-query responses also include the requested `operation` at top level. `ok:true` on select means acceptance, not persistence; inspect its operation state. Querying a retained error operation succeeds (`ok:true`) but still returns that error state. Subscriptions first return a normal snapshot response, then `{v:1,event:"language.changed",snapshot:...}`; events and responses may interleave, so route responses by `id`.

Both QML and IPC use one serialized selection path. Pending selection rejects a new operation as `busy`. Stale expectedRevision returns `conflict`; old instance returns `instance-changed`. Not-ready returns `unavailable` without accepting an operation. Duplicate retained operationId/code returns its recorded state without another write; a different code returns `operation-conflict`. The most recent 64 operations are retained for this process only. Unknown/evicted operation queries return `operation-unknown`; clients must not automatically replay uncertain writes. Completed operation states are historical and immutable; current language/readiness are separate snapshot fields. A new process has a new instanceId and no operation history. Disconnection does not cancel an accepted operation.

Persistence requires native property and saved authoritative Language value to match. Timeout returns `persistence-unconfirmed` without rollback or a claim that nothing was saved. Native replacement/loss or another native selection during confirmation ends the operation with an error. This is configuration readback, not a power-loss durability guarantee.

Limits: 16 clients, 4096-byte request line, 64-KiB queued output per client, 16 frames per event-loop turn, five-second partial-frame/non-subscriber idle timeout. Oversized/malformed frames, slow clients or unauthenticated peers are disconnected. IDs use `[A-Za-z0-9._:-]{1,128}`. Other protocol errors include `invalid-request`, `unknown-method`, and native selection errors listed above.

Host diagnostic: `qmake -o build/native/serve/Makefile tools/serve.pro && make -C build/native/serve`, then `build/native/serve/language-serve /absolute/project/private/control.sock [catalog.rcc]`. This runs the real service with no mock native settings; stdin `rescan` refreshes actual catalogs and `quit` stops it. Device preferences are not written, and success here does not validate native persistence.

## Installation and build

Required load order: `qt-resource-rebuilder >=0.3.0` → `xovi-language` → manager UI / Advanced / commercial Intro. QML persistence consumers require >=0.1.1; IPC consumers require >=0.2.0. The language package is explicitly enabled. Upgrade the consumers together: old manager UI still owns the translator hook and old Advanced packages still inject the settings language section; manager-ui 0.1.2 uses the shared service.

Native translation assets remain firmware-specific. Install the matching loadable `reMarkable_zh_CN.qm` in `/usr/share/remarkable/xochitl/translations` or `:/i18n/translations` **before** showing Chinese. This plugin deliberately does not bundle a stale 3.28 native catalog into 3.29. English source text and Chinese plugin catalogs remain owned by their original plugins. Chinese/English UI acceptance requires the matching native catalog plus each consumer's complete compiled catalog; the scanner does not certify translation coverage. Call `rescan()` after installing a language pack. A missing native Chinese catalog means Chinese is absent from the model, rather than an unusable option.

```
bash xovi-language/build.sh aarch64
bash xovi-language/build.sh arm32
bash xovi-language/build.sh aarch64 package
```

Each architecture uses one build directory. `XOVI_REPO`, `TOOLCHAIN_ROOT` override defaults resolved from the nested repository. SDK headers default to `../sdk` and may be overridden with qmake `XOVI_SDK`. The collection's tracked `intro-candidate` target includes this nested checkout. Package layout: `manifest.json` and `xovi-language.so` at archive root. No production push/deployment is part of this change.
