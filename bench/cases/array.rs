fn main() {
    let n: i64 = 1_000_000;
    let mut a = vec![0_i64; n as usize];
    for i in 0..n {
        a[i as usize] = (i * 17 + 3) % 1000003;
    }
    let mut total: i64 = 0;
    for i in 0..n {
        total += a[((i * 8191) % n) as usize];
    }
    println!("{total}");
}
