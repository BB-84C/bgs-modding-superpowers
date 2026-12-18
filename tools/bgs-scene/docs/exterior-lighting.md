# Optional exterior lighting

`scene_view` and `scene_start` accept `lighting: "quality"` for a worldspace (including a resident window). Omit it or pass `"legacy"` to keep the previous renderer, light rig, and output. The scene worker accepts the same enum as `--lighting` for `view --worldspace`, `exterior-view` and `stream-exterior`.

`quality` keeps the authored sun and weather, uses four blended shadow cascades (splits 0.055, 0.17, 0.43), a 4096 atlas, bias 0.045, normal bias 1.2 and common ACES exposure 1.0. Maximum distance is 160 m in Starfield and 11,000 native units in TES5 / Fallout 4. SSAO uses Forward+ on D3D12. Its radius is 0.75 m or 52 native units, intensity 2.2; the global fade scales with world units. This adds GPU memory use and can affect frame time. No material, sun angle or placement is edited to create the comparison.

For expert adjustment, a finite or stream job may contain a `lighting` object, for example:

```json
{"lighting":{"preset":"quality","ssao":false,"shadows":true,"shadow_size":4096,"shadow_distance":150,"shadow_bias":0.045,"normal_bias":1.2,"ao_radius":0.75,"ao_intensity":2.2,"tonemap":"aces","exposure":1.0}}
```

The numeric example is for Starfield. Distances/radii use source units. Omitted fields inherit the preset defaults. Valid sizes are 1024, 2048, 4096 and 8192, and the tone curves are `aces`, `filmic` and `linear`. Without SSAO the mobile renderer is sufficient. The CLI preset takes priority over the job preset. An explicit `legacy` ignores quality overrides.

Frames report the resolved `lighting`, actual `renderer`, measured CPU/GPU viewport times, and `video_memory_bytes` from the rendering server. This value is the engine's current allocation estimate, not process peak memory. Compare one device and identical source pins and cameras; do not compare unrelated cold exports or count PNG encoding as GPU time.
