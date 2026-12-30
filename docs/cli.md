# Cox command line

## Commands

| Invocation | Effect |
| --- | --- |
| `cox std [NAME]` | List functions or show examples for a namespace or function. |
| `cox new file.cox` | Create a starter file and its first test. Existing files are left intact. |
| `cox eval EXPR [ARGS...]` | Evaluate a single expression. |
| `cox each EXPR [ARGS...]` | Evaluate once per input line. `it` holds the text and `nr` counts from 1. |
| `cox run FILE [ARGS...]` | Compile to memory and run on the VM. |
| `cox check FILE` | Type-check the program, its imports and tests. Libraries need no `main`. |
| `cox test FILE` | Run embedded tests, stopping on the first failure. |
| `cox exports FILE` | Print JSON signatures and record layouts for a library. |
| `cox build --export NAME FILE -o FILE.o` | Emit one exported function for a native library. |
| `cox ir FILE` | Show the optimized instructions and stack heights. |
| `cox build FILE [-o BIN]` | Write a static Linux ELF for the host CPU. Existing unrelated files are protected. |
| `cox build --target arm64 FILE -o BIN` | Target ARM64 or select `x86_64` for x86-64. |
| `cox build --object FILE -o FILE.o` | Emit a linkable ELF object for the selected CPU. |
| `cox build --each EXPR -o BIN` | Build a line filter. Use `--eval` for a one-shot expression. |

Pass `-` as a source filename to read source from stdin. Use `make install PREFIX="$HOME/.local"` for a user-local install. [Editor setup](../editors/README.md) covers VS Code, VSCodium, Vim and Neovim.

## From pipe to program

Take a stream of integers, ignore broken rows, and double the rest.

```sh
printf '3\nskip\n21\n' | ./cox each '(parse_int(it) or continue) * 2'
```

That prints `6` and `42`. Now use the same expression to make a standalone tool.

```sh
./cox build --each '(parse_int(it) or continue) * 2' -o double
printf '3\nskip\n21\n' | ./double
```

The executable runs on another Linux machine with the same CPU architecture. You can leave the compiler and the source file behind.
