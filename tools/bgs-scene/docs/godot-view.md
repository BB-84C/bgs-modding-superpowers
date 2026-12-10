# `view`：一条命令从 xEdit 当前会话取到一张帧

`bgs_scene_worker.py view` 是产品主线的入口：给定一个正在跑的 xEdit automation daemon、一组 REFR、
一个机位，它自己完成「读记录 → 导出包 → 起 worker → 取帧」，返回 PNG 与回执。不经过 MO2，不经过
共享 MCP。

## 用法

```text
python tools/bgs-scene/scripts/bgs_scene_worker.py view \
  --work-root <DIR> --session-id <ID> \
  --game starfield|fallout4|skyrim-se-classic|skyrim-ng \
  --xedit-pid <PID> --record <FILE>:<FORMID> [--record ...] \
  --root <FROZEN_ASSET_ROOT> [--cdb <FILE>]  # --cdb 仅 starfield，必填
  --exporter <bgs-scene-export.exe> [--diagnostic <bgs-scene.exe>] \
  [--camera '<one JSON object>']   # 不传则按加载实例的包围盒自动取景
  --out <DIR> \
  --device hardware --adapter-index <N> --device-name "<exact adapter>" \
  [--godot PATH] [--width N --height N --msaa N] [--root-block N] \
  [--keep-session] [--keep-package]
```

成功：stdout 一条 `bgs-scene-view/v1` JSON（`png` / `records` / `package` / `manifest` / `worker`），
并在 `--out` 下写 `<session_id>-view.png` 与 `<session_id>-view.json`。失败：stderr
`{"ok":false,"error","code"}`，非零退出。

## 步骤（全部有证据落盘）

1. **读 xEdit**：`scripts/xedit_pipe.py` 直连 `\\.\pipe\xedit-<pid>`，逐条 `system.ping` /
   `files.list` / `records.get` / `elements.get`。
   - 7 个 REFR 叶按 `REFR_FIELDS` 顺序读；较新 contract 有 `valueDetails` 时用 `bitsHex`（逐位精确），
     旧 contract（如 0.21）没有时从 `elements.get` 的显示值反推 f32 bits，回执标
     `bit_source:"display-value"`。
   - REFR 自己没有 `XSCL` 子记录时按引擎默认 1.0 补 `3F800000`，回执标 `bit_source:"engine-default"`。
   - base 记录从显示名 `... [STAT:XXXXXXXX]` 取，模型文件名从 base 的 `Model\MODL` 读；逻辑路径统一成
     `meshes/<小写>/...nif`（导出器的 root 相对写法）。
2. **导出**：把读到的记录写成 `bgs-scene-view-manifest/v1`（xEdit pid/文件表/记录/相机），作为
   `--source-manifest` 传给 exporter——它的 sha256 会进包里的 `producer.source_manifest_sha256`，
   所以「这帧来自哪次读」是可追溯的。位姿用 `starfield_ref_math` 按包 `game` 选读法
   （starfield = 引擎逆旋转；native dialect = 导出器直接 `Rz(θ)`）。
3. **渲染**：复用 `start` 的内部实现（stage 闭包校验、GPU 序号/名字校验、ready 校验），再
   `camera` + `capture`，随后 `close`（除非 `--keep-session`）。
4. **产物**：PNG 复制到 `--out`；包目录和 manifest 默认删除（`--keep-package` 保留），避免运行目录膨胀。

## 当前边界

- 只支持「给定已加载的 xEdit 会话」；daemon 的启动/加载等待不在 `view` 里（隔离 daemon 见
  `docs/04-xedit-isolated-daemon.md`）。
- 一个 `--record` 是 REQU 的 FormID 定位；CELL 级批量列举（按 cell 自动收集 REFR）还没做。
- `scene_package_validation.gd` 与 runtime 的纹理上传正在切到 BC 切片（scene-data 负责）；
  BC 包落地前，`view` 用当前 exporter 导出的包会被旧 validator 以 `texture_domain` 拒绝——这是
  过渡态，不是 `view` 的逻辑问题。
