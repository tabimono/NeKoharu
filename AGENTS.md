# Working on Tsurugi

Tsurugi, NeKoharu before it, is a local-first manga translator: a native desktop app in Blood for Linux and Windows, kept buildable for macOS. This file holds durable decision rules and the traps of building and testing. Architecture, model inventories, and anything else a refactor can change belong in the packages' own comments.

## Product

- Models run on the user's machine. Pages and text leave it only through a hosted provider the user chose.
- Editor behavior that is not already specified matches Photoshop or Clip Studio Paint. Ordinary editing happens in the app, not through an export and re-import round trip.
- Desktop API keys and sign-in tokens are stored encrypted, with the key kept in the OS credential store. Do not fall back to a project environment file.

## Changes

- Never add backward compatibility, except that a project file a release wrote keeps opening. When an API, schema, file format, configuration, or ownership boundary changes, delete the replaced form: no alias, forwarding layer, compatibility parser, upgrade decoder, stub, or disabled flag.
- Changing a released project format ships an upgrade to the new one, which leaves the file as it was if it fails. A format no release wrote gets no upgrade.
- Prefer a coherent ownership redesign over cosmetic renaming. Defaults and provider-specific behavior belong to the component that owns them, not to a central list of special cases.
- Make the smallest change that solves the problem. Leave unrelated configuration, documentation, generated files, and workflows alone. A feature does not land beside drive-by cleanup.
- When two changes implement the same workflow, keep one and extend the existing command or configuration.
- If the code you are changing has moved, rebase onto its new owner. Do not port a patch onto a deleted tree.
- Invalid configuration and model output fail closed. A project file fails to open only when it doesn't parse, isn't this app's format or version, or would crash a reader; its structure is kept by the operations that write it, not checked again. Do not add a repair or defaulting layer that can change meaning.

## Code

- Write the smallest code that does the job. Inline a helper with one caller, keep a small module in its parent, and do not wrap a type without adding a responsibility.
- Reach for a library before writing code: a well-known external one first, then a package in this repository. Hand-write only what none covers, and prefer a cross-platform library to per-platform branches.
- Keep safe public APIs apart from unsafe FFI, dynamic loading, and build integration.
- Do not hand-edit generated or derived source. Change its input and rerun the generator.
- Comments explain ownership, invariants, upstream mapping, or a deliberate divergence. Do not narrate straightforward code.
- Do not commit credentials, model weights, datasets, generated outputs, or machine-specific files.
- Search with `rg`, never `grep`.

## Interface

- User-visible strings go through the translation function and the locale files in `assets/locales`. Hardcoded English in a translated surface is incomplete.
- An interface language's display name is that language's own name in every locale.
- The translation-target language list stays in the active UI language. Drop a country name unless the entry is a real variant.
- Do not show status the current selection already implies. Do not add a second job kind, cancel path, or counter for an operation an existing command covers.
- Use the existing control library for standard interaction. Commit on selection or an uncanceled drop, never on focus or hover. Ignore a canceled drag. A shortcut never steals keys from a focused control.

## Models

- A port stays structurally traceable to a commit-pinned upstream implementation. Preserve checkpoint-affecting names, construction order, parameter paths, tensor layouts, execution order, and postprocessing semantics. Explain each intentional divergence next to the affected code.
- Missing or unexpected weights mean an architecture or parameter-name mismatch. Fix that before changing the loader.
- Every model has the same public lifecycle, with model-specific inputs and outputs. Network and weight loading stay apart from preprocessing, postprocessing, slicing, and result types. Do not add pass-through types or layers.
- Accept a device at the model boundary and convert it once. Create token IDs and index tensors on the model device; a CPU tensor used against accelerator embeddings is a defect.
- Use the established loading paths unless they are proven insufficient.
- Disable gradient tracking during inference.

## Performance

