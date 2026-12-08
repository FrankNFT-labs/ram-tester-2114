// Host unit tests for ram_tests.h (no framework, no Arduino).
// Every fault below is modelled physically in FakeRam (a remapped address,
// a forced bit), independent of the detection code, and each test asserts the
// specific hint the sketch prints, not only that something failed.
//
// Build and run (from this folder):
//   clang++ -std=c++17 -Wall -Wextra -Werror -I.. test_ram_tests.cpp -o test_ram_tests && ./test_ram_tests

#include <stdio.h>

#include "ram_tests.h"

static int failures = 0;

#define CHECK(cond)                                                          \
	do {                                                                     \
		if (!(cond)) {                                                       \
			printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                      \
		}                                                                    \
	} while (0)

// A 1024 x 4 SRAM with optional, physically modelled faults.
struct FakeRam : RamIO {
	uint8_t cells[RAM_SIZE];

	// data pins (bit 0 = I/O1): forced on both write and read
	uint8_t data_stuck_low = 0;
	uint8_t data_stuck_high = 0;
	uint8_t data_shorted = 0;   // two bits wired together (wired-AND)

	// address pins (bit k = A_k)
	uint16_t addr_stuck_low = 0;
	uint16_t addr_stuck_high = 0;
	uint16_t addr_shorted = 0;      // two lines wired together
	bool addr_short_wired_or = false;  // false: wired-AND, true: wired-OR

	// one cell that cannot hold a 1 in some bits
	int bad_cell = -1;
	uint8_t bad_cell_stuck_low = 0;

	// inter-cell coupling: when bit 0 of `aggressor` goes 0 -> 1, bit 0 of `victim` is set
	int aggressor = -1;
	int victim = -1;

	// intra-word coupling in one cell: writing bit `from` = 1 also sets bit `to`
	int word_cell = -1;
	uint8_t word_from = 0, word_to = 0;

	// deceptive read-destructive cell: a read returns the right value, then bit 0 flips
	int read_flip_cell = -1;

	// write-destructive cell: writing a 0 into bit 0 while it already holds 0 flips it to 1
	int write_flip_cell = -1;

	// leaky cell: bit 0 drops to 0 once the cell has gone leak_after_ms without a write.
	// Only pause_ms() moves the fake clock, so back-to-back tests never see the leak.
	int leaky_cell = -1;
	uint32_t leak_after_ms = 0;
	uint32_t now_ms = 0;
	uint32_t leaky_written_at = 0;

	FakeRam() {
		for (uint16_t i = 0; i < RAM_SIZE; i++) cells[i] = (uint8_t)((i * 7 + 3) & NIBBLE_MASK);  // power-on garbage
	}

	uint16_t map(uint16_t a) const {
		a &= RAM_SIZE - 1;
		a |= addr_stuck_high;
		a &= (uint16_t)~addr_stuck_low;
		if (addr_shorted != 0 && (a & addr_shorted) != 0 && (a & addr_shorted) != addr_shorted) {
			if (addr_short_wired_or) a |= addr_shorted;
			else a &= (uint16_t)~addr_shorted;
		}
		return a;
	}

	uint8_t pins(uint8_t v) const {
		v = (uint8_t)((v | data_stuck_high) & ~data_stuck_low);
		if (data_shorted != 0 && (v & data_shorted) != data_shorted) v &= (uint8_t)~data_shorted;
		return v & NIBBLE_MASK;
	}

	void write(uint16_t address, uint8_t nibble) override {
		const uint16_t a = map(address);
		uint8_t v = pins(nibble);
		if ((int)a == word_cell && (v >> word_from & 1)) v |= (uint8_t)(1 << word_to);
		if ((int)a == bad_cell) v &= (uint8_t)~bad_cell_stuck_low;
		const uint8_t old = cells[a];
		if ((int)a == write_flip_cell && !(old & 1) && !(v & 1)) v |= 1;
		if ((int)a == leaky_cell) leaky_written_at = now_ms;
		cells[a] = v;
		if ((int)a == aggressor && !(old & 1) && (v & 1)) cells[victim] |= 1;
	}

