# Cox language reference

Cox programs are plain text files with the `.cox` extension. The compiler ignores one optional UTF-8 byte order mark at the start of each source file, including imports and source read from stdin. The first character after the mark is column 1. This guide describes the behavior of the included compiler. The examples below are complete programs unless marked as fragments.

## First program

```cox
fn greet(name: str) -> str {
    return "Hello, " + name + "!"
}

fn main() {
    let who = get(args(), 0) or "world"
    who |> greet() |> println()
}

test "greet a friend" {
    assert(greet("Max") == "Hello, Max!")
}
```

Save the file as `greet.cox`. Run `cox run greet.cox Max` and `cox test greet.cox`. A program starts at `fn main()` or `fn main() -> int`. A function without a result annotation produces unit. A unit `main` exits with zero. An integer `main` supplies the low eight bits of the process status.

Names use ASCII letters, digits and underscores, beginning with a letter or underscore. Names are case sensitive. Use `//` for a line comment and `/* ... */` for a block comment. Block comments nest.

Cox treats LF, CRLF and a lone CR as one newline each. A newline ends a simple statement or a line comment. Use `;` to put several statements on one line. Before `}` the separator is optional. A line may end after an operator or comma. A leading `|>` or `or` also continues the previous expression. Keep a call's opening parenthesis on the same line as its name.

## Exported functions

The declaration `export fn` exposes a function to a host program. The function remains callable inside Cox. A module used only as a library can omit `main`. Exports may take up to 100 parameters of type `int`, `float`, `str` or `bool`. A result is required and can be any of these types or a nonempty struct containing only these types. Exporting `main` is an error.

```cox
struct Duration { minutes: int, seconds: int }

export fn duration(total: int) -> Duration {
    assert(total >= 0)
    return Duration(total / 60, total % 60)
}

test "minutes and seconds" {
    assert(duration(100).seconds == 40)
}
```

`cox exports FILE` prints a JSON interface for the checked module and its imports. `cox build --export duration FILE -o duration.o` produces a linkable object for one function. See the [Kotlin guide](kotlin.md) for the host API, error handling and constraints.

## One expression at a time

`cox eval` evaluates one expression. The result must be printable (`int`, `bool` or `str`) or unit. Printable values get a trailing newline. Unit expressions such as `print("ok")` perform their own output. Pass further arguments after the expression to populate `args()`. A trailing semicolon is optional.

```sh
./cox eval '6 * 7'
./cox eval 'join(args(), " + ")' one two
```

`cox each` compiles its expression once. Each call to `line()` by the surrounding loop supplies a new `it` string and a one-based `nr` integer. Counted lines include empty and skipped lines. The explicit `or continue` skips bad rows, while `or break` ends processing. An extra `line()` in the expression consumes an additional row of stdin.

```sh
printf '3\nskip\n7\n' | ./cox each 'text(nr) + ". " + text((parse_int(it) or continue) * 2)'
```

This prints `1. 6` and `3. 14`. Use single quotes in a POSIX shell to pass the expression literally. Cox parses the expression directly. It does not evaluate shell syntax.

On ARM64 or x86-64 Linux, `build --each` and `build --eval` compile those same expressions to executable files. Both require an explicit `-o` destination.

```sh
./cox build --each '(parse_int(it) or continue) * 2' -o double
printf '4\nbad\n21\n' | ./double
```

Use `-` wherever a source filename is expected in `run`, `check`, `test`, `ir` or `build` to read source through EOF from stdin. A program that itself reads stdin should use a source file instead.

## Values and bindings

| Type | Example | Meaning |
| --- | --- | --- |
| `int` | `42`, `-5`, `1_000`, `0x2a` | Checked signed 64-bit integer |
| `float` | `3.5`, `1e-3`, `6.02e23` | Finite IEEE 754 binary64 |
| `map[T]` | `{"plays": 3}` | Insertion-ordered string keys and values of one type |
| `bool` | `true`, `false` | Boolean |
| `str` | `"Olá"` | Immutable sequence of bytes |
| `[T]` | `[10, 20]` | List of one element type |
| `T?` | `some(1)`, `none` | Optional value |
| A struct name | `Track("Farol", 174)` | Record with named fields |
| An enum name | `Job.Running(72)` | Tagged variant with an optional payload |

Use `let` for an immutable binding and `var` for a mutable one. Both require an initial value. An annotation is necessary when the value alone cannot identify its type, such as an empty list or `none`. There are no implicit conversions. A module-level `const` takes one string, integer, float or boolean literal.