- Optimize and benchmark on the actual target device with representative inputs. Load assets and warm models outside the measured region, and account for asynchronous accelerator execution.
- Remove redundant transfers, synchronization, allocations, and per-pixel host loops before adding concurrency or caching.
- Report the device, input size, baseline, result, and correctness difference.

## Verification

- Run the smallest relevant check or focused test once. Run full suites or end-to-end tests only when asked.
- Add a test only where it protects a real regression boundary. Do not lock a translated phrase, a language display name, a registration string, or a one-line behavior the owner can read. Do not add a second harness for behavior existing tests cover, a test of a compatibility shim, or a benchmark nobody asked for.
- A model port needs a structured comparison with upstream on identical inputs: shapes, ranges, boxes, scores, masks, and ordering. A green build is not that comparison.
- A UI change needs a screenshot of the affected state. For truncation, include a long label.
- A green check is not acceptance.

## Contributing

- A human reviews the whole diff and can explain every change. Do not submit an unreviewed autonomous patch.
- Keep pull-request text short: problem, change, and verification.
- Never add an AI assistant as a commit co-author, for example through a `Co-Authored-By` trailer.

## Building and testing

- The reference is the Rust and TypeScript Koharu this app was rewritten from: commit `09d0e7c1`, the same as upstream's `522efea8`. The `.khr` format stays as it released it.
- `scripts/blood` runs the pinned toolchain in its image: `scripts/blood check src/app`, `scripts/blood test src/canvas`, `scripts/blood build app.main -o out/tsurugi`. `scripts/appimage` packs that build.
- After a change to layout or drawing, compare with the reference: `src/compare/package.blood` says how.
- HarfBuzz is built in the image with FreeType support, since the distribution's is older and sets text differently.
- `vendor/ui` is a patched copy of the toolchain 0.0.23's, without its tests; it builds with later ones, so a newer toolchain needs no merge of it. Merge a newer one file by file with `git merge-file` from the base release's `pkg/ui`. Its loop is run by `src/app/main.blood` itself, because a closure that needs services can't pass through `Window.run_with`.
- Test windows only in a headless compositor, never on the desktop someone is working at. A virtual pointer or keyboard has to stay plugged in for the whole test; one made per click is gone before the app sees it.
- What an input method composes is tried in headless sway with a small `input-method-v2` client that sends a preedit, clears it with a bare `commit`, and commits a text. A box's lines are set of its text with what's composed in it: whatever changes `Area.shown` has to clear `State.laid`, or the box shows stale lines and can crash.
- The reference's libtorch needs glibc 2.43, so models run on the host, not in the image; hide ROCm from it, which crashes on this machine's card. Give a model a page's crops at most at once, or it runs out of memory.
- A tensor lives until its run ends unless `only` or `keep` lets it go, where the reference frees it with its last use: free a network's large steps as they pass, or its peak grows by gigabytes.
- Pages are read with `pix.jpeg`, not the `image` package's decoder: a few levels' difference moves the detector's boxes.
- Compare language models with the reference one at a time: with the card's memory short, part of a model runs on the CPU and its words change.
- Keys and sign-ins are tested on a D-Bus session and keyring of their own, with an `xdg-open` that only logs the page ahead of the real one on the `PATH`, and an `agy` that answers like Antigravity's: the user's accounts stay out of tests.
- `out/compare hosted CASES OUTCOMES KEYS` checks requests to every provider against what the reference's `hosted` example recorded.
- The edit models draw the same pixels as the reference for the same seed, card, and window: `out/compare edits` with the reference's drawings, one model at a time.
- A new capability of a package has to be granted in every package that depends on it, `compare` among them. Threads get no `Env`: read it before they start.
- `src/compare` calls `work` and `page` as the app does, and only its own build shows when a change there breaks it: build it before trusting a comparison, or the old binary answers.
- Exports are compared outside the repository's tests: `out/compare psds PROJECT DIR` and `out/compare exports PROJECT DIR PNG...` write what the reference wrote. JPEG, AVIF and JPEG XL bytes differ from it, as the encoders are other libraries; PNG and WebP pixels don't. A library added to the image also goes in the list `scripts/appimage` packs.
- The app's file dialogs need a portal on the test bus; a stand-in that answers with a set path is enough.
- The agent is compared with `out/compare agent CASES OUTCOMES KEYS PROJECT [STORE PROMPTS]`. A local model draws the reference's very words only from the same prompt byte for byte, so its templates escape JSON as the reference's engine does.
- `vendor/md` and `vendor/ansi` are Blood's own packages at the toolchain's version, without their tests.
- A closure's parameter used inside another closure can't be used after it (`UseUninit`, which only a build reports): give the inner part a function of its own.
- Providers ask the keyring on the bus and wait for it as long as it asks the user: a test bus without an unlocked one stops them.
- The gallery signs in through the user's own browser over its debugging port (`src/work/door.blood`). Try that only on the headless screen, without an account; WEBTOON's host can't be reached from this network.
- The pet is compared with `out/compare pets ART ID SCRIPT FRAMES`: the same clips, tick by tick, against frames the reference drew up. Under Wayland she's a layer over the windows (`src/native/c/layer.c`), as an X11 dock gets a frame and blur from Hyprland; without layers, as in GNOME, and on X11 she's a dock window.
- To look at something in Hyprland itself, run one in a headless sway: it needs `xdg_wm_base` 6 where sway has 5, so preload a `wl_proxy_marshal_flags` that binds 5. Start what's tested by its `hyprctl dispatch`, never by a guessed `DISPLAY`, which may be the user's.
- Closures nest three deep at most when each is passed on by a function that inlines its own: past that the build says "unsupported closure". Give the inner part a function.
- `scripts/windows` builds the Windows program and its installer on Linux, in the image of `ci/windows/Dockerfile` over the Linux one; `--in` runs a command there. Never build for `windows-x64` in the Linux image: the compiler then keeps header lists without Microsoft's, and every later Windows build fails with "errno 11 … verify" until the newest `.d` files in `~/.cache/tsurugi-build/blood/v1/ws/*/f*/k2-objects` are moved away.
- A Blood package may give the linker no resources: `ci/windows/dress.py` adds the icon, version and manifest to the finished program. The installer carries the C++ runtime's `vcruntime140`, `msvcp140` and `concrt140` libraries for the models, which are downloaded later.
- C leaves the order of a call's arguments open, and Windows' is the other way round: never pass `f(&x)` beside `x`.
- Windows is tried under Wine on the headless screen. Its registry, keys among it, is only written once `wineserver -w` returns, and its DirectWrite sees only fonts named in the registry. Wine stands in for neither Windows' look, dialogs, IME nor drag and drop.
- A page's fallback fonts come from Fontconfig on Linux and from DirectWrite on Windows, as the reference's do.
- A second launch hands its files to the first through `running/door.json` in the data folder; the window's place is kept in `workspace.json`.
- On a Windows machine someone uses, run the app on a desktop of its own (`CreateDesktopW`, from an interactive scheduled task) and read it with `PrintWindow`; a session over ssh has no desktop, and the app exits with 2 there. An antivirus that opens HTTPS, such as Kaspersky's, holds each 64 MB range until it has checked it: a download then stands at 0 for minutes and still finishes.
- The interface's own right-to-left text is put in order by ICU on Linux and by DirectWrite's levels on Windows, both inside `vendor/ui`; a page's text goes through `src/canvas`.
- PDFium's library exports a FreeType of its own without color fonts: `freetype` stands before it among the libraries `src/native` links, or the whole app, HarfBuzz too, gets that one.
- Chapter marks live in the project file's own `chapters` table, made on the first mark: released Koharu ignores it, so the format stays 1.7.0.
- Versions of a project live in the file's own `versions` and `states` tables, the same way (`src/scene/versions.blood`). A page two versions share is held once, and opening a project drops the versions another reader took tiles from.
- What the canvas shows without an edit, such as a value being tried, has to clear `Project.drawn`, or it isn't drawn until something else changes.
- The look is Blood's own site's: near-black, blood red `#dc1f3a`, square corners, one monospaced face. Colours are in `src/app/theme.blood`; give no style a `radius`, except a marker over a picture.
- The interface's fonts are `assets/fonts`, built into the program and written to the store for the window to open. A letter is 0.6 of its size wide, more than a system face's: measure a label or leave it room, and look at Russian, French and Spanish.
- The app updates itself from GitHub's latest release (`src/work/release.blood`): it takes `Tsurugi-x86_64.AppImage` and `Tsurugi-setup.exe` by those names, with GitHub's own `digest`, so a release has both under them, and its tag is `v` and `VERSION` of `src/pipeline/stages.blood`. The user agent in `src/runtime` and Antigravity's `clientInfo` have the version too.
- A release is made by `.github/workflows/release.yml` from an annotated tag whose message is its notes; `gh workflow run release.yml` tries the builds without releasing. Builds take any x86-64 processor since 2009 (`BLOOD_CPU` in `scripts/blood`).
- To try an update, build an older `VERSION` whose `LATEST` is a local server's `latest.json`. An AppImage in a sandbox without FUSE needs `APPIMAGE_EXTRACT_AND_RUN=1`.
- What still says `koharu` has to: the `koharu/…` model references, the `koharu` attributes and `.khr` of projects, and upstream's repositories.
- The app logs to `tsurugi.log` in its data folder, with a trace where it crashes and what libraries say on stderr, unless it runs in a terminal.
- A Suwayomi server gets translations through our extension in it, `ci/suwayomi`, which `scripts/suwayomi` builds into `assets/suwayomi.jar` before a build: a change to it needs a new `versionCode`, `versionName`, and `INBOX`, or servers keep the old one. It has to extend `HttpSource`.
- Try a server with `out/compare sites home URL USER PASSWORD SERIES CBZ` on a throwaway one: `podman run -p 127.0.0.1:14567:4567 -e WEB_UI_ENABLED=false -e AUTH_MODE=none|basic_auth|simple_login|ui_login -e AUTH_USERNAME=… -e AUTH_PASSWORD=… ghcr.io/suwayomi/suwayomi-server:preview`. Each way of signing in is another path, and basic sign-in takes an upload only with its cookies. Give it another extension first: the server passes over a query's condition on `pkgName`, which an empty one hides.
- `src/amdllm` runs text-only `llama` and `qwen3` GGUFs (Q4_K, Q6_K) on an AMD card under Linux, and everything else falls back to llama.cpp. On 2026-12-26, with Qwen3-VL-4B on the RX 5700 XT and JSON keys, it was about 30 times slower than llama.cpp (some 0.4 s a token) and holds 8192 tokens at most: compare both with `out/compare ask` before a release has it.
- `src/cloud` runs the edit models on a GPU in the user's own Modal or Kaggle account: the app embeds `src/cloud/python` (`src/native/c/data.c`) and runs both services' Python clients through uv from its store. Modal draws a window at a time; Kaggle takes a run's pages at once and may queue for two hours. The Linux CUDA build needs glibc 2.38 and CUDA 13.3.
- Try a cloud with `out/compare rented modal|kaggle DIR MODEL WINDOW,...`: FLUX.3 Klein is within 10 levels of the reference's, the others draw alike but not the same. It leaves Modal's app, volume, endpoints and a proxy token named Tsurugi there: signing out in the app, or `modal app stop`, `volume delete`, `endpoint stop` and `workspace proxy-tokens delete`, takes them away.
- Modal: a workspace with roles lets a new proxy token in only after `proxy-tokens allow ID main`; a request answers 303 every 150 s, to be followed with GET; `modal deploy` doesn't always say the address, so `on_modal.py` run as a program does; its own language models are listed only once an endpoint was made for them.
- Kaggle refuses, with a 409, a run named as a dataset is.