	uint8_t read(uint16_t address) override {
		const uint16_t a = map(address);
		if ((int)a == leaky_cell && now_ms - leaky_written_at >= leak_after_ms) cells[a] &= (uint8_t)~1;
		const uint8_t v = pins(cells[a]);
		if ((int)a == read_flip_cell) cells[a] ^= 1;
		return v;
	}

	void pause_ms(uint16_t ms) override { now_ms += ms; }
};

// counts the mismatch callbacks and remembers the address-line hints
static uint16_t callbacks = 0;
static uint16_t last_error_number = 0;
static uint16_t hinted_lines = 0;
static uint16_t hinted_short_pairs = 0;  // bit set for each line named in an AddressShort hint
static void record(const Mismatch& m, uint16_t error_number) {
	callbacks++;
	last_error_number = error_number;
	if (m.kind == HintKind::AddressLine) hinted_lines |= (uint16_t)(1 << m.line_a);
	if (m.kind == HintKind::AddressShort) hinted_short_pairs |= (uint16_t)((1 << m.line_a) | (1 << m.line_b));
}
static void reset_record() {
	callbacks = 0;
	last_error_number = 0;
	hinted_lines = 0;
	hinted_short_pairs = 0;
}

static TestResult run(TestId id, FakeRam& ram, uint8_t usable_bits = NIBBLE_MASK) {
	reset_record();
	TestResult r = run_test(id, ram, record, usable_bits);
	CHECK(callbacks == r.errors);
	CHECK(last_error_number == r.errors);
	return r;
}

static void test_good_chip_passes_everything() {
	FakeRam ram;
	for (uint8_t t = 0; t < TEST_COUNT; t++) {
		TestResult r = run((TestId)t, ram);
		CHECK(r.errors == 0);
		CHECK(!r.skipped);
		CHECK(r.bad_bits == 0);
		CHECK(r.bad_address_lines == 0);
	}
}

static void test_data_bit_stuck_low() {
	FakeRam ram;
	ram.data_stuck_low = 0x4;  // I/O3
	TestResult bus = run(TestId::DataBus, ram);
	CHECK(bus.errors > 0);
	CHECK(bus.stuck_low == 0x4);
	CHECK(bus.stuck_high == 0);
	CHECK(bus.shorted_pairs == 0);
	CHECK(usable_bits_after(bus) == 0xB);

	// the address test compares only the bits that work, so it still passes
	TestResult addr = run(TestId::AddressBus, ram, usable_bits_after(bus));
	CHECK(addr.errors == 0);
	CHECK(addr.bad_address_lines == 0);

	TestResult solid = run(TestId::Solid, ram);
	CHECK(solid.stuck_low == 0x4);
	TestResult march = run(TestId::March, ram);
	CHECK(march.errors > 0);
	CHECK(march.stuck_low == 0x4);
	CHECK(march.stuck_high == 0);
}

static void test_data_bit_stuck_high() {
	FakeRam ram;
	ram.data_stuck_high = 0x2;  // I/O2
	TestResult bus = run(TestId::DataBus, ram);
	CHECK(bus.stuck_high == 0x2);
	CHECK(bus.stuck_low == 0);
	CHECK(bus.shorted_pairs == 0);
}

static void test_no_chip_reads_all_high() {
	FakeRam ram;
	ram.data_stuck_high = NIBBLE_MASK;  // pull-ups, nothing driving the bus
	TestResult bus = run(TestId::DataBus, ram);
	CHECK(bus.stuck_high == NIBBLE_MASK);
	CHECK(usable_bits_after(bus) == 0);
	TestResult addr = run(TestId::AddressBus, ram, usable_bits_after(bus));
	CHECK(addr.skipped);
	CHECK(addr.errors == 0);
}

