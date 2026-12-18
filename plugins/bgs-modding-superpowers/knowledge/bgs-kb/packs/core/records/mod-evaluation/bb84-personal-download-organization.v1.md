---
id: mod-evaluation.bb84-personal-download-organization.v1
title: Organize downloaded mod archives under a user-chosen root
kind: explanation
domains: [install-planning]
appliesTo:
  games: [SkyrimLE, SkyrimSE, SkyrimAE, SkyrimVR, Fallout4, Fallout4VR, Fallout3, FalloutNV, Starfield]
  engineFamilies: [gamebryo, creation-engine, creation-engine-2]
canonical:
  answer: 'Respect the user’s existing download root. Optional category folders such as `<MOD_DOWNLOADS>/Utilities/` or `<MOD_DOWNLOADS>/Quests/` make archives easier to find for reinstall and rollback. This is a preference, not a load-order rule.'
  confidence: high
queryKeys: [download organization, mod archives, download directory, curator convention]
severity: low
sources:
  - kind: project-internal-doc
    url: "https://github.com/BB-84C/bgs-modding-superpowers"
    ref: "skills/curating-bgs-modpack/SKILL.md"
lastReviewed: "2026-12-13"
schemaVersion: 1
---

# Organize downloaded mod archives under a user-chosen root

A stable download root makes provenance, reinstall and rollback easier to audit. Use the existing archive directory if the user has one. If the intended directory is unclear, ask before downloading or moving files.

One optional convention is `<MOD_DOWNLOADS>/<category>/`, for example `Utilities/`, `Textures/` or `Quests/`. These are storage categories, not installation instructions or a way to change MO2 priority. Do not impose a drive letter or a particular category list.

For in-game Creation Club downloads, see `install-planning.cc-content-pipeline.v1`; these may appear in MO2's `overwrite/` rather than the browser's download directory.
