# Cox standard library

Run `cox std` to see what's available. Add a namespace or a function name for examples you can paste into a shell. These commands work offline.

```sh
./cox std maps
./cox std math.round
./cox eval 'stats.median([4.0, 7.5, 2.0]) or 0.0'
./cox eval '"two  words" |> strings.words() |> join("-")'
```

The six dotted namespaces are available in every program. Short operations such as `len`, `get` and `print` are [builtins](language.md#builtins). The CSV reader and writer ship as [ordinary Cox source](../std/csv.cox) embedded in the compiler. Import them with `use "std/csv"`. No package installation, search path or download is required.

## Make a report from a CSV file

```cox
use "std/csv"

fn main() {
    let rows = csv_parse("Piano,1.5\nDrums,2\nPiano,0.75\n") or return
    var hours: map[float] = {}
    for row in rows {
        if len(row) != 2 { continue }
        let name = row[0]
        let amount = parse_float(row[1]) or continue
        hours[name] = (get(hours, name) or 0.0) + amount
    }
    for name, total in hours {
        println(name, "  ", total, " h")
    }
}
```

This prints `Piano  2.25 h` and `Drums  2.0 h`. The [listening history example](../examples/plays.cox) reads a path, checks a header and every data row, sorts the results and writes properly escaped CSV.

## Numbers

A signature with `N` accepts either `int` or `float`. All occurrences of `N` in one call mean the same type. The casts `float(n)` and `int(x)` are explicit. Integer conversion truncates toward zero and traps outside the signed 64-bit range. `parse_int(s)` and `parse_float(s)` return options. Use `trim` first for padded input.

| Function | Result | Behavior |
| --- | --- | --- |
| `math.abs(n)` | `N` | Absolute value. The most negative integer traps. |
| `math.min(a, b)`, `math.max(a, b)` | `N` | Smaller or larger of two numbers. |
| `math.clamp(n, low, high)` | `N` | Limit to an inclusive interval. Reversed bounds trap. |
| `math.floor(x)`, `math.ceil(x)` | `float` | Round a float down or up. |
| `math.round(x)` | `float` | Nearest integer as a float, halfway away from zero. |
| `math.sqrt(x)` | `float` | Square root of a nonnegative float. Negative inputs trap. |
| `math.pow(x, exponent)` | `float` | Float base and integer exponent. Exponent zero gives 1.0. Negative powers of zero trap. |
| `stats.sum(xs)` | `N` | Sum a numeric list. Empty gives zero. Each integer addition checks overflow. |
| `stats.mean(xs)`, `stats.median(xs)` | `float?` | Missing on an empty numeric list. Even medians average the central pair. |

Float sums and means use two fixed-size integer accumulators and round the final result once. This preserves small residuals in `stats.sum([1e16, 1.0, -1e16])`. It still cannot recover precision already lost when computing an input. Aggregate overflow traps. Individual expressions such as `0.1 + 0.2` follow ordinary binary64 rounding. Use integer minor units when exact decimal amounts matter.

## Maps

A `map[V]` has string keys and one value type `V`. Map helpers are called directly. `cox std maps` lists them.

| Expression | Result | Behavior |
| --- | --- | --- |
| `m[key]` | `V` | Look up a required key. Absence traps. |
| `get(m, key)` | `V?` | Safe lookup. A missing key returns `none`. |
| `has(m, key)` | `bool` | Test membership, including keys whose value is `none`. |
| `m[key] = value` | Statement | Insert or replace in a `var` map. Compound updates require an existing key. |
| `len(m)` | `int` | Number of entries. |
| `keys(m)`, `values(m)` | `[str]`, `[V]` | Lists in matching insertion order. |
| `remove(m, key)` | `map[V]` | Updated map. Store the return value. A missing key has no effect. |

`for k in m` iterates keys. `for k, v in m` gives pairs. Loops take a snapshot. Assigning over an existing key keeps its place. Removing and inserting it again moves it to the end. Keys compare by byte sequence, including embedded zero bytes. Updating a shared map can copy its backing arrays. Use the [word counter](../examples/count.cox) to see an update loop without retained snapshots.

## Lists

`T` stands for an element type. The functions below leave the input value unchanged.

| Function | Result | Behavior |
| --- | --- | --- |
| `lists.first(xs)`, `lists.last(xs)` | `T?` | Return `none` for an empty list. |
| `lists.reverse(xs)` | `[T]` | Reverse order. |
| `lists.sorted(xs)` | `[T]` | Ascending integers, floats or bytewise strings. Uses heapsort with no stability guarantee. |
| `lists.slice(xs, start, end)` | `[T]` | Half-open interval. Invalid bounds trap. |
| `lists.concat(xs, ys)` | `[T]` | Concatenate lists of the same element type. |

Use `push(xs, value)` to append, `get(xs, i)` to read an optional element and a [comprehension](language.md#list-comprehensions) to filter or transform a list.

## Text and Unicode

Strings are bytes. `len("é")` is 2 and `utf8.len("é") or 0` is 1. UTF-8 functions count Unicode scalar values. A visible character can contain several scalars.

| Function | Result | Behavior |
| --- | --- | --- |
| `strings.lower(s)`, `strings.upper(s)` | `str` | Change ASCII letters only. Other bytes pass through. |
| `strings.starts_with(s, part)`, `strings.ends_with(s, part)` | `bool` | Exact prefix or suffix. The empty string matches. |
| `strings.find(s, part)` | `int?` | First byte offset or `none`. The empty string matches at zero. |
| `strings.replace(s, from, to)` | `str` | Replace non-overlapping matches left to right. An empty search string leaves the input unchanged. |
| `strings.words(s)` | `[str]` | Split on runs of ASCII whitespace and discard empty fields. |
| `strings.lines(s)` | `[str]` | Split on CR, LF or CRLF. A final terminator adds no extra line. |
| `utf8.valid(s)` | `bool` | Validate a full UTF-8 byte sequence. |
| `utf8.len(s)` | `int?` | Count scalars or return `none` on malformed input. |
| `utf8.chars(s)` | `[str]?` | One string per scalar or `none` on malformed input. |

## Paths and I/O

Paths are lexical POSIX strings. These functions do not access the filesystem, resolve symlinks or normalize `..`.

| Function | Example | Result |
| --- | --- | --- |
| `path.name(p)` | `path.name("music/live/")` | `"live"` |
| `path.parent(p)` | `path.parent("take.wav")` | `"."` |
| `path.extension(p)` | `path.extension("take.wav")` | `"wav"` |
| `path.join(dir, name)` | `path.join("demo/", "take.wav")` | `"demo/take.wav"` |

An absolute second argument replaces the first. The leading dot in a hidden filename does not count as an extension. `args()` supplies CLI arguments. `read(path)` loads a file into an optional string. `line()` reads one line at a time. Use `print`, `println` and `flush` for output. File writes use shell redirection. Embedded calls from Kotlin disable process I/O.

## CSV

`csv_parse(input)` returns `[[str]]?`. One inner list represents a row. Commas separate fields. Double a quote inside a quoted field to escape it. CR, LF and CRLF end records outside quotes. Malformed quoting yields `none`. The reader leaves headers and column counts to the caller. Empty input produces zero rows, a blank line produces an empty row and `""` as CSV data represents one empty field.

`csv_encode(rows)` returns a string with CRLF after every row. It quotes commas, quotes, line breaks and a single empty field.

To process one record at a time, call `csv_next(input, offset)` with a byte offset. It returns a `CsvRow?`. Each successful read gives you a list of `fields` and a `next` offset that advances past the entire record, including its line ending. Start at zero and use only the returned offsets.

```cox
use "std/csv"

fn main() -> int {
    let input = "Lago,120.5\r\n\"Rosa, Ana\",90\r\n"
    var offset = 0
    while offset < len(input) {
        let row = csv_next(input, offset) or return 1
        offset = row.next
        if len(row.fields) == 2 { println(row.fields[0]) }
    }
    return 0
}
```

The loop checks for the end of the input before reading, so `none` inside the loop indicates malformed data. Negative offsets and offsets at or beyond the end also give `none`. The [listening history example](../examples/plays.cox) keeps the input string and artist totals in memory and discards each row after use. For files with one record per physical line and no quoted newlines, `line()` can read stdin incrementally.