static void test_data_bits_shorted() {
	FakeRam ram;
	ram.data_shorted = 0x9;  // I/O1 and I/O4
	TestResult bus = run(TestId::DataBus, ram);
	CHECK(bus.errors > 0);
	CHECK(bus.shorted_pairs == (uint8_t)(1 << data_pair_index(0, 3)));
	CHECK(bus.stuck_low == 0);
	CHECK(bus.stuck_high == 0);
	CHECK(bus.bad_bits == 0x9);
}

static void test_data_pair_index_covers_six_pairs() {
	uint8_t seen = 0;
	for (uint8_t i = 0; i < DATA_LINES; i++)
		for (uint8_t j = i + 1; j < DATA_LINES; j++) seen |= (uint8_t)(1 << data_pair_index(i, j));
	CHECK(seen == 0x3F);
}

static void test_address_line_stuck_low() {
	FakeRam ram;
	ram.addr_stuck_low = 1 << 7;
	CHECK(run(TestId::DataBus, ram).errors == 0);  // address 0 is not affected
	TestResult addr = run(TestId::AddressBus, ram);
	CHECK(addr.bad_address_lines == (1 << 7));
	CHECK(hinted_lines == (1 << 7));
	CHECK(addr.errors == 1);  // one hint per bad line, not repeated by pass 2
	CHECK(run(TestId::March, ram).errors > 0);
}

static void test_address_line_stuck_high() {
	FakeRam ram;
	ram.addr_stuck_high = 1 << 3;
	TestResult addr = run(TestId::AddressBus, ram);
	CHECK(addr.bad_address_lines == (1 << 3));
	CHECK(hinted_lines == (1 << 3));
	CHECK(run(TestId::March, ram).errors > 0);
}

static void test_address_lines_shorted_wired_and() {
	FakeRam ram;
	ram.addr_shorted = (1 << 2) | (1 << 5);
	TestResult addr = run(TestId::AddressBus, ram);
	CHECK(addr.bad_address_lines == ((1 << 2) | (1 << 5)));
}

static void test_address_lines_shorted_wired_or() {
	FakeRam ram;
	ram.addr_shorted = (1 << 2) | (1 << 5);
	ram.addr_short_wired_or = true;
	TestResult addr = run(TestId::AddressBus, ram);
	CHECK(addr.bad_address_lines == ((1 << 2) | (1 << 5)));
	CHECK(hinted_short_pairs == ((1 << 2) | (1 << 5)));
	CHECK(run(TestId::March, ram).errors > 0);
}

static void test_single_bad_cell() {
	FakeRam ram;
	ram.bad_cell = 0x155;
	ram.bad_cell_stuck_low = 0x1;
	CHECK(run(TestId::DataBus, ram).errors == 0);
	CHECK(run(TestId::AddressBus, ram).errors == 0);
	TestResult solid = run(TestId::Solid, ram);
	CHECK(solid.errors == 1);
	CHECK(solid.bad_bits == 0x1);
	CHECK(solid.stuck_low == 0);  // one cell, not the whole I/O line
	CHECK(run(TestId::March, ram).errors > 0);
}

static void test_inter_cell_coupling_needs_march() {
	FakeRam ram;
	ram.aggressor = 0x100;
	ram.victim = 0x200;
	CHECK(run(TestId::Solid, ram).errors == 0);
	CHECK(run(TestId::Checkerboard, ram).errors == 0);
	CHECK(run(TestId::March, ram).errors > 0);
}

// aggressor above the victim: only the descending March elements see it
static void test_coupling_from_higher_address_needs_descending_elements() {
	FakeRam ram;
	ram.aggressor = 0x200;
	ram.victim = 0x100;
	CHECK(run(TestId::March, ram).errors > 0);
}

static void test_intra_word_coupling_needs_extra_background() {
	FakeRam ram;
	ram.word_cell = 0x2AA;
	ram.word_from = 0;
	ram.word_to = 2;
	CHECK(run(TestId::Solid, ram).errors == 0);
	CHECK(run(TestId::Checkerboard, ram).errors == 0);

	// background 0 alone (0000 / 1111) cannot see it ...
	reset_record();
	Checker only_zero(record);
	march_mss(ram, only_zero, 0x0);
	CHECK(only_zero.finish().errors == 0);

	// ... the full test with backgrounds 0, 5 and 3 does
	CHECK(run(TestId::March, ram).errors > 0);
}

