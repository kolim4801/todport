# Contributing

This project is a clean-room port. Write original code from independently documented behavior; do not copy original game code, decompiled code, or disassembly into contributions. Do not submit game assets or mod files. See [LEGAL.md](LEGAL.md) for the full rules.

Use C11 for the core and follow the existing formatting and conventions. Keep changes focused, explain behavioral decisions, and add meaningful tests for changed behavior. Run the existing tests with `ctest --test-dir build --output-on-failure`. Also test with AddressSanitizer and UndefinedBehaviorSanitizer by configuring a separate build with `-DTOD_SANITIZE=ON`, building it, and running ctest there. See the [README](README.md) for build instructions.

Contributions are reviewed for correctness, clean-room provenance, deterministic behavior, and compatibility with the project's scope and performance targets. Describe the change and its validation in the review, and identify any relevant sources without including protected material.

Report bugs through the project's issue tracker. Include reproduction steps, expected and actual behavior, your platform, and relevant logs. Do not attach game files, assets, private information, or decompiled material.
