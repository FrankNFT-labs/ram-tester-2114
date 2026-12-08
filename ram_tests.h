// Chip-independent test logic for the 2114 (1024 x 4) SRAM tester.
// No Arduino headers and no STL, so it compiles both for the board (avr-gcc)
// and on the host for the unit tests in tests/test_ram_tests.cpp.
// Names avoid the Arduino core's macros and constants (A0-A7, bit, min, max, B0...).

#ifndef RAM_TESTS_H
#define RAM_TESTS_H

#include <stdint.h>

const uint16_t RAM_SIZE = 1024;
const uint8_t ADDRESS_LINES = 10;
const uint8_t DATA_LINES = 4;
const uint8_t NIBBLE_MASK = 0x0F;

// What the tests need from the hardware. Bit 0 of a nibble is I/O1, bit 3 is I/O4;
// bit k of an address is the chip's A_k.
struct RamIO {
	virtual uint8_t read(uint16_t address) = 0;                // low 4 bits valid
	virtual void write(uint16_t address, uint8_t nibble) = 0;
	virtual void pause_ms(uint16_t ms) = 0;                    // chip idle (deselected) meanwhile
};

// How the sketch should explain one mismatch.
enum class HintKind : uint8_t {
	DataBits,      // compare expected and actual bit by bit (I/O lines)
	AddressLine,   // line_a: address 000 and 1 << line_a hit the same cell (stuck, open, or shorted line)
	AddressShort,  // line_a, line_b: writing 1 << line_a changed 1 << line_b (lines shorted together)
};

struct Mismatch {
	uint16_t address;
	uint8_t expected;
	uint8_t actual;
	HintKind kind;
	uint8_t line_a;
	uint8_t line_b;
};

// error_number counts from 1 within one test, so the caller can cap what it prints.
typedef void (*MismatchFn)(const Mismatch& mismatch, uint16_t error_number);

struct TestResult {
	uint16_t errors;             // mismatching reads (all of them, printed or not)
	uint8_t bad_bits;            // I/O lines (bit 0 = I/O1) that read wrong at least once
	uint8_t stuck_low;           // I/O lines that read 0 every time a 1 was expected
	uint8_t stuck_high;          // I/O lines that read 1 every time a 0 was expected
	uint8_t shorted_pairs;       // data bus test only: bit data_pair_index(i, j) per shorted pair
	uint16_t bad_address_lines;  // address bus test only: bit k = A_k suspect
	bool skipped;                // address bus test only: no working I/O line to test with
};

// Compares reads, counts errors and keeps a per-I/O-line tally for the stuck verdicts.
struct Checker {
	MismatchFn on_mismatch;
	TestResult result;
	uint16_t expected_one[DATA_LINES];
	uint16_t read_low[DATA_LINES];
	uint16_t expected_zero[DATA_LINES];
	uint16_t read_high[DATA_LINES];

	explicit Checker(MismatchFn fn)
	    : on_mismatch(fn), result(), expected_one(), read_low(), expected_zero(), read_high() {}

	void report(uint16_t address, uint8_t expected, uint8_t actual, HintKind kind, uint8_t line_a,
	            uint8_t line_b) {
		if (result.errors < 0xFFFF) result.errors++;
		if (on_mismatch != nullptr) {
			const Mismatch m = {address, expected, actual, kind, line_a, line_b};
			on_mismatch(m, result.errors);
		}
	}

	// true when the nibble read back is the one expected
	bool check_data(uint16_t address, uint8_t expected, uint8_t actual) {
		expected &= NIBBLE_MASK;
		actual &= NIBBLE_MASK;
		for (uint8_t b = 0; b < DATA_LINES; b++) {
			const bool want = (expected >> b) & 1;
			const bool got = (actual >> b) & 1;
			if (want) {
				expected_one[b]++;
				if (!got) read_low[b]++;
			} else {
				expected_zero[b]++;
				if (got) read_high[b]++;
			}
		}
		if (actual == expected) return true;
		result.bad_bits |= (uint8_t)(expected ^ actual);
		report(address, expected, actual, HintKind::DataBits, 0, 0);
		return false;
	}

	TestResult finish() {
		for (uint8_t b = 0; b < DATA_LINES; b++) {
			if (expected_one[b] > 0 && read_low[b] == expected_one[b]) result.stuck_low |= (uint8_t)(1 << b);
			if (expected_zero[b] > 0 && read_high[b] == expected_zero[b]) result.stuck_high |= (uint8_t)(1 << b);
		}
		return result;
	}
};

