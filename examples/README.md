# Try Cox

Run these commands from the project root after building `./cox`.

```sh
./cox run examples/hello.cox
./cox run examples/hello.cox Ana
```

The first invocation prints `Hello, world!`. The second prints `Hello, Ana!`. In the program, `get(args(), 0)` returns an optional string. The expression `or "world"` supplies the missing name.

## Count words and summarize listening time

```sh
printf 'blue green blue\n' | ./cox run examples/count.cox
./cox run examples/plays.cox
./cox test examples/plays.cox
```

[Word count](count.cox) processes lines as they arrive. [Listening history](plays.cox) accepts an optional CSV path. Its first row must be `artist,seconds`. Names can contain quoted commas and durations may be fractional. Without a path it runs a built-in example. The [standard library reference](../docs/standard.md) explains the functions used here.

## Work with a stream

```sh
./cox run examples/queue.cox < examples/queue.txt
printf '8\n13\nskip\n21\n' | ./cox run examples/tally.cox
printf '3\n?\n21\n' | ./cox each '(parse_int(it) or continue) * 2'
```

The queue sample expects seconds, a separator and a title. It prints each duration and the total. The smaller tally program sums a stream of integer seconds and treats an invalid row as zero. The last command prints `6` and `42` without a source file.

## Match commands

```sh
./cox run examples/events.cox
./cox test examples/events.cox
```

The decoder handles `play`, `pause` and `seek` with a typed enum. Try adding a new variant to the first declaration, then run `./cox check examples/events.cox` to see which match needs updating.

## Filter and sum integers

```sh
./cox run examples/sum.cox 10 oops 32
```

The comprehension trims each argument and skips failed parses with `or continue`. The program prints `42`.

## Shift LRC timestamps

```sh
./cox run examples/shift.cox -250 < examples/sample.lrc
./cox test examples/shift.cox
```

Subtracting 250 milliseconds from the sample produces the following output.

```text
[ti:Soundcheck]
[00:00.000]One
[00:04.250][00:06.250]Two
[00:59.750]Three
```

The program reads one line at a time. It handles consecutive leading timestamps with up to eight minute digits, two second digits and an optional fraction of one to three digits. Timestamps before zero become `[00:00.000]`. The first unrecognized tag or plain text ends the scan for that line. Metadata, including `[offset:...]`, stays in place.

The output uses milliseconds and LF line endings. A missing argument means zero adjustment. An invalid argument or a shift larger than one day in either direction gives exit code 2.

To save the result, redirect output to a **different file**. A shell truncates the output file before the program reads its input.

```sh
./cox run examples/shift.cox 120 < examples/sample.lrc > later.lrc
```

## Total a playlist

```sh
./cox run examples/playlist.cox examples/playlist.txt
./cox test examples/playlist.cox
```

```text
1. Domingo na Praia  3:12
2. Último Ônibus  4:08
3. Farol  2:54
4. Depois da Chuva  3:47
Total for 4 tracks: 14:01
```

Each nonblank row contains a duration, a single pipe and a title. Minutes take one to six digits and seconds run from `00` to `59`. Try changing a duration to `1:74` in a copy of the fixture. The program prints the offending line number and exits with status 1. Both music examples import `lib/clock.cox` for decimal parsing and zero padding.

## Find lines in a stream

```sh
printf 'info\nerror one\ninfo\nerror two\n' | ./cox run examples/keep.cox error
```

```text
2: error one
4: error two
```

Matching is case sensitive. Omit the search text to number every line. The loop ends when `line() or break` reaches EOF.

## Explore lists and value semantics

```sh
./cox run examples/sieve.cox 30
./cox run examples/life.cox
```

The sieve prints `2 3 5 7 11 13 17 19 23 29`. It crosses out multiples starting with each prime's square.

The Game of Life example saves the original board, advances a glider by 16 generations, then prints both boards. The second glider sits four rows lower and four columns to the right. The program can update the next generation without changing the board it reads.
