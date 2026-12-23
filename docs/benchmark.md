# UDP receive benchmark

Build the benchmark in Release with sanitizer instrumentation disabled. From the library root, select Visual Studio 2022 x64 on Windows or Ninja on Linux for a fresh configuration.

```sh
cmake --preset release -DMMSG_BUILD_BENCHMARKS=ON -DMMSG_SANITIZER=none
cmake --build --preset release --target mmsg_bench
ctest --preset release -L '^benchmark$' -V
```

The benchmark uses an IPv4 loopback socket pair. It compares Asio `receive_from` one datagram at a time, mmsg `recvmmsg_from_some`, mmsg `async_recvmmsg_from_some`, and native `recvmmsg` on Linux. Every path runs the same batch sizes and payload lengths. `--quick` runs batch sizes 1, 32 and 33 for eight measured rounds. `--baseline` runs batch sizes 1, 4, 16, 32 and 33 with 100 measured rounds in each of five samples. Both use 64- and 1200-byte datagrams.

Each sample allocates buffers and sets up sockets before three warmup rounds. Each round queues exactly one batch before starting the receive timer. Timing uses `std::chrono::steady_clock` and ends when the receive loop or final handler completes. The asynchronous measurement includes initiation and event-loop dispatch. Packet preparation, send, verification, timer setup and context creation are outside the measured interval. Receives advance by the actual completed datagram count. The benchmark checks lengths, source, flags and the payload, including the sequence number and last byte. A failed round or timeout fails the test.

For each sample, the program reports the verified datagrams, bytes and elapsed nanoseconds. The baseline divides the elapsed time by verified datagrams and reports the median of the five values. Record operating system, architecture, CPU, compiler version and build configuration with results. Compare runs on the same machine with the same settings and workload. Windows and Linux can make different numbers of native calls for the same batch. The measurement establishes a baseline for the current implementation and leaves batch storage initialization in place.
