# A16 display experiment for Intel macOS

The optional source consumes tightly packed, video-range NV12 through a private anonymous pipe at 1920×1080. It requires the four-slot QHD NMGopFB test ABI, one local operator and a matching NullMoth VideoToolbox encoder. Work in a disposable checkout. The workflow applies prepare.py to the pinned MiniRTC sources only for the desktop test binary. Normal launches retain the original source.

The operator must verify the binary and library provenance. The short-lived grab process opens the display driver and drops to the invoking UID before scaling. A display reader has access to the whole VM console, including lock screens. Only launch it during an authorized test. Never expose its raw output through a network service. Do not run the desktop binary or benchmark as root. The helper accepts 1–300 seconds and requires a pipe. Stop the test application when the reader exits.

For an independent measurement, set OPENDESK_NVENC_LIB to the absolute path of a trusted library available to the invoking user. Run the capture job outputs together.

```sh
sudo ./od-grab 20 | OD_TEST_AVC=1 ./od-bench
sudo ./od-grab 20 | ./od-bench
```

The benchmark verifies the encoder ID and hardware flag. It feeds each sample to both MiniRTC packetization and a local VideoToolbox decoder. The decoder sees the original sample, so the test measures local codec correctness, not network delivery. Statistics distinguish submitted frames and unique display publications. Cadence after the first 120 submitted frames excludes startup. Tests do not write video.

For the research desktop build, use a trusted copy of the test executable alongside its resources. Keep the original application closed during the test to avoid singleton conflicts. Launch the test executable as the ordinary console user with OPENDESK_A16=1 and the same OPENDESK_NVENC_LIB, with stdin connected to od-grab. The process checks for a local pipe and keeps normal viewer authentication and publication gates. The stream ID is Display0. Single display only. A 60 Hz source does not force a remote viewer to negotiate 60 FPS. Verify the negotiated size, hardware log, actual deliveries and displayed frames independently.
