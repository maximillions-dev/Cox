fn main() {
    let mut x: i64 = 17;
    for i in 0..10_000_000 {
        x = (x * 48271 + i) % 2147483647;
    }
    println!("{x}");
}
