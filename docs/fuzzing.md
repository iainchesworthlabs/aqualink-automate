# Fuzzing the RS-485 protocol decoders

*For contributors who change code that decodes data from outside the app.*

The app decodes **untrusted data** from the RS-485 bus. In this type of code, an incorrect
length or a short frame can cause a read outside the buffer. Unit tests with examples
frequently do not find such defects, but fuzzing does. This page describes the libFuzzer
harnesses, how to build and run them, and what to do after a crash.

[`fuzzing.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/.github/workflows/fuzzing.yml)
runs the harnesses on a schedule (see [ci-cd.md](ci-cd.md)). This also satisfies the
**Fuzzing** check of the OpenSSF Scorecard.

## What is fuzzed

Each harness starts at the function that converts raw bytes to a message. One harness thus examines many message types.

| Harness (`fuzz/`) | Functions that it examines |
|---|---|
| `fuzz-jandy-message` | `Generators::GenerateMessageFromRawData` (framing, DLE-null escapes, checksum, packet limits, buffer cleanup) and `Factory::JandyMessageFactoryT::CreateFromSerialData` → `DeserializeContents` of each `JandyMessage` type |
| `fuzz-pentair-message` | `Pentair::Generators::GenerateMessageFromRawData` (0xA5 preamble, 16-bit big-endian checksum) and `Pentair::Factory::PentairMessageFactory::CreateFromSerialData` → `DeserializeContents` of each `PentairMessage` type |
| `fuzz-schedule-json` | `Scheduling::FromJson` and `ControllerScheduleFromJson`: the request bodies of `/api/schedules` and `/api/controller/schedules` |
| `fuzz-websocket-json` | `HTTP::WebSocket_Event::ConvertFromStringView`: the `{type, payload}` messages from a WebSocket client |
| `fuzz-mqtt-payload` | `Mqtt::PayloadParsing::ParsePayloadNumber<T>`, `ParsePayloadString`, and `SanitiseForLog`: MQTT command payloads |
| `fuzz-config-parse` | `boost::program_options::parse_config_file` with the validators of this project (`Severity`, `ProfilerTypes`, `SyslogFacility`, MQTT `ProtocolVersion`) |
| `fuzz-query-string` | `HTTP::ParseQueryString` (`boost::urls::parse_origin_form` and the search for a parameter) |
| `fuzz-jwt` | `Auth::JwtCodec::Verify` with an empty key store. It must return `std::nullopt` for each incorrect token, and must not throw |
| `fuzz-duration` | `Utility::TimeoutDurationStringConverter`: durations in the `HH:MM:SS` format |
| `fuzz-replay-line` | The parser for `.cap` capture files, through the public `MockSerialPortImpl` |

The two RS-485 harnesses do two things with each input (see `fuzz/fuzz_jandy_message.cpp` and
`fuzz/fuzz_pentair_message.cpp`):

1. **Raw:** they put the bytes directly into the generator. The framing or the checksum rejects
   most of these inputs, but this examines the scan and cleanup code.
2. **Wrapped:** they put the bytes into a *valid* frame with a correct checksum
   (`fuzz/fuzz_frame_builders.h`). They send it to the factory **and** the generator. The bytes
   thus get to the decoder of each message type.

## Build & run (Linux/clang — the primary path)

libFuzzer is a part of Clang. The `config-linux-llvm-fuzzing` preset builds the decoder libraries
with `-fsanitize=fuzzer-no-link,address`, and the harnesses with `-fsanitize=fuzzer,address`. The
flags are in `cmake/Fuzzing.cmake`, and not in `src/` (see
[platform-isolation.md](platform-isolation.md)).

```bash
# Configure and build the harnesses (target: fuzzers).
cmake --preset config-linux-llvm-fuzzing
cmake --build --preset build-linux-llvm-fuzzing

# Make the corpus from the recorded captures. You can do this more than one time.
python3 fuzz/seed_corpus.py

# Run a harness. To stop, push Ctrl-C, or set -max_total_time.
./build/config-linux-llvm-fuzzing/fuzz/fuzz-jandy-message  fuzz/corpus/jandy   -max_total_time=120
./build/config-linux-llvm-fuzzing/fuzz/fuzz-pentair-message fuzz/corpus/pentair -max_total_time=120
```

libFuzzer adds new inputs to `fuzz/corpus/<protocol>/`. After a crash, it writes the input to
`crash-<sha1>`. To cause the crash again, run the harness with only that file.

On macOS, use `config-macos-llvm-fuzzing`.

## Build & run (Windows / non-Clang — standalone replay)

MSVC does not have libFuzzer. With MSVC, and with all other compilers that are not Clang, the
harnesses are **standalone programs** (`fuzz/standalone_main.cpp`). They run
`LLVMFuzzerTestOneInput` with each file that you give, or with each file in a directory. They do
not make new inputs. Use them to **cause a crash again**, or for a short check in CI.

```powershell
cmake --preset config-windows-msvc-fuzzing
cmake --build --preset build-windows-msvc-fuzzing
python fuzz/seed_corpus.py
.\build\config-windows-msvc-fuzzing\fuzz\fuzz-jandy-message.exe fuzz\corpus\jandy
# Cause a crash from Linux again:
.\build\config-windows-msvc-fuzzing\fuzz\fuzz-jandy-message.exe crash-abc123
```

## Corpus

- **Source:** `fuzz/seed_corpus.py` gets the frames from each `test/fixtures/**/*.cap` recording.
  It puts them in `fuzz/corpus/jandy/` or `fuzz/corpus/pentair/`. A frame with the preamble
  `FF 00 FF A5` is a Pentair frame. The script also writes some example request bodies to
  `fuzz/corpus/schedule-json/`. The file names are SHA-1 values, so there are no duplicates.
- **Not in git:** git ignores `fuzz/corpus/` (`fuzz/.gitignore`). To make it again, run the script.

## How fuzzing is tied to the test suite (RS-485 changes)

If you change the RS-485 code, two groups of tests run automatically.

### 1. Always-on in-suite regression guard (every build, every platform)

The unit test
[`test/unit/fuzz/test_protocol_fuzz_smoke.cpp`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/test/unit/fuzz/test_protocol_fuzz_smoke.cpp)
is part of the usual test suite (`testaqualink-automate`). It thus runs on **all** platforms, and
does **not require Clang or a fuzzing preset**. It gives these inputs to the decoders:

- frames from the shared frame builders, to make sure that the harnesses are correct
- many incorrect frames from a pseudo-random generator. The frames are **the same** in each run
- **all** message types and command bytes, with payloads of minimum and maximum length
- the frames from the `.cap` recordings.

The test uses the full command range (`0x00–0xFF`). If you add a message type, the test thus
examines it **automatically**. With a debug STL (`_ITERATOR_DEBUG_LEVEL`,
`_GLIBCXX_ASSERTIONS`), a read outside the buffer stops the test, and CI fails.

### 2. Coverage-guided libFuzzer on decoder-touching changes

[`fuzzing.yml`](https://github.com/iainchesworthlabs/aqualink-automate/blob/main/.github/workflows/fuzzing.yml)
runs the libFuzzer harnesses each week. It also runs them for each pull request that changes
`src/jandy/**`, `src/pentair/**`, `src/core/protocol/**`, `fuzz/**`, or the fuzzing build files.

With a fuzzing preset, the harnesses are also **CTest** tests. Each one runs for
`AQ_FUZZ_CTEST_SECONDS` (default: 30 seconds). CTest first makes the corpus.

```bash
cmake --preset config-linux-llvm-fuzzing
cmake --build --preset build-linux-llvm-fuzzing
ctest --preset test-linux-llvm-fuzzing        # runs fuzz-seed-corpus and each *-fuzz test
# only the fuzz tests:  ctest --test-dir build/config-linux-llvm-fuzzing -L fuzz
```

With a compiler that is not Clang, `ctest` runs the standalone programs.

## Future targets — web / HTTP / API inputs

The app also gets untrusted data from HTTP, WebSocket, and MQTT. Other projects already fuzz the
libraries that we use for this: Boost.Beast (HTTP), `nlohmann::json`, Boost.URL,
Boost.program_options, and jwt-cpp. Our harnesses examine **our** code, which converts the decoded
data to objects of the app. The table in [What is fuzzed](#what-is-fuzzed) lists them.

Notes about some of the harnesses:

- **`fuzz-schedule-json`** found a defect. For a field of the wrong type, such as `{"name": 5}`,
  `FromJson` threw an exception and did not return `nullopt`. The defect is corrected, and has
  tests in `test/unit/scheduling/test_schedule.cpp`.
- **`fuzz-config-parse`** examines a file that the operator controls, so the risk is lower. An
  incorrect value must not cause a crash at startup. The validators must throw only
  `boost::program_options::error`, because the app catches only this type.
- **`fuzz-jwt`** uses an empty key store, so each signature check fails. The harness thus does not
  examine the code after the signature check.

A new wire message type does not need a new harness. If you add a new parser for untrusted data,
such as a new request body or message format, add a harness for it.

## If the fuzzer finds a crash

A crash is a **real defect** in a parser for untrusted data. Do these steps:

1. Cause the crash again: `<harness> crash-<sha1>`.
2. **Correct the decoder.** Examine the length, limit the read, or reject the frame. Do **not** change
   the parser only to stop the crash. For example, do not remove a field, or make a buffer larger
   than the protocol permits.
3. Add a **regression test** with the frame, in `test_protocol_fuzz_smoke.cpp` or in the test of the
   message. The test must fail before the correction and pass after it. It also keeps the input,
   because the corpus and the `crash-*` files are not in git.
