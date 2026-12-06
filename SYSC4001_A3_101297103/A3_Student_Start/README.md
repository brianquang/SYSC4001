# SYSC 4001 Assignment 3

The handout is the specification. This folder contains the public interface, starter file, trace
parser, output code, public traces, expected results, and test harness.

## What to edit

Implement the three functions in `src/student_vm.c`. You may add private `.c` or `.h` files; the
Makefile automatically includes additional `.c` files in `src/`. Do not change `include/vm.h`,
`src/main.c`, `src/io.c`, `src/unit_driver.c`, public tests, or the harness.

Work in this order:

1. Validate the virtual-memory geometry.
2. Translate a virtual byte address into its page number and page offset.
3. Simulate demand paging with FIFO, LRU, or Clock/Second Chance replacement.

## Build and run public tests

Use Linux or WSL:

```text
make
python3 test_harness.py --no-compile
```

Start with the smallest cases:

```text
python3 test_harness.py --no-compile --case config_valid
python3 test_harness.py --no-compile --case config_invalid_page_size
python3 test_harness.py --no-compile --case translate_basic
python3 test_harness.py --no-compile --case translate_last_byte
python3 test_harness.py --no-compile --case fifo_basic
```

Then run `dirty_writeback`, `lru_basic`, and `clock_basic`. List cases with:

```text
python3 test_harness.py --list-cases
```

After changing source, run `make` again before using `--no-compile`, or omit `--no-compile` and let
the harness rebuild. A mismatch report identifies the first changed CSV field. Add
`--unified-diff` only when you want the full line-by-line comparison.

## Run the simulator directly

```text
./vm_simulator -i TRACE.csv -a fifo|lru|clock \
  -p PAGE_SIZE -v VIRTUAL_PAGES -f FRAMES -o OUTPUT_DIR
```

For example:

```text
./vm_simulator -i tests/public/traces/fifo_basic.csv \
  -a fifo -p 64 -v 8 -f 2 -o output
```

The simulator writes `events.csv` and `summary.csv`. Delete or use a different output directory
between experiments if you want to avoid confusing old and new files.

## Exact simulation rules

- Page size is a nonzero power of two. Page and frame counts are positive, frames do not exceed
  virtual pages, and every trace address must be inside the configured virtual address space.
- Split an address using `page = address / page_size` and `offset = address % page_size`.
- Use the lowest-numbered free frame before evicting a page.
- FIFO evicts the page loaded earliest. Hits do not change FIFO order.
- LRU evicts the page whose most recent access is earliest. Reads and writes, including hits,
  refresh recency.
- Clock stores a referenced bit per resident page. Set it on every access. The hand begins at frame
  0. After filling a free frame, move the hand to the following frame. On replacement, clear a set
  bit and advance until finding a clear bit; evict it and leave the hand at the following frame.
- A write makes its resident page dirty. Reads do not clean it. A dirty page is written back only
  when evicted; do not flush resident pages at the end.
- A normal memory access costs 100 ns. A page fault adds 5,000,000 ns. Evicting a dirty page adds a
  further 5,000,000 ns. 
- Call `record_access()` once per input access and `write_summary()` once after the
  final access. Return a nonzero errno-style result on invalid input or allocation/output failure.
