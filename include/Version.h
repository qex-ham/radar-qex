#pragma once

// Single source of truth for the firmware version.
//
// release.py rewrites BOTH this line and the version.json it publishes to GitHub Pages from the
// same command-line argument, so the version baked into the firmware and the one the update checker
// compares against can never drift apart.
constexpr const char* FIRMWARE_VERSION = "1.20";
