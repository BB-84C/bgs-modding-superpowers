# Renderer mechanism tests

These tests use synthetic `LoadedAsset` instances, not a Fallout 4 parser or a
game installation. A pass proves the renderer mechanism only. Raw linked asset
and relocated CLI acceptance belongs to integration.

## Public-private API wiring

Compile these translation units with the foundation core:

- `src/render/renderer.cpp`: `render_warp(const LoadedAsset&, const RenderOptions&)`.
- `src/render/png.cpp`: `write_png_rgba(path, const RenderResult&)`.
- `src/render/audit.cpp`: own-process audit used by the renderer.
- `src/render/internal.hpp`: implementation-private SDK/RAII helpers.

Link the installed Windows SDK libraries `d3d11`, `dxgi`, `d3dcompiler`,
`windowscodecs`, `ole32`, `psapi`, `user32`, and foundation's `bcrypt`.
`user32` is for filtered own-PID window observation only. There is no window
creation, swapchain, message pump, hardware device, or developer shader search.
The executable imports the system D3DCompiler_47 and compiles embedded HLSL.

The PNG destination must be a new absolute file in the caller's `OwnedOutput`
staging directory. WIC encodes into memory first. Exclusive `CREATE_NEW` refuses
an existing destination including a publication race. An I/O failure can leave
a partial file in owned staging, and the caller must invoke its owned-output
cleanup rather than publish it. WIC's native BGRA byte layout is an explicit
channel swizzle, not a color transform; the independently decoded PNG must match
the original tightly packed RGBA byte for byte.

`RenderResult.metadata` includes the exact matrix uploaded per draw, camera
view/projection/clip matrices, target/span locks, texture mip ranges and sampler
policy, source/material flags, unconsumed features, software adapter identity,
and a post-readback own-process module/window snapshot. The no-window-creation
implementation declaration is separate from the actual EnumWindows count.
Legacy DDS without an sRGB tag is explicitly marked as untagged, with the
`diffuse_role_srgb` preview policy recorded separately.

## Bounded hidden execution

From the repository root, pass a **new** work directory under
`.opencode/artifacts/bgs-scene-phase2b-fo4/render/`. The runner validates its
repository location before creating files and routes TEMP/TMP there. Launch
`run_hidden.py --work NEW_DIRECTORY` using a hidden `Popen` or `pythonw`, with
stdin/stdout/stderr redirected to files or DEVNULL; return its PID to the
controller immediately. No readiness polling is required in the launching lane.

The runner writes `state.json`, `configure.log`, `build.log`, `native.log`, and
on a successful numeric comparison, `verification.json`. Each build/test child
has a finite timeout and a private kill-on-close Job Object; MSBuild node reuse
is disabled. No compiler server or persistent renderer is launched.

Pillow is used only by the independent development decoder. It is not part of
the C++ build or product runtime. The runner installs nothing. Frames are not
opened for agent visual inspection by this lane.

Use `--counterfactual` in a separate new work directory to compile the test-only
empty-frame mutant. Configure/build must succeed and the first real frame-size
assertion must fail; this is the recorded red evidence, not a product stub.

## Semantic assertions

- Quadrant texture, midtone sRGB round-trip and source alpha ignored only by the
  explicit opaque mode. Independent pixel-center UV oracle checks wrap-U,
  wrap-V, clamp-U, clamp-V, material scale and offset. No hidden V flip.
- Locked-camera nonidentity world scale/translation versus analytic projected
  coverage; angled orthographic view versus independent polygon mask samples.
- Actual compressed BC1 and BC3 mip bytes uploaded; distinct green smaller BC3
  mips are selected under heavy minification, while the base mip is red.
- Overlapping near/far draws distinguish depth testing, depth writing and the
  declared `LESS_EQUAL` comparator. Default framing has visible padded geometry;
  an explicit off-target camera succeeds with zero nonblack pixels.
- Every PNG is independently decoded to RGBA and compared to its raw frame.
  Every produced alpha byte is 255. Nonblack pixel counts and bounding boxes are
  measurement evidence, not a product visibility threshold.
- Invalid device/size/camera/indices/mip row pitch, missing diffuse, empty
  geometry and unsupported active alpha state return typed errors. Existing PNG
  destinations are refused and malformed frame data does not create a file.

The first mode does not evaluate root/wet-template inheritance, lighting,
normal/specular maps, or the engine's complete material shader. Material and
surface metadata are preserved, not interpreted as a claim of full shading.