// ---------------------------------------------------------------- 1. data bus

const uint16_t DATA_BUS_ADDRESS = 0x000;
const uint8_t DATA_BUS_PATTERNS = 8;

// 0-3: walking ones (1 2 4 8), 4-7: walking zeros (e d b 7)
inline uint8_t data_bus_pattern(uint8_t index) {
	return index < DATA_LINES ? (uint8_t)(1 << index)
	                          : (uint8_t)(~(1 << (index - DATA_LINES)) & NIBBLE_MASK);
}

// i < j; the six pairs of four I/O lines map to 0..5
inline uint8_t data_pair_index(uint8_t i, uint8_t j) {
	return (uint8_t)(i * (2 * DATA_LINES - i - 1) / 2 + (j - i - 1));
}

// Walking ones and zeros at one address. Besides stuck lines it reports a pair of
// lines as shorted when, on every pattern that drives them to different levels,
// they read back equal (and neither line is stuck).
inline TestResult test_data_bus(RamIO& io, MismatchFn fn, uint16_t address = DATA_BUS_ADDRESS) {
	Checker checker(fn);
	uint8_t actual[DATA_BUS_PATTERNS];
	for (uint8_t p = 0; p < DATA_BUS_PATTERNS; p++) {
		const uint8_t pattern = data_bus_pattern(p);
		io.write(address, pattern);
		actual[p] = io.read(address) & NIBBLE_MASK;
		checker.check_data(address, pattern, actual[p]);
	}
	TestResult result = checker.finish();

	const uint8_t stuck = result.stuck_low | result.stuck_high;
	for (uint8_t i = 0; i < DATA_LINES; i++) {
		for (uint8_t j = i + 1; j < DATA_LINES; j++) {
			if (((stuck >> i) | (stuck >> j)) & 1) continue;
			bool driven_apart = false;
			bool always_equal = true;
			for (uint8_t p = 0; p < DATA_BUS_PATTERNS; p++) {
				const uint8_t pattern = data_bus_pattern(p);
				if (((pattern >> i) ^ (pattern >> j)) & 1) {
					driven_apart = true;
					if (((actual[p] >> i) ^ (actual[p] >> j)) & 1) always_equal = false;
				}
			}
			if (driven_apart && always_equal) result.shorted_pairs |= (uint8_t)(1 << data_pair_index(i, j));
		}
	}
	return result;
}

// I/O lines the data bus test found working; the address bus test compares only these.
inline uint8_t usable_bits_after(const TestResult& data_bus) {
	return (uint8_t)(NIBBLE_MASK & ~data_bus.bad_bits);
}

// ------------------------------------------------------------- 2. address bus

const uint8_t ADDRESS_PATTERN = 0x5;
const uint8_t ADDRESS_ANTIPATTERN = 0xA;  // differs from the pattern in every bit

inline bool same_on(uint8_t usable_bits, uint8_t a, uint8_t b) {
	return ((a ^ b) & usable_bits) == 0;
}

