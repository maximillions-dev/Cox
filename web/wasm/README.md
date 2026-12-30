# Cox in a Web Worker

The browser build runs the Cox scanner, compiler, optimizer, bytecode verifier
and virtual machine from `src/`. The only JavaScript in the engine is a small
WASI Preview 1 host. It supplies arguments, stdin, captured output and a
read-only filesystem in memory. A run makes no network requests and has no
access to the user's files.

## Rebuild

Install [WASI SDK 35](https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-35)
and Python 3. Node.js 20 or newer runs the tests without any npm packages.
From the repository root, run

```sh
WASI_SDK_PATH=/absolute/path/to/wasi-sdk sh web/build-wasm.sh
node web/wasm/test.cjs
```

The build defaults to `/opt/wasi-sdk`. It writes `build/web/cox.wasm` and
`build/web/engine.js`. The script embeds the module and its license notices.
Only the script is needed to run Cox offline. To use a different output
directory, pass it as the first argument to the build script and pass the
resulting `engine.js` path to the test script.

## Call the engine

Load `engine.js` in a classic Web Worker. It defines one async function. The
caller owns the message handler and should terminate the worker on timeout,
since a Cox program may loop indefinitely.

```js
const result = await coxRun({
    mode: 'each',
    source: '(parse_int(it) or continue) * nr',
    stdin: '2\ninvalid\n4'
});
// {code: 0, stdout: '2\n12\n', stderr: ''}
```

Each call starts a fresh module instance. The result carries the CLI exit
code and both output streams. Platform failures such as a browser blocking
WebAssembly can reject the promise.

| Option | Meaning |
| --- | --- |
| `source` | Required text. Supply a program or an expression, depending on the mode. |
| `mode` | `run` (default), `test`, `check`, `ir`, `exports`, `eval` or `each`. |
| `filename` | Virtual path of the source program. Defaults to `main.cox`. Imports resolve relative to their containing file. |
| `args` | Array of up to 255 text arguments for `run`, `eval` or `each`. |
| `stdin` | Text input, empty by default. In `each`, `it` is the current line and `nr` counts lines from 1. |
| `files` | Object mapping up to 256 extra paths to text for `use` and `read()`. |

`eval` and `each` take the expression directly as a CLI argument and ignore
`filename`. CLI arguments cannot contain NUL bytes. The host accepts up to
8 MiB of UTF-8 source, file contents, stdin and CLI arguments combined,
including the command and argument terminators. It stops the program if
stdout and stderr together exceed 128 KiB and adds a diagnostic to stderr.
The module has a 64 MiB linear memory limit including a 2 MiB stack. These
limits exclude the browser, JavaScript objects and compiled WebAssembly code.

The native Linux executable builder is separate. To build a standalone
executable, use the native Cox CLI.
