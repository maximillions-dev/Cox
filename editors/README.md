# Editing Cox

Both editors highlight Cox 0.5 types, decimal and exponent literals, map operations and standard library calls in `.cox` files. They run without a language server. Use `cox check file.cox` for diagnostics and `cox std math` for examples.

## VS Code and VSCodium

Install the local extension in your editor's extensions directory. From the project root on Linux or macOS, use these commands for VS Code.

```sh
mkdir -p "$HOME/.vscode/extensions/cox-local.cox-0.5.0"
cp -R editors/vscode/. "$HOME/.vscode/extensions/cox-local.cox-0.5.0/"
```

For VSCodium, replace `.vscode` with `.vscode-oss`. On Windows, place the folder in `%USERPROFILE%\.vscode\extensions\cox-local.cox-0.5.0` with `package.json` at its root.

Run **Developer: Reload Window**. Open a Cox file and type `main`, `fn`, `fori`, `forr` or `test`, then use **Trigger Suggest** to insert a snippet. Comment toggling, quote pairing and brace indentation use the bundled language configuration.

| Snippet | Inserts |
| --- | --- |
| `map` | An empty map with an explicit value type |
| `form` | A loop over the keys and values of a map |
| `parsef` | A call to `parse_float` with a fallback |
| `mean` | A call to `stats.mean` with a fallback for an empty list |
| `usecsv` | The import for `csv_parse` and `csv_encode` |
| `exportfn` | An exported function taking a float |

## Vim 8+ and Neovim

With file type detection and syntax highlighting enabled, install the two runtime directories as a local package. For Vim, run the following in the project root.

```sh
dest="$HOME/.vim/pack/local/start/cox"
mkdir -p "$dest"
cp -R editors/vim/. "$dest/"
```

For Neovim, use `dest="${XDG_DATA_HOME:-$HOME/.local/share}/nvim/site/pack/local/start/cox"` instead. Restart your editor and open `examples/hello.cox`. The command `:set filetype?` should report `filetype=cox`.
