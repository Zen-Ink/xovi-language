# Language plugin contract v1

Canonical checkout: `rm-xovi-extensions/xovi-language`, an independent nested Git repository owned by extensions. Version: 0.2.30. Existing QML API remains `org.xovi.Language 1.0`.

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
| `languageCode` | Native startup language; during a plugin selection retain the previous published language until persistence is confirmed |
| `nativeLanguageCode` | Actual native property readback, normalized (`en_US` → `en`, hyphens → underscores) |
| `persistedLanguageCode`, `persistenceSource` | Last selection's saved-language readback and fixed configuration path inspected; diagnostic only |
| `ready` | A live writable native LanguageSettings object is attached |
| `readable` | Current published language has a live native source and no selection is pending; independent of writable readiness |
| `languageSource` | `native-settings`, `native-translator`, or `native-source` (English source text after observed native startup with no native catalog); empty when unconfirmed |
| `lastScanTime` | Human-readable scan timestamp |
| `attachNative(QObject*)` | Idempotent; validates property/notify signal, disconnects old object before rebinding |
| `selectLanguage(code)` | Returns request acceptance, not completion. Writes native `languageCode`, then checks native/saved values after setter callbacks unwind |
| `selectionPending` | Selection in flight; native acceptance and saved configuration are checked, up to three seconds |
| `selectionPersisted` | Requested native value matches the saved authoritative `Language` setting; only then may Intro advance |
| `selectionError` | Empty or `native-unavailable`, `native-replaced`, `selection-conflict`, `language-unavailable`, `native-rejected`, `native-unconfirmed`, `persistence-read-error`, `persistence-mismatch`, `persistence-unconfirmed` |
| `selectionChanged` | Persistence/request state changed; `selectLanguage(true)` alone is not durability confirmation |
| `displayName(code)` | Local language name from moved language mapping |
| `rescan()` | Re-read installed native catalogs and emit `languagesChanged` |
| `languageChanged` | Native selection/readiness changed |

GUI thread only. C++ compatibility clients find application direct child `xoviLanguageV1`; use QObject properties and `QMetaObject::invokeMethod`, not class casts across DSOs. The plugin creates the service in a pre-routine before page construction.

## Intro single page integration

The independent language page calls `Language.selectLanguage(code)` immediately on row activation. Disable selection while pending; show current and requested languages separately. Publish the new page language only after saved readback confirms it. Next only navigates; it never repeats select and cannot advance during a pending/failed page request. Errors retain the target and offer retry. All page prompts use a single current-language rendering, never Chinese/English concatenation. Do not create another persistent language field in Intro state.

`CommercialIntro.attachLanguageSettings()` forwards the discovered setup LanguageSettings object into this service. Canonical commercial Intro consumes this API on its independent first page. The singleton provider attaches dynamically-created Intro QML engines to the existing SDK retranslation service.

## Ownership, refresh and persistence

Native `LanguageSettings.languageCode` remains the persistence owner; the plugin does not write another preferences file. Confirmed native language updates the application `xoviNativeUiLanguage` property. Consumers own their catalogs and observe language changes themselves; Language never creates a cross-plugin translation service or attaches consumer engines to one. Native QTranslator hooks forward install/remove unchanged and observe only successfully installed `reMarkable_*.qm` catalogs. The service tracks their actual installation order and lifetime, dropping successful removals and destroyed objects; it never owns, removes, or replaces translators itself. Deferred refresh coalesces a native remove/install pair and retains the existing selection-persistence publication boundary. Direct property notify remains authoritative while LanguageSettings is attached. Consumers must not filter the scanned native language list merely because their own translations are missing.

The existing native MainView navigation attachment establishes startup completion without opening the language settings page. After that point, or after observing a native catalog installation, absence of native catalogs means English source text. Before such observation an empty translator set is unconfirmed. An attached settings object's current property or the highest-priority live installed native catalog must agree with the published code before `readable` is true; a saved configuration value is not a source. Plugin-owned translators are excluded. Native catalog removal, destruction, English transitions and an empty catalog directory do not retain a stale readable non-English value. `ready` continues to describe only the writable native settings object.

QPointer and receiver-scoped connections protect deleted native objects. Rebinding disconnects both prior signal subscriptions. QQmlEngine ownership stays C++; SDK tracks engines with QPointer. File-watch/debounce refresh formerly in Intro is owned here, rearming atomic replacements. Initial attachment always respects native startup language. The service and code are process-lifetime: install/update requires restarting xochitl, not dlclosing a live QML singleton.

## Local IPC v1 (0.2.0+)