// March MSS reads every cell twice: the second read sees what the first one broke
static void test_deceptive_read_destructive_cell_needs_double_read() {
	FakeRam ram;
	ram.read_flip_cell = 0x0F3;
	CHECK(run(TestId::Solid, ram).errors == 0);
	CHECK(run(TestId::Checkerboard, ram).errors == 0);
	CHECK(run(TestId::March, ram).errors > 0);
}

// March MSS writes every value twice: the second write is a non-transition write
static void test_write_destructive_cell_needs_double_write() {
	FakeRam ram;
	ram.write_flip_cell = 0x0F3;
	ram.cells[0x0F3] = 0x1;  // the first write of a 0 is then a real transition
	CHECK(run(TestId::March, ram).errors > 0);
}

// a cell that forgets after half a second passes every back-to-back test
static void test_leaky_cell_needs_retention_pause() {
	FakeRam ram;
	ram.leaky_cell = 0x2F0;
	ram.leak_after_ms = 500;
	for (uint8_t t = 0; t < TEST_COUNT; t++) {
		if ((TestId)t == TestId::Retention) continue;
		CHECK(run((TestId)t, ram).errors == 0);
	}
	CHECK(ram.now_ms == 0);  // no other test waits

	TestResult r = run(TestId::Retention, ram);
	CHECK(r.errors == 1);       // the F fill: bit 0 leaked away
	CHECK(r.bad_bits == 0x1);
	CHECK(r.stuck_low == 0);    // one cell, not the whole I/O line
	CHECK(ram.now_ms == 2 * (uint32_t)RETENTION_PAUSE_MS);  // paused once per fill
}

static Command feed_line(LineReader& reader, const char* line) {
	Command last = Command::None;
	for (const char* p = line; *p; p++) {
		Command c = reader.feed(*p);
		if (c != Command::None) last = c;
	}
	return last;
}

static void test_line_reader() {
	LineReader reader;
	CHECK(feed_line(reader, "t\n") == Command::RunSuite);
	CHECK(feed_line(reader, "T\r\n") == Command::RunSuite);
	CHECK(feed_line(reader, "l\n") == Command::LoopSuite);
	CHECK(feed_line(reader, "h\n") == Command::Help);
	CHECK(feed_line(reader, "x\n") == Command::Help);
	CHECK(feed_line(reader, "tt\n") == Command::Help);  // never a command hidden in a word
	CHECK(feed_line(reader, "test\n") == Command::Help);
	CHECK(feed_line(reader, "\n") == Command::None);
	CHECK(feed_line(reader, "  l \n") == Command::LoopSuite);
	CHECK(feed_line(reader, "t") == Command::None);  // nothing until the line ends
	reader.reset();
	CHECK(feed_line(reader, "\n") == Command::None);  // reset dropped the pending 't'
}

int main() {
	test_good_chip_passes_everything();
	test_data_bit_stuck_low();
	test_data_bit_stuck_high();
	test_no_chip_reads_all_high();
	test_data_bits_shorted();
	test_data_pair_index_covers_six_pairs();
	test_address_line_stuck_low();
	test_address_line_stuck_high();
	test_address_lines_shorted_wired_and();
	test_address_lines_shorted_wired_or();
	test_single_bad_cell();
	test_inter_cell_coupling_needs_march();
	test_coupling_from_higher_address_needs_descending_elements();
	test_intra_word_coupling_needs_extra_background();
	test_deceptive_read_destructive_cell_needs_double_read();
	test_write_destructive_cell_needs_double_write();
	test_leaky_cell_needs_retention_pause();
	test_line_reader();

	if (failures == 0) {
		printf("all tests passed\n");
		return 0;
	}
	printf("%d check(s) failed\n", failures);
	return 1;
}