```cox
const SECONDS = 60

struct Track { title: str, duration: int }

fn main() {
    var song = Track("Farol", 2 * SECONDS + 54)
    let saved = song
    song.title += " (live)"
    song.duration += 12

    var tracks: [Track] = []
    tracks = push(tracks, song)
    println(saved.title, " / ", tracks[0].title)
    assert(saved.duration == 174)
}
```

Struct constructors take arguments in field order. Read a field with `.name`. An assignment can target a mutable local, one of its fields, or one of its list or map elements. To edit a field inside a list of structs, copy the item into a mutable local, update it and assign it back. The compound assignments are `+=`, `-=`, `*=`, `/=` and `%=`. The index is evaluated once.

Bindings are scoped to braces. A nested block can shadow a binding. A duplicate in the same scope is an error. Parameters and loop bindings are immutable.

### Copying

Values behave as independent copies. The runtime shares heap storage internally and copies it on mutation if another owner still exists. This applies to lists, maps, records and their nested values. A straight-line assignment like `xs = push(xs, x)` can reuse the existing capacity when `xs` is uniquely owned. A shared list or a more complex expression may allocate a copy. Keeping a snapshot during a loop can affect cost.

Reference counts release objects when the last owner goes away. Releasing a long chain uses an iterative worklist. There is no tracing garbage collector, manual allocation API or source-level reference type.

## Floats

```cox
fn beat_ms(bpm: float) -> float {
    assert(bpm > 0.0)
    return 60_000.0 / bpm
}

test "half beats per minute" {
    assert(beat_ms(62.5) == 960.0)
    assert(5 / 2 == 2 && 5.0 / 2.0 == 2.5)
    assert(int(-3.75) == -3)
    assert((parse_float("6.25e1") or 0.0) == 62.5)
}
```

Use digits on both sides of the decimal point, or an exponent such as `1e3`. Source literals allow underscores between digits. `parse_float` accepts an optional leading sign and a decimal exponent, with no underscores or surrounding whitespace. A malformed string or overflowing value gives `none`. Values too small to represent can round to signed zero.

Use `float(n)` to mix an integer with a float. Above 2^53, some integers lose precision in binary64. `int(x)` truncates toward zero and checks range. Division by either signed zero traps. Overflow traps instead of producing infinity. The remainder operator `%` takes integers only. `text(x)` emits a round-tripping decimal and preserves the sign of zero. Use a tolerance such as `math.abs(a - b) < 1e-9` when comparing approximate values.

## Maps

```cox
fn main() {
    var prices = {"tea": 2.5, "water": 1.0}
    let yesterday = prices
    prices["tea"] += 0.25
    prices["juice"] = 3.0
    for name, price in prices {
        println(name, " ", price)
    }
    assert(yesterday["tea"] == 2.5)
    assert(!has(yesterday, "juice"))
}
```

The type `map[float]` means string keys and float values. For an empty map write `var prices: map[float] = {}`. Nonempty literals infer their value type. A later occurrence of a key overwrites its value and preserves its place in the insertion order.

