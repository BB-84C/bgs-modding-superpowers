# Changelog

## 0.14.0

- Starfield interior previews now use supported authored lights and shadows, transparent materials, and emissive surfaces. Start with `scene_view` and a live xEdit session plus the cell FormID; no separate lighting setup is needed.
- Resident exterior views can stream across cells and prefetch nearby assets. Starfield streaming uses a Stock read-only session; Fallout 4 and Skyrim SE also support MO2 profiles.
- Fallout 4 and Skyrim SE exteriors can include distant objects with `objectLod`. Use `overview` for a finite world map view; the selected grid still bounds nearby full-detail terrain. Eligible river views get an improved default camera angle.
- Fallout 4 and Skyrim SE can show authored near grass with `grass: true`; Skyrim SE also supports distant tree billboards. Large eligible Fallout 4 interiors render through one view with bounded packages and a shared camera.
- Faster repeated captures reuse the resident scene. Individual record previews and updates accept full light and medium plugin FormIDs (`FE…` and `FD…`).

See [Using bgs-scene](skills/using-bgs-scene/SKILL.md) for examples and limits.