// Power-of-two addresses (after Michael Barr's memory test). Pass 1 writes the
// antipattern at 000 and looks for it at each 1 << k: a hit means 000 and 1 << k
// are one cell, so A_k is stuck, open or wired to another line. Pass 2 writes the
// antipattern at each 1 << k and checks that 000 and every other 1 << j kept the
// pattern: a change at 1 << j means A_k and A_j are shorted.
// A stuck-high and a stuck-low line look identical from outside (two addresses,
// one cell), so the hint does not guess which.
inline TestResult test_address_bus(RamIO& io, MismatchFn fn, uint8_t usable_bits = NIBBLE_MASK) {
	Checker checker(fn);
	usable_bits &= NIBBLE_MASK;
	if (usable_bits == 0) {
		checker.result.skipped = true;
		return checker.finish();
	}
	uint16_t& bad = checker.result.bad_address_lines;

	for (uint8_t k = 0; k < ADDRESS_LINES; k++) io.write((uint16_t)(1 << k), ADDRESS_PATTERN);
	io.write(0, ADDRESS_PATTERN);

	// pass 1
	io.write(0, ADDRESS_ANTIPATTERN);
	for (uint8_t k = 0; k < ADDRESS_LINES; k++) {
		const uint16_t offset = (uint16_t)(1 << k);
		const uint8_t value = io.read(offset) & NIBBLE_MASK;
		if (!same_on(usable_bits, value, ADDRESS_PATTERN)) {
			bad |= offset;
			checker.report(offset, ADDRESS_PATTERN, value, HintKind::AddressLine, k, k);
		}
	}
	io.write(0, ADDRESS_PATTERN);

	// pass 2
	for (uint8_t k = 0; k < ADDRESS_LINES; k++) {
		const uint16_t offset = (uint16_t)(1 << k);
		if (bad & offset) continue;
		io.write(offset, ADDRESS_ANTIPATTERN);

		const uint8_t at_zero = io.read(0) & NIBBLE_MASK;
		if (!same_on(usable_bits, at_zero, ADDRESS_PATTERN)) {
			bad |= offset;
			checker.report(0, ADDRESS_PATTERN, at_zero, HintKind::AddressLine, k, k);
			io.write(0, ADDRESS_PATTERN);  // repair the alias before testing the next line
		} else {
			for (uint8_t j = 0; j < ADDRESS_LINES; j++) {
				const uint16_t other = (uint16_t)(1 << j);
				if (j == k || (bad & other)) continue;
				const uint8_t value = io.read(other) & NIBBLE_MASK;
				if (!same_on(usable_bits, value, ADDRESS_PATTERN)) {
					bad |= (uint16_t)(offset | other);
					checker.report(other, ADDRESS_PATTERN, value, HintKind::AddressShort, k, j);
				}
			}
		}
		io.write(offset, ADDRESS_PATTERN);
	}
	return checker.finish();
}

// ------------------------------------------------ 3. solid fill, 4. checkerboard

typedef uint8_t (*PatternFn)(uint16_t address);

inline uint8_t all_zero(uint16_t) { return 0x0; }
inline uint8_t all_one(uint16_t) { return 0xF; }
inline uint8_t checkerboard(uint16_t address) { return (address & 1) ? 0xA : 0x5; }
inline uint8_t inverse_checkerboard(uint16_t address) { return (address & 1) ? 0x5 : 0xA; }

// Writes the whole chip, waits pause (ms, 0 = no wait), then reads it all back.
inline void fill_and_verify(RamIO& io, Checker& checker, PatternFn pattern, uint16_t pause = 0) {
	for (uint16_t a = 0; a < RAM_SIZE; a++) io.write(a, pattern(a));
	if (pause > 0) io.pause_ms(pause);
	for (uint16_t a = 0; a < RAM_SIZE; a++) checker.check_data(a, pattern(a), io.read(a));
}

inline TestResult test_solid(RamIO& io, MismatchFn fn) {
	Checker checker(fn);
	fill_and_verify(io, checker, all_zero);
	fill_and_verify(io, checker, all_one);
	return checker.finish();
}

inline TestResult test_checkerboard(RamIO& io, MismatchFn fn) {
	Checker checker(fn);
	fill_and_verify(io, checker, checkerboard);
	fill_and_verify(io, checker, inverse_checkerboard);
	return checker.finish();
}

// ----------------------------------------------------------------- 5. March MSS

// Data backgrounds for the word-oriented March: 0 (0000/1111) is the classic
// test; 5 (0101/1010) and 3 (0011/1100) also drive every pair of bits inside
// one nibble to opposite levels, which catches intra-word coupling.
const uint8_t MARCH_BACKGROUNDS[] = {0x0, 0x5, 0x3};
const uint8_t MARCH_BACKGROUND_COUNT = sizeof(MARCH_BACKGROUNDS);

// One March MSS element over all cells: read `expected` twice, then write
// `next` twice. The second read catches a cell that the first read corrupted
// (deceptive read-destructive fault); the second write is a non-transition
// write, which catches a cell that rewriting the value it holds corrupts
// (write-destructive fault). March C- does one read and one write and misses both.
inline void march_element(RamIO& io, Checker& checker, uint16_t a, uint8_t expected, uint8_t next) {
	checker.check_data(a, expected, io.read(a));
	checker.check_data(a, expected, io.read(a));
	io.write(a, next);
	io.write(a, next);
}

