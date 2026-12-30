package dev.cox.test

import java.util.concurrent.CyclicBarrier
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

private fun expectFault(reason: String, block: () -> Unit) {
    try {
        block()
        error("Expected Cox to reject the call with $reason")
    } catch (fault: IllegalArgumentException) {
        val message = fault.message.orEmpty()
        check(message.startsWith("cox: runtime error at line ") && message.contains(reason)) {
            "Unexpected diagnostic: $message"
        }
    }
    // A fault must unwind only this invocation, including on a reused worker.
    check(MathCases.now() == 42L)
}

private fun checkFloats() {
    for (v in listOf(0.0, -0.0, 0.1, -2.125, Double.MIN_VALUE, Double.MAX_VALUE)) {
        check(MathCases.scaleBy(v, 1.0).toRawBits() == v.toRawBits())
        val sample = MathCases.sampleAt("Δ", v)
        check(sample == MathCases.Sample("Δ", v, v > 0.0))
        check(sample.value.toRawBits() == v.toRawBits())
    }
    for (v in listOf(Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY)) {
        expectFault("non-finite float argument") { MathCases.sampleAt("invalid", v) }
    }
    expectFault("float overflow") { MathCases.scaleBy(Double.MAX_VALUE, 2.0) }
    check(MathCases.scaleBy(-2.5, 0.25) == -0.625)
}

private fun checkText() {
    val samples = listOf("", "\u0000", "A\u0000B", "ação", "e\u0301", "東京 🌎🚀", "🧑🏽‍💻\u0000")
    for (s in samples) {
        check(MathCases.echo(s) == s)
        check(MathCases.greet(s) == "Hello, $s")
        check(MathCases.describe(s, 10, true) == MathCases.Label("$s!", 55L, true))
        val bytes = s.encodeToByteArray()
        for ((i, b) in bytes.withIndex()) {
            check(MathCases.readByte(s, i.toLong()) == (b.toLong() and 255L))
        }
        expectFault("index out of bounds") { MathCases.readByte(s, bytes.size.toLong()) }
    }
    val large = "🍋\u0000ß".repeat(32768)
    check(MathCases.echo(large) == large)
    expectFault("index out of bounds") { MathCases.readByte(large, -1) }
}

private fun checkThreads() {
    val workers = 6
    val start = CyclicBarrier(workers)
    val pool = Executors.newFixedThreadPool(workers)
    try {
        val futures = List(workers) { id ->
            pool.submit {
                start.await(10, TimeUnit.SECONDS)
                repeat(100) { i ->
                    val word = "$id\u0000$i 🚲"
                    val valid = (i + id) % 2 == 0
                    val n = (i + id).toLong()
                    val label = MathCases.describe(word, n, valid)
                    if (valid) {
                        expectFault("division by zero") { MathCases.divide(n, 0) }
                    } else {
                        expectFault("index out of bounds") { MathCases.readByte(word, -1) }
                    }
                    check(label == MathCases.Label("$word!", n * (n + 1) / 2, valid))
                    check(MathCases.echo(word) == word)
                }
            }
        }
        futures.forEach { it.get(30, TimeUnit.SECONDS) }
    } finally {
        pool.shutdownNow()
    }
}

fun main() {
    check(MathCases.now() == 42L)
    check(MathCases.okay(false) && !MathCases.okay(true))
    check(MathCases.add(Long.MAX_VALUE, Long.MIN_VALUE) == -1L)
    check(MathCases.add(Long.MIN_VALUE, 0) == Long.MIN_VALUE)
    check(MathCases.divide(Long.MAX_VALUE, 1) == Long.MAX_VALUE)
    check(MathCases.divide(-17, 3) == -5L)
    expectFault("integer overflow") { MathCases.add(Long.MAX_VALUE, 1) }
    expectFault("integer overflow") { MathCases.add(Long.MIN_VALUE, -1) }
    expectFault("integer overflow") { MathCases.divide(Long.MIN_VALUE, -1) }
    expectFault("division by zero") { MathCases.divide(1, 0) }
    expectFault("stack overflow") { MathCases.describe("recursive", 1000000, false) }
    expectFault("I/O") { MathCases.forbidden() }
    checkFloats()
    checkText()
    checkThreads()
    println("Cox Kotlin/JNI integration passed")
}
