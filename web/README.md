# Offline playground

Download [playground.html](../playground.html) and open the file in a modern
browser that allows WebAssembly and local blob workers. The distributed page
contains the compiler, VM, examples and license notices. It makes no network
requests. GitHub's file viewer shows the HTML source, so use **Download raw file**.

- The filename menu selects a sample. Open loads a single local source file.
  Only the built-in opening example runs automatically. The editor preserves
  drafts while switching examples. Save your work before closing the page.
- Run or Ctrl+Enter starts a fresh VM. Stop or Esc terminates the worker.
  Cmd+Enter works on macOS. The timer includes worker and compiler startup.
- Input is passed as stdin. Separate arguments with spaces. Use quotes for
  arguments containing spaces. There is no shell expansion.
- In Program mode, Tests runs embedded tests, Check checks types, and IR
  shows the optimized instructions. Click a tab to run it again after editing.
- Choose [`plays.cox`](../examples/plays.cox) and click Run. The program
  reads an embedded CSV sample, adds fractional listening times by artist in
  a `map[float]` and prints a sorted table. Edit `SAMPLE` to change the data.
  The `std/csv` module is bundled. Leave Arguments empty in the browser.
- Choose [`count.cox`](../examples/count.cox), replace the text in Input and
  run again. The map preserves the order in which each word first appeared.
  The example lowercases ASCII letters and leaves punctuation intact.
- Try `math.sqrt(stats.mean([1.0, 7.0]) or 0.0)` in Expression mode.
  The standard namespaces `math`, `stats`, `lists`, `strings`, `utf8` and `path`
  are always available.
- Open `tempo.cox` to run the [Android sample's engine](../compose/engine/tempo.cox)
  with simulated taps. Exports shows the JSON interface the Kotlin generator
  reads. The browser runs Cox code in the VM. Building Android apps requires
  the native tools.
- The Mode selector also accepts a Line filter (with `it` and `nr`) or Expression.
  Save downloads a `.cox` program or a `.txt` expression. The bottom copy button
  copies the POSIX shell command, including stdin when present. A saved program
  must be in the current directory and `cox` must be on your PATH.

The editor opens files up to 1 MiB. The worker is stopped after five seconds.
It gets a fresh virtual filesystem with the current source, 64 MiB of linear
memory and 128 KiB of captured output. Imported files on your computer are
inaccessible. The timestamp example inlines its helper file to remain portable.
Use the CLI to work on multi-file projects or to build native executables.

[![Cox playground running the playlist example with four tracks, editable input and a total duration](../docs/playground.png)](../playground.html)

## Development

Edit the template, stylesheet, script, or [WASI host](wasm/README.md) here.
The engine comes from the same C sources as the VM CLI. Regenerate the checked-in
page with the WASI SDK, then run the Node tests against its embedded engine.

```sh
WASI_SDK_PATH=/path/to/wasi-sdk make playground
make test-web
```

The second command needs Node 20 or newer and runs without the SDK.
For optional browser tests, use a development environment with Playwright
and its Chromium browser installed, and run `node web/browser.cjs`. Set
`CHROMIUM` to use an existing compatible Chromium executable. Set
`COX_SCREENSHOT=docs/playground.png` to refresh the README screenshot.

Run `make check-playground` with WASI SDK 35 to compare a fresh build to the checked-in file without overwriting it.
