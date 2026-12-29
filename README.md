# Strand blur

A SurfaceFlinger blur for Android 16 ROMs. It looks the same as AOSP's
`KawaseBlurDualFilterV2` (same shaders, same radius mapping) but skips work
it has already done.

It comes from [Strand](https://github.com/noble6/strand), the performance
engine for the Redmi Pad Pro 5G (ruan), and works on any device: it is one
patch to `frameworks/native`.

## How it saves work

SkiaRenderEngine tells the blur filter which layers were drawn below the
blurred one. When those layers and the display settings match an earlier
frame, the input pixels match too, so:

- same rect and radius: the previous result is returned, no GPU work
- same rect, new radius (a shade or dialog fading in): the downsample
  pyramid is kept and only the upsample passes run

That is the notification shade over a still launcher or app: the shade
content scrolls and animates, the blurred backdrop does not. Layers that can
change pixels without changing their settings (front buffered, command
stream) turn the cache off for that frame.

Every pass renders to surfaces kept by the filter, 8-bit and opaque unless
the input is F16, and discards the old contents when it overwrites them.
Surfaces stay with the GPU context that made them.

## Applying

```
cd frameworks/native
git am -3 /path/to/strand-blur/patches/frameworks/native/*.patch
```

The patch needs a tree with `KawaseBlurDualFilterV2` (Android 16). ROMs
that already changed the same renderengine files for their own blur (AxionOS
with its Darkmoon blur, for example) need the conflicts resolved by hand.

`src/` has the two new files from the patch, for reading.

## Properties

| Property | Default | Effect |
|---|---|---|
| `debug.renderengine.blur_algorithm` | empty (Strand) | `kawase2` (or any unknown value) selects `KawaseBlurDualFilterV2` again, `kawase` and `gaussian` the older filters |
| `ro.strand.blur.cache` | `true` | `false` turns the backdrop cache off |
| `sys.strand.blur.lite` | `0` | `1` caps the passes at two (roughly half the upsample cost at large radii, a softer blur), for battery or thermal profiles |

The device needs `ro.surface_flinger.supports_background_blur=1`.

The patch works without any SELinux changes: if SurfaceFlinger cannot read
the `strand` properties, it uses the defaults above. To set them from a
profile, label them and let SurfaceFlinger read them, as Strand does:

```
# property_contexts
sys.strand.     u:object_r:strand_prop:s0
ro.strand.      u:object_r:strand_prop:s0

# surfaceflinger.te
get_prop(surfaceflinger, strand_prop)
```

## Checking it

- `logcat -s RenderEngine` prints the cache hits, partial hits and misses every 1024 blurs, and
  whether the cache is on at startup.
- In a perfetto trace the passes show as `StrandBlur *`.

## License

Apache License 2.0, see `LICENSE`. Based on AOSP's `KawaseBlurDualFilterV2`
(The Android Open Source Project).
