## Why

The built-in frame generators cannot consume an LSFG 4 NGP1 graph. A native graphics component can reuse the owner's precompiled shaders and recorded pass lists.

## What Changes

- Add a native LSFG graph path for final 3840×2160 SDR color surfaces.
- Keep all shader code and packages local. Verify package identity before allocating resources.
- Exercise recording with synthetic GPU addresses separately from live display validation.

## Capabilities

### New Capabilities

- `native-lsfg4` covers pack selection, history and native command recording.

### Modified Capabilities

None.

## Impact

Graphics sources in src/fg, host tests, and optional build inputs. Existing modes retain their defaults.

## Web integration

Expose next-session LSFG settings and renderer status in the embedded UI, with phone and controller navigation.
