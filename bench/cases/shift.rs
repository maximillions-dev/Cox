// Equivalent to the Cox release example for the benchmark's UTF-8 input.
use std::io::{self, BufRead, Write};
use std::fmt::Write as _;

fn digits(s: &str) -> Option<i64> {
    if !s.bytes().all(|c| c.is_ascii_digit()) { return None; }
    s.parse().ok()
}
fn milliseconds(tag: &str) -> Option<i64> {
    let (m, clock) = tag.split_once(':')?;
    if m.len() > 8 { return None; }
    let (s, fraction) = match clock.split_once('.') {
        None => (clock, 0),
        Some((s, f)) if (1..=3).contains(&f.len()) =>
            (s, digits(f)? * 10_i64.pow(3 - f.len() as u32)),
        _ => return None,
    };
    let seconds = digits(s)?;
    if s.len() != 2 || seconds >= 60 { return None; }
    Some((digits(m)? * 60 + seconds) * 1000 + fraction)
}
fn shift(mut row: &str, delta: i64) -> String {
    let mut out = String::with_capacity(row.len());
    while let Some(tag) = row.strip_prefix('[') {
        let Some((time, rest)) = tag.split_once(']') else { break };
        let Some(ms) = milliseconds(time) else { break };
        let n = (ms + delta).max(0);
        write!(out, "[{:02}:{:02}.{:03}]", n / 60000, n / 1000 % 60, n % 1000).unwrap();
        row = rest;
    }
    out.push_str(row);
    out
}
fn main() -> io::Result<()> {
    let arg = std::env::args().nth(1).unwrap_or_else(|| "0".to_string());
    let Ok(delta @ -86_400_000..=86_400_000) = arg.parse::<i64>() else { std::process::exit(2) };
    let mut output = io::BufWriter::new(io::stdout().lock());
    for line in io::stdin().lock().lines() {
        writeln!(output, "{}", shift(&line?, delta))?;
    }
    output.flush()
}