// March MSS (G. Harutunyan, V. A. Vardanian, Y. Zorian, "Minimal march tests for
// unlinked static faults in random access memories", VTS 2005; as used by
// github.com/ivop/ramtest2114):
// up(w0); up(r0,r0,w1,w1); up(r1,r1,w0,w0); down(r0,r0,w1,w1); down(r1,r1,w0,w0); up(r0)
// where "0" is the background and "1" its inverse. 18 operations per cell.
// It covers everything March C- does (stuck, transition, address decoder and
// coupling faults) plus the read- and write-destructive faults above.
inline void march_mss(RamIO& io, Checker& checker, uint8_t background) {
	const uint8_t zero = background & NIBBLE_MASK;
	const uint8_t one = zero ^ NIBBLE_MASK;

	for (uint16_t a = 0; a < RAM_SIZE; a++) io.write(a, zero);
	for (uint16_t a = 0; a < RAM_SIZE; a++) march_element(io, checker, a, zero, one);
	for (uint16_t a = 0; a < RAM_SIZE; a++) march_element(io, checker, a, one, zero);
	for (uint16_t a = RAM_SIZE; a-- > 0;) march_element(io, checker, a, zero, one);
	for (uint16_t a = RAM_SIZE; a-- > 0;) march_element(io, checker, a, one, zero);
	for (uint16_t a = 0; a < RAM_SIZE; a++) checker.check_data(a, zero, io.read(a));
}

inline TestResult test_march(RamIO& io, MismatchFn fn) {
	Checker checker(fn);
	for (uint8_t i = 0; i < MARCH_BACKGROUND_COUNT; i++) march_mss(io, checker, MARCH_BACKGROUNDS[i]);
	return checker.finish();
}

// ---------------------------------------------------------------- 6. retention

const uint16_t RETENTION_PAUSE_MS = 2000;

// Fills the chip with 0, leaves it deselected for RETENTION_PAUSE_MS, reads it
// back; then the same with F. Catches cells that lose their data after a while
// (a leaky NMOS cell): the other tests read every cell back within a fraction
// of a second of writing it, too soon to see that.
inline TestResult test_retention(RamIO& io, MismatchFn fn) {
	Checker checker(fn);
	fill_and_verify(io, checker, all_zero, RETENTION_PAUSE_MS);
	fill_and_verify(io, checker, all_one, RETENTION_PAUSE_MS);
	return checker.finish();
}

// ------------------------------------------------------------------ the suite

enum class TestId : uint8_t { DataBus, AddressBus, Solid, Checkerboard, March, Retention };
const uint8_t TEST_COUNT = 6;

// usable_bits only matters for the address bus test: pass usable_bits_after(data bus result).
inline TestResult run_test(TestId id, RamIO& io, MismatchFn fn, uint8_t usable_bits) {
	switch (id) {
		case TestId::DataBus:      return test_data_bus(io, fn);
		case TestId::AddressBus:   return test_address_bus(io, fn, usable_bits);
		case TestId::Solid:        return test_solid(io, fn);
		case TestId::Checkerboard: return test_checkerboard(io, fn);
		case TestId::March:        return test_march(io, fn);
		case TestId::Retention:    return test_retention(io, fn);
	}
	return TestResult();
}

// ------------------------------------------------------------------ the menu

enum class Command : uint8_t { None, RunSuite, LoopSuite, Help };

// How one run of the suite ended; Stopped = a key arrived between two tests (loop mode).
enum class SuiteOutcome : uint8_t { Good, Bad, Stopped };

inline Command parse_command(char c) {
	switch (c) {
		case 't': case 'T': return Command::RunSuite;
		case 'l': case 'L': return Command::LoopSuite;
		default: return Command::Help;
	}
}

// Turns serial characters into commands, one per line: a command runs only when
// its line ends (CR or LF) and holds exactly one non-space character. Any other
// line, such as "test", gives Help, never a command hidden in it.
struct LineReader {
	char first = 0;
	uint8_t count = 0;  // non-space characters on the current line (saturates at 255)

	Command feed(char c) {
		if (c == '\r' || c == '\n') {
			Command result = Command::None;
			if (count == 1) result = parse_command(first);
			else if (count > 1) result = Command::Help;
			reset();
			return result;
		}
		if (c != ' ' && c != '\t') {
			if (count == 0) first = c;
			if (count < 255) count++;
		}
		return Command::None;
	}

	void reset() {
		first = 0;
		count = 0;
	}
};

#endif  // RAM_TESTS_H