Only the xochitl process automatically listens on `/home/root/.local/share/xovi-language/control.sock`. Language owns the server; no Cloud, broker, manager or login dependency is added. Directory mode is 0700, socket mode 0600, and accepted peers must have the server's effective UID (`SO_PEERCRED`). There is no TCP listener or client-supplied preference path. Native settings remain the only preference writer.

The local endpoint holds an exclusive nonblocking kernel `flock` on the stable
`control.sock.lock` inode. Process exit releases ownership automatically; lock
file contents, machine ID and boot ID are not ownership evidence. The lock file
is not unlinked on shutdown. Under that lock, an owned leftover socket is removed
only after its connection probe reports refused/not found. A live listener is
left intact. Startup failures log their stage and native error for diagnosis.
An unbound native settings object still permits `get` with `ready:false`; it does
not make the IPC listener unavailable.

Readiness requires attachment of the actual firmware LanguageSettings object;
no fabricated settings instance is created. The settings page attaches it.

UTF-8 JSON object per line, protocol `v:1`. Requests:

```json
{"v":1,"id":"r1","method":"get"}
{"v":1,"id":"r2","method":"subscribe"}
{"v":1,"id":"r-prepare","method":"prepare","operationId":"op1"}
{"v":1,"id":"r3","method":"select","operationId":"op1","instanceId":"UUID-from-get","expectedRevision":"1","code":"zh_CN"}
{"v":1,"id":"r4","method":"get","operationId":"op1","instanceId":"UUID-from-get"}
{"v":1,"id":"r-finish","method":"finish","operationId":"op1"}
{"v":1,"id":"r-return","method":"return_status","operationId":"op1"}
```

Responses contain `v`, echoed `id`, `ok`, and `snapshot`; failures add `error:{code}`. Snapshots contain `instanceId`, decimal-string `revision`, `ready`, `readable`, `languageSource`, `languageCode`, `availableLanguages`, and `operation`. Operation is initially `{state:"idle"}`, otherwise `{operationId,requestedCode,state,error}` with state `pending`, `persisted` or `error`. Select and operation-query responses also include the requested `operation` at top level. `ok:true` on select means acceptance, not persistence; inspect its operation state. Querying a retained error operation succeeds (`ok:true`) but still returns that error state. Subscriptions first return a normal snapshot response, then `{v:1,event:"language.changed",snapshot:...}`; events and responses may interleave, so route responses by `id`.

Both QML and IPC use one serialized selection path. Pending selection rejects a new operation as `busy`. Stale expectedRevision returns `conflict`; old instance returns `instance-changed`. Not-ready returns `unavailable` without accepting an operation. Duplicate retained operationId/code returns its recorded state without another write; a different code returns `operation-conflict`. The most recent 64 operations are retained for this process only. Unknown/evicted operation queries return `operation-unknown`; clients must not automatically replay uncertain writes. Completed operation states are historical and immutable; current language/readiness are separate snapshot fields. A new process has a new instanceId and no operation history. Disconnection does not cancel an accepted operation.

On firmware 3.29, an explicit user selection may call `prepare` while unbound. It opens the official language page through the existing navigator; `get` and `subscribe` never open it. Poll `get` for readiness and use its current instance and revision for the one `select`, keeping the same operation ID. After a confirmed terminal selection or a definite pre-selection failure, `finish` requests the normal close signal only once for a visible captured page. Both `finish` and read-only `return_status` return a top-level `returnState` of `pending`, `confirmed`, or `unknown`, as well as the standard snapshot. Only observing that captured page become invisible after the request or be destroyed confirms return; a missing or already invisible page is unknown. A pending selection or another active preparation makes `finish` fail with `native-unavailable`; `return_status` for an unknown or evicted ID returns `unknown`. The most recent 64 finished preparation IDs and their states are retained to reject a late `prepare` arriving after `finish`. Clients must bound status polling and treat timeout or unknown as unconfirmed, without replaying select or forcing another close. A successful prepare or ready snapshot does not mean a language was selected or persisted. Navigation and lifecycle remain subject to actual device verification.

Persistence requires normalized native property and saved authoritative Language value to match. Setter/translator notifications are coalesced and checked after the setter unwinds; delayed checks are scoped to their operation ID. A subsequent stable conflicting native value still fails. Timeout reports native/read/mismatch/unconfirmed errors without rollback or a claim that nothing was saved. Native replacement/loss ends the operation with an error. Snapshots additionally expose `nativeLanguageCode`, `persistedLanguageCode` and `persistenceSource` for diagnosis. This is configuration readback, not a power-loss durability guarantee.