Use `m[key]` for a required value and `get(m, key) or fallback` if a key may be absent. Indexing a missing key traps. A plain assignment inserts or updates. A compound assignment requires the key to exist. An index expression is evaluated once. `for k in m` visits the keys in order and `for k, v in m` visits pairs. Iteration sees the snapshot taken at loop entry. The [standard library guide](standard.md#maps) covers removal, keys and values.

## Enums and match

An enum represents one of a fixed set of variants. A variant can be empty or carry one typed value. For multiple fields, define a struct and use that as the payload.

```cox
enum Job { Waiting, Running(int), Failed(str) }

fn describe(job: Job) -> str {
    return match job {
        Waiting => "queued",
        Running(n) => text(n) + "%",
        Failed(reason) => "failed: " + reason,
    }
}

fn main() {
    let jobs = [Job.Waiting, Job.Running(72), Job.Failed("timeout")]
    for job in jobs { println(describe(job)) }
}
```

A constructor needs its type name. Write `Job.Waiting` without parentheses. Inside a match on a `Job`, the patterns `Running(n)` and `Job.Running(n)` are equivalent. A captured name exists only in its arm. Use `Running(_)` to ignore the payload.

The subject is evaluated once. Only the selected arm runs, and all arms must yield the same type. A comma or newline separates arms. A final `_` handles every remaining case. Duplicate patterns and arms after a complete match are errors. Explicitly listing every variant makes the compiler flag missing cases when the enum changes.

| Subject | Patterns |
| --- | --- |
| Enum | Each named variant, with a capture if it carries a value |
| `bool` | `true` and `false` |
| `T?` | `some(value)` and `none` |
| `int` or `str` | Literal values, followed by a required `_` fallback |

```cox
fn main() {
    for s in ["0", "N/A", "9"] {
        let result = match parse_int(s) {
            some(n) => match n { 0 => "empty", _ => text(n) },
            none => "unknown",
        }
        println(result)
    }
}
```

See [events.cox](../examples/events.cox) for a command decoder with nested matches and an embedded test.

### Handle every event

```cox
enum Event { Play(str), Seek(int), Pause }

fn describe(event: Event) -> str {
    return match event {
        Play(title) => "Playing " + title,
        Seek(ms) => "Jump to " + text(ms) + " ms",
        Pause => "Paused",
    }
}

fn main() {
    for event in [Event.Play("Farol"), Event.Seek(1500), Event.Pause] {
        event |> describe() |> println()
    }
}

test "pause has a label" {
    assert(describe(Event.Pause) == "Paused")
}
```

Add `Stop` to `Event`. The compiler points to the incomplete match and names the missing case. [Try the full decoder](../examples/events.cox).

## Functions and expressions

Functions are top-level, can call each other before their definitions and can recurse. Parameter types are required. Value-returning functions need an explicit `return` on every path. The compiler treats loops conservatively, so add a return after a loop even if it appears infinite. A bare `return` exits a unit function. Call arguments evaluate from left to right before the function runs.

A pipeline inserts the left value as the first argument. `row |> trim() |> split(",")` means `split(trim(row), ",")`. Each step evaluates its input once. Pipelines can call user functions, constructors or builtins.

| Precedence, highest first | Operators |
| --- | --- |
| Postfix | Indexing, field access, `?` |
| Unary | `!`, unary `-` |
| Product | `*`, `/`, `%` |
| Sum | `+`, `-` |
| Numeric ordering | `<`, `<=`, `>`, `>=` |
| Equality | `==`, `!=` |
| Short-circuit conjunction | `&&` |
| Short-circuit disjunction | `\|\|` |
| Pipeline | `\|>` |
| Optional fallback | `or` |

Ordinary binary operators associate to the left. `or` associates to the right and evaluates only the required branch. Use parentheses to combine a fallback with an outer expression, as in `10 + (parse_int(s) or 0)`. Integer division truncates toward zero. Remainders have the dividend's sign. Dividing or taking the remainder of the minimum integer by `-1` traps, as does division by zero. Integer operations trap on overflow. Equality compares integers, floats, booleans and string bytes. `+` also concatenates two strings.

### Missing data

A `T?` is either `some(value)` or `none`. Unwrap it with a fallback or propagate absence to a caller.

```cox
fn paired(s: str) -> int? {
    let sides = split(s, ":")
    if len(sides) != 2 { return none }
    let left = parse_int(sides[0])?
    let right = parse_int(sides[1])?
    return some(left + right)
}

fn main() -> int {
    let raw = get(args(), 0) or return 2
    let answer = paired(raw) or return 1
    println(answer)
    return 0
}
```

With `12:30` the program prints `42`. Missing input exits with status 2. A malformed pair exits with status 1. The postfix `?` returns `none` from the enclosing function on failure, so that function's result must be optional. A present zero, empty string or `false` still counts as present.

## Control flow

Conditions must be booleans. Use `if` with optional `else if` and `else`, `while`, and `for`. A range loop evaluates both bounds once and runs from the lower bound up to, excluding, the upper bound. A reversed range has no iterations. The loop counter does not allocate a list. Iterating over a list uses a snapshot taken when entering the loop. An optional first name receives the zero-based index.

```cox
fn main() {
    var lines: [str] = []
    while true {
        let row = line() or break
        if trim(row) == "" { continue }
        lines = push(lines, row)
    }
    for i, row in lines {
        println(i + 1, "  ", row)
    }
}
```

`break` leaves the innermost loop and `continue` skips to its next iteration. Both can serve as optional fallbacks. The same rules work in the output expression of a comprehension.

### List comprehensions

A comprehension builds a new list in iteration order. The optional `if` guard is checked before the expression after `=>`. The output type is inferred from that expression, even for empty inputs.

```cox
fn main() {
    let data = ["12", "?", " 7 ", "0", "3"]
    let numbers = [for s in data => parse_int(trim(s)) or continue]
    let labels = [for n in numbers if n > 0 => "#" + text(n)]
    let squares = [for i in 0..5 => i * i]

    println(join(labels, ", "))
    assert(squares[4] == 16)
}
```

The output is `#12, #7, #3`. Use `or break` instead to keep only the prefix up to the first invalid number.

## Imports and tests

`use "std/csv"` loads a bundled source module. The [standard library](standard.md) also provides six namespaces available without imports. `use "lib/clock.cox"` loads declarations relative to the importing source file. Each canonical path loads once per compilation. All files in the program share a global namespace, so duplicate names fail the build. The CLI does no network resolution. Paths passed to `read` instead use the running process's working directory.

Top-level `test "name" { ... }` blocks can call the same functions as the program. The compiler checks test bodies even during a regular build. `cox test` runs them in declaration order, including imported files, without calling `main`. A failed assertion reports its source line and stops the run. Native builds omit test-only code and literals.

## Builtins

`T` below stands for the inferred element or payload type. Unit functions produce no storable value.

| Call | Result | Details |
| --- | --- | --- |
| `print(values...)`, `println(values...)` | unit | Write integers, floats, strings and booleans with no inserted separator. The latter adds LF. |
| `flush()` | unit | Write pending standard output. Terminal output is immediate. Redirected output is buffered and flushed before blocking reads, on exit and before runtime diagnostics. |
| `assert(condition)` | unit | Fail at the call's line when false. |
| `args()` | `[str]` | Program arguments excluding the executable or source filename. |
| `line()` | `str?` | Read standard input up to LF. Remove the LF and any preceding CR. EOF or read error yields none. |
| `read(path)` | `str?` | Read a complete file. Open errors, read errors and paths containing NUL yield none. |
| `some(value)` | `T?` | Wrap a value. |
| `int(x)`, `float(n)` | `int` or `float` | Explicit numeric conversions. |
| `parse_float(s)` | `float?` | Parse decimal text with optional sign and exponent. |
| `parse_int(s)` | `int?` | Parse decimal ASCII with optional sign. Spaces, underscores, invalid digits or overflow yield none. |
| `text(value)` | `str` | Convert an integer, float or boolean, or pass a string through. |
| `len(s)`, `len(xs)` | `int` | Byte length of a string or number of list or map entries. |
| `trim(s)` | `str` | Strip ASCII whitespace from both ends. |
| `slice(s, start, end)` | `str` | Byte interval with an exclusive end. Bounds must be ordered and valid. |
| `contains(s, part)` | `bool` | Case-sensitive byte substring test. The empty substring always matches. |
| `split(s, sep)` | `[str]` | Split by a non-overlapping separator, retaining empty fields. An empty separator splits into bytes. |
| `join(parts, sep)` | `str` | Concatenate a list of strings with a separator. |
| `chr(i)` | `str` | One byte in the range 0 through 255. |
| `get(xs, i)` | `T?` | Missing or negative list index yields none. |
| `push(xs, value)` | `[T]` | Return a list with one additional item. Bind the result to keep it. |
| `repeat(value, n)` | `[T]` | Construct a list with n copies. A negative count traps. |
| `range(start, end)` | `[int]` | Materialize a half-open increasing range as a list. |

Direct `xs[i]` or `s[i]` indexing checks bounds. A string index returns the unsigned integer value of a single byte. UTF-8 text works as bytes. Slicing in the middle of a character can create invalid UTF-8. String literals support `\n`, `\r`, `\t`, `\0`, `\\`, `\"` and `\xHH`. A NUL byte remains part of the string.

## Limits and failures

- Each file can be up to 8 MiB. An identifier can contain 128 bytes, a struct 63 fields, an enum 63 variants, a match 256 arms and a call 255 arguments. The compiler bounds parser and type nesting at 192 and its arena at 512 MiB.
- The runtime allows 2,048 call frames including the entry function and 262,144 eight-byte slots across all frames. Runtime objects have a combined 256 MiB allocation budget. Capacity and temporary copies count toward this budget. It is separate from total process memory.
- Compile errors report a file, line, byte column and caret. A misspelled function or variable may include a suggested correction. Runtime faults print the line and reason to standard error and terminate with status 1. Invalid CLI invocations use status 2. These codes may overlap with a program's own chosen exit status.
- This release is single-threaded. Code can read files accessible to its process. The VM does not provide a security boundary.