Limits: 16 clients, 4096-byte request line, 64-KiB queued output per client, 16 frames per event-loop turn, five-second partial-frame/non-subscriber idle timeout. Oversized/malformed frames, slow clients or unauthenticated peers are disconnected. IDs use `[A-Za-z0-9._:-]{1,128}`. Other protocol errors include `invalid-request`, `unknown-method`, and native selection errors listed above.

Host diagnostic: `qmake -o build/native/serve/Makefile tools/serve.pro && make -C build/native/serve`, then `build/native/serve/language-serve /absolute/project/private/control.sock [catalog.rcc]`. This runs the real service with no mock native settings; stdin `rescan` refreshes actual catalogs and `quit` stops it. Device preferences are not written, and success here does not validate native persistence.

## Installation and build

### Explicit binding diagnostic (0.2.4)

On the existing same-UID language socket send one line:
`{"v":1,"id":"qa-binding","method":"binding_diagnostic"}`.
No extra fields, object selectors or native method names are accepted. This is a
read-only operation; it does not open pages, select a language, modify operation
history/revision, or subscribe. Existing get/subscribe/select remain unchanged.

Response: `{v:1,id,ok:true,instanceId,revision,diagnostic:{schema:1,bound,
readOnly:true,scope:"bound-settings-and-parent-chain",publicStartupGetterEstablished:false,
objectNames:"omitted-unclassified",propertyValuesRead:false,nativeMethodsInvoked:false,
chain:[...],chainTruncated}}`. Unbound returns an empty chain, not a fake object.
Each node has depth/className, up to16 property declarations (name/type/readable/
writable/notify), up to16 methods declared by that class (signature/returnType/
access/kind), total counts and explicit truncation flags. Qt method access values
are private0/protected1/public2; kinds are method0/signal1/slot2/constructor3.
Names/signatures/types are length bounded. No object names, addresses, property
values, dynamic properties, children or referenced objects are read. Up to6 nodes
including the bound settings are inspected; crossing QObject thread affinity
stops traversal with stopReason=different-thread. The response budget is32KiB;
overflow returns diagnostic-budget-exceeded with no partial diagnostic.

Since 0.2.8, `startupContexts` reports whether the named `languageSettings`
context property resolves to an object in up to eight GUI windows' QML contexts
and their root contexts. It reports only scope and class name; it does not read
the settings value, bind an object, or create a component.

This reveals QObject ownership and declared API only. It does not establish that
an ancestor is a dependency-injection registry, that a getter returns the same
settings, or that the holder is startup-accessible. Further source evidence is
required before introducing automatic attachment.

QA deployment uses the standard language archive upgrade, preserving config and
language. An xochitl application restart is required (no whole-device reboot).
After restart collect get/binding_diagnostic before opening the language page;
if unbound, open the existing native language-and-keyboard page once without
selecting a language, then collect get/binding_diagnostic again. The diagnostic
package does not fix startup readiness, and existing post-page readiness is not
acceptance of a startup fix.

Required load order: `qt-resource-rebuilder >=0.3.0` → `xovi-language` → manager UI / Advanced / commercial Intro. QML persistence consumers require >=0.1.1; IPC consumers require >=0.2.0. The language package is explicitly enabled. Upgrade the consumers together: old manager UI still owns the translator hook and old Advanced packages still inject the settings language section; manager-ui 0.1.2 uses the shared service.

Native translation assets remain firmware-specific. Install the matching loadable `reMarkable_zh_CN.qm` in `/usr/share/remarkable/xochitl/translations` or `:/i18n/translations` **before** showing Chinese. This plugin deliberately does not bundle a stale 3.28 native catalog into 3.29. English source text and Chinese plugin catalogs remain owned by their original plugins. Chinese/English UI acceptance requires the matching native catalog plus each consumer's complete compiled catalog; the scanner does not certify translation coverage. Call `rescan()` after installing a language pack. A missing native Chinese catalog means Chinese is absent from the model, rather than an unusable option.

```
bash xovi-language/build.sh aarch64
bash xovi-language/build.sh arm32
bash xovi-language/build.sh aarch64 package
```

Each architecture uses one build directory. `XOVI_REPO`, `TOOLCHAIN_ROOT` override defaults resolved from the nested repository. SDK headers default to `../sdk` and may be overridden with qmake `XOVI_SDK`. The collection's tracked `intro-candidate` target includes this nested checkout. Package layout: `manifest.json` and `xovi-language.so` at archive root. No production push/deployment is part of this change.
